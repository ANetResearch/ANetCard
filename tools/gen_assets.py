#!/usr/bin/env python3
"""Generate the firmware display assets for ANet Card.

The generated files are committed, so a firmware build does not need Pillow.

  firmware/main/assets/boot_320x172.runs      boot page: Agent Network logo on black
  firmware/main/assets/splash_320x172.runs    smiley + "ANet Card" wordmark (about page)
  firmware/main/assets/icons.c / icons.h      module icons (A8) and smiley marks (RGB565 + alpha)
  firmware/main/assets/fonts.c / fonts.h      alpha fonts (Archivo, DejaVu Sans Mono) with Chinese fallbacks
                                              (Noto Sans CJK SC, 4-bit): GB2312 level 1 at UI size, and the
                                              characters used in the firmware sources at the other sizes
  build/preview/*.png                         previews (not committed)

All images are big-endian RGB565, row-major, as the ST7789 expects on the wire.

Usage: python3 tools/gen_assets.py
"""
from __future__ import annotations

import math
import pathlib
import re
import sys
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parent))

import pack_fonts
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
# Inter (SIL Open Font License 1.1, assets/fonts/Inter-OFL.txt): the brand's
# typeface (the tagline is Inter Black Italic); every Latin face uses it.
INTER = FONTS / "Inter[opsz,wght].ttf"
INTER_ITALIC = FONTS / "Inter-Italic[opsz,wght].ttf"
# Tabular figures, so times and counts do not shift as digits change.
FEATURES = ["tnum"]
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


def inter(size: int, weight: int, italic: bool = False, optical: int | None = None) -> ImageFont.FreeTypeFont:
    """Inter at a pixel size and weight; the optical-size axis follows the size (or `optical`)."""
    font = ImageFont.truetype(str(INTER_ITALIC if italic else INTER), size, layout_engine=ImageFont.Layout.RAQM)
    values = []
    for axis in font.get_variation_axes():
        name = axis["name"].decode() if isinstance(axis["name"], bytes) else axis["name"]
        target = {"weight": weight, "optical size": optical or size}.get(name.lower(), axis["default"])
        values.append(max(axis["minimum"], min(target, axis["maximum"])))
    font.set_variation_by_axes(values)
    font.anet = (size, weight, italic)   # for unhinted rendering (font_table)
    return font


SUPERSAMPLE = 4


