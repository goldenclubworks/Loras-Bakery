#include "gs.hpp"
int main(int argc, char** argv) {
  std::mt19937 rng(1); std::normal_distribution<float> N(0, 1); std::uniform_real_distribution<float> U(0, 1);
  Params P, G; int n = 60; P.resize(n); G.resize(n); G.zero();
  for (int i = 0; i < n; i++) { for (int k = 0; k < 3; k++) { P.a[PX + k][i] = N(rng) * 0.6f; P.a[S0 + k][i] = -2.2f + 0.5f * N(rng); P.a[CR + k][i] = U(rng); } for (int k = 0; k < 4; k++) P.a[QW + k][i] = N(rng); P.a[OP][i] = N(rng); }
  Cam c{}; float a = 0.4f; float R[9] = {cosf(a), 0, sinf(a), 0, 1, 0, -sinf(a), 0, cosf(a)}; memcpy(c.R, R, 36); c.t[0] = .1f; c.t[1] = -.05f; c.t[2] = 3; c.fx = 90; c.fy = 95; c.cx = 40.3f; c.cy = 25.6f; c.w = 83; c.h = 50;
  Renderer r; float oc[3] = {.9f, .1f, .6f}; Renderer::Occ O{0, 0, .3f, -.5f, .4f, -.3f, .3f, -.3f, .2f, .8f, .5f, -.4f, .2f}; r.bg[0] = .2f; r.bg[1] = .5f; r.bg[2] = .1f; r.Pq = &P; std::vector<float> wt; AVec<float> d;
  r.render(P, c); size_t sz = r.img[0].size(); for (size_t i = 0; i < 3 * sz; i++) wt.push_back(N(rng));
  auto loss = [&](const Cam& c) { if (getenv("OCC")) r.fillOcc(O, c, oc); r.render(P, c); double L = 0; for (int k = 0; k < 3; k++) for (int y = 0; y < c.h; y++) for (int x = 0; x < c.w; x++) L += (double)r.img[k][y * r.S + x] * wt[k * sz + y * r.S + x]; return L; };
  loss(c); for (int k = 0; k < 3; k++) for (size_t i = 0; i < sz; i++) r.gimg[k][i] = wt[k * sz + i]; double pose[6]; r.backward(c, G, pose);
  const char* nm[] = {"x", "y", "z", "s0", "s1", "s2", "qw", "qx", "qy", "qz", "op", "r", "g", "b"};
  for (int p = 0; p < NP; p++) { double num = 0, den = 0, dot = 0, na = 0; for (int i = 0; i < n; i++) { float o = P.a[p][i], e = p < 3 ? 1e-3f : 4e-3f; P.a[p][i] = o + e; double l1 = loss(c); P.a[p][i] = o - e; double l0 = loss(c); P.a[p][i] = o; double g = (l1 - l0) / (2 * e); num += (g - G.a[p][i]) * (g - G.a[p][i]); den += g * g; dot += g * G.a[p][i]; na += G.a[p][i] * (double)G.a[p][i]; }
    printf("%-3s relerr %.4f cos %.5f norm %.3f/%.3f\n", nm[p], sqrt(num / den), dot / sqrt(den * na), sqrt(na), sqrt(den)); }
  for (int k = 0; k < 6; k++) { double e = 1e-3, l[2]; for (int s = 0; s < 2; s++) { Cam d = c; double v = s ? e : -e; if (k < 3) d.t[k] += v; else { double w[3] = {0, 0, 0}; w[k - 3] = v; for (int j = 0; j < 4; j++) { float* q[3]; for (int a = 0; a < 3; a++) q[a] = j < 3 ? &d.R[3 * a + j] : &d.t[a]; double x = *q[0], y = *q[1], z = *q[2]; *q[0] = x + w[1] * z - w[2] * y; *q[1] = y + w[2] * x - w[0] * z; *q[2] = z + w[0] * y - w[1] * x; } } l[s] = loss(d); } printf("pose%d analytic %.3f numeric %.3f\n", k, pose[k], (l[1] - l[0]) / (2 * e)); }
  for (int k = 0; k < 6; k++) { double l[2]; for (int s = 0; s < 2; s++) { Cam d = c; d.tw[k] += s ? 2e-3f : -2e-3f; l[s] = loss(d); } printf("rs%d analytic %.3f numeric %.3f\n", k, r.pose2[k], (l[1] - l[0]) / 4e-3); }
  if (argc > 1) { n = 300000; P.resize(n); G.resize(n); G.zero(); for (int i = 0; i < n; i++) { for (int k = 0; k < 3; k++) { P.a[PX + k][i] = N(rng) * 0.6f; P.a[S0 + k][i] = -5.2f + 0.5f * N(rng); P.a[CR + k][i] = U(rng); } for (int k = 0; k < 4; k++) P.a[QW + k][i] = N(rng); P.a[OP][i] = N(rng); }
    c.fx = c.fy = 1000; c.cx = 640; c.cy = 360; c.w = 1280; c.h = 720; double t0 = omp_get_wtime(); for (int i = 0; i < 10; i++) r.render(P, c); double t1 = omp_get_wtime(); for (int k = 0; k < 3; k++) r.gimg[k].zero(); for (int i = 0; i < 10; i++) r.backward(c, G, pose); double t2 = omp_get_wtime(); printf("vis %d slots %zu fwd %.1f ms, fwd+bwd %.1f ms\n", r.nvis, r.sg.size(), (t1 - t0) * 100, (t2 - t1) * 100); }
}
