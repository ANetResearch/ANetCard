"""Lucide icons (ISC licence, assets/lucide/LICENSE) for the firmware.

Two products from the same SVG files:
  mask(name, px, stroke)   an 8-bit coverage mask rendered by Skia's SVG
                           renderer at the exact device size (round caps and
                           joins, as Lucide draws them);
  outline(name, n)         the icon's strokes as subpaths of n points evenly
                           spaced by arc length, in 1/8 units of the 24-unit
                           grid, for morphing on the device (the method of
                           morphicons: resample, pair, interpolate).
"""
from __future__ import annotations

import math
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LUCIDE = ROOT / "assets" / "lucide"
PYDEPS = ROOT / "build" / "pydeps"
if PYDEPS.exists() and str(PYDEPS) not in sys.path:
    sys.path.insert(0, str(PYDEPS))


def _svg_text(name: str, stroke: float) -> bytes:
    text = (LUCIDE / f"{name}.svg").read_text(encoding="utf-8")
    text = text.replace('stroke="currentColor"', 'stroke="#FFFFFF"')
    text = re.sub(r'stroke-width="[0-9.]+"', f'stroke-width="{stroke}"', text, count=1)
    return text.encode()


def mask(name: str, px: int, stroke: float = 2.0) -> list[int]:
    """Coverage (0..255) of the icon at px x px, row by row."""
    import skia
    svg = _svg_text(name, stroke)
    dom = skia.SVGDOM.MakeFromStream(skia.MemoryStream(svg))
    dom.setContainerSize(skia.Size(px, px))
    surface = skia.Surface(px, px)
    canvas = surface.getCanvas()
    canvas.clear(skia.ColorTRANSPARENT)
    canvas.scale(px / 24.0, px / 24.0)
    dom.setContainerSize(skia.Size(24, 24))
    dom.render(canvas)
    image = surface.makeImageSnapshot().toarray()   # rows of RGBA
    return [int(image[y][x][3]) for y in range(px) for x in range(px)]


# ---------------------------------------------------------------- outlines --

_NUM = re.compile(r"[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?")
_TOKEN = re.compile(r"[MmLlHhVvCcSsQqTtAaZz]|[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?")


def _arc(x1, y1, rx, ry, phi, large, sweep, x2, y2, steps=24):
    """Endpoint arc to points (SVG implementation notes F.6)."""
    if rx == 0 or ry == 0:
        return [(x2, y2)]
    phi = math.radians(phi)
    c, s = math.cos(phi), math.sin(phi)
    dx, dy = (x1 - x2) / 2, (y1 - y2) / 2
    x1p, y1p = c * dx + s * dy, -s * dx + c * dy
    rx, ry = abs(rx), abs(ry)
    lam = x1p ** 2 / rx ** 2 + y1p ** 2 / ry ** 2
    if lam > 1:
        rx, ry = rx * math.sqrt(lam), ry * math.sqrt(lam)
    num = rx ** 2 * ry ** 2 - rx ** 2 * y1p ** 2 - ry ** 2 * x1p ** 2
    den = rx ** 2 * y1p ** 2 + ry ** 2 * x1p ** 2
    k = math.sqrt(max(0.0, num / den)) if den else 0.0
    if large == sweep:
        k = -k
    cxp, cyp = k * rx * y1p / ry, -k * ry * x1p / rx
    cx, cy = c * cxp - s * cyp + (x1 + x2) / 2, s * cxp + c * cyp + (y1 + y2) / 2

    def angle(ux, uy, vx, vy):
        a = math.atan2(ux * vy - uy * vx, ux * vx + uy * vy)
        return a

    t1 = angle(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry)
    dt = angle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry)
    if not sweep and dt > 0:
        dt -= 2 * math.pi
    elif sweep and dt < 0:
        dt += 2 * math.pi
    n = max(2, int(abs(dt) / (math.pi / 12)) + 1)
    pts = []
    for i in range(1, n + 1):
        t = t1 + dt * i / n
        x, y = rx * math.cos(t), ry * math.sin(t)
        pts.append((c * x - s * y + cx, s * x + c * y + cy))
    return pts


def _cubic(p0, p1, p2, p3, steps=12):
    out = []
    for i in range(1, steps + 1):
        t = i / steps
        u = 1 - t
        out.append((u ** 3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t ** 3 * p3[0],
                    u ** 3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t ** 3 * p3[1]))
    return out


