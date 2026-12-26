#!/usr/bin/env python3
"""Checks and packs what "Tidings" is made of: content/tidings/*.txt -> src/angler/{fish_rows,pack,pack_ids}.inc.

    gen_tidings.py            check and write
    gen_tidings.py --check    check only

It stops at the first kind of fault: a row with a wrong number of columns or an unknown word, two animals with the same name, or with a drawing that differs in colour
only, a text that stands twice, a sentence that is too long for its page, an exclamation mark.
"""
import pathlib, re, struct, subprocess, sys, tempfile, zlib

here = pathlib.Path(__file__).resolve().parent.parent; src = here / "content" / "tidings"; out = here / "src" / "angler"
faults = []
def fault(s): faults.append(s)
def rows(name, n):
    for i, l in enumerate((src / name).read_text().split("\n"), 1):
        if not l.strip() or l[0] == "#": continue
        c = [x.strip() for x in l.split(" | ")]
        if len(c) != n: fault(f"{name}:{i}: {len(c)} columns, not {n}: {l[:60]}"); continue
        yield i, c

# ---- the texts ----
sections = {}                                   # name -> list of texts
seen = {}
def width(s): return sum(12 if ord(c) > 0x2E7F else 6 for c in s)
def say(section, s, most=0, twice=False):
    if "!" in s or "！" in s: fault(f"{section}: an exclamation mark: {s}")
    if most and width(s) > most: fault(f"{section}: {width(s)} pixels, at most {most}: {s}")
    if not twice and s and len(s) > 12:
        if s in seen: fault(f"{section}: stands twice (also in {seen[s]}): {s}")
        seen[s] = section
    sections.setdefault(section, []).append(s); return len(sections[section]) - 1

# ---- the families and the animals ----
kin = {}
for i, (key, en, zh) in rows("kin.txt", 3): kin[key] = len(kin); say("KinEn", en); say("KinZh", zh)
h = (out / "fish.h").read_text()
def names(prefix, enum): return {m for m in re.findall(rf"\b{prefix}([A-Z]\w*)\b", re.search(enum + r"[^{]*\{(.*?)\};", h, re.S)[1])}
places, hours, seasons, skies = names("k", "enum Place"), names("h", "enum Hours"), names("s", "enum Seasons"), names("w", "enum Skies")
hues, forms, pats, fins, tails, more = names("k", "enum Hue"), names("f", "enum FormId"), names("p", "enum Pat"), names("d", "enum FinId"), names("t", "enum TailId"), names("m", "enum More")
rares, baits, bites, fights = names("k", "enum Rare"), names("b", "enum Bait"), names("i", "enum BiteWay"), names("g", "enum FightWay")
def bits(where, s, known, wrap):
    v = s.split("+")
    for x in v:
        if x not in known: fault(f"{where}: unknown word {x}")
    return " | ".join(wrap(x) for x in v)
# ---- the waters, and who was recorded there ----
waters, homes, water_rows = [], [], []
scenes = names("k", "enum Place")
for i, (key, en, zh, lat, lon, box, home, scene, route, layers, metres, se, sz) in rows("stops.txt", 13):
    w = f"stops.txt:{i} {key}"; bits(w, home, places, str)
    if scene not in scenes: fault(f"{w}: unknown scene {scene}")
    waters.append(key); homes.append(set(home.split("+")))
    say("WaterEn", en, 180); say("WaterZh", zh, 150); say("WaterSayEn", se, 600); say("WaterSayZh", sz, 600)
    water_rows.append(f"    {{{lat}f, {lon}f, P(k{') | P(k'.join(home.split('+'))}), k{scene}, {route}, {layers}, {metres}}},      // {key}")
if len(waters) > 64: fault("more than 64 waters")
seen_at = {}
for l in (src / "where.txt").read_text().split("\n"):
    if l and l[0] != "#": n, _, v = l.partition(" |"); seen_at[n] = {k: int(c) for k, c in (x.split(":") for x in v.split())}
also = {}
for i, (n, how, why) in rows("also.txt", 3):
    for x in how.split():
        if x[0] not in "+-" or x[1:] not in waters: fault(f"also.txt:{i}: {x}")
    also.setdefault(n, []).extend(how.split())
