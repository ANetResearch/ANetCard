#!/usr/bin/env python3
"""Status animations of the ANet smiley for the lock screen and the island.

The smiley is drawn from the brand geometry (tools/brand/smiley.py) with
expression parameters: eyes, mouth, the network's nodes and connectors, a
bounce, and a badge. Frames are rendered with Skia at the exact device size
and encoded in the boot-animation format (firmware/main/bootanim.h), one
animation per pack entry, into the "uianim" partition.

Entry names: <size>_<state>_<part>
  size   lg  lock screen and home, smiley 65 px (canvas 76 px)
         md  expanded island, smiley 41 px (canvas 48 px)
         sm  compact island, smiley 24 px (canvas 28 px, the brand minimum)
  part   in    played once; for terminal states it ends on the final frame
         loop  repeated after "in"
         p     progress-indexed: every frame is a key frame (header flag 1)

Every state ends in a defined frame. Terminal states (done, error, happy)
hold their last frame: the outcome stays on screen until it is dismissed.

Usage:
  PYTHONPATH=build/pydeps python3 tools/make_uianim.py --out build/uianim.bin --preview build/uianim
(skia-python: pip install --target build/pydeps skia-python)
"""
from __future__ import annotations

import argparse
import json
import math
import struct
import subprocess
import sys
from dataclasses import dataclass, field, replace
from pathlib import Path

import numpy as np
import skia
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "brand"))
import smiley as brand  # noqa: E402

FPS = 30
PARTITION_BYTES = 0x200000
RED, WHITE, BLACK = "#E93024", "#FFFFFF", "#000000"
DIM_LINE = "#4A4E54"
# Canvas in smiley units: room for the badge at the top right and the bounce.
VIEW = (-80.0, -140.0, 1410.0, 1410.0)
SIZES = {"lg": 76, "md": 48, "sm": 28}
CENTRE = (597.0, 605.0)
BADGE = (1105.0, 135.0)
BADGE_R = 175.0


# ------------------------------------------------------------- geometry ----

class Route:
    """A polyline through the network's connectors, measured in smiley units."""

    def __init__(self, points: list[tuple[float, float]]):
        self.points = points
        self.cum = [0.0]
        for (x0, y0), (x1, y1) in zip(points, points[1:]):
            self.cum.append(self.cum[-1] + math.hypot(x1 - x0, y1 - y0))
        self.length = self.cum[-1]

    def at(self, s: float) -> tuple[float, float]:
        s = min(max(s, 0.0), self.length)
        for i in range(1, len(self.cum)):
            if s <= self.cum[i]:
                (x0, y0), (x1, y1) = self.points[i - 1], self.points[i]
                k = (s - self.cum[i - 1]) / max(1e-6, self.cum[i] - self.cum[i - 1])
                return x0 + (x1 - x0) * k, y0 + (y1 - y0) * k
        return self.points[-1]

    def sub(self, s0: float, s1: float) -> str:
        s0, s1 = max(0.0, s0), min(self.length, s1)
        if s1 <= s0:
            return ""
        pts = [self.at(s0)] + [p for p, c in zip(self.points, self.cum) if s0 < c < s1] + [self.at(s1)]
        return "M" + " L".join("%.1f %.1f" % p for p in pts)


def _connector_routes() -> dict[str, Route]:
    n = brand.NODES
    h = brand.H
    (x1, y1), (x2, _), (x3, _), (x4, y4), (x5, _), (_, y6), (_, yf) = (n[k] for k in ("n1", "n2", "n3", "n4", "n5", "n6", "foot"))
    k = 18
    bend = [(x3 - k + k * math.sin(a), y4 - k + k * math.cos(a)) for a in np.linspace(0, math.pi / 2, 5)]
    return {
        "n6-n1": Route([(x1, y6 - h), (x1, y1 + h)]),
        "n1-n2": Route([(x1 + h, y1), (x2 - h, y1)]),
        "n2-n4": Route([(x2, y1 + h), (x2, y4 - h)]),
        "n4-n5": Route([(x4 + h, y4), (x5 - h, y4)]),
        "n5-n3": Route([(x5 + h, y4)] + bend + [(x3, y1 + h)]),
        "n5-foot": Route([(x5, y4 + h), (x5, yf - h)]),
    }


