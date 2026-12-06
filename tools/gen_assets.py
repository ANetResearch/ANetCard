#!/usr/bin/env python3
"""Generate the firmware display assets for ANet Card.

The generated files are committed, so a firmware build does not need Pillow.

  firmware/main/assets/boot_320x172.rgb565    boot page: Agent Network logo on black
  firmware/main/assets/splash_320x172.rgb565  smiley + "ANet Card" wordmark (about page)
  firmware/main/assets/icons.c / icons.h      module icons (A8) and smiley marks (RGB565 + alpha)
  firmware/main/assets/fonts.c / fonts.h      alpha fonts (Archivo, DejaVu Sans Mono) with Chinese fallbacks
                                              (Noto Sans CJK SC, 4-bit): GB2312 level 1 at UI size, and the
                                              characters used in the firmware sources at the other sizes
  build/preview/*.png                         previews (not committed)

All images are big-endian RGB565, row-major, as the ST7789 expects on the wire.

Usage: python3 tools/gen_assets.py
"""
from __future__ import annotations

import pathlib

from PIL import Image, ImageDraw, ImageFont

ROOT = pathlib.Path(__file__).resolve().parents[1]
BRAND = ROOT / "assets" / "brand"
FONTS = ROOT / "assets" / "fonts"
OUT = ROOT / "firmware" / "main" / "assets"
PREVIEW = ROOT / "build" / "preview"

WIDTH, HEIGHT = 320, 172          # landscape view of the 172x320 ST7789 glass

BLACK = (0, 0, 0)
CARBON = (0x0A, 0x0B, 0x0D)
WHITE = (0xFF, 0xFF, 0xFF)
SIGNAL_RED = (0xE9, 0x30, 0x24)
GRAY_400 = (0xA1, 0xA5, 0xAA)
GRAY_500 = (0x6F, 0x74, 0x7A)
GRAY_900 = (0x1A, 0x1C, 0x1F)

ARCHIVO = FONTS / "Archivo[wdth,wght].ttf"
ARCHIVO_ITALIC = FONTS / "Archivo-Italic[wdth,wght].ttf"
MONO_FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"
SYMBOL_FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
# Noto Sans CJK (SIL Open Font License 1.1); face 2 of the collection is Simplified Chinese.
CJK_REGULAR = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
CJK_BOLD = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
CJK_FACE = 2
SOURCES = ROOT / "firmware" / "main"

# Control codes 1..7 carry UI symbols that Archivo does not provide.
SYMBOLS = {1: "▲", 2: "▼", 3: "◀", 4: "▶", 5: "✓", 6: "✕", 7: "•"}


def pixels(image: Image.Image):
    """Flattened pixel sequence; Pillow 12 renamed getdata() to get_flattened_data()."""
    return getattr(image, "get_flattened_data", image.getdata)()


def archivo(size: int, weight: int, width: int = 100, italic: bool = False) -> ImageFont.FreeTypeFont:
    font = ImageFont.truetype(str(ARCHIVO_ITALIC if italic else ARCHIVO), size)
    values = []
    for axis in font.get_variation_axes():
        name = axis["name"].decode() if isinstance(axis["name"], bytes) else axis["name"]
        target = {"width": width, "weight": weight}.get(name.lower(), axis["default"])
        values.append(max(axis["minimum"], min(target, axis["maximum"])))
    font.set_variation_by_axes(values)
    return font