def _path(d: str):
    """SVG path data to [(points, closed)]."""
    tokens = _TOKEN.findall(d)
    subs, cur, closed = [], [], False
    x = y = sx = sy = 0.0
    last_ctrl = None
    cmd = None
    i = 0

    def num():
        nonlocal i
        v = float(tokens[i])
        i += 1
        return v

    def flush(was_closed):
        nonlocal cur
        if len(cur) >= 2:
            subs.append((cur, was_closed))
        cur = []

    while i < len(tokens):
        if re.match(r"[A-Za-z]", tokens[i]):
            cmd = tokens[i]
            i += 1
        rel = cmd.islower()
        c = cmd.upper()
        if c == "M":
            flush(False)
            nx, ny = num(), num()
            x, y = (x + nx, y + ny) if rel else (nx, ny)
            sx, sy = x, y
            cur = [(x, y)]
            cmd = "l" if rel else "L"
            last_ctrl = None
        elif c == "L":
            nx, ny = num(), num()
            x, y = (x + nx, y + ny) if rel else (nx, ny)
            cur.append((x, y))
            last_ctrl = None
        elif c == "H":
            nx = num()
            x = x + nx if rel else nx
            cur.append((x, y))
            last_ctrl = None
        elif c == "V":
            ny = num()
            y = y + ny if rel else ny
            cur.append((x, y))
            last_ctrl = None
        elif c in "CS":
            if c == "C":
                x1, y1 = num(), num()
                if rel:
                    x1, y1 = x + x1, y + y1
            else:
                x1, y1 = (2 * x - last_ctrl[0], 2 * y - last_ctrl[1]) if last_ctrl else (x, y)
            x2, y2, nx, ny = num(), num(), num(), num()
            if rel:
                x2, y2, nx, ny = x + x2, y + y2, x + nx, y + ny
            cur += _cubic((x, y), (x1, y1), (x2, y2), (nx, ny))
            last_ctrl = (x2, y2)
            x, y = nx, ny
        elif c in "QT":
            if c == "Q":
                qx, qy = num(), num()
                if rel:
                    qx, qy = x + qx, y + qy
            else:
                qx, qy = (2 * x - last_ctrl[0], 2 * y - last_ctrl[1]) if last_ctrl else (x, y)
            nx, ny = num(), num()
            if rel:
                nx, ny = x + nx, y + ny
            cur += _cubic((x, y), (x + 2 / 3 * (qx - x), y + 2 / 3 * (qy - y)),
                          (nx + 2 / 3 * (qx - nx), ny + 2 / 3 * (qy - ny)), (nx, ny))
            last_ctrl = (qx, qy)
            x, y = nx, ny
        elif c == "A":
            rx, ry, phi, large, sweep, nx, ny = (num() for _ in range(7))
            if rel:
                nx, ny = x + nx, y + ny
            cur += _arc(x, y, rx, ry, phi, int(large), int(sweep), nx, ny)
            x, y = nx, ny
            last_ctrl = None
        elif c == "Z":
            x, y = sx, sy
            flush(True)
            cur = [(x, y)]
            last_ctrl = None
        else:
            raise ValueError(f"unsupported path command {cmd}")
    flush(False)
    # A path that returns to its start without Z is closed as well.
    return [(pts, closed or (len(pts) > 2 and math.dist(pts[0], pts[-1]) < 0.05)) for pts, closed in subs]


def _ellipse(cx, cy, rx, ry, n=48):
    return [(cx + rx * math.cos(2 * math.pi * k / n), cy + ry * math.sin(2 * math.pi * k / n)) for k in range(n)]


def _rect(x, y, w, h, rx, ry):
    if not rx and not ry:
        return [(x, y), (x + w, y), (x + w, y + h), (x, y + h)]
    rx = rx or ry
    ry = ry or rx
    pts = []
    for (cx, cy, a0) in ((x + w - rx, y + ry, -90), (x + w - rx, y + h - ry, 0), (x + rx, y + h - ry, 90),
                         (x + rx, y + ry, 180)):
        for k in range(7):
            a = math.radians(a0 + 15 * k)
            pts.append((cx + rx * math.cos(a), cy + ry * math.sin(a)))
    return pts


def subpaths(name: str):
    """[(points, closed)] in the 24-unit grid."""
    root = ET.parse(LUCIDE / f"{name}.svg").getroot()
    out = []
    for el in root.iter():
        tag = el.tag.split("}")[-1]
        a = {k: v for k, v in el.attrib.items()}
        f = lambda k, d=0.0: float(a.get(k, d))
        if tag == "path":
            out += _path(a["d"])
        elif tag == "circle":
            out.append((_ellipse(f("cx"), f("cy"), f("r"), f("r")), True))
        elif tag == "ellipse":
            out.append((_ellipse(f("cx"), f("cy"), f("rx"), f("ry")), True))
        elif tag == "rect":
            out.append((_rect(f("x"), f("y"), f("width"), f("height"), f("rx"), f("ry")), True))
        elif tag == "line":
            out.append(([(f("x1"), f("y1")), (f("x2"), f("y2"))], False))
        elif tag in ("polyline", "polygon"):
            nums = [float(v) for v in _NUM.findall(a["points"])]
            out.append((list(zip(nums[0::2], nums[1::2])), tag == "polygon"))
    return out


def _resample(points, closed, n):
    pts = list(points)
    if closed and pts[0] != pts[-1]:
        pts.append(pts[0])
    seg = [math.dist(pts[k], pts[k + 1]) for k in range(len(pts) - 1)]
    total = sum(seg) or 1e-6
    count = n if closed else n - 1
    out, k, acc = [], 0, 0.0
    for j in range(n):
        target = total * j / count
        while k < len(seg) - 1 and acc + seg[k] < target:
            acc += seg[k]
            k += 1
        t = 0.0 if seg[k] == 0 else min(1.0, max(0.0, (target - acc) / seg[k]))
        out.append((pts[k][0] + (pts[k + 1][0] - pts[k][0]) * t, pts[k][1] + (pts[k + 1][1] - pts[k][1]) * t))
    return out, total


def outline(name: str, n: int = 32, limit: int = 6):
    """Subpaths resampled to n points, longest first, at most `limit`.

    Closed subpaths start at their top-left-most point and run clockwise, open
    ones run left to right (or top to bottom), so that pairs line up."""
    result = []
    for pts, closed in subpaths(name):
        if closed:
            area = sum(pts[k][0] * pts[(k + 1) % len(pts)][1] - pts[(k + 1) % len(pts)][0] * pts[k][1]
                       for k in range(len(pts)))
            if area < 0:   # y is down: positive area is clockwise on screen
                pts = pts[::-1]
        else:
            a, b = pts[0], pts[-1]
            if (b[0], b[1]) < (a[0], a[1]):
                pts = pts[::-1]
        res, length = _resample(pts, closed, n)
        if closed:
            start = min(range(n), key=lambda k: (res[k][1] + res[k][0]))
            res = res[start:] + res[:start]
        result.append((length, res, closed))
    result.sort(key=lambda r: -r[0])
    return [(res, closed) for _, res, closed in result[:limit]]
