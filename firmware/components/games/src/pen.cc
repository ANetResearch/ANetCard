#include "games/pen.h"

#include <cstdlib>
#if ESP_PLATFORM
#include <esp_heap_caps.h>
#endif

namespace games {

Pen::Pen(int w_, int h_) : w(w_), h(h_) {
    const size_t bytes = static_cast<size_t>(w) * h * 4;
#if ESP_PLATFORM
    data = static_cast<uint32_t*>(heap_caps_aligned_calloc(16, 1, bytes, MALLOC_CAP_SPIRAM));
    if (!data) data = static_cast<uint32_t*>(heap_caps_calloc(1, bytes, MALLOC_CAP_8BIT));
#else
    data = static_cast<uint32_t*>(std::calloc(1, bytes));
#endif
}
Pen::~Pen() { if (own_) std::free(data); }

void Pen::RectInt(int x0, int y0, int x1, int y1, uint32_t v) {
    if (x1 <= x0) return;
    for (int j = y0; j < y1; ++j) { uint32_t* p = data + j * w; for (int i = x0; i < x1; ++i) p[i] = v; }
}
void Pen::Line(num ax, num ay, num bx, num by, uint32_t c, int t) {
    int x0 = Round(ax), y0 = Round(ay); const int x1 = Round(bx), y1 = Round(by);
    const int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    for (int e = dx + dy;;) {
        if (t == 1) Dot(x0, y0, c); else Rect(x0, y0, t, t, c);
        if (x0 == x1 && y0 == y1) break;
        const int f = 2 * e;
        if (f >= dy) { e += dy; x0 += sx; }
        if (f <= dx) { e += dx; y0 += sy; }
    }
}
void Pen::Veil(num x, num y, num rw, num rh, uint32_t c, int k) {
    // (x + i + y + j + k) & 1 cuts the sum, the dot cuts each place
    for (int j = 0; j < rh; ++j) for (int i = 0; i < rw; ++i) if (Cut(x + i + y + j + k) & 1) Dot(x + i, y + j, c);
}
void Pen::Disc(num x, num y, num r, uint32_t c) {
    for (int j = -Ceil(r); j <= r; ++j) { const int q = Floor(std::sqrt(std::max(0.0, r * r - j * j)) + 0.35); if (std::abs(j) <= r) Rect(x - q, y + j, 2 * q + 1, 1, c); }
}
void Pen::Ring(num x, num y, num r, uint32_t c, num a, num b) {
    const int n = Ceil(r * 7);
    for (int i = 0; i <= n; ++i) { const num t = a + (b - a) * i / n; Dot(Round(x + std::cos(t) * r), Round(y + std::sin(t) * r), c); }
}
void Pen::Draw(const Art& a, num ax, num ay, const Inks& inks, bool flip) {
    const int x = Round(ax), y = Round(ay);
    for (int j = 0; j < a.h; ++j) {
        if (y + j < 0 || y + j >= h) continue;
        const char* row = a.rows[j]; const int n = static_cast<int>(std::strlen(row)); uint32_t* p = data + (y + j) * w;
        for (int i = 0; i < n; ++i) { const uint32_t c = inks.Raw(row[flip ? n - 1 - i : i]); if (c && x + i >= 0 && x + i < w) p[x + i] = c; }
    }
}
void Pen::Lay(const Pen& s, int x, int y) {
    for (int j = 0; j < s.h; ++j) { if (y + j < 0 || y + j >= h) continue; for (int i = 0; i < s.w; ++i) if (const uint32_t c = s.data[j * s.w + i]; c && x + i >= 0 && x + i < w) data[(y + j) * w + x + i] = c; }
}

}  // namespace games
