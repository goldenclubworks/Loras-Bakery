#pragma once
#include "gs.hpp"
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