def glyph_unhinted(font: ImageFont.FreeTypeFont, ch: str, height: int, features,
                   baseline: int | None = None) -> tuple[Image.Image, int]:
    """An Inter glyph drawn at 4x and box-filtered down, keeping Inter's true widths.

    FreeType's hinting snaps small sizes to the pixel grid and narrows glyphs
    (an 11 px "m" lost 1.5 px to its right side), which leaves uneven gaps once
    glyphs sit at fractional advances. Returns the image (height rows) and its
    left offset in pixels."""
    size, weight, italic = font.anet
    big = inter(size * SUPERSAMPLE, weight, italic, optical=size)
    left, _, right, _ = big.getbbox(ch, features=features)
    x0 = left // SUPERSAMPLE            # floor, also for negative bearings
    x1 = -(-right // SUPERSAMPLE)       # ceil
    w = max(1, x1 - x0)
    canvas = Image.new("L", (w * SUPERSAMPLE, height * SUPERSAMPLE), 0)
    if baseline is None:
        ImageDraw.Draw(canvas).text((-x0 * SUPERSAMPLE, 0), ch, font=big, fill=255, features=features)
    else:
        ImageDraw.Draw(canvas).text((-x0 * SUPERSAMPLE, baseline * SUPERSAMPLE), ch, font=big, fill=255,
                                    features=features, anchor="ls")
    return canvas.resize((w, height), Image.Resampling.BOX), x0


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
    caption = inter(12, 600)
    text = "ANet Card  ·  Hardware Check"
    tw = draw.textlength(text, font=caption)
    draw.text(((WIDTH - tw) / 2, 124), text, font=caption, fill=GRAY_400)
    return canvas


def lockup_geometry() -> dict:
    """Positions of the smiley + wordmark lockup shared by the splash and the boot animations."""
    mark = smiley(92, BLACK)
    big = inter(36, 900, italic=True)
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
    big = inter(36, 900, italic=True)
    small = inter(10, 900, italic=True)
    if reveal > 0:
        words = Image.new("RGB", (WIDTH, HEIGHT), background)
        draw = ImageDraw.Draw(words)
        x0, y_mark = g["x_word"], g["y_mark"]
        # The product name in plain type (the brand reserves red for its marks).
        draw.text((x0, y_mark - 2), "ANet", font=big, fill=WHITE)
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


def hero_characters() -> set[int]:
    """The home functions' names and the voice states (hero.h kActionWords,
    kVoiceWords) for the display face."""
    text = (SOURCES / "hero.h").read_text(encoding="utf-8")
    chars: set[int] = set()
    for marker in ("kActionWords[] =", "kVoiceWords[] ="):
        line = next(l for l in text.splitlines() if marker in l)
        chars |= {ord(c) for c in line.split("=", 1)[1] if ord(c) > 126}
    return chars


def big_characters() -> set[int]:
    """Characters of the large bold face (kFontBig): string literals in
    firmware/main/hero.h (the interface's large words) and on source lines that
    draw with kFontBig. Other text in large type uses the pager face."""
    pattern = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
    chars: set[int] = set()
    for path in sorted(SOURCES.glob("*.cc")) + sorted(SOURCES.glob("*.h")):
        text = path.read_text(encoding="utf-8")
        lines = text.splitlines() if path.name != "hero.h" else [text]
        for line in lines:
            if path.name != "hero.h" and "kFontBig" not in line:
                continue
            for literal in pattern.findall(line):
                chars |= {ord(c) for c in literal if ord(c) > 126}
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
    lines.append(f"static const anet_cjk_font_t k{name}Cjk = {{{len(glyphs)}, {ascent}, k{name}CjkGlyphs, k{name}CjkBitmap, NULL}};")
    return "\n".join(lines) + "\n"


def font_table(name: str, font: ImageFont.FreeTypeFont, symbol_size: int | None, cjk: str | None = None,
               charset: str | None = None, tracking: float = 0.0) -> tuple[str, Image.Image]:
    """Render ASCII 32..126 (or only charset) plus SYMBOLS into one alpha table.

    tracking adds that fraction of the size to every advance (letter spacing)."""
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
        # Tabular figures for digits only (Inter's tnum also widens the hyphen).
        features = FEATURES if face is font and ch.isdigit() else None
        left, _, right, _ = face.getbbox(ch, features=features)
        # Quarter pixels (gfx.cc places glyphs at the rounded running sum).
        advance = min(255, round(4 * (face.getlength(ch, features=features) + (tracking * font.size if face is font else 0))))
        width = max(0, right - left)
        image = Image.new("L", (max(1, width), height), 0)
        if width and face is font and hasattr(font, "anet"):
            image, left = glyph_unhinted(font, ch, height, features)
            width = image.width
        elif width:
            draw = ImageDraw.Draw(image)
            y = 0
            if face is not font:  # centre symbols on the text line
                s_asc, s_desc = face.getmetrics()
                y = (height - (s_asc + s_desc)) // 2
            draw.text((-left, y), ch, font=face, fill=255, features=features)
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
    # One family: Inter. Display words (Hero) are Inter Black Italic with the
    # brand tagline's letter spacing; everything else is upright.
    fonts = [
        ("Title", inter(17, 600), 15),
        ("Ui", inter(14, 500), 12),
        ("Small", inter(11, 500), 10),
        ("Big", inter(24, 700), 20),
        ("Mono", inter(13, 500), 12),
        ("Clock", inter(54, 600), None),
        ("Hero", inter(26, 900, italic=True), None),
        # Labels in capitals, as the brand tagline: Inter Black Italic, 0.09 em.
        ("Caps", inter(10, 900, italic=True), None),
    ]
    tracking = {"Hero": 0.04, "Caps": 0.09}
    # Chinese fallbacks: (font name, face, size, character set).
    used = source_characters()
    cjk = {
        "Title": (CJK_BOLD, 17, used),
        "Ui": (CJK_REGULAR, 15, used | gb2312_level1()),
        "Small": (CJK_REGULAR, 12, used | gb2312_level1()),   # user text (names, messages) shows in small type
        "Big": (CJK_BOLD, 24, big_characters()),             # large interface words (hero.h)
        "Hero": (CJK_BOLD, 26, hero_characters()),           # the home functions' names
        "Caps": (CJK_BOLD, 11, hero_characters()),           # the same names, small
    }
    charsets = {"Clock": "0123456789:-"}
    header = [
        "// Generated by tools/gen_assets.py. Do not edit.",
        "#pragma once",
        "#include <stdint.h>",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "// advance is in quarter pixels.",
        "typedef struct { uint32_t offset; uint8_t width; uint8_t advance; int8_t left; } anet_glyph_t;",
        "// Chinese fallback: 4-bit alpha, two pixels per byte (high nibble first), rows padded to a byte;",
        "// top is the distance from the baseline up to the first row. Sorted by code point.",
        "// With a model the glyphs are packed (tools/pack_fonts.py). With codes the table is small as well: glyphs then holds",
        "// the few different shapes, picks for every code its shape and its packed length, blocks the offset of every 16th code.",
        "typedef struct { uint16_t code; uint8_t width; uint8_t height; int8_t left; int8_t top; uint8_t advance; uint32_t offset; } anet_cjk_glyph_t;",
        "typedef struct { uint16_t count; uint8_t ascent; const anet_cjk_glyph_t *glyphs; const uint8_t *bitmap; const uint16_t *model; const uint16_t *codes; const uint8_t *picks; const uint32_t *blocks; } anet_cjk_font_t;",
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
        table, preview = font_table(name, font, symbol_size, fallback, charsets.get(name), tracking.get(name, 0.0))
        body.append(table)
        preview.save(PREVIEW / f"font_{name.lower()}.png")
    header += ["#ifdef __cplusplus", "}", "#endif", ""]
    (OUT / "fonts.h").write_text("\n".join(header))
    (OUT / "fonts.c").write_text("\n".join(body))


# ------------------------------------------------------------ read font ----
# The reading face for answers and transcripts: Inter and Noto Sans CJK SC at
# 20 px with the GB2312 level-1 set. Too large for the app image, it lives in
# the "fonts" data partition (subtype 0x42) and is mapped at boot (readfont.cc).
#   header  "AFNT", u32 version (2: Latin advances in quarter pixels; 1: whole
#           pixels), u8 height, u8 ascent, u8 cjk ascent, u8 0,
#           u32 cjk count, u32 offsets of: ASCII glyphs (127 x 8 bytes),
#           ASCII bitmap (8-bit alpha), CJK glyphs (count x 12 bytes),
#           CJK bitmap (4-bit alpha), u32 total size
READ_SIZE = 20
READ_PARTITION = 0xD0000      # of 0x100000: behind it lie the portraits of the fishing game, and blocks of the store (firmware/partitions.csv)
# The pager face (0.5): 28 px, the full GB2312 set, for conversations, answers
# and messages in large type. It lives in the "pagerfont" partition (subtype
# 0x43), carved from the boot-animation partition, in the same format.
PAGER_SIZE = 28
PAGER_PARTITION = 0x2F0000


def gb2312_all() -> set[int]:
    """GB2312 punctuation, letters and both hanzi levels (6763 characters)."""
    chars: set[int] = set()
    for hi in list(range(0xA1, 0xAA)) + list(range(0xB0, 0xF8)):
        for lo in range(0xA1, 0xFF):
            try:
                chars.add(ord(bytes((hi, lo)).decode("gb2312")))
            except UnicodeDecodeError:
                pass
    return chars


def render_read_font(size: int = READ_SIZE, partition: int = READ_PARTITION, out_name: str = "readfont.bin",
                     latin_px: int = 18, latin_weight: int = 520, cjk_path: str = CJK_REGULAR,
                     charset=None, symbol_px: int = 15) -> None:
    import struct
    READ_SIZE = size
    READ_PARTITION = partition
    latin = inter(latin_px, latin_weight)
    cjk_face = ImageFont.truetype(cjk_path, READ_SIZE, index=CJK_FACE)
    ascent, descent = latin.getmetrics()
    c_ascent, c_descent = cjk_face.getmetrics()
    # One line box for both faces: Chinese sets the height.
    ascent = max(ascent, READ_SIZE)
    height = max(ascent + descent, READ_SIZE + 6)
    symbol_font = ImageFont.truetype(SYMBOL_FONT, symbol_px)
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
        advance = min(255, round(4 * face.getlength(ch)))   # quarter pixels (version 2)
        width = max(0, right - left)
        image = Image.new("L", (max(1, width), height), 0)
        if width and face is latin:
            image, left = glyph_unhinted(latin, ch, height, None, baseline=ascent)
            width = image.width
        elif width:
            ImageDraw.Draw(image).text((-left, ascent), ch, font=face, fill=255, anchor="ls")
        if width:
            ascii_glyphs.append((len(ascii_bitmap), width, advance, left))
            ascii_bitmap += bytes(pixels(image))
        else:
            ascii_glyphs.append((len(ascii_bitmap), 0, advance, 0))
    wanted = charset if charset is not None else source_characters() | gb2312_level1()
    codes = sorted(c for c in wanted if 126 < c <= 0xFFFF and cjk_face.getmask(chr(c)).getbbox() is not None)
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
    head = b"AFNT" + struct.pack("<IBBBxI", 2, height, ascent, ascent, len(cjk_glyphs))
    head += struct.pack("<IIIII", off_ascii, off_ascii_bitmap, off_cjk, off_cjk_bitmap, total)
    blob = head + body
    assert len(head) == head_size and len(blob) == total and total <= READ_PARTITION, (len(head), total)
    out = ROOT / "build" / out_name
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(blob)
    pack_fonts.pack_bin(out, out.with_name(out.stem + "-s3.bin"))      # for the ESP32-S3 boards
    # Preview: a sample paragraph.
    sample = "西湖位于浙江省杭州市西部，面积约 6.4 平方公里。ANet Card 2026"
    preview = Image.new("L", (300, height * 2 + 8), 0)
    d = ImageDraw.Draw(preview)
    d.text((4, 4), sample[:14], font=cjk_face, fill=255)
    d.text((4, 4 + height), sample[14:], font=cjk_face, fill=255)
    preview.save(PREVIEW / ("font_read.png" if out_name == "readfont.bin" else "font_pager.png"))
    print(f"{out_name} {total} bytes, {len(cjk_glyphs)} CJK glyphs, height {height}, ascent {ascent}")


# ------------------------------------------------------------------ icons ----
# Module icons as 8-bit alpha masks, drawn at 4x and downsampled for clean edges.
ICON_SIZE = 22
ICON_SCALE = 4


_unit = ICON_SCALE   # supersampled pixels per icon unit (22 units per icon)


def _icon_canvas(pixels: int = ICON_SIZE):
    global _unit
    _unit = ICON_SCALE * pixels / ICON_SIZE
    size = pixels * ICON_SCALE
    image = Image.new("L", (size, size), 0)
    return image, ImageDraw.Draw(image)


def _u(v):
    """Icon units: a 22-unit grid scaled to the supersampled canvas."""
    return round(v * _unit)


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


# ----------------------------------------------------- product icons (0.6) ----
# The card's own functions and states, also drawn at 44 px for the home screen.

def _poly(draw, points):
    draw.polygon([(_u(x), _u(y)) for x, y in points], fill=255)


def icon_message(d):
    _rrect(d, (2.5, 3.5, 19.5, 15.5), 4)
    _poly(d, [(6, 15), (6, 19.5), (10.5, 15)])


def icon_voice(d):
    _rrect(d, (2.5, 3.5, 19.5, 15.5), 4)
    _poly(d, [(6, 15), (6, 19.5), (10.5, 15)])
    for i, h in enumerate((3, 6, 4)):
        x = 8 + i * 3
        _line(d, [(x, 9.5 - h / 2), (x, 9.5 + h / 2)], width=1.6)


def icon_friends(d):
    _disc(d, (8, 7), 3.2)
    d.pieslice((_u(2), _u(11.5), _u(14), _u(23.5)), 180, 360, fill=255)
    _arc(d, (15.5, 7.5), 2.8, 0, 360, width=1.6)
    _arc(d, (16, 18.5), 5.0, 205, 335, width=1.6)


def icon_todo(d):
    _rrect(d, (3, 3, 19, 19), 3.5)
    _line(d, [(7, 11.5), (10, 14.5), (15.5, 8)], width=2.0)


def icon_ask(d):
    _rrect(d, (2.5, 4.5, 16.5, 16.5), 4)
    _poly(d, [(5.5, 16), (5.5, 20), (9.5, 16)])
    # A spark: the card answers.
    _poly(d, [(17.5, 1.5), (18.6, 4.4), (21.5, 5.5), (18.6, 6.6), (17.5, 9.5), (16.4, 6.6), (13.5, 5.5),
              (16.4, 4.4)])


def icon_today(d):
    _rrect(d, (2.5, 4.5, 19.5, 19.5), 3)
    _line(d, [(3, 9), (19, 9)], width=1.6)
    _line(d, [(7, 2.5), (7, 6)], width=1.8)
    _line(d, [(15, 2.5), (15, 6)], width=1.8)
    _rrect(d, (6.5, 12, 10.5, 16), 1, fill=True)


def icon_network(d):
    a, b, c = (5, 15.5), (11, 5), (17, 15.5)
    _line(d, [a, b], width=1.6)
    _line(d, [b, c], width=1.6)
    _line(d, [a, c], width=1.6)
    for p in (a, b, c):
        _disc(d, p, 3.0)


def icon_gear(d):
    cx, cy = 11, 11
    for i in range(8):
        ang = math.radians(i * 45 + 22.5)
        ca, sa = math.cos(ang), math.sin(ang)
        # A tooth: a square block from radius 6 to 9.6, 3.6 units wide.
        pts = []
        for r, t in ((5.5, -1.8), (9.6, -1.6), (9.6, 1.6), (5.5, 1.8)):
            pts.append((cx + r * ca - t * sa, cy + r * sa + t * ca))
        _poly(d, pts)
    _disc(d, (cx, cy), 7.0)
    r = 2.9
    d.ellipse((_u(cx - r), _u(cy - r), _u(cx + r), _u(cy + r)), fill=0)


def icon_update(d):
    _line(d, [(11, 2.5), (11, 13)], width=2.0)
    _line(d, [(6.5, 8.5), (11, 13), (15.5, 8.5)], width=2.0)
    _line(d, [(3.5, 14), (3.5, 19), (18.5, 19), (18.5, 14)], width=1.8)


def icon_cloud(d):
    _disc(d, (7.5, 12.5), 4.5)
    _disc(d, (12.5, 9.5), 5.5)
    _disc(d, (16.5, 13), 3.8)
    _rrect(d, (3, 12.5, 20, 17), 2, fill=True)
    # Three dots: processing.
    for i in range(3):
        cx = 7.5 + i * 3.5
        r = 1.1
        d.ellipse((_u(cx - r), _u(14.3 - r), _u(cx + r), _u(14.3 + r)), fill=0)


def icon_bell(d):
    d.pieslice((_u(4.5), _u(3), _u(17.5), _u(16)), 180, 360, fill=255)
    _rrect(d, (4.5, 9, 17.5, 16), 0.5, fill=True)
    _rrect(d, (2.5, 15, 19.5, 17.2), 1, fill=True)
    _disc(d, (11, 19), 1.8)


def icon_rec(d):
    _arc(d, (11, 11), 8.5, 0, 360, width=1.8)
    _disc(d, (11, 11), 4.6)


def icon_wifi_off(d):
    for r in (4, 8):
        _arc(d, (11, 17.5), r, 225, 315, width=1.8)
    _disc(d, (11, 17.5), 1.6)
    _line(d, [(3.5, 3.5), (18.5, 18.5)], width=1.8)


def icon_add(d):
    _arc(d, (11, 11), 8.5, 0, 360, width=1.8)
    _line(d, [(11, 6.5), (11, 15.5)], width=2.0)
    _line(d, [(6.5, 11), (15.5, 11)], width=2.0)


def icon_tap(d):
    # Two cards back to back, with the field between them.
    _rrect(d, (2, 5, 8, 19), 1.5)
    _rrect(d, (14, 3, 20, 17), 1.5)
    for r in (2.5, 5):
        _arc(d, (11, 11), r, 300, 420, width=1.4)
        _arc(d, (11, 11), r, 120, 240, width=1.4)


def icon_code(d):
    _rrect(d, (1.5, 5.5, 20.5, 16.5), 3)
    for i in range(4):
        _disc(d, (5.2 + i * 3.9, 11), 1.4)


PRODUCT_ICONS = [
    ("Message", icon_message), ("Voice", icon_voice), ("Friends", icon_friends), ("Todo", icon_todo),
    ("Ask", icon_ask), ("Today", icon_today), ("Network", icon_network), ("Gear", icon_gear),
    ("Update", icon_update), ("Cloud", icon_cloud), ("Bell", icon_bell), ("Rec", icon_rec),
    ("WifiOff", icon_wifi_off), ("Add", icon_add), ("Tap", icon_tap), ("Code", icon_code),
]
BIG_ICON_SIZE = 44

# Every icon is a Lucide icon (assets/lucide, ISC licence): one stroke family,
# the set morphicons uses. Name in firmware -> Lucide file.
LUCIDE_ICONS = [
    ("Display", "monitor"), ("Buttons", "gamepad-2"), ("Vibration", "vibrate"), ("Lights", "lightbulb"),
    ("Speaker", "volume-2"), ("Microphone", "mic"), ("Motion", "rotate-3d"), ("Battery", "battery-medium"),
    ("BatteryLow", "battery-low"), ("Storage", "hard-drive"), ("Nfc", "nfc"), ("Haptic", "hand"),
    ("Wifi", "wifi"), ("System", "cpu"), ("Refresh", "refresh-cw"), ("Summary", "file-text"),
    ("Gauge", "gauge"), ("List", "list"), ("Play", "play"), ("Moon", "moon"),
    ("Clock", "clock"), ("Language", "languages"), ("Check", "check"), ("Close", "x"),
    ("ChevronRight", "chevron-right"), ("Plus", "plus"), ("Radio", "radio"), ("Music", "music"),
    ("Waveform", "audio-waveform"), ("Bot", "bot"),
]
# The product icons, also at 44 px (kIconXxxBig) and as outlines for morphing.
PRODUCT_LUCIDE = [
    ("Message", "message-square"), ("Rec", "audio-lines"), ("Friends", "users"), ("Todo", "list-checks"),
    ("Ask", "sparkles"), ("Today", "calendar"), ("Network", "network"), ("Gear", "settings"),
    ("Update", "download"), ("Cloud", "cloud"), ("Bell", "bell"), ("WifiOff", "wifi-off"),
    ("Add", "user-plus"), ("Tap", "nfc"), ("Code", "rectangle-ellipsis"), ("Alarm", "alarm-clock"),
    ("Memory", "anet-memory"), ("Games", "gamepad-2"), ("Cartridge", "anet-cartridge"),      # those of anet- are ours, drawn in the same way
]
MORPH_POINTS = 32


def smiley_rgba(height: int):
    mark = Image.open(BRAND / "anet-smiley-dark.png").convert("RGBA")
    width = round(mark.width * height / mark.height)
    mark = mark.resize((width, height), Image.Resampling.LANCZOS)
    rgb, alpha = [], []
    for r, g, b, a in pixels(mark):
        rgb.append(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3))
        alpha.append(a)
    return width, rgb, alpha


def runs(b: bytes) -> bytes:
    """Runs of equal pixels: length, colour (gfx::ImageRuns)."""
    out, i = bytearray(), 0
    while i < len(b):
        n = 1
        while n < 255 and b[i + 2 * n:i + 2 * n + 2] == b[i:i + 2]:
            n += 1
        out += bytes([n]) + b[i:i + 2]
        i += 2 * n
    return bytes(out)


def render_icons() -> None:
    import lucide
    header = ["// Generated by tools/gen_assets.py. Do not edit.", "#pragma once", "#include <stdint.h>",
              f"#define ANET_ICON_SIZE {ICON_SIZE}", f"#define ANET_BIG_ICON_SIZE {BIG_ICON_SIZE}",
              f"#define ANET_MORPH_POINTS {MORPH_POINTS}", "#ifdef __cplusplus", 'extern "C" {', "#endif",
              "// An icon's strokes for morphing: subpaths of ANET_MORPH_POINTS points (x, y in",
              "// 1/8 units of Lucide's 24-unit grid), longest first; bit i of closed marks subpath i.",
              "typedef struct { uint8_t subpaths; uint8_t closed; const uint8_t* points; } anet_outline_t;"]
    body = ["// Generated by tools/gen_assets.py. Do not edit.", '#include "icons.h"', ""]
    every = LUCIDE_ICONS + PRODUCT_LUCIDE
    sheet = Image.new("L", (len(every) * (ICON_SIZE + 4), ICON_SIZE), 0)
    for index, (name, file) in enumerate(every):
        values = lucide.mask(file, ICON_SIZE, 2.0)
        small = Image.new("L", (ICON_SIZE, ICON_SIZE))
        small.putdata(values)
        sheet.paste(small, (index * (ICON_SIZE + 4), 0))
        header.append(f"extern const uint8_t kIcon{name}[{ICON_SIZE * ICON_SIZE}];")
        body.append(f"const uint8_t kIcon{name}[{ICON_SIZE * ICON_SIZE}] = {{{','.join(map(str, values))}}};")
    big_sheet = Image.new("L", (len(PRODUCT_LUCIDE) * (BIG_ICON_SIZE + 6), BIG_ICON_SIZE), 0)
    for index, (name, file) in enumerate(PRODUCT_LUCIDE):
        # Lucide's stroke of 2 units reads heavy at 44 px; 1.75 matches the
        # weight of the large type next to it.
        values = lucide.mask(file, BIG_ICON_SIZE, 1.75)
        big = Image.new("L", (BIG_ICON_SIZE, BIG_ICON_SIZE))
        big.putdata(values)
        big_sheet.paste(big, (index * (BIG_ICON_SIZE + 6), 0))
        n = BIG_ICON_SIZE * BIG_ICON_SIZE
        header.append(f"extern const uint8_t kIcon{name}Big[{n}];")
        body.append(f"const uint8_t kIcon{name}Big[{n}] = {{{','.join(map(str, values))}}};")
        subs = lucide.outline(file, MORPH_POINTS)
        flat = []
        closed = 0
        for k, (pts, is_closed) in enumerate(subs):
            closed |= (1 << k) if is_closed else 0
            for x, y in pts:
                flat += [max(0, min(255, round(x * 8))), max(0, min(255, round(y * 8)))]
        header.append(f"extern const anet_outline_t kOutline{name};")
        body.append(f"static const uint8_t kOutline{name}Points[{len(flat)}] = {{{','.join(map(str, flat))}}};")
        body.append(f"const anet_outline_t kOutline{name} = {{{len(subs)}, {closed}, kOutline{name}Points}};")
    big_sheet.resize((big_sheet.width * 2, big_sheet.height * 2), Image.Resampling.NEAREST).save(PREVIEW / "icons_big.png")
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


def render_pager_font() -> None:
    render_read_font(PAGER_SIZE, PAGER_PARTITION, "pagerfont.bin", latin_px=25, latin_weight=560,
                     charset=source_characters() | gb2312_all(), symbol_px=21)


def main() -> None:
    if "--pager" in sys.argv:
        PREVIEW.mkdir(parents=True, exist_ok=True)
        render_pager_font()
        return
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
        (OUT / f"{name}.runs").write_bytes(runs(to_rgb565_be(image)))
        print(f"{name}: {image.width}x{image.height}")
    render_fonts()
    render_read_font()
    render_pager_font()
    render_icons()
    print(f"fonts: {OUT / 'fonts.c'}")


if __name__ == "__main__":
    main()
