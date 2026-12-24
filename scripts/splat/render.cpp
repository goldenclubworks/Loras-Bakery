// Renders a trained model from camera list: "w h fx fy cx cy R9 t3" per line -> PPM files. usage: render model.bin cams.txt outprefix [bg r g b]
#include "gs.hpp"
int main(int argc, char** argv) {
  FILE* f = fopen(argv[1], "rb"); uint64_t n; if (!f || fread(&n, 8, 1, f) != 1) return 1; Params P; P.resize(n); for (auto& v : P.a) if (fread(v.p, 4, n, f) != n) return 1; fclose(f);
  Renderer R; for (int k = 0; k < 3 && argc > 4 + k; k++) R.bg[k] = atof(argv[4 + k]); FILE* c = fopen(argv[2], "r"); Cam q; int i = 0; std::vector<uint8_t> b;
  while (fscanf(c, "%d %d %f %f %f %f", &q.w, &q.h, &q.fx, &q.fy, &q.cx, &q.cy) == 6) { for (float& x : q.R) if (fscanf(c, "%f", &x) != 1) return 1; for (float& x : q.t) if (fscanf(c, "%f", &x) != 1) return 1; if (const char* e = getenv("OCC")) { Renderer::Occ o; float* v = &o.cx; for (int k = 0; k < 13; k++) { char* n; v[k] = strtof(e, &n); e = *n ? n + 1 : n; } float g[3] = {0, 1, 0}; R.fillOcc(o, q, g); } R.render(P, q); b.resize((size_t)q.w * q.h * 3);
    for (int y = 0; y < q.h; y++) for (int x = 0; x < q.w; x++) for (int k = 0; k < 3; k++) b[3 * ((size_t)y * q.w + x) + k] = (uint8_t)(std::min(1.f, std::max(0.f, R.img[k][(size_t)y * R.S + x])) * 255 + .5f);
    char fn[512]; snprintf(fn, 512, "%s%04d.ppm", argv[3], i++); FILE* o = fopen(fn, "wb"); fprintf(o, "P6\n%d %d\n255\n", q.w, q.h); fwrite(b.data(), 1, b.size(), o); fclose(o); }
  printf("%d views, %zu splats\n", i, P.n);
}
