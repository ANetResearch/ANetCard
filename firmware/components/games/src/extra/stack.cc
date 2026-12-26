// "Breakfast": one key. Something for breakfast glides over the pile; A lets it down. What lies over the edge is lost, what fits exactly makes the
// pile wide again. The pile grows out of the kitchen, over the roofs and up to the stars. On a card that feels how it is held, the
// pile leans with the hand, and what glides comes a little to the side the card is held to.
#include "base.h"

namespace games {
using namespace extra;
const Meta kStackMeta = {"stack", "Breakfast", "叠早餐", "{n} high", "{n} 层", 0.2f, Meta::kA, true, false, false};

namespace stack_ {
constexpr int kKeep = 24, H = 6, GROUND = 74;      // how many are kept, their height, where the table is
enum What : uint8_t { kPlate, kToast, kPancake, kCheese, kJam, kBook, kEgg, kWhats };
struct Slice { fl x, w; uint8_t what; fl wobble; };

void Piece(Pen& p, int what, int x, int y, int w) {      // x: left, y: top; 6 high
    auto bar = [&](int j, int l, int r, uint32_t c) { if (w - l - r > 0) p.Rect(x + l, y + j, w - l - r, 1, c); };
    switch (what) {
        case kPlate: bar(1, 0, 0, 0xfbf9f6); bar(2, 0, 0, 0xe8e5e2); bar(3, 1, 1, 0xc9c3c7); bar(4, 3, 3, 0xb0a9ae); bar(5, 4, 4, 0x8b8885); bar(0, 2, 2, 0xffffff); if (w > 14) p.Rect(x + 4, y + 2, w - 8, 1, 0x8d3751); break;
        case kToast: bar(0, 1, 1, 0xa66f4e); for (int j = 1; j < 5; ++j) bar(j, 0, 0, j == 1 ? 0xf0cf9e : 0xe6bd88); bar(5, 1, 1, 0x8f5b3e); for (int i = 3; i < w - 2; i += 5) p.Dot(x + i, y + 2 + (i / 5 & 1) * 2, 0xc99762); p.Rect(x, y + 1, 1, 4, 0xa66f4e); p.Rect(x + w - 1, y + 1, 1, 4, 0x8f5b3e); break;
        case kPancake: bar(0, 2, 2, 0xc98a4b); for (int j = 1; j < 5; ++j) bar(j, 0, 0, j < 3 ? 0xf1c67c : 0xe2a95a); bar(5, 2, 2, 0xa6693a); if (w > 12) { p.Rect(x + w / 3, y - 1, 5, 2, 0xfff1b8); p.Rect(x + w / 3 + 1, y + 1, 2, 3, 0xd98b32); } break;
        case kCheese: for (int j = 0; j < 6; ++j) bar(j, 0, 0, j == 0 ? 0xfbe9a6 : j == 5 ? 0xc99a35 : 0xf3cf62); for (int i = 4; i < w - 4; i += 9) p.Rect(x + i, y + 2 + (i & 1), 3, 2, 0xd7a93f); break;
        case kJam: for (int j = 0; j < 2; ++j) bar(j, 1, 1, 0xd9404a); bar(2, 0, 0, 0xb52c3d); for (int i = 2; i < w - 3; i += 6) p.Rect(x + i, y + 3, 2, 1 + (i / 6 & 1), 0xb52c3d); for (int j = 3; j < 6; ++j) for (int i = 0; i < w; ++i) if (!(i % 6 >= 2 && i % 6 < 4 && j < 4 + (i / 6 & 1))) p.Dot(x + i, y + j, j == 5 ? 0xc99762 : 0xf0cf9e); p.Rect(x + w / 3, y, 3, 1, 0xf4929a); break;
        case kBook: bar(0, 0, 0, 0x44507e); for (int j = 1; j < 5; ++j) bar(j, 1, 0, j & 1 ? 0xf4efe6 : 0xd9d2c8); bar(5, 0, 0, 0x44507e); p.Rect(x, y, 2, 6, 0x5f6ea8); if (w > 16) p.Rect(x + w - 7, y + 5, 2, 3, 0xe93024); break;
        default: bar(1, 0, 0, 0xffffff); bar(2, 0, 0, 0xfbf9f6); bar(3, 1, 1, 0xe8e5e2); bar(4, 2, 2, 0xc9c3c7); bar(5, 3, 3, 0xb0a9ae); if (w > 10) { p.Rect(x + w / 2 - 3, y - 1, 7, 2, 0xf6b13a); p.Rect(x + w / 2 - 2, y - 2, 4, 1, 0xffd27a); } break;
    }
}

class Stack final : public Stepped {
public:
    Stack(uint32_t seed) : Stepped(seed) { pile_[0] = {80, 46, kPlate, 0}; n_ = 1; Next(); hand_.g = this; hand_.skill = Rnd(0.6f, 1.6f); }
    int Score() const override { return n_ - 1; }
    Player* Auto() override { return &hand_; }

