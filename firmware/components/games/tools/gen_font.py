#!/usr/bin/env python3
"""Cuts the pixel typeface of the games down to what they write: ASCII and every Chinese character in a string literal of this component
or in the packed texts of a game (content/*/*.txt).

    gen_font.py fusion-pixel-12px-proportional-zh_hans.ms.bitmap.ttf

Writes src/font_data.inc and, for the pocket edition, the same as a block of its content (content/tidings/pocket.fnt) and as a smaller one for the content in the
program (pocket_small.fnt); run gen_tidings.py afterwards. Typeface: Fusion Pixel 12px, SIL Open Font License 1.1 (licenses/), github.com/TakWolf/fusion-pixel-font.
"""
import pathlib, re, struct, sys
from PIL import Image, ImageDraw, ImageFont

here = pathlib.Path(__file__).resolve().parent.parent
font = ImageFont.truetype(sys.argv[1], 12)
chars = {chr(c) for c in range(33, 127)} | set("—…·“”’，。！？、：") | set("凌志峰鹏派锡慧")      # the last: the names of the family and its friends, whether a text has them yet or not
for f in sorted((here / "src").rglob("*.cc")) + sorted((here / "web").rglob("*.cc")) + sorted((here / "src").rglob("*.h")) + sorted((here / "include").rglob("*.h")):
    for s in re.findall(r'"((?:[^"\\\n]|\\.)*)"', f.read_text()):
        chars |= {c for c in s if ord(c) > 0x2E7F}
for f in sorted((here / "content").rglob("*.txt")):
    for l in f.read_text().split("\n"):
        if l[:1] != "#": chars |= {c for c in l if ord(c) > 0x2E7F}
none = lambda c: bytes(font.getmask(c, mode="1"))      # how the typeface shows what it does not have
missing = [c for c in sorted(chars) if none(c) == none("\U000F1234")]
if missing: sys.exit("not in the typeface: " + " ".join(missing))
base = 11
def write(chars, name):
    rows, bits = [], []
    for c in sorted(chars):
        im = Image.new("1", (24, 24)); d = ImageDraw.Draw(im); d.fontmode = "1"; d.text((4, 4 + base), c, font=font, fill=1, anchor="ls")
        box = im.getbbox() or (4, 4, 5, 5)
        x0, y0, x1, y1 = box
        rows.append((ord(c), round(font.getlength(c)), x0 - 4, y0 - 4 - base, x1 - x0, y1 - y0, len(bits)))
        for y in range(y0, y1): bits.append(sum(1 << (x - x0) for x in range(x0, x1) if im.getpixel((x, y))))
    o = ["// Written by tools/gen_font.py. Fusion Pixel 12px, SIL Open Font License 1.1 (licenses/).", "constexpr Glyph kGlyphs[] = {"]
    o += [f"    {{0x{a:x}, {b}, {c}, {d}, {e}, {f}, {g}}}," for a, b, c, d, e, f, g in rows]
    o += ["};", "constexpr uint16_t kRows[] = {"] + ["    " + ", ".join(f"0x{b:x}" for b in bits[i:i + 24]) + "," for i in range(0, len(bits), 24)] + ["};"]
    if name.endswith(".fnt"): (here / "content" / "tidings" / name).write_bytes(struct.pack("<I", len(rows)) + b"".join(struct.pack("<IBbbBBxH", *r) for r in rows) + struct.pack(f"<{len(bits)}H", *bits))
    else: (here / "src" / name).write_text("\n".join(o) + "\n")
    print(name, len(rows), "glyphs,", len(bits), "rows")
write(chars, "font_data.inc"); write(chars, "pocket.fnt")
# The content in the program of the pocket edition ("Tidings" on the ESP32-C6 without its whole content): what stands in the sources of the pages of the old pier, and in the texts of content/tidepock.pak, written before this by gen_tidings.py
def block(d, name):
    for i in range(struct.unpack_from("<I", d, 4)[0]):
        n, at, size = struct.unpack_from("<16sII", d, 16 + 24 * i)
        if n.rstrip(b"\0") == name: return d[at:at + size]
pocket = {c for c in chars if ord(c) < 0x2E80} | set(block((here / "content" / "tidepock.pak").read_bytes(), b"text").decode())
used = {"app", "craft", "piece", "pocket", "radio", "sea", "sea_draw", "swing", "ui", "world"}
for f in [here / "src" / "angler" / (n + ".cc") for n in sorted(used)]: pocket |= {c for s in re.findall(r'"((?:[^"\\\n]|\\.)*)"', f.read_text()) for c in s}
pocket |= {c for s in re.findall(r'"((?:[^"\\\n]|\\.)*)"', (here / "src" / "angler" / "pages.cc").read_text()) for c in s}
write(pocket & chars, "pocket_small.fnt")