count_at = [0] * len(waters); nowhere = []
def where(name, place):      # recorded there (more than a single stray), and there is water of its kind
    mask = 0; at = seen_at.get(name, {}); most = max(at.values(), default=0); mine = set(place.split("+"))
    for k, w in enumerate(waters):
        few = 1 if mine & {"Trench"} else 2
        ok = at.get(w, 0) >= max(few, most * 0.0004) and bool(mine & homes[k])      # two cod in Hawaii, of a million elsewhere, are a mistake or a museum
        for x in also.get(name, []):
            if x[1:] == w: ok = x[0] == "+"
        if ok: mask |= 1 << k; count_at[k] += 1
    if not mask: nowhere.append(name)
    return mask
looks, fish_names, fish = {}, set(), []
for i, (en, zh, cm, pl, ho, se, sk, la, how, look, family, le, lz) in rows("fish.txt", 13):
    w = f"fish.txt:{i} {en}"
    for x in (en, zh):
        if x in fish_names: fault(f"{w}: the name {x} stands twice")
        fish_names.add(x)
    a, z = map(int, cm.split("-"));
    if not a < z: fault(f"{w}: sizes {cm}")
    ra, ba, bi, fi, force = how.split()
    for x, k in ((ra, rares), (ba, baits), (bi, bites), (fi, fights)):
        if x not in k: fault(f"{w}: unknown word {x}")
    if not 1 <= int(force) <= 20: fault(f"{w}: force {force}")
    guard = family.endswith("!"); family = family.rstrip("!")
    if family not in kin: fault(f"{w}: unknown family {family}"); continue
    t = look.split(); plain, named = [], {"fin": "Form", "tail": "Form", "more": ""}
    for x in t:
        if x.startswith("+"): named["more"] = x[1:]
        elif "=" in x: k, v = x.split("=", 1); named[k] = v
        else: plain.append(x)
    plain += [] if len(plain) > 7 else ["None", "0"]; plain += [] if len(plain) > 9 else ["None", "0", "InkH"]
    if len(plain) != 12: fault(f"{w}: a look of {len(plain)} words"); continue
    if plain[0] not in forms: fault(f"{w}: unknown outline {plain[0]}")
    for x in plain[2:7] + [plain[11]]:
        if x not in hues: fault(f"{w}: unknown colour {x}")
    for x in (plain[7], plain[9]):
        if x not in pats: fault(f"{w}: unknown pattern {x}")
    if named["fin"] not in fins: fault(f"{w}: unknown fin {named['fin']}")
    if named["tail"] not in tails: fault(f"{w}: unknown tail {named['tail']}")
    for x in filter(None, named["more"].split("+")):
        if x not in more: fault(f"{w}: unknown {x}")
    # the same outline, about the same height, pattern, fins and extras: then only the colours tell them apart
    key = (plain[0], int(plain[1]) // 8, plain[7], int(plain[8]) // 3, plain[9], named["fin"], named["tail"], named["more"])
    if key in looks: fault(f"{w}: drawn like {looks[key]}, but for the colours")
    looks[key] = en
    say("FishEn", en, 150); say("FishZh", zh, 150); say("LineEn", le, 420); say("LineZh", lz, 420)
    m = " | ".join("m" + x for x in named["more"].split("+") if x) or "0"
    mask = where(en, pl) if ra != "Legend" else 1 << list(waters).index({"Pier": "pier", "Reed": "reed", "Brook": "brook", "Mangrove": "mangrove", "Kelp": "kelp", "Ferry": "ferry", "Reef": "reef", "Rain": "rain", "IceEdge": "ice", "BlueWater": "blue", "Trench": "trench", "FarLight": "light"}[pl])
    fish.append(f"    {{0x{mask:x}ull, {a}, {z}, {bits(w, pl, places, lambda x: f'P(k{x})')}, {bits(w, ho, hours, lambda x: 'h' + x)}, {bits(w, se, seasons, lambda x: 's' + x)}, {bits(w, sk, skies, lambda x: 'w' + x)}, {la}, k{ra}, b{ba}, i{bi}, g{fi}, {force}, {kin[family]}, {int(guard)}, "
                f"{{f{plain[0]}, {plain[1]}, {', '.join('k' + x for x in plain[2:7])}, p{plain[7]}, {plain[8]}, p{plain[9]}, {plain[10]}, k{plain[11]}, d{named['fin']}, t{named['tail']}, {m}}}}},      // {en}")

if faults: print("\n".join(faults[:60])); print(len(faults), "faults"); sys.exit(1)

# ---- packing: blocks of at most 8 KB, each language by itself (it packs better, and only one is shown) ----
order = sorted(sections, key=lambda k: list(sections).index(k)); texts, ids = [], []
for k in order: ids.append((k, len(texts), len(sections[k]))); texts += [t.encode() + b"\0" for t in sections[k]]
print(len(fish), "animals in", len(kin), "families,", len(texts), "texts,", sum(map(len, texts)), "bytes")
print("kinds at each water: " + ", ".join(f"{w} {n}" for w, n in zip(waters, count_at)))
if nowhere: print(f"at home nowhere ({len(nowhere)}): " + ", ".join(nowhere))
if "--check" in sys.argv: sys.exit(0)
note = "// Written by tools/gen_tidings.py from content/tidings/. Do not edit.\n"
def put(path, data):      # a file that has not changed keeps its date, and nothing is built again because of it
    data = data if isinstance(data, bytes) else data.encode()
    if not path.exists() or path.read_bytes() != data: path.write_bytes(data)
put(out / "water_rows.inc", note + "\n".join(water_rows) + "\n")
# the table of the animals, as the compiler lays it out: both processors are little-endian and align alike (fish.h asserts the size)
with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t); (t / "rows.cc").write_text('''#include <cstdio>
#include "angler/fish.h"
using namespace games; using namespace games::tide;
static Species k[] = {
%s
};
const Species* games::tide::kFish = k;
const char* games::tide::Text(int) { return ""; }
int main() {      // each is drawn once, to see how high it is
    for (int i = 0; i < int(sizeof k / sizeof *k); ++i) { Pen p(200, 200); p.Clear(); Dress d; d.t = 0.5f; d.plate = true; DrawFish(p, i, 100, 100, 60, d); int a = 999, b = -1; for (int j = 0; j < 40000; ++j) if (p.data[j]) a = std::min(a, j / 200), b = std::max(b, j / 200); k[i].high = uint8_t((b - a + 1) * 100 / 60); }
    fwrite(k, sizeof *k, sizeof k / sizeof *k, stdout);
}
''' % "\n".join(fish))
    subprocess.run(["g++", "-std=gnu++20", "-O1", "-w", "-I", here / "src", "-I", here / "include", "-o", t / "rows", t / "rows.cc", *(here / "src" / f for f in ("angler/fish_art.cc", "angler/fish_data.cc", "pen.cc", "parts.cc", "cards.cc", "keep.cc"))], check=True); table = subprocess.run([t / "rows"], check=True, capture_output=True).stdout