ROUTES = _connector_routes()
# The comet's tour: (connector, node reached at its end).
TOUR = [("n6-n1", "n1"), ("n1-n2", "n2"), ("n2-n4", "n4"), ("n4-n5", "n5"), ("n5-n3", "n3"), ("n5-foot", "foot")]
TOUR_LENGTH = sum(ROUTES[c].length for c, _ in TOUR)
NODE_ORDER = ["n1", "n2", "n4", "n5", "n3", "n6"]


# ----------------------------------------------------------- expression ----

@dataclass
class Face:
    eye: str = "sq"          # sq | line | happy | x
    ex: float = 0.0          # gaze offset, smiley units
    ey: float = 0.0
    esx: float = 1.0
    esy: float = 1.0
    mouth: str = "smile"     # smile | open | o
    curve: float = 1.0       # smile depth; negative frowns
    mw: float = 1.0          # mouth width
    open: float = 0.0        # open mouth depth 0..1
    o: float = 40.0          # radius of the round mouth
    glow: dict = field(default_factory=dict)   # node -> 0..1 (red to white)
    dim: float = 0.0         # connectors fade to grey, 0..1
    comet: float | None = None                 # position along TOUR, units
    tx: float = 0.0
    ty: float = 0.0
    scale: float = 1.0
    badge: str | None = None  # check | bang | ask | rec
    bs: float = 0.0          # badge scale
    bdy: float = 0.0
    bt: float = 1.0          # check stroke progress
    z: float | None = None   # sleeping letter phase 0..1


def mix(a: str, b: str, t: float) -> str:
    t = min(max(t, 0.0), 1.0)
    ca = [int(a[i:i + 2], 16) for i in (1, 3, 5)]
    cb = [int(b[i:i + 2], 16) for i in (1, 3, 5)]
    return "#%02X%02X%02X" % tuple(round(x + (y - x) * t) for x, y in zip(ca, cb))


def f(v: float) -> str:
    return brand.f(v)


def rrect(cx: float, cy: float, w: float, h: float, r: float, fill: str) -> str:
    r = min(r, w / 2, h / 2)
    return '<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="%s"/>' % (f(cx - w / 2), f(cy - h / 2), f(w), f(h), f(r), fill)


def eyes(p: Face) -> str:
    out = []
    for side in (-1, 1):
        cx = brand.FACE_X + side * brand.EYE_DX + p.ex
        cy = brand.EYE_Y + p.ey
        e = brand.EYE
        if p.eye == "sq":
            out.append(rrect(cx, cy, e * p.esx, max(16.0, e * p.esy), brand.NODE_R, WHITE))
        elif p.eye == "line":
            out.append(rrect(cx, cy + 10, e * 1.08, 20, 10, WHITE))
        elif p.eye == "happy":
            out.append('<path d="M%s %sA46 46 0 0 1 %s %s" fill="none" stroke="#FFFFFF" stroke-width="24" stroke-linecap="round"/>'
                       % (f(cx - 42), f(cy + 22), f(cx + 42), f(cy + 22)))
        elif p.eye == "x":
            d = 34
            out.append('<path d="M%s %sL%s %sM%s %sL%s %s" stroke="#FFFFFF" stroke-width="22" stroke-linecap="round"/>'
                       % (f(cx - d), f(cy - d), f(cx + d), f(cy + d), f(cx - d), f(cy + d), f(cx + d), f(cy - d)))
    return "".join(out)


def mouth(p: Face) -> str:
    a = math.radians(brand.SMILE_HALF)
    half = brand.SMILE_R * math.sin(a) * p.mw
    y0 = brand.SMILE_CY + brand.SMILE_R * math.cos(a)
    x0, x1 = brand.FACE_X - half, brand.FACE_X + half
    sag = (brand.SMILE_CY + brand.SMILE_R - y0) * p.curve
    if p.mouth == "smile":
        return ('<path d="M%s %sQ%s %s %s %s" fill="none" stroke="#FFFFFF" stroke-width="%s" stroke-linecap="round"/>'
                % (f(x0), f(y0 - sag * 0.15), f(brand.FACE_X), f(y0 + sag * 1.85), f(x1), f(y0 - sag * 0.15), brand.SMILE_W))
    if p.mouth == "open":
        depth = 50 + 110 * p.open
        top = y0 - 8
        return ('<path d="M%s %sQ%s %s %s %sZ" fill="#FFFFFF" stroke="#FFFFFF" stroke-width="30" stroke-linejoin="round"/>'
                % (f(x0 + 40), f(top), f(brand.FACE_X), f(top + 2 * depth), f(x1 - 40), f(top)))
    return '<circle cx="%s" cy="%s" r="%s" fill="none" stroke="#FFFFFF" stroke-width="34"/>' % (
        f(brand.FACE_X), f(y0 + 20), f(p.o))


