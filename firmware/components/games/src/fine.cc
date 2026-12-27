#include "games/fine.h"
#include "games/portrait.h"

#include <algorithm>
#include <cmath>

namespace games {
namespace {
#ifdef GAMES_WIDEST
constexpr int kWidest = GAMES_WIDEST;                                    // a page can be wider than the display
#else
constexpr int kWidest = 320;
#endif
constexpr int kSub = 4;                                                  // so many lines are looked at in each row; sideways the edge is exact
inline uint32_t Toward(uint32_t a, uint32_t b, int k) { return (((a & 0xff00ff) * (256 - k) + (b & 0xff00ff) * k) >> 8 & 0xff00ff) | (((a & 0xff00) * (256 - k) + (b & 0xff00) * k) >> 8 & 0xff00); }      // k of 256
inline uint32_t Times(uint32_t c, int k) { return ((c & 0xff00ff) * k >> 8 & 0xff00ff) | ((c & 0xff00) * k >> 8 & 0xff00); }
}  // namespace

void Fine::Add(Pen& p, const float* xy, int n, uint32_t c, const Light& l, bool tag, float rim, float deep) {
    if (shapes_ >= kShapes || points_ + n > kPoints || n < 3) return;
    float area = 0; for (int i = 0; i < n; ++i) { const int j = (i + 1) % n; area += xy[2 * i] * xy[2 * j + 1] - xy[2 * j] * xy[2 * i + 1]; } if (std::fabs(area) < 0.02f) return;
    Shape& s = shape_[shapes_]; s = Shape{}; s.c = c & 0xffffff; s.add = 0; s.mul = 1; s.light = l; s.rim = static_cast<int16_t>(rim > 0 ? rim + 2 : 0); s.deep = static_cast<int16_t>(deep + 2); s.at = static_cast<uint16_t>(points_); s.n = static_cast<uint16_t>(n); s.top = 1e9f; s.bottom = -1e9f;
    for (int i = 0; i < n; ++i) {      // kept clockwise on the display: from the top forwards is the right flank, backwards the left one
        const int k = area > 0 ? i : n - 1 - i; point_[points_ + i] = {xy[2 * k], xy[2 * k + 1]}; const float y = xy[2 * k + 1]; if (y < s.top) s.top = y, s.first = static_cast<uint16_t>(i); s.bottom = std::max(s.bottom, y);
    }
    s.y0 = static_cast<int16_t>(std::floor(s.top)); s.y1 = static_cast<int16_t>(std::ceil(s.bottom));
    if (s.bottom <= 0 || s.top >= unit * p.h) return; points_ += n; ++shapes_; last_ = 1 << 20; if (!tag) return;
    for (int y = std::max(0, static_cast<int>(s.top) / unit); y < p.h && y * unit < s.bottom; ++y) {
        float a = 1e9f, b = -1e9f, l1, r1; for (int k = 0; k < unit * kSub; ++k) if (Flanks(s, y * unit + (k + 0.5f) / kSub, &l1, &r1)) a = std::min(a, l1), b = std::max(b, r1); if (b < a) continue;
        const int x0 = std::max(0, static_cast<int>(std::floor(a / unit))), x1 = std::min(p.w, static_cast<int>(std::floor(b / unit)) + 1); for (int x = x0; x < x1; ++x) { uint32_t& v = p.data[y * p.w + x]; v = (v & 0xffffff) | kFineTag; }
    }
    s.l = s.r = Flank{};
}
// The rows come from the top, so each flank is followed edge by edge, and divided only once for each of them.
void Fine::Follow(const Shape& s, Flank* f, int way, float y) const {
    const Point* p = point_ + s.at; const int n = s.n; auto at = [&](int i) -> const Point& { i = s.first + way * i; return p[i < 0 ? i + n : i >= n ? i - n : i]; };
    do { if (++f->i >= n) { f->to = 1e9f; return; } f->to = at(f->i + 1 >= n ? (f->i + 1) % n : f->i + 1).y; } while (f->to < y);
    const Point &a = at(f->i), &b = at((f->i + 1) % n); const float h = b.y - a.y; f->x = a.x; f->y = a.y; f->k = h > 1e-6f ? (b.x - a.x) / h : 0;
}
// Where the line at y cuts the shape.
bool Fine::Flanks(const Shape& s, float y, float* left, float* right) const {
    if (y <= s.top || y >= s.bottom) return false; if (s.l.i < 0 || y > s.l.to) Follow(s, &s.l, -1, y); if (s.r.i < 0 || y > s.r.to) Follow(s, &s.r, 1, y);
    *left = s.l.x + (y - s.l.y) * s.l.k; *right = s.r.x + (y - s.r.y) * s.r.k; return *right > *left;
}
void Fine::Wash(uint32_t c, float k) { const int q = static_cast<int>(std::clamp(k, 0.0f, 1.0f) * 256); for (int i = 0; i < shapes_; ++i) shape_[i].mul *= 1 - q / 256.0f, shape_[i].add = Toward(shape_[i].add, c & 0xffffff, q); }
void Fine::Shift(int dx, int dy) {
    for (int i = 0; i < points_; ++i) point_[i].x += dx, point_[i].y += dy; for (int i = 0; i < shapes_; ++i) { Shape& s = shape_[i]; s.top += dy; s.bottom += dy; s.y0 += dy; s.y1 += dy; s.light.y0 += dy; s.light.y1 += dy; s.light.x0 += dx; s.light.x1 += dx; } last_ = 1 << 20;
}
void Fine::Row(int y, uint32_t* row, int w, int dx) const {
    if (y < last_) for (int i = 0; i < shapes_; ++i) shape_[i].l = shape_[i].r = Flank{}; last_ = y; constexpr int kWide = kWidest; static int16_t step[kWide + 2]; w = std::min(w, kWide);
    for (int i = 0; i < shapes_; ++i) {
        const Shape& s = shape_[i]; if (y >= s.y1 || y < s.y0) continue;
        // where both edges run steeply through the whole row, one line in its middle says as much as four
        const bool steep = y > s.top && y + 1 < s.bottom && s.l.i >= 0 && s.r.i >= 0 && y + 1 <= s.l.to && y + 1 <= s.r.to && y >= s.l.y && y >= s.r.y && std::fabs(s.l.k) < 0.6f && std::fabs(s.r.k) < 0.6f; const int lines = steep ? 1 : kSub, bits = steep ? 8 : 6, full = 1 << bits;
        // Each line enters the row somewhere and leaves it somewhere. What it covers of a pixel is the sum of all steps up to there: a part in the pixel where it enters, the rest in the next one.
        int from = w, in = 0, out = w, to = 0, n = 0; for (int k = 0; k < lines; ++k) {
            float a, b; if (!Flanks(s, y + (steep ? 0.5f : (k + 0.5f) * (1.0f / kSub)), &a, &b)) continue; const int A = std::clamp(static_cast<int>((a + dx) * full), 0, w * full), B = std::clamp(static_cast<int>((b + dx) * full), 0, w * full); if (B <= A) continue; ++n;
            const int ia = A >> bits, fa = A & (full - 1), ib = B >> bits, fb = B & (full - 1); step[ia] += full - fa; step[ia + 1] += fa; step[ib] -= full - fb; step[ib + 1] -= fb; from = std::min(from, ia); in = std::max(in, ia + 1); out = std::min(out, ib); to = std::max(to, ib + 1);
        }
        if (!n) continue; if (n < lines || out < in) in = out = to;      // the middle is covered whole when all lines are there
        const Light& l = s.light; float g = s.mul; if (l.dim_y < 1) g *= l.dim_y + (1 - l.dim_y) * std::clamp((y - l.y0) / (l.y1 - l.y0 + 0.01f), 0.0f, 1.0f);
        const bool side = l.dim_x < 1 && s.c; const int gain = static_cast<int>(g * 256); uint32_t c = (s.c ? Times(s.c, gain) : 0) + s.add; auto lit = [&](int x) { c = Times(s.c, static_cast<int>(gain * (l.dim_x + (1 - l.dim_x) * std::clamp((x - dx - l.x0) / (l.x1 - l.x0 + 0.01f), 0.0f, 1.0f)))) + s.add; };
        int sum = 0; auto edge = [&](int x, int end) { for (; x < end; ++x) { sum += step[x]; step[x] = 0; if (x >= w || sum <= 0) continue; if (side && !(x & 7)) lit(x); row[x] = sum >= 255 ? c : Toward(row[x], c, sum); } };
        if (side) lit(from); edge(from, in); if (out > in) { sum += step[in]; step[in] = 0; if (s.rim && y >= s.y0 + s.deep && y < s.y1 - s.deep && out - in > 2 * s.rim) std::fill(row + in, row + in + s.rim, c), std::fill(row + out - s.rim, row + out, c); else if (side) for (int x = in; x < out; ++x) { if (!(x & 7)) lit(x); row[x] = c; } else std::fill(row + in, row + out, c); } edge(std::max(in, out), to + 1);
    }
}
void DisplayRow(const Pen& p, int y, uint32_t* to) {
    const int u = p.fine ? p.fine->unit : 2; const uint32_t* s = p.data + y / u * p.w; bool fine = false, face = false; auto plain = [&](int x) { for (int k = 0; k < u; ++k) to[u * x + k] = s[x] & 0xffffff; };
    for (int x = 0; x < p.w; ++x) plain(x), fine |= IsFine(s[x]), face |= IsFace(s[x]);
    if (face && u == 2) { uint32_t row[128]; if (FaceRow(face_at.who, y - 2 * face_at.y, row)) for (int x = 0; x < p.w; ++x) if (const int i = 2 * (x - face_at.x); IsFace(s[x]) && i >= 0 && i < 128) to[2 * x] = row[i], to[2 * x + 1] = row[i + 1]; }
    if (!fine || !p.fine) return;
    p.fine->Row(y - p.fine_y, to, u * p.w, p.fine_x); for (int x = 0; x < p.w; ++x) if (!IsFine(s[x])) plain(x);
}
}  // namespace games
