#!/usr/bin/env python3
"""Packs the Chinese glyphs of the fonts to about 40 % of their size, without loss, and their table to a third.

    pack_fonts.py fonts.c fonts_packed.c          the fonts of the program (called by the build)
    pack_fonts.py readfont.bin readfont-s3.bin    a font pack for a data partition

A glyph is 4-bit alpha. Each pixel is coded with the probabilities that belong to its surroundings: whether the pixels to the left, above,
above right and above left are empty, partly covered or full (81 cases of 16 values, 12 bits). The coder is rANS with a state of 23 bits;
glyphs are coded one by one, so that each can be read alone. firmware/main/gfx.cc unpacks them.
"""
from __future__ import annotations

import re
import struct
import sys
from pathlib import Path

LOW, BITS = 1 << 15, 12
LEVEL = [0] + [1] * 14 + [2]


def pixels_of(data: bytes, width: int, height: int) -> list[tuple[int, int]]:
    """(surroundings, value) of every pixel, in reading order."""
    stride, out = (width + 1) // 2, []
    above = [0] * (width + 2)
    for y in range(height):
        row = [0] * (width + 2)
        for x in range(width):
            byte = data[y * stride + (x >> 1)]
            value = byte & 15 if x & 1 else byte >> 4
            out.append((LEVEL[row[x]] + 3 * LEVEL[above[x + 1]] + 9 * LEVEL[above[x + 2]] + 27 * LEVEL[above[x]], value))
            row[x + 1] = value
        above = row
    return out


def model_of(glyphs: list[list[tuple[int, int]]]) -> list[list[int]]:
    """Starts of the 16 values within 4096, one row for each case; a value that never comes has no width."""
    counts = [[0] * 16 for _ in range(81)]
    for glyph in glyphs:
        for case, value in glyph:
            counts[case][value] += 1
    rows = []
    for count in counts:
        total = sum(count)
        if not total:
            count, total = [1] * 16, 16
        width = [max(1, round(c * 4096 / total)) if c else 0 for c in count]
        width[width.index(max(width))] += 4096 - sum(width)
        starts, at = [], 0
        for w in width:
            starts.append(at)
            at += w
        rows.append(starts + [4096])
    return rows