def network(p: Face) -> str:
    line = mix(WHITE, DIM_LINE, p.dim)
    out = ['<path d="%s" fill="none" stroke="%s" stroke-width="%s"/>' % (brand.connectors(), line, brand.LINE)]
    glow = dict(p.glow)
    if p.comet is not None:
        pos = p.comet % TOUR_LENGTH
        start = 0.0
        tail = 230.0
        for name, node in TOUR:
            route = ROUTES[name]
            a, b = pos - tail - start, pos - start
            d = route.sub(a, b)
            if d:
                out.append('<path d="%s" fill="none" stroke="#FFFFFF" stroke-width="%s" stroke-linecap="round"/>'
                           % (d, brand.LINE + 6))
            # A node flashes as the comet arrives at it.
            arrive = start + route.length
            k = 1 - abs(pos - arrive) / 160
            if k > 0:
                glow[node] = max(glow.get(node, 0.0), k)
            start += route.length
    for name in ("n1", "n2", "n3", "n4", "n5", "n6"):
        x, y = brand.NODES[name]
        out.append(rrect(x, y, brand.NODE, brand.NODE, brand.NODE_R, mix(RED, WHITE, glow.get(name, 0.0))))
    fx, fy = brand.NODES["foot"]
    out.append(rrect(fx, fy, brand.NODE, brand.NODE, brand.NODE_R, WHITE))
    return "".join(out)


def badge(p: Face) -> str:
    if not p.badge or p.bs <= 0.01:
        return ""
    bx, by = BADGE[0], BADGE[1] + p.bdy
    r = BADGE_R * p.bs
    fill = RED if p.badge in ("bang", "rec") else WHITE
    ink = WHITE if fill == RED else BLACK
    out = ['<circle cx="%s" cy="%s" r="%s" fill="#000000"/>' % (f(bx), f(by), f(r + 34 * p.bs)),
           '<circle cx="%s" cy="%s" r="%s" fill="%s"/>' % (f(bx), f(by), f(r), fill)]
    s = p.bs
    w = 40 * s
    if p.badge == "check":
        route = Route([(bx - 78 * s, by + 4 * s), (bx - 24 * s, by + 58 * s), (bx + 82 * s, by - 56 * s)])
        d = route.sub(0, route.length * p.bt)
        if d:
            out.append('<path d="%s" fill="none" stroke="%s" stroke-width="%s" stroke-linecap="round" stroke-linejoin="round"/>'
                       % (d, ink, f(w)))
    elif p.badge == "bang":
        out.append('<path d="M%s %sL%s %s" stroke="%s" stroke-width="%s" stroke-linecap="round"/>'
                   % (f(bx), f(by - 82 * s), f(bx), f(by + 22 * s), ink, f(w)))
        out.append('<circle cx="%s" cy="%s" r="%s" fill="%s"/>' % (f(bx), f(by + 80 * s), f(24 * s), ink))
    elif p.badge == "ask":
        out.append('<path d="M%s %sA62 62 0 1 1 %s %sQ%s %s %s %s" fill="none" stroke="%s" stroke-width="%s" '
                   'stroke-linecap="round"/>'
                   % (f(bx - 60 * s), f(by - 40 * s), f(bx + 22 * s), f(by + 14 * s), f(bx), f(by + 24 * s),
                      f(bx), f(by + 40 * s), ink, f(36 * s)))
        out.append('<circle cx="%s" cy="%s" r="%s" fill="%s"/>' % (f(bx), f(by + 96 * s), f(22 * s), ink))
    elif p.badge == "rec":
        out.append('<circle cx="%s" cy="%s" r="%s" fill="none" stroke="#FFFFFF" stroke-width="%s"/>'
                   % (f(bx), f(by), f(r - 36 * s), f(22 * s)))
    return "".join(out)


def sleepy(p: Face) -> str:
    if p.z is None:
        return ""
    out = []
    for i in range(2):
        t = (p.z + i * 0.5) % 1.0
        x, y = 1030 + 110 * t, 240 - 260 * t
        s = 0.6 + 0.6 * t
        alpha = min(1.0, 4 * (1 - t), 4 * t)
        if alpha <= 0.05:
            continue
        d = 48 * s
        out.append('<path d="M%s %sH%sL%s %sH%s" fill="none" stroke="%s" stroke-width="%s" stroke-linecap="round" '
                   'stroke-linejoin="round"/>' % (f(x - d), f(y - d), f(x + d), f(x - d), f(y + d), f(x + d),
                                                  mix(BLACK, WHITE, alpha), f(24 * s)))
    return "".join(out)


