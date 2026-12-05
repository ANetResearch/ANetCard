"""Marks and badges of the striped wordmark family (kLLM, TokenHub, TokenBox).

Both follow the kLLM originals (kllm-mark.svg, kllm-badge.svg):
- Mark: 512 square. Black rounded square (14..498, corner 112); a red seam (stroke 34) on a rounded square inset
  to 61..451 (corner 73), open on the bottom edge from x 260 to 372; one letter in red with white seams, centred
  where the kLLM k is centred (bbox centre 250.98, 256). Letter scale 2.6 (the kLLM original used 2.85).
- Badge: the wordmark in red with white seams on a black plate with slanted sides (slope 0.22166), corners
  rounded at 42 units, stroke 12.8; a red seam (stroke 25.7) inset 20 units with corners at 22, open on the bottom
  edge for the tagline, whose gap ends 30 units before the bottom-right corner. Tagline in Inter Black Italic
  (opsz 14), 29.867 units, tracking 0.09 em, case-sensitive bullet, baseline 159.714.
Usage: python3 marks.py OUT_DIR WORDMARK_PY FONT_TTF FONTTOOLS_DIR
"""
import importlib.util
import sys

OUT, WM, FONT, FT = sys.argv[1:5]
sys.path.insert(0, FT)
from fontTools.pens.boundsPen import BoundsPen  # noqa: E402
from fontTools.pens.svgPathPen import SVGPathPen  # noqa: E402
from fontTools.pens.transformPen import TransformPen  # noqa: E402
from fontTools.ttLib import TTFont  # noqa: E402

spec = importlib.util.spec_from_file_location("wm", WM)
wm = importlib.util.module_from_spec(spec)
spec.loader.exec_module(wm)

RED, BLACK, WHITE = "#E93024", "#000000", "#FFFFFF"
ALL_SEAMS = "pixel"
B1, B2, B3 = (40, 55), (61, 76), (83, 100)
# H for the mark: 100 wide like the lower-case letters (the wordmark's H is 120 wide and too wide for the square).
MARK_LETTERS = {
    "H": (100, [wm.rect(0, 40, 0, 34), wm.rect(60, 100, 0, 34)] + wm.bars(B1, (0, 100))
          + wm.bars(B2, (0, 40), (60, 100)) + wm.bars(B3, (0, 40), (60, 100))),
}


def f(v):
    return wm.fmt(v)


def glyph(ch):
    return MARK_LETTERS.get(ch) or wm.LETTERS[ch]


ROW_SAMPLE = {0: 5, 10: 15, 20: 25, 30: 32, 40: 45, 50: 52, 60: 65, 70: 73, 80: 85, 90: 95}


def pixel_glyph(ps):
    """The solid letter the stripes are cut from: a pixel glyph on the 10-unit grid. Each 10-unit row takes the
    letter's coverage inside a band in that row; the bands (0-34, 40-55, 61-76, 83-100) cover a part of every row.
    Adjacent rows overlap by one unit where both hold ink, so the fill has no hairline at the row joins."""
    rows = [(r, wm.coverage(ps, y)) for r, y in sorted(ROW_SAMPLE.items())]
    out = []
    for i, (r, cov) in enumerate(rows):
        out += [wm.rect(a, b, r, r + 10) for a, b in cov]
        if i + 1 < len(rows):
            for a, b in cov:
                for c, d in rows[i + 1][1]:
                    lo, hi = max(a, c), min(b, d)
                    if hi > lo:
                        out.append(wm.rect(lo, hi, r + 9.5, r + 10.5))
    return out


def word_polys(text, closed=(), dx=0):
    polys, x = [], dx
    for ch in text:
        w, ps = glyph(ch)
        polys += wm.sheared(pixel_glyph(ps) if closed == "pixel" else wm.close_seams(ps, closed), x)
        x += w + wm.GAP
    return polys, x - wm.GAP


def d_of(polys, sx=1.0, tx=0.0, ty=0.0):
    return "".join("M" + "L".join("%s %s" % (f(x * sx + tx), f(y * sx + ty)) for x, y in poly) + "Z" for poly in polys)


def bounds(polys):
    xs = [x for p in polys for x, _ in p]
    ys = [y for p in polys for _, y in p]
    return min(xs), min(ys), max(xs), max(ys)


