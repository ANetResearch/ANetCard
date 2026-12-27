#!/usr/bin/env python3
"""Packs the portraits of the people whom the small fishing game shares with the large one (128 x 128 pixels, 32 colours).

    gen_faces.py <folder with cole-calm.png, bartleby-calm.png, yong-calm.png>

Writes src/portraits.inc: of each face the colours, where each of its rows begins, and the rows as runs: a byte is colour * 8 + length (1..7), or colour * 8 and the length in the
next byte. Only the rows that a page can show are kept. The pixels are shown one to one, never larger and never blended.
"""
import pathlib, sys
from PIL import Image

ROWS, WHO = 92, ["cole", "bartleby", "yong"]
out, total = ["// Written by tools/gen_faces.py from the portraits of the large game.", f"constexpr int kFaceRows = {ROWS};"], 0
data, begins, colours = [], [], []
for who in WHO:
    im = Image.open(pathlib.Path(sys.argv[1]) / f"{who}-calm.png").convert("RGB"); assert im.size == (128, 128)
    rows = [[im.getpixel((x, y)) for x in range(128)] for y in range(ROWS)]; pal = sorted({c for r in rows for c in r}); assert len(pal) <= 32
    colours.append([r << 16 | g << 8 | b for r, g, b in pal] + [0] * (32 - len(pal)))
    for r in rows:
        begins.append(len(data)); x = 0
        while x < 128:
            k = x
            while k < 128 and r[k] == r[x]: k += 1
            c, n = pal.index(r[x]), k - x; data += [c << 3 | n] if n < 8 else [c << 3, n]; x = k
assert len(data) < 65536
def lines(v, n, f): return ["    " + ", ".join(f(a) for a in v[i:i + n]) + "," for i in range(0, len(v), n)]
out += [f"constexpr uint32_t kFaceColours[{len(WHO)}][32] = {{"] + ["    {" + ", ".join(f"0x{c:06x}" for c in p) + "}," for p in colours] + ["};"]
out += ["constexpr uint16_t kFaceAt[] = {"] + lines(begins, 24, str) + ["};", "constexpr uint8_t kFaceRuns[] = {"] + lines(data, 40, str) + ["};"]
here = pathlib.Path(__file__).resolve().parent.parent
(here / "src" / "portraits.inc").write_text("\n".join(out) + "\n")
print(f"portraits.inc: {len(WHO)} faces, {len(data)} bytes of runs, {len(data) + 2 * len(begins) + 128 * len(WHO)} bytes in all")