def svg(p: Face, px: int) -> bytes:
    pad = brand.BORDER + brand.RING_W / 2
    cx, cy = CENTRE
    t = "translate(%s %s) translate(%s %s) scale(%s) translate(%s %s)" % (f(p.tx), f(p.ty), f(cx), f(cy), f(p.scale), f(-cx), f(-cy))
    body = ('<path d="%s" fill="#000000" stroke="#000000" stroke-width="%s" stroke-linejoin="round"/>'
            '<path d="%s" fill="none" stroke="%s" stroke-width="%s" stroke-linejoin="round"/>'
            % (brand.bubble(), f(2 * pad), brand.bubble(), RED, brand.RING_W))
    x, y, w, h = VIEW
    doc = ('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="%s %s %s %s">'
           '<g transform="%s">%s%s%s%s%s%s</g></svg>'
           % (px, px, f(x), f(y), f(w), f(h), t, body, network(p), eyes(p), mouth(p), badge(p), sleepy(p)))
    return doc.encode()


def render(p: Face, px: int) -> np.ndarray:
    surface = skia.Surface(px, px)
    canvas = surface.getCanvas()
    canvas.clear(skia.ColorBLACK)
    data = svg(p, px)                      # MemoryStream does not copy: keep the bytes alive
    stream = skia.MemoryStream(data)
    dom = skia.SVGDOM.MakeFromStream(stream)
    dom.setContainerSize(skia.Size(px, px))
    dom.render(canvas)
    bgra = surface.makeImageSnapshot().toarray()
    return bgra[..., [2, 1, 0]].astype(np.float32)


# ------------------------------------------------------------- timelines ----

def ease(t: float) -> float:
    t = min(max(t, 0.0), 1.0)
    return t * t * (3 - 2 * t)


def ease_out(t: float) -> float:
    t = min(max(t, 0.0), 1.0)
    return 1 - (1 - t) ** 3


def spring(t: float, overshoot: float = 0.18) -> float:
    """0 -> 1 with one overshoot, settled at t = 1."""
    t = min(max(t, 0.0), 1.0)
    return 1 - math.cos(t * math.pi * 1.5) * (1 - t) ** 2 * (1 + overshoot * 2) if t < 1 else 1.0


def lerp(a: float, b: float, t: float) -> float:
    return a + (b - a) * t


def seg(i: int, a: int, b: int) -> float:
    """Progress of frame i through frames a..b."""
    return min(max((i - a) / max(1, b - a), 0.0), 1.0)


NEUTRAL = Face()
SLEEPING = Face(eye="line", curve=0.4, mw=0.8)
HAPPY = Face(eye="happy", curve=1.25)


def frames(n: int, fn) -> list[Face]:
    return [fn(i) for i in range(n)]


def t_wake(i: int) -> Face:
    k = seg(i, 6, 16)
    if i < 6:
        return replace(SLEEPING, z=i / 12)
    return Face(esy=lerp(0.2, 1.0, spring(k, 0.25)), curve=lerp(0.4, 1.0, ease(k)),
                ty=-45 * math.sin(math.pi * seg(i, 6, 20)), mw=lerp(0.8, 1.0, ease(k)))


def t_idle(i: int) -> Face:
    blink = {90: 0.55, 91: 0.14, 92: 0.14, 93: 0.55}
    gaze = 18 * (ease(seg(i, 30, 38)) - ease(seg(i, 60, 68)))
    return Face(esy=blink.get(i, 1.0), ex=gaze)


def t_sleep(i: int) -> Face:
    k = seg(i, 0, 10)
    if k < 1:
        return Face(esy=lerp(1.0, 0.14, ease(k)), curve=lerp(1.0, 0.4, ease(k)), mw=lerp(1, 0.8, ease(k)), ty=8 * ease(k))
    return replace(SLEEPING, ty=8, z=seg(i, 10, 18) * 0.5)


def t_unlock(i: int, n: int = 16) -> Face:
    p = i / (n - 1)
    lit = {name: min(1.0, max(0.0, p * 6 - k)) for k, name in enumerate(NODE_ORDER)}
    return Face(esx=1 + 0.08 * p, esy=1 + 0.16 * p, curve=1 + 0.3 * p, ty=-22 * p, glow=lit)