# ---- mark -------------------------------------------------------------------------------------------------------
MARK_SCALE = 2.6
MARK_CENTRE = (250.98, 256.0)
MARK_PLATE = ('<path d="M386 498L126 498C64.14 498 14 447.86 14 386L14 126C14 64.14 64.14 14 126 14L386 14C447.86 14 '
              '498 64.14 498 126L498 386C498 447.86 447.86 498 386 498Z" fill="#000000"/>\n'
              '<path d="M260 451L134 451C93.68 451 61 418.32 61 378L61 134C61 93.68 93.68 61 134 61L378 61C418.32 61 451 '
              '93.68 451 134L451 378C451 418.32 418.32 451 378 451L372 451" fill="none" stroke="#E93024" stroke-width="34"/>\n')


def mark(letter, label):
    stripes, _ = word_polys(letter)
    solid, _ = word_polys(letter, ALL_SEAMS)
    x0, y0, x1, y1 = bounds(stripes)
    s = MARK_SCALE
    tx = MARK_CENTRE[0] - s * (x0 + x1) / 2
    ty = MARK_CENTRE[1] - s * (y0 + y1) / 2
    return ('<svg xmlns="http://www.w3.org/2000/svg" width="512" height="512" viewBox="0 0 512 512" role="img" aria-label="%s">\n'
            '<title>%s</title>\n%s<path fill="#FFFFFF" d="%s"/>\n<path fill="#E93024" d="%s"/>\n</svg>\n'
            % (label, label, MARK_PLATE, d_of(solid, s, tx, ty), d_of(stripes, s, tx, ty)))


# ---- tagline ----------------------------------------------------------------------------------------------------
TAG_SIZE, TAG_TRACK, TAG_BASE, TAG_SHEAR = 29.867, 0.09, 159.714, 0.0


def tagline(text):
    font = TTFont(FONT)
    gs, cmap, hm = font.getGlyphSet(), font.getBestCmap(), font["hmtx"]
    s = TAG_SIZE / font["head"].unitsPerEm
    pen, bp, x = SVGPathPen(gs), BoundsPen(gs), 0.0
    for ch in text:
        g = "bullet.case" if ch == "•" else cmap[ord(ch)]
        m = (s, 0, 0, -s, x, TAG_BASE)
        gs[g].draw(TransformPen(pen, m))
        gs[g].draw(TransformPen(bp, m))
        x += hm[g][0] * s + TAG_TRACK * TAG_SIZE
    return pen.getCommands(), bp.bounds


# ---- badge ------------------------------------------------------------------------------------------------------
SLOPE = 0.22166
TOP, BOT = -62.85, 168.85
RING_TOP, RING_BOT = -42.85, 148.85


def x_at(x_top, y_top, y):
    return x_top - (y - y_top) * SLOPE


def rounded(corners, d, closed=True, start=None):
    """Path through the corners with each corner rounded: tangent points d along each edge (measured in y on the
    slanted edges, in x on the horizontal ones), cubic controls 55.23 % of the way to the corner."""
    k = 0.5523
    n = len(corners)
    segs = []
    for i in range(n):
        p, c, q = corners[i - 1], corners[i], corners[(i + 1) % n]

        def toward(a, b):
            dx, dy = a[0] - b[0], a[1] - b[1]
            t = d / abs(dy) if abs(dy) > 1e-6 else d / abs(dx)
            return (b[0] + dx * t, b[1] + dy * t)
        a, b = toward(p, c), toward(q, c)
        c1 = (a[0] + (c[0] - a[0]) * k, a[1] + (c[1] - a[1]) * k)
        c2 = (b[0] + (c[0] - b[0]) * k, b[1] + (c[1] - b[1]) * k)
        segs.append((a, c1, c2, b))
    return segs


def name_polys(first, rest, closed=()):
    """Both parts of a name, with the wider gap where the colour changes in the wordmark."""
    a, end = word_polys(first, closed)
    b, _ = word_polys(rest, closed, end + wm.CHANGE_GAP)
    return a + b


