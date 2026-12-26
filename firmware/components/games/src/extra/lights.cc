// "Lights out": it is late, and in this street everybody is still awake. A at a window puts its light out and lights those next to it that were dark, and the other way round
// (left, right, above, below). When the whole house is dark it sleeps, and the next one comes. The moon is the clock; every sleeping house turns it back a
// little. All houses can be solved: each has been made by walking backwards from sleep.
#include "base.h"

namespace games {
using namespace extra;
const Meta kLightsMeta = {"lights", "Lights out", "熄灯", "{n} houses", "{n} 栋", 0.97f, Meta::kCross, false, false, false};

namespace lights_ {
constexpr fl kNight = 80; constexpr int WW = 15, HH = 13, GY = 78;
struct House { int8_t c = 0, r = 0; uint32_t on = 0, way = 0, who = 0; };      // way: the windows still to be pressed

uint32_t Around(int c, int r, int at) { const int x = at % c, y = at / c; uint32_t m = 1u << at; if (x) m |= 1u << (at - 1); if (x < c - 1) m |= 1u << (at + 1); if (y) m |= 1u << (at - c); if (y < r - 1) m |= 1u << (at + c); return m; }

// a window, 11 x 9 inside; who lives there
void Window(Pen& p, int x, int y, int who, bool on, fl t, fl since, const Tones& L) {
    const uint32_t dark = 0x1d2233, lamp = who % 3 == 0 ? 0xffd993 : who % 3 == 1 ? 0xffc98a : 0xf6e3b8, wall = on ? lamp : dark; p.Rect(x - 1, y - 1, 13, 11, Tint(L.back, 0x0c0b0e, 0.35f)); p.Rect(x, y, 11, 9, wall);
    const uint32_t ink = on ? 0x5a3440 : 0x141826, mid = on ? Tint(lamp, 0x8d3751, 0.45f) : 0x181d2d; const int k = static_cast<int>(t * 4);
    switch (who % 8) {
        case 0: p.Rect(x + 1, y + 5, 4, 4, mid); p.Rect(x + 2, y + 2, 3, 3, ink); p.Rect(x + 6, y + 5, 3, 2, on ? 0xfbf9f6 : ink); break;                                        // somebody reads
        case 1: p.Rect(x + 4, y + 6, 3, 3, mid); for (int i = 0; i < 4; ++i) p.Dot(x + 3 + i + (i & 1), y + 2 + i, on ? 0x5f8f6a : ink); p.Rect(x + 3, y + 3, 5, 2, on ? 0x5f8f6a : ink); break;      // a plant
        case 2: { const int s = on ? (k & 1) : 0; p.Rect(x + 3, y + 5, 6, 4, ink); p.Rect(x + 7, y + 2, 3, 3, ink); p.Dot(x + 7, y + 1, ink); p.Dot(x + 9, y + 1, ink); p.Rect(x + 1 + s, y + 3, 1, 3, ink); p.Rect(x + 1 + s, y + 6, 2, 1, ink); break; }      // a cat
        case 3: if (on) { p.Rect(x, y, 11, 9, 0x2d3350); const uint32_t c = k % 5 == 0 ? 0xcfe3ff : k % 3 ? 0x8fb4e8 : 0x9fc0f0; p.Rect(x + 6, y + 3, 4, 3, c); p.Rect(x + 1, y + 4, 3, 5, 0x141826); p.Rect(x, y + 6, 5, 3, 0x10131f); } else p.Rect(x + 6, y + 3, 4, 3, ink); break;      // a screen
        case 4: { const int s = on ? R(std::sin(t * 5)) : 0; p.Rect(x + 3 + s, y + 2, 2, 2, ink); p.Rect(x + 3 + s, y + 4, 2, 5, ink); p.Rect(x + 6 + s, y + 2, 2, 2, mid); p.Rect(x + 5 + s, y + 4, 4, 5, mid); break; }      // two who dance
        case 5: p.Rect(x + 5, y, 1, 3, ink); p.Rect(x + 3, y + 3, 5, 2, on ? 0xe93024 : ink); p.Rect(x + 1, y + 7, 9, 2, mid); break;                                            // a table
        case 6: p.Rect(x, y, 3, 9, mid); p.Rect(x + 8, y, 3, 9, mid); p.Rect(x + 4, y + 5, 2, 4, ink); p.Rect(x + 4, y + 3, 2, 2, ink); break;                                   // curtains
        default: p.Rect(x + 1, y + 6, 6, 3, mid); p.Rect(x + 1, y + 5, 2, 1, on ? 0xfbf9f6 : ink); p.Rect(x + 8, y + 4, 2, 5, ink); break;                                       // a bed
    }
    p.Rect(x + 5, y, 1, 9, Tint(wall, 0x0c0b0e, 0.4f)); p.Rect(x, y + 4, 11, 1, Tint(wall, 0x0c0b0e, 0.4f));
    if (since < 0.16f) p.Rect(x, y, 11, 9, on ? 0xfffbe8 : 0x3a4260);
    p.Rect(x - 1, y + 10, 13, 1, Tint(L.far, 0xffffff, on ? 0.35f : 0.1f));
}

class LightsGame final : public Stepped {
public:
    explicit LightsGame(uint32_t seed) : Stepped(seed) { hand_.g = this; Make(); slide_ = 1; }
    int Score() const override { return done_; }
    Player* Auto() override { return &hand_; }

