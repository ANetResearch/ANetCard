#include "gfx.h"

#include <esp_attr.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <utility>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>

#include "diag.h"
#include "hw.h"

namespace gfx {
namespace {

Color* frame = nullptr;
constexpr int kBandRows = 5;   // two LCD chunks (320 x 5 x 2 = 3200 bytes)
DRAM_ATTR uint16_t band[kWidth * kBandRows];      // read by the core that feeds the panel: inside, not in the slower memory
int origin_x = 0;
int origin_y = 0;
int shear_q8 = 0;   // SetShear
int shear_y = 0;

// Horizontal shift of screen row sy under the current shear.
inline int Shear(int sy) { return shear_q8 ? ((shear_y - sy) * shear_q8) / 256 : 0; }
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
#if CONFIG_SPIRAM      // outside: the 110 KB inside are needed by the radio, by DMA and by the stacks
    frame = static_cast<Color*>(heap_caps_aligned_alloc(64, kWidth * kHeight * sizeof(Color), MALLOC_CAP_SPIRAM));
#else
    frame = static_cast<Color*>(heap_caps_malloc(kWidth * kHeight * sizeof(Color), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
#endif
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

namespace {
uint32_t Isqrt(uint32_t v) {
    uint32_t root = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= root + bit) {
            v -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return root;
}
}  // namespace

void Ring(int cx, int cy, int radius, Color color) {
    // Anti-aliased one-pixel circle (Wu): one octant in integers, mirrored.
    if (radius <= 0 || radius > 250) return;
    const int ox = cx + origin_x, oy = cy + origin_y;
    const uint32_t r2 = static_cast<uint32_t>(radius * radius);
    auto put = [&](int a, int b, uint32_t alpha) {
        if (!alpha) return;
        Plot(ox + a, oy + b, color, alpha);
        Plot(ox - a, oy + b, color, alpha);
        Plot(ox + a, oy - b, color, alpha);
        Plot(ox - a, oy - b, color, alpha);
        if (a == b) return;
        Plot(ox + b, oy + a, color, alpha);
        Plot(ox - b, oy + a, color, alpha);
        Plot(ox + b, oy - a, color, alpha);
        Plot(ox - b, oy - a, color, alpha);
    };
    for (int x = 0;; ++x) {
        const uint32_t y8 = Isqrt((r2 - static_cast<uint32_t>(x * x)) << 16);   // y, 8 fractional bits
        const int y = static_cast<int>(y8 >> 8);
        if (x > y) break;
        const uint32_t frac = y8 & 0xff;
        put(x, y, 255 - frac);
        if (x < y) put(x, y + 1, frac);
    }
}

void Disc(int cx, int cy, int radius, Color color) { RoundFill(cx - radius, cy - radius, 2 * radius + 1, 2 * radius + 1, radius, color); }

void SetShear(int per_row_q8, int y_ref) {
    shear_q8 = per_row_q8;
    shear_y = y_ref + origin_y;
}

void Slant(int x, int y, int w, int h, int skew, Color color) {
    if (w <= 0 || h <= 0) return;
    const int sx0 = x + origin_x;
    const int sy0 = y + origin_y;
    for (int row = 0; row < h; ++row) {
        const int sy = sy0 + row;
        if (sy < clip.y || sy >= clip.Bottom()) continue;
        // Left edge at this row's vertical centre, in 1/256 px.
        const int shift = h > 1 ? (skew * 256 * (2 * (h - 1 - row) + 1)) / (2 * h) : 0;
        const int left = sx0 * 256 + shift;
        const int right = left + w * 256;
        const int full_l = (left + 255) >> 8;   // first fully covered pixel
        const int full_r = right >> 8;          // one past the last fully covered pixel
        Color* line = frame + sy * kWidth;
        const int a = std::max(full_l, clip.x), b = std::min(full_r, clip.Right());
        if (a < b) std::fill(line + a, line + b, color);
        // Partly covered pixels at both ends.
        const int lp = left >> 8;
        if (lp < full_l && lp >= clip.x && lp < clip.Right()) Plot(lp, sy, color, static_cast<uint32_t>(full_l * 256 - left) * 255 / 256);
        if ((right & 255) && full_r >= clip.x && full_r < clip.Right()) Plot(full_r, sy, color, static_cast<uint32_t>(right & 255) * 255 / 256);
    }
}

void Triangle(int x0, int y0, int x1, int y1, int x2, int y2, Color color) {
    // Sort by y.
    if (y1 < y0) { std::swap(x0, x1); std::swap(y0, y1); }
    if (y2 < y0) { std::swap(x0, x2); std::swap(y0, y2); }
    if (y2 < y1) { std::swap(x1, x2); std::swap(y1, y2); }
    if (y2 == y0) return;
    for (int y = y0; y <= y2; ++y) {
        // Long edge 0-2 and the short edge of this half.
        const int xa = x0 + (x2 - x0) * (y - y0) / (y2 - y0);
        int xb;
        if (y < y1) xb = y1 == y0 ? x1 : x0 + (x1 - x0) * (y - y0) / (y1 - y0);
        else xb = y2 == y1 ? x1 : x1 + (x2 - x1) * (y - y1) / (y2 - y1);
        const int l = std::min(xa, xb), r = std::max(xa, xb);
        Fill(l, y, r - l + 1, 1, color);
    }
}

void Halftone(int x, int y, int w, int h, int step, int radius, Color color) {
    step = std::max(2, step);
    for (int row = 0, gy = y; gy < y + h; gy += step, ++row) {
        for (int gx = x + ((row & 1) ? step / 2 : 0); gx < x + w; gx += step) {
            if (radius <= 0) Pixel(gx, gy, color);
            else Fill(gx - radius / 2, gy - radius / 2, radius, radius, color);
        }
    }
}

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

bool FindCjk(const anet_cjk_font_t* cjk, uint32_t code, anet_cjk_glyph_t* out) {
    if (!cjk || code > 0xFFFF) return false;
    int lo = 0;
    int hi = cjk->count - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const uint16_t c = cjk->codes ? cjk->codes[mid] : cjk->glyphs[mid].code;
        if (c == code) {
            if (!cjk->codes) { *out = cjk->glyphs[mid]; return true; }
            *out = cjk->glyphs[cjk->picks[2 * mid]];
            out->code = c;
            out->offset = cjk->blocks[mid / 16];
            for (int i = mid & ~15; i < mid; ++i) out->offset += cjk->picks[2 * i + 1];
            return true;
        }
        if (c < code) lo = mid + 1;
        else hi = mid - 1;
    }
    return false;
}

// Advance of a code point that has no glyph: a narrow gap, so missing
// characters stay visible as spacing instead of collapsing the line.
int MissingAdvance(const anet_font_t& font) { return font.height / 2; }

// Advances are measured in quarter pixels: Latin glyph tables store them so
// (Inter's widths are fractional; rounding each glyph to whole pixels made
// uneven gaps), and glyphs are placed at the rounded running position.
int Advance(const anet_font_t& font, uint32_t code) {
    if (code <= 126) return font.glyphs[code].advance;
    anet_cjk_glyph_t glyph;
    return 4 * (FindCjk(font.cjk, code, &glyph) ? glyph.advance : MissingAdvance(font));
}

int QuarterToPixels(int q) { return (q + 2) >> 2; }

// Packed glyphs (tools/pack_fonts.py): every pixel is coded with the probabilities of its surroundings, rANS with a state of 23 bits.
void Unpack(const uint8_t* p, const uint16_t* model, int width, int height, uint8_t* out) {
    static constexpr uint8_t kLevel[16] = {0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2};
    uint8_t above[66] = {}, row[66];      // levels, with one empty pixel at either side
    uint32_t x = static_cast<uint32_t>(p[0]) << 16 | p[1] << 8 | p[2];
    p += 3;
    const int stride = (width + 1) / 2;
    std::memset(out, 0, stride * height);
    for (int y = 0; y < height; ++y, out += stride) {
        row[0] = 0;
        for (int c = 0; c < width; ++c) {
            const uint16_t* start = model + 17 * (row[c] + 3 * above[c + 1] + 9 * above[c + 2] + 27 * above[c]);
            const uint32_t low = x & 4095;
            int v = 0;
            while (start[v + 1] <= low) ++v;
            x = (start[v + 1] - start[v]) * (x >> 12) + low - start[v];
            while (x < 1u << 15) x = x << 8 | *p++;
            row[c + 1] = kLevel[v];
            out[c >> 1] |= c & 1 ? v : v << 4;
        }
        row[width + 1] = 0;
        std::memcpy(above, row, width + 2);
    }
}
#if CONFIG_IDF_TARGET_ESP32C6
// No external memory: one glyph at a time, unpacked for every drawing.
const uint8_t* Unpacked(const anet_cjk_font_t& font, const anet_cjk_glyph_t& glyph) {
    static uint8_t memory[384];              // the largest of the program's fonts is 26 by 26 pixels, 338 bytes
    if (glyph.width > 64 || (glyph.width + 1u) / 2 * glyph.height > sizeof(memory)) return nullptr;
    Unpack(font.bitmap + glyph.offset, font.model, glyph.width, glyph.height, memory);
    return memory;
}
#else
// The glyphs used last stay unpacked: a page draws the same ones in every picture.
const uint8_t* Unpacked(const anet_cjk_font_t& font, const anet_cjk_glyph_t& glyph) {
    constexpr int kSets = 64, kWays = 3, kSize = 512;
    struct Place { const uint8_t* packed; uint32_t used; };
    static Place places[kSets][kWays];
    static uint8_t* memory = nullptr;
    static uint32_t clock = 0;
    if (glyph.width > 64 || (glyph.width + 1) / 2 * glyph.height > kSize) return nullptr;
    if (!memory) memory = static_cast<uint8_t*>(heap_caps_malloc(kSets * kWays * kSize, MALLOC_CAP_SPIRAM));
    if (!memory) return nullptr;
    const uint8_t* const packed = font.bitmap + glyph.offset;
    const int set = (glyph.code * 31u + glyph.height * 7u + (reinterpret_cast<uintptr_t>(&font) >> 3)) % kSets;
    int oldest = 0;
    for (int i = 0; i < kWays; ++i) {
        if (places[set][i].packed == packed) { places[set][i].used = ++clock; return memory + (set * kWays + i) * kSize; }
        if (places[set][i].used < places[set][oldest].used) oldest = i;
    }
    uint8_t* out = memory + (set * kWays + oldest) * kSize;
    places[set][oldest] = {packed, ++clock};
    Unpack(packed, font.model, glyph.width, glyph.height, out);
    return out;
}

#endif

void DrawCjk(const anet_font_t& font, const anet_cjk_glyph_t& glyph, int x, int y, Color color) {
    // Baseline shared with the Latin glyphs of the same font.
    const int gx = x + glyph.left + origin_x;
    const int gy = y + font.ascent - glyph.top + origin_y;
    if (gx + glyph.width < clip.x || gx >= clip.Right() || gy + glyph.height < clip.y || gy >= clip.Bottom()) return;
    const uint8_t* bitmap = font.cjk->model ? Unpacked(*font.cjk, glyph) : font.cjk->bitmap + glyph.offset;
    if (!bitmap) return;
    const int stride = (glyph.width + 1) / 2;
    for (int row = 0; row < glyph.height; ++row) {
        const uint8_t* line = bitmap + row * stride;
        const int dx = Shear(gy + row);
        for (int col = 0; col < glyph.width; ++col) {
            const uint8_t nibble = (col & 1) ? (line[col >> 1] & 0x0F) : (line[col >> 1] >> 4);
            if (nibble) Plot(gx + col + dx, gy + row, color, nibble * 17u);
        }
    }
}

}  // namespace

int Text(const anet_font_t& font, int x0, int y, const char* text, Color color) {
    int q = 0;   // running position, quarter pixels
    for (const char* p = text; *p;) {
        const uint32_t code = NextCodePoint(p);
        const int x = x0 + QuarterToPixels(q);
        if (code > 126) {
            anet_cjk_glyph_t glyph;
            if (FindCjk(font.cjk, code, &glyph)) {
                DrawCjk(font, glyph, x, y, color);
                q += 4 * glyph.advance;
            } else {
                diag::Glyph(code);   // drawn as a gap: the journal says which character
                q += 4 * MissingAdvance(font);
            }
            continue;
        }
        const anet_glyph_t& glyph = font.glyphs[code];
        const uint8_t* bitmap = font.bitmap + glyph.offset;
        const int gx = x + glyph.left + origin_x;
        const int gy = y + origin_y;
        if (gx + glyph.width >= clip.x && gx < clip.Right() && gy + font.height >= clip.y && gy < clip.Bottom()) {
            for (int row = 0; row < font.height; ++row) {
                const int dx = Shear(gy + row);
                for (int col = 0; col < glyph.width; ++col) {
                    const uint8_t alpha = bitmap[row * glyph.width + col];
                    if (alpha) Plot(gx + col + dx, gy + row, color, alpha);
                }
            }
        }
        q += glyph.advance;
    }
    return QuarterToPixels(q);
}

int TextWidth(const anet_font_t& font, const char* text) {
    int width = 0;
    for (const char* p = text; *p;) width += Advance(font, NextCodePoint(p));
    return QuarterToPixels(width);
}

int TextFit(const anet_font_t& font, int x, int y, const char* text, int max_width, Color color) {
    if (TextWidth(font, text) <= max_width) return Text(font, x, y, text, color);
    // Cut at a code point boundary and end with an ellipsis.
    const char* ellipsis = "\xE2\x80\xA6";
    const int budget = 4 * (max_width - TextWidth(font, ellipsis));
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
    // The lines of Wrap; the last one ends with an ellipsis when text remains.
    Span spans[12];
    const int n = Wrap(font, width, text, spans, std::min(max_lines, 12));
    for (int i = 0; i < n; ++i) {
        const char* rest = text + spans[i].end;
        while (*rest == ' ' || *rest == '\n') ++rest;
        if (i == n - 1 && *rest && n == max_lines) {
            TextFit(font, x, y + i * line_height, text + spans[i].begin, width, color);
        } else {
            TextSpan(font, x, y + i * line_height, text, spans[i], color);
        }
    }
    return n;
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

// Latin letters, digits and punctuation join into words that are not split;
// Chinese breaks between any two characters.
static bool WordChar(uint32_t c) { return c > ' ' && c <= 126; }

int Wrap(const anet_font_t& font, int width, const char* text, Span* lines, int max_lines) {
    int count = 0;
    const char* p = text;
    while (*p && count < max_lines) {
        while (*p == ' ') ++p;
        const char* begin = p;
        const char* soft = nullptr;   // the last place before p where the line may end
        uint32_t prev = 0;
        int w = 0;
        while (*p && *p != '\n') {
            const char* probe = p;
            const uint32_t code = NextCodePoint(probe);
            if (p != begin && !(WordChar(code) && WordChar(prev))) soft = p;
            const int advance = Advance(font, code);
            if (w + advance > 4 * width && p != begin) {
                if (NoLineStart(code)) p = probe;                                   // hang the punctuation
                else if (WordChar(code) && WordChar(prev) && soft) p = soft;        // keep the word whole
                break;
            }
            w += advance;
            prev = code;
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

namespace {

// Bilinear scaling of a w x h source to dw x dh; pixel(i) is source pixel i.
template <typename Pixel>
void Scale(int x, int y, int dw, int dh, int w, int h, Pixel pixel) {
    if (dw <= 0 || dh <= 0) return;
    const int32_t step_x = (w << 16) / dw, step_y = (h << 16) / dh;
    for (int row = 0; row < dh; ++row) {
        const int sy = y + row + origin_y;
        if (sy < clip.y || sy >= clip.Bottom()) continue;
        int32_t fy = row * step_y + step_y / 2 - 32768;
        if (fy < 0) fy = 0;
        const int y0 = std::min(h - 1, static_cast<int>(fy >> 16));
        const int y1 = std::min(h - 1, y0 + 1);
        const uint32_t wy = (fy >> 11) & 31;   // 5-bit weights keep the products in 32 bits
        Color* line = frame + sy * kWidth;
        for (int col = 0; col < dw; ++col) {
            const int sx = x + col + origin_x;
            if (sx < clip.x || sx >= clip.Right()) continue;
            int32_t fx = col * step_x + step_x / 2 - 32768;
            if (fx < 0) fx = 0;
            const int x0 = std::min(w - 1, static_cast<int>(fx >> 16));
            const int x1 = std::min(w - 1, x0 + 1);
            const uint32_t wx = (fx >> 11) & 31;
            const uint32_t c00 = pixel(y0 * w + x0), c01 = pixel(y0 * w + x1);
            const uint32_t c10 = pixel(y1 * w + x0), c11 = pixel(y1 * w + x1);
            if (c00 == c01 && c00 == c10 && c00 == c11) {
                line[sx] = static_cast<Color>(c00);
                continue;
            }
            // Spread RGB565 so the three channels interpolate in one word.
            auto spread = [](uint32_t c) { return (c | (c << 16)) & 0x07E0F81Fu; };
            const uint32_t a = spread(c00), b = spread(c01), c = spread(c10), d = spread(c11);
            const uint32_t top = (a * (32 - wx) + b * wx) >> 5 & 0x07E0F81Fu;
            const uint32_t bottom = (c * (32 - wx) + d * wx) >> 5 & 0x07E0F81Fu;
            const uint32_t mix = (top * (32 - wy) + bottom * wy) >> 5 & 0x07E0F81Fu;
            line[sx] = static_cast<Color>(mix | (mix >> 16));
        }
    }
}

}  // namespace

void BlitScaled(int x, int y, int dw, int dh, const Color* pixels, int w, int h) {
    if (dw == w && dh == h) {
        Blit(x, y, w, h, pixels);
        return;
    }
    Scale(x, y, dw, dh, w, h, [pixels](int i) { return pixels[i]; });
}

void BlitIndexed(int x, int y, int w, int h, const uint8_t* index, const Color* palette) {
    int sx = x;
    int sy = y;
    int sw = w;
    int sh = h;
    if (!ToScreen(sx, sy, sw, sh)) return;
    const int col0 = sx - (x + origin_x);
    const int row0 = sy - (y + origin_y);
    for (int row = 0; row < sh; ++row) {
        Color* out = frame + (sy + row) * kWidth + sx;
        const uint8_t* in = index + (row0 + row) * w + col0;
        for (int col = 0; col < sw; ++col) out[col] = palette[in[col]];
    }
}

void BlitScaledIndexed(int x, int y, int dw, int dh, const uint8_t* index, const Color* palette, int w, int h) {
    if (dw == w && dh == h) {
        BlitIndexed(x, y, w, h, index, palette);
        return;
    }
    Scale(x, y, dw, dh, w, h, [index, palette](int i) { return palette[index[i]]; });
}

void Mask(int x, int y, int w, int h, const uint8_t* alpha, Color color) {
    for (int row = 0; row < h; ++row) {
        const int sy = y + row + origin_y;
        const int dx = Shear(sy);
        for (int col = 0; col < w; ++col) {
            const uint8_t a = alpha[row * w + col];
            if (a) Plot(x + col + origin_x + dx, sy, color, a);
        }
    }
}

void MaskScaled(int x, int y, int dw, int dh, const uint8_t* alpha, int w, int h, Color color) {
    if (dw <= 0 || dh <= 0) return;
    // 16.16 source steps; sample at pixel centres.
    const int32_t step_x = (w << 16) / dw, step_y = (h << 16) / dh;
    for (int row = 0; row < dh; ++row) {
        const int sy = y + row + origin_y;
        if (sy < clip.y || sy >= clip.Bottom()) continue;
        const int dx = Shear(sy);
        int32_t fy = row * step_y + step_y / 2 - 32768;
        if (fy < 0) fy = 0;
        const int y0 = std::min(h - 1, static_cast<int>(fy >> 16));
        const int y1 = std::min(h - 1, y0 + 1);
        const uint32_t wy = (fy >> 8) & 255;
        for (int col = 0; col < dw; ++col) {
            int32_t fx = col * step_x + step_x / 2 - 32768;
            if (fx < 0) fx = 0;
            const int x0 = std::min(w - 1, static_cast<int>(fx >> 16));
            const int x1 = std::min(w - 1, x0 + 1);
            const uint32_t wx = (fx >> 8) & 255;
            const uint32_t top = alpha[y0 * w + x0] * (256 - wx) + alpha[y0 * w + x1] * wx;
            const uint32_t bottom = alpha[y1 * w + x0] * (256 - wx) + alpha[y1 * w + x1] * wx;
            const uint32_t a = (top * (256 - wy) + bottom * wy) >> 16;
            if (a) Plot(x + col + origin_x + dx, sy, color, std::min<uint32_t>(a, 255));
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

// Runs of equal pixels over the lines' ends: length (1 to 255), colour (big endian).
void ImageRuns(int x, int y, int w, int h, const uint8_t* runs) {
    int left = 0;
    Color c = 0;
    for (int row = 0; row < h; ++row) {
        const int sy = y + row + origin_y;
        for (int col = 0; col < w; ++col, --left) {
            if (!left) { left = runs[0]; c = static_cast<Color>((runs[1] << 8) | runs[2]); runs += 3; }
            const int sx = x + col + origin_x;
            if (sy >= clip.y && sy < clip.Bottom() && sx >= clip.x && sx < clip.Right()) frame[sy * kWidth + sx] = c;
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

namespace {
esp_err_t Send(const Color* from, const Rect& r) {
    esp_err_t result = hw::DisplayBegin(r.x, r.y, r.w, r.h);
    if (result != ESP_OK) return result;
    const int rows_per_band = std::max(1, std::min(kBandRows, (kWidth * kBandRows) / r.w));
    for (int top = r.y; top < r.Bottom() && result == ESP_OK; top += rows_per_band) {
        const int rows = std::min(rows_per_band, r.Bottom() - top);
        for (int row = 0; row < rows; ++row) {
            const Color* src = from + (top + row) * kWidth + r.x;
            uint16_t* dst = band + row * r.w;
            for (int col = 0; col < r.w; ++col) dst[col] = __builtin_bswap16(src[col]);
        }
        result = hw::DisplayStream(band, static_cast<size_t>(rows) * r.w * 2);
    }
    const esp_err_t end = hw::DisplayEnd();
    return result != ESP_OK ? result : end;
}

#if CONFIG_SPIRAM
// Two pictures: while one is on its way to the panel, the next one is drawn into the other. The sending task mostly waits for DMA. It runs on
// the core of the interface, where the interrupt of the SPI driver is served too: transactions queued on one core and finished on the other
// have crashed in the bus lock of the driver (IDF 6.1).
Color* spare = nullptr;
bool overlap = false, turn = false;
TaskHandle_t sender = nullptr;
SemaphoreHandle_t idle = nullptr;      // nothing is on its way
struct { const Color* from; Rect rect; esp_err_t result; } job{};
void SendTask(void*) {
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        job.result = Send(job.from, job.rect);
        xSemaphoreGive(idle);
    }
}
#endif
}  // namespace

#if CONFIG_SPIRAM
void Overlap(bool on) {
    if (on && !sender) {
        if (!spare) spare = static_cast<Color*>(heap_caps_aligned_alloc(64, kWidth * kHeight * sizeof(Color), MALLOC_CAP_SPIRAM));
        if (!idle && (idle = xSemaphoreCreateBinary())) xSemaphoreGive(idle);
        if (!spare || !idle || xTaskCreatePinnedToCore(SendTask, "gfx_send", 3072, nullptr, 6, &sender, 1) != pdPASS) return;
    }
    if (overlap && !on) { xSemaphoreTake(idle, portMAX_DELAY); xSemaphoreGive(idle); }
    overlap = on;
    turn = false;
}
void NextFrame() {
    if (overlap && turn) std::swap(frame, spare);      // the other one has arrived: FlushRect waited for it
    turn = false;
}
#else
void Overlap(bool) {}
namespace { void (*before_frame)() = nullptr; }
void BeforeFrame(void (*wait)()) { before_frame = wait; }
void NextFrame() { if (before_frame) before_frame(); }
#endif

esp_err_t FlushRect(const Rect& rect) {
    const Rect r = Intersect(rect, {0, 0, kWidth, kHeight});
    if (r.Empty()) return ESP_OK;
#if CONFIG_SPIRAM
    if (overlap) {
        xSemaphoreTake(idle, portMAX_DELAY);
        const esp_err_t before = job.result;      // a failure is told one picture later; the caller then sends everything again
        job = {frame, r, ESP_OK};
        turn = true;
        xTaskNotifyGive(sender);
        return before;
    }
#endif
    return Send(frame, r);
}

esp_err_t Flush() { return FlushRect({0, 0, kWidth, kHeight}); }

}  // namespace gfx