def t_happy(i: int) -> Face:
    k = seg(i, 0, 14)
    flash = max(0.0, 1 - seg(i, 2, 14))
    return replace(HAPPY, scale=1 + 0.1 * math.sin(math.pi * k) * (1 - k * 0.3), ty=-40 * math.sin(math.pi * seg(i, 0, 12)),
                   glow={n: flash for n in NODE_ORDER})


def t_listen_in(i: int) -> Face:
    k = ease(seg(i, 0, 6))
    return Face(esx=1 + 0.12 * k, esy=1 + 0.12 * k, mouth="o", o=lerp(20, 42, k))


def voice(t: float) -> float:
    """A speech-like envelope, 0..1, period 1.2 s."""
    return max(0.0, math.sin(t * math.pi * 2 / 0.6)) * (0.6 + 0.4 * math.sin(t * math.pi * 2 / 1.2 + 0.7))


def t_listen(i: int) -> Face:
    v = voice(i / FPS)
    lit = {n: v * (1 if k < 2 + round(v * 4) else 0) for k, n in enumerate(["n6", "n1", "n2", "n4", "n5", "n3"])}
    return Face(esx=1.12, esy=1.12, mouth="o", o=36 + 26 * v, glow=lit)


def t_think_in(i: int) -> Face:
    k = ease(seg(i, 0, 8))
    return Face(ex=34 * k, ey=-36 * k, curve=lerp(1, 0.15, k), mw=lerp(1, 0.55, k))


def t_think(i: int) -> Face:
    t = i / FPS
    lit = {}
    for k, name in enumerate(NODE_ORDER):
        phase = (t / 1.8 - k / 6) % 1.0
        lit[name] = max(0.0, 1 - phase * 6) if phase < 1 / 6 else 0.0
    wobble = 6 * math.sin(t * math.pi * 2 / 1.8)
    return Face(ex=34 + wobble, ey=-36, curve=0.15, mw=0.55, glow=lit)


def t_search_in(i: int) -> Face:
    return Face(dim=ease(seg(i, 0, 8)))


def t_search(i: int) -> Face:
    t = i / 48
    return Face(dim=1.0, ex=40 * math.sin(2 * math.pi * t), comet=TOUR_LENGTH * t)


def t_work_in(i: int) -> Face:
    k = ease(seg(i, 0, 8))
    return Face(dim=k, esy=lerp(1, 0.85, k), curve=lerp(1, 0.8, k))


def t_work(i: int) -> Face:
    return Face(dim=1.0, esy=0.85, curve=0.8, comet=TOUR_LENGTH * i / 45)


def t_done(i: int) -> Face:
    restore = 1 - ease(seg(i, 0, 8))
    flash = math.sin(math.pi * seg(i, 4, 18))
    happy = i >= 6
    base = HAPPY if happy else Face(esy=0.85, curve=0.8)
    bounce = math.sin(math.pi * seg(i, 6, 18))
    return replace(base, dim=restore, glow={n: flash for n in NODE_ORDER}, scale=1 + 0.08 * bounce, ty=-30 * bounce,
                   badge="check", bs=spring(seg(i, 10, 22), 0.2) if i >= 10 else 0.0, bt=ease(seg(i, 14, 26)))


def t_ask_in(i: int) -> Face:
    k = ease(seg(i, 0, 8))
    return Face(esx=1 + 0.12 * k, esy=1 + 0.12 * k, mouth="o", o=lerp(20, 26, k), badge="ask",
                bs=spring(seg(i, 2, 12), 0.2))


def t_ask(i: int) -> Face:
    t = i / FPS
    return Face(esx=1.12, esy=1.12, mouth="o", o=26, badge="ask", bs=1.0, bdy=-22 * math.sin(2 * math.pi * t / 1.6),
                ex=8 * math.sin(2 * math.pi * t / 1.6 + 1))


def t_error(i: int) -> Face:
    shake = 60 * math.sin(i * 2.1) * max(0.0, 1 - i / 14)
    return Face(eye="x" if i >= 2 else "sq", curve=-0.7 if i >= 2 else 1.0, mw=0.7 if i >= 2 else 1.0, tx=shake,
                badge="bang", bs=spring(seg(i, 8, 20), 0.2) if i >= 8 else 0.0)


def t_speak(i: int) -> Face:
    return Face(mouth="open", open=voice(i / FPS), curve=1.0)


def t_rec_in(i: int) -> Face:
    return Face(ey=-6 * ease(seg(i, 0, 8)), badge="rec", bs=spring(seg(i, 0, 12), 0.2))


