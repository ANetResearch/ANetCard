#!/usr/bin/env python3
"""Draws the globe of "Tidings" as a small map: gen_earth.py ne_110m_land.geojson ne_110m_glaciated_areas.geojson -> src/angler/earth.inc
Source of the outlines: Natural Earth, 1:110m physical vectors, public domain (naturalearthdata.com). Two bits a place: sea, green, dry, ice."""
import json, pathlib, sys
from PIL import Image, ImageDraw
W, H, K = 192, 96, 6
def paint(f):
    im = Image.new("L", (W * K, H * K)); d = ImageDraw.Draw(im)
    for e in json.load(open(f))["features"]:
        g = e["geometry"]; polys = g["coordinates"] if g["type"] == "MultiPolygon" else [g["coordinates"]]
        for p in polys:
            for i, ring in enumerate(p): d.polygon([((x + 180) / 360 * W * K, (90 - y) / 180 * H * K) for x, y in ring], fill=0 if i else 255)
    return im.resize((W, H), Image.BOX)
land, ice = paint(sys.argv[1]), paint(sys.argv[2])
# where it hardly rains: south, north, west, east
dry = [(16, 31, -16, 34), (13, 31, 36, 58), (26, 38, 48, 70), (37, 45, 53, 75), (37, 46, 76, 113), (22, 29, 68, 74), (-31, -19, 115, 143), (-29, -17, 12, 22), (-27, -16, -72, -68), (24, 38, -117, -104), (-50, -38, -71, -66), (2, 11, 42, 51)]
v = []
for y in range(H):
    for x in range(W):
        la, lo = 90 - (y + .5) * 180 / H, (x + .5) * 360 / W - 180
        l = land.getpixel((x, y)) > 105
        v.append(0 if not l else 3 if ice.getpixel((x, y)) > 90 or la < -62 or la > 79 else 2 if any(((la - (a + b) / 2) / ((b - a) / 2 + 2)) ** 4 + ((lo - (c + d) / 2) / ((d - c) / 2 + 3)) ** 4 < 0.75 + ((x * 7 + y * 13) % 5) * 0.1 for a, b, c, d in dry) else 1)
b = [sum(v[i + k] << 2 * k for k in range(4)) for i in range(0, len(v), 4)]
(pathlib.Path(__file__).resolve().parent.parent / "src" / "angler" / "earth.inc").write_text("// Written by tools/gen_earth.py from Natural Earth (public domain). Two bits a place, from the north-west: 0 sea, 1 green, 2 dry, 3 ice.\n"
    f"constexpr int kEarthW = {W}, kEarthH = {H};\nconstexpr uint8_t kEarth[] = {{\n" + "\n".join(",".join(map(str, b[i:i + 48])) + "," for i in range(0, len(b), 48)) + "\n};\n")
