#include "gfx.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>

#include "hw.h"

namespace gfx {
namespace {

Color* frame = nullptr;
constexpr int kBandRows = 5;   // two LCD chunks (320 x 5 x 2 = 3200 bytes)
uint16_t band[kWidth * kBandRows];
int origin_x = 0;
int origin_y = 0;
Rect clip{0, 0, kWidth, kHeight};

// x / 255 for x in 0..65535 without a division (the C6 has no FPU and a slow divider).
inline uint32_t Div255(uint32_t x) { return (x + 1 + (x >> 8)) >> 8; }

inline Color Blend(Color fg, Color bg, uint32_t alpha) {
    if (alpha >= 255) return fg;
    if (alpha == 0) return bg;
    const uint32_t inverse = 255 - alpha;
    const uint32_t r = Div255(((fg >> 11) & 0x1F) * alpha + ((bg >> 11) & 0x1F) * inverse + 127);
    const uint32_t g = Div255(((fg >> 5) & 0x3F) * alpha + ((bg >> 5) & 0x3F) * inverse + 127);
    const uint32_t b = Div255((fg & 0x1F) * alpha + (bg & 0x1F) * inverse + 127);
    return static_cast<Color>((r << 11) | (g << 5) | b);
}

inline void Plot(int sx, int sy, Color color, uint32_t alpha) {
    if (sx < clip.x || sy < clip.y || sx >= clip.Right() || sy >= clip.Bottom()) return;
    Color& dst = frame[sy * kWidth + sx];
    dst = Blend(color, dst, alpha);
}

// Clips a rectangle given in page coordinates and returns it in screen pixels.
bool ToScreen(int& x, int& y, int& w, int& h) {
    x += origin_x;
    y += origin_y;
    const Rect r = Intersect({x, y, w, h}, clip);
    x = r.x;
    y = r.y;
    w = r.w;
    h = r.h;
    return !r.Empty();
}

// Anti-aliased quarter-circle coverage tables. The ESP32-C6 has no FPU: per-pixel
// sqrt in software made every rounded tile cost milliseconds. Small radii (the
// tiles, chips and dots of every page; at most 1.5 KB in all) are kept for good.
// Larger radii come and go with animations (the pairing ripples sweep 8..42 px):
// caching each for good leaked about 25 KB after one pairing, so they share a few
// least-recently-used slots, released by TrimCache() when the page changes.
constexpr int kMaxTableRadius = 64;
constexpr int kKeptRadius = 16;
constexpr int kLargeSlots = 4;
uint8_t* corner_tables[kKeptRadius + 1] = {};
struct LargeTable {
    int radius;
    uint8_t* table;
    uint32_t used;
};
LargeTable large_tables[kLargeSlots] = {};
uint32_t large_clock = 0;

uint8_t* BuildTable(int radius) {
    auto* table = static_cast<uint8_t*>(heap_caps_malloc(radius * radius, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!table) return nullptr;
    for (int dy = 0; dy < radius; ++dy) {
        for (int dx = 0; dx < radius; ++dx) {
            const float ex = radius - (dx + 0.5f);
            const float ey = radius - (dy + 0.5f);
            const float a = radius - std::sqrt(ex * ex + ey * ey) + 0.5f;
            table[dy * radius + dx] = a <= 0 ? 0 : a >= 1 ? 255 : static_cast<uint8_t>(a * 255);
        }
    }
    return table;
}

// The returned table stays valid until another radius above kKeptRadius has
// been requested kLargeSlots times (RoundOutline alternates two radii per
// pixel, which two slots already hold) or TrimCache() runs.
const uint8_t* CornerTable(int radius) {
    if (radius <= 0 || radius > kMaxTableRadius) return nullptr;
    if (radius <= kKeptRadius) {
        if (!corner_tables[radius]) corner_tables[radius] = BuildTable(radius);
        return corner_tables[radius];
    }
    LargeTable* victim = &large_tables[0];
    for (LargeTable& slot : large_tables) {
        if (slot.table && slot.radius == radius) {
            slot.used = ++large_clock;
            return slot.table;
        }
        if (!slot.table) victim = &slot;
        else if (victim->table && slot.used < victim->used) victim = &slot;
    }
    std::free(victim->table);
    victim->table = BuildTable(radius);
    victim->radius = radius;
    victim->used = ++large_clock;
    return victim->table;
}

// Coverage of a pixel against a rounded rectangle, 0..255.
uint32_t Coverage(int px, int py, int x, int y, int w, int h, int radius) {
    if (radius <= 0) return 255;
    int dx;
    int dy;
    if (px < x + radius) dx = px - x;
    else if (px >= x + w - radius) dx = x + w - 1 - px;
    else return 255;
    if (py < y + radius) dy = py - y;
    else if (py >= y + h - radius) dy = y + h - 1 - py;
    else return 255;
    if (dx < 0 || dy < 0) return 0;
    const uint8_t* table = CornerTable(radius);
    if (table) return table[dy * radius + dx];
    const float ex = radius - (dx + 0.5f);
    const float ey = radius - (dy + 0.5f);
    const float a = radius - std::sqrt(ex * ex + ey * ey) + 0.5f;
    return a <= 0 ? 0 : a >= 1 ? 255 : static_cast<uint32_t>(a * 255);
}

}  // namespace

Rect Union(const Rect& a, const Rect& b) {
    if (a.Empty()) return b;
    if (b.Empty()) return a;
    const int x0 = std::min(a.x, b.x);
    const int y0 = std::min(a.y, b.y);
    return {x0, y0, std::max(a.Right(), b.Right()) - x0, std::max(a.Bottom(), b.Bottom()) - y0};
}

Rect Intersect(const Rect& a, const Rect& b) {
    const int x0 = std::max(a.x, b.x);
    const int y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.Right(), b.Right());
    const int y1 = std::min(a.Bottom(), b.Bottom());
    return {x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

esp_err_t Init() {
    frame = static_cast<Color*>(
        heap_caps_malloc(kWidth * kHeight * sizeof(Color), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    return frame ? ESP_OK : ESP_ERR_NO_MEM;
}

Color* Framebuffer() { return frame; }

std::atomic<bool> trim_requested{false};

void TrimCache() { trim_requested.store(true); }

void ServiceCache() {
    if (!trim_requested.exchange(false)) return;
    for (LargeTable& slot : large_tables) {
        std::free(slot.table);
        slot = {};
    }
}

void SetOrigin(int x, int y) {
    origin_x = x;
    origin_y = y;
}

void SetClip(const Rect& r) { clip = Intersect(r, {0, 0, kWidth, kHeight}); }

Rect saved_clip = {0, 0, kWidth, kHeight};

void ClipLocal(const Rect& r) {
    saved_clip = clip;
    clip = Intersect(clip, {r.x + origin_x, r.y + origin_y, r.w, r.h});
}

void UnclipLocal() { clip = saved_clip; }

void ResetView() {
    origin_x = origin_y = 0;
    clip = {0, 0, kWidth, kHeight};
}

void Clear(Color color) { std::fill(frame, frame + kWidth * kHeight, color); }

void Fill(int x, int y, int w, int h, Color color) {
    if (!ToScreen(x, y, w, h)) return;
    for (int row = y; row < y + h; ++row) std::fill(frame + row * kWidth + x, frame + row * kWidth + x + w, color);
}

void RoundFill(int x, int y, int w, int h, int radius, Color color) {
    radius = std::max(0, std::min({radius, w / 2, h / 2}));
    if (radius == 0) {
        Fill(x, y, w, h, color);
        return;
    }
    // Middle band without corners.
    Fill(x, y + radius, w, h - 2 * radius, color);
    Fill(x + radius, y, w - 2 * radius, radius, color);
    Fill(x + radius, y + h - radius, w - 2 * radius, radius, color);
    const int corners[4][2] = {{x, y}, {x + w - radius, y}, {x, y + h - radius}, {x + w - radius, y + h - radius}};
    for (const auto& corner : corners) {
        for (int py = corner[1]; py < corner[1] + radius; ++py) {
            for (int px = corner[0]; px < corner[0] + radius; ++px) {
                const uint32_t a = Coverage(px, py, x, y, w, h, radius);
                if (a) Plot(px + origin_x, py + origin_y, color, a);
            }
        }
    }
}

void RoundOutline(int x, int y, int w, int h, int radius, Color color) {
    radius = std::max(0, std::min({radius, w / 2, h / 2}));
    for (int py = y; py < y + h; ++py) {
        const bool edge_row = py < y + radius + 1 || py >= y + h - radius - 1;
        for (int px = x; px < x + w; ++px) {
            if (!edge_row && px > x && px < x + w - 1) {
                px = x + w - 2;
                continue;
            }
            const uint32_t outer = Coverage(px, py, x, y, w, h, radius);
            const uint32_t inner = Coverage(px, py, x + 1, y + 1, w - 2, h - 2, std::max(0, radius - 1));
            const bool inside_inner = px > x && px < x + w - 1 && py > y && py < y + h - 1;
            const uint32_t a = inside_inner ? (outer > inner ? outer - inner : 0) : outer;
            if (a) Plot(px + origin_x, py + origin_y, color, a);
        }
    }
}

void Outline(int x, int y, int w, int h, Color color) {
    Fill(x, y, w, 1, color);
    Fill(x, y + h - 1, w, 1, color);
    Fill(x, y, 1, h, color);
    Fill(x + w - 1, y, 1, h, color);
}

void Pixel(int x, int y, Color color) { Plot(x + origin_x, y + origin_y, color, 255); }

void Disc(int cx, int cy, int radius, Color color) { RoundFill(cx - radius, cy - radius, 2 * radius + 1, 2 * radius + 1, radius, color); }

void Line(int x0, int y0, int x1, int y1, Color color) {
    const int dx = std::abs(x1 - x0);
    const int dy = -std::abs(y1 - y0);
    const int sx = x0 < x1 ? 1 : -1;
    const int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (true) {
        Pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

namespace {

// Decodes one UTF-8 sequence; malformed bytes come back as U+FFFD.
uint32_t NextCodePoint(const char*& p) {
    const auto b0 = static_cast<uint8_t>(*p++);
    if (b0 < 0x80) return b0;
    int extra = b0 >= 0xF0 ? 3 : b0 >= 0xE0 ? 2 : b0 >= 0xC0 ? 1 : 0;
    uint32_t code = extra == 3 ? (b0 & 0x07) : extra == 2 ? (b0 & 0x0F) : (b0 & 0x1F);
    if (extra == 0) return 0xFFFD;
    while (extra--) {
        const auto b = static_cast<uint8_t>(*p);
        if ((b & 0xC0) != 0x80) return 0xFFFD;
        code = (code << 6) | (b & 0x3F);
        ++p;
    }
    return code;
}

const anet_cjk_glyph_t* FindCjk(const anet_cjk_font_t* cjk, uint32_t code) {
    if (!cjk || code > 0xFFFF) return nullptr;
    int lo = 0;
    int hi = cjk->count - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const uint16_t c = cjk->glyphs[mid].code;
        if (c == code) return &cjk->glyphs[mid];
        if (c < code) lo = mid + 1;
        else hi = mid - 1;
    }
    return nullptr;
}

// Advance of a code point that has no glyph: a narrow gap, so missing
// characters stay visible as spacing instead of collapsing the line.
int MissingAdvance(const anet_font_t& font) { return font.height / 2; }

int Advance(const anet_font_t& font, uint32_t code) {
    if (code <= 126) return font.glyphs[code].advance;
    const anet_cjk_glyph_t* glyph = FindCjk(font.cjk, code);
    return glyph ? glyph->advance : MissingAdvance(font);
}

void DrawCjk(const anet_font_t& font, const anet_cjk_glyph_t& glyph, int x, int y, Color color) {
    // Baseline shared with the Latin glyphs of the same font.
    const int gx = x + glyph.left + origin_x;
    const int gy = y + font.ascent - glyph.top + origin_y;
    if (gx + glyph.width < clip.x || gx >= clip.Right() || gy + glyph.height < clip.y || gy >= clip.Bottom()) return;
    const uint8_t* bitmap = font.cjk->bitmap + glyph.offset;
    const int stride = (glyph.width + 1) / 2;
    for (int row = 0; row < glyph.height; ++row) {
        const uint8_t* line = bitmap + row * stride;
        for (int col = 0; col < glyph.width; ++col) {
            const uint8_t nibble = (col & 1) ? (line[col >> 1] & 0x0F) : (line[col >> 1] >> 4);
            if (nibble) Plot(gx + col, gy + row, color, nibble * 17u);
        }
    }
}

}  // namespace

int Text(const anet_font_t& font, int x, int y, const char* text, Color color) {
    const int start = x;
    for (const char* p = text; *p;) {
        const uint32_t code = NextCodePoint(p);
        if (code > 126) {
            const anet_cjk_glyph_t* glyph = FindCjk(font.cjk, code);
            if (glyph) {
                DrawCjk(font, *glyph, x, y, color);
                x += glyph->advance;
            } else {
                x += MissingAdvance(font);
            }
            continue;
        }
        const anet_glyph_t& glyph = font.glyphs[code];
        const uint8_t* bitmap = font.bitmap + glyph.offset;
        const int gx = x + glyph.left + origin_x;
        const int gy = y + origin_y;
        if (gx + glyph.width >= clip.x && gx < clip.Right() && gy + font.height >= clip.y && gy < clip.Bottom()) {
            for (int row = 0; row < font.height; ++row) {
                for (int col = 0; col < glyph.width; ++col) {
                    const uint8_t alpha = bitmap[row * glyph.width + col];
                    if (alpha) Plot(gx + col, gy + row, color, alpha);
                }
            }
        }
        x += glyph.advance;
    }
    return x - start;
}

int TextWidth(const anet_font_t& font, const char* text) {
    int width = 0;
    for (const char* p = text; *p;) width += Advance(font, NextCodePoint(p));
    return width;
}

int TextFit(const anet_font_t& font, int x, int y, const char* text, int max_width, Color color) {
    if (TextWidth(font, text) <= max_width) return Text(font, x, y, text, color);
    // Cut at a code point boundary and end with an ellipsis.
    const char* ellipsis = "\xE2\x80\xA6";
    const int budget = max_width - TextWidth(font, ellipsis);
    char buffer[160];
    size_t used = 0;
    int width = 0;
    for (const char* p = text; *p && used + 5 < sizeof(buffer);) {
        const char* begin = p;
        const int advance = Advance(font, NextCodePoint(p));
        if (width + advance > budget) break;
        width += advance;
        while (begin < p) buffer[used++] = *begin++;
    }
    std::memcpy(buffer + used, ellipsis, 4);
    return Text(font, x, y, buffer, color);
}

int TextWrap(const anet_font_t& font, int x, int y, int width, const char* text, Color color, int max_lines,
             int line_height) {
    // Breaks at any code point (Chinese has no spaces); a newline forces a break.
    int lines = 0;
    const char* p = text;
    char buffer[160];
    while (*p && lines < max_lines) {
        size_t used = 0;
        int w = 0;
        const char* line_end = p;
        while (*line_end && *line_end != '\n') {
            const char* begin = line_end;
            const char* probe = line_end;
            const int advance = Advance(font, NextCodePoint(probe));
            if (w + advance > width || used + (probe - begin) + 4 >= sizeof(buffer)) break;
            w += advance;
            while (begin < probe) buffer[used++] = *begin++;
            line_end = probe;
        }
        buffer[used] = '\0';
        const bool last = lines == max_lines - 1;
        if (last && *line_end && *line_end != '\n') {
            TextFit(font, x, y + lines * line_height, p, width, color);
        } else {
            Text(font, x, y + lines * line_height, buffer, color);
        }
        ++lines;
        p = *line_end == '\n' ? line_end + 1 : line_end;
        if (line_end == p && *p && *p != '\n' && used == 0) break;  // a glyph wider than the line
    }
    return lines;
}

namespace {

bool NoLineStart(uint32_t c) {
    switch (c) {
        case ',': case '.': case ';': case ':': case '!': case '?': case ')': case ']': case '}':
        case 0xFF0C: case 0x3002: case 0x3001: case 0xFF1B: case 0xFF1A: case 0xFF1F: case 0xFF01:
        case 0xFF09: case 0x300B: case 0x300D: case 0x300F: case 0x3011: case 0x3015: case 0x201D:
        case 0x2019: case 0x2026: case 0x00B7: case 0xFF05:
            return true;
        default:
            return false;
    }
}

}  // namespace

int Wrap(const anet_font_t& font, int width, const char* text, Span* lines, int max_lines) {
    int count = 0;
    const char* p = text;
    while (*p && count < max_lines) {
        while (*p == ' ') ++p;
        const char* begin = p;
        int w = 0;
        while (*p && *p != '\n') {
            const char* probe = p;
            const uint32_t code = NextCodePoint(probe);
            const int advance = Advance(font, code);
            if (w + advance > width && p != begin) {
                if (NoLineStart(code)) p = probe;   // hang the punctuation
                break;
            }
            w += advance;
            p = probe;
        }
        lines[count++] = {static_cast<uint16_t>(begin - text), static_cast<uint16_t>(p - text)};
        if (*p == '\n') ++p;
    }
    return count;
}

int TextSpan(const anet_font_t& font, int x, int y, const char* text, const Span& line, Color color) {
    char buffer[192];
    const size_t n = std::min<size_t>(line.end - line.begin, sizeof(buffer) - 1);
    std::memcpy(buffer, text + line.begin, n);
    buffer[n] = '\0';
    return Text(font, x, y, buffer, color);
}

void TextCentered(const anet_font_t& font, int center_x, int y, const char* text, Color color) {
    Text(font, center_x - TextWidth(font, text) / 2, y, text, color);
}

void TextRight(const anet_font_t& font, int right_x, int y, const char* text, Color color) {
    Text(font, right_x - TextWidth(font, text), y, text, color);
}

void Blit(int x, int y, int w, int h, const Color* pixels) {
    int sx = x;
    int sy = y;
    int sw = w;
    int sh = h;
    if (!ToScreen(sx, sy, sw, sh)) return;
    const int col0 = sx - (x + origin_x);
    const int row0 = sy - (y + origin_y);
    for (int row = 0; row < sh; ++row) {
        std::memcpy(frame + (sy + row) * kWidth + sx, pixels + (row0 + row) * w + col0, sw * sizeof(Color));
    }
}

void Mask(int x, int y, int w, int h, const uint8_t* alpha, Color color) {
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const uint8_t a = alpha[row * w + col];
            if (a) Plot(x + col + origin_x, y + row + origin_y, color, a);
        }
    }
}

void ImageAlpha(int x, int y, int w, int h, const uint16_t* rgb, const uint8_t* alpha) {
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const uint8_t a = alpha[row * w + col];
            if (a) Plot(x + col + origin_x, y + row + origin_y, rgb[row * w + col], a);
        }
    }
}

void Image(int x, int y, int w, int h, const uint8_t* pixels_be) {
    for (int row = 0; row < h; ++row) {
        const int sy = y + row + origin_y;
        if (sy < clip.y || sy >= clip.Bottom()) continue;
        for (int col = 0; col < w; ++col) {
            const int sx = x + col + origin_x;
            if (sx < clip.x || sx >= clip.Right()) continue;
            const uint8_t* p = pixels_be + 2 * (row * w + col);
            frame[sy * kWidth + sx] = static_cast<Color>((p[0] << 8) | p[1]);
        }
    }
}

void InvertRounded(int x, int y, int w, int h, int radius) {
    radius = std::max(0, std::min({radius, w / 2, h / 2}));
    const Rect area = Intersect({x, y, w, h}, clip);
    for (int py = area.y; py < area.Bottom(); ++py) {
        for (int px = area.x; px < area.Right(); ++px) {
            const uint32_t a = Coverage(px, py, x, y, w, h, radius);
            if (!a) continue;
            Color& c = frame[py * kWidth + px];
            const int r8 = ((c >> 11) & 0x1F) << 3;
            const int g8 = ((c >> 5) & 0x3F) << 2;
            const int b8 = (c & 0x1F) << 3;
            // Coloured pixels (signal red, status colours) keep their colour.
            if (std::abs(r8 - g8) > 24 || std::abs(r8 - b8) > 24 || std::abs(g8 - b8) > 24) continue;
            const int luma = (r8 * 77 + g8 * 150 + b8 * 29) >> 8;
            const auto v = static_cast<uint8_t>(255 - luma);
            const Color inverted = Rgb(v, v, v);
            c = Blend(inverted, c, a);
        }
    }
}

void Dim(uint8_t amount) {
    if (!amount) return;
    const uint32_t keep = 256 - amount;
    for (int i = 0; i < kWidth * kHeight; ++i) {
        const uint32_t c = frame[i];
        const uint32_t r = (((c >> 11) & 0x1F) * keep) >> 8;
        const uint32_t g = (((c >> 5) & 0x3F) * keep) >> 8;
        const uint32_t b = ((c & 0x1F) * keep) >> 8;
        frame[i] = static_cast<Color>((r << 11) | (g << 5) | b);
    }
}

esp_err_t FlushRect(const Rect& rect) {
    const Rect r = Intersect(rect, {0, 0, kWidth, kHeight});
    if (r.Empty()) return ESP_OK;
    esp_err_t result = hw::DisplayBegin(r.x, r.y, r.w, r.h);
    if (result != ESP_OK) return result;
    const int rows_per_band = std::max(1, std::min(kBandRows, (kWidth * kBandRows) / r.w));
    for (int top = r.y; top < r.Bottom() && result == ESP_OK; top += rows_per_band) {
        const int rows = std::min(rows_per_band, r.Bottom() - top);
        for (int row = 0; row < rows; ++row) {
            const Color* src = frame + (top + row) * kWidth + r.x;
            uint16_t* dst = band + row * r.w;
            for (int col = 0; col < r.w; ++col) dst[col] = __builtin_bswap16(src[col]);
        }
        result = hw::DisplayStream(band, static_cast<size_t>(rows) * r.w * 2);
    }
    const esp_err_t end = hw::DisplayEnd();
    return result != ESP_OK ? result : end;
}

esp_err_t Flush() { return FlushRect({0, 0, kWidth, kHeight}); }

}  // namespace gfx