def t_rec(i: int) -> Face:
    t = i / FPS
    return Face(ey=-6, badge="rec", bs=0.94 + 0.06 * math.cos(2 * math.pi * t / 1.6))


# (state, part, frame count, timeline, key frames)
STATES = [
    ("wake", "in", 24, t_wake, False),
    ("idle", "loop", 120, t_idle, False),
    ("sleep", "in", 24, t_sleep, False),
    ("unlock", "p", 16, t_unlock, True),
    ("happy", "in", 22, t_happy, False),
    ("listen", "in", 8, t_listen_in, False),
    ("listen", "loop", 36, t_listen, False),
    ("think", "in", 10, t_think_in, False),
    ("think", "loop", 54, t_think, False),
    ("search", "in", 10, t_search_in, False),
    ("search", "loop", 48, t_search, False),
    ("work", "in", 10, t_work_in, False),
    ("work", "loop", 45, t_work, False),
    ("done", "in", 30, t_done, False),
    ("ask", "in", 14, t_ask_in, False),
    ("ask", "loop", 48, t_ask, False),
    ("error", "in", 24, t_error, False),
    ("speak", "loop", 36, t_speak, False),
    ("rec", "in", 12, t_rec_in, False),
    ("rec", "loop", 48, t_rec, False),
]


# --------------------------------------------------------------- encoder ----

def rgb565(rgb: np.ndarray) -> np.ndarray:
    r, g, b = (rgb[..., i].astype(np.uint16) for i in range(3))
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def palette_for(images: list[np.ndarray]) -> np.ndarray:
    flat = np.concatenate([im.reshape(-1, 3) for im in images]).astype(np.uint8)
    flat = flat[flat.max(axis=1) >= 12]
    if len(flat) == 0:
        return np.zeros((1, 3), np.uint8)
    side = int(math.ceil(math.sqrt(len(flat))))
    canvas = np.zeros((side * side, 3), np.uint8)
    canvas[: len(flat)] = flat
    quant = Image.fromarray(canvas.reshape(side, side, 3)).quantize(colors=255, method=Image.Quantize.MEDIANCUT,
                                                                      dither=Image.Dither.NONE)
    pal = np.array(quant.getpalette()[: 255 * 3], np.uint8).reshape(-1, 3)
    return np.vstack([np.zeros((1, 3), np.uint8), pal])


def index(image: np.ndarray, palette: np.ndarray) -> np.ndarray:
    px = image.reshape(-1, 3).astype(np.int32)
    pal = palette.astype(np.int32)
    out = np.empty(len(px), np.uint8)
    for s in range(0, len(px), 2048):
        out[s:s + 2048] = ((px[s:s + 2048, None, :] - pal[None, :, :]) ** 2).sum(axis=2).argmin(axis=1)
    out[px.max(axis=1) < 12] = 0
    return out.reshape(image.shape[:2])


def codes(indices: np.ndarray, skip: np.ndarray) -> bytes:
    flat, skp = indices.reshape(-1).tolist(), skip.reshape(-1).tolist()
    out, i, n = bytearray(), 0, len(flat)
    while i < n:
        if skp[i]:
            j = i
            while j < n and skp[j] and j - i < 64:
                j += 1
            out.append(0xBF + (j - i))
            i = j
            continue
        j = i
        while j < n and not skp[j] and flat[j] == flat[i] and j - i < 64:
            j += 1
        if j - i >= 3:
            out += bytes((0x7F + (j - i), flat[i]))
            i = j
            continue
        start = i
        while i < n and not skp[i] and i - start < 128:
            if i + 2 < n and not skp[i + 1] and not skp[i + 2] and flat[i] == flat[i + 1] == flat[i + 2]:
                break
            i += 1
        out.append(i - start - 1)
        out += bytes(flat[start:i])
    return bytes(out)


@dataclass
class Encoded:
    name: str
    blob: bytes
    frames: int
    size: int


