// Morphing icons; see morph.h.
#include "morph.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>

namespace morph {

namespace {

constexpr int kN = ANET_MORPH_POINTS;
constexpr int kMaxSize = 48;   // the large icons are 44 px
constexpr int kMaxSubpaths = 8;

// The coverage buffer exists only while something morphs (2.3 KB of RAM the
// hub's TLS cycle needs the rest of the time); icons at rest are drawn from
// their prebuilt masks.
uint8_t* coverage = nullptr;
int users = 0;

bool Acquire() {
    if (!coverage) coverage = static_cast<uint8_t*>(heap_caps_malloc(kMaxSize * kMaxSize, MALLOC_CAP_8BIT));
    if (coverage) ++users;
    return coverage != nullptr;
}

void Release() {
    if (users > 0 && --users == 0) {
        heap_caps_free(coverage);
        coverage = nullptr;
    }
}

struct Pt {
    int x, y;   // 1/16 pixel
};

uint32_t Isqrt(uint32_t v) {
    uint32_t r = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

// A round-capped segment into the coverage buffer (max with what is there).
void Capsule(Pt a, Pt b, int radius, int size) {
    const int dx = b.x - a.x, dy = b.y - a.y;
    const int len2 = dx * dx + dy * dy;
    const int len = static_cast<int>(Isqrt(static_cast<uint32_t>(len2)));
    const int reach = radius + 16;
    const int x0 = std::max(0, (std::min(a.x, b.x) - reach) >> 4);
    const int x1 = std::min(size - 1, (std::max(a.x, b.x) + reach) >> 4);
    const int y0 = std::max(0, (std::min(a.y, b.y) - reach) >> 4);
    const int y1 = std::min(size - 1, (std::max(a.y, b.y) + reach) >> 4);
    const int inner = std::max(0, radius - 8);
    const int inner2 = inner * inner;
    const int outer2 = (radius + 8) * (radius + 8);
    for (int py = y0; py <= y1; ++py) {
        const int cy = py * 16 + 8;
        uint8_t* row = coverage + py * size;
        for (int px = x0; px <= x1; ++px) {
            const int cx = px * 16 + 8;
            const int wx = cx - a.x, wy = cy - a.y;
            int d2;
            const int dot = wx * dx + wy * dy;
            if (len == 0 || dot <= 0) {
                d2 = wx * wx + wy * wy;
            } else if (dot >= len2) {
                const int ex = cx - b.x, ey = cy - b.y;
                d2 = ex * ex + ey * ey;
            } else {
                const int d = std::abs(wx * dy - wy * dx) / len;
                d2 = d * d;
            }
            if (d2 >= outer2) continue;
            uint8_t c = 255;
            if (d2 > inner2) {
                const int d = static_cast<int>(Isqrt(static_cast<uint32_t>(d2)));
                c = static_cast<uint8_t>(std::clamp((radius + 8 - d) * 255 / 16, 0, 255));
            }
            if (c > row[px]) row[px] = c;
        }
    }
}

void Stroke(const Pt* pts, bool closed, int radius, int size) {
    for (int i = 0; i + 1 < kN; ++i) Capsule(pts[i], pts[i + 1], radius, size);
    if (closed) Capsule(pts[kN - 1], pts[0], radius, size);
}

Pt Point(const anet_outline_t& icon, int sub, int i, int size) {
    const uint8_t* p = icon.points + (sub * kN + i) * 2;
    // 1/8 grid unit -> 1/16 pixel: p / 8 * size / 24 * 16 = p * size / 12.
    return {p[0] * size / 12, p[1] * size / 12};
}

Pt Centroid(const anet_outline_t& icon, int sub, int size) {
    int sx = 0, sy = 0;
    for (int i = 0; i < kN; ++i) {
        const Pt p = Point(icon, sub, i, size);
        sx += p.x;
        sy += p.y;
    }
    return {sx / kN, sy / kN};
}

bool Closed(const anet_outline_t& icon, int sub) { return sub < icon.subpaths && ((icon.closed >> sub) & 1); }

int Radius(int size, float stroke) { return std::max(8, static_cast<int>(stroke * size * 16 / 24 / 2)); }

void Begin(int size) { std::memset(coverage, 0, size * size); }

}  // namespace

void Draw(const anet_outline_t& icon, int x, int y, int size, float stroke, gfx::Color color) {
    size = std::min(size, kMaxSize);
    if (!Acquire()) return;
    Begin(size);
    const int radius = Radius(size, stroke);
    Pt pts[kN];
    for (int s = 0; s < icon.subpaths; ++s) {
        for (int i = 0; i < kN; ++i) pts[i] = Point(icon, s, i, size);
        Stroke(pts, Closed(icon, s), radius, size);
    }
    gfx::Mask(x, y, size, size, coverage, color);
    Release();
}

void Morph::Set(const anet_outline_t* icon) {
    if (from_) Release();
    from_ = nullptr;
    to_ = icon;
    x_ = 1.0f;
    v_ = 0.0f;
}

void Morph::To(const anet_outline_t* icon) {
    if (!to_) {
        Set(icon);
        return;
    }
    if (icon == to_) return;
    // Without memory for the buffer the icon simply changes.
    if (!from_ && !Acquire()) {
        to_ = icon;
        return;
    }
    // Restart from the shape last aimed at; the velocity carries over.
    from_ = to_;
    to_ = icon;
    x_ = 0.0f;
    v_ = std::clamp(v_, -14.0f, 14.0f);
    Plan();
}

void Morph::Plan() {
    const int pairs = std::min<int>(std::min(from_->subpaths, to_->subpaths), kMaxSubpaths);
    constexpr int kSize = 24;   // planning works in the grid; any scale will do
    for (int s = 0; s < pairs; ++s) {
        const bool closed = Closed(*from_, s) && Closed(*to_, s);
        int64_t best = INT64_MAX;
        offset_[s] = 0;
        reverse_[s] = false;
        for (int dir = 0; dir < 2; ++dir) {
            for (int off = 0; off < (closed ? kN : 1); ++off) {
                int64_t cost = 0;
                for (int i = 0; i < kN && cost < best; ++i) {
                    const int j = closed ? (dir ? (off - i + kN) % kN : (off + i) % kN) : (dir ? kN - 1 - i : i);
                    const Pt a = Point(*from_, s, i, kSize), b = Point(*to_, s, j, kSize);
                    cost += static_cast<int64_t>(a.x - b.x) * (a.x - b.x) + static_cast<int64_t>(a.y - b.y) * (a.y - b.y);
                }
                if (cost < best) {
                    best = cost;
                    offset_[s] = static_cast<uint8_t>(off);
                    reverse_[s] = dir == 1;
                }
            }
        }
    }
}

bool Morph::Step(float dt) {
    if (!from_) return false;
    // morphicons "snappy": x'' = k (1 - x) - c x', semi-implicit Euler at
    // 1/240 s steps.
    constexpr float kK = 420.0f, kC = 30.0f, kH = 1.0f / 240.0f;
    const int steps = std::clamp(static_cast<int>(dt / kH) + 1, 1, 32);
    const float h = dt / steps;
    for (int i = 0; i < steps; ++i) {
        v_ += (kK * (1.0f - x_) - kC * v_) * h;
        x_ += v_ * h;
    }
    if (std::abs(1.0f - x_) < 0.002f && std::abs(v_) < 0.05f) {
        Release();
        from_ = nullptr;
        x_ = 1.0f;
        v_ = 0.0f;
    }
    return true;
}

void Morph::Draw(int x, int y, int size, float stroke, gfx::Color color) const {
    if (!to_ || !from_ || !coverage) return;   // at rest the caller draws the icon's mask
    size = std::min(size, kMaxSize);
    Begin(size);
    const int radius = Radius(size, stroke);
    const int t = static_cast<int>(x_ * 256.0f);   // may overshoot a little
    const int count = std::min<int>(std::max(from_->subpaths, to_->subpaths), kMaxSubpaths);
    Pt pts[kN];
    for (int s = 0; s < count; ++s) {
        const bool has_a = s < from_->subpaths, has_b = s < to_->subpaths;
        // A piece without a partner grows from (or shrinks to) its own centre.
        const Pt ca = has_a ? Centroid(*from_, s, size) : Centroid(*to_, s, size);
        const Pt cb = has_b ? Centroid(*to_, s, size) : ca;
        for (int i = 0; i < kN; ++i) {
            Pt a = ca, b = cb;
            if (has_a && has_b) {
                const bool closed = Closed(*from_, s) && Closed(*to_, s);
                const int j = closed ? (reverse_[s] ? (offset_[s] - i + kN) % kN : (offset_[s] + i) % kN)
                                     : (reverse_[s] ? kN - 1 - i : i);
                a = Point(*from_, s, i, size);
                b = Point(*to_, s, j, size);
            } else if (has_a) {
                a = Point(*from_, s, i, size);
            } else {
                b = Point(*to_, s, i, size);
            }
            pts[i] = {a.x + (b.x - a.x) * t / 256, a.y + (b.y - a.y) * t / 256};
        }
        const bool closed = has_a && has_b ? Closed(*from_, s) && Closed(*to_, s)
                                            : has_a ? Closed(*from_, s) : Closed(*to_, s);
        Stroke(pts, closed, radius, size);
    }
    gfx::Mask(x, y, size, size, coverage, color);
}

}  // namespace morph
