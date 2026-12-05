#include "gfx.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>

#include "hw.h"

namespace gfx {
namespace {

Color* frame = nullptr;
constexpr int kBandRows = 16;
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

// Anti-aliased quarter-circle coverage, one table per radius, computed once.
// The ESP32-C6 has no FPU: per-pixel sqrt in software made every rounded
// tile cost milliseconds.
constexpr int kMaxTableRadius = 64;
uint8_t* corner_tables[kMaxTableRadius + 1] = {};

const uint8_t* CornerTable(int radius) {
    if (radius <= 0 || radius > kMaxTableRadius) return nullptr;
    if (!corner_tables[radius]) {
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
        corner_tables[radius] = table;
    }
    return corner_tables[radius];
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

void SetOrigin(int x, int y) {
    origin_x = x;
    origin_y = y;
}

void SetClip(const Rect& r) { clip = Intersect(r, {0, 0, kWidth, kHeight}); }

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

int Text(const anet_font_t& font, int x, int y, const char* text, Color color) {
    const int start = x;
    for (const char* p = text; *p; ++p) {
        const auto code = static_cast<uint8_t>(*p);
        if (code > 126) continue;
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
    for (const char* p = text; *p; ++p) {
        const auto code = static_cast<uint8_t>(*p);
        if (code <= 126) width += font.glyphs[code].advance;
    }
    return width;
}

void TextCentered(const anet_font_t& font, int center_x, int y, const char* text, Color color) {
    Text(font, center_x - TextWidth(font, text) / 2, y, text, color);
}

void TextRight(const anet_font_t& font, int right_x, int y, const char* text, Color color) {
    Text(font, right_x - TextWidth(font, text), y, text, color);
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
