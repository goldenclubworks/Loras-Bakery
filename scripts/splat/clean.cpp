// Removes haze (translucent splats floating next to silhouettes) and splats nobody can see. Works in .splat space (up = -y).
// usage: clean in.bin out.bin [hazeRatio .45] [minWeight .5]
#include "gs.hpp"
int main(int argc, char** argv) {
  FILE* f = fopen(argv[1], "rb"); uint64_t n; if (!f || fread(&n, 8, 1, f) != 1) return 1; Params P, G; P.resize(n); G.resize(n); for (auto& v : P.a) if (fread(v.p, 4, n, f) != n) return 1; fclose(f); const float hr = argc > 3 ? atof(argv[3]) : .45f; float mw = argc > 4 ? atof(argv[4]) : .5f;
  size_t n0 = n; Renderer R; R.Pq = &P;
  for (int round = 0; round < (argc > 5 ? atoi(argv[5]) : 3); round++) { std::vector<float> hz(n, 0), tot(n, 0), mx(n, 0); double hazePx = 0, solidPx = 0;
    for (int e = 0; e < 4; e++) for (int a = 0; a < 8; a++) { const float el[6] = {0, 16, 38, 72}; float E = el[e] * M_PI / 180, A = (a * 45.f + e * 11.f + round * 20.f) * M_PI / 180, D = 3.4f; Cam c; c.w = 640; c.h = 432; c.fx = c.fy = 835; c.cx = 320; c.cy = 216;
      float b[3] = {std::sin(A) * std::cos(E), -std::sin(E), -std::cos(A) * std::cos(E)}, z[3] = {-b[0], -b[1], -b[2]}, up[3] = {0, 1, 0}; /* image down = +y */ float x[3] = {up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]}; float l = 1 / std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]); for (float& v : x) v *= l; float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
      for (int k = 0; k < 3; k++) { c.R[k] = x[k]; c.R[3 + k] = y[k]; c.R[6 + k] = z[k]; } c.t[0] = c.t[1] = 0; c.t[2] = D; R.render(P, c); const int S = R.S, H = c.h; std::vector<uint8_t> sol((size_t)S * H, 0);
      for (int yy = 0; yy < H; yy++) for (int xx = 0; xx < S; xx++) if (R.acc[(size_t)yy * S + xx] > .9f) { solidPx++; for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) if (yy + j >= 0 && yy + j < H && xx + i >= 0 && xx + i < S) sol[(size_t)(yy + j) * S + xx + i] = 1; }
      for (int k = 0; k < 3; k++) memset(R.gimg[k].p, 0, R.gimg[k].size() * 4); for (int yy = 0; yy < H; yy++) for (int xx = 0; xx < S; xx++) { size_t i = (size_t)yy * S + xx; float al = R.acc[i]; bool h = al > .012f && al < .75f && !sol[i]; hazePx += h; R.gimg[0][i] = h; R.gimg[1][i] = 1; }
      G.zero(); double pose[6]; R.backward(c, G, pose);
#pragma omp parallel for
      for (size_t i = 0; i < n; i++) { hz[i] += G.a[CR][i]; tot[i] += G.a[CG][i]; mx[i] = std::max(mx[i], G.a[CG][i]); } }
    size_t m = 0, kh = 0, ki = 0, ks = 0; for (size_t i = 0; i < n; i++) { float q = tot[i] > 0 ? hz[i] / tot[i] : 0; bool h = q > hr || (q > .16f && sigm(P.a[OP][i]) < .35f), u = mx[i] < mw; kh += h && !u; ki += u; if (h || u) continue; if (q > .05f) { /* protruding: pull the longest axis in, towards the middle one */ int l = 0; for (int k = 1; k < 3; k++) if (P.a[S0 + k][i] > P.a[S0 + l][i]) l = k; float mid = std::max(P.a[S0 + (l + 1) % 3][i], P.a[S0 + (l + 2) % 3][i]), t = std::min(1.f, q / .2f); P.a[S0 + l][i] += t * std::max(-.7f, std::min(0.f, mid + .25f - P.a[S0 + l][i])) - .12f * t; ks++; } for (auto& v : P.a) v[m] = v[i]; m++; }
    fflush(stdout); printf("Runde %d: Schleierpixel %.3f%% der Torte, entfernt %zu Schleier + %zu unsichtbar, gekuerzt %zu -> %zu\n", round, 100 * hazePx / solidPx, kh, ki, ks, m); n = m; P.n = n; for (auto& v : P.a) v.resize(n); G.resize(n); printf("%s", ""); }
  f = fopen(argv[2], "wb"); uint64_t k = n; fwrite(&k, 8, 1, f); for (auto& v : P.a) fwrite(v.p, 4, n, f); fclose(f); printf("%zu -> %zu\n", n0, n);
}