def badge(first, rest, tag, label):
    stripes = name_polys(first, rest)
    solid = name_polys(first, rest, ALL_SEAMS)
    x0, _, x1, _ = bounds(stripes)
    W = x1 - x0
    stripes = [[(x - x0, y) for x, y in p] for p in stripes]
    solid = [[(x - x0, y) for x, y in p] for p in solid]
    # plate: sharp corners TL, TR, BR, BL (kLLM: W = 459.63 gives -58.75, 566.95, 515.59, -110.11)
    tl, tr = (-58.75, TOP), (W + 107.32, TOP)
    br, bl = (x_at(tr[0], TOP, BOT), BOT), (x_at(tl[0], TOP, BOT), BOT)
    segs = rounded([tl, tr, br, bl], 42)
    plate = "M%s %s" % (f(segs[-1][3][0]), f(segs[-1][3][1]))
    for a, c1, c2, b in segs:
        plate += "L%s %sC%s %s %s %s %s %s" % (f(a[0]), f(a[1]), f(c1[0]), f(c1[1]), f(c2[0]), f(c2[1]), f(b[0]), f(b[1]))
    plate += "Z"
    # ring: inset 20, corners at 22, open on the bottom edge around the tagline
    rtl, rtr = (-43.18, RING_TOP), (W + 82.89, RING_TOP)
    rbr, rbl = (x_at(rtr[0], RING_TOP, RING_BOT), RING_BOT), (x_at(rtl[0], RING_TOP, RING_BOT), RING_BOT)
    rs = rounded([rtl, rtr, rbr, rbl], 22)  # corners in order TL, TR, BR, BL; each seg = (in, c1, c2, out)
    tag_d, (tx0, _, tx1, _) = tagline(tag)
    gap_end = rs[2][3][0] - 30          # 30 units before the bottom-right corner's tangent point
    shift = gap_end - 26.5 - tx1        # tagline right edge 26.5 units inside the gap
    gap_start = tx0 + shift - 26.5
    seq = [rs[3], rs[0], rs[1], rs[2]]  # BL, TL, TR, BR: from the gap's start leftwards round to the gap's end
    ring = "M%s %s" % (f(gap_start), f(RING_BOT))
    for a, c1, c2, b in seq:
        ring += "L%s %sC%s %s %s %s %s %s" % (f(a[0]), f(a[1]), f(c1[0]), f(c1[1]), f(c2[0]), f(c2[1]), f(b[0]), f(b[1]))
    ring += "L%s %s" % (f(gap_end), f(RING_BOT))
    # frame: the plate's outer edge plus half its stroke
    pad = 6.4
    minx = bl[0] - pad
    maxx = tr[0] + pad
    width, height = maxx - minx, (BOT - TOP) + 2 * pad + 0.0
    ox, oy = -minx, -(TOP - pad)
    return ('<svg xmlns="http://www.w3.org/2000/svg" width="%s" height="%s" viewBox="0 0 %s %s" role="img" aria-label="%s">\n'
            '<title>%s</title>\n<g transform="translate(%s %s)">\n'
            '<path d="%s" fill="#000000" stroke="#000000" stroke-width="12.8" stroke-linejoin="round"/>\n'
            '<path d="%s" fill="none" stroke="#E93024" stroke-width="25.7"/>\n'
            '<path fill="#FFFFFF" d="%s"/>\n<path fill="#E93024" d="%s"/>\n'
            '<path fill="#FFFFFF" transform="translate(%s 0)" d="%s"/>\n</g>\n</svg>\n'
            % (f(width), f(height), f(width), f(height), label, label, f(ox), f(oy), plate, ring,
               d_of(solid), d_of(stripes), f(shift), tag_d))


if __name__ == "__main__":
    jobs = {
        "kllm-mark.svg": mark("k", "kLLM"),
        "tokenhub-mark.svg": mark("H", "TokenHub"),
        "tokenbox-mark.svg": mark("B", "TokenBox"),
        "kllm-badge-rebuilt.svg": badge("k", "LLM", "SEAL • SERVE • RUN", "kLLM: Seal, Serve, Run"),
        "tokenhub-badge.svg": badge("Token", "Hub", "UNIFY • SECURE • AUDIT", "TokenHub: Unify, Secure, Audit"),
        "tokenbox-badge.svg": badge("Token", "Box", "KEEP • GUARD • ACT", "TokenBox: Keep, Guard, Act"),
    }
    for name, svg in jobs.items():
        open("%s/%s" % (OUT, name), "w").write(svg)
        print("wrote", name)
