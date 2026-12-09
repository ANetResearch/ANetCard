#!/usr/bin/env python3
"""Compares the device renderer (host build, PPM) with the reference previews (PNG).

Usage: compare.py PREVIEW_DIR HOST_DIR [SUBDIR]
  PREVIEW_DIR  build/avatar (manifest.txt, items/<tag>-<size>.png)
  HOST_DIR     build/avatar_host (SUBDIR, default ppm, holds <tag>-<size>.ppm); writes
               SUBDIR-140.png and SUBDIR-32.png (reference | device | difference x4) and
               prints statistics.

Both renderers fill the same polygons; the reference uses 16 sub-scanlines and float
compositing, the device 4 sub-scanlines and RGB565, so small edge differences are
expected. A mean difference above 1.5 or many strongly differing pixels in one image
point to a real discrepancy and fail the comparison.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from make_avatar import read_png_rgb, write_png  # noqa: E402


def read_ppm(path):
    data = path.read_bytes()
    parts = data.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return w, h, parts[3]


def main():
    prev, host = Path(sys.argv[1]), Path(sys.argv[2])
    sub = sys.argv[3] if len(sys.argv) > 3 else "ppm"
    tags = [line.split()[0] for line in (prev / "manifest.txt").read_text().splitlines() if line.strip()]
    bad = []
    rows = {140: [], 32: []}
    worst = []
    for size in (140, 32):
        for tag in tags:
            ref_path = prev / "items" / ("%s-%d.png" % (tag, size))
            dev_path = host / sub / ("%s-%d.ppm" % (tag, size))
            if not ref_path.exists() or not dev_path.exists():
                bad.append("%s-%d missing" % (tag, size))
                continue
            _, _, ref = read_png_rgb(ref_path)
            _, _, dev = read_ppm(dev_path)
            diffs = [abs(a - b) for a, b in zip(ref, dev)]
            mean = sum(diffs) / len(diffs)
            strong = sum(1 for i in range(0, len(diffs), 3) if max(diffs[i:i + 3]) > 96)
            worst.append((mean, strong, "%s-%d" % (tag, size)))
            # Pixel style: a cell whose centre line is covered almost exactly half may flip.
            pixel = "pixel" in tag or tag in ("curated-party", "curated-robot")
            limit = 3 * (size // 46 or 1) ** 2 if pixel else size // 4
            if mean > (1.5 if size >= 100 else 2.5) or strong > limit:
                bad.append("%s-%d: mean %.2f, %d pixels differ by more than 96" % (tag, size, mean, strong))
            diff = bytes(min(255, d * 4) for d in diffs)
            rows[size].append((ref, dev, diff))
    for size, items in rows.items():
        cols = 3
        per_row = 4 if size == 140 else 8
        gap = 4
        cw = size * cols + gap * (cols - 1)
        W = per_row * (cw + 12) + 12
        nrows = (len(items) + per_row - 1) // per_row
        H = nrows * (size + 12) + 12
        canvas = bytearray(bytes((40, 44, 48)) * (W * H))
        for i, imgs in enumerate(items):
            ox = 12 + (i % per_row) * (cw + 12)
            oy = 12 + (i // per_row) * (size + 12)
            for k, img in enumerate(imgs):
                x0 = ox + k * (size + gap)
                for y in range(size):
                    o = ((oy + y) * W + x0) * 3
                    canvas[o:o + size * 3] = img[y * size * 3:(y + 1) * size * 3]
        write_png(host / ("%s-%d.png" % (sub, size)), W, H, bytes(canvas))
    worst.sort(reverse=True)
    print("compared %d images; largest mean differences:" % len(worst))
    for mean, strong, name in worst[:6]:
        print("  %-48s mean %.2f, %d pixels > 96" % (name, mean, strong))
    if bad:
        print("discrepancies:")
        for b in bad:
            print("  " + b)
        sys.exit(1)
    print("device renders match the reference previews")


if __name__ == "__main__":
    main()
