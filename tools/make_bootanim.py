#!/usr/bin/env python3
"""Build the boot-animation pack for the "bootanim" flash partition.

Every animation is built from the exact brand artwork (assets/brand) on
black and ends on it at full resolution. Fast full-screen motion is authored
pixelated (2x2 blocks, 160x86): the panel link moves a full frame in about
29 ms, so speed comes from sending only what changed.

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
    30 fps while the whole screen moves.

Usage:
  tools/make_bootanim.py --clips DIR [--out build/bootanim.bin] [--preview DIR]

DIR holds the generated clips listed in ANIMATIONS (see docs/boot-animation.rst).
"""
from __future__ import annotations

import argparse
import json
import math
import struct
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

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
PARTITION_BYTES = 0xCE0000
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
    """Frames with presentation times (ms) and pixel scale."""
    frames: list[tuple[np.ndarray, int, float, int]] = field(default_factory=list)
    t: float = 0.0

    def add(self, src: np.ndarray, scale: int = BLOCK, fps: int = UI_FPS, deadband: int = 20) -> None:
        """deadband: colour changes smaller than this (RGB distance) are held
        back on block frames; fades need a small value to stay smooth."""
        self.frames.append((np.clip(src, 0, 255), scale, self.t, deadband))
        self.t += 1000.0 / fps

    def add_video(self, frames: list[np.ndarray], fade_in: int = 14) -> None:
        for i, f in enumerate(frames):
            self.add(f * ease(i / fade_in) if fade_in else f, fps=VIDEO_FPS)

    def hold(self, image: Image.Image, ms: float) -> None:
        self.frames.append((np.asarray(image, np.float32), 1, self.t, 0))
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


# Round 2: generated with Seedance 2.5 from the exact end frame (the ANet smiley above the ANet Card wordmark,
# tools/brand/anet_card.py) as the first frame, each dissolving in its own way; played in reverse, every one
# starts on black and assembles into the brand. The source frame is 1280 x 720 with the 4x end frame centred,
# so a quarter scale maps it onto the screen pixel for pixel.
ROUND2 = [
    ("Pixels", "b01_pixels.mp4", "Square red and white pixels burst in from the edges and settle into the marks."),
    ("Streams", "b02_streams.mp4", "Glowing light streams spiral in from the centre and wind into the marks."),
    ("Scanlines", "b03_scanlines.mp4", "Horizontal scanlines slide in from both sides and lock into place."),
    ("Network", "b04_network.mp4", "A constellation of red nodes and white links contracts into the marks."),
    ("Dust", "b05_dust.mp4", "Red and white dust drifts in from the right and condenses into the marks."),
    ("Glitch", "b06_glitch.mp4", "Block noise and channel split resolve into a clean frame."),
    ("Vortex", "b07_vortex.mp4", "A point of light flashes and unwinds as a vortex into the marks."),
    ("Shards", "b08_shards.mp4", "Light shards rush in from behind the viewer and assemble the marks."),
    ("Liquid", "b09_liquid.mp4", "Liquid red metal rises from below and sets into the marks."),
    ("Tiles", "b10_grid.mp4", "A diagonal wave of flipping tiles reveals the marks."),
]


def end_frame() -> np.ndarray:
    return np.asarray(anet_card.screen_lockup(), np.float32)


def assemble(clip: Path) -> Timeline:
    """A reversed dissolve that ends on the exact end frame, pixelated while it moves."""
    tl = Timeline()
    frames = video(clip, 0.0, 5.1, scale=0.25, centre=(640, 360), reverse=True, speed=1.3)
    # Start just before the first visible frame: no long black lead-in.
    first = next((i for i, f in enumerate(frames) if f.max() > 60 or f.mean() > 2.0), 0)
    frames = frames[max(0, first - 4):]
    # The source opens with the marks held still; keep only the start of that stillness.
    last = len(frames) - 1
    while last > 12 and np.abs(frames[last - 1] - frames[-1]).mean() < 1.2:
        last -= 1
    frames = frames[:min(len(frames), last + 6)]
    final = end_frame()
    n = 10
    tl.add_video(frames[:-n], fade_in=6)
    target = down(final)
    for i, f in enumerate(frames[-n:]):
        t = ease((i + 1) / n)
        tl.add(f * (1 - t) + target * t, fps=VIDEO_FPS)
    resolve(tl, final)
    return tl


ANIMATIONS = [(name, [clip], (lambda c: (lambda clips: assemble(clips / c)))(clip)) for name, clip, _ in ROUND2]
DESCRIPTIONS = {name: text for name, _, text in ROUND2}


# --------------------------------------------------------------- encoder ----

def build_palette(tl: Timeline) -> np.ndarray:
    """255 colours plus black at index 0 (median cut over the whole animation)."""
    samples = []
    for src, *_ in tl.frames:
        flat = src.reshape(-1, 3)
        samples.append(flat[:: max(1, len(flat) // 3000)])
    samples += [tl.frames[-1][0].reshape(-1, 3)] * 4      # the final lockup must be exact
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
    palette = build_palette(tl)
    lut = make_lut(palette)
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
        s8 = np.clip(src, 0, 255).astype(np.uint8)
        idx = lut[s8[..., 0] >> 3, s8[..., 1] >> 2, s8[..., 2] >> 3]
        target = np.repeat(np.repeat(idx, scale, axis=0), scale, axis=1)
        if k == last or scale == 1:
            changed = target != screen
        else:
            diff = ((pal[target] - pal[screen]) ** 2).sum(axis=2)
            changed = (diff > deadband * deadband) | ((target == 0) != (screen == 0))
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
    # Frame rate while the animation moves: everything before the final hold.
    motion_fps = (len(shown) - 1) * 1000.0 / max(1.0, shown[-1][0])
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
