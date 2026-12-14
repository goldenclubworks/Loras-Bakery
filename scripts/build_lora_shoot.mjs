// Werbefoto von Lora: ihr echtes Porträt (assets/refs/lora-cutout.png) vor einer Konditorei-Kulisse mit Tiefenunschärfe
// (assets/refs/user/lora-studio.jpg, in Blender gerendert), vorne unscharf eine ihrer Torten.
// Aufruf: .venv/bin/python scripts/matte_lora.py && node scripts/build_lora_shoot.mjs  ->  assets/refs/lora-shoot.jpg, danach node scripts/build_photos.mjs
// Gesicht und Körper bleiben unverändert: nur die Freistellung und das Licht werden angepasst.
import { createRequire } from "node:module";
import path from "node:path";
import { fileURLToPath } from "node:url";

const sharp = createRequire(import.meta.url)("sharp");
const refs = path.join(path.dirname(fileURLToPath(import.meta.url)), "../assets/refs");
const W = 1200, H = 1500;
const raw = (b) => b.raw().toBuffer({ resolveWithObject: true });
const blur1 = async (mask, w, h, s) => (await raw(sharp(mask, { raw: { width: w, height: h, channels: 1 } }).blur(s).toColourspace("b-w"))).data;

// 1) Lora: feine Freistellung mit Haarsträhnen aus scripts/matte_lora.py, Licht leicht an die Kulisse angleichen
const { data: person, info } = await raw(sharp(path.join(refs, "../cutouts/lora-matte.png")).ensureAlpha());
const w = info.width, h = info.height;
for (let i = 0; i < w * h; i++) {
  person[i * 4] = Math.min(255, person[i * 4] * 1.035 + 3); person[i * 4 + 1] = Math.min(255, person[i * 4 + 1] * 1.045 + 4); person[i * 4 + 2] = Math.min(255, person[i * 4 + 2] * 1.06 + 5);
}
const S = 1.14, pw = Math.round(w * S), ph = Math.round(h * S), left = Math.round((W - pw) / 2) - 6, top = H - ph;
const scaled = await sharp(person, { raw: { width: w, height: h, channels: 4 } }).resize(pw, ph, { kernel: "lanczos3" }).sharpen({ sigma: 0.7, m1: 0.4, m2: 1 }).png().toBuffer();
const cropL = Math.max(0, -left), cropT = Math.max(0, -top);
const lora = await sharp(scaled).extract({ left: cropL, top: cropT, width: Math.min(pw - cropL, W), height: ph - cropT }).png().toBuffer();
const at = { input: lora, left: Math.max(0, left), top: Math.max(0, top) };

// 2) Kulisse etwas luftiger und zurückhaltender als Lora
const svg = (s, hh = H) => Buffer.from(`<svg xmlns="http://www.w3.org/2000/svg" width="${W}" height="${hh}">${s}</svg>`);
const bg = await sharp(path.join(refs, "user/lora-studio.jpg")).resize(W, H).modulate({ saturation: 0.9 }).blur(1.2)
  .composite([{ input: svg(`<rect width="100%" height="100%" fill="#f7e6df" opacity="0.24"/>`) }]).png().toBuffer();

// 3) Lichtsaum: die Helligkeit der Kulisse legt sich hauchzart um Loras Kontur
const layer = await sharp({ create: { width: W, height: H, channels: 4, background: { r: 0, g: 0, b: 0, alpha: 0 } } }).composite([at]).png().toBuffer();
const a = (await raw(sharp(layer).extractChannel(3).toColourspace("b-w"))).data;
const aIn = await blur1(a, W, H, 7);
const wrapBg = (await raw(sharp(bg).blur(18).removeAlpha())).data;
const wrap = Buffer.alloc(W * H * 4);
for (let i = 0; i < W * H; i++) {
  wrap[i * 4] = wrapBg[i * 3]; wrap[i * 4 + 1] = wrapBg[i * 3 + 1]; wrap[i * 4 + 2] = wrapBg[i * 3 + 2];
  wrap[i * 4 + 3] = Math.round((a[i] / 255) * Math.max(0, 1 - aIn[i] / 255) * 150);
}

// 4) Vordergrund: nur Loras Torte, sie läuft unten aus dem Bild (keine Theke, kein Streifen)
const cw = 520;
const cake = await sharp(path.join(refs, "cake-cutout.webp")).resize(cw).modulate({ brightness: 1.01 }).blur(2.4).png().toBuffer();
const ch = (await sharp(cake).metadata()).height;
const cakeX = -86, cakeY = H - ch + 58;
const cakeCrop = await sharp(cake).extract({ left: -cakeX, top: 0, width: cw + cakeX, height: H - cakeY }).png().toBuffer();
const shadow = await sharp(svg(`<ellipse cx="${cakeX + cw / 2}" cy="${cakeY + ch * 0.56}" rx="${cw * 0.52}" ry="${ch * 0.46}" fill="#2a1208" opacity="0.28"/>`)).blur(26).png().toBuffer();
const finish = svg(`<defs><radialGradient id="v" cx="50%" cy="42%" r="78%"><stop offset="62%" stop-color="#3c1e24" stop-opacity="0"/><stop offset="100%" stop-color="#3c1e24" stop-opacity="0.2"/></radialGradient></defs><rect width="100%" height="100%" fill="url(#v)"/>`);

await sharp(bg)
  .composite([at, { input: wrap, raw: { width: W, height: H, channels: 4 }, blend: "screen" }, { input: shadow }, { input: cakeCrop, left: 0, top: cakeY }, { input: finish }])
  .jpeg({ quality: 93, chromaSubsampling: "4:4:4" })
  .toFile(path.join(refs, "lora-shoot.jpg"));
console.log("assets/refs/lora-shoot.jpg");
