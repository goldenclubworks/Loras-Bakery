"""Feine Freistellung von Loras Porträt (Haarsträhnen halbtransparent statt harter Kante).
Aufruf: .venv/bin/python scripts/matte_lora.py -> assets/cutouts/lora-matte.png, danach node scripts/build_lora_shoot.mjs
Verfahren: grobe Maske (lora-cutout.png) -> Trimap -> Matting mit Farb-Guided-Filter (konjugierte Gradienten),
danach werden die Farben des Gemäldes aus den halbtransparenten Rändern herausgerechnet."""
from pathlib import Path
import numpy as np
from PIL import Image, ImageFilter

refs = Path(__file__).resolve().parent.parent / "assets/refs"
# Originalfoto: bleibt lokal, nicht im Repo
I = np.asarray(Image.open(refs.parent / "attachments/17.jpg").convert("RGB"), np.float32) / 255
M = np.asarray(Image.open(refs / "lora-cutout.png").convert("RGBA"))[..., 3] > 140
H, W = M.shape

def box(a, r):
    """Mittelwert im Fenster (2r+1)^2, Rand gespiegelt."""
    p = np.pad(a, ((r + 1, r), (r + 1, r)) + ((0, 0),) * (a.ndim - 2), mode="reflect").astype(np.float64)
    c = p.cumsum(0).cumsum(1)
    k = 2 * r + 1
    return ((c[k:, k:] - c[:-k, k:] - c[k:, :-k] + c[:-k, :-k]) / (k * k)).astype(np.float32)

def morph(m, r, grow):
    f = box(m.astype(np.float32), r)
    return f > 1e-3 if grow else f > 1 - 1e-3

# Trimap: im Haar breit unsicher (Strähnen), an der Bluse nur ein schmaler Saum
hair = np.zeros_like(M); hair[:806] = True
fg = np.where(hair, morph(M, 14, False), morph(M, 3, False))
outer = np.where(hair, morph(M, 30, True), morph(M, 4, True))
unknown = outer & ~fg
known = fg.astype(np.float32)
constraint = (~unknown).astype(np.float32)

# Farb-Guided-Filter als Matting-Kern
R, EPS = 6, 1e-4
mean_I = box(I, R)
cov = box(I[..., :, None] * I[..., None, :], R) - mean_I[..., :, None] * mean_I[..., None, :]
inv = np.linalg.inv(cov + EPS * np.eye(3, dtype=np.float32))

def guided(p):
    mp = box(p, R)
    a = np.einsum("...ij,...j->...i", inv, box(I * p[..., None], R) - mean_I * mp[..., None])
    b = mp - (a * mean_I).sum(-1)
    return (box(a, R) * I).sum(-1) + box(b, R)

LAM = 100.0
def A(p):
    return p - guided(p) + LAM * constraint * p

rhs = LAM * constraint * known
x = np.where(unknown, M.astype(np.float32), known)
r = rhs - A(x); d = r.copy(); rs = float((r * r).sum())
for it in range(220):
    q = A(d)
    step = rs / float((d * q).sum())
    x += step * d; r -= step * q
    new = float((r * r).sum())
    d = r + (new / rs) * d; rs = new
    if new < 1e-3: break
alpha = np.clip(x, 0, 1)
alpha = np.where(unknown, np.clip((alpha - 0.06) / 0.88, 0, 1), known)
# Verirrte Flecken weit weg von der Silhouette ausblenden
near = box(morph(M, 8, True).astype(np.float32), 10)
alpha = np.where(M, alpha, alpha * np.clip(near * 1.6 + np.clip((alpha - 0.35) * 2, 0, 1), 0, 1))

def local_colour(mask, radii=(8, 20, 48, 110)):
    """Mittlere Farbe der sicheren Pixel in der Nähe."""
    out = np.zeros_like(I); have = np.zeros(M.shape, bool)
    w = mask.astype(np.float32)
    for rr in radii:
        ws = box(w, rr); cs = box(I * w[..., None], rr)
        ok = (ws > 0.02) & ~have
        out[ok] = cs[ok] / ws[ok][:, None]; have |= ok
    return out

F = local_colour(fg)
B = local_colour(~outer)
a3 = alpha[..., None]
est = np.clip((I - (1 - a3) * B) / np.maximum(a3, 0.35), 0, 1)
t = np.clip((1 - a3) * 1.5, 0, 1)
col = est * (1 - t) + F * t
# Helligkeit der Strähne behalten, Farbton von der Haar- bzw. Blusenfarbe (entfernt Türkis, Grün und Pink)
lum = lambda c: (c * np.array([0.3, 0.6, 0.1], np.float32)).sum(-1, keepdims=True)
tinted = np.clip(F * (lum(col) / np.maximum(lum(F), 0.05)), 0, 1)
cast = np.clip(np.maximum(col[..., 1] - col[..., 0] * 0.9, col[..., 2] - col[..., 0] * 0.82) * 14, 0, 1)[..., None]
mix = np.clip((1 - a3) * 1.3 + cast, 0, 1)
col = col * (1 - mix) + tinted * mix
col = np.where((unknown & (alpha < 0.995))[..., None], col, I)
# Tiefer liegende Lücken im Haar, durch die das Gemälde schimmert: in Haarfarbe zurückführen
rim = hair & (box(M.astype(np.float32), 36) < 0.985)
gap = rim & (lum(col)[..., 0] < 0.72) & ((col[..., 1] > col[..., 0] * 0.93) | (col[..., 2] > col[..., 0] * 0.86))
soft = np.clip(box(gap.astype(np.float32), 2) * 1.6, 0, 1)[..., None] * rim[..., None]
brown = local_colour(fg & (I[..., 0] > I[..., 2] * 1.35), (16, 40, 90))
col = col * (1 - soft) + np.clip(brown * (lum(col) / np.maximum(lum(brown), 0.05)), 0, 1) * soft

# Letzter Türkisschimmer am Rand (auch unten an den Haarspitzen über dem Kragen): neutral-warm
low = (box(M.astype(np.float32), 24) < 0.975) & ((col[..., 1] > col[..., 0] * 1.02) | (col[..., 2] > col[..., 0] * 1.03))
low[920:] = False
col = np.where(low[..., None], np.clip(lum(col) * np.array([1.06, 0.99, 0.92], np.float32), 0, 1), col)

out = np.dstack([col, alpha])
Image.fromarray((out * 255 + 0.5).astype(np.uint8), "RGBA").save(refs.parent / "cutouts/lora-matte.png")
print("lora-matte.png, Iterationen:", it + 1)
