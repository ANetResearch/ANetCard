#!/usr/bin/env python3
"""Build the boot-animation pack for the "bootanim" flash partition.

Every animation opens on a held black frame (LEAD_IN_MS), is built from the
brand artwork (assets/brand) on black and ends on the end frame at full
resolution. Fast full-screen motion is authored pixelated (2x2 blocks,
160x86): the panel link moves a full frame in about 29 ms, so speed comes
from sending only what changed.

Colours: the clip animations use three colours and nothing between them:
black, white and signal red (TRI). White appears only on the marks (the lit
pixels of the end frame, widened by MASK_GROW pixels); anything lit elsewhere
is red. The end frame itself is the three-colour version of the brand end
frame (tri_end_frame). Fade, the one programmatic animation, brightens that
end frame from black and therefore passes through darker levels of the same
two colours.

Frame encoding (see firmware/main/bootanim.h):
  * a frame is one or more rectangles on the block grid; the encoder chooses
    them per 16-pixel band with a cost model of the panel link, so separate
    moving regions do not pay for the black between them;
  * inside a rectangle, palette indices are run-length coded and unchanged
    blocks are skipped; changes too small to see are held back (deadband), so
    video noise does not turn into panel traffic;
  * each frame carries its presentation time. The encoder simulates the
    device and drops source frames it could not show in time, so playback
    keeps the authored speed: high frame rate where motion is local, about
    30 fps while the whole screen moves;
  * the first frame paints the whole screen, so playback never shows what
    the panel held before;
  * the palette belongs to the animation: three entries for the clip
    animations, the brightness levels of the end frame for Fade; index 0 is
    always black.

Usage:
  tools/make_bootanim.py --clips DIR [--out build/bootanim.bin] [--preview DIR] [--stats FILE]

DIR holds the generated clips listed in ANIMATIONS (see docs/boot-animation.rst).
"""
from __future__ import annotations

import argparse
import functools
import json
import math
import struct
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent / "brand"))
import anet_card  # noqa: E402
import gen_assets as assets  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
W, H = assets.WIDTH, assets.HEIGHT
BLOCK = 2                      # pixel block size during motion
SW, SH = W // BLOCK, H // BLOCK
VIDEO_FPS = 48
UI_FPS = 60
RED = np.array(assets.SIGNAL_RED, np.float32)
PARTITION_BYTES = 0x3B0000     # firmware/partitions.csv, layout 0.4
LEAD_IN_MS = 320               # every animation opens on black for this long
GEOM = assets.lockup_geometry()
MARK_CENTRE = (W / 2, H / 2)   # where video sources are centred on the screen

# Panel cost model, measured on the board (docs/benchmark.rst): one window
# costs 1.77 ms of setup plus 0.502 us per pixel; decode adds a little.
WINDOW_MS = 1.77
PIXEL_MS = 0.000502
DECODE_PIXEL_MS = 0.00002
FRAME_MS = 0.35
BAND = 16


# --------------------------------------------------------------- helpers ----

def video(path: Path, start: float, end: float, scale: float, centre: tuple[float, float],
          reverse: bool = False, speed: float = 1.0) -> list[np.ndarray]:
    """Frames at SW x SH and VIDEO_FPS. `scale` maps source pixels to screen
    pixels; the source point `centre` lands on the centre of the mark."""
    cw, ch = W / scale, H / scale
    x0 = centre[0] - MARK_CENTRE[0] / scale
    y0 = centre[1] - MARK_CENTRE[1] / scale
    pad = int(max(0, -x0, -y0, x0 + cw - 1280, y0 + ch - 720)) + 2
    filters = [f"trim=start={start}:end={end}", "setpts=PTS-STARTPTS"]
    if reverse:
        filters.append("reverse")
    if speed != 1.0:
        filters.append(f"setpts=PTS/{speed}")
    filters += [f"pad={1280 + 2 * pad}:{720 + 2 * pad}:{pad}:{pad}:black",
                f"crop={round(cw)}:{round(ch)}:{round(x0 + pad)}:{round(y0 + pad)}",
                f"scale={SW}:{SH}:flags=area",
                f"minterpolate=fps={VIDEO_FPS}:mi_mode=mci:mc_mode=aobmc:me_mode=bidir:vsbmc=1"]
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-vf", ",".join(filters), "-f", "rawvideo",
                          "-pix_fmt", "rgb24", "-"], check=True, capture_output=True).stdout
    frames = np.frombuffer(raw, np.uint8).reshape(-1, SH, SW, 3).astype(np.float32)
    return list(frames)


