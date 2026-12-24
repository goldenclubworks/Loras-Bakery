// 3DGS-MCMC style trainer on CPU. SH degree 0 only, because .splat stores a single RGB per splat.
#include "gs.hpp"
#include <map>
struct Image { std::string name; Cam cam; std::vector<uint8_t> px[3]; float gain[3] = {0, 0, 0}, off[3] = {0, 0, 0}, sigma = 0; float m[13] = {0}, v[13] = {0}; int steps = 0; bool test = false; };
static void rd(FILE* f, void* p, size_t n) { if (fread(p, 1, n, f) != n) { fprintf(stderr, "short read\n"); exit(1); } }

struct Blur {  // separable gaussian on padded planar images, zero padding => self adjoint
  int rad; std::vector<float> k;
  Blur(float s, int r) : rad(r), k(2 * r + 1) { float t = 0; for (int i = -r; i <= r; i++) t += k[i + r] = std::exp(-0.5f * i * i / (s * s)); for (auto& x : k) x /= t; }
  void run(const float* a, float* d, int w, int h, int S) const {
#pragma omp parallel
    { std::vector<float> buf(w + 2 * rad + 32, 0.f); float* t = buf.data() + rad;
#pragma omp for schedule(static)
      for (int y = 0; y < h; y++) { std::fill(t, t + w, 0.f);
        for (int j = std::max(-rad, -y); j <= std::min(rad, h - 1 - y); j++) { const float c = k[j + rad]; const float* s = a + (size_t)(y + j) * S;
#pragma omp simd
          for (int x = 0; x < w; x++) t[x] += c * s[x]; }
        float* o = d + (size_t)y * S; std::fill(o, o + w, 0.f);
        for (int j = -rad; j <= rad; j++) { const float c = k[j + rad]; const float* s = t + j;
#pragma omp simd
          for (int x = 0; x < w; x++) o[x] += c * s[x]; } } }
  }
};

struct Loss {
  AVec<float> y, b[8], gE[3], out; Blur B{1.5f, 5};
  // x: prediction, returns mean L1 and mean SSIM for the channel, writes dL/dx to g (already scaled by norm)
  void channel(const float* x, const float* y, float* g, int w, int h, int S, float lam, float norm, double& l1, double& ss) {
    size_t n = (size_t)S * h; for (auto& v : b) v.resize(n); for (auto& v : gE) v.resize(n);
#pragma omp parallel for schedule(static)
    for (int r = 0; r < h; r++) { size_t o = (size_t)r * S;
#pragma omp simd
      for (int i = 0; i < w; i++) { b[5][o + i] = x[o + i] * x[o + i]; b[6][o + i] = y[o + i] * y[o + i]; b[7][o + i] = x[o + i] * y[o + i]; } }
    B.run(x, b[0].p, w, h, S); B.run(y, b[1].p, w, h, S); B.run(b[5].p, b[2].p, w, h, S); B.run(b[6].p, b[3].p, w, h, S); B.run(b[7].p, b[4].p, w, h, S);
    const float C1 = 1e-4f, C2 = 9e-4f; double sl = 0, sss = 0;
#pragma omp parallel for schedule(static) reduction(+ : sl, sss)
    for (int r = 0; r < h; r++) { size_t o = (size_t)r * S; float a = 0, c = 0;
#pragma omp simd reduction(+ : a, c)
      for (int i = 0; i < w; i++) { float mx = b[0][o + i], my = b[1][o + i], sx = b[2][o + i] - mx * mx, sy = b[3][o + i] - my * my, sxy = b[4][o + i] - mx * my;
        float A1 = 2 * mx * my + C1, A2 = 2 * sxy + C2, B1 = mx * mx + my * my + C1, B2 = sx + sy + C2, iB = 1 / (B1 * B2), s = A1 * A2 * iB; c += s; a += std::fabs(x[o + i] - y[o + i]);
        float dxx = -s / B2, dxy = 2 * A1 * iB; gE[1][o + i] = dxx; gE[2][o + i] = dxy; gE[0][o + i] = 2 * my * A2 * iB - 2 * mx * s / B1 - 2 * mx * dxx - my * dxy; }
      sl += a; sss += c; }
    l1 += sl; ss += sss; if (!g) return;
    for (int k = 0; k < 3; k++) B.run(gE[k].p, b[k].p, w, h, S);
#pragma omp parallel for schedule(static)
    for (int r = 0; r < h; r++) { size_t o = (size_t)r * S;
#pragma omp simd
      for (int i = 0; i < w; i++) { float d = x[o + i] - y[o + i]; g[o + i] = norm * ((1 - lam) * (d > 0 ? 1.f : (d < 0 ? -1.f : 0.f)) - lam * (b[0][o + i] + 2 * x[o + i] * b[1][o + i] + y[o + i] * b[2][o + i])); } }
  }
};
static void savePly(const Params& P, const std::string& fn) { FILE* f = fopen(fn.c_str(), "wb"); uint64_t n = P.n; fwrite(&n, 8, 1, f); for (auto& v : P.a) fwrite(v.p, 4, n, f); fclose(f); }

