// CPU 3D Gaussian Splatting: tile-based AVX-512 rasterizer with analytic gradients.
#pragma once
#include <immintrin.h>
#include <omp.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

template <class T> struct AVec {  // 64-byte aligned growable buffer
  T* p = nullptr; size_t n = 0, cap = 0;
  AVec() {} AVec(const AVec&) = delete; AVec& operator=(const AVec&) = delete;
  AVec(AVec&& o) { std::swap(p, o.p); std::swap(n, o.n); std::swap(cap, o.cap); }
  ~AVec() { free(p); }
  void resize(size_t m) {
    if (m > cap) { size_t c = std::max(m, cap + cap / 2); T* q = (T*)aligned_alloc(64, (c * sizeof(T) + 63) / 64 * 64);
      if (!q) { fprintf(stderr, "oom\n"); exit(1); }
      if (p) memcpy((void*)q, (void*)p, n * sizeof(T)); free(p); p = q; cap = c; }
    n = m; }
  void zero() { memset((void*)p, 0, n * sizeof(T)); }
  T& operator[](size_t i) { return p[i]; } const T& operator[](size_t i) const { return p[i]; }
  size_t size() const { return n; }
};

// parameter order: xyz, log-scale, quat wxyz, opacity logit, rgb
enum { PX, PY, PZ, S0, S1, S2, QW, QX, QY, QZ, OP, CR, CG, CB, NP };
struct Params { AVec<float> a[NP]; size_t n = 0; void resize(size_t m) { for (auto& v : a) v.resize(m); n = m; } void zero() { for (auto& v : a) v.zero(); } };

struct Cam { float R[9], t[3], fx, fy, cx, cy; int w, h; float tw[6] = {0, 0, 0, 0, 0, 0}; };  // tw: camera twist over the frame height (rolling shutter)

static inline __m512 expneg(__m512 x) {  // exp(x), x in [-~20,0]
  const __m512 l2e = _mm512_set1_ps(1.44269504088896341f);
  __m512 t = _mm512_mul_ps(x, l2e), fl = _mm512_roundscale_ps(t, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC), f = _mm512_sub_ps(t, fl);
  __m512 r = _mm512_set1_ps(1.3333558146e-3f);
  r = _mm512_fmadd_ps(r, f, _mm512_set1_ps(9.6181291076e-3f)); r = _mm512_fmadd_ps(r, f, _mm512_set1_ps(5.5504108664e-2f));
  r = _mm512_fmadd_ps(r, f, _mm512_set1_ps(2.4022650696e-1f)); r = _mm512_fmadd_ps(r, f, _mm512_set1_ps(6.9314718056e-1f));
  r = _mm512_fmadd_ps(r, f, _mm512_set1_ps(1.f)); return _mm512_scalef_ps(r, fl);
}
static inline float sigm(float x) { return 1.f / (1.f + std::exp(-x)); }

struct Proj { float mx, my, p00, p01, p11, z, op, c[3]; float xc[3]; float R[9]; float M[6], U[6], V[6]; float s[3]; int tx0, tx1, ty0, ty1; float rs; uint32_t id, slot0, ns; };
struct SlotGrad { float c[3], o, g00, g01, g11, mx, my, w; };
struct Rec { __m512 al, T; };
struct Hdr { uint32_t slot, rec; int y0, y1; };

#ifndef CUTV
#define CUTV 8.f
#endif
static const float CUT = CUTV;  // r^2 cutoff: identical to the .splat web viewers
#ifndef LP
#define LP 0.3f
#endif
static const float LOWPASS = LP;  // pixel filter variance

