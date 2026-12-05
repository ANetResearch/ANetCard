#!/usr/bin/env python3
"""Status animations of the ANet smiley: seamless loops in two sets.

Source: one clip per state, generated with Seedance 2.5 from a still of the
smiley in that state (gpt-image-2 edit of assets/brand/anet-smiley-dark.png,
style kept). A segment of the clip becomes a loop by cross-fading its tail
into its head.

  clear   480 x 480, 24 fps, H.264          (web and large screens)
  pixel   64 x 64 in logo red, dark red, white and black, 12 fps, shown at 6x;
          also a sprite sheet PNG per state for the firmware

Usage: tools/make_status.py --clips DIR --stills DIR --out DIR
"""
from __future__ import annotations

import argparse
import json
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image

STATES = [
    ("happy", "Happy", "开心"),
    ("searching", "Searching", "检索中"),
    ("waiting", "Waiting", "等待中"),
    ("confused", "Confused", "疑惑"),
    ("listening", "Listening", "聆听"),
    ("thinking", "Thinking", "思考中"),
    ("speaking", "Speaking", "说话"),
    ("success", "Done", "完成"),
    ("error", "Error", "出错"),
    ("sleeping", "Sleeping", "休眠"),
]
SEGMENT_S = 3.5
CROSSFADE = 12          # frames at 24 fps
PIXEL = 64
PIXEL_FPS = 12
WHITE, RED, DARK_RED = (255, 255, 255), (0xE9, 0x30, 0x24), (0x7A, 0x1A, 0x14)


def frames_of(path: Path, size: int = 720) -> list[np.ndarray]:
    """Centre square of the clip, first SEGMENT_S seconds, 24 fps, RGB at `size`."""
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-vf",
                          f"trim=0:{SEGMENT_S},setpts=PTS-STARTPTS,fps=24,crop=720:720:120:120,scale={size}:{size}",
                          "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], check=True, capture_output=True).stdout
    return list(np.frombuffer(raw, np.uint8).reshape(-1, size, size, 3).astype(np.float32))


def loop(frames: list[np.ndarray], k: int = CROSSFADE) -> list[np.ndarray]:
    """frames[k:] with its last k frames blended into frames[:k]: the end flows into the start."""
    seq = [f.copy() for f in frames[k:]]
    n = len(frames)
    for j in range(k):
        a = (j + 1) / (k + 1)
        seq[len(seq) - k + j] = frames[n - k + j] * (1 - a) + frames[j] * a
    return seq


def pixelate(frame: np.ndarray) -> np.ndarray:
    """Area downscale to PIXEL x PIXEL, then brand colours by rule, no dithering: neutral pixels become white or
    black (thin white lines stay lines instead of greying), reddish pixels logo red or a dark red edge tone."""
    small = np.asarray(Image.fromarray(frame.astype(np.uint8)).resize((PIXEL, PIXEL), Image.Resampling.BOX),
                       np.float32)
    r, g, b = small[..., 0], small[..., 1], small[..., 2]
    neutral = (r - np.minimum(g, b)) < 45
    lum = 0.3 * r + 0.59 * g + 0.11 * b
    out = np.zeros_like(small, np.uint8)
    out[neutral & (lum > 58)] = WHITE
    out[~neutral & (r > 150)] = RED
    out[~neutral & (r > 70) & (r <= 150)] = DARK_RED
    return out


def encode(frames: list[np.ndarray], fps: int, out: Path, upscale: int = 1) -> None:
    h, w = frames[0].shape[:2]
    vf = f"scale={w * upscale}:{h * upscale}:flags=neighbor" if upscale > 1 else "null"
    proc = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{w}x{h}",
                             "-r", str(fps), "-i", "-", "-vf", vf, "-pix_fmt", "yuv420p", "-c:v", "libx264",
                             "-crf", "18", "-preset", "slow", "-movflags", "+faststart", str(out)],
                            stdin=subprocess.PIPE)
    for f in frames:
        proc.stdin.write(np.clip(f, 0, 255).astype(np.uint8).tobytes())
    proc.stdin.close()
    proc.wait()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--clips", type=Path, required=True, help="v_<state>.mp4 files")
    parser.add_argument("--stills", type=Path, required=True, help="<state>.png stills")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    for sub in ("clear", "pixel", "still"):
        (args.out / sub).mkdir(parents=True, exist_ok=True)
    index = []
    for key, name, zh in STATES:
        clip = args.clips / f"v_{key}.mp4"
        if not clip.exists():
            print("skip", key)
            continue
        seq = loop(frames_of(clip))
        encode([np.asarray(Image.fromarray(f.astype(np.uint8)).resize((480, 480), Image.Resampling.LANCZOS))
                for f in seq], 24, args.out / "clear" / f"{key}.mp4")
        pixel = [pixelate(f) for f in seq[::24 // PIXEL_FPS]]
        encode(pixel, PIXEL_FPS, args.out / "pixel" / f"{key}.mp4", upscale=6)
        sheet = Image.new("RGB", (PIXEL * len(pixel), PIXEL))
        for i, f in enumerate(pixel):
            sheet.paste(Image.fromarray(f), (i * PIXEL, 0))
        sheet.save(args.out / "pixel" / f"{key}-sheet.png")
        Image.fromarray(pixel[0]).resize((PIXEL * 6, PIXEL * 6), Image.Resampling.NEAREST).save(
            args.out / "pixel" / f"{key}.png")
        Image.open(args.stills / f"{key}.png").convert("RGB").crop((152, 152, 872, 872)).resize(
            (480, 480), Image.Resampling.LANCZOS).save(args.out / "still" / f"{key}.png")
        index.append({"key": key, "name": name, "zh": zh, "frames": len(seq), "pixel_frames": len(pixel),
                      "seconds": round(len(seq) / 24, 2)})
        print(f"{key:10s} loop {len(seq)} frames ({len(seq) / 24:.1f} s), pixel {len(pixel)} frames")
    (args.out / "status.json").write_text(json.dumps(index, indent=2, ensure_ascii=False))


if __name__ == "__main__":
    main()
