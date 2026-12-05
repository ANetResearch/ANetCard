"""The ANet smiley (speech bubble with a network and a face) as SVG, redrawn from the raster logo.

Geometry measured on anet-logo-b.png (1192 x 1212) and regularized: nodes 86 units with a corner radius of 14,
connectors 23 wide that stop 18 units short of each node, eyes 82, smile a circular arc (radius 272, width 42,
round caps) centred under the eyes, bubble ring a rounded rectangle (corner radius 119 on the centre line,
37 wide) with a V tail, and an outer border 40 wide.
Usage: python3 -I smiley.py OUT_DIR
"""
import math
import sys

RED, BLACK, WHITE = "#E93024", "#000000", "#FFFFFF"
NODE, NODE_R, LINE, GAP, EYE = 86, 14, 23, 18, 82
RING_W, BORDER = 37, 40
X0, X1, Y0, Y1, CORNER = 58, 1135, 57, 1031, 119
TAIL = ((656, Y1), (775, 1150), (874, Y1))
NODES = {"n1": (222, 248), "n2": (510, 248), "n3": (984, 248), "n4": (510, 461), "n5": (811, 461),
         "n6": (222, 641), "foot": (811, 880)}
FACE_X, EYE_Y, EYE_DX = 539, 661, 100.5
SMILE_R, SMILE_W, SMILE_CY, SMILE_HALF = 272, 42, 552.5, 41.9
H = NODE / 2 + GAP


def f(v):
    s = "%.2f" % v
    return s.rstrip("0").rstrip(".")


def bubble():
    """Centre line of the ring: rounded rectangle, the tail on the bottom edge."""
    r = CORNER
    (ta, ty), (tx, tt), (tb, _) = TAIL
    return ("M%s %sH%sA%s %s 0 0 1 %s %sV%sA%s %s 0 0 1 %s %sH%sL%s %sL%s %sH%sA%s %s 0 0 1 %s %sV%sA%s %s 0 0 1 %s %sZ"
            % tuple(map(f, (X0 + r, Y0, X1 - r, r, r, X1, Y0 + r, Y1 - r, r, r, X1 - r, Y1, tb, tx, tt, ta, Y1,
                            X0 + r, r, r, X0, Y1 - r, Y0 + r, r, r, X0 + r, Y0))))


def node(name, size=NODE):
    x, y = NODES[name] if name in NODES else name
    s = size / 2
    return '<rect x="%s" y="%s" width="%s" height="%s" rx="%s"/>' % (f(x - s), f(y - s), f(size), f(size), f(NODE_R))


def connectors():
    (x1, y1), (x2, _), (x3, _), (x4, y4), (x5, _), (_, y6), (_, yf) = (NODES[k] for k in ("n1", "n2", "n3", "n4", "n5", "n6", "foot"))
    k = 18  # centre-line radius of the bend
    d = [
        "M%s %sH%s" % (f(x1 + H), f(y1), f(x2 - H)),          # n1 - n2
        "M%s %sV%s" % (f(x1), f(y1 + H), f(y6 - H)),          # n1 - n6
        "M%s %sV%s" % (f(x2), f(y1 + H), f(y4 - H)),          # n2 - n4
        "M%s %sH%s" % (f(x4 + H), f(y4), f(x5 - H)),          # n4 - n5
        "M%s %sH%sA%s %s 0 0 0 %s %sV%s" % (f(x5 + H), f(y4), f(x3 - k), k, k, f(x3), f(y4 - k), f(y1 + H)),  # n5 - n3
        "M%s %sV%s" % (f(x5), f(y4 + H), f(yf - H)),          # n5 - foot
    ]
    return "".join(d)


def smile():
    a = math.radians(SMILE_HALF)
    sx, sy = FACE_X - SMILE_R * math.sin(a), SMILE_CY + SMILE_R * math.cos(a)
    ex = FACE_X + SMILE_R * math.sin(a)
    return "M%s %sA%s %s 0 0 0 %s %s" % (f(sx), f(sy), SMILE_R, SMILE_R, f(ex), f(sy))


def svg(variant):
    pad = BORDER + RING_W / 2
    minx, miny = X0 - pad, Y0 - pad
    w = X1 - X0 + 2 * pad
    h = TAIL[1][1] + pad - miny
    eyes = node((FACE_X - EYE_DX, EYE_Y), EYE) + node((FACE_X + EYE_DX, EYE_Y), EYE)
    if variant == "dark":
        label = "ANet smiley, dark face"
        body = ('<path d="%s" fill="%s" stroke="%s" stroke-width="%s" stroke-linejoin="round"/>\n'
                '<path d="%s" fill="none" stroke="%s" stroke-width="%s" stroke-linejoin="round"/>\n'
                % (bubble(), BLACK, BLACK, f(2 * pad), bubble(), RED, RING_W))
        reds = "".join(node(n) for n in ("n1", "n2", "n3", "n4", "n5", "n6"))
        inks = node("foot") + eyes
        ink, line_ink = WHITE, WHITE
    else:
        label = "ANet smiley, light face"
        # One red band from the outer edge to the ring's inner edge: a wide stroke under the white fill, then the
        # ring on top, so the band ends where the ring of the dark version ends.
        body = ('<path d="%s" fill="%s" stroke="%s" stroke-width="%s" stroke-linejoin="round" paint-order="stroke"/>\n'
                '<path d="%s" fill="none" stroke="%s" stroke-width="%s" stroke-linejoin="round"/>\n'
                % (bubble(), WHITE, RED, f(2 * pad), bubble(), RED, RING_W))
        reds = "".join(node(n) for n in ("n1", "n3", "n6"))
        inks = "".join(node(n) for n in ("n2", "n4", "n5", "foot")) + eyes
        ink, line_ink = BLACK, BLACK
    return ('<svg xmlns="http://www.w3.org/2000/svg" width="%s" height="%s" viewBox="%s %s %s %s" role="img" aria-label="%s">\n'
            '<title>%s</title>\n%s'
            '<g fill="%s">%s</g>\n<g fill="%s">%s</g>\n'
            '<path d="%s" fill="none" stroke="%s" stroke-width="%s"/>\n'
            '<path d="%s" fill="none" stroke="%s" stroke-width="%s" stroke-linecap="round"/>\n</svg>\n'
            % (f(w), f(h), f(minx), f(miny), f(w), f(h), label, label, body, RED, reds, ink, inks,
               connectors(), line_ink, LINE, smile(), line_ink, SMILE_W))


if __name__ == "__main__":
    for v in ("dark", "light"):
        open("%s/anet-smiley-%s.svg" % (sys.argv[1], v), "w").write(svg(v))
        print("wrote anet-smiley-%s.svg" % v)
