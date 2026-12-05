"""Wordmarks in the construction of the kLLM wordmark (kllm.agentnetwork.org.cn/brand/kllm-wordmark-*.svg).

The kLLM wordmark is drawn, not set: every letter is made of axis-aligned pieces on a 10-unit grid in four
horizontal bands (y 0-34, 40-55, 61-76, 83-100; lower-case letters start at y 20), stems 40 units wide, sheared by
x' = x + 0.1763 * (100 - y). Letters are 12 units apart; the colour changes after the first part, with 18 units at the
change (k | LLM). This script defines letters as orthogonal polygons in unsheared units, rebuilds kLLM to check the
rules against the original, then writes TokenHub and TokenBox in a light and a dark version; the light version closes the lowest seam.
Usage: python3 -I wordmark.py OUT_DIR
"""
import re
import sys

S = 0.1763
GAP, CHANGE_GAP = 12, 18


def rect(x0, x1, y0, y1):
    return [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]


B0, B0X, B1, B2, B3 = (0, 34), (20, 34), (40, 55), (61, 76), (83, 100)


def bars(band, *spans):
    return [rect(a, b, band[0], band[1]) for a, b in spans]


# Letters: (advance width, polygons). Upper case from y 0, lower case from y 20 (x-height), baseline y 100.
LETTERS = {
    # The k of kLLM, as drawn in the original.
    "k": (100, [rect(0, 40, 0, 34),
                [(60, 20), (100, 20), (100, 30), (90, 30), (90, 34), (50, 34), (50, 30), (60, 30)],
                [(0, 40), (80, 40), (80, 50), (70, 50), (70, 55), (0, 55)],
                [(0, 61), (80, 61), (80, 70), (90, 70), (90, 76), (50, 76), (50, 70), (40, 70), (40, 76), (0, 76)],
                rect(0, 40, 83, 100), rect(60, 100, 83, 100)]),
    "L": (80, bars(B0, (0, 40)) + bars(B1, (0, 40)) + bars(B2, (0, 40)) + bars(B3, (0, 80))),
    "M": (140, [[(0, 0), (40, 0), (40, 20), (100, 20), (100, 0), (140, 0), (140, 34), (0, 34)]]
          + bars(B1, (0, 40), (60, 80), (100, 140)) + bars(B2, (0, 40), (100, 140)) + bars(B3, (0, 40), (100, 140))),
    # New letters in the same rules.
    "T": (120, [[(0, 0), (120, 0), (120, 20), (80, 20), (80, 34), (40, 34), (40, 20), (0, 20)]]
          + bars(B1, (40, 80)) + bars(B2, (40, 80)) + bars(B3, (40, 80))),
    "o": (100, bars(B0X, (0, 100)) + bars(B1, (0, 40), (60, 100)) + bars(B2, (0, 40), (60, 100)) + bars(B3, (0, 100))),
    # e: a closed eye of 20 x 10 units in the second band, open to the right in the third.
    "e": (100, bars(B0X, (0, 100)) + [[(0, 40), (40, 40), (40, 50), (60, 50), (60, 40), (100, 40), (100, 55), (0, 55)]]
          + bars(B2, (0, 40)) + bars(B3, (0, 100))),
    "n": (100, bars(B0X, (0, 100)) + bars(B1, (0, 40), (60, 100)) + bars(B2, (0, 40), (60, 100))
          + bars(B3, (0, 40), (60, 100))),
    "H": (120, bars(B0, (0, 40), (80, 120)) + bars(B1, (0, 120)) + bars(B2, (0, 40), (80, 120))
          + bars(B3, (0, 40), (80, 120))),
    "u": (100, bars(B0X, (0, 40), (60, 100)) + bars(B1, (0, 40), (60, 100)) + bars(B2, (0, 40), (60, 100))
          + bars(B3, (0, 100))),
    "b": (100, [[(0, 0), (40, 0), (40, 20), (100, 20), (100, 34), (0, 34)]] + bars(B1, (0, 40), (60, 100))
          + bars(B2, (0, 40), (60, 100)) + bars(B3, (0, 100))),
    # B: a pixel B. Top bar to row 10, then a counter 20 wide down to the waist; waist and bottom bar stop short
    # on the right (rows 90-100 and the waist at 90), so both bowls read.
    "B": (100, [[(0, 0), (90, 0), (90, 10), (100, 10), (100, 34), (60, 34), (60, 10), (40, 10), (40, 34), (0, 34)]]
          + bars(B1, (0, 90)) + bars(B2, (0, 40), (60, 100))
          + [[(0, 83), (100, 83), (100, 90), (90, 90), (90, 100), (0, 100)]]),
    # x: feet and arms as the k's (0-40, 60-100); the middle bands step in and out by 10 units.
    "x": (100, bars(B0X, (0, 40), (60, 100))
          + [[(10, 40), (90, 40), (90, 50), (80, 50), (80, 55), (20, 55), (20, 50), (10, 50)]]
          + [[(20, 61), (80, 61), (80, 70), (90, 70), (90, 76), (10, 76), (10, 70), (20, 70)]]
          + bars(B3, (0, 40), (60, 100))),
}