    void Step(const Hands& h, Sink& out) override {
        lean_ += ((over_ ? 0 : h.tilt_x) * 1.4f - lean_) * 0.06f;
        cam_ += ((std::max(0, n_ - 6)) * H - cam_) * 0.08f;
        for (Slice& s : pile_) s.wobble *= 0.9f;
        if (cut_t_ > 0) { cut_t_ -= kDt; cut_.x += cut_v_ * kDt; cut_y_ += cut_vy_ * kDt; cut_vy_ += 300 * kDt; }
        shake_ *= 0.88f; glow_ = std::max(0.0f, glow_ - kDt * 2); joy_ = std::max(0.0f, joy_ - kDt);
        if (over_) { if (over_t_ == 0) out.Sound("over"); return; }
        const Slice& top = pile_[(n_ - 1) % kKeep];
        const fl speed = std::min(150.0f, 52 + n_ * 1.7f);
        now_.x += dir_ * speed * kDt + h.tilt_x * 10 * kDt;
        const fl far = 30 + now_.w / 2;
        if (now_.x > 80 + far) dir_ = -1; else if (now_.x < 80 - far) dir_ = 1;
        const bool a = h.a || (h.point && h.point_down);
        if (a && !was_) Down(top, out);
        was_ = a;
        for (int i = 0; i < 5; ++i) lamps[i] = std::max<num>(glow_ * std::max(0.0f, 1 - std::fabs(i - 2.0f) * 0.25f), i < run_ ? 0.5 : 0);
        lamps[5] = glow_;
    }

private:
    friend struct Hand;
    void Next() {
        now_ = pile_[(n_ - 1) % kKeep]; dir_ = Rnd() < 0.5f ? 1 : -1; now_.x = 80 - dir_ * (30 + now_.w / 2);
        int q = 1 + Pick(kWhats - 1); if (q == now_.what) q = 1 + q % (kWhats - 1); if (n_ % 12 == 0) q = kPlate; now_.what = static_cast<uint8_t>(q); now_.wobble = 0;
    }
    void Down(const Slice& top, Sink& out) {
        const fl d = now_.x - top.x, lost = std::fabs(d);
        if (lost >= now_.w - 1.5f) {      // beside it
            cut_ = now_; cut_t_ = 2; cut_v_ = dir_ * 20; cut_vy_ = 0; cut_y_ = Y(n_); over_ = true; out.Sound("hit"); out.Rumble(110); shake_ = 3; return;
        }
        Slice s = now_;
        if (lost < 1.6f) {                // exactly
            ++run_; s.x = top.x; glow_ = 1; joy_ = 0.8f; out.Sound("take", std::min(9, run_ - 1)); if (run_ >= 3) { s.w = std::min(50.0f, s.w + 4); if (run_ % 5 == 0) out.Sound("friend"); }
            Burst(s.x - s.w / 2, Y(n_) + 5, 4, 34, 0.4f, 0xffffff); Burst(s.x + s.w / 2, Y(n_) + 5, 4, 34, 0.4f, 0xffffff); out.Rumble(25);
        } else {
            run_ = 0; const fl l = std::max(now_.x - now_.w / 2, top.x - top.w / 2), q = std::min(now_.x + now_.w / 2, top.x + top.w / 2);
            s.x = (l + q) / 2; s.w = q - l; cut_ = now_; cut_.w = lost; cut_.x = d > 0 ? q + lost / 2 : l - lost / 2; cut_t_ = 1.2f; cut_v_ = d > 0 ? 24 : -24; cut_vy_ = -20; cut_y_ = Y(n_);
            out.Sound("land", s.w < 16); out.Rumble(15);
        }
        s.wobble = 1; pile_[n_ % kKeep] = s; ++n_; shake_ = 0.8f;
        if ((n_ - 1) % 10 == 0) out.Sound("hundred", (n_ - 1) / 10);
        Next();
    }
    fl Y(int i) const { return GROUND - (i + 1) * H; }      // top of the piece i, before the camera
    fl Lean(int i) const { const fl k = std::max(0.0f, i - cam_ / H); return lean_ * k * k * 0.1f + std::sin(t_ * 1.3f) * k * k * 0.004f * std::min(1.0f, n_ / 30.0f); }

