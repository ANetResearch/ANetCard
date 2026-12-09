// Host implementation of the parts of firmware/main/gfx.h that the avatar
// renderer and its test use: a 320 x 172 RGB565 framebuffer with origin and
// clip, Fill and Mask. Blending is the same as in gfx.cc.
#include <algorithm>

#include "gfx.h"

namespace gfx_stats {
uint64_t mask_zero = 0, mask_full = 0, mask_partial = 0, fill_pixels = 0, mask_calls = 0, fill_calls = 0;
}

namespace gfx {
namespace {

Color frame[kWidth * kHeight];
int origin_x = 0;
int origin_y = 0;
Rect clip{0, 0, kWidth, kHeight};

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

}  // namespace

Rect Intersect(const Rect& a, const Rect& b) {
    const int x0 = std::max(a.x, b.x);
    const int y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.Right(), b.Right());
    const int y1 = std::min(a.Bottom(), b.Bottom());
    return {x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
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
    ++gfx_stats::fill_calls;
    if (!ToScreen(x, y, w, h)) return;
    gfx_stats::fill_pixels += static_cast<uint64_t>(w) * h;
    for (int row = y; row < y + h; ++row) std::fill(frame + row * kWidth + x, frame + row * kWidth + x + w, color);
}

void Mask(int x, int y, int w, int h, const uint8_t* alpha, Color color) {
    ++gfx_stats::mask_calls;
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const uint8_t a = alpha[row * w + col];
            if (a == 0) ++gfx_stats::mask_zero;
            else if (a == 255) ++gfx_stats::mask_full;
            else ++gfx_stats::mask_partial;
            if (a) Plot(x + col + origin_x, y + row + origin_y, color, a);
        }
    }
}

}  // namespace gfx
