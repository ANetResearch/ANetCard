#!/usr/bin/env python3
"""Customizable ANet Card avatar: the brand smiley with accessories, as vector shapes.

This script is the single source of truth for the avatar artwork. Every part (the
base smiley and each accessory) is described with vector primitives in the design
space of the brand smiley (tools/brand/smiley.py, about 1192 x 1212 units): circles,
ellipses, rounded rectangles, filleted polygons, Bezier outlines and strokes. At
build time curves are flattened and strokes are expanded to polygons, then written
to firmware/main/avatar_data.h as compact int16 tables that the on-device renderer
(firmware/main/avatar.cc) fills with a nonzero-winding anti-aliased scanline
rasterizer.

Design language (keep new items consistent):
  - flat colours from the palette roles below, no gradients or shading; facial
    hair uses HAIR (a neutral grey), so that it never merges with the white smile;
  - stroke weights: W_FINE 23 (the connectors) for details, W_BOLD 42 (the smile)
    for primary lines; lines of about 1 px and less at 64 px get min_px=DETAIL,
    and an item that needs them below 64 px gets a heavier variant (fine());
  - corners: radius 14 on small parts (the nodes), 20-60 on larger ones;
  - separation by gaps, as in the logo: an accessory that crosses the bubble's
    edge is wrapped in a 40-unit halo of the border colour (EDGE, the bubble's own
    outer border); one that sits on the face in a 20-unit gap of the face colour;
    parts of one item are told apart by 16-18 unit gaps, not by outlines;
  - placement: hats sit on the top edge with their lower edge at most y=162, so
    that halo and gap stop short of the top row of nodes; eyewear centres on the
    eyes (EYE_L, EYE_R); mustaches sit between the eyes and the smile; neck items
    hang from the tail; everything, halos included, stays inside the canvas (the
    build checks it).

Outputs:
  firmware/main/avatar_data.h     tables for avatar.cc
  build/avatar/*.png, index.html  reference previews (a separate high-quality
                                  renderer: 16 sub-scanlines, exact span coverage)

Usage:
  python3 tools/make_avatar.py                 # header and previews
  python3 tools/make_avatar.py --header-only
  python3 tools/make_avatar.py --render CODE SIZE OUT.png
"""
from __future__ import annotations

import argparse
import math
import multiprocessing
import os
import struct
import sys
import zlib
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "brand"))
import smiley as brand  # noqa: E402

HEADER = ROOT / "firmware" / "main" / "avatar_data.h"
PREVIEW = ROOT / "build" / "avatar"

# ------------------------------------------------------------------ canvas ----
# The avatar canvas is a square in design units. The bubble (outer edge -0.5..1193.5
# by -1.5..1208.5) is centred horizontally; there is more room above it (hats) than
# below it (neck items hang from the tail).
VIEW_X0, VIEW_Y0, VIEW = -203.5, -280.0, 1600.0
Q = 2                      # vertices are stored in 1/Q units (half units)
TOL = 1.25                 # curve flattening tolerance, units (0.12 px at 150 px)

# Stroke and gap tokens.
W_FINE = brand.LINE        # 23
W_BOLD = brand.SMILE_W     # 42
HALO = brand.BORDER        # 40, the outer border of the bubble
GAP = 20                   # gap between face parts
OUTLINE_W = 30             # line weight of the outline style
DETAIL = 64                # min_px of fine details (lines of about 1 px and less)
SMALL = 48                 # below this the base smiley uses heavier lines
PIXEL_CELLS = 46           # the pixel style has at least this many cells across
PIXEL_VARIANT = 32         # size whose shape variants the pixel style uses

CX = (brand.X0 + brand.X1) / 2          # 596.5, bubble centre
FX, EY, EDX, EYE = brand.FACE_X, brand.EYE_Y, brand.EYE_DX, brand.EYE
EYE_L, EYE_R = (FX - EDX, EY), (FX + EDX, EY)
TAIL_TIP = brand.TAIL[1]                # (775, 1150)
PAD = brand.BORDER + brand.RING_W / 2   # 58.5

# ------------------------------------------------------------------ colours ---
ROLES = ["EDGE", "FACE", "RING", "NODE", "NODE2", "INK", "ACC", "ACC2", "DARK", "GOLD", "PINK", "HAIR"]
R = {name: i for i, name in enumerate(ROLES)}
HIDDEN = 0xFF

PALETTES = [
    # key, name, EDGE, FACE, RING, NODE, NODE2, INK, ACC, ACC2, DARK, GOLD, PINK, HAIR
    ("classic", "经典", "000000", "000000", "E93024", "E93024", "E93024", "FFFFFF", "E93024", "FFFFFF", "565A60", "F2B33D", "FF8E9E", "9A9FA6"),
    ("light", "浅色", "E93024", "FFFFFF", "E93024", "E93024", "000000", "000000", "1A1C1F", "FFFFFF", "565A60", "E8A317", "FF7F8E", "6F747A"),
    ("mono", "单色", "000000", "000000", "FFFFFF", "FFFFFF", "FFFFFF", "FFFFFF", "FFFFFF", "A1A5AA", "5C6066", "D1D4D7", "A1A5AA", "8F949A"),
    ("indigo", "靛蓝", "000000", "000000", "5B6CFF", "5B6CFF", "5B6CFF", "FFFFFF", "5B6CFF", "FFFFFF", "565A60", "F2B33D", "FF8E9E", "9A9FA6"),
    ("teal", "青绿", "000000", "000000", "12A594", "12A594", "12A594", "FFFFFF", "12A594", "FFFFFF", "565A60", "F2B33D", "FF8E9E", "9A9FA6"),
    ("amber", "琥珀", "000000", "000000", "F59E1B", "F59E1B", "F59E1B", "FFFFFF", "F59E1B", "FFFFFF", "565A60", "FFD36B", "FF8E9E", "9A9FA6"),
    ("rose", "玫红", "000000", "000000", "E8457C", "E8457C", "E8457C", "FFFFFF", "E8457C", "FFFFFF", "565A60", "F2B33D", "FFB3C4", "9A9FA6"),
]
STYLES = [("standard", "标准"), ("outline", "线框"), ("pixel", "像素")]
CATEGORIES = [("palette", "配色"), ("style", "风格"), ("hat", "头饰"), ("eyewear", "眼镜"), ("face", "面部"), ("neck", "颈部")]
ITEM_CATEGORIES = ["hat", "eyewear", "face", "neck"]

# Layers (z-order); the renderer walks layers in order, and within a layer the base
# first, then hat, eyewear, face and neck items.
L_BACK, L_BASE, L_NET, L_CHEEK, L_FEATURE, L_FACE, L_EYEWEAR, L_NECK, L_HAT = range(9)
CATEGORY_LAYER = {"hat": L_HAT, "eyewear": L_EYEWEAR, "face": L_FACE, "neck": L_NECK}

# Shape flags (mirrored in avatar.cc).
F_STD, F_PIXEL, F_BLINK, F_SKIP_SAME = 1, 2, 4, 8


def hex_rgb(h):
    return int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)


def rgb565(h):
    r, g, b = hex_rgb(h)
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def expand565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)


# ------------------------------------------------------------------ geometry --

def area(c):
    s = 0.0
    n = len(c)
    for i in range(n):
        x0, y0 = c[i]
        x1, y1 = c[(i + 1) % n]
        s += x0 * y1 - x1 * y0
    return s / 2


def oriented(c, positive=True):
    return c if (area(c) > 0) == positive else c[::-1]


def dedupe(c, eps=1e-6):
    out = []
    for p in c:
        if not out or abs(p[0] - out[-1][0]) > eps or abs(p[1] - out[-1][1]) > eps:
            out.append(p)
    while len(out) > 1 and abs(out[0][0] - out[-1][0]) <= eps and abs(out[0][1] - out[-1][1]) <= eps:
        out.pop()
    return out


def arc_steps(r, sweep, tol=TOL):
    if r <= tol:
        return max(1, math.ceil(abs(sweep) / (math.pi / 2)))
    step = 2 * math.acos(max(-1.0, 1 - tol / r))
    return max(1, math.ceil(abs(sweep) / step - 1e-9))


def arc(cx, cy, rx, ry, a0, a1, rot=0.0):
    """Points on an elliptical arc, angles in degrees (y down: 90 is straight down)."""
    a0, a1 = math.radians(a0), math.radians(a1)
    n = arc_steps(max(rx, ry), a1 - a0)
    cr, sr = math.cos(math.radians(rot)), math.sin(math.radians(rot))
    pts = []
    for i in range(n + 1):
        a = a0 + (a1 - a0) * i / n
        x, y = rx * math.cos(a), ry * math.sin(a)
        pts.append((cx + x * cr - y * sr, cy + x * sr + y * cr))
    return pts