struct Renderer {
  std::vector<Proj> pr; std::vector<uint32_t> order, tmp; std::vector<float> depth; std::vector<uint32_t> keys, keys2;
  std::vector<uint32_t> slotG, slotOf, tileStart; AVec<SlotGrad> sg; int TW, TH; int nvis = 0;
  AVec<float> img[3], gimg[3], acc; int W, H, S; float bg[3] = {0, 0, 0};
  bool usePix = false; AVec<float> bgi[3], occ;  // optional per-pixel background colour + occluder depth (camera z)
  struct TLS { std::vector<uint32_t> vis; std::vector<uint32_t> cnt; AVec<Rec> rec; std::vector<Hdr> hdr; };
  std::vector<uint8_t> act; std::vector<uint32_t> ii;  // optional tile mask + its integral image
  void setActive() { ii.assign((size_t)(TW + 1) * (TH + 1), 0); for (int y = 0; y < TH; y++) for (int x = 0; x < TW; x++) ii[(size_t)(y + 1) * (TW + 1) + x + 1] = act[(size_t)y * TW + x] + ii[(size_t)y * (TW + 1) + x + 1] + ii[(size_t)(y + 1) * (TW + 1) + x] - ii[(size_t)y * (TW + 1) + x]; }
  bool on(int t) const { return act.empty() || act[t]; }
  std::vector<float> *imp = nullptr, *gacc = nullptr, *vis = nullptr; double pose2[6];
  std::vector<TLS> tls; std::vector<uint8_t> visFlag;
  Renderer() { tls.resize(omp_get_max_threads()); }