at, where_ = 0, []
for t in texts: where_.append(at); at += len(t)
blocks = {"where": struct.pack(f"<{len(where_)}I", *where_), "text": b"".join(texts), "fish": table}
ids_ = "enum TextId : int {\n" + "".join(f"    x{k} = {b}, n{k} = {n},\n" for k, b, n in ids) + f"    kTexts = {len(texts)}\n}};\nconstexpr int kFishCount = {len(fish)};\n"
key = zlib.crc32((ids_ + str(len(table)) + (here / "src/angler/fish.h").read_text()).encode()); blocks["id"] = struct.pack("<I", key)      # program and file must agree on the numbers, not on the words
put(out / "pack_ids.inc", note + ids_ + f"constexpr uint32_t kContentKey = 0x{key:08x};\n")
body, table_ = b"", b""; begin = 16 + 24 * len(blocks); begin += -begin % 8
for name, d in blocks.items(): table_ += struct.pack("<16sII", name.encode(), begin + len(body), len(d)); body += d + bytes(-len(d) % 8)
rest = table_.ljust(begin - 16, b"\0") + body
put(here / "content" / "tidings.pak", struct.pack("<4sIII", b"PACK", len(blocks), 16 + len(rest), zlib.crc32(rest)) + rest); print("content/tidings.pak", 16 + len(rest), "bytes")
