#!/usr/bin/env python3
"""Cuts the pixel typeface of the games down to what they write: ASCII and every Chinese character in a string literal of this component
or in the packed texts of a game (content/*/*.txt).

    gen_font.py fusion-pixel-12px-proportional-zh_hans.ms.bitmap.ttf

Writes src/font_data.inc and, for the pocket edition, src/font_pocket.inc. Typeface: Fusion Pixel 12px, SIL Open Font License 1.1 (licenses/), github.com/TakWolf/fusion-pixel-font.
"""
import pathlib, re, sys
from PIL import Image, ImageDraw, ImageFont

here = pathlib.Path(__file__).resolve().parent.parent
font = ImageFont.truetype(sys.argv[1], 12)
chars = {chr(c) for c in range(33, 127)} | set("—…·“”’，。！？、：")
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
    (here / "src" / name).write_text("\n".join(o) + "\n")
    print(name, len(rows), "glyphs,", len(bits), "rows")
write(chars, "font_data.inc")
# The pocket edition ("Tidings" on the ESP32-C6): what stands in the sources of its pages and in its own packed file, written before this by gen_tidings.py
pocket = {c for c in chars if ord(c) < 0x2E80} | set((here / "content" / "tidepock.pak").read_bytes().decode(errors="ignore"))
left_out = {"book", "cert", "film", "globe", "home", "jump", "lands", "model", "story", "tanks", "tidings", "voyage", "works"}
for f in [f for f in sorted((here / "src" / "angler").glob("*.*")) if f.stem not in left_out] + sorted((here / "src").glob("*.cc")):
    if f.suffix in (".cc", ".h"): pocket |= {c for s in re.findall(r'"((?:[^"\\\n]|\\.)*)"', f.read_text()) for c in s}
write(pocket & chars, "font_pocket.inc")
