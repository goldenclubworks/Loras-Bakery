// Short 2K refinement of a trained model: few super-resolved views at 2x + normal video frames at 1x, split where detail is missing, drop what is never seen.
// usage: refine in.bin ref.bin out.bin steps occ|- cap
#include "gs.hpp"
#include "loss.hpp"
struct View { int w, h, kind; float ext; Cam cam; float gain[3], off[3], sigma; std::vector<uint8_t> px[3], act, wt; float m[6] = {0}, v[6] = {0}; int n = 0; };
static void rd(FILE* f, void* p, size_t n) { if (fread(p, 1, n, f) != n) { fprintf(stderr, "short read\n"); exit(1); } }
int main(int argc, char** argv) {
  auto E = [](const char* k, double d) { const char* s = getenv(k); return s ? atof(s) : d; };
  Params P, G, M, V; { FILE* g = fopen(argv[1], "rb"); uint64_t n; rd(g, &n, 8); for (Params* q : {&P, &G, &M, &V}) q->resize(n); for (auto& v : P.a) rd(g, v.p, 4 * n); fclose(g); } M.zero(); V.zero();
  FILE* f = fopen(argv[2], "rb"); int NV; float extent; rd(f, &NV, 4); rd(f, &extent, 4); std::vector<View> im(NV); std::vector<int> hi, lo, te;
  for (int i = 0; i < NV; i++) { View& I = im[i]; rd(f, &I.w, 12); rd(f, I.cam.R, 36); rd(f, I.cam.t, 12); rd(f, &I.cam.fx, 16); rd(f, I.gain, 12); rd(f, I.off, 12); rd(f, &I.sigma, 4); I.cam.w = I.w; I.cam.h = I.h; I.act.resize((size_t)((I.w + 15) / 16) * ((I.h + 15) / 16)); rd(f, I.act.data(), I.act.size()); I.wt = I.act; for (auto& a : I.act) a = a > 0; for (auto& p : I.px) { p.resize((size_t)I.w * I.h); rd(f, p.data(), p.size()); } (I.kind == 2 ? hi : I.kind == 1 ? lo : te).push_back(i); } fclose(f);
  const int steps = atoi(argv[4]); const size_t cap = atol(argv[6]); Renderer R; R.Pq = &P; Loss L; Renderer::Occ oz{}; bool occ = argv[5][0] != '-'; if (occ) { float* q = &oz.cx; char* s = argv[5]; for (int i = 0; i < 13; i++) { char* e; q[i] = strtof(s, &e); s = *e ? e + 1 : e; } }
  std::mt19937 rng(3); std::uniform_real_distribution<float> U(0, 1); AVec<float> gt[3], o, go, tmp; std::vector<float> imp(P.n, 0), gacc(P.n, 0), vis(P.n, 0), minS(P.n), pxs(P.n); double t0 = omp_get_wtime();
  auto pixSize = [&]() { minS.resize(P.n); pxs.resize(P.n);
#pragma omp parallel for schedule(static)
    for (size_t i = 0; i < P.n; i++) { float b = 1e9f; for (int k : hi) { const Cam& c = im[k].cam; float X[3]; for (int a = 0; a < 3; a++) X[a] = c.R[3 * a] * P.a[PX][i] + c.R[3 * a + 1] * P.a[PY][i] + c.R[3 * a + 2] * P.a[PZ][i] + c.t[a]; if (X[2] < .05f || X[2] / c.fx > b) continue; float u = X[0] / X[2] * c.fx + c.cx, v = X[1] / X[2] * c.fy + c.cy; if (u > 0 && v > 0 && u < c.w && v < c.h) b = X[2] / c.fx; } pxs[i] = b; minS[i] = b > 1e8f ? -12.f : std::log(.3f * b); } }; pixSize();
  auto load = [&](const View& I) { int S = (I.w + 15) / 16 * 16, HH = (I.h + 15) / 16 * 16; for (int c = 0; c < 3; c++) { gt[c].resize((size_t)S * HH);
#pragma omp parallel for
      for (int y = 0; y < I.h; y++) for (int x = 0; x < I.w; x++) gt[c][(size_t)y * S + x] = I.px[c][(size_t)y * I.w + x] / 255.f; } return S; };
  auto fwd = [&](View& I, bool rnd) { float oc[3] = {.5f, .5f, .5f}; if (rnd) for (float& b : oc) b = U(rng); for (float& b : R.bg) b = rnd ? U(rng) : .5f; if (occ) R.fillOcc(oz, I.cam, oc); R.TW = (I.w + 15) / 16; R.TH = (I.h + 15) / 16; R.act = I.act; R.setActive(); R.render(P, I.cam); };
  // prediction in o: blur + exposure, inactive tiles = ground truth
  auto shade = [&](View& I, int ch, int S, const Blur* B) { size_t n = (size_t)S * I.h; o.resize(n); const float* s = R.img[ch].p; float g = std::exp(I.gain[ch]), of = I.off[ch];
#pragma omp parallel for
    for (int y = 0; y < I.h; y++) for (int x = 0; x < I.w; x++) { size_t k = (size_t)y * S + x; if (!I.act[(size_t)(y >> 4) * R.TW + (x >> 4)]) R.img[ch][k] = (gt[ch][k] - of) / g; }
    if (B) { tmp.resize(n); B->run(s, tmp.p, I.w, I.h, S); s = tmp.p; }
#pragma omp parallel for
    for (int y = 0; y < I.h; y++) for (int x = 0; x < I.w; x++) { size_t k = (size_t)y * S + x; o[k] = s[k] * g + of; } };
  auto eval = [&](const char* tag) { for (auto* set : {&te, &hi}) { double ps = 0, ss = 0, bn[2] = {0, 0}; int cnt = 0; for (size_t q = 0; q < set->size(); q += set == &hi ? 4 : 1) { View& I = im[(*set)[q]]; int S = load(I); fwd(I, false); size_t na = 0; for (auto a : I.act) na += a; double tot = I.w * (double)I.h, fr = na * 256. / tot, mse = 0, l1 = 0, s = 0, e[2][2] = {{0}}; std::unique_ptr<Blur> B; if (I.sigma > .25f) B.reset(new Blur(I.sigma, std::max(1, (int)std::ceil(2.7f * I.sigma)))); for (int c = 0; c < 3; c++) { shade(I, c, S, B.get()); for (int y = 0; y < I.h; y++) for (int x = 0; x < I.w; x++) { double d = std::min(1.f, std::max(0.f, o[(size_t)y * S + x])) - gt[c][(size_t)y * S + x]; mse += d * d; } L.channel(o.p, gt[c].p, nullptr, I.w, I.h, S, .2f, 1, l1, s); if (c == 1) for (int y = 1; y < I.h - 1; y++) for (int x = 1; x < I.w - 1; x++) if (I.act[(size_t)(y >> 4) * R.TW + (x >> 4)]) { size_t k = (size_t)y * S + x; float a = 4 * o[k] - o[k - 1] - o[k + 1] - o[k - S] - o[k + S], b = 4 * gt[1][k] - gt[1][k - 1] - gt[1][k + 1] - gt[1][k - S] - gt[1][k + S]; e[0][0] += a * a; e[0][1] += b * b; } }
        ps += -10 * log10(mse / (3 * tot * fr)); ss += 1 - (1 - s / (3 * tot)) / fr; bn[0] += std::sqrt(e[0][0] / e[0][1]); cnt++; } if (cnt) printf("%s %s: PSNR %.2f SSIM %.4f Feinschaerfe %.2f (%d Bilder)\n", tag, set == &te ? "ungesehen 1x" : "2K", ps / cnt, ss / cnt, bn[0] / cnt, cnt); } fflush(stdout); };
  auto save = [&](const char* fn) { FILE* g = fopen(fn, "wb"); uint64_t n = P.n; fwrite(&n, 8, 1, g); for (auto& v : P.a) fwrite(v.p, 4, n, g); fclose(g); };
  eval("vorher");
  { R.imp = &imp; R.gacc = &gacc; R.vis = &vis; std::vector<float> best(P.n, 0), last; for (auto* set : {&hi, &lo}) for (size_t q = 0; q < set->size(); q += set == &hi ? 1 : 2) { View& I = im[(*set)[q]]; last = imp; fwd(I, false); for (auto& g : R.gimg) memset(g.p, 0, g.size() * 4); G.zero(); double ps[6]; R.backward(I.cam, G, ps); float a = I.kind == 2 ? .25f : 1.f; for (size_t i = 0; i < P.n; i++) best[i] = std::max(best[i], a * (imp[i] - last[i])); }
    size_t m = 0; for (size_t i = 0; i < P.n; i++) if (best[i] > (float)E("SEEN", .15)) { for (auto& v : P.a) v[m] = v[i]; m++; } printf("sichtbar %zu von %zu (%.0fs)\n", m, P.n, omp_get_wtime() - t0); for (Params* q : {&P, &G, &M, &V}) q->resize(m); M.zero(); V.zero(); imp.assign(m, 0); gacc.assign(m, 0); vis.assign(m, 0); pixSize(); eval("ausgeduennt"); }
  std::vector<int> ph, pl; double eL = 0; int eN = 0; R.imp = &imp; R.gacc = &gacc; R.vis = &vis; const float lam = E("LAM", .3);
  for (int it = 1; it <= steps; it++) {
    bool two = !hi.empty() && (it % 3 != 0 || lo.empty()); auto &pq = two ? ph : pl, &src = two ? hi : lo; if (pq.empty()) { pq = src; std::shuffle(pq.begin(), pq.end(), rng); } View& I = im[pq.back()]; pq.pop_back();
    double prog = (double)it / steps; int S = load(I); size_t n = (size_t)S * I.h; fwd(I, true); std::unique_ptr<Blur> B; float sg = I.sigma; if (I.kind == 1) { const float e = (float)E("SOFT", 1.3); Blur Q(e, 4); for (auto& g : gt) { tmp.resize(n); Q.run(g.p, tmp.p, I.w, I.h, S); memcpy(g.p, tmp.p, n * 4); } sg = std::sqrt(sg * sg + e * e); } if (sg > .25f) B.reset(new Blur(sg, std::max(1, (int)std::ceil(2.7f * sg)))); double na = 0; for (auto a : I.wt) na += a / 255.; const float norm = (float)((I.kind == 1 ? E("LOW", .5) : 1.) / (3. * 256 * na)); double l1 = 0, ss = 0; go.resize(n);
    for (int c = 0; c < 3; c++) { shade(I, c, S, B.get()); L.channel(o.p, gt[c].p, go.p, I.w, I.h, S, lam, norm, l1, ss); float g = std::exp(I.gain[c]);
#pragma omp parallel for
      for (int y = 0; y < I.h; y++) for (int x = 0; x < I.w; x++) go[(size_t)y * S + x] *= g * I.wt[(size_t)(y >> 4) * R.TW + (x >> 4)] / 255.f;
      if (B) B->run(go.p, R.gimg[c].p, I.w, I.h, S); else memcpy(R.gimg[c].p, go.p, n * 4); }
    eL += norm * l1; eN++; G.zero(); double pose[6]; R.backward(I.cam, G, pose);
    const float d = (float)std::pow(.08, prog), xl = (float)(E("XL", 1e-5) * extent) * d; const float lr[NP] = {xl, xl, xl, 5e-3f * d, 5e-3f * d, 5e-3f * d, 2e-3f * d, 2e-3f * d, 2e-3f * d, 2e-3f * d, 2e-2f * d, 4e-3f * d, 4e-3f * d, 4e-3f * d}; const double b1 = 1 - std::pow(.9, it), b2 = 1 - std::pow(.99, it); const int64_t N = P.n;
#pragma omp parallel for schedule(static)
    for (int64_t blk = 0; blk < (N + 4095) / 4096; blk++) { int64_t a = blk * 4096, b = std::min(N, a + 4096);
      for (int p = 0; p < NP; p++) { float *x = P.a[p].p, *g = G.a[p].p, *m = M.a[p].p, *v = V.a[p].p, l = lr[p] / (float)b1, i2 = 1.f / (float)b2;
#pragma omp simd
        for (int64_t i = a; i < b; i++) { m[i] = .9f * m[i] + .1f * g[i]; v[i] = .99f * v[i] + .01f * g[i] * g[i]; x[i] -= l * m[i] / (std::sqrt(v[i] * i2) + 1e-12f); } }
      for (int64_t i = a; i < b; i++) { for (int k = 0; k < 3; k++) P.a[CR + k][i] = std::min(1.f, std::max(0.f, P.a[CR + k][i])); float* s[3] = {&P.a[S0][i], &P.a[S1][i], &P.a[S2][i]}; for (auto q : s) *q = std::max(*q, minS[i]); int h = 0; for (int k = 1; k < 3; k++) if (*s[k] > *s[h]) h = k; *s[h] = std::min(*s[h], std::max(*s[(h + 1) % 3], *s[(h + 2) % 3]) + 2.08f); } }
    { I.n++; double c1 = 1 - std::pow(.9, I.n), c2 = 1 - std::pow(.99, I.n), st[6]; for (int k = 0; k < 6; k++) { I.m[k] = .9f * I.m[k] + .1f * (float)pose[k]; I.v[k] = .99f * I.v[k] + .01f * (float)(pose[k] * pose[k]); st[k] = -(k < 3 ? 2e-5 * extent : 2e-5) * d * (I.m[k] / c1) / (std::sqrt(I.v[k] / c2) + 1e-20); }
      double w[3] = {st[3], st[4], st[5]}; Cam& c = I.cam; for (int j = 0; j < 4; j++) { float* q[3]; for (int a = 0; a < 3; a++) q[a] = j < 3 ? &c.R[3 * a + j] : &c.t[a]; double x = *q[0], y = *q[1], z = *q[2]; *q[0] = x + w[1] * z - w[2] * y; *q[1] = y + w[2] * x - w[0] * z; *q[2] = z + w[0] * y - w[1] * x; } for (int a = 0; a < 3; a++) c.t[a] += st[a]; }
    const int every = std::max(20, steps / 10);
    if (it % every == 0 && prog < .72) {  // move splats from where nobody sees them to where detail is missing
      std::vector<uint32_t> dead, cand; for (size_t i = 0; i < P.n; i++) { if (vis[i] > 0 && imp[i] / vis[i] < .02f) dead.push_back(i); float s = std::exp(std::max({P.a[S0][i], P.a[S1][i], P.a[S2][i]})); if (vis[i] > 2 && s > 1.1f * pxs[i] && sigm(P.a[OP][i]) > .1f) cand.push_back(i); }
      auto sc = [&](uint32_t i) { return gacc[i] / vis[i]; }; size_t want = std::min<size_t>(cand.size(), (size_t)(E("SPLIT", .12) * P.n)); size_t add = P.n < cap ? std::min(cap - P.n, want > dead.size() ? want - dead.size() : 0) : 0; want = std::min(want, dead.size() + add);
      std::nth_element(cand.begin(), cand.begin() + (want ? want - 1 : 0), cand.end(), [&](uint32_t a, uint32_t b) { return sc(a) > sc(b); }); size_t old = P.n; for (Params* q : {&P, &G, &M, &V}) q->resize(old + add); for (size_t k = 0; k < add; k++) dead.push_back(old + k);
      for (size_t k = 0; k < want; k++) { uint32_t i = cand[k], t = dead[k]; if (t < old && t == i) continue; int h = 0; for (int a = 1; a < 3; a++) if (P.a[S0 + a][i] > P.a[S0 + h][i]) h = a; float w = P.a[QW][i], x = P.a[QX][i], y = P.a[QY][i], z = P.a[QZ][i], in = 1 / std::sqrt(w * w + x * x + y * y + z * z); w *= in; x *= in; y *= in; z *= in; float ax[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)}, {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)}, {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)}}; float s = std::exp(P.a[S0 + h][i]); for (int p = 0; p < NP; p++) { P.a[p][t] = P.a[p][i]; M.a[p][t] = V.a[p][t] = 0; M.a[p][i] = 0; } for (int a = 0; a < 3; a++) { P.a[PX + a][t] += .55f * s * ax[h][a]; P.a[PX + a][i] -= .55f * s * ax[h][a]; } P.a[S0 + h][t] = P.a[S0 + h][i] = std::log(.62f * s); }
      printf("  %4.0fs Schritt %d: %zu geteilt, %zu ungenutzt, N %zu, L1 %.4f\n", omp_get_wtime() - t0, it, want, dead.size() - add, P.n, eL / eN); fflush(stdout); eL = 0; eN = 0; imp.assign(P.n, 0); gacc.assign(P.n, 0); vis.assign(P.n, 0); pixSize(); }
  }
  R.imp = nullptr; eval("nachher"); if (argv[3][0] != '/') save(argv[3]); printf("fertig %.0fs N %zu\n", omp_get_wtime() - t0, P.n);
}