SEAMS = {"upper": (34, 40), "middle": (55, 61), "lower": (76, 83)}


def coverage(polys, y):
    """The x intervals inside the polygons on the line at height y (even-odd per polygon, then the union)."""
    spans = []
    for poly in polys:
        xs = sorted(x0 for (x0, y0), (x1, y1) in zip(poly, poly[1:] + poly[:1])
                    if x0 == x1 and min(y0, y1) < y < max(y0, y1))
        spans += [(xs[i], xs[i + 1]) for i in range(0, len(xs) - 1, 2)]
    spans.sort()
    out = []
    for a, b in spans:
        if out and a <= out[-1][1]:
            out[-1] = (out[-1][0], max(out[-1][1], b))
        else:
            out.append((a, b))
    return out


def close_seams(polys, closed):
    """Bridges each closed seam where ink lies both above and below it. The bridge overlaps the ink by one unit
    on each side, so the fill has no hairline at the joins; all polygons run clockwise, so the overlap stays ink."""
    out = list(polys)
    for name in closed:
        top, bottom = SEAMS[name]
        above, below = coverage(polys, top - 0.5), coverage(polys, bottom + 0.5)
        for a0, a1 in above:
            for b0, b1 in below:
                lo, hi = max(a0, b0), min(a1, b1)
                if hi - lo >= 10:
                    out.append(rect(lo, hi, top - 1, bottom + 1))
    return out


def clockwise(poly):
    return sum(x0 * y1 - x1 * y0 for (x0, y0), (x1, y1) in zip(poly, poly[1:] + poly[:1])) > 0


def fmt(v):
    s = "%.2f" % v
    return s.rstrip("0").rstrip(".") if "." in s else s


def sheared(polys, dx):
    return [[(x + dx + S * (100 - y), y) for x, y in poly] for poly in polys]


def path(polys, shift):
    return "".join("M" + "L".join("%s %s" % (fmt(x - shift), fmt(y)) for x, y in poly) + "Z" for poly in polys)


def layout(first, rest, closed=()):
    """Paths of the two parts and the width of the viewBox, which is trimmed to the ink on both sides."""
    x, parts = 0, []
    for i, word in enumerate((first, rest)):
        if i == 1:
            x += CHANGE_GAP - GAP
        polys = []
        for ch in word:
            w, ps = LETTERS[ch]
            polys += sheared(close_seams(ps, closed), x)
            x += w + GAP
        parts.append(polys)
    xs = [px for polys in parts for poly in polys for px, _ in poly]
    left, right = min(xs), max(xs)
    return [path(polys, left) for polys in parts], right - left


def svg(first, rest, ink, accent, closed=()):
    (a, b), width = layout(first, rest, closed)
    name = first + rest
    return ('<svg xmlns="http://www.w3.org/2000/svg" width="%s" height="100" viewBox="0 0 %s 100" role="img" '
            'aria-label="%s">\n<title>%s</title>\n<path fill="%s" d="%s"/>\n<path fill="%s" d="%s"/>\n</svg>\n'
            % (fmt(width), fmt(width), name, name, ink, a, accent, b))


def points(d):
    return [tuple(round(float(v), 1) for v in p) for p in re.findall(r"([\d.]+) ([\d.]+)", d)]


if __name__ == "__main__":
    out = sys.argv[1]
    original = open(sys.argv[2]).read() if len(sys.argv) > 2 else None
    if original:
        mine = svg("k", "LLM", "#1A1C1F", "#E93024")
        want = re.findall(r' d="([^"]+)"', original)
        got = re.findall(r' d="([^"]+)"', mine)
        same = [sorted(points(w)) == sorted(points(g)) for w, g in zip(want, got)]
        print("kLLM rebuilt from the rules: k %s, LLM %s; width %s (original 459.63)"
              % (same[0], same[1], re.search(r'width="([^"]+)"', mine).group(1)))
    for first, rest in (("Token", "Hub"), ("Token", "Box")):
        # The light version closes the lowest seam: on a light ground the white seams of eight letters read
        # too dense. The dark version keeps all three.
        for theme, ink, closed in (("light", "#1A1C1F", ("lower",)), ("dark", "#F9FAFB", ())):
            name = "%s-wordmark-%s.svg" % ((first + rest).lower(), theme)
            open("%s/%s" % (out, name), "w").write(svg(first, rest, ink, "#E93024", closed))
            print("wrote", name)
