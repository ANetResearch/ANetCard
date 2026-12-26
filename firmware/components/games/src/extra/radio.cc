// "Night radio": somewhere on the scale a voice sends into the night. The wheel turns the needle (left and right do it, too; held they go faster). It can be
// played with closed eyes: far away there is only noise, nearer a whistle that falls until it is gone, and then the tune is clear. The green eye of the set
// closes on the station. It has to be held for a moment while it drifts away; then the station gives something to remember, and the next one calls. The battery is
// the clock, and every station found charges it a little.
#include "base.h"

namespace games {
using namespace extra;
const Meta kRadioMeta = {"radio", "Night radio", "夜电台", "{n} stations", "{n} 个台", 0.91f, Meta::kWheel, false, false, false};

namespace radio_ {
constexpr int RX = 44, RY = 15, RW = 108, RH = 54, DX = RX + 36, DW = 64;      // the set; its scale
constexpr uint8_t kTunes[6][8] = {{0, 2, 4, 7, 5, 4, 2, 4}, {7, 5, 4, 5, 7, 9, 7, 4}, {2, 4, 5, 4, 2, 0, 2, 4}, {4, 7, 9, 10, 9, 7, 5, 7}, {0, 4, 7, 4, 5, 9, 5, 2}, {9, 7, 5, 4, 5, 2, 4, 0}};

// the set. u: the needle 0..1; eye 0..1: how well it hears; k: light of the scale
void Set(Pen& p, int x, int y, int w, int h, int dx, int dw, fl u, fl eye, fl k, fl t) {
    const uint32_t wood = 0x8a5a40, high = 0xb98260, low = 0x573629, cloth = 0x3e2c2a, glass = Tint(0x3a2a24, 0xffcf87, 0.25f + 0.6f * k);
    for (int j = 0; j < h; ++j) { const int in = j < 3 ? 3 - j : j > h - 3 ? j - h + 3 : 0; p.Rect(x + in, y + j, w - 2 * in, 1, j < 2 ? high : j > h - 4 ? low : (j * 7 % 5 == 0) ? 0x81523a : wood); }
    p.Rect(x + 4, y + h, 7, 3, low); p.Rect(x + w - 11, y + h, 7, 3, low);
    const int sx = x + 6, sw = dx - x - 12, sh = h - 14; p.Rect(sx - 1, y + 5, sw + 2, sh + 2, low); for (int j = 0; j < sh; ++j) for (int i = 0; i < sw; ++i) p.Dot(sx + i, y + 6 + j, (i + j) % 3 == 0 ? 0x6b4a42 : (i * 3 + j) % 4 ? cloth : 0x4d3834);      // the cloth before the loudspeaker
    const int beat = eye > 0.6f && std::fmod(t, 0.4f) < 0.1f; p.Ring(sx + sw / 2, y + 6 + sh / 2, std::min(sw, sh) / 2 - 2 + beat, 0x6b4a42);
    p.Rect(dx - 2, y + 5, dw + 4, 20, low); p.Rect(dx - 1, y + 6, dw + 2, 18, glass);
    for (int i = 0; i <= 16; ++i) { const int q = dx + 1 + i * (dw - 2) / 16; p.Rect(q, y + 8, 1, i % 4 ? 2 : 4, 0x5a3a28); } for (int i = 0; i < 5; ++i) p.Rect(dx + 2 + i * 13, y + 15, 4 + i % 3 * 2, 1, 0x8a5f3e), p.Rect(dx + 5 + i * 12, y + 18, 5, 1, 0x8a5f3e);
    const int n = dx + 1 + R(u * (dw - 2)); p.Rect(n, y + 6, 1, 18, 0xe93024); p.Dot(n - 1, y + 6, 0xe93024); p.Dot(n + 1, y + 6, 0xe93024);
    // the magic eye: a green ring with a shadow that closes
    const bool small = dw < 50; const int ex = small ? dx + 7 : dx + dw / 2, ey = y + h - 15 + small * 3; p.Disc(ex, ey, 7, low); p.Disc(ex, ey, 6, 0x0f1a14); const fl open = (1 - eye) * 1.35f + 0.04f;
    for (int j = -5; j <= 5; ++j) for (int i = -5; i <= 5; ++i) { const int d = i * i + j * j; if (d > 30 || d < 4) continue; const fl a = std::fabs(std::atan2(static_cast<fl>(i), static_cast<fl>(j))); p.Dot(ex + i, ey + j, a < open ? 0x1b3a2a : Tint(0x37b36b, 0xb9ffd0, eye * 0.7f)); } p.Disc(ex, ey, 1, 0x0c0b0e);
    for (int s = small; s < 2; ++s) { const int kx = s ? dx + dw - 9 : dx + 8; p.Disc(kx, ey, 6, low); p.Disc(kx, ey, 5, 0xd9b48c); p.Disc(kx, ey, 3, 0xb98a66); const fl a = s ? u * 5 - 2.5f : 0.8f; p.Line(kx, ey, kx + std::sin(a) * 4, ey - std::cos(a) * 4, 0x573629); }
}

class RadioGame final : public Stepped {
public:
    explicit RadioGame(uint32_t seed) : Stepped(seed) { hand_.g = this; hand_.skill = Rnd(0.5f, 1.5f); Call(); }
    int Score() const override { return found_; }
    Player* Auto() override { return &hand_; }

