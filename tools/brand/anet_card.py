#!/usr/bin/env python3
"""ANet Card wordmark and mark, drawn by the ANet brand rules.

The ANet brand standard (anetresearch.github.io/ANet-Entertainment/brand/)
requires new product wordmarks to be drawn in the striped pixel letterform of
the kLLM wordmark, never set in a font: letters on a 10-unit grid, stems 40
units, counters 20, cut by four horizontal bands (0-34, 40-55, 61-76, 83-100;
lower case from y 20), sheared by x' = x + 0.1763 (100 - y). Letters sit 12
units apart, 18 at the colour change; the first part is light (#F9FAFB) or ink
(#1A1C1F), the second part logo red (#E93024). wordmark.py and marks.py in this
directory are the brand's own generators; this module adds the letters the
name needs (A, N, t, C, a, r, d) in the same rules and reuses their layout.

  "ANet" | "Card"      wordmark, dark and light versions
  C                    mark: the C on the black rounded square with the red seam

The product name is written "ANet Card"; in the wordmark the colour change
separates the two words, as in TokenHub and TokenBox.

Usage: python3 tools/brand/anet_card.py OUT_DIR    (writes SVG files and PNG previews)
"""
from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
_spec = importlib.util.spec_from_file_location("brand_wordmark", HERE / "wordmark.py")
wm = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(wm)

rect, bars = wm.rect, wm.bars
B0, B0X, B1, B2, B3 = wm.B0, wm.B0X, wm.B1, wm.B2, wm.B3

LIGHT, INK, RED, BLACK, WHITE = "#F9FAFB", "#1A1C1F", "#E93024", "#000000", "#FFFFFF"

# New letters, same construction. Upper case from y 0, lower case from y 20.
NEW_LETTERS = {
    # A: closed counter in the second band, crossbar in the third, open legs; the apex is stepped one cell in
    # at both top corners, as the B's top right corner.
    "A": (100, [[(10, 0), (90, 0), (90, 10), (100, 10), (100, 34), (0, 34), (0, 10), (10, 10)]]
          + bars(B1, (0, 40), (60, 100)) + bars(B2, (0, 100)) + bars(B3, (0, 40), (60, 100))),
    # N: built like the M (140 wide): the diagonal is a 20-unit piece that steps from the left stem in the first
    # band to the right stem in the third, leaving 20-unit counters on both sides in the second.
    "N": (140, bars(B0, (0, 60), (100, 140)) + bars(B1, (0, 40), (60, 80), (100, 140))
          + bars(B2, (0, 40), (80, 140)) + bars(B3, (0, 40), (100, 140))),
    # t: an ascender to y 0, the crossbar at x-height, a foot to the right.
    "t": (80, [[(0, 0), (40, 0), (40, 20), (80, 20), (80, 34), (0, 34)]]
          + bars(B1, (0, 40)) + bars(B2, (0, 40)) + bars(B3, (0, 80))),
    # C: open to the right in the middle bands; the left corners are stepped one cell.
    "C": (100, [[(10, 0), (100, 0), (100, 34), (0, 34), (0, 10), (10, 10)]]
          + bars(B1, (0, 40)) + bars(B2, (0, 40))
          + [[(0, 83), (100, 83), (100, 100), (10, 100), (10, 90), (0, 90)]]),
    # a: top bar, right stem, full middle bar, and a bowl with a 20 x 7 eye in the lowest band (as the e's eye).
    "a": (100, bars(B0X, (0, 100)) + bars(B1, (60, 100)) + bars(B2, (0, 100))
          + [[(0, 83), (40, 83), (40, 90), (60, 90), (60, 83), (100, 83), (100, 100), (0, 100)]]),
    # r: stem with the shoulder carried to the right at x-height.
    "r": (100, bars(B0X, (0, 100)) + bars(B1, (0, 40)) + bars(B2, (0, 40)) + bars(B3, (0, 40))),
    # d: the b mirrored: ascender on the right.
    "d": (100, [[(60, 0), (100, 0), (100, 34), (0, 34), (0, 20), (60, 20)]]
          + bars(B1, (0, 40), (60, 100)) + bars(B2, (0, 40), (60, 100)) + bars(B3, (0, 100))),
}
for _k, _v in NEW_LETTERS.items():
    wm.LETTERS.setdefault(_k, _v)

