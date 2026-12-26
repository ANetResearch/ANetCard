// The page's game, played headless: prints what happens and a hash of the picture, line by line like play.cc. See README.md.
//   node play.mjs <page's src/js/os> <small|run|quiet|palace> <seed> <auto|hands|cover> [steps] [best] [picture-step out.ppm]
import { writeFileSync } from 'node:fs';
let last, at = [0, 0];
const ctx = new Proxy({}, { get: (t, k) => t[k] ?? (() => ({ width: 10, addColorStop() {} })), set: (t, k, v) => (t[k] = v, true) });
ctx.putImageData = (i) => { last = i; };
ctx.drawImage = (c, x, y) => { at = [x, y]; };
// what is seen of the picture in the label, 72 x 48: some covers draw a larger one and show a part of it
const label = () => { const [x, y] = at, d = new Uint32Array(72 * 48), s = last; for (let j = 0; j < 48; j++) for (let i = 0; i < 72; i++) if (j >= y && j - y < s.height && i >= x && i - x < s.width) d[j * 72 + i] = s.data[(j - y) * s.width + i - x]; last = { data: d, width: 72, height: 48 }; };
globalThis.document = { createElement: () => ({ width: 0, height: 0, getContext: () => ctx }) };
globalThis.ImageData = class { constructor(d, w, h) { this.data = new Uint32Array(d.buffer, d.byteOffset, d.byteLength / 4); this.width = w; this.height = h; } };
const [root, id, seed, how, steps = 3600, best = 0, shot = -1, file] = process.argv.slice(2), S = +steps;
const m = await import(`${root}/${id === 'small' ? 'game' : `games/${id}`}/index.js`), out = [];
const rgb = (v) => ((v >>> 24) << 24 | (v & 255) << 16 | (v & 0xff00) | (v >> 16 & 255)) >>> 0;
const hash = () => { let h = 2166136261; for (const v of last.data) h = Math.imul(h ^ rgb(v), 16777619) >>> 0; return h.toString(16).padStart(8, '0'); };
const save = () => { const b = Buffer.from(`P6 ${last.width} ${last.height} 255\n`), d = Buffer.alloc(last.data.length * 3); last.data.forEach((v, i) => { d[i * 3] = v & 255; d[i * 3 + 1] = v >> 8 & 255; d[i * 3 + 2] = v >> 16 & 255; }); writeFileSync(file, Buffer.concat([b, d])); };
if (how === 'cover') for (let i = 0; i <= S; i++) { ctx.canvas = { getContext: () => ctx }; m.cover(ctx, i / 30); label(); console.log(i, hash()); if (i === +shot) save(); }
else {
  let q = (+seed ^ 0x9e3779b9) >>> 0; const rnd = () => (q = (Math.imul(q, 1664525) + 1013904223) >>> 0) >>> 16;
  const g = new m.Game({ seed: +seed, best: +best }), p = how === 'auto' ? g.auto() : null, h = { left: false, right: false, up: false, down: false, a: false, b: false, point: null };
  const next = () => { if (p) return p.step(); const r = rnd(); if (r % 9 === 0) { const k = r >> 4 & 15; h.left = k === 1 || k === 2; h.right = k > 2 && k < 9; h.up = k === 9; h.down = k === 10 || k === 11; } if ((r >> 8) % 11 === 0) h.a = !h.a; return h; };
  for (let i = 1; i <= S; i++) {
    g.run(1 / 60 + 1e-7, next, (e) => { if (e.type === 'sound') console.log(i, `sound ${e.name} ${Math.round((e.n ?? 0) * 1000)}`); });
    if (i % 6 === 0) { g.draw(ctx, 320, 172); console.log(i, hash(), g.score, g.over ? 1 : 0, [...g.lamps].slice(0, 6).map((v) => Math.round((v || 0) * 1000)).join(',')); if (i === +shot) save(); }
    if (g.over && i > 60 && i % 6 === 0 && (globalThis.after = (globalThis.after ?? 0) + 1) > 60) break;
  }
}