def down(image: Image.Image | np.ndarray, block: int = BLOCK) -> np.ndarray:
    a = np.asarray(image, np.float32)
    return a.reshape(H // block, block, W // block, block, 3).mean(axis=(1, 3))


def ease(t: float) -> float:
    t = min(1.0, max(0.0, t))
    return 0.5 - 0.5 * math.cos(math.pi * t)


def ease_out(t: float) -> float:
    t = min(1.0, max(0.0, t))
    return 1 - (1 - t) ** 3


def back_out(t: float) -> float:
    t = min(1.0, max(0.0, t))
    c = 1.9
    return 1 + (c + 1) * (t - 1) ** 3 + c * (t - 1) ** 2


SMILEY_HEIGHT = 112        # the mark alone, centred, clear of the rounded corners
AGENT_WIDTH = 272


def logo(kind: str, size: float = 1.0) -> tuple[Image.Image, int, int]:
    """The exact brand artwork, centred on the screen: 'smiley' or 'agent'."""
    if kind == "smiley":
        image = Image.open(assets.BRAND / "anet-smiley-dark.png").convert("RGBA")
        h = max(2, round(SMILEY_HEIGHT * size))
        image = image.resize((max(1, round(image.width * h / image.height)), h), Image.Resampling.LANCZOS)
    else:
        image = Image.open(assets.BRAND / "agent-network-logo.png").convert("RGBA")
        w = max(2, round(AGENT_WIDTH * size))
        image = image.resize((w, max(1, round(image.height * w / image.width))), Image.Resampling.LANCZOS)
    return image, round((W - image.width) / 2), round((H - image.height) / 2)


def lit_mask(image: Image.Image, x: int, y: int) -> np.ndarray:
    """Coverage of the artwork's coloured strokes (a dark face does not count)."""
    rgba = np.asarray(image, np.float32)
    lit = rgba[..., :3].max(axis=2) * rgba[..., 3] / 255.0
    layer = Image.new("L", (W, H), 0)
    layer.paste(Image.fromarray(lit.astype(np.uint8)), (x, y))
    return np.asarray(layer, np.float32) / 255.0


def halo(image: Image.Image, x: int, y: int, strength: float, radius: int = 10) -> np.ndarray:
    """Red glow around the lit strokes of the artwork."""
    layer = Image.fromarray((lit_mask(image, x, y) * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(radius))
    return np.asarray(layer, np.float32)[..., None] / 255.0 * min(1.0, strength) * RED


def logo_frame(kind: str, opacity: float = 1.0, size: float = 1.0, glow: float = 0.0,
               sweep: float | None = None) -> np.ndarray:
    """Full-resolution frame: the artwork at an opacity and size, with optional glow and light sweep."""
    image, x, y = logo(kind, size)
    canvas = Image.new("RGB", (W, H), assets.BLACK)
    layer = image.copy()
    layer.putalpha(image.split()[3].point(lambda a: round(a * min(1.0, max(0.0, opacity)))))
    canvas.paste(layer, (x, y), layer)
    out = np.asarray(canvas, np.float32)
    if glow > 0:
        # The glow sits behind the artwork: its dark face stays black.
        cover = Image.new("L", (W, H), 0)
        cover.paste(image.split()[3], (x, y))
        outside = 1.0 - np.asarray(cover, np.float32)[..., None] / 255.0
        out = np.maximum(out, halo(image, x, y, glow) * outside)
    if sweep is not None:
        # A narrow diagonal band of light across the lit strokes.
        cx = x - 30 + sweep * (image.width + 60)
        yy, xx = np.mgrid[0:H, 0:W]
        band = np.clip(1 - np.abs((xx - cx) + (yy - y) * 0.35) / 9, 0, 1)
        out = out + (band * lit_mask(image, x, y))[..., None] * 255
    return np.clip(out, 0, 255)


@dataclass
class Timeline:
    """Frames with presentation times (ms) and pixel scale. A frame is RGB
    (h x w x 3, float) or, with a fixed palette, palette indices (h x w, uint8)."""
    frames: list[tuple[np.ndarray, int, float, int]] = field(default_factory=list)
    t: float = 0.0
    palette: np.ndarray | None = None      # fixed palette; None: median cut over the RGB frames

    def add(self, src: np.ndarray, scale: int = BLOCK, fps: float = UI_FPS, deadband: int = 20) -> None:
        """deadband: colour changes smaller than this (RGB distance) are held
        back on block frames; fades need a small value to stay smooth."""
        self.frames.append((src if src.ndim == 2 else np.clip(src, 0, 255), scale, self.t, deadband))
        self.t += 1000.0 / fps

    def add_video(self, frames: list[np.ndarray], fade_in: int = 14) -> None:
        for i, f in enumerate(frames):
            self.add(f * ease(i / fade_in) if fade_in else f, fps=VIDEO_FPS)

    def hold(self, image: Image.Image | np.ndarray, ms: float) -> None:
        a = np.asarray(image)
        self.frames.append((a if a.ndim == 2 else a.astype(np.float32), 1, self.t, 0))
        self.t += ms

    def lead_in(self, ms: float = LEAD_IN_MS) -> None:
        """Black for `ms`: one frame (index 0 is black in every palette)."""
        self.frames.append((np.zeros((H // 4, W // 4), np.uint8), 4, self.t, 0))
        self.t += ms


def resolve(tl: Timeline, final: np.ndarray, hold_ms: float = 600) -> None:
    """Pixel focus onto the exact final frame: 4x -> 2x -> full resolution."""
    for _ in range(2):
        tl.add(down(final, 4), scale=4)
    for _ in range(2):
        tl.add(down(final, 2), scale=2)
    tl.hold(Image.fromarray(final.astype(np.uint8)), hold_ms)


def flash(tl: Timeline, n: int = 6) -> None:
    """A white point at the centre that blooms and fades over the last frame."""
    yy, xx = np.mgrid[0:SH, 0:SW]
    d = np.hypot(xx - SW / 2, (yy - SH / 2) * 1.1)
    base = tl.frames[-1][0]
    for i in range(n):
        t = (i + 1) / n
        r = 2 + 60 * ease_out(t)
        a = np.clip(1 - d / r, 0, 1) ** 2 * (1 - t) * 1.6
        tl.add(base * (1 - 0.6 * t) + a[..., None] * 255, fps=VIDEO_FPS)


# ------------------------------------------------------------ animations ----

def fade_in(kind: str, pixel: bool = False) -> Timeline:
    """The artwork emerges from black: opacity, a slight settle in size and a
    breath of red light that has gone by the last frame. With `pixel`, it
    resolves from 4x4 blocks to full resolution as it brightens."""
    tl = Timeline()
    tl.add(np.zeros((SH, SW, 3), np.float32), fps=6)            # ~170 ms of black
    n = 96                                                         # 1.6 s at 60 fps
    for i in range(n):
        t = i / (n - 1)
        frame = logo_frame(kind, opacity=ease(t / 0.8), size=0.94 + 0.06 * ease_out(t),
                           glow=0.75 * math.sin(math.pi * min(1.0, t / 0.95)))
        if pixel and t < 0.45:
            tl.add(down(frame, 4), scale=4, deadband=4)
        elif pixel and t < 0.75:
            tl.add(down(frame, 2), scale=2, deadband=4)
        else:
            tl.add(frame, scale=1)
    tl.hold(Image.fromarray(logo_frame(kind).astype(np.uint8)), 600)
    return tl


def anim_smiley(_clips: Path) -> Timeline:
    return fade_in("smiley")


def anim_agent(_clips: Path) -> Timeline:
    return fade_in("agent")


def anim_smiley_pixel(_clips: Path) -> Timeline:
    return fade_in("smiley", pixel=True)


def anim_warp(clips: Path) -> Timeline:
    """Generated red light field, white flash, the mark scales in and settles."""
    tl = Timeline()
    frames = video(clips / "warp.mp4", 0.2, 2.6, scale=0.25, centre=(640, 360))
    tl.add_video(frames, fade_in=10)
    flash(tl)
    residue = tl.frames[-1][0]
    n = 16
    for i in range(n):
        t = (i + 1) / n
        mark = down(logo_frame("smiley", size=max(0.05, back_out(t)), glow=1.0))
        tl.add(np.maximum(residue * (1 - t), mark), fps=VIDEO_FPS)
    for i in range(18):
        tl.add(down(logo_frame("smiley", glow=1.0 - ease(i / 17))))
    resolve(tl, logo_frame("smiley"))
    return tl


def anim_neon(_clips: Path) -> Timeline:
    """Procedural: the Agent Network sign powers on with flicker, then a light sweep."""
    tl = Timeline()
    flicker = [0, 0, 0.3, 0, 0, 0.7, 0.2, 0, 1, 0.4, 1, 1, 0.6, 1, 1, 1, 1, 1]
    for i, on in enumerate(flicker):
        level = on * (0.4 + 0.6 * i / (len(flicker) - 1))
        for _ in range(2):
            tl.add(down(logo_frame("agent", opacity=level, glow=0.9 * level)))
    for i in range(24):
        tl.add(down(logo_frame("agent", glow=0.9, sweep=i / 23)))
    for i in range(16):
        tl.add(down(logo_frame("agent", glow=0.9 * (1 - ease(i / 15)))))
    resolve(tl, logo_frame("agent"))
    return tl


# ---------------------------------------------------------- three colours ----
# The clip animations use three colours and nothing between them. Hard thresholds and no dithering: dithering
# would bring back the noise this rule removes, so a fade inside a clip becomes a threshold reveal. White is
# kept to the white strokes of the end frame (the wordmark's "ANet", the smiley's links, eyes, mouth and lower
# node) widened by MASK_GROW pixels, and never leaves the end frame's lit pixels widened the same way.
TRI = np.array([assets.BLACK, assets.WHITE, assets.SIGNAL_RED], np.uint8)
TRI_WHITE, TRI_RED = 1, 2      # palette indices; 0 is black
LIT_ON = 120                   # brightest channel at which a dark block on or next to the marks lights
LIT_ON_FAR = 165               # the same away from the marks, where the clips hold mostly glow
LIT_HYST = 24                  # a lit block stays lit down to LIT_ON - LIT_HYST: no flicker at the threshold
NEAR = 1.5                     # blocks within this distance of the end frame's lit blocks count as on the marks
WHITE_RATIO = 0.55             # lowest / brightest channel from which a lit colour counts as white
WHITE_HYST = 0.1               # a block keeps its colour within this margin of WHITE_RATIO
MASK_GROW = 2                  # pixels by which the white region extends beyond the end frame's white strokes
SPECK_MIN = 3                  # lit groups smaller than this (blocks) away from the marks are dropped as noise
# Share of a block that the end frame's white and red strokes must cover to light it, per block size. The
# smiley's white links are about 1.5 pixels wide and end 1.2 pixels short of the nodes: a lower share for
# white keeps them continuous, while the red outline and nodes keep their weight.
COVER = {1: (0.35, 0.5), 2: (0.3, 0.3), 4: (0.2, 0.2)}
SETTLE_MS = 300                # after the lead-in, scattered specks are held back for this long:
SETTLE_MIN = 12                # lit groups smaller than this (blocks) are dropped, tapering to SPECK_MIN
START_MIN = 80                 # the first frame after the lead-in shows at least this many lit blocks
FLARE = 2.0                    # a clip that brightens this much just before its end has its flare cut
CROSSFADE = 10                 # frames from the clip into the end frame


def end_frame() -> np.ndarray:
    """The brand end frame as tools/brand/anet_card.py draws it (anti-aliased)."""
    return np.asarray(anet_card.screen_lockup(), np.float32)


def _strokes(rgb: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """White and red strokes of artwork on black: a pixel is lit at half the brightness of its colour; it is
    white when its channels are close to each other, red otherwise."""
    v = rgb.max(axis=2)
    whitish = rgb.min(axis=2) >= WHITE_RATIO * v
    lit = v >= np.where(whitish, 255.0, RED.max()) * 0.5
    return lit & whitish, lit & ~whitish


def _reduce(mask: np.ndarray, size: tuple[int, int]) -> np.ndarray:
    """Area share of `mask` in every pixel of an image of `size`."""
    return np.asarray(Image.fromarray(mask.astype(np.float32)).resize(size, Image.Resampling.BOX), np.float32)


@functools.lru_cache(maxsize=None)
def mark_coverage() -> tuple[np.ndarray, np.ndarray]:
    """Share of every screen pixel covered by the white and by the red strokes of the end frame.

    The marks are placed as anet_card.screen_lockup() places them, but each is split into white and red at
    its drawing resolution (the smiley's 1024-pixel source, the wordmark's 8x supersampled polygons) and only
    then reduced to screen pixels, so an edge pixel is decided by area, not by an anti-aliased colour."""
    mark = anet_card.smiley(80)
    words = anet_card.render_wordmark(22)
    gap = 24
    top = (H - (mark.height + gap + words.height)) // 2
    rgba = np.asarray(Image.open(assets.BRAND / "anet-smiley-dark.png").convert("RGBA"), np.float32)
    smiley = _strokes(rgba[..., :3] * rgba[..., 3:] / 255.0)
    # The wordmark's polygons at the supersampled size of anet_card.render_wordmark, without anti-aliasing;
    # the first part ("ANet") is light, the second ("Card") red.
    first, rest, width = anet_card.wordmark_parts("dark")
    ss = 8
    k = 22 * ss / 100.0
    size = (int(width * k) + 2 * ss, 22 * ss + 2 * ss)
    wordmark = []
    for polys in (first, rest):
        layer = Image.new("L", size, 0)
        draw = ImageDraw.Draw(layer)
        for poly in polys:
            draw.polygon([(px * k + ss, py * k + ss) for px, py in poly], fill=255)
        wordmark.append(np.asarray(layer) > 0)
    cover = [np.zeros((H, W), np.float32), np.zeros((H, W), np.float32)]
    for parts, image, (x, y) in ((smiley, mark, ((W - mark.width) // 2, top)),
                                 (wordmark, words, ((W - words.width) // 2, top + mark.height + gap))):
        for c, part in zip(cover, parts):
            c[y:y + image.height, x:x + image.width] += _reduce(part, image.size)
    white, red = (np.clip(c, 0, 1) for c in cover)
    # Same layout as the brand end frame: redrawn from the coverage, it must match it closely.
    redrawn = white[..., None] * 255 + red[..., None] * RED
    assert np.abs(redrawn - end_frame()).mean() < 1.5, "mark_coverage() no longer matches screen_lockup()"
    return white, red


def _grow(mask: np.ndarray) -> np.ndarray:
    return np.asarray(Image.fromarray(mask.astype(np.uint8) * 255).filter(ImageFilter.MaxFilter(2 * MASK_GROW + 1))) > 0


@functools.lru_cache(maxsize=None)
def white_mask(scale: int = 1) -> np.ndarray:
    """Where white may appear, on the block grid of `scale`: the end frame's white strokes widened by
    MASK_GROW pixels, within its lit (not near-black) pixels widened the same way; a block counts when any of
    its pixels does."""
    allowed = _grow(mark_coverage()[0] > 0.05) & _grow(end_frame().max(axis=2) >= 24)
    return allowed.reshape(H // scale, scale, W // scale, scale).any(axis=(1, 3))


@functools.lru_cache(maxsize=None)
def mark_distance(scale: int = BLOCK) -> np.ndarray:
    """Distance, in blocks, from every block to the nearest lit block of the end frame at `scale`."""
    marks = np.argwhere(tri_end_frame(scale) > 0).astype(np.float32)
    grid = np.indices((H // scale, W // scale)).reshape(2, -1).T.astype(np.float32)
    dist = np.empty(len(grid), np.float32)
    for i in range(0, len(grid), 2048):
        d = grid[i:i + 2048, None, :] - marks[None, :, :]
        dist[i:i + 2048] = np.sqrt((d * d).sum(axis=2).min(axis=1))
    return dist.reshape(H // scale, W // scale)


@functools.lru_cache(maxsize=None)
def tri_end_frame(scale: int = 1) -> np.ndarray:
    """The end frame in the three colours (palette indices) on the block grid of `scale`: a block lights when
    the white or the red strokes cover their share COVER[scale] of it, in the colour that reaches further
    past its share. White stays inside the white mask."""
    white, red = (c.reshape(H // scale, scale, W // scale, scale).mean(axis=(1, 3)) for c in mark_coverage())
    white, red = white / COVER[scale][0], red / COVER[scale][1]
    lit = np.maximum(white, red) >= 1
    idx = np.where(lit, np.where((white >= red) & white_mask(scale), TRI_WHITE, TRI_RED), 0).astype(np.uint8)
    idx.flags.writeable = False
    return idx


def neighbours(lit: np.ndarray) -> np.ndarray:
    """Number of lit blocks among the eight neighbours of every block."""
    h, w = lit.shape
    p = np.pad(lit.astype(np.uint8), 1)
    return sum(p[1 + dy:1 + dy + h, 1 + dx:1 + dx + w] for dy in (-1, 0, 1) for dx in (-1, 0, 1) if dy or dx)


def group_sizes(lit: np.ndarray) -> np.ndarray:
    """Size of the 8-connected group of lit blocks that every block belongs to (0 where dark)."""
    h, w = lit.shape
    none = h * w
    label = np.where(lit, np.arange(h * w).reshape(h, w), none)
    while True:
        p = np.pad(label, 1, constant_values=none)
        low = np.minimum.reduce([p[1 + dy:1 + dy + h, 1 + dx:1 + dx + w] for dy in (-1, 0, 1) for dx in (-1, 0, 1)])
        low = np.append(low.ravel(), none)[low]          # pointer jump: a label is a block of the same group
        low = np.where(lit, low, none)
        if np.array_equal(low, label):
            break
        label = low
    sizes = np.bincount(label.ravel(), minlength=none + 1)
    return np.where(lit, sizes[label], 0)


def settle(idx: np.ndarray, min_group: int) -> np.ndarray:
    """Drops lit groups smaller than `min_group` blocks."""
    if min_group <= 1:
        return idx
    return np.where(group_sizes(idx > 0) >= min_group, idx, 0).astype(np.uint8)


class TriColour:
    """Video frames to the three colours on the block grid of `scale`, frame after frame.

    A block is lit when its brightest channel reaches LIT_ON on or next to the marks and LIT_ON_FAR elsewhere
    (LIT_HYST less if it was lit in the previous frame), so that glow away from the marks does not become a
    solid red area. It is white when it lies in the white mask and its channels are close (WHITE_RATIO, with
    WHITE_HYST of hysteresis); every other lit block is red. Lit groups smaller than SPECK_MIN blocks are
    dropped where the end frame is dark: they read as noise."""

    def __init__(self, scale: int = BLOCK):
        self.mask = white_mask(scale)
        self.final_lit = tri_end_frame(scale) > 0
        self.on = np.where(mark_distance(scale) <= NEAR, LIT_ON, LIT_ON_FAR).astype(np.float32)
        self.prev: np.ndarray | None = None

    def __call__(self, src: np.ndarray) -> np.ndarray:
        v = src.max(axis=2)
        ratio = src.min(axis=2) / np.maximum(v, 1.0)
        lit = v >= self.on
        whitish = ratio >= WHITE_RATIO
        if self.prev is not None:
            lit |= (self.prev > 0) & (v >= self.on - LIT_HYST)
            whitish |= (self.prev == TRI_WHITE) & (ratio >= WHITE_RATIO - WHITE_HYST)
            whitish &= ~((self.prev == TRI_RED) & (ratio < WHITE_RATIO + WHITE_HYST))
        idx = np.where(lit, np.where(whitish & self.mask, TRI_WHITE, TRI_RED), 0).astype(np.uint8)
        self.prev = idx
        speck = lit & ~self.final_lit & (neighbours(lit) < SPECK_MIN - 1)
        speck[speck] = group_sizes(lit)[speck] < SPECK_MIN
        return np.where(speck, 0, idx).astype(np.uint8)


def resolve_tri(tl: Timeline, hold_ms: float = 600) -> None:
    """Pixel focus onto the three-colour end frame: 4x -> 2x -> full resolution."""
    for scale in (4, 4, 2, 2):
        tl.add(tri_end_frame(scale), scale=scale)
    tl.hold(tri_end_frame(1), hold_ms)


# Round 2: generated with Seedance 2.5 from the exact end frame (the ANet smiley above the ANet Card wordmark,
# tools/brand/anet_card.py) as the first frame, each dissolving in its own way; played in reverse, every one
# starts on black and assembles into the brand. The source frame is 1280 x 720 with the 4x end frame centred,
# so a quarter scale maps it onto the screen pixel for pixel. Rendered in three colours (TriColour).
ROUND2 = [
    ("Pixels", "b01_pixels.mp4", "Red pixels burst in from the edges and settle into the marks."),
    ("Streams", "b02_streams.mp4", "Red light streams spiral in from the centre and wind into the marks."),
    ("Scanlines", "b03_scanlines.mp4", "Red scanlines slide in from both sides and lock into the marks."),
    ("Network", "b04_network.mp4", "A constellation of red nodes and links contracts into the marks."),
    ("Dust", "b05_dust.mp4", "Red dust drifts in from the right and condenses into the marks."),
    ("Glitch", "b06_glitch.mp4", "Red block noise and offset bands resolve into the marks."),
    ("Vortex", "b07_vortex.mp4", "A red point flashes and unwinds as a vortex into the marks."),
    ("Shards", "b08_shards.mp4", "Red shards rush in from behind the viewer and assemble the marks."),
    ("Liquid", "b09_liquid.mp4", "Red liquid metal rises from below and sets into the marks."),
    ("Tiles", "b10_grid.mp4", "A diagonal wave of red tiles reveals the marks."),
]


def assemble(clip: Path) -> Timeline:
    """A reversed dissolve in three colours, pixelated while it moves, that ends on the end frame.

    After the black lead-in the clip starts on its first coherent frame (START_MIN lit blocks in groups of
    SETTLE_MIN or more), not on the first scattered specks; for SETTLE_MS from there, smaller groups are held
    back, tapering to SPECK_MIN. A flare just before the end (FLARE) is cut. Over the last CROSSFADE frames
    the clip blends into the end frame while whatever lies off the marks contracts onto them."""
    frames = video(clip, 0.0, 5.1, scale=0.25, centre=(640, 360), reverse=True, speed=1.3)
    # The source opens with the marks held still; keep only the start of that stillness.
    last = len(frames) - 1
    while last > 12 and np.abs(frames[last - 1] - frames[-1]).mean() < 1.2:
        last -= 1
    # A dissolve that begins with a burst of light ends, reversed, on that burst; in three colours it would be
    # a red mass. Cut it where the clip starts to brighten and contract into the end frame from there.
    level = np.array([f.mean() for f in frames])
    w0 = max(0, last - VIDEO_FPS)
    peak = w0 + int(np.argmax(level[w0:last]))
    low = w0 + int(np.argmin(level[w0:peak])) if peak > w0 else peak
    if level[peak] > FLARE * level[low]:
        frames = frames[:low + 1]
    else:
        frames = frames[:min(len(frames), last + 6)]
    n = CROSSFADE
    target = TRI[tri_end_frame(BLOCK)].astype(np.float32)
    distance = mark_distance(BLOCK)
    quantise = TriColour(BLOCK)
    seq = [quantise(f) for f in frames[:-n]]
    reach = None
    for i, f in enumerate(frames[-n:]):
        t = ease((i + 1) / n)
        idx = quantise(f * (1 - t) + target * t)
        if reach is None:
            reach = float(distance[idx > 0].max(initial=0.0))
        seq.append(np.where(distance > reach * (1 - t), 0, idx).astype(np.uint8))
    start = next((i for i, idx in enumerate(seq) if (settle(idx, SETTLE_MIN) > 0).sum() >= START_MIN), 0)
    tl = Timeline(palette=TRI)
    tl.lead_in()
    steps = round(SETTLE_MS * VIDEO_FPS / 1000)
    for i, idx in enumerate(seq[start:]):
        if i < steps:
            idx = settle(idx, round(SETTLE_MIN - (SETTLE_MIN - SPECK_MIN) * i / steps))
        tl.add(idx, fps=VIDEO_FPS)
    resolve_tri(tl)
    return tl


FADE_MS = 1400


def fade() -> Timeline:
    """Programmatic: after the lead-in the end frame brightens from black on an eased curve, then holds.
    Every frame is the three-colour end frame at one brightness; the palette holds each level of white and
    red once (as RGB565), so the fade passes through darker levels of the two colours only."""
    final = tri_end_frame(1)
    tl = Timeline()
    tl.lead_in()
    palette = [(0, 0, 0)]
    index = {0: 0}

    def entry(rgb: tuple[int, int, int]) -> int:
        key = int(rgb565(np.array(rgb, np.uint8)))
        if key not in index:
            index[key] = len(palette)
            palette.append(rgb)
        return index[key]

    n = round(FADE_MS * UI_FPS / 1000)
    for i in range(1, n + 1):
        level = ease(i / n)
        lut = np.array([0, entry((round(255 * level),) * 3),
                        entry(tuple(round(c * level) for c in assets.SIGNAL_RED))], np.uint8)
        if i < n:
            tl.add(lut[final], scale=1)
        else:
            tl.hold(lut[final], 600)
    tl.palette = np.array(palette, np.uint8)
    return tl


# Fade first: the one programmatic animation, no source clip.
ANIMATIONS = ([("Fade", [], lambda _clips: fade())]
              + [(name, [clip], (lambda c: (lambda clips: assemble(clips / c)))(clip)) for name, clip, _ in ROUND2])
DESCRIPTIONS = {"Fade": "The end frame fades in smoothly from black.", **{name: text for name, _, text in ROUND2}}


# --------------------------------------------------------------- encoder ----

def build_palette(tl: Timeline) -> np.ndarray:
    """255 colours plus black at index 0 (median cut over the RGB frames of the animation)."""
    rgb = [src for src, *_ in tl.frames if src.ndim == 3]
    samples = []
    for src in rgb:
        flat = src.reshape(-1, 3)
        samples.append(flat[:: max(1, len(flat) // 3000)])
    samples += [rgb[-1].reshape(-1, 3)] * 4               # the final lockup must be exact
    samples = np.concatenate(samples).astype(np.uint8)
    samples = samples[samples.max(axis=1) >= 20]
    side = int(math.ceil(math.sqrt(len(samples)))) or 1
    canvas = np.zeros((side * side, 3), np.uint8)
    canvas[: len(samples)] = samples
    quant = Image.fromarray(canvas.reshape(side, side, 3)).quantize(
        colors=255, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = np.array(quant.getpalette()[: 255 * 3], np.uint8).reshape(-1, 3)
    return np.vstack([np.zeros((1, 3), np.uint8), pal])


def make_lut(palette: np.ndarray) -> np.ndarray:
    """Nearest palette index for every RGB565 colour; near black maps to 0."""
    r = (np.arange(32) << 3) | 4
    g = (np.arange(64) << 2) | 2
    b = (np.arange(32) << 3) | 4
    grid = np.stack(np.meshgrid(r, g, b, indexing="ij"), axis=-1).reshape(-1, 3).astype(np.int32)
    pal = palette.astype(np.int32)
    lut = np.empty(len(grid), np.uint8)
    for start in range(0, len(grid), 4096):
        chunk = grid[start:start + 4096]
        lut[start:start + 4096] = ((chunk[:, None, :] - pal[None, :, :]) ** 2).sum(axis=2).argmin(axis=1)
    lut[grid.max(axis=1) < 24] = 0
    return lut.reshape(32, 64, 32)


def rgb565(rgb: np.ndarray) -> np.ndarray:
    r, g, b = (rgb[..., i].astype(np.uint16) for i in range(3))
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def encode_codes(indices: np.ndarray, skip: np.ndarray) -> bytes:
    flat = indices.reshape(-1).tolist()
    skip = skip.reshape(-1).tolist()
    out = bytearray()
    i, n = 0, len(flat)
    while i < n:
        if skip[i]:
            j = i
            while j < n and skip[j] and j - i < 64:
                j += 1
            out.append(0xBF + (j - i))
            i = j
            continue
        j = i
        while j < n and not skip[j] and flat[j] == flat[i] and j - i < 64:
            j += 1
        if j - i >= 3:
            out += bytes((0x7F + (j - i), flat[i]))
            i = j
            continue
        start = i
        while i < n and not skip[i] and i - start < 128:
            if i + 2 < n and not skip[i + 1] and not skip[i + 2] and flat[i] == flat[i + 1] == flat[i + 2]:
                break
            i += 1
        out.append(i - start - 1)
        out += bytes(flat[start:i])
    return bytes(out)


def choose_rects(changed: np.ndarray, scale: int) -> list[tuple[int, int, int, int]]:
    """Group 16-pixel bands into windows that minimise modelled panel time."""
    band = max(1, BAND // scale)
    spans = []
    for y in range(0, changed.shape[0], band):
        part = changed[y:y + band]
        cols = np.nonzero(part.any(axis=0))[0]
        rows = np.nonzero(part.any(axis=1))[0]
        spans.append(None if len(cols) == 0 else (cols[0], cols[-1] + 1, y + rows[0], y + rows[-1] + 1))
    n = len(spans)

    def group(i: int, j: int):
        live = [s for s in spans[i:j] if s]
        if not live:
            return 0.0, None
        x0, x1 = min(s[0] for s in live), max(s[1] for s in live)
        y0, y1 = min(s[2] for s in live), max(s[3] for s in live)
        return (WINDOW_MS + PIXEL_MS * (x1 - x0) * (y1 - y0) * scale * scale,
                (int(x0), int(y0), int(x1 - x0), int(y1 - y0)))

    best = [0.0] + [math.inf] * n
    cut = [0] * (n + 1)
    for j in range(1, n + 1):
        for i in range(j):
            cost = best[i] + group(i, j)[0]
            if cost < best[j]:
                best[j], cut[j] = cost, i
    rects = []
    j = n
    while j > 0:
        rect = group(cut[j], j)[1]
        if rect:
            rects.append(rect)
        j = cut[j]
    return rects[::-1]


@dataclass
class Encoded:
    name: str
    blob: bytes
    frames: int
    duration_ms: int
    frame_ms: list[float]
    late: int
    dropped: int
    motion_fps: float = 0.0


def encode(name: str, tl: Timeline) -> tuple[Encoded, list[np.ndarray]]:
    palette = tl.palette if tl.palette is not None else build_palette(tl)
    assert 0 < len(palette) <= 256 and not palette[0].any(), "index 0 must be black"
    lut = make_lut(palette) if any(src.ndim == 3 for src, *_ in tl.frames) else None
    pal = palette.astype(np.int32)
    screen = np.zeros((H, W), np.uint8)
    records: list[bytes] = []
    frame_ms: list[float] = []
    shown: list[tuple[float, np.ndarray]] = []
    busy_until = 0.0
    late = dropped = 0
    last = len(tl.frames) - 1
    for k, (src, scale, t, deadband) in enumerate(tl.frames):
        # Drop a frame the device could not start within half a period.
        period = (tl.frames[k + 1][2] - t) if k < last else 20.0
        if k < last and busy_until > t + period * 0.5:
            dropped += 1
            continue
        if src.ndim == 2:
            idx = src
        else:
            s8 = np.clip(src, 0, 255).astype(np.uint8)
            idx = lut[s8[..., 0] >> 3, s8[..., 1] >> 2, s8[..., 2] >> 3]
        assert idx.shape == (H // scale, W // scale) and int(idx.max()) < len(palette)
        target = np.repeat(np.repeat(idx, scale, axis=0), scale, axis=1)
        if k == last or scale == 1:
            changed = target != screen
        else:
            diff = ((pal[target] - pal[screen]) ** 2).sum(axis=2)
            changed = (diff > deadband * deadband) | ((target == 0) != (screen == 0))
        if not records:
            changed[:] = True          # the first frame paints the whole screen over what the panel held
        blocks = changed.reshape(H // scale, scale, W // scale, scale).any(axis=(1, 3))
        rects = choose_rects(blocks, scale)
        body = b""
        cost = FRAME_MS
        for x, y, w, h in rects:
            body += struct.pack("<HHHH", x, y, w, h)
            body += encode_codes(idx[y:y + h, x:x + w], ~blocks[y:y + h, x:x + w])
            cost += WINDOW_MS + (PIXEL_MS + DECODE_PIXEL_MS) * w * h * scale * scale
        update = np.repeat(np.repeat(blocks, scale, axis=0), scale, axis=1)
        screen[update] = target[update]
        records.append(struct.pack("<HBB", round(t), scale, len(rects)) + body)
        start = max(t, busy_until)
        if start > t + 4:
            late += 1
        busy_until = start + cost
        frame_ms.append(cost)
        shown.append((start, pal[screen].astype(np.uint8)))
    duration = round(tl.t)
    max_frame = max(len(r) for r in records)
    header = struct.pack("<4sHHHHHHI", b"ANIM", W, H, len(records), duration, len(palette), 0, max_frame)
    pal565 = np.zeros(256, np.uint16)
    pal565[: len(palette)] = rgb565(palette)
    offsets = []
    pos = len(header) + 512 + 4 * (len(records) + 1)
    for r in records:
        offsets.append(pos)
        pos += len(r)
    offsets.append(pos)
    blob = header + pal565.astype("<u2").tobytes() + struct.pack(f"<{len(offsets)}I", *offsets) + b"".join(records)
    # Preview at 60 fps; each frame stays until the next one is shown, as on the panel.
    previews = []
    j = 0
    for i in range(int(duration * 60 / 1000) + 1):
        now = i * 1000 / 60
        while j + 1 < len(shown) and shown[j + 1][0] <= now:
            j += 1
        previews.append(shown[j][1])
    # Frame rate while the animation moves: from the first frame after the black lead-in to the final hold.
    moving = shown[1:] if len(shown) > 2 and not shown[0][1].any() else shown
    motion_fps = (len(moving) - 1) * 1000.0 / max(1.0, moving[-1][0] - moving[0][0])
    return Encoded(name, blob, len(records), duration, frame_ms, late, dropped, motion_fps), previews


def write_pack(encoded: list[Encoded], out: Path) -> None:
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


def slug(name: str) -> str:
    return name.lower().replace(" ", "-")


def write_preview(previews: list[np.ndarray], path: Path, upscale: int) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    proc = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}",
                             "-r", "60", "-i", "-", "-vf", f"scale={W * upscale}:{H * upscale}:flags=neighbor",
                             "-pix_fmt", "yuv420p", "-c:v", "libx264", "-crf", "20", "-preset", "slow",
                             "-movflags", "+faststart", str(path)], stdin=subprocess.PIPE)
    for frame in previews:
        proc.stdin.write(frame.tobytes())
    proc.stdin.close()
    proc.wait()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--clips", type=Path, required=True)
    parser.add_argument("--out", type=Path, default=ROOT / "build" / "bootanim.bin")
    parser.add_argument("--preview", type=Path)
    parser.add_argument("--upscale", type=int, default=2)
    parser.add_argument("--only", nargs="*")
    parser.add_argument("--stats", type=Path, help="write per-animation statistics as JSON")
    args = parser.parse_args()
    encoded = []
    stats = []
    for name, clips, builder in ANIMATIONS:
        if args.only and name not in args.only:
            continue
        missing = [c for c in clips if not (args.clips / c).exists()]
        if missing:
            print(f"skip {name}: missing {', '.join(missing)}")
            continue
        enc, previews = encode(name, builder(args.clips))
        encoded.append(enc)
        ms = np.array(enc.frame_ms)
        print(f"{name:9s} frames={enc.frames:3d} dropped={enc.dropped:3d} late={enc.late:2d} "
              f"duration={enc.duration_ms / 1000:4.2f}s fps={enc.frames * 1000 / enc.duration_ms:5.1f} "
              f"bytes={len(enc.blob):7d} frame_ms mean={ms.mean():4.1f} p90={np.percentile(ms, 90):4.1f}",
              flush=True)
        stats.append({"index": len(encoded) - 1, "name": name, "sources": clips, "frames": enc.frames,
                      "description": DESCRIPTIONS.get(name, ""),
                      "dropped": enc.dropped, "duration_ms": enc.duration_ms, "bytes": len(enc.blob),
                      "motion_fps": round(enc.motion_fps, 1), "frame_ms_mean": round(float(ms.mean()), 1),
                      "frame_ms_p90": round(float(np.percentile(ms, 90)), 1)})
        if args.preview:
            write_preview(previews, args.preview / f"{slug(name)}.mp4", args.upscale)
            Image.fromarray(previews[int(len(previews) * 0.45)]).resize((W * args.upscale, H * args.upscale),
                                                                        Image.Resampling.NEAREST).save(
                args.preview / f"{slug(name)}.png")
    write_pack(encoded, args.out)
    if args.stats:
        args.stats.parent.mkdir(parents=True, exist_ok=True)
        args.stats.write_text(json.dumps({"pack_bytes": args.out.stat().st_size, "animations": stats}, indent=2))
    print(f"pack {args.out}: {args.out.stat().st_size} bytes, {len(encoded)} animations")


if __name__ == "__main__":
    main()