def quad_pts(p0, p1, p2):
    dx, dy = p0[0] - 2 * p1[0] + p2[0], p0[1] - 2 * p1[1] + p2[1]
    n = max(1, math.ceil(math.sqrt(math.hypot(dx, dy) / (4 * TOL))))
    return [((1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * p1[0] + t * t * p2[0],
             (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * p1[1] + t * t * p2[1]) for t in (i / n for i in range(1, n + 1))]


def cubic_pts(p0, p1, p2, p3):
    m = max(math.hypot(p0[0] - 2 * p1[0] + p2[0], p0[1] - 2 * p1[1] + p2[1]),
            math.hypot(p1[0] - 2 * p2[0] + p3[0], p1[1] - 2 * p2[1] + p3[1]))
    n = max(1, math.ceil(math.sqrt(6 * m / (8 * TOL))))
    out = []
    for i in range(1, n + 1):
        t = i / n
        u = 1 - t
        out.append((u ** 3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t ** 3 * p3[0],
                    u ** 3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t ** 3 * p3[1]))
    return out


class Pen:
    """Polyline builder: M, L, Q, C, A (centre arc in degrees). Returns one polyline."""

    def __init__(self, x, y):
        self.pts = [(x, y)]

    def L(self, x, y):
        self.pts.append((x, y))
        return self

    def Q(self, x1, y1, x, y):
        self.pts += quad_pts(self.pts[-1], (x1, y1), (x, y))
        return self

    def C(self, x1, y1, x2, y2, x, y):
        self.pts += cubic_pts(self.pts[-1], (x1, y1), (x2, y2), (x, y))
        return self

    def A(self, cx, cy, r, a0, a1, ry=None):
        self.pts += arc(cx, cy, r, r if ry is None else ry, a0, a1)[1:]
        return self


def unit(dx, dy):
    d = math.hypot(dx, dy)
    return (dx / d, dy / d) if d > 0 else (0.0, 0.0)


def seg_intersect(p1, p2, p3, p4):
    d = (p2[0] - p1[0]) * (p4[1] - p3[1]) - (p2[1] - p1[1]) * (p4[0] - p3[0])
    if abs(d) < 1e-12:
        return None
    t = ((p3[0] - p1[0]) * (p4[1] - p3[1]) - (p3[1] - p1[1]) * (p4[0] - p3[0])) / d
    u = ((p3[0] - p1[0]) * (p2[1] - p1[1]) - (p3[1] - p1[1]) * (p2[0] - p1[0])) / d
    if 1e-9 < t < 1 - 1e-9 and 1e-9 < u < 1 - 1e-9:
        return (p1[0] + t * (p2[0] - p1[0]), p1[1] + t * (p2[1] - p1[1]))
    return None


def clean_loops(pts, closed=True, window=48):
    """Removes small local self-intersection loops (swallowtails of an offset curve)."""
    pts = list(pts)
    changed = True
    while changed and len(pts) > 4:
        changed = False
        n = len(pts)
        segs = n if closed else n - 1
        for i in range(segs):
            a, b = pts[i], pts[(i + 1) % n]
            for k in range(2, min(window, segs - 1)):
                j = i + k
                if j >= segs:
                    if not closed:
                        break
                if closed and (j + 1) % n == i:
                    break
                c, d = pts[j % n], pts[(j + 1) % n]
                x = seg_intersect(a, b, c, d)
                if x is None:
                    continue
                # Two loops meet at x: pts[i+1 .. j] and the rest. Keep the larger one.
                if j < n:
                    inner, outer = pts[i + 1:j + 1], pts[:i + 1] + [x] + pts[j + 1:]
                else:
                    inner, outer = pts[i + 1:] + pts[:(j % n) + 1], [x] + pts[(j + 1) % n:i + 1]
                if closed and abs(area([x] + inner)) > abs(area(outer)):
                    pts = [x] + inner
                else:
                    pts = outer
                changed = True
                break
            if changed:
                break
    return pts


def join_points(p, u0, u1, cross, gap_side, tol=TOL):
    """Offset points at vertex p from offset vector u0 to u1."""
    r = math.hypot(*u0)
    dot = (u0[0] * u1[0] + u0[1] * u1[1]) / (r * r)
    delta = math.atan2(cross / (r * r), dot)
    if gap_side:
        if r * (1 / max(1e-9, math.cos(delta / 2)) - 1) <= tol:
            k = 1 / (1 + dot)
            return [(p[0] + (u0[0] + u1[0]) * k, p[1] + (u0[1] + u1[1]) * k)]
        n = arc_steps(r, delta)
        a0 = math.atan2(u0[1], u0[0])
        return [(p[0] + r * math.cos(a0 + delta * i / n), p[1] + r * math.sin(a0 + delta * i / n)) for i in range(n + 1)]
    if 1 + dot < 0.05:
        return [(p[0] + u0[0], p[1] + u0[1]), (p[0] + u1[0], p[1] + u1[1])]
    k = 1 / (1 + dot)
    return [(p[0] + (u0[0] + u1[0]) * k, p[1] + (u0[1] + u1[1]) * k)]


def offset_closed(c, s):
    """Offset of a closed contour (oriented positive) by s (outward when s > 0).

    Corners on the gap side get round joins, the others meet at the intersection.
    """
    c = dedupe(oriented(c))
    n = len(c)
    out = []
    for i in range(n):
        p0, p, p1 = c[i - 1], c[i], c[(i + 1) % n]
        da = unit(p[0] - p0[0], p[1] - p0[1])
        db = unit(p1[0] - p[0], p1[1] - p[1])
        u0 = (da[1] * s, -da[0] * s)
        u1 = (db[1] * s, -db[0] * s)
        cr = da[0] * db[1] - da[1] * db[0]
        if abs(cr) < 1e-12 and da[0] * db[0] + da[1] * db[1] > 0:
            out.append((p[0] + u0[0], p[1] + u0[1]))
            continue
        cross_u = u0[0] * u1[1] - u0[1] * u1[0]
        out += join_points(p, u0, u1, cross_u, (cr > 0) == (s > 0))
    return clean_loops(dedupe(out))


def stroke_open(pts, w, cap="round"):
    """Outline of an open polyline stroked with width w (one positive contour)."""
    pts = dedupe(pts)
    hw = w / 2
    if len(pts) < 2:
        x, y = pts[0]
        return [arc(x, y, hw, hw, 0, 360)[:-1]]

    def side(s):
        out = []
        n = len(pts)
        for i in range(n):
            p = pts[i]
            if i == 0:
                d = unit(pts[1][0] - p[0], pts[1][1] - p[1])
                out.append((p[0] + d[1] * s, p[1] - d[0] * s))
                continue
            if i == n - 1:
                d = unit(p[0] - pts[i - 1][0], p[1] - pts[i - 1][1])
                out.append((p[0] + d[1] * s, p[1] - d[0] * s))
                continue
            p0, p1 = pts[i - 1], pts[i + 1]
            da = unit(p[0] - p0[0], p[1] - p0[1])
            db = unit(p1[0] - p[0], p1[1] - p[1])
            u0 = (da[1] * s, -da[0] * s)
            u1 = (db[1] * s, -db[0] * s)
            cr = da[0] * db[1] - da[1] * db[0]
            if abs(cr) < 1e-12:
                out.append((p[0] + u0[0], p[1] + u0[1]))
                continue
            gap = (cr > 0) == (s > 0)
            if not gap:
                # Inner side: intersection when it stays on both segments, else pivot.
                dot = da[0] * db[0] + da[1] * db[1]
                along = abs(s) * math.tan(math.acos(max(-1, min(1, dot))) / 2)
                la = math.hypot(p[0] - p0[0], p[1] - p0[1])
                lb = math.hypot(p1[0] - p[0], p1[1] - p[1])
                if along > min(la, lb):
                    out += [(p[0] + u0[0], p[1] + u0[1]), p, (p[0] + u1[0], p[1] + u1[1])]
                    continue
            out += join_points(p, u0, u1, u0[0] * u1[1] - u0[1] * u1[0], gap)
        return out

    left = side(hw)
    right = side(-hw)
    d1 = unit(pts[-1][0] - pts[-2][0], pts[-1][1] - pts[-2][1])
    d0 = unit(pts[1][0] - pts[0][0], pts[1][1] - pts[0][1])
    loop = list(left)
    if cap == "round":
        a = math.degrees(math.atan2(-d1[0], d1[1]))
        loop += arc(pts[-1][0], pts[-1][1], hw, hw, a, a + 180)[1:-1]
    elif cap == "square":
        e = pts[-1]
        loop += [(e[0] + d1[1] * hw + d1[0] * hw, e[1] - d1[0] * hw + d1[1] * hw),
                 (e[0] - d1[1] * hw + d1[0] * hw, e[1] + d1[0] * hw + d1[1] * hw)]
    loop += right[::-1]
    if cap == "round":
        a = math.degrees(math.atan2(d0[0], -d0[1]))
        loop += arc(pts[0][0], pts[0][1], hw, hw, a, a + 180)[1:-1]
    elif cap == "square":
        s = pts[0]
        loop += [(s[0] - d0[1] * hw - d0[0] * hw, s[1] + d0[0] * hw - d0[1] * hw),
                 (s[0] + d0[1] * hw - d0[0] * hw, s[1] - d0[0] * hw - d0[1] * hw)]
    loop = dedupe(loop)
    return [oriented(loop)]


def fillet(points, r):
    """Closed polygon with every corner rounded by radius r (scalar or per vertex)."""
    pts = dedupe(oriented(points))
    n = len(pts)
    radii = r if isinstance(r, (list, tuple)) else [r] * n
    out = []
    for i in range(n):
        p0, p, p1 = pts[i - 1], pts[i], pts[(i + 1) % n]
        rr = radii[i]
        v1 = unit(p0[0] - p[0], p0[1] - p[1])
        v2 = unit(p1[0] - p[0], p1[1] - p[1])
        cosphi = max(-1.0, min(1.0, v1[0] * v2[0] + v1[1] * v2[1]))
        phi = math.acos(cosphi)
        if rr <= 0 or phi > math.pi - 1e-6 or phi < 1e-6:
            out.append(p)
            continue
        t = rr / math.tan(phi / 2)
        lim = 0.5 * min(math.hypot(p0[0] - p[0], p0[1] - p[1]), math.hypot(p1[0] - p[0], p1[1] - p[1]))
        if t > lim:
            t = lim
            rr = t * math.tan(phi / 2)
        t1 = (p[0] + v1[0] * t, p[1] + v1[1] * t)
        t2 = (p[0] + v2[0] * t, p[1] + v2[1] * t)
        bis = unit(v1[0] + v2[0], v1[1] + v2[1])
        dc = rr / math.sin(phi / 2)
        c = (p[0] + bis[0] * dc, p[1] + bis[1] * dc)
        a1 = math.atan2(t1[1] - c[1], t1[0] - c[0])
        a2 = math.atan2(t2[1] - c[1], t2[0] - c[0])
        sweep = (a2 - a1 + math.pi) % (2 * math.pi) - math.pi
        m = arc_steps(rr, sweep)
        out += [(c[0] + rr * math.cos(a1 + sweep * k / m), c[1] + rr * math.sin(a1 + sweep * k / m)) for k in range(m + 1)]
    return dedupe(out)


def clip_convex(subject, clip):
    """Sutherland-Hodgman: subject polygon clipped by a convex polygon."""
    clip = oriented(clip)
    out = list(subject)
    n = len(clip)
    for i in range(n):
        a, b = clip[i], clip[(i + 1) % n]

        def inside(p):
            return (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]) >= 0

        def cut(p, q):
            d = (b[0] - a[0]) * (q[1] - p[1]) - (b[1] - a[1]) * (q[0] - p[0])
            t = ((b[0] - a[0]) * (a[1] - p[1]) - (b[1] - a[1]) * (a[0] - p[0])) / d
            return (p[0] + t * (q[0] - p[0]), p[1] + t * (q[1] - p[1]))

        src, out = out, []
        if not src:
            break
        for j in range(len(src)):
            p, q = src[j - 1], src[j]
            if inside(q):
                if not inside(p):
                    out.append(cut(p, q))
                out.append(q)
            elif inside(p):
                out.append(cut(p, q))
    return out


# --------------------------------------------------------------- primitives --
# Each primitive returns contours (positive = filled, negative = hole) and can be
# grown or shrunk by a distance, which makes halos, gaps and outline rings.

class Prim:
    hollow = True          # drawn as an outline ring in the outline style

    def contours(self):
        raise NotImplementedError

    def grow(self, s):
        raise NotImplementedError


class Circle(Prim):
    def __init__(self, cx, cy, r):
        self.cx, self.cy, self.r = cx, cy, r

    def contours(self):
        if self.r <= 0:
            return []
        return [oriented(arc(self.cx, self.cy, self.r, self.r, 0, 360)[:-1])]

    def grow(self, s):
        return Circle(self.cx, self.cy, self.r + s)


class Ellipse(Prim):
    def __init__(self, cx, cy, rx, ry, rot=0.0):
        self.cx, self.cy, self.rx, self.ry, self.rot = cx, cy, rx, ry, rot

    def contours(self):
        if self.rx <= 0 or self.ry <= 0:
            return []
        return [oriented(arc(self.cx, self.cy, self.rx, self.ry, 0, 360, self.rot)[:-1])]

    def grow(self, s):
        return Ellipse(self.cx, self.cy, self.rx + s, self.ry + s, self.rot)


class RRect(Prim):
    def __init__(self, x0, y0, x1, y1, r=0.0):
        self.b = (x0, y0, x1, y1)
        self.r = r if isinstance(r, (list, tuple)) else (r, r, r, r)   # tl, tr, br, bl

    def contours(self):
        x0, y0, x1, y1 = self.b
        if x1 - x0 <= 0 or y1 - y0 <= 0:
            return []
        lim = min(x1 - x0, y1 - y0) / 2
        tl, tr, br, bl = (max(0.0, min(v, lim)) for v in self.r)
        pts = []
        pts += arc(x0 + tl, y0 + tl, tl, tl, 180, 270) if tl > 0 else [(x0, y0)]
        pts += arc(x1 - tr, y0 + tr, tr, tr, 270, 360) if tr > 0 else [(x1, y0)]
        pts += arc(x1 - br, y1 - br, br, br, 0, 90) if br > 0 else [(x1, y1)]
        pts += arc(x0 + bl, y1 - bl, bl, bl, 90, 180) if bl > 0 else [(x0, y1)]
        return [oriented(dedupe(pts))]

    def grow(self, s):
        x0, y0, x1, y1 = self.b
        return RRect(x0 - s, y0 - s, x1 + s, y1 + s, tuple(max(0.0, v + s) if v > 0 or s > 0 else 0.0 for v in self.r))


class Poly(Prim):
    """A closed outline (polygon, optionally filleted), grown by contour offsetting."""

    def __init__(self, pts, r=0.0):
        self.pts = fillet(pts, r) if (r if not isinstance(r, (list, tuple)) else max(r)) > 0 else dedupe(oriented(list(pts)))

    def contours(self):
        return [self.pts] if len(self.pts) >= 3 else []

    def grow(self, s):
        p = Poly([])
        p.pts = offset_closed(self.pts, s)
        p.hollow = self.hollow
        return p


class Stroke(Prim):
    """An open polyline (or closed when closed=True) stroked with width w."""

    def __init__(self, pts, w, cap="round", closed=False):
        self.pts, self.w, self.cap, self.closed = list(pts), w, cap, closed
        self.hollow = False

    def contours(self):
        if self.w <= 0:
            return []
        if self.closed:
            c = dedupe(oriented(self.pts))
            return [offset_closed(c, self.w / 2), offset_closed(c, -self.w / 2)[::-1]]
        return stroke_open(self.pts, self.w, self.cap)

    def grow(self, s):
        return Stroke(self.pts, self.w + 2 * s, self.cap, self.closed)


class Ring(Prim):
    """The band of width w just inside a primitive's boundary."""

    def __init__(self, prim, w):
        self.prim, self.w = prim, w
        self.hollow = False

    def contours(self):
        inner = self.prim.grow(-self.w).contours()
        return self.prim.contours() + [c[::-1] for c in inner]

    def grow(self, s):
        return Ring(self.prim.grow(s), self.w + 2 * s)


class Clip(Prim):
    """A primitive clipped to a convex primitive (for stripes and patterns)."""

    def __init__(self, prim, by):
        self.prim, self.by = prim, by
        self.hollow = False

    def contours(self):
        box = self.by.contours()[0]
        out = []
        for c in self.prim.contours():
            k = clip_convex(c, box)
            if len(k) >= 3 and abs(area(k)) > 1:
                out.append(oriented(dedupe(k)))
        return out

    def grow(self, s):
        return Clip(self.prim.grow(s), self.by.grow(s))


class Xf(Prim):
    """Rotation (degrees, about cx, cy), then translation, optional mirror in x about mx."""

    def __init__(self, prim, rot=0.0, cx=0.0, cy=0.0, dx=0.0, dy=0.0, mirror=None):
        self.prim, self.rot, self.cx, self.cy, self.dx, self.dy, self.mirror = prim, rot, cx, cy, dx, dy, mirror
        self.hollow = prim.hollow

    def apply(self, p):
        c, s = math.cos(math.radians(self.rot)), math.sin(math.radians(self.rot))
        x, y = p[0] - self.cx, p[1] - self.cy
        x, y = self.cx + x * c - y * s + self.dx, self.cy + x * s + y * c + self.dy
        if self.mirror is not None:
            x = 2 * self.mirror - x
        return (x, y)

    def contours(self):
        out = []
        for c in self.prim.contours():
            t = [self.apply(p) for p in c]
            out.append(t[::-1] if self.mirror is not None else t)
        return out

    def grow(self, s):
        return Xf(self.prim.grow(s), self.rot, self.cx, self.cy, self.dx, self.dy, self.mirror)


class Raw(Prim):
    """Precomputed contours (not growable)."""

    def __init__(self, contours):
        self.cs = contours
        self.hollow = False

    def contours(self):
        return self.cs

    def grow(self, s):
        return Raw([offset_closed(c, s) if area(c) > 0 else offset_closed(c[::-1], -s)[::-1] for c in self.cs])


def mirror(prim, mx=None):
    return Xf(prim, mirror=FX if mx is None else mx)


def rot(prim, deg, cx, cy):
    return Xf(prim, deg, cx, cy)


def flat(prims):
    out = []
    for p in prims if isinstance(prims, (list, tuple)) else [prims]:
        out += p.contours()
    return out


# ------------------------------------------------------------------ shapes ----

class Shape:
    def __init__(self, prims, role, layer, flags=F_STD | F_PIXEL, orole=None, min_px=0, max_px=255, name=""):
        self.contours = [c for c in flat(prims) if len(c) >= 3]
        self.role = R[role] if isinstance(role, str) else role
        self.orole = self.role if orole is None else (R[orole] if isinstance(orole, str) else orole)
        self.layer, self.flags, self.min_px, self.max_px, self.name = layer, flags, min_px, max_px, name


class Builder:
    """Collects the shapes of one part (the base or an item)."""

    def __init__(self, category, layer):
        self.category, self.layer, self.shapes = category, layer, []

    def add(self, prims, role, layer=None, min_px=0, max_px=255, hollow=True, flags=F_STD | F_PIXEL, name=""):
        """A filled shape; in the outline style it becomes a FACE fill with a ring in its colour."""
        prims = prims if isinstance(prims, (list, tuple)) else [prims]
        layer = self.layer if layer is None else layer
        rings = [Ring(p, OUTLINE_W) for p in prims if hollow and p.hollow]
        orole = "FACE" if rings else role
        self.shapes.append(Shape(prims, role, layer, flags, orole, min_px, max_px, name))
        if rings:
            self.shapes.append(Shape(rings, HIDDEN, layer, 0, role, min_px, max_px, name + ".ring"))
            self.shapes[-1].orole = R[role] if isinstance(role, str) else role

    def halo(self, prims, s=HALO, role="EDGE", layer=None, min_px=0, max_px=255):
        prims = prims if isinstance(prims, (list, tuple)) else [prims]
        self.add([p.grow(s) for p in prims], role, layer, min_px, max_px, hollow=False, name="halo")

    def gap(self, prims, s=GAP, layer=None, min_px=0, max_px=255):
        self.halo(prims, s, "FACE", layer, min_px, max_px)


# ------------------------------------------------------------------ base ------

def bubble_line():
    """Centre line of the ring: rounded rectangle with the V tail (positive contour)."""
    r = brand.CORNER
    X0, X1, Y0, Y1 = brand.X0, brand.X1, brand.Y0, brand.Y1
    (ta, _), (tx, tt), (tb, _) = brand.TAIL
    pts = []
    pts += arc(X0 + r, Y0 + r, r, r, 180, 270)
    pts += arc(X1 - r, Y0 + r, r, r, 270, 360)
    pts += arc(X1 - r, Y1 - r, r, r, 0, 90)
    pts += [(tb, Y1), (tx, tt), (ta, Y1)]
    pts += arc(X0 + r, Y1 - r, r, r, 90, 180)
    return oriented(dedupe(pts))


def node_rect(x, y, size=brand.NODE, r=brand.NODE_R):
    return RRect(x - size / 2, y - size / 2, x + size / 2, y + size / 2, r)


def connectors(w=W_FINE):
    n, h = brand.NODES, brand.H
    (x1, y1), (x2, _), (x3, _), (x4, y4), (x5, _), (_, y6), (_, yf) = (n[k] for k in ("n1", "n2", "n3", "n4", "n5", "n6", "foot"))
    k = 18
    lines = [
        [(x1 + h, y1), (x2 - h, y1)],
        [(x1, y1 + h), (x1, y6 - h)],
        [(x2, y1 + h), (x2, y4 - h)],
        [(x4 + h, y4), (x5 - h, y4)],
        [(x5 + h, y4)] + arc(x3 - k, y4 - k, k, k, 90, 0) + [(x3, y1 + h)],
        [(x5, y4 + h), (x5, yf - h)],
    ]
    return [Stroke(p, w, cap="butt") for p in lines]


def smile_prim(w=W_BOLD):
    a = brand.SMILE_HALF
    return Stroke(arc(FX, brand.SMILE_CY, brand.SMILE_R, brand.SMILE_R, 90 + a, 90 - a), w, cap="round")


def build_base():
    b = Builder("base", L_BASE)
    line = bubble_line()
    sil = Raw([offset_closed(line, PAD)])
    b.add(sil, "EDGE", L_BASE, hollow=False, name="silhouette")
    b.add(Raw([line]), "FACE", L_BASE, hollow=False, flags=F_STD | F_PIXEL | F_SKIP_SAME, name="face")
    # Below SMALL px the lines of the mark get heavier (optical size), so that the ring,
    # the network and the smile stay at least one pixel wide; the pixel style uses them too.
    for lo, hi, w in ((0, SMALL, 52), (SMALL, 255, brand.RING_W)):
        b.add(Stroke(line, w, closed=True), "RING", L_BASE, lo, hi, name="ring")
    for lo, hi, w in ((0, SMALL, 44), (SMALL, 255, W_FINE)):
        b.add(connectors(w), "INK", L_NET, lo, hi, name="connectors")
    b.add([node_rect(*brand.NODES[k]) for k in ("n1", "n3", "n6")], "NODE", L_NET, name="nodes")
    b.add([node_rect(*brand.NODES[k]) for k in ("n2", "n4", "n5")], "NODE2", L_NET, name="nodes2")
    b.add(node_rect(*brand.NODES["foot"]), "INK", L_NET, name="foot")
    b.add([node_rect(*EYE_L, EYE), node_rect(*EYE_R, EYE)], "INK", L_FEATURE, hollow=False,
          flags=F_STD | F_PIXEL | F_BLINK, name="eyes")
    for lo, hi, w in ((0, SMALL, 56), (SMALL, 255, W_BOLD)):
        b.add(smile_prim(w), "INK", L_FEATURE, lo, hi, name="smile")
    return b.shapes


# ------------------------------------------------------------------ items -----

ITEMS = {c: [] for c in ITEM_CATEGORIES}


def item(category, key, name, anchor=None):
    def wrap(fn):
        ITEMS[category].append((key, name, fn, anchor))
        return fn
    return wrap


def fine(base_w=W_FINE, small_w=40):
    """Line weights for the two size ranges: (min_px, max_px, width)."""
    return ((0, DETAIL, small_w), (DETAIL, 255, base_w))


# Hats ------------------------------------------------------------------------

@item("hat", "beanie", "毛线帽")
def beanie(b):
    dome = Ellipse(CX, 44, 372, 208)
    cuff = RRect(CX - 400, 24, CX + 400, 162, 52)
    pom = Circle(CX, -184, 54)
    b.halo([dome, cuff, pom])
    b.add(dome, "ACC")
    b.add(pom, "ACC2")
    b.gap(cuff, 18)
    b.add(cuff, "ACC")
    ribs = [Stroke([(x, 52), (x, 134)], 18) for x in [CX + 72 * k for k in range(-5, 6)]]
    b.add(ribs, "FACE", min_px=DETAIL)


@item("hat", "cap", "棒球帽")
def cap(b):
    crown = Pen(CX - 360, 160).C(CX - 360, -48, CX - 200, -160, CX, -160) \
        .C(CX + 200, -160, CX + 360, -48, CX + 360, 160).pts
    dome = Poly(crown, 0)
    bill = RRect(CX + 170, 80, CX + 680, 160, (24, 64, 40, 24))
    button = Circle(CX, -166, 32)
    b.halo([dome, bill, button])
    b.add(bill, "ACC")
    b.gap(dome, 18)
    b.add(dome, "ACC")
    b.add(button, "ACC2")
    seams = [Stroke(Pen(CX + dx * 0.15, -126).Q(CX + dx * 0.55, -70, CX + dx, 146).pts, 18) for dx in (-210, 0, 210)]
    b.add(seams, "FACE", min_px=DETAIL)


@item("hat", "tophat", "礼帽")
def tophat(b):
    brim = RRect(CX - 330, 84, CX + 330, 160, 38)
    crown = Poly([(CX - 190, 100), (CX - 208, -226), (CX + 208, -226), (CX + 190, 100)], 28)
    band = Clip(RRect(CX - 340, 20, CX + 340, 92), crown)
    b.halo([brim, crown])
    b.add(crown, "DARK")
    b.add(band, "ACC")
    b.gap(brim, 18)
    b.add(brim, "DARK")


@item("hat", "beret", "贝雷帽")
def beret(b):
    body = Ellipse(CX - 50, 14, 432, 142, -6)
    stem = RRect(CX - 92, -200, CX - 48, -110, 18)
    b.halo([body, stem])
    b.add(stem, "ACC")
    b.add(body, "ACC")
    b.add(Stroke(arc(CX - 50, 14, 400, 110, 24, 156, -6), 18), "FACE", min_px=DETAIL)


@item("hat", "mortarboard", "学士帽")
def mortarboard(b):
    board = Poly([(CX, -236), (CX + 380, -120), (CX, -4), (CX - 380, -120)], 20)
    skull = Poly([(CX - 212, -90), (CX + 212, -90), (CX + 198, 160), (CX - 198, 160)], 34)
    path = [(CX, -120), (CX + 290, -72), (CX + 290, 80)]
    tassel = RRect(CX + 262, 62, CX + 318, 172, 22)
    b.halo([board, skull, Stroke(path, 20), tassel])
    b.add(skull, "DARK")
    b.gap(board, 18)
    b.add(board, "DARK")
    for lo, hi, w in fine(20, 40):
        b.add(Stroke(path, w), "GOLD", min_px=lo, max_px=hi)
    b.add(tassel, "GOLD")
    b.add(Circle(CX, -120, 30), "GOLD", hollow=False)


@item("hat", "chef", "厨师帽")
def chef(b):
    puffs = [Circle(CX - 150, -76, 116), Circle(CX + 150, -76, 116), Circle(CX, -112, 126)]
    body = RRect(CX - 232, -80, CX + 232, 70, 0)
    band = RRect(CX - 254, 54, CX + 254, 162, 30)
    b.halo(puffs + [body, band])
    b.add(puffs + [body], "ACC2")
    b.gap(band, 18)
    b.add(band, "ACC2")
    pleats = [Stroke([(CX + dx, -40), (CX + dx, 20)], 18) for dx in (-120, 0, 120)]
    b.add(pleats, "FACE", min_px=DETAIL)


@item("hat", "party", "派对帽")
def party(b):
    tri = [(0, -350), (-170, 0), (170, 0)]
    place = dict(rot=14, cx=0, cy=0, dx=CX + 120, dy=150)
    cone = Xf(Poly(tri, [24, 38, 38]), **place)
    pom = Xf(Circle(0, -350, 48), **place)
    b.halo([cone, pom])
    b.add(cone, "ACC")
    for y in (-236, -120):
        stripe = Clip(RRect(-240, y - 32, 240, y + 32), Poly(tri, 0))
        b.add(Xf(stripe, **place), "ACC2", hollow=False)
    b.add(pom, "ACC2")


@item("hat", "crown", "王冠")
def crown(b):
    top = Poly([(CX - 250, 70), (CX - 250, -122), (CX - 125, -28), (CX, -152), (CX + 125, -28),
                (CX + 250, -122), (CX + 250, 70)], [0, 16, 24, 16, 24, 16, 0])
    band = RRect(CX - 264, 50, CX + 264, 160, 28)
    balls = [Circle(CX - 250, -142, 32), Circle(CX, -174, 34), Circle(CX + 250, -142, 32)]
    b.halo([top, band] + balls)
    b.add(top, "GOLD")
    b.add(balls, "GOLD")
    b.gap(band, 18)
    b.add(band, "GOLD")
    b.add(Xf(RRect(-40, -40, 40, 40, 12), 45, 0, 0, CX, 105), "ACC", hollow=False)
    b.add([Circle(CX - 150, 105, 22), Circle(CX + 150, 105, 22)], "ACC", min_px=DETAIL, hollow=False)


@item("hat", "halo", "光环")
def halo(b):
    ring = Ring(Ellipse(CX, -146, 300, 92), 46)
    b.halo(ring)
    b.add(ring, "GOLD")


@item("hat", "catears", "猫耳")
def catears(b):
    for m in (None, CX):
        ear = Poly([(110, 160), (236, -206), (490, 80)], [10, 54, 10])
        inner = Poly([(206, 100), (252, -80), (392, 66)], [8, 30, 8])
        if m is not None:
            ear, inner = Xf(ear, mirror=m), Xf(inner, mirror=m)
        b.add(ear.grow(PAD), "EDGE", L_BACK, hollow=False)
        for lo, hi, w in ((0, SMALL, 52), (SMALL, 255, brand.RING_W)):
            b.add(Ring(ear.grow(w / 2), w), "RING", L_BACK, lo, hi)
        b.add(inner, "PINK", L_BACK)


@item("hat", "bow", "蝴蝶结", anchor=(950, 30))
def bow(b):
    place = dict(rot=-14, cx=0, cy=0, dx=950, dy=30)
    loop_l = Poly([(-36, 0), (-226, -124), (-226, 124)], [12, 48, 48])
    loop_r = Poly([(36, 0), (226, 124), (226, -124)], [12, 48, 48])
    knot = RRect(-56, -64, 56, 64, 24)
    parts = [Xf(p, **place) for p in (loop_l, loop_r, knot)]
    b.halo(parts)
    b.add(parts[:2], "ACC")
    b.gap(parts[2], 18)
    b.add(parts[2], "ACC")


@item("hat", "flower", "小花", anchor=(170, 30))
def flower(b):
    cx, cy = 172, 26
    petals = [Circle(cx + 88 * math.cos(math.radians(a)), cy + 88 * math.sin(math.radians(a)), 66)
              for a in (-90, -18, 54, 126, 198)]
    centre = Circle(cx, cy, 52)
    b.halo(petals + [centre])
    for p in petals:
        b.add(p, "PINK")
    b.gap(centre, 16)
    b.add(centre, "GOLD")


@item("hat", "antenna", "天线")
def antenna(b):
    x, y = 700, -154
    for lo, hi, w in fine(W_FINE, 50):
        b.add(Stroke([(x, 60), (x, y + 40)], w, cap="butt"), "INK", L_BACK, lo, hi)
    for lo, hi, s in ((0, DETAIL, 110), (DETAIL, 255, brand.NODE)):
        nd = node_rect(x, y, s)
        b.halo(nd, min_px=lo, max_px=hi)
        b.add(nd, "NODE", min_px=lo, max_px=hi)
    waves = [Stroke(arc(x, y, r, r, -36, 36), W_FINE) for r in (80, 118)]
    b.halo(waves, min_px=DETAIL)
    b.add(waves, "INK", min_px=DETAIL)


@item("hat", "headphones", "耳机", anchor=(CX, 560))
def headphones(b):
    band_pts = arc(CX, 470, 580, 640, 200, 340)
    for lo, hi, w in fine(56, 64):
        band = Stroke(band_pts, w, cap="butt")
        b.add(band.grow(HALO), "EDGE", L_BACK, lo, hi, hollow=False)
        b.add(band, "DARK", L_BACK, lo, hi)
    for x in (-12, 2 * CX + 12):
        cup = RRect(x - 80, 400, x + 80, 710, 60)
        b.halo(cup)
        b.add(cup, "DARK")
        b.add(RRect(x - 44, 446, x + 44, 664, 34), "ACC")


@item("hat", "sprout", "翘发")
def sprout(b):
    curl = Pen(CX - 10, 60).C(CX - 20, -60, CX + 10, -150, CX + 110, -180).C(CX + 180, -200, CX + 230, -150, CX + 202, -110).pts
    for lo, hi, w in fine(48, 60):
        b.add(Stroke(curl, w), "INK", L_BACK, lo, hi)


# Eyewear ---------------------------------------------------------------------

def both_eyes(fn):
    return [fn(*EYE_L), fn(*EYE_R)]


@item("eyewear", "round", "圆框眼镜", anchor=(FX, EY))
def round_glasses(b):
    r = 84
    for lo, hi, w in fine(W_FINE, 48):
        lenses = both_eyes(lambda x, y: Ring(Circle(x, y, r + w / 2), w))
        bridge = Stroke(Pen(EYE_L[0] + r, EY - 8).Q(FX, EY - 40, EYE_R[0] - r, EY - 8).pts, w)
        temples = [Stroke([(EYE_L[0] - r, EY - 10), (EYE_L[0] - r - 66, EY - 22)], w),
                   Stroke([(EYE_R[0] + r, EY - 10), (EYE_R[0] + r + 50, EY - 22)], w)]
        if lo == 0:
            temples = []
        b.gap(lenses + [bridge] + temples, min_px=lo, max_px=hi)
        b.add(lenses + [bridge] + temples, "INK", min_px=lo, max_px=hi)


@item("eyewear", "square", "方框眼镜", anchor=(FX, EY))
def square_glasses(b):
    hw, hh, rr = 88, 66, 26
    for lo, hi, w in fine(W_FINE, 48):
        lenses = both_eyes(lambda x, y: Ring(RRect(x - hw - w / 2, y - hh - w / 2, x + hw + w / 2, y + hh + w / 2, rr + w / 2), w))
        bridge = Stroke([(EYE_L[0] + hw, EY - 22), (EYE_R[0] - hw, EY - 22)], w, cap="butt")
        temples = [Stroke([(EYE_L[0] - hw, EY - 30), (EYE_L[0] - hw - 56, EY - 36)], w),
                   Stroke([(EYE_R[0] + hw, EY - 30), (EYE_R[0] + hw + 40, EY - 36)], w)]
        if lo == 0:
            temples = []
        b.gap(lenses + [bridge] + temples, min_px=lo, max_px=hi)
        b.add(lenses + [bridge] + temples, "INK", min_px=lo, max_px=hi)


@item("eyewear", "sunglasses", "墨镜", anchor=(FX, EY))
def sunglasses(b):
    def lens(x, y):
        return Pen(x - 98, y - 58).L(x + 98, y - 58).C(x + 100, y + 10, x + 72, y + 66, x, y + 66) \
            .C(x - 72, y + 66, x - 100, y + 10, x - 98, y - 58).pts

    lenses = both_eyes(lambda x, y: Poly(lens(x, y), 0))
    bar = RRect(EYE_L[0] - 116, EY - 74, EYE_R[0] + 116, EY - 40, 17)
    b.gap(lenses + [bar])
    b.add(lenses, "DARK", hollow=False)
    b.add(bar, "INK", hollow=False)
    for lo, hi, w in fine(W_FINE, 40):
        b.add([Ring(p, w) for p in lenses], "INK", min_px=lo, max_px=hi)
    glints = both_eyes(lambda x, y: Stroke([(x + 28, y - 20), (x + 60, y - 20)], 18))
    b.add(glints, "ACC2", min_px=DETAIL)


@item("eyewear", "monocle", "单片眼镜", anchor=EYE_R)
def monocle(b):
    x, y = EYE_R
    r = 86
    for lo, hi, w in fine(28, 48):
        lens = Ring(Circle(x, y, r + w / 2), w)
        b.gap(lens, min_px=lo, max_px=hi)
        b.add(lens, "GOLD", min_px=lo, max_px=hi)
    chain = Stroke(Pen(x + r * 0.94 + 10, y + r * 0.34 + 4).Q(x + 130, y + 80, x + 138, y + 150).pts, 16)
    b.gap(chain, 12, min_px=DETAIL)
    b.add(chain, "GOLD", min_px=DETAIL)
    b.add(Stroke(arc(x, y, r - 32, r - 32, 200, 250), 16), "ACC2", min_px=DETAIL)


@item("eyewear", "visor", "护目镜", anchor=(FX, EY))
def visor(b):
    band = RRect(EYE_L[0] - 112, EY - 60, EYE_R[0] + 112, EY + 60, 60)
    straps = [RRect(EYE_L[0] - 172, EY - 24, EYE_L[0] - 90, EY + 24, 10),
              RRect(EYE_R[0] + 90, EY - 24, EYE_R[0] + 138, EY + 24, 10)]
    b.gap([band] + straps)
    b.add(straps, "DARK", hollow=False)
    b.add(band, "DARK")
    for lo, hi, hh in ((0, DETAIL, 26), (DETAIL, 255, 16)):
        b.add(both_eyes(lambda x, y: RRect(x - 42, y - hh, x + 42, y + hh, hh)), "ACC", min_px=lo, max_px=hi, hollow=False)


def heart(cx, cy, s):
    """A heart as two circles and a tangent wedge, s = half width."""
    r = s * 0.53
    ox, oy = s - r, -s * 0.22
    tip = (cx, cy + s * 0.92)
    parts = [Circle(cx - ox, cy + oy, r), Circle(cx + ox, cy + oy, r)]
    wedge = []
    for sx in (-1, 1):
        c = (cx + sx * ox, cy + oy)
        d = math.hypot(tip[0] - c[0], tip[1] - c[1])
        a = math.atan2(c[1] - tip[1], c[0] - tip[0])
        off = math.asin(r / d)
        t = math.sqrt(d * d - r * r)
        ang = a + sx * off
        wedge.append((tip[0] + t * math.cos(ang), tip[1] + t * math.sin(ang)))
    parts.append(Poly([wedge[0], (cx, cy + oy), wedge[1], tip], 0))
    return parts


@item("eyewear", "hearts", "心形眼镜", anchor=(FX, EY))
def hearts(b):
    lenses = heart(EYE_L[0], EY - 8, 94) + heart(EYE_R[0], EY - 8, 94)
    bridge = Stroke(Pen(EYE_L[0] + 70, EY - 40).Q(FX, EY - 64, EYE_R[0] - 70, EY - 40).pts, W_FINE)
    b.gap(lenses + [bridge])
    b.add(bridge, "INK", min_px=DETAIL)
    b.add(Raw(flat(lenses)), "ACC", hollow=False)
    b.add(both_eyes(lambda x, y: Circle(x - 40, y - 42, 16)), "ACC2", min_px=DETAIL, hollow=False)


@item("eyewear", "patch", "眼罩", anchor=EYE_L)
def patch(b):
    x, y = EYE_L
    for lo, hi, w in fine(W_FINE, 44):
        strap = Stroke([(x - 196, y + 66), (x, y), (x + 236, y - 154)], w, cap="butt")
        b.gap(strap, min_px=lo, max_px=hi)
        b.add(strap, "DARK", min_px=lo, max_px=hi)
    eye = Pen(x - 94, y - 48).Q(x, y - 72, x + 94, y - 48).C(x + 98, y + 40, x + 42, y + 78, x, y + 78) \
        .C(x - 42, y + 78, x - 98, y + 40, x - 94, y - 48).pts
    p = Poly(eye, 0)
    b.gap(p)
    b.add(p, "DARK")


# Face --------------------------------------------------------------------------

def mirrored_outline(half, mx=FX):
    """A symmetric shape from the outline of its right half (two overlapping contours)."""
    right = Poly(half, 0)
    return [right, Xf(right, mirror=mx)]


@item("face", "chevron", "八字胡", anchor=(FX, 750))
def chevron(b):
    """Two tapered strokes parted in the middle, like the character 八."""
    half = Pen(FX + 10, 716).C(FX + 30, 700, FX + 66, 702, FX + 100, 720) \
        .C(FX + 140, 742, FX + 170, 774, FX + 186, 812) \
        .C(FX + 144, 790, FX + 96, 768, FX + 40, 768).C(FX + 12, 768, FX + 2, 744, FX + 10, 716).pts
    parts = mirrored_outline(half)
    b.gap(parts)
    b.add(parts, "HAIR", hollow=False)


@item("face", "pencil", "一字胡", anchor=(FX, 738))
def pencil(b):
    for lo, hi, h in ((0, DETAIL, 50), (DETAIL, 255, 40)):
        bar = RRect(FX - 120, 736 - h / 2, FX + 120, 736 + h / 2, h / 2)
        b.gap(bar, min_px=lo, max_px=hi)
        b.add(bar, "HAIR", hollow=False, min_px=lo, max_px=hi)


@item("face", "handlebar", "翘胡", anchor=(FX, 750))
def handlebar(b):
    half = Pen(FX - 6, 716).C(FX + 50, 706, FX + 110, 730, FX + 150, 762) \
        .C(FX + 120, 776, FX + 60, 786, FX - 6, 782).pts
    body = mirrored_outline(half)
    b.gap(body)
    for w, lo, hi in ((W_FINE, DETAIL, 255), (36, 0, DETAIL)):
        c = Pen(FX + 140, 764).C(FX + 180, 782, FX + 216, 766, FX + 216, 736).C(FX + 216, 710, FX + 186, 702, FX + 172, 722).pts
        s = Stroke(c, w)
        b.gap([s, Xf(s, mirror=FX)], min_px=lo, max_px=hi)
    b.add(Raw(flat(body)), "HAIR", hollow=False)
    for w, lo, hi in ((W_FINE, DETAIL, 255), (36, 0, DETAIL)):
        c = Pen(FX + 140, 764).C(FX + 180, 782, FX + 216, 766, FX + 216, 736).C(FX + 216, 710, FX + 186, 702, FX + 172, 722).pts
        s = Stroke(c, w)
        b.add([s, Xf(s, mirror=FX)], "HAIR", min_px=lo, max_px=hi)


@item("face", "beard", "络腮胡", anchor=(FX, 900))
def beard(b):
    cy = brand.SMILE_CY
    rin = brand.SMILE_R + W_BOLD / 2 + 24
    xi, xo = 192, 226
    a = math.degrees(math.acos(xi / rin))
    outer = Pen(-xo + FX, 616).L(FX - xi, 616).L(FX - xi, cy + math.sqrt(rin ** 2 - xi ** 2)) \
        .A(FX, cy, rin, 180 - a, a) \
        .L(FX + xi, 616).L(FX + xo, 616).L(FX + xo, 760) \
        .C(FX + xo, 900, FX + 150, 994, FX, 994).C(FX - 150, 994, FX - xo, 900, FX - xo, 760).pts
    b.add(Poly(outer, [12, 12] + [0] * 400), "HAIR")
    half = Pen(FX - 6, 714).C(FX + 50, 704, FX + 116, 722, FX + 156, 760) \
        .C(FX + 116, 772, FX + 60, 782, FX - 6, 778).pts
    tache = mirrored_outline(half)
    b.gap(tache)
    b.add(Raw(flat(tache)), "HAIR", hollow=False)


@item("face", "goatee", "山羊胡", anchor=(FX, 900))
def goatee(b):
    g = Poly([(FX - 66, 870), (FX + 66, 870), (FX, 976)], [26, 26, 30])
    b.gap(g)
    b.add(g, "HAIR", hollow=False)


@item("face", "blush", "腮红", anchor=(FX, 736))
def blush(b):
    for lo, hi, ry in ((0, DETAIL, 32), (DETAIL, 255, 24)):
        b.add(both_eyes(lambda x, y: Ellipse(x, y + 76, 52, ry)), "PINK", L_CHEEK, lo, hi, hollow=False)


@item("face", "freckles", "雀斑", anchor=(FX, 740))
def freckles(b):
    dots = []
    for x, y in (EYE_L, EYE_R):
        dots += [Circle(x - 34, y + 70, 14), Circle(x, y + 86, 14), Circle(x + 34, y + 70, 14)]
    b.add(dots, "GOLD", L_CHEEK, DETAIL, 255, hollow=False)
    small = []
    for x, y in (EYE_L, EYE_R):
        small += [Circle(x - 28, y + 76, 24), Circle(x + 28, y + 76, 24)]
    b.add(small, "GOLD", L_CHEEK, 0, DETAIL, hollow=False)


@item("face", "tongue", "吐舌", anchor=(FX + 40, 850))
def tongue(b):
    x = FX + 46
    t = RRect(x - 48, 790, x + 48, 912, (0, 0, 48, 48))
    b.add(t, "PINK", L_CHEEK, hollow=False)
    b.add(Stroke([(x, 838), (x, 878)], 16), "FACE", L_CHEEK, DETAIL)


# Neck ----------------------------------------------------------------------------

NX = (brand.TAIL[0][0] + brand.TAIL[2][0]) / 2   # 765, middle of the tail


@item("neck", "bowtie", "领结", anchor=TAIL_TIP)
def bowtie(b):
    y = 1080
    wl = Poly([(NX - 34, y), (NX - 212, y - 90), (NX - 212, y + 90)], [12, 40, 40])
    wr = Poly([(NX + 34, y), (NX + 212, y + 90), (NX + 212, y - 90)], [12, 40, 40])
    knot = RRect(NX - 46, y - 52, NX + 46, y + 52, 20)
    b.halo([wl, wr, knot])
    b.add([wl, wr], "ACC")
    b.gap(knot, 18)
    b.add(knot, "ACC")


@item("neck", "tie", "领带", anchor=TAIL_TIP)
def tie(b):
    knot = Poly([(NX - 60, 1020), (NX + 60, 1020), (NX + 40, 1100), (NX - 40, 1100)], 16)
    blade = Poly([(NX - 40, 1114), (NX + 40, 1114), (NX + 80, 1226), (NX, 1278), (NX - 80, 1226)], [6, 6, 18, 18, 18])
    b.halo([knot, blade])
    b.add(knot, "ACC")
    b.add(blade, "ACC")
    for y in (1162, 1222):
        b.add(Clip(Poly([(NX - 140, y), (NX + 140, y - 46), (NX + 140, y - 18), (NX - 140, y + 28)]), blade),
              "ACC2", min_px=DETAIL, hollow=False)


@item("neck", "scarf", "围巾", anchor=TAIL_TIP)
def scarf(b):
    wrap = RRect(NX - 260, 984, NX + 260, 1100, 56)
    end = Poly([(NX + 80, 1060), (NX + 192, 1060), (NX + 222, 1274), (NX + 106, 1280)], [0, 0, 20, 20])
    b.halo([wrap, end])
    b.add(end, "ACC")
    b.gap(wrap, 18)
    b.add(wrap, "ACC")
    stripes = [Clip(RRect(NX + dx - 20, 970, NX + dx + 20, 1110), wrap) for dx in (-170, -100, 100, 170)]
    b.add(stripes, "ACC2", min_px=DETAIL, hollow=False)
    b.add(Clip(Poly([(NX + 40, 1206), (NX + 260, 1180), (NX + 260, 1220), (NX + 40, 1246)]), end), "ACC2",
          min_px=DETAIL, hollow=False)


@item("neck", "bell", "铃铛", anchor=TAIL_TIP)
def bell(b):
    collar = RRect(NX - 200, 996, NX + 200, 1066, 35)
    body = Circle(NX, 1140, 74)
    b.halo([collar, body])
    b.add(collar, "ACC")
    b.gap(body, 18)
    b.add(body, "GOLD")
    b.add(Stroke([(NX - 46, 1148), (NX + 46, 1148)], 18), "FACE", min_px=DETAIL)
    b.add(Circle(NX, 1180, 16), "FACE", min_px=DETAIL, hollow=False)


@item("neck", "medal", "奖章", anchor=TAIL_TIP)
def medal(b):
    ribbon = [Poly([(NX - 130, 996), (NX - 54, 996), (NX + 22, 1150), (NX - 32, 1150)], 12),
              Poly([(NX + 54, 996), (NX + 130, 996), (NX + 32, 1150), (NX - 22, 1150)], 12)]
    disc = Circle(NX, 1198, 76)
    b.halo(ribbon + [disc])
    b.add(ribbon[0], "ACC")
    b.add(ribbon[1], "ACC2")
    b.gap(disc, 18)
    b.add(disc, "GOLD")
    star = []
    for i in range(10):
        a = math.radians(-90 + 36 * i)
        rr = 42 if i % 2 == 0 else 18
        star.append((NX + rr * math.cos(a), 1202 + rr * math.sin(a)))
    b.add(Poly(star, 3), "FACE", min_px=DETAIL, hollow=False)


@item("neck", "bandana", "领巾", anchor=TAIL_TIP)
def bandana(b):
    tri = Poly([(NX - 230, 990), (NX + 230, 990), (NX, 1270)], [34, 34, 38])
    b.halo(tri)
    b.add(tri, "ACC")
    dots = [Circle(NX + dx, dy, 17) for dx, dy in ((-124, 1036), (0, 1036), (124, 1036), (-62, 1106), (62, 1106), (0, 1176))]
    b.add(dots, "ACC2", min_px=DETAIL, hollow=False)


# ------------------------------------------------------------------ catalogue -

def build_all():
    base = build_base()
    cats = {}
    for cat in ITEM_CATEGORIES:
        lst = [("none", "无", [], None)]
        for key, name, fn, anchor in ITEMS[cat]:
            b = Builder(cat, CATEGORY_LAYER[cat])
            fn(b)
            lst.append((key, name, b.shapes, anchor))
        cats[cat] = lst
    return base, cats


DEFAULT_ANCHOR = {"hat": (CX, -1.5), "eyewear": (FX, EY), "face": (FX, 760), "neck": TAIL_TIP}


SIMPLIFY = 0.75             # Douglas-Peucker tolerance on stored contours, units


def simplify(c, eps=SIMPLIFY):
    """Douglas-Peucker on a closed contour (keeps the two points farthest apart)."""
    n = len(c)
    if n < 8:
        return c
    a = 0
    b = max(range(n), key=lambda i: (c[i][0] - c[0][0]) ** 2 + (c[i][1] - c[0][1]) ** 2)
    keep = [False] * n
    keep[a] = keep[b] = True

    def rec(i, j):
        # points strictly between i and j (cyclic)
        pa, pb = c[i % n], c[j % n]
        dx, dy = pb[0] - pa[0], pb[1] - pa[1]
        ln = math.hypot(dx, dy)
        best, bi = -1.0, -1
        for k in range(i + 1, j):
            p = c[k % n]
            dist = abs(dx * (pa[1] - p[1]) - dy * (pa[0] - p[0])) / ln if ln > 1e-9 else math.hypot(p[0] - pa[0], p[1] - pa[1])
            if dist > best:
                best, bi = dist, k
        if bi >= 0 and best > eps:
            keep[bi % n] = True
            rec(i, bi)
            rec(bi, j)

    rec(a, b)
    rec(b, n + a)
    return [p for i, p in enumerate(c) if keep[i]]


def quantize(shapes):
    """Simplifies, rounds every vertex to 1/Q units and drops degenerate points (the stored geometry)."""
    for s in shapes:
        out = []
        for c in s.contours:
            q = [(round(x * Q), round(y * Q)) for x, y in simplify(c)]
            q = [p for i, p in enumerate(q) if p != q[i - 1]] if len(q) > 1 else q
            # Drop collinear points.
            k = []
            n = len(q)
            for i in range(n):
                a, p, bb = q[i - 1], q[i], q[(i + 1) % n]
                if (p[0] - a[0]) * (bb[1] - p[1]) - (p[1] - a[1]) * (bb[0] - p[0]) != 0:
                    k.append(p)
            if len(k) >= 3:
                out.append(k)
        s.q = out
        xs = [p[0] for c in out for p in c]
        ys = [p[1] for c in out for p in c]
        s.bounds = (min(xs), min(ys), max(xs), max(ys)) if xs else (0, 0, 0, 0)


# ------------------------------------------------------------------ header ----

def c_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def emit_header(base, cats):
    words = []
    shapes = []

    def add_shape(s):
        start = len(words)
        for c in s.q:
            words.append(len(c))
            for x, y in c:
                words.extend((x, y))
        shapes.append((start, len(s.q), s.role, s.orole, s.layer, s.flags, s.min_px, s.max_px) + tuple(s.bounds))

    for s in base:
        add_shape(s)
    base_count = len(shapes)
    items = []
    cat_first = []
    for cat in ITEM_CATEGORIES:
        cat_first.append(len(items))
        for key, name, sh, anchor in cats[cat]:
            first = len(shapes)
            for s in sorted(sh, key=lambda s: s.layer):
                add_shape(s)
            xs = [s.bounds for s in sh if s.q]
            bx = (min(b[0] for b in xs), min(b[1] for b in xs), max(b[2] for b in xs), max(b[3] for b in xs)) if xs else (0, 0, 0, 0)
            ax, ay = anchor or DEFAULT_ANCHOR[cat]
            items.append((first, len(shapes) - first, round(ax * Q), round(ay * Q)) + bx + (key, name))
    assert len(words) < 65536 and len(shapes) < 65536
    assert all(-32768 <= w <= 32767 for w in words)
    out = []
    w = out.append
    w("// Generated by tools/make_avatar.py. Do not edit.")
    w("// Avatar artwork: the ANet smiley and its accessories as polygons in the smiley's design")
    w("// space, in 1/%d units. See avatar.h for the format." % Q)
    w("#pragma once")
    w("")
    w("#include <cstdint>")
    w("")
    w("namespace avatar::data {")
    w("")
    w("constexpr int kUnit = %d;           // vertex units per design unit" % Q)
    w("constexpr int kViewX = %d;        // canvas left, top and side in vertex units" % round(VIEW_X0 * Q))
    w("constexpr int kViewY = %d;" % round(VIEW_Y0 * Q))
    w("constexpr int kViewSize = %d;" % round(VIEW * Q))
    w("")
    w("enum Role : uint8_t {")
    for i, r in enumerate(ROLES):
        w("    k%s = %d," % (r.capitalize() if r != "NODE2" else "Node2", i))
    w("    kRoleCount = %d," % len(ROLES))
    w("    kHidden = 0xFF,")
    w("};")
    w("")
    w("enum Flag : uint8_t { kStd = %d, kPixel = %d, kBlink = %d, kSkipSame = %d };" % (F_STD, F_PIXEL, F_BLINK, F_SKIP_SAME))
    w("")
    w("// One filled shape: `contours` contours at kVerts[data], each a vertex count followed by")
    w("// x, y pairs. Drawn in `role` (standard and pixel styles, when flagged) or `orole`")
    w("// (outline style), at render sizes min_px <= size < max_px.")
    w("struct Shape {")
    w("    uint16_t data;")
    w("    uint8_t contours;")
    w("    uint8_t role;")
    w("    uint8_t orole;")
    w("    uint8_t layer;")
    w("    uint8_t flags;")
    w("    uint8_t min_px;")
    w("    uint8_t max_px;")
    w("    int16_t x0, y0, x1, y1;")
    w("};")
    w("")
    w("// An accessory: `count` shapes from kShapes[shape], sorted by layer; anchor and bounds")
    w("// in vertex units.")
    w("struct Item {")
    w("    uint16_t shape;")
    w("    uint8_t count;")
    w("    int16_t ax, ay;")
    w("    int16_t x0, y0, x1, y1;")
    w("};")
    w("")
    w("constexpr int kLayerCount = %d;" % (L_HAT + 1))
    w("constexpr int kBaseShapes = %d;" % base_count)
    w("")
    w("inline constexpr int16_t kVerts[%d] = {" % len(words))
    for i in range(0, len(words), 20):
        w("    " + ", ".join(str(v) for v in words[i:i + 20]) + ",")
    w("};")
    w("")
    w("inline constexpr Shape kShapes[%d] = {" % len(shapes))
    for s in shapes:
        w("    {%d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d}," % s)
    w("};")
    w("")
    w("inline constexpr Item kItems[%d] = {" % len(items))
    for it in items:
        w("    {%d, %d, %d, %d, %d, %d, %d, %d},  // %s" % (it[:8] + (it[8],)))
    w("};")
    w("")
    w("// Item ranges per accessory category: hat, eyewear, face, neck.")
    w("inline constexpr uint8_t kCategoryFirst[4] = {%s};" % ", ".join(map(str, cat_first)))
    w("inline constexpr uint8_t kCategorySize[4] = {%s};" % ", ".join(str(len(cats[c])) for c in ITEM_CATEGORIES))
    w("")
    w("inline constexpr const char* kItemNames[%d] = {" % len(items))
    for it in items:
        w("    %s,  // %s" % (c_str(it[9]), it[8]))
    w("};")
    w("")
    w("// Palettes, RGB565 per role: %s." % ", ".join(ROLES))
    w("constexpr int kPaletteCount = %d;" % len(PALETTES))
    w("inline constexpr uint16_t kPalettes[%d][kRoleCount] = {" % len(PALETTES))
    for p in PALETTES:
        w("    {%s},  // %s" % (", ".join("0x%04X" % rgb565(h) for h in p[2:]), p[0]))
    w("};")
    w("inline constexpr const char* kPaletteNames[%d] = {%s};" % (len(PALETTES), ", ".join(c_str(p[1]) for p in PALETTES)))
    w("constexpr int kStyleCount = %d;" % len(STYLES))
    w("inline constexpr const char* kStyleNames[%d] = {%s};" % (len(STYLES), ", ".join(c_str(s[1]) for s in STYLES)))
    w("inline constexpr const char* kCategoryNames[%d] = {%s};" % (len(CATEGORIES), ", ".join(c_str(c[1]) for c in CATEGORIES)))
    w("")
    w("}  // namespace avatar::data")
    text = "\n".join(out) + "\n"
    stats = {"words": len(words), "shapes": len(shapes), "items": len(items),
             "flash": len(words) * 2 + len(shapes) * 18 + len(items) * 14 + len(PALETTES) * len(ROLES) * 2}
    return text, stats


# ------------------------------------------------------------------ codes -----

B32 = "0123456789abcdefghjkmnpqrstvwxyz"


def encode(fields):
    """fields: palette, style, hat, eyewear, face, neck, spare (bytes)."""
    v = 0
    for f in fields:
        v = (v << 8) | (f & 0xFF)
    v <<= 4
    s = "".join(B32[(v >> (5 * (11 - i))) & 31] for i in range(12)).rstrip("0")
    return "a1-" + s


def decode(code):
    assert code[:1] == "a" and code[2:3] == "-"
    body = code[3:].lower()
    v = 0
    for i in range(12):
        ch = body[i] if i < len(body) else "0"
        v = (v << 5) | B32.index({"i": "1", "l": "1", "o": "0"}.get(ch, ch))
    v >>= 4
    return [(v >> (8 * (6 - i))) & 0xFF for i in range(7)]


# ------------------------------------------------------------------ renderer --
# A reference rasterizer, independent of the device one: 16 sub-scanlines, nonzero
# winding, exact horizontal span coverage, compositing in 8-bit sRGB.

SS = 16


def raster(contours, size, x_off=0.0, y_off=0.0, scale=None, ss=SS):
    """Coverage (0..1) of contours given in vertex units, on a size x size grid.

    ss sample lines per row (the pixel style uses one, through the cell centre)."""
    k = size / (VIEW * Q) if scale is None else scale
    x0q, y0q = VIEW_X0 * Q, VIEW_Y0 * Q
    edges = []
    ymin, ymax, xmin, xmax = 1e9, -1e9, 1e9, -1e9
    for c in contours:
        pts = [((x - x0q) * k + x_off, (y - y0q) * k + y_off) for x, y in c]
        n = len(pts)
        for i in range(n):
            xa, ya = pts[i]
            xb, yb = pts[(i + 1) % n]
            xmin, xmax = min(xmin, xa), max(xmax, xa)
            if ya == yb:
                continue
            d = 1
            if ya > yb:
                xa, ya, xb, yb, d = xb, yb, xa, ya, -1
            edges.append((ya, yb, xa, (xb - xa) / (yb - ya), d))
            ymin, ymax = min(ymin, ya), max(ymax, yb)
    if not edges:
        return None
    r0, r1 = max(0, int(math.floor(ymin))), min(size, int(math.ceil(ymax)))
    c0, c1 = max(0, int(math.floor(xmin))), min(size, int(math.ceil(xmax)))
    w = c1 - c0
    if w <= 0 or r1 <= r0:
        return None
    rows = []
    edges.sort()
    wgt = 1.0 / ss
    for row in range(r0, r1):
        act = [e for e in edges if e[0] < row + 1 and e[1] > row]
        acc = [0.0] * (w + 2)
        for s in range(ss):
            ys = row + (s + 0.5) / ss
            xs = [(xa + (ys - ya) * kk, d) for ya, yb, xa, kk, d in act if ya <= ys < yb]
            if not xs:
                continue
            xs.sort()
            wind = 0
            start = 0.0
            for x, d in xs:
                prev = wind
                wind += d
                if prev == 0 and wind != 0:
                    start = x
                elif prev != 0 and wind == 0:
                    a, bq = max(start - c0, 0.0), min(x - c0, float(w))
                    if bq <= a:
                        continue
                    ia, ib = int(a), int(bq)
                    if ia == ib:
                        acc[ia] += (bq - a) * wgt
                        acc[ia + 1] -= (bq - a) * wgt
                    else:
                        fa = (ia + 1 - a) * wgt
                        fb = (bq - ib) * wgt
                        acc[ia] += fa
                        acc[ia + 1] += wgt - fa
                        acc[ib] += fb - wgt
                        acc[ib + 1] -= fb
        line = []
        v = 0.0
        for i in range(w):
            v += acc[i]
            line.append(min(1.0, max(0.0, v)))
        rows.append(line)
    return (c0, r0, w, rows)


class Image:
    def __init__(self, w, h, bg):
        self.w, self.h = w, h
        self.px = [list(bg) for _ in range(w * h)]

    def blend(self, cov, color, clip=None):
        if cov is None:
            return
        c0, r0, w, rows = cov
        for j, line in enumerate(rows):
            y = r0 + j
            if y >= self.h:
                break
            base = y * self.w
            for i, a in enumerate(line):
                if a <= 0:
                    continue
                x = c0 + i
                if x >= self.w:
                    break
                p = self.px[base + x]
                p[0] += (color[0] - p[0]) * a
                p[1] += (color[1] - p[1]) * a
                p[2] += (color[2] - p[2]) * a

    def rect(self, x, y, w, h, color):
        for yy in range(max(0, y), min(self.h, y + h)):
            for xx in range(max(0, x), min(self.w, x + w)):
                self.px[yy * self.w + xx] = list(color)

    def rgb(self):
        return bytes(max(0, min(255, int(v + 0.5))) for p in self.px for v in p)


def pixel_grid(size):
    """Cell size, logical size and offset of the pixel style: about PIXEL_CELLS cells across."""
    c = max(1, size // PIXEL_CELLS)
    n = size // c
    return c, n, (size - n * c) // 2


def draw_order(base, cats, fields):
    sources = [base]
    for i, cat in enumerate(ITEM_CATEGORIES):
        v = fields[2 + i]
        lst = cats[cat]
        sources.append(lst[v][2] if 0 < v < len(lst) else [])
    order = []
    for layer in range(L_HAT + 1):
        for src in sources:
            for s in sorted(src, key=lambda s: s.layer) if src is not base else src:
                if s.layer == layer:
                    order.append(s)
    return order


def render(fields, size, bg=(0, 0, 0)):
    base, cats = _init_model()
    palette = fields[0] if fields[0] < len(PALETTES) else 0
    style = fields[1] if fields[1] < len(STYLES) else 0
    cols = [expand565(rgb565(h)) for h in PALETTES[palette][2:]]
    img = Image(size, size, bg)
    if style == 2:
        c, n, off = pixel_grid(size)
        eff = PIXEL_VARIANT
    else:
        eff = size
    for s in draw_order(base, cats, fields):
        if not (s.min_px <= eff < s.max_px):
            continue
        if style == 1:
            role = s.orole
        else:
            if not (s.flags & (F_PIXEL if style == 2 else F_STD)):
                continue
            role = s.role
        if role == HIDDEN:
            continue
        if style == 1 and role == R["EDGE"]:
            role = R["FACE"]        # the outline style has no border band
        edge = R["FACE"] if style == 1 else R["EDGE"]
        if s.flags & F_SKIP_SAME and cols[edge] == cols[role]:
            continue
        col = cols[role]
        if style == 2:
            cov = raster(s.q, n, ss=1)
            if cov is None:
                continue
            c0, r0, w, rows = cov
            for j, line in enumerate(rows):
                for i, a in enumerate(line):
                    if a >= 0.5:
                        img.rect(off + (c0 + i) * c, off + (r0 + j) * c, c, c, col)
        else:
            img.blend(raster(s.q, size), col)
    return img


# ------------------------------------------------------------------ PNG -------

def png_bytes(w, h, rgb):
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def write_png(path, w, h, rgb):
    pathlib.Path(path).write_bytes(png_bytes(w, h, rgb))


def read_png_rgb(path):
    """Minimal reader for the 8-bit RGB PNGs written above (filter 0 only)."""
    data = pathlib.Path(path).read_bytes()
    pos = 8
    idat = b""
    w = h = 0
    while pos < len(data):
        n = struct.unpack(">I", data[pos:pos + 4])[0]
        t = data[pos + 4:pos + 8]
        d = data[pos + 8:pos + 8 + n]
        if t == b"IHDR":
            w, h = struct.unpack(">II", d[:8])
        elif t == b"IDAT":
            idat += d
        pos += 12 + n
    raw = zlib.decompress(idat)
    rows = [raw[y * (w * 3 + 1) + 1:(y + 1) * (w * 3 + 1)] for y in range(h)]
    return w, h, b"".join(rows)


MODEL = None


def _init_model():
    global MODEL
    if MODEL is None:
        base, cats = build_all()
        quantize(base)
        for cat in ITEM_CATEGORIES:
            for _, _, sh, _ in cats[cat]:
                quantize(sh)
        MODEL = (base, cats)
    return MODEL


def _job(args):
    name, fields, size, bg = args
    _init_model()
    img = render(fields, size, bg)
    return name, size, img.rgb()


# ------------------------------------------------------------------ previews --

def curated():
    def f(pal, style, hat, eye, face, neck):
        idx = {}
        for cat, key in (("hat", hat), ("eyewear", eye), ("face", face), ("neck", neck)):
            keys = ["none"] + [k for k, *_ in ITEMS[cat]]
            idx[cat] = keys.index(key)
        pi = [p[0] for p in PALETTES].index(pal)
        si = [s[0] for s in STYLES].index(style)
        return [pi, si, idx["hat"], idx["eyewear"], idx["face"], idx["neck"], 0]

    return [
        ("professor", f("classic", "standard", "mortarboard", "round", "beard", "none")),
        ("gentleman", f("classic", "standard", "tophat", "monocle", "handlebar", "bowtie")),
        ("royal", f("amber", "standard", "crown", "none", "blush", "medal")),
        ("cool", f("indigo", "standard", "cap", "sunglasses", "none", "none")),
        ("winter", f("classic", "standard", "beanie", "none", "blush", "scarf")),
        ("cat", f("rose", "standard", "catears", "none", "blush", "bell")),
        ("chef", f("light", "standard", "chef", "none", "chevron", "bandana")),
        ("dj", f("teal", "standard", "headphones", "visor", "none", "none")),
        ("artist", f("classic", "outline", "beret", "square", "pencil", "scarf")),
        ("angel", f("mono", "standard", "halo", "none", "freckles", "none")),
        ("party", f("rose", "pixel", "party", "hearts", "tongue", "bowtie")),
        ("robot", f("classic", "pixel", "antenna", "visor", "none", "tie")),
        ("pirate", f("classic", "standard", "bow", "patch", "goatee", "bandana")),
        ("spring", f("light", "standard", "flower", "none", "freckles", "none")),
    ]


def label_font(px):
    try:
        from PIL import ImageFont
    except ImportError:
        return None
    for p in ("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
              "/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc"):
        if os.path.exists(p):
            try:
                return ImageFont.truetype(p, px)
            except OSError:
                pass
    return ImageFont.load_default()


def grid(cells, cols, cell, out, bg=(24, 26, 29), labels=True):
    """cells: list of (label, size, rgb) composed into one PNG (Pillow for labels if present)."""
    pad, lab = 8, 18 if labels else 0
    rows = (len(cells) + cols - 1) // cols
    W, H = cols * (cell + pad) + pad, rows * (cell + pad + lab) + pad
    canvas = bytearray(bytes(bg) * (W * H))
    for i, (label, size, rgb) in enumerate(cells):
        cx = pad + (i % cols) * (cell + pad) + (cell - size) // 2
        cy = pad + (i // cols) * (cell + pad + lab) + (cell - size) // 2
        for y in range(size):
            o = ((cy + y) * W + cx) * 3
            canvas[o:o + size * 3] = rgb[y * size * 3:(y + 1) * size * 3]
    try:
        from PIL import Image as PImage, ImageDraw
    except ImportError:
        write_png(out, W, H, bytes(canvas))
        return
    im = PImage.frombytes("RGB", (W, H), bytes(canvas))
    if labels:
        d = ImageDraw.Draw(im)
        font = label_font(12)
        for i, (label, size, rgb) in enumerate(cells):
            x = pad + (i % cols) * (cell + pad)
            y = pad + (i // cols) * (cell + pad + lab) + cell + 2
            d.text((x, y), label, fill=(200, 204, 208), font=font)
    im.save(out)


def previews(out_dir, jobs_n):
    _init_model()
    base, cats = MODEL
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "items").mkdir(exist_ok=True)
    jobs = []
    entries = []
    for ci, cat in enumerate(ITEM_CATEGORIES):
        for idx, (key, name, _, _) in enumerate(cats[cat]):
            if idx == 0 and ci > 0:
                continue
            fields = [0, 0, 0, 0, 0, 0, 0]
            fields[2 + ci] = idx
            tag = "%s-%02d-%s" % (cat, idx, key) if idx else "base"
            entries.append(("items", tag, name if idx else "基础笑脸", fields))
    for si in (1, 2):
        for ci, cat in enumerate(ITEM_CATEGORIES):
            for idx, (key, name, _, _) in enumerate(cats[cat]):
                if idx == 0 and ci > 0:
                    continue
                fields = [0, si, 0, 0, 0, 0, 0]
                fields[2 + ci] = idx
                tag = "%s-%s-%02d-%s" % (STYLES[si][0], cat, idx, key)
                entries.append((STYLES[si][0], tag, "%s · %s" % (name if idx else "基础笑脸", STYLES[si][1]), fields))
    for pi, p in enumerate(PALETTES):
        for si, s in enumerate(STYLES):
            entries.append(("palettes", "palette-%d-%s-style-%d-%s" % (pi, p[0], si, s[0]), "%s · %s" % (p[1], s[1]),
                            [pi, si, 0, 0, 0, 0, 0]))
    for key, fields in curated():
        entries.append(("curated", "curated-" + key, encode(fields), fields))
    (out_dir / "manifest.txt").write_text("".join("%s %s\n" % (tag, encode(fields)) for _, tag, _, fields in entries))
    for group, tag, label, fields in entries:
        for size in (140, 32):
            jobs.append(((group, tag, label), fields, size, (0, 0, 0)))
    with multiprocessing.Pool(jobs_n) as pool:
        results = pool.map(_job, jobs, chunksize=1)
    by = {}
    for (group, tag, label), size, rgb in results:
        write_png(out_dir / "items" / ("%s-%d.png" % (tag, size)), size, size, rgb)
        by.setdefault(group, []).append((tag, label, size, rgb))
    for group in ("items", "outline", "pixel", "palettes", "curated"):
        lst = by[group]
        for size in (140, 32):
            cells = [(label, s, rgb) for tag, label, s, rgb in lst if s == size]
            cell = 140 if size == 140 else 64
            cols = 8 if size == 140 else 12
            grid(cells, cols, cell, out_dir / ("%s-%d.png" % (group, size)))
            if size == 32:
                # The same small renders magnified 3x (nearest neighbour) to inspect pixels.
                big = []
                for label, s, rgb in cells:
                    m = bytearray()
                    for y in range(s * 3):
                        row = rgb[(y // 3) * s * 3:(y // 3 + 1) * s * 3]
                        for x in range(s):
                            m += row[x * 3:x * 3 + 3] * 3
                    big.append((label, s * 3, bytes(m)))
                grid(big, 10, 96, out_dir / ("%s-32x3.png" % group))
    write_index(out_dir, by)


def write_index(out_dir, by):
    html = ["<!doctype html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">",
            "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">",
            "<title>ANet Card 头像预览</title><style>",
            ":root{--bg:#0d0d0f;--card:#16181c;--fg:#e4e6e9;--mute:#8f949a}",
            "body{margin:0;padding:24px 16px;background:var(--bg);color:var(--fg);font:14px/1.5 system-ui,sans-serif}",
            "h1{font-size:20px;margin:0 0 4px}h2{font-size:16px;margin:28px 0 10px}p{color:var(--mute);margin:0 0 12px}",
            ".grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(168px,1fr));gap:10px}",
            ".cell{background:var(--card);border-radius:10px;padding:10px;text-align:center}",
            ".cell img{image-rendering:pixelated;display:block;margin:0 auto}",
            ".row{display:flex;align-items:flex-end;justify-content:center;gap:10px;min-height:140px}",
            ".cap{margin-top:6px;font-size:13px}.code{color:var(--mute);font:12px ui-monospace,monospace}",
            "</style></head><body>",
            "<h1>ANet Card 头像</h1><p>由 tools/make_avatar.py 生成的参考渲染（140 px 与 32 px，32 px 另以 2 倍放大显示）。</p>"]
    titles = {"items": "全部部件（标准风格）", "outline": "全部部件（线框风格）", "pixel": "全部部件（像素风格）",
              "palettes": "配色与风格", "curated": "组合示例"}
    for group in ("items", "palettes", "curated", "outline", "pixel"):
        html.append("<h2>%s</h2><div class=\"grid\">" % titles[group])
        seen = []
        for tag, label, size, _ in by[group]:
            if tag in seen:
                continue
            seen.append(tag)
            html.append("<div class=\"cell\"><div class=\"row\"><img src=\"items/%s-140.png\" width=\"140\" height=\"140\" alt=\"\">"
                        "<img src=\"items/%s-32.png\" width=\"64\" height=\"64\" alt=\"\"></div>"
                        "<div class=\"cap\">%s</div><div class=\"code\">%s</div></div>" % (tag, tag, label, tag))
        html.append("</div>")
    html.append("</body></html>")
    (out_dir / "index.html").write_text("\n".join(html), encoding="utf-8")


# ------------------------------------------------------------------ main ------

def check_edges(base, cats, cap=96):
    """The device rasterizer keeps at most `cap` edges per pixel row of one shape."""
    worst = (0, "")
    shapes = [("base." + s.name, s) for s in base]
    for cat in ITEM_CATEGORIES:
        for key, _, sh, _ in cats[cat]:
            shapes += [("%s.%s.%s" % (cat, key, s.name), s) for s in sh]
    for label, s in shapes:
        for size in (24, 32, 150):
            band = VIEW * Q / size
            ys = []
            for c in s.q:
                n = len(c)
                for i in range(n):
                    ya, yb = c[i][1], c[(i + 1) % n][1]
                    if ya != yb:
                        ys.append((min(ya, yb), max(ya, yb)))
            if not ys:
                continue
            lo = min(a for a, _ in ys)
            hi = max(b for _, b in ys)
            y = lo
            while y < hi:
                cnt = sum(1 for a, b in ys if a < y + band and b > y)
                if cnt > worst[0]:
                    worst = (cnt, "%s @%d" % (label, size))
                y += band / 2
    return worst


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--header-only", action="store_true")
    ap.add_argument("--no-previews", action="store_true")
    ap.add_argument("--render", nargs=3, metavar=("CODE", "SIZE", "OUT"))
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()
    base, cats = _init_model()
    if args.render:
        code, size, out = args.render
        img = render(decode(code), int(size))
        write_png(out, int(size), int(size), img.rgb())
        return
    text, stats = emit_header(base, cats)
    HEADER.write_text(text)
    worst = check_edges(base, cats)
    # Everything, halos included, stays on the canvas.
    lim = (VIEW_X0 * Q, VIEW_Y0 * Q, (VIEW_X0 + VIEW) * Q, (VIEW_Y0 + VIEW) * Q)
    for cat in ITEM_CATEGORIES:
        for key, _, sh, _ in cats[cat]:
            for sp in sh:
                x0, y0, x1, y1 = sp.bounds
                if sp.q and (x0 < lim[0] or y0 < lim[1] or x1 > lim[2] or y1 > lim[3]):
                    sys.exit("%s.%s.%s leaves the canvas: %s" % (cat, key, sp.name, sp.bounds))
    print("wrote %s: %d shapes, %d items, %d vertex words, about %.1f KB of flash; widest row %d edges (%s)"
          % (HEADER.relative_to(ROOT), stats["shapes"], stats["items"], stats["words"], stats["flash"] / 1024, worst[0], worst[1]))
    if not (args.header_only or args.no_previews):
        previews(PREVIEW, args.jobs)
        print("wrote %s" % PREVIEW.relative_to(ROOT))


if __name__ == "__main__":
    main()