    void Picture(Pen& p) override {
        const fl up = cam_, day = Sat(0.16f + n_ * 0.0011f + std::max(0, n_ - 25) * 0.012f, 0.16f, 1); const Tones& L = LightAt(day);
        Sky(p, L, kViewH); Stars(p, L.top, 60, Sat((day - 0.8f) * 6), t_);
        // the moon or the sun, far away
        const int sy = R(30 + up * 0.05f); p.Disc(124, std::min(60, sy), 8, Tint(L.low, 0xffffff, 0.35f)); p.Disc(124, std::min(60, sy), 6, day > 0.8f ? 0xfff6e2 : 0xffffff);
        // clouds pass by on the way up
        for (int i = 0; i < 7; ++i) { const fl y = 20 - 60 * i + up * 0.35f; if (up < 60 || y > 90 || y < -10) continue; const int x = (i * 67 + static_cast<int>(t_ * (3 + i % 3))) % 200 - 20; const uint32_t c = Tint(L.low, 0xffffff, 0.3f); p.Rect(x, R(y), 26, 5, c); p.Rect(x + 5, R(y) - 3, 14, 3, c); p.Rect(x - 4, R(y) + 2, 34, 3, c); }
        // roofs, then the kitchen with its window
        const int ry = R(74 + up * 0.55f - 30);
        if (ry < 90) for (int i = 0; i < 9; ++i) { const int x = i * 19 - 6, h = 14 + (i * 37 % 11); p.Rect(x, ry + 24 - h, 17, 60, L.far); p.Rect(x - 1, ry + 23 - h, 19, 1, L.back2); p.Rect(x + 4, ry + 28 - h, 2, 3, L.lamp); }
        const int k = R(up);
        if (k < 86) {
            const uint32_t wall = Tint(L.mid, 0xf3e6d4, 0.45f), trim = Tint(wall, 0xffffff, 0.5f), dark = Tint(wall, L.back, 0.35f);
            // the wall of the kitchen, open at the top like a doll's house, with a large window behind the pile
            for (int s = 0; s < 2; ++s) { const int x = s ? 118 : 0, w = 42; p.Rect(x, k, w, 86, wall); for (int j = 0; j < 9; ++j) for (int i = 3 + (j & 1) * 5; i < w; i += 10) p.Dot(x + i, k + 4 + j * 8, dark); }
            p.Rect(40, k, 3, 74, trim); p.Rect(117, k, 3, 74, trim); p.Rect(0, k - 2, 43, 2, dark); p.Rect(117, k - 2, 43, 2, dark);
            p.Rect(6, k + 30, 26, 2, L.near2); p.Rect(9, k + 24, 5, 6, 0x8d3751); p.Rect(16, k + 22, 4, 8, 0xd9a77c); p.Rect(23, k + 25, 6, 5, 0xfbf9f6);      // a shelf
            p.Rect(134, k + 16, 1, 12, L.near2); p.Rect(130, k + 28, 9, 4, 0xe8b866); p.Rect(128, k + 32, 13, 1, 0xfff1b8);                                    // a lamp
        }
        const int g = GROUND + k;
        if (g < kViewH) { p.Rect(0, g, kViewW, kViewH - g, L.ground); p.Rect(0, g, kViewW, 1, L.edge); p.Rect(0, g + 1, kViewW, 1, Tint(L.edge, L.ground, 0.55f)); for (int i = 0; i < 8; ++i) p.Rect(i * 21 + 4, g + 5, 12, 1, L.ground2); }
        // who watches: it looks up at what comes
        if (g < 110) { Face f; f.face = 1; f.look[1] = -1; f.eyes = std::fmod(t_, 3.4f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.mouth = over_ ? Mouth::kO : joy_ > 0 ? Mouth::kOpen : Mouth::kSmile; const int hop = joy_ > 0.5f ? R(std::sin((0.8f - joy_) / 0.3f * kPiF) * 5) : 0; f.pose = hop > 1 ? Pose::kJump : Pose::kStand; Smiley(p, 22, g - std::max(0, hop), f); }
        const int sh = shake_ > 0.5f ? (static_cast<int>(t_ * 60) & 1 ? 1 : -1) : 0;
        for (int i = std::max(0, n_ - kKeep); i < n_; ++i) { const Slice& s = pile_[i % kKeep]; const int y = R(Y(i) + cam_); if (y > 90) continue; const fl w = s.w + s.wobble * 2; Piece(p, s.what, R(s.x - w / 2 + Lean(i)) + sh, y, R(w)); }
        if (!over_) {
            const int y = R(Y(n_) + cam_) - 3, x = R(now_.x - now_.w / 2 + Lean(n_)); Piece(p, now_.what, x, y, R(now_.w));
            for (int i : {0, R(now_.w) - 1}) p.Rect(x + i, y - 5 - (static_cast<int>(t_ * 6) & 1), 1, 3, 0xfbf9f6);      // it hangs on two strings
        } else if (over_t_ > 0.5f && n_ > 7) {      // it looks over the edge
            Face f; f.front = true; f.mouth = Mouth::kSmile; Smiley(p, R(pile_[(n_ - 1) % kKeep].x + Lean(n_)), R(Y(n_ - 1) + cam_) + R(20 * std::max(0.0f, 1 - (over_t_ - 0.5f) * 5)), f);
        }
        if (cut_t_ > 0) Piece(p, cut_.what, R(cut_.x - cut_.w / 2), R(cut_y_ + cam_), std::max(2, R(cut_.w)));
        Sparks(p, 0, -cam_);
        if (!over_) { const int n = n_ - 1; Number(p, n, 80 - (n > 99 ? 7 : n > 9 ? 5 : 2), 5, kCardWhite_, 0x1c1b1f); }
    }
    static constexpr uint32_t kCardWhite_ = 0xfbf9f6;

    struct Hand final : Player {
        Stack* g = nullptr; fl skill = 1, off = 0; int seen = -1, hold = 0;
        Hands Step() override {
            Hands h; if (g->n_ != seen) { seen = g->n_; off = (g->Rnd() + g->Rnd() - 1) * 2.4f * skill; if (g->Rnd() < 0.05f) off *= 3; }
            if (hold > 0) { h.a = --hold > 2; return h; }
            const fl d = (g->now_.x - g->pile_[(g->n_ - 1) % kKeep].x - off) * g->dir_, v = std::min(150.0f, 52 + g->n_ * 1.7f) * kDt;
            if (d > -v && d < v * 1.5f) { h.a = true; hold = 8; }
            return h;
        }
    } hand_;
    Slice pile_[kKeep] = {}, now_{}, cut_{}; int n_ = 0, run_ = 0; fl dir_ = 1, cam_ = 0, lean_ = 0, cut_t_ = 0, cut_v_ = 0, cut_vy_ = 0, cut_y_ = 0, shake_ = 0, glow_ = 0, joy_ = 0; bool was_ = true;
};
}  // namespace stack_

Game* BeginStack(uint32_t seed, int) { return new stack_::Stack(seed); }
void CoverStack(Pen& p, num t) {
    using namespace stack_;
    static const Tones L = Light(0.14); constexpr int GY = 40; const fl u = static_cast<fl>(t) / 0.8f; const int n = static_cast<int>(u), round = n / 6, k = n % 6; const fl q = u - n;
    Sky(p, L, GY); p.Disc(54, 22, 7, Tint(L.low, 0xffffff, 0.45f)); p.Disc(54, 22, 5, 0xffffff);
    for (int i = 0; i < 5; ++i) { const int h = 7 + i * 29 % 8; p.Rect(i * 16 - 3, GY - h, 14, h, L.far); p.Rect(i * 16 - 4, GY - h - 1, 16, 1, L.back2); p.Rect(i * 16 + 1, GY - h + 3, 2, 2, L.lamp); }
    p.Rect(0, GY, 72, 8, L.ground); p.Rect(0, GY, 72, 1, L.edge); p.Rect(0, GY + 1, 72, 1, Tint(L.edge, L.ground, 0.55f));
    Piece(p, kPlate, 27, GY - 6, 34);
    static constexpr uint8_t what[] = {kPancake, kToast, kJam, kCheese, kEgg, kBook};
    for (int i = 0; i < k; ++i) Piece(p, what[(i + round) % 6], 30 + (i * 7 % 3), GY - 12 - i * 5, 27);
    const fl fall = Sat((q - 0.55f) / 0.25f); const int y = GY - 12 - k * 5; Piece(p, what[(k + round) % 6], R(30 + (k * 7 % 3) + (1 - Sat(q / 0.5f)) * 44 * (k & 1 ? 1 : -1)), R(Lerp(std::min(y - 12.0f, 4.0f), y, fall * fall)), 27);
    Face f; f.look[1] = -1; f.mouth = q > 0.8f ? Mouth::kOpen : Mouth::kSmile; f.eyes = std::fmod(static_cast<fl>(t), 3.1f) < 0.12f ? Eyes::kShut : Eyes::kOpen; Smiley(p, 13, GY, f);
}
}  // namespace games