def encode(name: str, images: list[np.ndarray], keyframes: bool) -> tuple[Encoded, list[np.ndarray]]:
    size = images[0].shape[0]
    palette = palette_for(images)
    canvas = np.zeros((size, size), np.uint8)
    records, shown = [], []
    for k, image in enumerate(images):
        idx = index(image, palette)
        if keyframes:
            canvas = np.zeros((size, size), np.uint8)
        changed = idx != canvas
        if changed.any():
            ys, xs = np.nonzero(changed)
            x0, x1, y0, y1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
            body = struct.pack("<HHHH", x0, y0, x1 - x0, y1 - y0) + codes(idx[y0:y1, x0:x1], ~changed[y0:y1, x0:x1])
            records.append(struct.pack("<HBB", round(k * 1000 / FPS), 1, 1) + body)
        else:
            records.append(struct.pack("<HBB", round(k * 1000 / FPS), 1, 0))
        canvas = idx
        shown.append(palette[canvas])
    duration = round(len(images) * 1000 / FPS)
    header = struct.pack("<4sHHHHHHI", b"ANIM", size, size, len(records), duration, len(palette), 1 if keyframes else 0,
                         max(len(r) for r in records))
    pal565 = np.zeros(256, np.uint16)
    pal565[: len(palette)] = rgb565(palette)
    pos = len(header) + 512 + 4 * (len(records) + 1)
    offsets = []
    for r in records:
        offsets.append(pos)
        pos += len(r)
    offsets.append(pos)
    blob = header + pal565.astype("<u2").tobytes() + struct.pack(f"<{len(offsets)}I", *offsets) + b"".join(records)
    return Encoded(name, blob, len(records), size), shown


def write_pack(encoded: list[Encoded], out: Path) -> int:
    head = struct.pack("<4sHH", b"ANBP", 1, len(encoded))
    pos = (len(head) + 24 * len(encoded) + 3) & ~3
    entries, body = b"", b""
    for e in encoded:
        body += b"\0" * (-(pos + len(body)) % 4)
        entries += struct.pack("<16sII", e.name.encode()[:16], pos + len(body), len(e.blob))
        body += e.blob
    data = head + entries
    data += b"\0" * (pos - len(data)) + body
    if len(data) > PARTITION_BYTES:
        raise SystemExit(f"pack is {len(data)} bytes; the partition holds {PARTITION_BYTES}")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    return len(data)


# -------------------------------------------------------------- previews ----
# The island as the firmware draws it: a black pill with a grey hairline, the
# sprite on the left, title and detail on the right. Text uses the same faces
# as the firmware fonts (Archivo, Noto Sans CJK SC).

CJK = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
CJK_BOLD = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
ISLAND_TEXT = {
    "listen": ("正在听", "松开 A 发送"),
    "think": ("思考中", "正在组织回答"),
    "search": ("检索中", "查找会议资料"),
    "work": ("会议助手处理中", "可以熄屏，完成后通知"),
    "done": ("整理好了", "3 项待办 · 第 2 项缺负责人"),
    "ask": ("需要你的回复", "下周二 15:00 是否方便？"),
    "error": ("没有完成", "网络中断，已保存在卡上"),
    "speak": ("正在回答", "按 B 打断"),
    "rec": ("录音中", "12:40 · 标记 2"),
    "happy": ("陈：稍后单聊", "贴卡收到"),
}


