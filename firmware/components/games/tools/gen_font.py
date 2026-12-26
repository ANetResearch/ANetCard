#!/usr/bin/env python3
"""Cuts the pixel typeface of the games down to what they write: ASCII and every Chinese character in a string literal of this component.

    gen_font.py fusion-pixel-12px-proportional-zh_hans.ms.bitmap.ttf

Writes src/font_data.inc. Typeface: Fusion Pixel 12px, SIL Open Font License 1.1 (licenses/), github.com/TakWolf/fusion-pixel-font.
"""
import pathlib, re, sys
from PIL import Image, ImageDraw, ImageFont

here = pathlib.Path(__file__).resolve().parent.parent
font = ImageFont.truetype(sys.argv[1], 12)
chars = {chr(c) for c in range(33, 127)} | set("…·“”’，。！？、：")
for f in sorted((here / "src").rglob("*.cc")) + sorted((here / "src").rglob("*.h")) + sorted((here / "include").rglob("*.h")):
    for s in re.findall(r'"((?:[^"\\\n]|\\.)*)"', f.read_text()):
        chars |= {c for c in s if ord(c) > 0x2E7F}
rows, bits, base = [], [], 11
for c in sorted(chars):
    im = Image.new("1", (24, 24)); d = ImageDraw.Draw(im); d.fontmode = "1"; d.text((4, 4 + base), c, font=font, fill=1, anchor="ls")
    box = im.getbbox() or (4, 4, 5, 5)
    x0, y0, x1, y1 = box
    rows.append((ord(c), round(font.getlength(c)), x0 - 4, y0 - 4 - base, x1 - x0, y1 - y0, len(bits)))
    for y in range(y0, y1): bits.append(sum(1 << (x - x0) for x in range(x0, x1) if im.getpixel((x, y))))
o = ["// Written by tools/gen_font.py. Fusion Pixel 12px, SIL Open Font License 1.1 (licenses/).", "constexpr Glyph kGlyphs[] = {"]
o += [f"    {{0x{a:x}, {b}, {c}, {d}, {e}, {f}, {g}}}," for a, b, c, d, e, f, g in rows]
o += ["};", "constexpr uint16_t kRows[] = {"] + ["    " + ", ".join(f"0x{b:x}" for b in bits[i:i + 24]) + "," for i in range(0, len(bits), 24)] + ["};"]
(here / "src" / "font_data.inc").write_text("\n".join(o) + "\n")
print(len(rows), "glyphs,", len(bits), "rows")