def to_rgb565_be(image: Image.Image) -> bytes:
    data = bytearray()
    for r, g, b in pixels(image.convert("RGB")):
        data += (((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)).to_bytes(2, "big")
    return bytes(data)


def smiley(height: int, background) -> Image.Image:
    mark = Image.open(BRAND / "anet-smiley-dark.png").convert("RGBA")
    width = round(mark.width * height / mark.height)
    mark = mark.resize((width, height), Image.Resampling.LANCZOS)
    canvas = Image.new("RGB", (width, height), background)
    canvas.paste(mark, (0, 0), mark)
    return canvas


def render_boot() -> Image.Image:
    canvas = Image.new("RGB", (WIDTH, HEIGHT), BLACK)
    logo = Image.open(BRAND / "agent-network-logo.png").convert("RGBA")
    target_w = 288
    logo = logo.resize((target_w, round(logo.height * target_w / logo.width)), Image.Resampling.LANCZOS)
    canvas.paste(logo, ((WIDTH - target_w) // 2, 46), logo)
    draw = ImageDraw.Draw(canvas)
    caption = archivo(12, 600, 112)
    text = "ANet Card  ·  Hardware Check"
    tw = draw.textlength(text, font=caption)
    draw.text(((WIDTH - tw) / 2, 124), text, font=caption, fill=GRAY_400)
    return canvas


def lockup_geometry() -> dict:
    """Positions of the smiley + wordmark lockup shared by the splash and the boot animations."""
    mark = smiley(92, BLACK)
    big = archivo(36, 900, 125, italic=True)
    draw = ImageDraw.Draw(Image.new("RGB", (1, 1)))
    word_w = max(draw.textlength("ANet", font=big), draw.textlength("Card", font=big))
    total = mark.width + 18 + word_w
    x_mark = round((WIDTH - total) / 2)
    y_mark = (HEIGHT - mark.height) // 2 - 6
    return {"mark_w": mark.width, "mark_h": mark.height, "x_mark": x_mark, "y_mark": y_mark,
            "x_word": x_mark + mark.width + 18, "word_w": word_w}


def render_lockup(background=BLACK, mark_x: int | None = None, reveal: float = 1.0) -> Image.Image:
    """Smiley + "ANet Card" + "AGENT NETWORK". mark_x moves the mark; reveal wipes the words in."""
    # The glass has rounded corners (about 20 px): keep the composition centred
    # with at least 24 px clear of every edge.
    g = lockup_geometry()
    canvas = Image.new("RGB", (WIDTH, HEIGHT), background)
    mark = smiley(92, background)
    big = archivo(36, 900, 125, italic=True)
    small = archivo(10, 900, 125, italic=True)
    if reveal > 0:
        words = Image.new("RGB", (WIDTH, HEIGHT), background)
        draw = ImageDraw.Draw(words)
        x0, y_mark = g["x_word"], g["y_mark"]
        draw.text((x0, y_mark - 2), "A", font=big, fill=SIGNAL_RED)
        draw.text((x0 + draw.textlength("A", font=big), y_mark - 2), "Net", font=big, fill=WHITE)
        draw.text((x0, y_mark + 38), "Card", font=big, fill=WHITE)
        x = x0 + 2
        for ch in "AGENT NETWORK":
            draw.text((x, y_mark + 84), ch, font=small, fill=GRAY_400)
            x += draw.textlength(ch, font=small) + 1.6
        # The words emerge from behind the mark: nothing shows left of the
        # mark's right edge, and the visible span grows with `reveal`.
        mark_right = (g["x_mark"] if mark_x is None else mark_x) + mark.width
        limit = WIDTH if reveal >= 1 else round(mark_right + reveal * (WIDTH - mark_right))
        mask = Image.new("L", (WIDTH, HEIGHT), 0)
        ImageDraw.Draw(mask).rectangle((0, 0, limit, HEIGHT), fill=255)
        canvas.paste(words, (0, 0), mask)
    canvas.paste(mark, (g["x_mark"] if mark_x is None else mark_x, g["y_mark"]))
    return canvas


def render_splash() -> Image.Image:
    return render_lockup(CARBON)


def source_characters() -> set[int]:
    """Every non-ASCII character in the firmware sources (UI copy)."""
    chars: set[int] = set()
    for path in sorted(SOURCES.glob("*.cc")) + sorted(SOURCES.glob("*.h")):
        chars |= {ord(c) for c in path.read_text(encoding="utf-8") if ord(c) > 126}
    return chars


def gb2312_level1() -> set[int]:
    """GB2312 punctuation (row 1) and the 3755 level-1 hanzi: enough for task titles and results."""
    chars: set[int] = set()
    for hi in [0xA1] + list(range(0xB0, 0xD8)):
        for lo in range(0xA1, 0xFF):
            try:
                chars.add(ord(bytes((hi, lo)).decode("gb2312")))
            except UnicodeDecodeError:
                pass
    return chars


def cjk_table(name: str, font: ImageFont.FreeTypeFont, chars: set[int]) -> str:
    """4-bit alpha glyphs placed on the baseline, sorted by code point for binary search."""
    codes = sorted(c for c in chars if c > 126 and c <= 0xFFFF and font.getmask(chr(c)).getbbox() is not None)
    glyphs, bitmap = [], bytearray()
    ascent, _ = font.getmetrics()
    for code in codes:
        ch = chr(code)
        left, top, right, bottom = font.getbbox(ch, anchor="ls")
        width, height = max(0, right - left), max(0, bottom - top)
        image = Image.new("L", (max(1, width), max(1, height)), 0)
        ImageDraw.Draw(image).text((-left, -top), ch, font=font, fill=255, anchor="ls")
        offset = len(bitmap)
        data = list(pixels(image))
        for row in range(height):
            line = data[row * width:(row + 1) * width]
            for col in range(0, width, 2):
                hi = (line[col] + 8) // 17
                lo = (line[col + 1] + 8) // 17 if col + 1 < width else 0
                bitmap.append((min(hi, 15) << 4) | min(lo, 15))
        glyphs.append((code, width, height, left, -top, round(font.getlength(ch)), offset))
    lines = [f"static const uint8_t k{name}CjkBitmap[{max(1, len(bitmap))}] = {{"]
    for i in range(0, len(bitmap), 48):
        lines.append("    " + ",".join(str(v) for v in bitmap[i:i + 48]) + ",")
    lines.append("};")
    lines.append(f"static const anet_cjk_glyph_t k{name}CjkGlyphs[{max(1, len(glyphs))}] = {{")
    for g in glyphs:
        lines.append("    {%d, %d, %d, %d, %d, %d, %d}," % g)
    lines.append("};")
    lines.append(f"static const anet_cjk_font_t k{name}Cjk = {{{len(glyphs)}, {ascent}, k{name}CjkGlyphs, k{name}CjkBitmap}};")
    return "\n".join(lines) + "\n"


def font_table(name: str, font: ImageFont.FreeTypeFont, symbol_size: int | None, cjk: str | None = None,
               charset: str | None = None) -> tuple[str, Image.Image]:
    """Render ASCII 32..126 (or only charset) plus SYMBOLS into one alpha table."""
    ascent, descent = font.getmetrics()
    height = ascent + descent
    symbol_font = ImageFont.truetype(SYMBOL_FONT, symbol_size) if symbol_size else None
    glyphs, bitmap = [], bytearray()
    preview = Image.new("L", (16 * 24, 8 * (height + 2)), 0)
    for code in range(0, 127):
        ch, face = None, font
        if 32 <= code <= 126 and (charset is None or chr(code) in charset):
            ch = chr(code)
        elif code in SYMBOLS and symbol_font is not None:
            ch, face = SYMBOLS[code], symbol_font
        if ch is None:
            glyphs.append((0, 0, 0, 0))
            continue
        left, _, right, _ = face.getbbox(ch)
        advance = round(face.getlength(ch))
        width = max(0, right - left)
        image = Image.new("L", (max(1, width), height), 0)
        if width:
            draw = ImageDraw.Draw(image)
            y = 0
            if face is not font:  # centre symbols on the text line
                s_asc, s_desc = face.getmetrics()
                y = (height - (s_asc + s_desc)) // 2
            draw.text((-left, y), ch, font=face, fill=255)
        glyphs.append((len(bitmap), width, advance, left))
        if width:
            bitmap += bytes(pixels(image))
            preview.paste(image, ((code % 16) * 24, (code // 16) * (height + 2)))
    lines = [f"static const uint8_t k{name}Bitmap[{max(1, len(bitmap))}] = {{"]
    for i in range(0, len(bitmap), 32):
        lines.append("    " + ",".join(str(v) for v in bitmap[i:i + 32]) + ",")
    lines.append("};")
    lines.append(f"static const anet_glyph_t k{name}Glyphs[127] = {{")
    for offset, width, advance, left in glyphs:
        lines.append(f"    {{{offset}, {width}, {advance}, {left}}},")
    lines.append("};")
    lines.append(f"const anet_font_t kFont{name} = {{{height}, {ascent}, k{name}Glyphs, k{name}Bitmap, "
                 f"{'&' + cjk if cjk else 'NULL'}}};")
    return "\n".join(lines) + "\n", preview


def render_fonts() -> None:
    fonts = [
        ("Title", archivo(17, 750, 105), 15),
        ("Ui", archivo(14, 600, 100), 12),
        ("Small", archivo(11, 550, 100), 10),
        ("Big", archivo(30, 800, 105), 24),
        ("Mono", ImageFont.truetype(MONO_FONT, 13), 12),
        ("Clock", archivo(50, 700, 100), None),
    ]
    # Chinese fallbacks: (font name, face, size, character set).
    used = source_characters()
    cjk = {
        "Title": (CJK_BOLD, 17, used),
        "Ui": (CJK_REGULAR, 15, used | gb2312_level1()),
        "Small": (CJK_REGULAR, 12, used | gb2312_level1()),   # user text (names, messages) shows in small type
    }
    charsets = {"Clock": "0123456789:-"}
    header = [
        "// Generated by tools/gen_assets.py. Do not edit.",
        "#pragma once",
        "#include <stdint.h>",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "typedef struct { uint32_t offset; uint8_t width; uint8_t advance; int8_t left; } anet_glyph_t;",
        "// Chinese fallback: 4-bit alpha, two pixels per byte (high nibble first), rows padded to a byte;",
        "// top is the distance from the baseline up to the first row. Sorted by code point.",
        "typedef struct { uint16_t code; uint8_t width; uint8_t height; int8_t left; int8_t top; uint8_t advance; uint32_t offset; } anet_cjk_glyph_t;",
        "typedef struct { uint16_t count; uint8_t ascent; const anet_cjk_glyph_t *glyphs; const uint8_t *bitmap; } anet_cjk_font_t;",
        "typedef struct { uint8_t height; uint8_t ascent; const anet_glyph_t *glyphs; const uint8_t *bitmap; const anet_cjk_font_t *cjk; } anet_font_t;",
        "// Control codes 1..7: up, down, left, right, check, cross, bullet.",
    ]
    body = [
        "// Generated by tools/gen_assets.py. Do not edit.",
        "// Archivo: SIL Open Font License 1.1 (assets/fonts/Archivo-OFL.txt).",
        "// DejaVu Sans / Sans Mono: Bitstream Vera and DejaVu licenses.",
        "// Noto Sans CJK SC: SIL Open Font License 1.1.",
        '#include <stddef.h>',
        '#include "fonts.h"',
        "",
    ]
    for name, font, symbol_size in fonts:
        header.append(f"extern const anet_font_t kFont{name};")
        fallback = None
        if name in cjk:
            path, size, chars = cjk[name]
            body.append(cjk_table(name, ImageFont.truetype(path, size, index=CJK_FACE), chars))
            fallback = f"k{name}Cjk"
        table, preview = font_table(name, font, symbol_size, fallback, charsets.get(name))
        body.append(table)
        preview.save(PREVIEW / f"font_{name.lower()}.png")
    header += ["#ifdef __cplusplus", "}", "#endif", ""]
    (OUT / "fonts.h").write_text("\n".join(header))
    (OUT / "fonts.c").write_text("\n".join(body))


# ------------------------------------------------------------ read font ----
# The reading face for answers and transcripts: Archivo and Noto Sans CJK SC at
# 20 px with the GB2312 level-1 set. Too large for the app image, it lives in
# the "fonts" data partition (subtype 0x42) and is mapped at boot (readfont.cc).
#   header  "AFNT", u32 version, u8 height, u8 ascent, u8 cjk ascent, u8 0,
#           u32 cjk count, u32 offsets of: ASCII glyphs (127 x 8 bytes),
#           ASCII bitmap (8-bit alpha), CJK glyphs (count x 12 bytes),
#           CJK bitmap (4-bit alpha), u32 total size
READ_SIZE = 20
READ_PARTITION = 0x100000


def render_read_font() -> None:
    import struct
    latin = archivo(18, 520, 100)
    cjk_face = ImageFont.truetype(CJK_REGULAR, READ_SIZE, index=CJK_FACE)
    ascent, descent = latin.getmetrics()
    c_ascent, c_descent = cjk_face.getmetrics()
    # One line box for both faces: Chinese sets the height.
    ascent = max(ascent, READ_SIZE)
    height = max(ascent + descent, READ_SIZE + 6)
    symbol_font = ImageFont.truetype(SYMBOL_FONT, 15)
    ascii_glyphs, ascii_bitmap = [], bytearray()
    for code in range(0, 127):
        ch, face = None, latin
        if 32 <= code <= 126:
            ch = chr(code)
        elif code in SYMBOLS:
            ch, face = SYMBOLS[code], symbol_font
        if ch is None:
            ascii_glyphs.append((0, 0, 0, 0))
            continue
        left, _, right, _ = face.getbbox(ch, anchor="ls")
        advance = round(face.getlength(ch))
        width = max(0, right - left)
        image = Image.new("L", (max(1, width), height), 0)
        if width:
            ImageDraw.Draw(image).text((-left, ascent), ch, font=face, fill=255, anchor="ls")
            ascii_glyphs.append((len(ascii_bitmap), width, advance, left))
            ascii_bitmap += bytes(pixels(image))
        else:
            ascii_glyphs.append((len(ascii_bitmap), 0, advance, 0))
    codes = sorted(c for c in source_characters() | gb2312_level1()
                   if 126 < c <= 0xFFFF and cjk_face.getmask(chr(c)).getbbox() is not None)
    cjk_glyphs, cjk_bitmap = [], bytearray()
    for code in codes:
        ch = chr(code)
        left, top, right, bottom = cjk_face.getbbox(ch, anchor="ls")
        width, gh = max(0, right - left), max(0, bottom - top)
        image = Image.new("L", (max(1, width), max(1, gh)), 0)
        ImageDraw.Draw(image).text((-left, -top), ch, font=cjk_face, fill=255, anchor="ls")
        offset = len(cjk_bitmap)
        data = list(pixels(image))
        for row in range(gh):
            line = data[row * width:(row + 1) * width]
            for col in range(0, width, 2):
                hi = (line[col] + 8) // 17
                lo = (line[col + 1] + 8) // 17 if col + 1 < width else 0
                cjk_bitmap.append((min(hi, 15) << 4) | min(lo, 15))
        cjk_glyphs.append((code, width, gh, left, -top, round(cjk_face.getlength(ch)), offset))

    def align(buf: bytearray) -> None:
        while len(buf) % 4:
            buf.append(0)

    head_size = 4 + 4 + 4 + 4 + 4 * 4 + 4
    body = bytearray()
    off_ascii = head_size
    for offset, width, advance, left in ascii_glyphs:
        body += struct.pack("<IBBbx", offset, width, advance, left)
    off_ascii_bitmap = head_size + len(body)
    body += ascii_bitmap
    align(body)
    off_cjk = head_size + len(body)
    for code, width, gh, left, top, advance, offset in cjk_glyphs:
        body += struct.pack("<HBBbbBxI", code, width, gh, left, top, advance, offset)
    off_cjk_bitmap = head_size + len(body)
    body += cjk_bitmap
    align(body)
    total = head_size + len(body)
    head = b"AFNT" + struct.pack("<IBBBxI", 1, height, ascent, ascent, len(cjk_glyphs))
    head += struct.pack("<IIIII", off_ascii, off_ascii_bitmap, off_cjk, off_cjk_bitmap, total)
    blob = head + body
    assert len(head) == head_size and len(blob) == total and total <= READ_PARTITION, (len(head), total)
    out = ROOT / "build" / "readfont.bin"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(blob)
    # Preview: a sample paragraph.
    sample = "西湖位于浙江省杭州市西部，面积约 6.4 平方公里。ANet Card 2026"
    preview = Image.new("L", (300, height * 2 + 8), 0)
    d = ImageDraw.Draw(preview)
    d.text((4, 4), sample[:14], font=cjk_face, fill=255)
    d.text((4, 4 + height), sample[14:], font=cjk_face, fill=255)
    preview.save(PREVIEW / "font_read.png")
    print(f"readfont.bin {total} bytes, {len(cjk_glyphs)} CJK glyphs, height {height}, ascent {ascent}")


# ------------------------------------------------------------------ icons ----
# Module icons as 8-bit alpha masks, drawn at 4x and downsampled for clean edges.
ICON_SIZE = 22
ICON_SCALE = 4


def _icon_canvas():
    size = ICON_SIZE * ICON_SCALE
    image = Image.new("L", (size, size), 0)
    return image, ImageDraw.Draw(image)


def _u(v):
    """Icon units: a 22-unit grid scaled to the supersampled canvas."""
    return round(v * ICON_SCALE)


def _line(draw, points, width=1.8):
    draw.line([(_u(x), _u(y)) for x, y in points], fill=255, width=_u(width), joint="curve")
    for x, y in (points[0], points[-1]):
        r = _u(width) / 2
        draw.ellipse((_u(x) - r, _u(y) - r, _u(x) + r, _u(y) + r), fill=255)


def _rrect(draw, box, radius, width=1.8, fill=False):
    x0, y0, x1, y1 = (_u(v) for v in box)
    if fill:
        draw.rounded_rectangle((x0, y0, x1, y1), radius=_u(radius), fill=255)
    else:
        draw.rounded_rectangle((x0, y0, x1, y1), radius=_u(radius), outline=255, width=_u(width))


def _arc(draw, center, radius, start, end, width=1.8):
    cx, cy = center
    draw.arc((_u(cx - radius), _u(cy - radius), _u(cx + radius), _u(cy + radius)), start, end,
             fill=255, width=_u(width))


def _disc(draw, center, radius):
    cx, cy = center
    draw.ellipse((_u(cx - radius), _u(cy - radius), _u(cx + radius), _u(cy + radius)), fill=255)


def icon_display(d):
    _rrect(d, (2, 4, 20, 15), 2)
    _line(d, [(11, 15), (11, 18.5)])
    _line(d, [(7, 18.5), (15, 18.5)])


def icon_buttons(d):
    _rrect(d, (8.5, 2, 13.5, 20), 1.6, fill=True)
    _rrect(d, (2, 8.5, 20, 13.5), 1.6, fill=True)


def icon_vibration(d):
    _rrect(d, (7, 3, 15, 19), 2)
    _line(d, [(4, 7), (4, 15)])
    _line(d, [(18, 7), (18, 15)])
    _line(d, [(1.2, 9), (1.2, 13)])
    _line(d, [(20.8, 9), (20.8, 13)])


def icon_lights(d):
    for x in (4, 11, 18):
        _disc(d, (x, 11), 2.6)
    _line(d, [(2, 17), (20, 17)], width=1.4)


def icon_speaker(d):
    d.polygon([(_u(2), _u(8)), (_u(6), _u(8)), (_u(11), _u(3.5)), (_u(11), _u(18.5)), (_u(6), _u(14)),
               (_u(2), _u(14))], fill=255)
    _arc(d, (11, 11), 4.5, -50, 50)
    _arc(d, (11, 11), 8.5, -50, 50)


def icon_microphone(d):
    _rrect(d, (7.5, 1.5, 14.5, 13.5), 3.5, fill=True)
    _arc(d, (11, 9), 6.5, 10, 170)
    _line(d, [(11, 15.5), (11, 19.5)])
    _line(d, [(7.5, 19.5), (14.5, 19.5)])


def icon_motion(d):
    _arc(d, (11, 11), 8.5, 0, 360)
    _line(d, [(11, 2.5), (11, 6)], width=1.4)
    _line(d, [(11, 16), (11, 19.5)], width=1.4)
    _line(d, [(2.5, 11), (6, 11)], width=1.4)
    _line(d, [(16, 11), (19.5, 11)], width=1.4)
    _disc(d, (13, 9), 2.6)


def icon_battery(d):
    _rrect(d, (1.5, 6, 18, 16), 2)
    _rrect(d, (18.5, 9, 20.8, 13), 0.8, fill=True)
    _rrect(d, (4, 8.5, 12.5, 13.5), 0.8, fill=True)


def icon_storage(d):
    pts = [(5, 2), (14, 2), (18, 6), (18, 20), (5, 20), (5, 2)]
    _line(d, pts)
    for x in (8.5, 11.5, 14.5):
        _line(d, [(x, 5), (x, 8)], width=1.4)


def icon_nfc(d):
    _arc(d, (5, 11), 3.5, -60, 60)
    _arc(d, (5, 11), 8, -55, 55)
    _arc(d, (5, 11), 12.5, -50, 50)
    _disc(d, (5, 11), 1.6)


def icon_haptic(d):
    _rrect(d, (1.5, 5, 8, 17), 1.6)
    _rrect(d, (14, 5, 20.5, 17), 1.6)
    _line(d, [(9.5, 11), (10.5, 8.5), (11.5, 13.5), (12.5, 11)], width=1.4)


def icon_wifi(d):
    _arc(d, (11, 17), 4.5, 225, 315)
    _arc(d, (11, 17), 9, 225, 315)
    _arc(d, (11, 17), 13.5, 228, 312)
    _disc(d, (11, 17), 1.8)


def icon_system(d):
    _rrect(d, (5, 5, 17, 17), 2)
    _rrect(d, (8.5, 8.5, 13.5, 13.5), 1, fill=True)
    for v in (8.5, 13.5):
        _line(d, [(v, 1.5), (v, 4)], width=1.4)
        _line(d, [(v, 18), (v, 20.5)], width=1.4)
        _line(d, [(1.5, v), (4, v)], width=1.4)
        _line(d, [(18, v), (20.5, v)], width=1.4)


def icon_refresh(d):
    _arc(d, (11, 11), 7.5, 30, 320)
    d.polygon([(_u(18.5), _u(2.5)), (_u(19.5), _u(10)), (_u(12.5), _u(7))], fill=255)


def icon_summary(d):
    for i, h in enumerate((7, 12, 16)):
        x = 3 + i * 6.5
        _rrect(d, (x, 19 - h, x + 4, 19), 1, fill=True)


def icon_gauge(d):
    _arc(d, (11, 13), 8.5, 150, 390)
    _line(d, [(11, 13), (16.5, 7.5)], width=1.8)
    _disc(d, (11, 13), 2.2)
    _line(d, [(5, 19), (17, 19)], width=1.4)


def icon_list(d):
    for y in (5, 11, 17):
        _disc(d, (4, y), 1.6)
        _line(d, [(8, y), (19, y)], width=1.6)


def icon_play(d):
    _rrect(d, (2, 4, 20, 18), 3, fill=False)
    d.polygon([(_u(9), _u(7.5)), (_u(9), _u(14.5)), (_u(15), _u(11))], fill=255)


ICONS = [
    ("Display", icon_display), ("Buttons", icon_buttons), ("Vibration", icon_vibration),
    ("Lights", icon_lights), ("Speaker", icon_speaker), ("Microphone", icon_microphone),
    ("Motion", icon_motion), ("Battery", icon_battery), ("Storage", icon_storage), ("Nfc", icon_nfc),
    ("Haptic", icon_haptic), ("Wifi", icon_wifi), ("System", icon_system), ("Refresh", icon_refresh),
    ("Summary", icon_summary), ("Gauge", icon_gauge), ("List", icon_list), ("Play", icon_play),
]


def smiley_rgba(height: int):
    mark = Image.open(BRAND / "anet-smiley-dark.png").convert("RGBA")
    width = round(mark.width * height / mark.height)
    mark = mark.resize((width, height), Image.Resampling.LANCZOS)
    rgb, alpha = [], []
    for r, g, b, a in pixels(mark):
        rgb.append(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3))
        alpha.append(a)
    return width, rgb, alpha


def render_icons() -> None:
    header = ["// Generated by tools/gen_assets.py. Do not edit.", "#pragma once", "#include <stdint.h>",
              f"#define ANET_ICON_SIZE {ICON_SIZE}", "#ifdef __cplusplus", 'extern "C" {', "#endif"]
    body = ["// Generated by tools/gen_assets.py. Do not edit.", '#include "icons.h"', ""]
    sheet = Image.new("L", (len(ICONS) * (ICON_SIZE + 4), ICON_SIZE), 0)
    for index, (name, painter) in enumerate(ICONS):
        image, draw = _icon_canvas()
        painter(draw)
        small = image.resize((ICON_SIZE, ICON_SIZE), Image.Resampling.LANCZOS)
        sheet.paste(small, (index * (ICON_SIZE + 4), 0))
        values = ",".join(str(v) for v in pixels(small))
        header.append(f"extern const uint8_t kIcon{name}[{ICON_SIZE * ICON_SIZE}];")
        body.append(f"const uint8_t kIcon{name}[{ICON_SIZE * ICON_SIZE}] = {{{values}}};")
    for height in (40, 26):
        width, rgb, alpha = smiley_rgba(height)
        header.append(f"#define ANET_SMILEY{height}_W {width}")
        header.append(f"extern const uint16_t kSmiley{height}Rgb[{width * height}];")
        header.append(f"extern const uint8_t kSmiley{height}Alpha[{width * height}];")
        body.append(f"const uint16_t kSmiley{height}Rgb[{width * height}] = {{{','.join(str(v) for v in rgb)}}};")
        body.append(f"const uint8_t kSmiley{height}Alpha[{width * height}] = {{{','.join(str(v) for v in alpha)}}};")
    header += ["#ifdef __cplusplus", "}", "#endif", ""]
    (OUT / "icons.h").write_text("\n".join(header))
    (OUT / "icons.c").write_text("\n".join(body) + "\n")
    sheet.resize((sheet.width * 4, sheet.height * 4), Image.Resampling.NEAREST).save(PREVIEW / "icons.png")


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    PREVIEW.mkdir(parents=True, exist_ok=True)
    stale = OUT / "font_8x16.h"
    if stale.exists():
        stale.unlink()
    images = {
        "boot_320x172": render_boot(),
        "splash_320x172": render_splash(),
    }
    for name, image in images.items():
        image.save(PREVIEW / f"{name}.png")
        (OUT / f"{name}.rgb565").write_bytes(to_rgb565_be(image))
        print(f"{name}: {image.width}x{image.height}")
    render_fonts()
    render_read_font()
    render_icons()
    print(f"fonts: {OUT / 'fonts.c'}")


if __name__ == "__main__":
    main()