    void Step(const Hands& h, Sink& out) override {
        const bool k[5] = {h.left, h.right, h.up, h.down, h.a}; int go = -1; for (int i = 0; i < 5; ++i) { if (k[i] && (!was_[i] || (i < 4 && held_[i] > 0.28f))) { go = i; held_[i] = was_[i] ? 0.17f : 0; } held_[i] = k[i] ? held_[i] + kDt : 0; was_[i] = k[i]; }
        for (fl& s : since_) s += kDt; for (num& l : lamps) l *= 0.94;
        if (over_) { if (over_t_ == 0) out.Sound("over"); return; }
        if (sleep_ > 0) { sleep_ -= kDt; if (sleep_ <= 0) { was_house_ = h_; Make(); slide_ = 0; } return; }
        if (slide_ < 1) { slide_ = std::min(1.0f, slide_ + kDt * 1.5f); if (slide_ < 0.75f) return; }
        left_ -= kDt; if (left_ <= 0) { over_ = true; return; }
        if (left_ < 8 && std::fmod(left_, 1.0f) < kDt) out.Sound("tick", static_cast<int>(left_));
        if (h.point && h.point_down && !touched_) { touched_ = true; const int x = (static_cast<int>(h.x) / 2 - X0()) , y = static_cast<int>(h.y) / 2 - Y0(); if (x >= -1 && y >= -1 && x / WW < h_.c && y / HH < h_.r) { at_ = std::max(0, y) / HH * h_.c + std::max(0, x) / WW; go = 4; } } else if (!h.point_down) touched_ = false;
        const int c = h_.c, x = at_ % c, y = at_ / c;
        if (go >= 0 && go < 4) { const int nx = (x + (go == 1) - (go == 0) + c) % c, ny = (y + (go == 3) - (go == 2) + h_.r) % h_.r; at_ = ny * c + nx; out.Sound("wheel", 5); }
        if (go == 4) {
            const uint32_t m = Around(c, h_.r, at_), before = h_.on; h_.on ^= m; h_.way ^= 1u << at_; for (int i = 0; i < c * h_.r; ++i) if (m >> i & 1) since_[i] = 0; ++moves_;
            const int n = __builtin_popcount(h_.on); out.Sound(n < __builtin_popcount(before) ? "lamp-off" : "lamp-on"); out.Rumble(14); for (int i = 0; i < 5; ++i) lamps[i] = i * c * h_.r < n * 5 ? 0.7 : 0.03;
            if (!h_.on) { ++done_; sleep_ = 1.5f; const fl more = (std::min(14.0f, 5 + c * h_.r * 0.5f) + (moves_ <= par_ ? 4 : 0)) * std::max(0.4f, 1 - done_ * 0.022f); left_ = std::min(kNight, left_ + more); out.Sound("friend"); if (moves_ <= par_) out.Sound("bell"); if (done_ % 5 == 0) out.Sound("hundred", done_ / 5); out.Rumble(70); lamps[5] = 1; }
        }
    }

private:
    int X0() const { return 80 - h_.c * WW / 2 + 2; }
    int Y0() const { return GY - 11 - h_.r * HH + 2; }
    void Make() {
        static constexpr int8_t size[][2] = {{3, 1}, {2, 2}, {3, 2}, {3, 2}, {3, 3}, {3, 3}, {4, 3}, {4, 3}, {5, 3}, {5, 3}, {4, 4}, {5, 4}};
        const int l = std::min(11, done_), n = std::min(2 + done_ / 2, 7); h_ = {}; h_.c = size[l][0]; h_.r = size[l][1]; h_.who = static_cast<uint32_t>(Rnd() * 65536); par_ = 0;
        const int all = h_.c * h_.r; while (par_ < std::min(n, all - 1) || !h_.on) { const int i = Pick(all); if (h_.way >> i & 1) { if (par_ >= all - 1) { h_.on ^= Around(h_.c, h_.r, i); h_.way ^= 1u << i; --par_; } continue; } h_.way |= 1u << i; h_.on ^= Around(h_.c, h_.r, i); ++par_; }
        at_ = h_.r / 2 * h_.c + h_.c / 2; moves_ = 0; for (fl& s : since_) s = 9;
    }
    void DrawHouse(Pen& p, const House& h, int dx, const Tones& L, bool current) {
        const int w = h.c * WW + 7, x0 = 80 - h.c * WW / 2 + dx, y0 = GY - 11 - h.r * HH, x = x0 - 4; const uint32_t tone[] = {0x8a5f60, 0x6b6f8c, 0x7d7a6a, 0x87705a}, wall = Tint(tone[h.who % 4], L.back, 0.42f), edge = Tint(wall, L.low, 0.35f), shade = Tint(wall, 0x0c0b0e, 0.4f);
        p.Rect(x, y0 - 3, w, GY - y0 + 3, wall); for (int j = 0; j < h.r * HH + 12; j += 4) for (int i = (j / 4 & 1) * 4; i < w - 4; i += 8) p.Rect(x + i, y0 - 2 + j, 3, 1, Tint(wall, shade, 0.3f)); p.Rect(x, y0 - 3, 1, GY - y0 + 3, edge); p.Rect(x + w - 1, y0 - 3, 1, GY - y0 + 3, shade);
        if (h.who & 4) for (int j = 0; j < 7; ++j) p.Rect(x - 3 + j * 2, y0 - 4 - j, w + 6 - 4 * j, 1, j ? Tint(0x5c3540, L.back, 0.4f) : edge); else { p.Rect(x - 2, y0 - 6, w + 4, 3, shade); p.Rect(x - 2, y0 - 6, w + 4, 1, edge); }
        p.Rect(x + w - 14, y0 - 15, 5, 9, shade); p.Rect(x + w - 15, y0 - 16, 7, 1, edge);      // the chimney
        if (h.on) for (int i = 0; i < 4; ++i) { const fl k = std::fmod(t_ * 0.35f + i * 0.25f, 1.0f); p.Rect(x + w - 13 + R(std::sin(k * 6 + i) * 2 + k * 5), y0 - 18 - R(k * 14), 2 + R(k), 2, Tint(L.top, 0xffffff, 0.25f * (1 - k))); }
        p.Rect(x + w / 2 - 4, GY - 9, 8, 9, 0x2b181d); p.Rect(x + w / 2 - 3, GY - 8, 6, 8, h.on ? 0x8d3751 : 0x4c2430); p.Rect(x + w / 2 + 1, GY - 4, 1, 1, 0xd0a468); p.Rect(x + w / 2 - 5, GY - 10, 10, 1, edge);
        for (int i = 0; i < h.c * h.r; ++i) Window(p, x0 + i % h.c * WW + 2, y0 + i / h.c * HH + 1, static_cast<int>(h.who >> 3) + i * 5, h.on >> i & 1, t_ + i, current ? since_[i] : 9, L);
        if (!h.on) for (int i = 0; i < 3; ++i) { const fl k = std::fmod(t_ * 0.45f + i / 3.0f, 1.0f); const int zx = x + w - 4 + R(k * 14 + std::sin(k * 7) * 2), zy = y0 - 8 - R(k * 22), s = 2 + R(k * 2); const uint32_t c = Tint(L.top, 0xfbf9f6, 0.9f - k * 0.6f); p.Rect(zx, zy, s + 1, 1, c); p.Rect(zx, zy + s, s + 1, 1, c); p.Line(zx + s, zy, zx, zy + s, c); }
    }
    void Picture(Pen& p) override {
        const fl m = 1 - left_ / kNight; const Tones& L = LightAt(Sat(0.93f + m * 0.07f, 0, 1)); Sky(p, L, GY); Stars(p, L.top, 60, 1, t_);
        const int mx = R(12 + 136 * Sat(m)), my = R(34 - 24 * std::sin(Sat(m) * kPiF)); p.Disc(mx, my, 8, Tint(L.top, 0xffe9b0, 0.2f)); p.Disc(mx, my, 6, 0xfff3d6); p.Rect(mx - 3, my - 2, 2, 2, 0xe8d9b4); p.Rect(mx + 1, my + 2, 3, 1, 0xe8d9b4);
        const fl s = slide_ < 1 ? 1 - (1 - slide_) * (1 - slide_) : 1; const int cam = (done_ - (sleep_ > 0)) * 160 - R((1 - s) * 160);
        for (int i = -1; i < 8; ++i) { const int id = cam / 3 / 25 + i, x = i * 25 - cam / 3 % 25; const uint32_t q = id * 2654435761u; const int h = 14 + (q >> 27) % 18; p.Rect(x, GY - h, 23, h, L.back3); p.Rect(x - 1, GY - h - 1, 25, 1, L.back); for (int u = 0; u < 6; ++u) if (q >> (3 + u) & 1 && u / 3 * 7 + 6 < h) p.Rect(x + 4 + u % 3 * 6, GY - h + 4 + u / 3 * 7, 2, 3, u % 2 ? L.back : Tint(L.lamp, L.back3, 0.55f)); }
        if (slide_ < 1) DrawHouse(p, was_house_, -R(s * 160), L, false);
        DrawHouse(p, h_, slide_ < 1 ? R((1 - s) * 160) : 0, L, true);
        p.Rect(0, GY, 160, 8, L.ground); p.Rect(0, GY, 160, 1, L.edge); for (int i = 0; i < 9; ++i) p.Rect(((i * 20 - cam % 20) + 160) % 180 - 10, GY + 4, 12, 1, L.ground2);
        // who goes round: walks along when the next house comes, else waits below and looks up
        Face f; const bool walks = slide_ < 1; if (walks) f.frame = static_cast<int>(t_ * 12) & 7; f.look[1] = walks ? 0 : -1; f.mouth = sleep_ > 0 ? Mouth::kOpen : Mouth::kSmile; f.eyes = std::fmod(t_, 3.6f) < 0.12f ? Eyes::kShut : Eyes::kOpen; Smiley(p, 17, GY - (sleep_ > 0.9f ? R(std::fabs(std::sin(sleep_ * 9)) * 5) : 0), f);
        p.Rect(28, GY - 11, 1, 5, 0x8b8885); p.Rect(26, GY - 6, 5, 5, 0xffe2a0); p.Rect(26, GY - 7, 5, 1, 0x3a363f); p.Rect(26, GY - 1, 5, 1, 0x3a363f);      // its lamp
        if (slide_ >= 0.75f && !over_ && sleep_ <= 0) {
            const int x = X0() + at_ % h_.c * WW, y = Y0() + at_ / h_.c * HH - 1; const uint32_t c = static_cast<int>(t_ * 3) & 1 ? 0xffffff : 0xe93024; for (int q = 0; q < 4; ++q) { const int cx = q & 1 ? x + 12 : x - 2, cy = q & 2 ? y + 10 : y - 2; p.Rect(q & 1 ? cx - 3 : cx, cy, 4, 1, c); p.Rect(cx, q & 2 ? cy - 3 : cy, 1, 4, c); }
        }
        if (left_ < 12 && !over_) { const int w = R(left_ / 12 * 40); p.Rect(60, 3, 40, 2, 0x1c1b1f); p.Rect(60, 3, w, 2, static_cast<int>(t_ * 4) & 1 ? 0xe93024 : 0xfbf9f6); }
        Number(p, done_, 5, 5, 0xfbf9f6, 0x1c1b1f);
    }