def encode(glyph: list[tuple[int, int]], model: list[list[int]]) -> bytes:
    x, out = LOW, bytearray()
    for case, value in reversed(glyph):
        start, width = model[case][value], model[case][value + 1] - model[case][value]
        while x >= ((LOW >> BITS) << 8) * width:
            out.append(x & 255)
            x >>= 8
        x = ((x // width) << BITS) + x % width + start
    return x.to_bytes(3, "big") + bytes(reversed(out))


def decode(data: bytes, width: int, height: int, model: list[list[int]]) -> bytes:
    """The counterpart in gfx.cc, to check what has been written."""
    x, at, stride, out = int.from_bytes(data[:3], "big"), 3, (width + 1) // 2, bytearray((width + 1) // 2 * height)
    above = [0] * (width + 2)
    for y in range(height):
        row = [0] * (width + 2)
        for c in range(width):
            starts = model[LEVEL[row[c]] + 3 * LEVEL[above[c + 1]] + 9 * LEVEL[above[c + 2]] + 27 * LEVEL[above[c]]]
            low = x & 4095
            value = next(v for v in range(16) if starts[v] <= low < starts[v + 1])
            x = (starts[value + 1] - starts[value]) * (x >> BITS) + low - starts[value]
            while x < LOW:
                x = x << 8 | data[at]
                at += 1
            row[c + 1] = value
            out[y * stride + (c >> 1)] |= value if c & 1 else value << 4
        above = row
    return bytes(out)


def pack(glyphs: list[tuple[int, int, int]], bitmap: bytes, name: str) -> tuple[list[int], bytes, list[list[int]]]:
    """glyphs: (width, height, offset). Returns the new offsets, the packed glyphs and the model."""
    raw = [bitmap[o:o + (w + 1) // 2 * h] for w, h, o in glyphs]
    cases = [pixels_of(d, w, h) for d, (w, h, _) in zip(raw, glyphs)]
    model = model_of(cases)
    offsets, out = [], bytearray()
    for i, (data, (w, h, _)) in enumerate(zip(raw, glyphs)):
        code = encode(cases[i], model)
        if i % 16 == 0:
            assert decode(code + b"\0\0", w, h, model) == data, f"{name}: glyph {i} comes back different"
        offsets.append(len(out))
        out += code
    print(f"{name}: {len(glyphs)} glyphs, {len(bitmap)} -> {len(out)} bytes")
    return offsets, bytes(out), model


def pack_c(source: Path, target: Path) -> None:
    text = source.read_text(encoding="utf-8")

    def numbers(body: str) -> list[int]:
        return [int(v) for v in re.findall(r"-?\d+", body)]

    lists: dict[tuple[int, ...], str] = {}      # the same codes are written once
    for name in re.findall(r"static const uint8_t (k\w+Cjk)Bitmap", text):
        bitmap = re.search(rf"static const uint8_t {name}Bitmap\[\d+\] = {{(.*?)}};", text, re.S)
        glyphs = re.search(rf"static const anet_cjk_glyph_t {name}Glyphs\[(\d+)\] = {{(.*?)\n}};", text, re.S)
        rows = [numbers(r) for r in re.findall(r"{([^{}]*)}", glyphs[2])]
        offsets, data, model = pack([(r[1], r[2], r[6]) for r in rows], bytes(numbers(bitmap[1])), name)
        lines = [f"static const uint8_t {name}Bitmap[{len(data)}] = {{"]
        lines += [",".join(map(str, data[i:i + 48])) + "," for i in range(0, len(data), 48)]
        lines += ["};", f"static const uint16_t {name}Model[81 * 17] = {{"] + [",".join(map(str, r)) + "," for r in model] + ["};"]
        # Few shapes for thousands of codes: a byte says which, another how long the packed glyph is.
        shapes = sorted({tuple(r[1:6]) for r in rows})
        length = [b - a for a, b in zip(offsets, offsets[1:] + [len(data)])]
        codes = tuple(r[0] for r in rows)
        assert len(shapes) < 256 and max(length) < 256 and list(codes) == sorted(codes), name
        for i, o in enumerate(offsets):      # as gfx.cc adds them up
            assert offsets[i & ~15] + sum(length[i & ~15:i]) == o
        lists.setdefault(codes, name)
        table = [f"static const uint16_t {name}Codes[{len(codes)}] = {{" + ",".join(map(str, codes)) + "};"] if lists[codes] == name else []
        table += [f"static const anet_cjk_glyph_t {name}Glyphs[{len(shapes)}] = {{"] + ["{0,%s,0}," % ",".join(map(str, r)) for r in shapes] + ["};"]
        table += [f"static const uint8_t {name}Picks[{2 * len(codes)}] = {{" + ",".join(f"{shapes.index(tuple(r[1:6]))},{n}" for r, n in zip(rows, length)) + "};"]
        table += [f"static const uint32_t {name}Blocks[{(len(codes) + 15) // 16}] = {{" + ",".join(map(str, offsets[::16])) + "};"]
        text = text.replace(glyphs[0], "\n".join(table)).replace(bitmap[0], "\n".join(lines))
        old = f"{name}Glyphs, {name}Bitmap, NULL}}"
        assert old in text, name
        text = text.replace(old, f"{name}Glyphs, {name}Bitmap, {name}Model, {lists[codes]}Codes, {name}Picks, {name}Blocks}}")
    target.write_text(text, encoding="utf-8")


def pack_bin(source: Path, target: Path) -> None:
    blob = source.read_bytes()
    magic, version, height, ascent, cjk_ascent, count, ascii_at, ascii_bitmap, cjk_at, cjk_bitmap, total = struct.unpack("<4sIBBBxIIIIII", blob[:36])
    assert magic == b"AFNT" and version == 2 and total == len(blob), "a font pack of version 2 is needed"
    rows = [list(struct.unpack("<HBBbbBxI", blob[cjk_at + 12 * i:cjk_at + 12 * i + 12])) for i in range(count)]
    offsets, data, model = pack([(r[1], r[2], r[6]) for r in rows], blob[cjk_bitmap:], source.name)
    out = bytearray(blob[36:cjk_at])
    # version 3: the model stands in front of the packed glyphs
    for r, o in zip(rows, offsets):
        out += struct.pack("<HBBbbBxI", *r[:6], o)
    new_bitmap = 36 + len(out)       # where the model begins; the reader (readfont.cc) steps over it
    out += b"".join(struct.pack("<17H", *r) for r in model) + data
    out += b"\0" * (4 + -len(out) % 4)
    head = struct.pack("<4sIBBBxIIIIII", magic, 3, height, ascent, cjk_ascent, count, ascii_at, ascii_bitmap, cjk_at, new_bitmap, 36 + len(out))
    target.write_bytes(head + out)
    # Read back from the file the way readfont.cc does: the model at cjk_bitmap, the glyphs behind it.
    blob2 = target.read_bytes()
    at, start = struct.unpack("<II", blob2[24:32])
    again = [list(struct.unpack("<17H", blob2[start + 34 * i:start + 34 * i + 34])) for i in range(81)]
    for i in range(0, count, 97):
        _, w, h, _, _, _, o = struct.unpack("<HBBbbBxI", blob2[at + 12 * i:at + 12 * i + 12])
        old = rows[i][6]
        assert decode(blob2[start + 81 * 34 + o:][:4 * w * h + 8] + b"\0\0", w, h, again) == blob[cjk_bitmap + old:cjk_bitmap + old + (w + 1) // 2 * h], f"{target.name}: glyph {i} reads back different"
    print(f"{target.name} {len(head) + len(out)} bytes")


if __name__ == "__main__":
    a, b = Path(sys.argv[1]), Path(sys.argv[2])
    (pack_bin if a.suffix == ".bin" else pack_c)(a, b)