  void project(const Params& P, const Cam& c) {
    const int nt = omp_get_max_threads(); std::vector<std::vector<Proj>> loc(nt);
#pragma omp parallel
    { _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON); _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
      auto& out = loc[omp_get_thread_num()]; out.reserve(P.n / nt);
#pragma omp for schedule(static)
      for (size_t i = 0; i < P.n; i++) {
        float X = P.a[PX][i], Y = P.a[PY][i], Z = P.a[PZ][i]; Proj q;
        for (int k = 0; k < 3; k++) q.xc[k] = c.R[3 * k] * X + c.R[3 * k + 1] * Y + c.R[3 * k + 2] * Z + c.t[k];
        float z = q.xc[2]; if (!(z > 0.02f)) continue;
        float iz = 1 / z; q.mx = c.fx * q.xc[0] * iz + c.cx; q.my = c.fy * q.xc[1] * iz + c.cy;
        q.rs = std::min(.6f, std::max(-.6f, q.my / c.h - .5f)); { const float* w = c.tw; float x = q.xc[0], y = q.xc[1]; q.xc[0] += q.rs * (w[0] + w[4] * z - w[5] * y); q.xc[1] += q.rs * (w[1] + w[5] * x - w[3] * z); q.xc[2] += q.rs * (w[2] + w[3] * y - w[4] * x); z = q.xc[2]; iz = 1 / z; q.mx = c.fx * q.xc[0] * iz + c.cx; q.my = c.fy * q.xc[1] * iz + c.cy; }
        if (q.mx < -c.w || q.mx > 2 * c.w || q.my < -c.h || q.my > 2 * c.h) continue;
        q.op = sigm(P.a[OP][i]); if (q.op < 1.f / 512) continue;
        float w = P.a[QW][i], x = P.a[QX][i], y = P.a[QY][i], zz = P.a[QZ][i]; float in = 1 / std::sqrt(w * w + x * x + y * y + zz * zz); w *= in; x *= in; y *= in; zz *= in;
        float* R = q.R; R[0] = 1 - 2 * (y * y + zz * zz); R[1] = 2 * (x * y - w * zz); R[2] = 2 * (x * zz + w * y); R[3] = 2 * (x * y + w * zz); R[4] = 1 - 2 * (x * x + zz * zz); R[5] = 2 * (y * zz - w * x);
        R[6] = 2 * (x * zz - w * y); R[7] = 2 * (y * zz + w * x); R[8] = 1 - 2 * (x * x + y * y);
        float J00 = c.fx * iz, J02 = -c.fx * q.xc[0] * iz * iz, J11 = c.fy * iz, J12 = -c.fy * q.xc[1] * iz * iz;
        for (int k = 0; k < 3; k++) { q.U[k] = J00 * c.R[k] + J02 * c.R[6 + k]; q.U[3 + k] = J11 * c.R[3 + k] + J12 * c.R[6 + k]; }
        for (int k = 0; k < 3; k++) q.s[k] = std::exp(P.a[S0 + k][i]);
        for (int r = 0; r < 2; r++) for (int k = 0; k < 3; k++) { q.V[3 * r + k] = q.U[3 * r] * R[k] + q.U[3 * r + 1] * R[3 + k] + q.U[3 * r + 2] * R[6 + k]; q.M[3 * r + k] = q.V[3 * r + k] * q.s[k]; }
        const float* M = q.M; float a = M[0] * M[0] + M[1] * M[1] + M[2] * M[2] + LOWPASS, b = M[0] * M[3] + M[1] * M[4] + M[2] * M[5], d = M[3] * M[3] + M[4] * M[4] + M[5] * M[5] + LOWPASS;
        float det = a * d - b * b; if (!(det > 1e-9f)) continue; float id = 1 / det; q.p00 = d * id; q.p01 = -b * id; q.p11 = a * id;
        float ex = std::sqrt(CUT * a), ey = std::sqrt(CUT * d);
        int x0 = (int)std::floor(q.mx - ex), x1 = (int)std::ceil(q.mx + ex), y0 = (int)std::floor(q.my - ey), y1 = (int)std::ceil(q.my + ey);
        if (x1 < 0 || y1 < 0 || x0 >= c.w || y0 >= c.h) continue;
        q.tx0 = std::max(x0, 0) >> 4; q.tx1 = std::min(x1, c.w - 1) >> 4; q.ty0 = std::max(y0, 0) >> 4; q.ty1 = std::min(y1, c.h - 1) >> 4;
        if (act.size()) { const int A = TW + 1; q.ns = ii[(q.ty1 + 1) * A + q.tx1 + 1] - ii[q.ty0 * A + q.tx1 + 1] - ii[(q.ty1 + 1) * A + q.tx0] + ii[q.ty0 * A + q.tx0]; if (!q.ns) continue; } else q.ns = (q.tx1 - q.tx0 + 1) * (q.ty1 - q.ty0 + 1);
        q.z = z; for (int k = 0; k < 3; k++) q.c[k] = P.a[CR + k][i]; q.id = (uint32_t)i; out.push_back(q);
      }
    }
    size_t tot = 0; std::vector<size_t> off(nt); for (int t = 0; t < nt; t++) { off[t] = tot; tot += loc[t].size(); }
    pr.resize(tot); nvis = (int)tot;
#pragma omp parallel for schedule(static, 1)
    for (int t = 0; t < nt; t++) if (loc[t].size()) memcpy((void*)(pr.data() + off[t]), (void*)loc[t].data(), loc[t].size() * sizeof(Proj));
  }

  // Solid proxy inside the object: box (rotated about z) + rounded slab under the tray. Anything behind it is hidden by colour oc.
  struct Occ { float cx, cy, th, x0, x1, y0, y1, z0, z1, hx, hy, sz, rad; };
  void fillOcc(const Occ& O, const Cam& c, const float oc[3]) {
    usePix = true; int S = (c.w + 15) / 16 * 16, HH = (c.h + 15) / 16 * 16; occ.resize((size_t)S * HH); for (auto& v : bgi) v.resize((size_t)S * HH); float cs = std::cos(O.th), sn = std::sin(O.th), A[9], E[3], B[9];
    for (int j = 0; j < 3; j++) { A[j] = c.R[3 * j] * cs + c.R[3 * j + 1] * sn; A[3 + j] = -c.R[3 * j] * sn + c.R[3 * j + 1] * cs; A[6 + j] = c.R[3 * j + 2]; } (void)B;
    for (int i = 0; i < 3; i++) E[i] = -(A[3 * i] * c.t[0] + A[3 * i + 1] * c.t[1] + A[3 * i + 2] * c.t[2]); E[0] -= cs * O.cx + sn * O.cy; E[1] -= -sn * O.cx + cs * O.cy;
    const float lo[3] = {O.x0, O.y0, O.z0}, hi[3] = {O.x1, O.y1, O.z1};
#pragma omp parallel for schedule(static)
    for (int y = 0; y < HH; y++) { float dy = (y + .5f - c.cy) / c.fy; float *o = &occ[(size_t)y * S], *b0 = &bgi[0][(size_t)y * S], *b1 = &bgi[1][(size_t)y * S], *b2 = &bgi[2][(size_t)y * S];
#pragma omp simd
      for (int x = 0; x < S; x++) { float dx = (x + .5f - c.cx) / c.fx, tn = 0.f, tf = 1e9f, d[3]; for (int i = 0; i < 3; i++) { d[i] = A[3 * i] * dx + A[3 * i + 1] * dy + A[3 * i + 2]; float inv = 1.f / (std::fabs(d[i]) < 1e-7f ? 1e-7f : d[i]), a = (lo[i] - E[i]) * inv, b = (hi[i] - E[i]) * inv; tn = std::max(tn, std::min(a, b)); tf = std::min(tf, std::max(a, b)); }
        float t = tn < tf ? tn : 1e9f; float ts = (O.sz - E[2]) / d[2], qx = std::fabs(E[0] + ts * d[0]) - O.hx + O.rad, qy = std::fabs(E[1] + ts * d[1]) - O.hy + O.rad; float mx = std::max(qx, 0.f), my = std::max(qy, 0.f); bool in = ts > 0 && mx * mx + my * my < O.rad * O.rad; t = in ? std::min(t, ts) : t; o[x] = t; bool h = t < 1e8f; b0[x] = h ? oc[0] : bg[0]; b1[x] = h ? oc[1] : bg[1]; b2[x] = h ? oc[2] : bg[2]; } }
  }

  void sortDepth() {  // parallel LSD radix sort on float bits (z > 0)
    size_t n = pr.size(); order.resize(n); tmp.resize(n); keys.resize(n); keys2.resize(n); const int nt = omp_get_max_threads();
#pragma omp parallel for schedule(static)
    for (size_t i = 0; i < n; i++) { memcpy(&keys[i], &pr[i].z, 4); order[i] = (uint32_t)i; }
    std::vector<uint32_t> h((size_t)nt * 2048);
    for (int pass = 0; pass < 3; pass++) { int sh = pass * 11; std::fill(h.begin(), h.end(), 0);
#pragma omp parallel num_threads(nt)
      { int t = omp_get_thread_num(); size_t a = n * t / nt, b = n * (t + 1) / nt; uint32_t* H = &h[(size_t)t * 2048];
        for (size_t i = a; i < b; i++) H[(keys[i] >> sh) & 2047]++;
#pragma omp barrier
#pragma omp single
        { uint32_t s = 0; for (int d = 0; d < 2048; d++) for (int q = 0; q < nt; q++) { uint32_t c = h[(size_t)q * 2048 + d]; h[(size_t)q * 2048 + d] = s; s += c; } }
        for (size_t i = a; i < b; i++) { uint32_t p = H[(keys[i] >> sh) & 2047]++; keys2[p] = keys[i]; tmp[p] = order[i]; } }
      keys.swap(keys2); order.swap(tmp); }
  }

  void bin(int w, int h) {
    W = w; H = h; S = (w + 15) / 16 * 16; TW = S / 16; TH = (h + 15) / 16; const int nt = omp_get_max_threads(); int NT = TW * TH; size_t n = pr.size();
    std::vector<uint32_t> cnt((size_t)nt * NT, 0); uint32_t s = 0;
    for (size_t k = 0; k < n; k++) { Proj& q = pr[order[k]]; q.slot0 = s; s += q.ns; }
    slotOf.resize(s); slotG.resize(s); sg.resize(s); tileStart.assign(NT + 1, 0);
#pragma omp parallel num_threads(nt)
    { int t = omp_get_thread_num(); size_t a = n * t / nt, b = n * (t + 1) / nt; uint32_t* C = &cnt[(size_t)t * NT];
      for (size_t k = a; k < b; k++) { const Proj& q = pr[order[k]]; for (int y = q.ty0; y <= q.ty1; y++) for (int x = q.tx0; x <= q.tx1; x++) if (on(y * TW + x)) C[y * TW + x]++; }
#pragma omp barrier
#pragma omp single
      { uint32_t s = 0; for (int d = 0; d < NT; d++) { tileStart[d] = s; for (int q = 0; q < nt; q++) { uint32_t c = cnt[(size_t)q * NT + d]; cnt[(size_t)q * NT + d] = s; s += c; } } tileStart[NT] = s; }
      for (size_t k = a; k < b; k++) { const Proj& q = pr[order[k]]; uint32_t j = q.slot0; for (int y = q.ty0; y <= q.ty1; y++) for (int x = q.tx0; x <= q.tx1; x++) if (on(y * TW + x)) { uint32_t p = C[y * TW + x]++; slotG[p] = order[k]; slotOf[j++] = p; } } }
    for (int c = 0; c < 3; c++) { img[c].resize((size_t)S * TH * 16); gimg[c].resize((size_t)S * TH * 16); } acc.resize((size_t)S * TH * 16);
  }

  // forward for one tile; optionally keeps records for backward
  void tileFwd(int tx, int ty, TLS& L, bool keep) {
    __m512 T[16], C[3][16]; for (int r = 0; r < 16; r++) { T[r] = _mm512_set1_ps(1); for (int c = 0; c < 3; c++) C[c][r] = _mm512_setzero_ps(); }
    static const __m512 ramp = _mm512_setr_ps(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
    const __m512 half = _mm512_set1_ps(-0.5f), one = _mm512_set1_ps(1), cut = _mm512_set1_ps(CUT); const __m512 px = _mm512_add_ps(ramp, _mm512_set1_ps(tx * 16 + 0.5f));
    __m512 OC[16], BG[3][16]; for (int r = 0; r < 16; r++) { size_t o = (size_t)(ty * 16 + r) * S + tx * 16; OC[r] = usePix ? _mm512_load_ps(&occ[o]) : _mm512_set1_ps(1e9f); for (int c = 0; c < 3; c++) BG[c][r] = usePix ? _mm512_load_ps(&bgi[c][o]) : _mm512_set1_ps(bg[c]); }
    L.hdr.clear(); size_t nr = 0; uint32_t a = tileStart[ty * TW + tx], b = tileStart[ty * TW + tx + 1]; unsigned alive = 0xffff;
    for (uint32_t s = a; s < b; s++) {
      const Proj& q = pr[slotG[s]]; float det = q.p00 * q.p11 - q.p01 * q.p01; float ey = std::sqrt(CUT * q.p00 / det);
      int y0 = std::max((int)std::floor(q.my - ey - 0.5f), ty * 16) - ty * 16, y1 = std::min((int)std::ceil(q.my + ey - 0.5f), ty * 16 + 15) - ty * 16; if (y0 > y1) continue;
      if (keep && L.rec.size() < nr + 16) L.rec.resize(std::max<size_t>(4096, 2 * (nr + 16)));
      __m512 dx = _mm512_sub_ps(px, _mm512_set1_ps(q.mx)), A = _mm512_mul_ps(_mm512_mul_ps(dx, dx), _mm512_set1_ps(q.p00)), o = _mm512_set1_ps(q.op); size_t r0 = nr; bool any = false;
      for (int r = y0; r <= y1; r++) {
        float dy = ty * 16 + r + 0.5f - q.my; __m512 r2 = _mm512_add_ps(_mm512_fmadd_ps(dx, _mm512_set1_ps(2 * q.p01 * dy), A), _mm512_set1_ps(q.p11 * dy * dy));
        __mmask16 m = _mm512_cmp_ps_mask(r2, cut, _CMP_LT_OQ); if (!(alive >> r & 1)) m = 0; if (usePix) m = _mm512_mask_cmp_ps_mask(m, OC[r], _mm512_set1_ps(q.z), _CMP_GT_OQ);
        __m512 al = _mm512_setzero_ps();
        if (m) { any = true; al = _mm512_maskz_mul_ps(m, o, expneg(_mm512_mul_ps(r2, half))); }
        if (keep) { L.rec[nr].al = al; L.rec[nr].T = T[r]; } nr++;
        if (m) { __m512 w = _mm512_mul_ps(T[r], al); for (int c = 0; c < 3; c++) C[c][r] = _mm512_fmadd_ps(w, _mm512_set1_ps(q.c[c]), C[c][r]); T[r] = _mm512_mul_ps(T[r], _mm512_sub_ps(one, al)); }
      }
      if (!any) { nr = r0; continue; }
      if (keep) L.hdr.push_back({s, (uint32_t)r0, y0, y1});
      if ((s & 15) == 0) { alive = 0; for (int r = 0; r < 16; r++) if (_mm512_cmp_ps_mask(T[r], _mm512_set1_ps(5e-4f), _CMP_GT_OQ)) alive |= 1u << r; if (!alive) break; }
    }
    for (int r = 0; r < 16; r++) { size_t o = (size_t)(ty * 16 + r) * S + tx * 16; for (int c = 0; c < 3; c++) _mm512_store_ps(&img[c][o], _mm512_fmadd_ps(T[r], BG[c][r], C[c][r])); _mm512_store_ps(&acc[o], _mm512_sub_ps(one, T[r])); }
  }
  void tileBwd(int tx, int ty, TLS& L) {
    static const __m512 ramp = _mm512_setr_ps(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
    const __m512 one = _mm512_set1_ps(1), px = _mm512_add_ps(ramp, _mm512_set1_ps(tx * 16 + 0.5f)); __m512 Sf[3][16], G[3][16]; __mmask16 cm = (tx * 16 + 16 <= W) ? 0xffff : (__mmask16)((1u << (W - tx * 16)) - 1);
    for (int r = 0; r < 16; r++) { size_t o = (size_t)(ty * 16 + r) * S + tx * 16; for (int c = 0; c < 3; c++) { Sf[c][r] = usePix ? _mm512_load_ps(&bgi[c][o]) : _mm512_set1_ps(bg[c]); G[c][r] = (ty * 16 + r < H) ? _mm512_maskz_load_ps(cm, &gimg[c][o]) : _mm512_setzero_ps(); } }
    for (size_t k = L.hdr.size(); k-- > 0;) {
      const Hdr& hd = L.hdr[k]; const Proj& q = pr[slotG[hd.slot]]; __m512 dx = _mm512_sub_ps(px, _mm512_set1_ps(q.mx)); const __m512 z = _mm512_setzero_ps(); __m512 gc[3] = {z, z, z}, go = z, sxx = z, sx = z, sw = z, col[3];
      for (int c = 0; c < 3; c++) col[c] = _mm512_set1_ps(q.c[c]); float sxy = 0, syy = 0, sy = 0;
      for (int r = hd.y0; r <= hd.y1; r++) {
        const Rec& rc = L.rec[hd.rec + r - hd.y0]; __mmask16 m = _mm512_cmp_ps_mask(rc.al, z, _CMP_GT_OQ); if (!m) continue; float dy = ty * 16 + r + 0.5f - q.my; __m512 w = _mm512_mul_ps(rc.al, rc.T), da = z, om = _mm512_sub_ps(one, rc.al); sw = _mm512_add_ps(sw, w);
        for (int c = 0; c < 3; c++) { gc[c] = _mm512_fmadd_ps(G[c][r], w, gc[c]); da = _mm512_fmadd_ps(G[c][r], _mm512_sub_ps(col[c], Sf[c][r]), da); Sf[c][r] = _mm512_fmadd_ps(rc.al, col[c], _mm512_mul_ps(om, Sf[c][r])); }
        __m512 h = _mm512_mul_ps(da, w); go = _mm512_add_ps(go, h); __m512 hx = _mm512_mul_ps(h, dx); sx = _mm512_add_ps(sx, hx); sxx = _mm512_fmadd_ps(hx, dx, sxx); float hs = _mm512_reduce_add_ps(h), hxs = _mm512_reduce_add_ps(hx); sy += hs * dy; syy += hs * dy * dy; sxy += hxs * dy; }
      SlotGrad& g = sg[hd.slot]; for (int c = 0; c < 3; c++) g.c[c] = _mm512_reduce_add_ps(gc[c]); g.o = _mm512_reduce_add_ps(go); g.g00 = -0.5f * _mm512_reduce_add_ps(sxx); g.g01 = -0.5f * sxy; g.g11 = -0.5f * syy; g.mx = -0.5f * _mm512_reduce_add_ps(sx); g.my = -0.5f * sy; g.w = _mm512_reduce_add_ps(sw); }
  }

  void render(const Params& P, const Cam& c) {
    project(P, c); sortDepth(); bin(c.w, c.h);
#pragma omp parallel for schedule(dynamic, 8)
    for (int t = 0; t < TW * TH; t++) if (on(t)) { _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON); tileFwd(t % TW, t / TW, tls[omp_get_thread_num()], false); }
  }
  // gimg must hold dL/dimg. Accumulates into G (must be zeroed) and pose gradient (tau, omega).
  void backward(const Cam& c, Params& G, double pose[6]) {
    sg.zero();
#pragma omp parallel for schedule(dynamic, 8)
    for (int t = 0; t < TW * TH; t++) if (on(t)) { _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON); TLS& L = tls[omp_get_thread_num()]; tileFwd(t % TW, t / TW, L, true); tileBwd(t % TW, t / TW, L); }
    double p0 = 0, p1 = 0, p2 = 0, p3 = 0, p4 = 0, p5 = 0, r0 = 0, r1 = 0, r2 = 0, r3 = 0, r4 = 0, r5 = 0;
#pragma omp parallel for schedule(static) reduction(+ : p0, p1, p2, p3, p4, p5, r0, r1, r2, r3, r4, r5)
    for (size_t k = 0; k < pr.size(); k++) {
      const Proj& q = pr[k]; SlotGrad s{}; int ns = (int)q.ns;
      for (int j = 0; j < ns; j++) { const SlotGrad& g = sg[slotOf[q.slot0 + j]]; for (int c = 0; c < 3; c++) s.c[c] += g.c[c]; s.o += g.o; s.g00 += g.g00; s.g01 += g.g01; s.g11 += g.g11; s.mx += g.mx; s.my += g.my; s.w += g.w; }
      size_t i = q.id; for (int c = 0; c < 3; c++) G.a[CR + c][i] += s.c[c]; G.a[OP][i] += s.o * (1 - q.op);
      float mx = -2 * (q.p00 * s.mx + q.p01 * s.my), my = -2 * (q.p01 * s.mx + q.p11 * s.my);
      float t00 = s.g00 * q.p00 + s.g01 * q.p01, t01 = s.g00 * q.p01 + s.g01 * q.p11, t10 = s.g01 * q.p00 + s.g11 * q.p01, t11 = s.g01 * q.p01 + s.g11 * q.p11;
      float c00 = -(q.p00 * t00 + q.p01 * t10), c01 = -(q.p00 * t01 + q.p01 * t11), c11 = -(q.p01 * t01 + q.p11 * t11);
      float dM[6], dV[6], dU[6]; for (int j = 0; j < 3; j++) { dM[j] = 2 * (c00 * q.M[j] + c01 * q.M[3 + j]); dM[3 + j] = 2 * (c01 * q.M[j] + c11 * q.M[3 + j]); }
      for (int j = 0; j < 3; j++) { G.a[S0 + j][i] += (dM[j] * q.V[j] + dM[3 + j] * q.V[3 + j]) * q.s[j]; dV[j] = dM[j] * q.s[j]; dV[3 + j] = dM[3 + j] * q.s[j]; }
      float dR[9]; for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) dR[3 * a + b] = q.U[a] * dV[b] + q.U[3 + a] * dV[3 + b];
      for (int r = 0; r < 2; r++) for (int a = 0; a < 3; a++) dU[3 * r + a] = dV[3 * r] * q.R[3 * a] + dV[3 * r + 1] * q.R[3 * a + 1] + dV[3 * r + 2] * q.R[3 * a + 2];
      float dJ00 = 0, dJ02 = 0, dJ11 = 0, dJ12 = 0; for (int a = 0; a < 3; a++) { dJ00 += dU[a] * c.R[a]; dJ02 += dU[a] * c.R[6 + a]; dJ11 += dU[3 + a] * c.R[3 + a]; dJ12 += dU[3 + a] * c.R[6 + a]; }
      float iz = 1 / q.z, x = q.xc[0], y = q.xc[1], iz2 = iz * iz; float gx = mx * c.fx * iz - dJ02 * c.fx * iz2, gy = my * c.fy * iz - dJ12 * c.fy * iz2;
      float gz = -(mx * c.fx * x + my * c.fy * y) * iz2 - (dJ00 * c.fx + dJ11 * c.fy) * iz2 + 2 * (dJ02 * c.fx * x + dJ12 * c.fy * y) * iz2 * iz;
      for (int a = 0; a < 3; a++) G.a[PX + a][i] += c.R[a] * gx + c.R[3 + a] * gy + c.R[6 + a] * gz;
      if (imp && s.w > 0) { (*imp)[i] += s.w; (*vis)[i] += 1; (*gacc)[i] += std::sqrt(mx * mx + my * my); }
      { double u0 = y * gz - q.z * gy, u1 = q.z * gx - x * gz, u2 = x * gy - y * gx; r0 += q.rs * gx; r1 += q.rs * gy; r2 += q.rs * gz; r3 += q.rs * u0; r4 += q.rs * u1; r5 += q.rs * u2; }
      p0 += gx; p1 += gy; p2 += gz; float A[9], dW[9]; float J00 = c.fx * iz, J02 = -c.fx * x * iz2, J11 = c.fy * iz, J12 = -c.fy * y * iz2;
      for (int a = 0; a < 3; a++) { dW[a] = J00 * dU[a]; dW[3 + a] = J11 * dU[3 + a]; dW[6 + a] = J02 * dU[a] + J12 * dU[3 + a]; }
      for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) A[3 * a + b] = c.R[3 * a] * dW[3 * b] + c.R[3 * a + 1] * dW[3 * b + 1] + c.R[3 * a + 2] * dW[3 * b + 2];
      p3 += y * gz - q.z * gy + A[5] - A[7]; p4 += q.z * gx - x * gz + A[6] - A[2]; p5 += x * gy - y * gx + A[1] - A[3];
      pushQuat(q, dR, G, i);
    }
    pose[0] = p0; pose[1] = p1; pose[2] = p2; pose[3] = p3; pose[4] = p4; pose[5] = p5; pose2[0] = r0; pose2[1] = r1; pose2[2] = r2; pose2[3] = r3; pose2[4] = r4; pose2[5] = r5;
  }
  const Params* Pq = nullptr;
  void pushQuat(const Proj&, const float* D, Params& G, size_t i) {
    float w = Pq->a[QW][i], x = Pq->a[QX][i], y = Pq->a[QY][i], z = Pq->a[QZ][i], in = 1 / std::sqrt(w * w + x * x + y * y + z * z); w *= in; x *= in; y *= in; z *= in;
    float gw = 2 * (-z * D[1] + y * D[2] + z * D[3] - x * D[5] - y * D[6] + x * D[7]);
    float gx = 2 * (y * D[1] + z * D[2] + y * D[3] - 2 * x * D[4] - w * D[5] + z * D[6] + w * D[7] - 2 * x * D[8]);
    float gy = 2 * (-2 * y * D[0] + x * D[1] + w * D[2] + x * D[3] + z * D[5] - w * D[6] + z * D[7] - 2 * y * D[8]);
    float gz = 2 * (-2 * z * D[0] - w * D[1] + x * D[2] + w * D[3] - 2 * z * D[4] + y * D[5] + x * D[6] + y * D[7]);
    float d = gw * w + gx * x + gy * y + gz * z; G.a[QW][i] += (gw - d * w) * in; G.a[QX][i] += (gx - d * x) * in; G.a[QY][i] += (gy - d * y) * in; G.a[QZ][i] += (gz - d * z) * in;
  }
};