    void Step(const Hands& h, Sink& out) override {
        for (num& l : lamps) l *= 0.9;
        if (over_) { if (over_t_ == 0) out.Sound("over"); return; }
        const fl hard = Sat(found_ / 22.0f); left_ -= kDt; if (left_ <= 0) { over_ = true; out.Hold(0, 0); return; }
        const int way = h.right - h.left; held_ = way ? held_ + kDt : 0; fl move = h.wheel / 70.0f; if (way) move += way * (held_ < 0.02f ? 0.007f : held_ < 0.25f ? 0 : Sat((held_ - 0.25f) * 0.9f, 0.1f, 0.42f) * kDt); if (h.point && h.point_down) move += Sat((static_cast<fl>(h.x) / 2 - DX) / DW - u_, -0.5f, 0.5f) * 0.1f;
        const int was = R(u_ * 60); u_ = Sat(u_ + move); if (R(u_ * 60) != was) out.Sound("wheel", R(u_ * 10));
        gift_ = std::max(0.0f, gift_ - kDt); storm_ = std::max(0.0f, storm_ - kDt);
        // the station: it wanders, further and faster with every one that has been found, and a storm throws it about
        if (wait_ > 0) { wait_ -= kDt; signal_ *= 0.9f; if (wait_ <= 0) Call(); } else {
            s_ += (std::sin(t_ * 0.7f + seed_) * 0.02f + std::sin(t_ * 1.9f + seed_ * 2) * 0.012f) * (0.3f + 1.7f * hard) * kDt * 2; s_ = Sat(s_, 0.05f, 0.95f);
            if (found_ > 5 && storm_ <= 0 && Rnd() < 0.0009f) { storm_ = 1.2f; s_ = Sat(s_ + (Rnd() < 0.5f ? -1 : 1) * Rnd(0.05f, 0.12f), 0.05f, 0.95f); out.Sound("thunder", 1); out.Rumble(100); }
            const fl wide = Lerp(0.034f, 0.021f, hard), d = (u_ - s_) / wide; signal_ += (std::exp(-d * d) - signal_) * 0.25f;
            if (signal_ > 0.62f) { hold_ += kDt * (0.5f + signal_ * 0.5f); if (!locked_) { locked_ = true; out.Rumble(30); } } else { hold_ = std::max(0.0f, hold_ - kDt * 0.4f); locked_ = false; }
            if (hold_ >= Need()) { ++found_; kind_ = Pick(kKinds); gift_ = 2.2f; hold_ = 0; locked_ = false; wait_ = 1.3f; left_ = std::min(kFull, left_ + Lerp(9, 5.5f, hard)); if (row_ < 8) things_[row_++] = static_cast<uint8_t>(kind_); else { std::copy(things_ + 1, things_ + 8, things_); things_[7] = static_cast<uint8_t>(kind_); } out.Sound("friend"); if (found_ % 10 == 0) out.Sound("hundred", found_ / 10); out.Rumble(70); Burst(DX + DW / 2, RY + RH - 15, 12, 44, 0.7f, 0xb9ffd0); lamps[5] = 1; }
        }
        // what is to be heard
        const fl d = std::fabs(u_ - s_); const bool calls = wait_ <= 0; out.Hold(180 + std::min(1.0f, d * 5) * 1500, calls ? Lerp(0.10f, 0.015f, signal_) * (0.35f + 0.65f * Sat(1.3f - d * 3)) : 0.03f, calls ? Sat(0.25f + d * 5 + (storm_ > 0 ? 0.7f : 0)) : 1);
        const int beat = static_cast<int>(t_ / 0.2f); if (beat != beat_) { beat_ = beat; if (signal_ > 0.45f && calls && beat % 8 != 7) out.Sound("note", kTunes[tune_][beat % 8] + 3); }
        for (int i = 0; i < 5; ++i) { const fl near = Sat(1.15f - std::fabs(i - 2.0f) * 0.55f * (1.1f - signal_) - (1 - signal_) * 0.5f); lamps[i] = std::max(lamps[i], static_cast<num>(calls ? near * 0.8f * Sat(1.4f - d * 5) : 0)); }
    }

private:
    static constexpr fl kFull = 45;
    fl Need() const { return 1.3f + 0.5f * Sat(found_ / 15.0f); }
    void Call() { fl s; do s = Rnd(0.06f, 0.94f); while (std::fabs(s - u_) < 0.22f); s_ = s; seed_ = Rnd(0, 6); tune_ = Pick(6); hold_ = 0; }