def text_font(size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
    return ImageFont.truetype(CJK_BOLD if bold else CJK, size, index=2)


def island_frame(sprite: np.ndarray, state: str, expand: float, title: str, detail: str) -> np.ndarray:
    """One 320 x 172 frame: home-like backdrop with the island at the top centre."""
    img = Image.new("RGB", (320, 172), (0, 0, 0))
    d = ImageDraw.Draw(img)
    for x, y, w, h in ((8, 38, 112, 126), (126, 38, 90, 61), (222, 38, 90, 61), (126, 103, 90, 61), (222, 103, 90, 61)):
        d.rounded_rectangle((x, y, x + w - 1, y + h - 1), 12, fill=(0x1A, 0x1C, 0x1F))
    d.text((22, 9), "14:32", font=text_font(13, True), fill=(255, 255, 255))
    d.text((272, 9), "82%", font=text_font(12), fill=(0xA1, 0xA5, 0xAA))
    small = sprite.shape[0] <= 28
    w = round(lerp(116, 300, expand))
    h = round(lerp(32, 62, expand))
    x0 = (320 - w) // 2
    y0 = 4
    d.rounded_rectangle((x0, y0, x0 + w - 1, y0 + h - 1), h // 2, fill=(0, 0, 0), outline=(0x29, 0x2C, 0x30))
    spr = Image.fromarray(sprite.astype(np.uint8))
    s = sprite.shape[0]
    img.paste(spr, (x0 + (8 if small else 10), y0 + (h - s) // 2))
    tx = x0 + s + (12 if small else 16)
    if expand > 0.6:
        d.text((tx, y0 + 12), title, font=text_font(15, True), fill=(255, 255, 255))
        d.text((tx, y0 + 34), detail, font=text_font(12), fill=(0xA1, 0xA5, 0xAA))
    else:
        d.text((tx, y0 + 7), title if len(title) <= 4 else title[:4], font=text_font(13, True), fill=(255, 255, 255))
    return np.asarray(img)


def write_video(frames: list[np.ndarray], path: Path, upscale: int = 3) -> None:
    h, w = frames[0].shape[:2]
    proc = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{w}x{h}",
                             "-r", str(FPS), "-i", "-", "-vf", f"scale={w * upscale}:{h * upscale}:flags=neighbor",
                             "-pix_fmt", "yuv420p", "-c:v", "libx264", "-crf", "18", "-preset", "slow",
                             "-movflags", "+faststart", str(path)], stdin=subprocess.PIPE)
    for frame in frames:
        proc.stdin.write(np.ascontiguousarray(frame.astype(np.uint8)).tobytes())
    proc.stdin.close()
    proc.wait()


def state_sequence(shown: dict, size: str, state: str) -> list[np.ndarray]:
    """What the firmware plays for one state: in, then the loop twice (or a hold on the last frame)."""
    seq = list(shown.get(f"{size}_{state}_in", []))
    loop = shown.get(f"{size}_{state}_loop")
    if loop:
        seq += loop * max(1, round(3 * FPS / len(loop)))
    else:
        seq += [seq[-1]] * FPS * 2
    return seq


def previews(shown: dict, out: Path) -> list[dict]:
    out.mkdir(parents=True, exist_ok=True)
    meta = []
    for state, (title, detail) in ISLAND_TEXT.items():
        md = state_sequence(shown, "md", state)
        sm = state_sequence(shown, "sm", state)
        frames_out = []
        # Expand from the compact pill, play, then settle back to compact.
        n_open, n_close = 9, 9
        for i in range(n_open):
            frames_out.append(island_frame(sm[0], state, spring(i / (n_open - 1), 0.08), title, detail))
        for frame in md:
            frames_out.append(island_frame(frame, state, 1.0, title, detail))
        for i in range(n_close):
            frames_out.append(island_frame(sm[-1], state, 1 - ease(i / (n_close - 1)), title, detail))
        for frame in sm[-FPS:]:
            frames_out.append(island_frame(frame, state, 0.0, title, detail))
        write_video(frames_out, out / f"island-{state}.mp4")
        Image.fromarray(frames_out[n_open + len(md) - 1]).resize((960, 516), Image.Resampling.NEAREST).save(
            out / f"island-{state}.png")
        # The lock-screen size on its own, 4x.
        lg = state_sequence(shown, "lg", state)
        write_video(lg, out / f"smiley-{state}.mp4", upscale=4)
        meta.append({"key": state, "title": title, "detail": detail, "terminal": f"lg_{state}_loop" not in shown})
    for state in ("wake", "idle", "sleep"):
        write_video(state_sequence(shown, "lg", state), out / f"smiley-{state}.mp4", upscale=4)
    unlock = shown["lg_unlock_p"]
    write_video(unlock + [unlock[-1]] * 6 + shown["lg_happy_in"] + [shown["lg_happy_in"][-1]] * 20,
                out / "smiley-unlock.mp4", upscale=4)
    return meta


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, default=ROOT / "build" / "uianim.bin")
    parser.add_argument("--preview", type=Path, default=None)
    args = parser.parse_args()
    encoded, shown = [], {}
    for size, px in SIZES.items():
        for state, part, n, fn, keyframes in STATES:
            name = f"{size}_{state}_{part}"
            images = [render(face, px) for face in frames(n, fn)]
            enc, frames_shown = encode(name, images, keyframes)
            encoded.append(enc)
            shown[name] = frames_shown
    total = write_pack(encoded, args.out)
    print(f"uianim: {len(encoded)} animations, {total} bytes ({total / PARTITION_BYTES:.0%} of the partition)")
    for size in SIZES:
        part = sum(len(e.blob) for e in encoded if e.name.startswith(size))
        print(f"  {size}: {part / 1024:.0f} KB")
    if args.preview:
        meta = previews(shown, args.preview)
        stats = {"animations": [{"name": e.name, "frames": e.frames, "bytes": len(e.blob)} for e in encoded],
                 "states": meta, "pack_bytes": total}
        (args.preview / "uianim.json").write_text(json.dumps(stats, ensure_ascii=False, indent=1))


if __name__ == "__main__":
    main()