    struct Hand final : Player {
        LightsGame* g = nullptr; int n = 0, gap = 12; fl slow = 1;
        Hands Step() override {      // knows the way back to sleep; now and then it thinks, and sometimes it errs
            Hands h; if (++n % gap > 2) return h; if (n % gap == 0) { gap = 11 + g->Pick(14 + g->done_ * 2); n = 0; }
            if (g->sleep_ > 0 || g->slide_ < 0.75f || !g->h_.way) return h;
            const int c = g->h_.c, x = g->at_ % c, y = g->at_ / c; int best = 99, to = 0; for (int i = 0; i < c * g->h_.r; ++i) if (g->h_.way >> i & 1) { const int d = std::abs(i % c - x) + std::abs(i / c - y); if (d < best) best = d, to = i; }
            if (to == g->at_) h.a = true; else if (to % c != x) (to % c > x ? h.right : h.left) = true; else (to / c > y ? h.down : h.up) = true; return h;
        }
    } hand_;
    House h_, was_house_; bool was_[5] = {}, touched_ = false; fl held_[5] = {}, since_[20] = {}, sleep_ = 0, slide_ = 1, left_ = kNight; int at_ = 0, moves_ = 0, par_ = 0, done_ = 0;
};
}  // namespace lights_

Game* BeginLights(uint32_t seed, int) { return new lights_::LightsGame(seed); }
void CoverLights(Pen& p, num time) {
    using namespace lights_; static const Tones L = Light(0.96); const fl t = static_cast<fl>(time); Sky(p, L, 48); Stars(p, L.top, 40, 1, t); p.Disc(62, 8, 5, Tint(L.top, 0xffe9b0, 0.2f)); p.Disc(62, 8, 4, 0xfff3d6);
    const fl u = std::fmod(t, 6.0f); const int k = static_cast<int>(u / 0.42f); const uint32_t wall = Tint(0x8a5f60, L.back, 0.42f), edge = Tint(wall, L.low, 0.35f); p.Rect(11, 3, 50, 45, wall); p.Rect(9, 1, 54, 2, edge); p.Rect(11, 3, 1, 45, edge);
    // one after the other goes out, all is dark, and they come on again
    static constexpr uint8_t order[] = {4, 0, 7, 2, 6, 3, 8, 1, 5}; for (int i = 0; i < 9; ++i) { int at = 0; for (int q = 0; q < 9; ++q) if (order[q] == i) at = q; const bool on = k <= at || k > 12; Window(p, 15 + i % 3 * WW + 1, 6 + i / 3 * HH, i * 5 + 2, on, t + i, on ? 9 : u - (at + 1) * 0.42f, L); }
    if (k > 9 && k <= 12) for (int i = 0; i < 2; ++i) { const fl q = std::fmod(t * 0.6f + i * 0.5f, 1.0f); const int x = 62 + R(q * 6), y = 26 - R(q * 14); p.Rect(x, y, 4, 1, 0xfbf9f6); p.Rect(x, y + 3, 4, 1, 0xfbf9f6); p.Line(x + 3, y, x, y + 3, 0xfbf9f6); }
}
}  // namespace games