int main(int argc, char** argv) {
  std::map<std::string, std::string> A; for (int i = 1; i + 1 < argc; i += 2) A[argv[i]] = argv[i + 1]; auto F = [&](const char* k, double d) { return A.count(k) ? atof(A[k].c_str()) : d; };
  std::string data = A["--data"], out = A["--out"]; const int iters = (int)F("--iters", 20000), cap = (int)F("--cap", 300000), test = (int)F("--test", 16); const float lam = (float)F("--ssim", 0.2), opReg = (float)F("--opreg", 0.01), scReg = (float)F("--screg", 0.01), aniso = std::log((float)F("--aniso", 8)); const float roiW = (float)F("--roiw", 3); const double tmax = F("--minutes", 1e9) * 60;
  Renderer::Occ oz{}; bool hasOcc = A.count("--occ"); if (hasOcc) { float* q = &oz.cx; const char* s = A["--occ"].c_str(); for (int i = 0; i < 13; i++) { char* e; q[i] = strtof(s, &e); s = *e ? e + 1 : e; } }
  const int start = (int)F("--start", 0);
  FILE* f = fopen(data.c_str(), "rb"); if (!f) { perror("data"); return 1; } int hd[4]; rd(f, hd, 16); int NI = hd[0], W = hd[1], H = hd[2], N0 = hd[3]; float extent; rd(f, &extent, 4); std::vector<Image> im(NI);
  for (int i = 0; i < NI; i++) { Image& I = im[i]; char nm[64]; rd(f, nm, 64); I.name = nm; rd(f, I.cam.R, 36); rd(f, I.cam.t, 12); rd(f, &I.cam.fx, 16); rd(f, &I.sigma, 4); I.cam.w = W; I.cam.h = H; std::vector<uint8_t> t((size_t)W * H * 3); rd(f, t.data(), t.size()); for (int c = 0; c < 3; c++) { I.px[c].resize((size_t)W * H); for (size_t k = 0; k < (size_t)W * H; k++) I.px[c][k] = t[3 * k + c]; } I.test = test > 0 && i % test == test / 2; }
  std::vector<float> pts((size_t)N0 * 7); rd(f, pts.data(), pts.size() * 4); fclose(f);
  Params P, G, M, V; for (Params* q : {&P, &G, &M, &V}) q->resize(N0); M.zero(); V.zero(); std::mt19937 rng(7);
  for (int i = 0; i < N0; i++) { for (int k = 0; k < 3; k++) { P.a[PX + k][i] = pts[7 * i + k]; P.a[CR + k][i] = pts[7 * i + 3 + k]; P.a[S0 + k][i] = std::log(std::max(1e-5f, pts[7 * i + 6] * (float)F("--initscale", 0.4))); } P.a[QW][i] = 1; P.a[QX][i] = P.a[QY][i] = P.a[QZ][i] = 0; P.a[OP][i] = 0; }
  if (A.count("--init")) { FILE* g = fopen(A["--init"].c_str(), "rb"); uint64_t n; if (!g) { perror("init"); return 1; } rd(g, &n, 8); for (Params* q : {&P, &G, &M, &V}) q->resize(n); M.zero(); V.zero(); for (auto& v : P.a) rd(g, v.p, 4 * n); fclose(g); printf("init from %zu splats\n", (size_t)n); }
  if (A.count("--cams")) { FILE* g = fopen(A["--cams"].c_str(), "r"); char nm[64]; int te, w, h, k = 0; while (g && k < NI && fscanf(g, "%63s %d %d %d", nm, &te, &w, &h) == 4) { Image& I = im[k++]; float* q = &I.cam.fx; for (int i = 0; i < 4; i++) if (fscanf(g, "%f", q + i) != 1) return 1; for (float& x : I.cam.R) if (fscanf(g, "%f", &x) != 1) return 1; for (float& x : I.cam.t) if (fscanf(g, "%f", &x) != 1) return 1; for (int i = 0; i < 3; i++) if (fscanf(g, "%f %f", &I.gain[i], &I.off[i]) != 2) return 1; if (fscanf(g, "%f", &I.sigma) != 1) return 1; } if (g) fclose(g); printf("loaded %d cams\n", k); }
  Renderer R; R.Pq = &P; Loss L; AVec<float> gt[3], bl[3], o, go, one, bone; std::vector<int> perm; double t0 = omp_get_wtime(), eL = 0, eS = 0, eP = 0; int eN = 0; AVec<float> minS; auto calcMin = [&]() { minS.resize(P.n);
#pragma omp parallel for schedule(static)
    for (size_t i = 0; i < P.n; i++) { float best = 1e9f; for (int k = 0; k < NI; k += 3) { const Cam& c = im[k].cam; float z = c.R[6] * P.a[PX][i] + c.R[7] * P.a[PY][i] + c.R[8] * P.a[PZ][i] + c.t[2]; if (z < 0.05f || z / c.fx > best) continue; float x = c.R[0] * P.a[PX][i] + c.R[1] * P.a[PY][i] + c.R[2] * P.a[PZ][i] + c.t[0], y = c.R[3] * P.a[PX][i] + c.R[4] * P.a[PY][i] + c.R[5] * P.a[PZ][i] + c.t[1]; if (std::fabs(x / z * c.fx) < 0.55f * W && std::fabs(y / z * c.fy) < 0.55f * H) best = z / c.fx; } minS[i] = best > 1e8f ? 1e-5f : std::log(0.25f * best); if (best > 1e8f) minS[i] = -12; } }; calcMin();
  auto loadGT = [&](const Image& I, int lv, Cam& c) { c = I.cam; int s = 1 << lv; c.w = W / s; c.h = H / s; c.fx /= s; c.fy /= s; c.cx /= s; c.cy /= s; int S = (c.w + 15) / 16 * 16, HH = (c.h + 15) / 16 * 16; for (auto& v : gt) v.resize((size_t)S * HH);
#pragma omp parallel for collapse(2)
    for (int ch = 0; ch < 3; ch++) for (int y = 0; y < c.h; y++) { float* d = &gt[ch][(size_t)y * S]; float q = 1.f / (255.f * s * s); for (int x = 0; x < c.w; x++) { int a = 0; for (int j = 0; j < s; j++) for (int k = 0; k < s; k++) a += I.px[ch][(size_t)(y * s + j) * W + x * s + k]; d[x] = a * q; } } return S; };
  auto eval = [&](int it) { double sp = 0, sss = 0; int n = 0; for (auto& I : im) { if (!I.test) continue; Cam c; int S = loadGT(I, 0, c); for (float& b : R.bg) b = 0.5f; if (hasOcc) R.fillOcc(oz, c, R.bg); R.render(P, c); double best = -1, bs = 0; size_t np = (size_t)W * H; for (float sg : {0.f, .6f, .9f, 1.3f, 1.8f, 2.5f}) { double mse = 0, ss = 0; for (int ch = 0; ch < 3; ch++) { const float* x = R.img[ch].p; o.resize((size_t)S * H); if (sg > 0) { Blur(sg, (int)ceil(3 * sg)).run(x, o.p, W, H, S); } else for (int y = 0; y < H; y++) memcpy(&o[(size_t)y * S], x + (size_t)y * S, W * 4); double sx = 0, sy = 0, sxx = 0, sxy = 0; for (int y = 0; y < H; y++) for (int k = 0; k < W; k++) { double a = o[(size_t)y * S + k], b = gt[ch][(size_t)y * S + k]; sx += a; sy += b; sxx += a * a; sxy += a * b; } double g = (sxy - sx * sy / np) / (sxx - sx * sx / np), b = (sy - g * sx) / np, l = 0; for (int y = 0; y < H; y++) for (int k = 0; k < W; k++) { float& a = o[(size_t)y * S + k]; a = a * g + b; double d = a - gt[ch][(size_t)y * S + k]; l += d * d; } mse += l / np / 3; double l1 = 0; L.channel(o.p, gt[ch].p, nullptr, W, H, S, lam, 1, l1, ss); } double psnr = -10 * log10(mse); if (psnr > best) { best = psnr; bs = ss / np / 3; } } sp += best; sss += bs; n++; } if (n) printf("[eval] it %d holdout PSNR %.2f dB SSIM %.4f (%d imgs)\n", it, sp / n, sss / n, n); fflush(stdout); };
  auto saveCams = [&]() {
FILE* g = fopen((out + ".cams").c_str(), "w"); for (auto& I : im) { fprintf(g, "%s %d %d %d %.8g %.8g %.8g %.8g", I.name.c_str(), I.test, W, H, I.cam.fx, I.cam.fy, I.cam.cx, I.cam.cy); for (float x : I.cam.R) fprintf(g, " %.9g", x); for (float x : I.cam.t) fprintf(g, " %.9g", x); for (int k = 0; k < 3; k++) fprintf(g, " %.5g %.5g", I.gain[k], I.off[k]); fprintf(g, " %.4g\n", I.sigma); } fclose(g); };
  std::vector<int> train; for (int i = 0; i < NI; i++) if (!im[i].test) train.push_back(i);
  printf("%d images %dx%d (%zu train), %d init points, extent %.3f\n", NI, W, H, train.size(), N0, extent);
  const int refineEnd = (int)(iters * F("--densend", 0.8)); double prog0 = 0; double tTrain0 = omp_get_wtime(); int it = 0;
  for (it = start + 1; it <= iters; it++) {
    double prog = std::max((double)it / iters, (double)start / iters + (1 - (double)start / iters) * (omp_get_wtime() - tTrain0) / tmax); if (prog >= 1) break; (void)prog0;
    if (perm.empty()) { perm = train; std::shuffle(perm.begin(), perm.end(), rng); std::vector<float> s; for (int i : train) s.push_back(im[i].sigma * im[i].sigma); std::nth_element(s.begin(), s.begin() + s.size() / 10, s.end()); float q = s[s.size() / 10]; for (int i : train) im[i].sigma = std::sqrt(std::max(0.f, im[i].sigma * im[i].sigma - q)); }
    double tI = omp_get_wtime(); static double tm[4]; if (getenv("PROF") && it % 100 == 0) { printf("ms: load+fwd %.0f loss %.0f bwd %.0f all %.0f slots %zu\n", tm[0] * 10, tm[1] * 10, tm[2] * 10, (tI - tm[3]) * 10, R.sg.size()); fflush(stdout); tm[0] = tm[1] = tm[2] = 0; tm[3] = tI; }
    Image& I = im[perm.back()]; perm.pop_back(); int lv = it < 0.04 * iters ? 2 : it < 0.15 * iters ? 1 : 0; Cam c; int S = loadGT(I, lv, c); int w = c.w, h = c.h; { std::uniform_real_distribution<float> U(0, 1); for (float& b : R.bg) b = U(rng); float oc[3]; for (float& b : oc) b = U(rng); if (hasOcc) R.fillOcc(oz, c, oc); } R.render(P, c); double tR = omp_get_wtime(); tm[0] += tR - tI; size_t n = (size_t)S * h; float sg = I.sigma / (1 << lv); bool doB = sg > 0.25f; std::unique_ptr<Blur> B; float gs = 0; double gg[3], gb[3], l1 = 0, ss = 0, mse = 0; float norm = 1.f / (3.f * w * h);
    if (doB) { B.reset(new Blur(sg, std::max(1, (int)std::ceil(2.7f * sg)))); one.resize(n); bone.resize(n); for (size_t i = 0; i < n; i++) one[i] = 1; B->run(one.p, bone.p, w, h, S); }
    o.resize(n); go.resize(n);
    for (int ch = 0; ch < 3; ch++) { bl[ch].resize(n); float* b = R.img[ch].p; if (doB) { B->run(R.img[ch].p, bl[ch].p, w, h, S); b = bl[ch].p; }
      float g = std::exp(I.gain[ch]), of = I.off[ch];
#pragma omp parallel for reduction(+ : mse)
      for (int y = 0; y < h; y++) { float a = 0; for (int x = 0; x < w; x++) { size_t k = (size_t)y * S + x; if (doB) b[k] /= bone[k]; float v = b[k] * g + of; o[k] = v < 1 ? v : 1.f; float d = o[k] - gt[ch][k]; a += d * d; } mse += a; }
      L.channel(o.p, gt[ch].p, go.p, w, h, S, lam, norm, l1, ss); double a0 = 0, a1 = 0, a2 = 0; bool est = sg > 0;
#pragma omp parallel for reduction(+ : a0, a1, a2)
      for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { size_t k = (size_t)y * S + x; float q = go[k]; a1 += q; q *= g; a0 += q * b[k]; if (y && x && y < h - 1 && x < w - 1) a2 += q * (b[k - 1] + b[k + 1] + b[k - S] + b[k + S] - 4 * b[k]); go[k] = doB ? q / bone[k] : q; }
      (void)est; gg[ch] = a0; gb[ch] = a1; gs += (float)a2;
      if (doB) B->run(go.p, R.gimg[ch].p, w, h, S); else {
#pragma omp parallel for
        for (int y = 0; y < h; y++) memcpy(&R.gimg[ch][(size_t)y * S], &go[(size_t)y * S], w * 4); } }
    l1 *= norm; ss *= norm; eL += (1 - lam) * l1 + lam * (1 - ss); eS += ss; eP += -10 * log10(mse * norm); eN++;
    double tA = omp_get_wtime(); G.zero(); double pose[6]; R.backward(c, G, pose); double tB = omp_get_wtime(); tm[1] += tA - tR; tm[2] += tB - tA;
    const double xl0 = 1.6e-4 * extent * F("--xyzlr", 1), xl = xl0 * std::pow(0.01, prog); const float lr[NP] = {(float)xl, (float)xl, (float)xl, 5e-3f, 5e-3f, 5e-3f, 1e-3f, 1e-3f, 1e-3f, 1e-3f, 5e-2f, 7e-4f, 7e-4f, 7e-4f};
    const float rO = opReg / P.n, rS = scReg / P.n; const double b1t = 1 - std::pow(0.9, it - start), b2t = 1 - std::pow(0.999, it - start); const float late = prog > 0.8 ? (float)std::pow(0.1, (prog - 0.8) / 0.2) : 1.f; const int64_t Nn = (int64_t)P.n; static uint64_t seedc = 1; seedc++;
#pragma omp parallel
    { _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON); std::minstd_rand rg((unsigned)(seedc * 97 + omp_get_thread_num() * 7919)); std::normal_distribution<float> ND(0, 1);
#pragma omp for schedule(static)
      for (int64_t blk = 0; blk < (Nn + 4095) / 4096; blk++) { int64_t a = blk * 4096, b = std::min(Nn, a + 4096);
        for (int64_t i = a; i < b; i++) { float op = sigm(P.a[OP][i]); G.a[OP][i] += rO * op * (1 - op); for (int k = 0; k < 3; k++) G.a[S0 + k][i] += rS * std::exp(P.a[S0 + k][i]); }
        for (int p = 0; p < NP; p++) { float *x = P.a[p].p, *g = G.a[p].p, *m = M.a[p].p, *v = V.a[p].p; float l = lr[p] * (p >= S0 ? late : 1.f) / (float)b1t, ib2 = 1.f / (float)b2t;
#pragma omp simd
          for (int64_t i = a; i < b; i++) { float gg = g[i]; m[i] = 0.9f * m[i] + 0.1f * gg; v[i] = 0.999f * v[i] + 0.001f * gg * gg; x[i] -= l * m[i] / (std::sqrt(v[i] * ib2) + 1e-15f); } }
        for (int64_t i = a; i < b; i++) { for (int k = 0; k < 3; k++) P.a[CR + k][i] = std::min(1.f, std::max(0.f, P.a[CR + k][i])); float* s[3] = {&P.a[S0][i], &P.a[S1][i], &P.a[S2][i]}; float mn = minS[i]; for (auto q : s) *q = std::min(std::max(*q, mn), std::log(0.5f * extent)); int hi = 0; for (int k = 1; k < 3; k++) if (*s[k] > *s[hi]) hi = k; float mid = std::max(*s[(hi + 1) % 3], *s[(hi + 2) % 3]); *s[hi] = std::min(*s[hi], mid + aniso);
          if (prog < 0.8) { float op = sigm(P.a[OP][i]); if (op < 0.08f) { float amt = (float)(5e5 * xl) * sigm(-100 * (op - 0.005f)); float e[3] = {std::exp(*s[0]) * ND(rg), std::exp(*s[1]) * ND(rg), std::exp(*s[2]) * ND(rg)}; float w = P.a[QW][i], x = P.a[QX][i], y = P.a[QY][i], z = P.a[QZ][i], in = 1 / std::sqrt(w * w + x * x + y * y + z * z); w *= in; x *= in; y *= in; z *= in;
              // covariance * randn (as in 3DGS-MCMC): R diag(s^2) R^T n ~ R (s^2 n'), n' iso
              float d[3]; for (int k = 0; k < 3; k++) d[k] = e[k] * std::exp(*s[k]); P.a[PX][i] += amt * ((1 - 2 * (y * y + z * z)) * d[0] + 2 * (x * y - w * z) * d[1] + 2 * (x * z + w * y) * d[2]); P.a[PY][i] += amt * (2 * (x * y + w * z) * d[0] + (1 - 2 * (x * x + z * z)) * d[1] + 2 * (y * z - w * x) * d[2]); P.a[PZ][i] += amt * (2 * (x * z - w * y) * d[0] + 2 * (y * z + w * x) * d[1] + (1 - 2 * (x * x + y * y)) * d[2]); } } } } }
    { // per-image parameters: exposure, blur, pose
      I.steps++; double bc1 = 1 - std::pow(0.9, I.steps), bc2 = 1 - std::pow(0.99, I.steps); double g[13]; for (int k = 0; k < 3; k++) { g[k] = gg[k] + 2e-3 * I.gain[k]; g[3 + k] = gb[k] + 2e-3 * I.off[k]; } g[6] = gs * std::max(I.sigma, 0.3f) / (1 << lv) / (1 << lv); for (int k = 0; k < 6; k++) g[7 + k] = pose[k];
      double d = prog > 0.7 ? 0.2 : 1, step[13]; for (int k = 0; k < 13; k++) { I.m[k] = 0.9f * I.m[k] + 0.1f * (float)g[k]; I.v[k] = 0.99f * I.v[k] + 0.01f * (float)(g[k] * g[k]); double l = k < 3 ? 5e-3 : k < 6 ? 1e-3 : k == 6 ? 2e-2 : k < 10 ? 3e-5 * extent : 3e-5; step[k] = -l * d * (I.m[k] / bc1) / (std::sqrt(I.v[k] / bc2) + 1e-20); }
      for (int k = 0; k < 3; k++) { I.gain[k] += step[k]; I.off[k] += step[3 + k]; } if (lv < 2) I.sigma = std::min(4.f, std::max(0.f, I.sigma + (float)step[6]));
      if (it > 0.05 * iters && F("--pose", 1) > 0) { double w[3] = {step[10], step[11], step[12]}; Cam& cc = I.cam; for (int j = 0; j < 4; j++) { float* q[3]; for (int a = 0; a < 3; a++) q[a] = j < 3 ? &cc.R[3 * a + j] : &cc.t[a]; double x = *q[0], y = *q[1], z = *q[2]; *q[0] = x + w[1] * z - w[2] * y; *q[1] = y + w[2] * x - w[0] * z; *q[2] = z + w[0] * y - w[1] * x; } for (int a = 0; a < 3; a++) cc.t[a] += step[7 + a];
        for (int a = 0; a < 3; a++) { for (int b = 0; b < a; b++) { double dt = 0; for (int k = 0; k < 3; k++) dt += cc.R[3 * a + k] * cc.R[3 * b + k]; for (int k = 0; k < 3; k++) cc.R[3 * a + k] -= dt * cc.R[3 * b + k]; } double nn = 0; for (int k = 0; k < 3; k++) nn += cc.R[3 * a + k] * cc.R[3 * a + k]; nn = 1 / std::sqrt(nn); for (int k = 0; k < 3; k++) cc.R[3 * a + k] *= nn; } } }
    if (it % 100 == 0) {
      int moved = 0, added = 0, killed = 0;
      if (hasOcc) { // known empty space: air around the tray, air above the cake, inside of the solid proxy
        float cs = std::cos(oz.th), sn = std::sin(oz.th), hx = oz.hx + .108f, hy = oz.hy + .110f, rr = .36f;
#pragma omp parallel for reduction(+ : killed)
        for (size_t i = 0; i < P.n; i++) { float dx = P.a[PX][i] - oz.cx, dy = P.a[PY][i] - oz.cy, z = P.a[PZ][i], u = cs * dx + sn * dy, v = -sn * dx + cs * dy, qx = std::fabs(u) - hx + rr, qy = std::fabs(v) - hy + rr, mx = std::max(qx, 0.f), my = std::max(qy, 0.f), sd = std::sqrt(mx * mx + my * my) + std::min(std::max(qx, qy), 0.f) - rr;
          bool bad = (sd > .03f && sd < .3f && z > .10f) || (sd < 1.f && z > .98f) || (z > 1.6f && sd < 3.f) || (z > .30f && z < .40f && sd < .03f && (std::fabs(u) > 1.23f || std::fabs(v) > .85f)) || (u > oz.x0 + .01f && u < oz.x1 - .01f && v > oz.y0 + .01f && v < oz.y1 - .01f && z > -.5f && z < oz.z1 - .02f) || (sd < -.06f && z < oz.sz - .01f && z > -.6f);
          if (bad && P.a[OP][i] > -5.5f) { P.a[OP][i] = -8.f; for (int p = 0; p < NP; p++) M.a[p][i] = 0; killed++; } } }
      if (it >= 300 && prog < F("--densend", 0.8) && it < refineEnd) {
        std::vector<uint32_t> dead, alive; std::vector<double> cdf; double s = 0; for (size_t i = 0; i < P.n; i++) { float op = sigm(P.a[OP][i]); if (op <= 0.005f || !std::isfinite(P.a[PX][i])) dead.push_back(i); else { alive.push_back(i); bool roi = std::fabs(P.a[PX][i] + .12f) < 1.6f && std::fabs(P.a[PY][i] + .14f) < 1.3f && P.a[PZ][i] > -0.05f && P.a[PZ][i] < 1.f; s += roi ? op * roiW : op; cdf.push_back(s); } }
        auto sample = [&](size_t n) { std::vector<uint32_t> r(alive.size(), 0); std::uniform_real_distribution<double> U(0, s); for (size_t k = 0; k < n; k++) { size_t j = std::lower_bound(cdf.begin(), cdf.end(), U(rng)) - cdf.begin(); r[std::min(j, alive.size() - 1)]++; } return r; };
        size_t n1 = std::min<size_t>(cap, (size_t)(1.05 * P.n)); size_t add = n1 > P.n ? n1 - P.n : 0; size_t old = P.n; for (Params* q : {&P, &G, &M, &V}) q->resize(old + add); for (size_t k = 0; k < add; k++) dead.push_back(old + k); moved = dead.size() - add; added = add;
        auto cnt = sample(dead.size()); size_t d = 0;
        for (size_t j = 0; j < alive.size(); j++) { int c = cnt[j]; if (!c) continue; uint32_t i = alive[j]; c = std::min(c, 25); int N = c + 1; double o0 = std::min(0.9999, (double)sigm(P.a[OP][i])), on = 1 - std::pow(1 - o0, 1.0 / N), den = 0; for (int a = 1; a <= N; a++) { double bin = 1; for (int k = 0; k < a; k++) { den += (k & 1 ? -1 : 1) / std::sqrt(k + 1.0) * std::pow(on, k + 1) * bin; bin = bin * (a - 1 - k) / (k + 1); } } float cs = (float)std::log(std::max(1e-3, o0 / den)); on = std::min(std::max(on, 0.005), 0.9999);
          P.a[OP][i] = (float)std::log(on / (1 - on)); for (int k = 0; k < 3; k++) P.a[S0 + k][i] += cs; for (int p = 0; p < NP; p++) M.a[p][i] = V.a[p][i] = 0;
          for (int k = 0; k < cnt[j] && d < dead.size(); k++, d++) { uint32_t t = dead[d]; for (int p = 0; p < NP; p++) { P.a[p][t] = P.a[p][i]; M.a[p][t] = V.a[p][t] = 0; } } }
      }
      calcMin();
      if (it % 500 == 0) { double sa = 0; int hi = 0; for (int i : train) { sa += im[i].sigma; hi += im[i].sigma > 1; } printf("it %5d %6.0fs loss %.4f psnr %.2f ssim %.4f N %zu vis %d moved %d added %d killed %d meanblur %.2f (>1px: %d)\n", it, omp_get_wtime() - t0, eL / eN, eP / eN, eS / eN, P.n, R.nvis, moved, added, killed, sa / train.size(), hi); fflush(stdout); eL = eS = eP = 0; eN = 0; }
    }
    if (it % (int)F("--evalevery", 2500) == 0) { eval(it); savePly(P, out + ".bin"); saveCams(); }
  }
  eval(it - 1); savePly(P, out + ".bin");
  saveCams();
  printf("done %.0fs, N %zu\n", omp_get_wtime() - t0, P.n);
}
