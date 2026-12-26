// The sounds of the page's games as a table for sound.cc:  node gen_sounds.mjs <ANetCardPCB>/launch/site/src/js/sound-map.js
// (written there by launch/studio/audio/sounds.py). Writes src/sound_data.inc.
import { writeFileSync } from 'node:fs';
const { CLIPS, PARTS, NAMES } = await import(process.argv[2]);
const f = (v) => { const s = String(+(+v).toPrecision(5)); return /[.e]/.test(s) ? `${s}f` : `${s}.f`; };
const parts = [], loud = [], out = [];
const add = (name, l, list) => {
  const from = parts.length, at = loud.length, ls = Array.isArray(l) ? l : [l]; loud.push(...ls);
  for (const [k, ...v] of list) {
    if (k === 'w') { const [t, q, a, path] = v; parts.push([k, [t, q, a], path]); } else parts.push([k, v.map((x) => x ?? 1e9), null]);
  }
  out.push(`    {"${name}", ${at}, ${ls.length}, ${from}, ${list.length}},`);
};
for (const [n, [l, , list]] of Object.entries(PARTS)) add(n, l, list);
// what the page plays from a file on instruments: here the notes that stand in for it there
for (const [n, c] of Object.entries(CLIPS)) add(n, c[4], c[5].flatMap(([at, step, a]) => [['b', at, step, 0.17 * a, 0.26, 0.8], ['p', at, step, 0.06, 0.1 * a, 0.25, 0.09, 0.3, 0.14, 5000]]));
const paths = [], rows = parts.map(([k, v, path]) => { let q = -1; if (path) { q = paths.length; paths.push(...path); } return `    {'${k}', ${v.length}, ${q}, ${path ? path.length / 3 : 0}, {${v.map(f).join(', ')}}},`; });
const wrap = (list, n) => { const o = []; for (let i = 0; i < list.length; i += n) o.push(`    ${list.slice(i, i + n).join(', ')},`); return o.join('\n'); };
writeFileSync(new URL('../src/sound_data.inc', import.meta.url), `// Written by tools/gen_sounds.mjs from the sound pack of the campaign: change the sounds there.
constexpr Part kParts[] = {
${rows.join('\n')}
};
constexpr float kPaths[] = {
${wrap(paths.map(f), 12)}
};
constexpr float kLoud[] = {
${wrap(loud.map(f), 12)}
};
constexpr Entry kSounds[] = {
${out.join('\n')}
};
constexpr Pair kPairs[] = {
${Object.entries(NAMES).map(([a, [b, c]]) => `    {"${a}", "${b}", "${c}"},`).join('\n')}
};
`);
console.log(out.length, 'sounds,', parts.length, 'parts');