    void Picture(Pen& p) override {
        const Tones& L = LightAt(0.95f); const uint32_t wall = Tint(L.back, 0x4b3440, 0.4f), dim = Tint(wall, 0x0c0b0e, 0.25f);
        p.Rect(0, 0, 160, 72, wall); for (int j = 0; j < 9; ++j) for (int i = (j & 1) * 5; i < 160; i += 10) p.Dot(i, 4 + j * 8, dim);
        // the window: rain, the town, and a mast that blinks when it sends
        const int wx = 4, wy = 5, ww = 34, wh = 40; p.Rect(wx - 2, wy - 2, ww + 4, wh + 4, Tint(L.near, L.low, 0.2f)); for (int y = 0; y < wh; ++y) p.Rect(wx, wy + y, ww, 1, Tint(L.top, L.low, y / static_cast<fl>(wh) * 0.7f));
        for (int i = 0; i < 5; ++i) { const int h = 7 + i * 31 % 9; p.Rect(wx + i * 7, wy + wh - h, i == 4 ? 6 : 7, h, L.back3); p.Rect(wx + 2 + i * 7, wy + wh - h + 3, 2, 2, (static_cast<int>(t_ / 4) + i) % 3 ? L.lamp : L.back); }
        for (int j = 0; j < 20; ++j) { const int w = 1 + j / 7; p.Dot(wx + 23 - w, wy + 12 + j, L.near); p.Dot(wx + 23 + w, wy + 12 + j, L.near); if (j % 5 == 4) p.Rect(wx + 23 - w, wy + 12 + j, 2 * w, 1, L.near); } p.Rect(wx + 23, wy + 9, 1, 4, L.near); const bool on = std::fmod(t_, 0.9f) < 0.3f; if (on) p.Rect(wx + 22, wy + 8, 3, 2, 0xe93024);
        if (wait_ <= 0 && on) for (int r = 5; r < 12; r += 3) { p.Ring(wx + 23, wy + 9, r, Tint(L.top, 0xffe2b0, 0.45f), -0.7f, 0.7f); p.Ring(wx + 23, wy + 9, std::min(r, 8), Tint(L.top, 0xffe2b0, 0.35f), 2.5f, 3.8f); }
        if (storm_ > 0.9f) p.Rect(wx, wy, ww, wh - 10, Tint(L.top, 0xffffff, 0.6f)); for (int i = 0; i < 12; ++i) p.Rect(wx + (i * 13 + static_cast<int>(t_ * 9)) % ww, wy + static_cast<int>(i * 17 + t_ * 60) % (wh - 2), 1, 3, Tint(L.low, 0xffffff, 0.25f)); p.Rect(wx + 16, wy, 2, wh, Tint(L.near, L.low, 0.2f)); p.Rect(wx, wy + 19, ww, 2, Tint(L.near, L.low, 0.2f));
        // the table, the set, the listener
        p.Rect(0, 72, 160, 14, 0x4a3128); p.Rect(0, 72, 160, 1, 0x8a5f48); p.Rect(0, 73, 160, 1, 0x5e4034); for (int i = 0; i < 6; ++i) p.Rect(i * 29 + 5, 78 + i % 2 * 3, 17, 1, 0x3c2720);
        const fl low = Sat(left_ / 10); Set(p, RX, RY, RW, RH, DX, DW, u_, signal_, (0.35f + 0.65f * low) * (left_ < 8 && std::fmod(t_, 0.5f) < 0.1f ? 0.4f : 1), t_);
        if (hold_ > 0 && !over_) { const int w = R(hold_ / Need() * DW); p.Rect(DX, RY + 26, DW, 2, 0x573629); p.Rect(DX, RY + 26, std::min(w, DW), 2, 0xb9ffd0); }
        Face f; f.look[0] = 0; f.eyes = signal_ > 0.5f && wait_ <= 0 ? Eyes::kShut : std::fmod(t_, 3.2f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.mouth = gift_ > 1 ? Mouth::kOpen : signal_ < 0.1f && wait_ <= 0 ? Mouth::kFlat : Mouth::kSmile; f.bob = signal_ > 0.5f && beat_ & 1 ? 1 : 0; f.lean = signal_ > 0.5f ? (beat_ & 2 ? 1 : -1) : 0; Smiley(p, 22, 73, f);
        for (int x : {11, 31}) { p.Rect(x, 57 + R(static_cast<fl>(f.bob)), 3, 6, 0x3a363f); p.Dot(x + 1, 58, 0x8a8388); } p.Rect(13, 49 + R(static_cast<fl>(f.bob)), 19, 1, 0x8a8388);      // headphones
        // the battery
        p.Rect(119, 5, 24, 7, 0x1c1b1f); p.Rect(143, 7, 2, 3, 0x1c1b1f); const int w = R(left_ / kFull * 22); p.Rect(120, 6, std::max(0, w), 5, left_ < 8 ? (static_cast<int>(t_ * 4) & 1 ? 0xe93024 : 0x8d3751) : 0xfbf9f6);
        // what the stations have given stands on top of the set and on the table
        for (int i = 0; i < row_; ++i) Thing(p, things_[i], 44 + i * 14.5f, 79);
        if (gift_ > 0) { const fl k = Sat((2.2f - gift_) * 3); if (gift_ > 0.5f) { const int x = DX + DW / 2, y = R(RY + RH - 15 - 22 * k); p.Disc(x, y, 9 * k, 0x1c1b1f); if (k > 0.5f) Thing(p, kind_, x, y); } }
        Sparks(p); Number(p, found_, 107 - (found_ > 9 ? 5 : 0), 5, 0xfbf9f6, 0x1c1b1f);
    }

    struct Hand final : Player {
        RadioGame* g = nullptr; fl skill = 1, off = 0; int n = 0, dir = 1;
        Hands Step() override {      // sweeps until it hears something, then turns towards it
            Hands h; ++n; if (n % 40 == 0) off = g->Rnd(-0.012f, 0.012f) * skill; if (g->wait_ > 0) return h; const fl d = g->s_ + off - g->u_;
            if (n % 3 == 0) { if (std::fabs(d) < 0.16f) h.wheel = d > 0.012f ? 1 : d < -0.012f ? -1 : 0; else { if (g->u_ > 0.98f) dir = -1; if (g->u_ < 0.02f) dir = 1; h.wheel = dir; } } return h;
        }
    } hand_;
    fl u_ = 0.5f, s_ = 0.2f, seed_ = 0, signal_ = 0, hold_ = 0, held_ = 0, wait_ = 0, gift_ = 0, storm_ = 0, left_ = kFull; bool locked_ = false; int found_ = 0, tune_ = 0, beat_ = -1, kind_ = 0, row_ = 0; uint8_t things_[8] = {};
};
}  // namespace radio_

Game* BeginRadio(uint32_t seed, int) { return new radio_::RadioGame(seed); }
void CoverRadio(Pen& p, num time) {
    using namespace radio_; static const Tones L = Light(0.95); const fl t = static_cast<fl>(time); p.Rect(0, 0, 72, 48, Tint(L.back, 0x4b3440, 0.4f)); for (int j = 0; j < 6; ++j) for (int i = (j & 1) * 5; i < 72; i += 10) p.Dot(i, 3 + j * 8, 0x2b2028);
    p.Rect(0, 43, 72, 5, 0x4a3128); p.Rect(0, 43, 72, 1, 0x8a5f48); const fl u = std::fmod(t, 5.0f), a = 0.68f, q = u < 1.6f ? Lerp(0.1f, 0.86f, u / 1.6f) : u < 2.6f ? Lerp(0.86f, a, (u - 1.6f) / 1.0f) : u < 4.4f ? a : Lerp(a, 0.1f, (u - 4.4f) / 0.6f), eye = std::exp(-(q - a) * (q - a) * 300);
    Set(p, 24, 4, 46, 37, 35, 30, q, eye, 1, t); Face f; f.eyes = eye > 0.6f ? Eyes::kShut : Eyes::kOpen; f.lean = eye > 0.6f ? (static_cast<int>(t * 2.5f) & 1 ? 1 : -1) : 0; Smiley(p, 12, 43, f);
    if (eye > 0.7f) for (int i = 0; i < 2; ++i) { const fl k = std::fmod(t * 0.7f + i * 0.5f, 1.0f); const int x = 22 + R(std::sin(k * 6 + i) * 2 - k * 6), y = 20 - R(k * 16); p.Rect(x, y, 1, 5, 0xffe2a0); p.Rect(x - 2, y + 4, 3, 2, 0xffe2a0); p.Rect(x, y, 3, 1, 0xffe2a0); }
}
}  // namespace games