FIRST, REST = "ANet", "Card"


def wordmark_svg(theme: str = "dark") -> str:
    """theme 'dark' (light first part, for dark grounds) or 'light' (ink first part, lowest seam closed)."""
    if theme == "dark":
        return wm.svg(FIRST, REST, LIGHT, RED)
    return wm.svg(FIRST, REST, INK, RED, ("lower",))


def wordmark_parts(theme: str = "dark") -> tuple[list, list, float]:
    """Polygons of both parts (sheared, left edge at 0) and the total width, in 100-unit letter height."""
    closed = () if theme == "dark" else ("lower",)
    x, parts = 0, []
    for i, word in enumerate((FIRST, REST)):
        if i == 1:
            x += wm.CHANGE_GAP - wm.GAP
        polys = []
        for ch in word:
            w, ps = wm.LETTERS[ch]
            polys += wm.sheared(wm.close_seams(ps, closed), x)
            x += w + wm.GAP
        parts.append(polys)
    xs = [px for polys in parts for poly in polys for px, _ in poly]
    left, right = min(xs), max(xs)
    parts = [[[(px - left, py) for px, py in poly] for poly in polys] for polys in parts]
    return parts[0], parts[1], right - left


def render_wordmark(height: int, theme: str = "dark", supersample: int = 8) -> Image.Image:
    """RGBA raster of the wordmark at a letter height in pixels (anti-aliased by supersampling)."""
    first, rest, width = wordmark_parts(theme)
    k = height * supersample / 100.0
    w = int(width * k) + 2 * supersample
    h = height * supersample + 2 * supersample
    big = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw = ImageDraw.Draw(big)
    colours = (LIGHT if theme == "dark" else INK, RED)
    for polys, colour in zip((first, rest), colours):
        rgb = tuple(int(colour[i:i + 2], 16) for i in (1, 3, 5))
        for poly in polys:
            draw.polygon([(px * k + supersample, py * k + supersample) for px, py in poly], fill=rgb + (255,))
    return big.resize((w // supersample, h // supersample), Image.Resampling.LANCZOS)


# ---- mark -----------------------------------------------------------------------------------------------------
# The construction of marks.py (kLLM, TokenHub, TokenBox): 512 square, black rounded plate, red seam open at the
# bottom, one letter in red with white seams, scale 2.6, centred on (250.98, 256).
MARK_SCALE = 2.6
MARK_CENTRE = (250.98, 256.0)
ROW_SAMPLE = {0: 5, 10: 15, 20: 25, 30: 32, 40: 45, 50: 52, 60: 65, 70: 73, 80: 85, 90: 95}


def _pixel_glyph(ps):
    rows = [(r, wm.coverage(ps, y)) for r, y in sorted(ROW_SAMPLE.items())]
    out = []
    for i, (r, cov) in enumerate(rows):
        out += [rect(a, b, r, r + 10) for a, b in cov]
        if i + 1 < len(rows):
            for a, b in cov:
                for c, d in rows[i + 1][1]:
                    lo, hi = max(a, c), min(b, d)
                    if hi > lo:
                        out.append(rect(lo, hi, r + 9.5, r + 10.5))
    return out


def mark_svg(letter: str = "C", label: str = "ANet Card") -> str:
    w, ps = wm.LETTERS[letter]
    stripes = wm.sheared(ps, 0)
    solid = wm.sheared(_pixel_glyph(ps), 0)
    xs = [x for p in stripes for x, _ in p]
    ys = [y for p in stripes for _, y in p]
    s = MARK_SCALE
    tx = MARK_CENTRE[0] - s * (min(xs) + max(xs)) / 2
    ty = MARK_CENTRE[1] - s * (min(ys) + max(ys)) / 2

    def d_of(polys):
        return "".join("M" + "L".join("%s %s" % (wm.fmt(x * s + tx), wm.fmt(y * s + ty)) for x, y in poly) + "Z"
                       for poly in polys)

    plate = ('<path d="M386 498L126 498C64.14 498 14 447.86 14 386L14 126C14 64.14 64.14 14 126 14L386 14C447.86 14 '
             '498 64.14 498 126L498 386C498 447.86 447.86 498 386 498Z" fill="#000000"/>\n'
             '<path d="M260 451L134 451C93.68 451 61 418.32 61 378L61 134C61 93.68 93.68 61 134 61L378 61C418.32 61 '
             '451 93.68 451 134L451 378C451 418.32 418.32 451 378 451L372 451" fill="none" stroke="#E93024" '
             'stroke-width="34"/>\n')
    return ('<svg xmlns="http://www.w3.org/2000/svg" width="512" height="512" viewBox="0 0 512 512" role="img" '
            'aria-label="%s">\n<title>%s</title>\n%s<path fill="#FFFFFF" d="%s"/>\n<path fill="#E93024" d="%s"/>\n'
            '</svg>\n' % (label, label, plate, d_of(solid), d_of(stripes)))


# ---- lockup on the card's screen ------------------------------------------------------------------------------
def smiley(height: int) -> Image.Image:
    image = Image.open(HERE.parents[1] / "assets" / "brand" / "anet-smiley-dark.png").convert("RGBA")
    return image.resize((round(image.width * height / image.height), height), Image.Resampling.LANCZOS)


def screen_lockup(width: int = 320, height: int = 172, scale: int = 1) -> Image.Image:
    """End frame of the boot animations: the ANet smiley above the ANet Card wordmark, on black.

    The two are separate marks, not a combined logo: each keeps its clear space (a quarter of the smiley's
    width, half of the wordmark's letter height) and neither overlaps the other. Sized for the 320 x 172 glass
    with its rounded corners: smiley 80 px, wordmark letter height 22 px (brand minimum 16 px)."""
    w, h = width * scale, height * scale
    canvas = Image.new("RGB", (w, h), (0, 0, 0))
    mark = smiley(80 * scale)
    words = render_wordmark(22 * scale)
    gap = 24 * scale                                       # >= max(80/4, 22/2)
    total = mark.height + gap + words.height
    top = (h - total) // 2
    canvas.paste(mark, ((w - mark.width) // 2, top), mark)
    canvas.paste(words, ((w - words.width) // 2, top + mark.height + gap), words)
    return canvas


def main() -> None:
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "build/brand")
    out.mkdir(parents=True, exist_ok=True)
    (out / "anet-card-wordmark-dark.svg").write_text(wordmark_svg("dark"))
    (out / "anet-card-wordmark-light.svg").write_text(wordmark_svg("light"))
    (out / "anet-card-mark.svg").write_text(mark_svg("C"))
    render_wordmark(100).save(out / "anet-card-wordmark-dark.png")
    render_wordmark(100, "light").save(out / "anet-card-wordmark-light.png")
    screen_lockup().save(out / "anet-card-lockup-320x172.png")
    screen_lockup(scale=4).save(out / "anet-card-lockup-1280x688.png")
    sheet = Image.new("RGB", (1400, 360), (13, 13, 15))
    sheet.paste(render_wordmark(100), (40, 40), render_wordmark(100))
    light = Image.new("RGB", (1400, 160), (247, 248, 251))
    lw = render_wordmark(100, "light")
    light.paste(lw, (40, 30), lw)
    sheet.paste(light, (0, 200))
    sheet.save(out / "anet-card-wordmark-sheet.png")
    print("wrote", ", ".join(sorted(p.name for p in out.iterdir())))


if __name__ == "__main__":
    main()
