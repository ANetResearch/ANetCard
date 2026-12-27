#!/usr/bin/env python3
"""Packs the portraits of the people whom the small fishing game shares with the large one (128 x 128 pixels, 32 colours).

    gen_faces.py <folder with cole-calm.png, bartleby-calm.png ...>

Writes content/tidings/faces.bin, a block of the content of both editions; run gen_tidings.py afterwards. In it: how many faces there are and how many rows of each, their colours,
where each row begins, and the rows as runs: a byte is colour * 8 + length (1..7), or colour * 8 and the length in the next byte. Only the rows that a page can show are kept. The pixels
are shown one to one, never larger and never blended.
"""
import pathlib, struct, sys
from PIL import Image

ROWS, WHO = 92, ["cole", "bartleby", "yong", "xiaohong", "jules", "dou", "henrietta"]      # in the order of enum FaceId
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
out = struct.pack("<2I", len(WHO), ROWS) + b"".join(struct.pack("<32I", *p) for p in colours) + struct.pack(f"<{len(begins)}H", *begins) + bytes(data)
here = pathlib.Path(__file__).resolve().parent.parent
(here / "content" / "tidings" / "faces.bin").write_bytes(out)
print(f"faces.bin: {len(WHO)} faces, {len(out)} bytes")
