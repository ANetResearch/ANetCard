// "Paper boat": it has rained, water runs along the street, and the smiley sails a boat of folded paper. The card is the boat: held at a slant it
// drifts to that side; the cross key does the same, and a finger shows the way. Lights float on the water; stones, drains and piers are to be
// passed. Paper that gets wet too often sinks: the five lamps of the card are what is still dry, and fifteen lights dry one of them again.
#include "base.h"

namespace games {
using namespace extra;
const Meta kBoatMeta = {"boat", "Paper boat", "纸船", "{n} m", "{n} 米", 0.62f, Meta::kTilt, true, false, false};

namespace boat_ {
constexpr int QUAY = 25;      // where the water begins
enum What : uint8_t { kNone, kLight, kStone, kDrain, kLog, kDuck, kPier, kPipe };
struct Thing { fl x, y, v; uint8_t what, size; bool gone; };

constexpr const char* kStoneArt[] = {"....ssssss......", "..sslllsssss....", ".sllllsssssssk..", ".slllssssssssskk", "ssssssssssssskkk", "sssssssssssskkkk", ".kkssssssskkkkk.", "...kkkkkkkkkk..."};
constexpr const char* kDuckArt[] = {"....yyy...", "....yky...", "...oyyy...", "yy..yy....", "yyyyyyyy..", ".yyyyyyyy.", "..yyyyyy.."};
constexpr const char* kLampArt[] = {"...ww...", "..wffw..", "..wffw..", ".wwffww.", "wpwwwwpw", "ppwppwpp", ".pppppp."};

// the boat, its middle at x, the water line at y; wet 0..1
void Boat(Pen& p, fl x, fl y, fl roll, fl wet, const Face& face, bool sinks = false) {
    const uint32_t w = Tint(0xfbf9f6, 0xa9b3bd, wet), s = Tint(0xd3ced2, 0x7f8b99, wet), d = Tint(0xb3adb4, 0x66727f, wet), i = Tint(0x8b8389, 0x4e5866, wet); const int X = R(x), Y = R(y);
    // the far side, then who sits in it, then the near side
    auto side = [&](fl top, uint32_t c, uint32_t fold, int dy) {
        for (int j = 0; j < 9; ++j) {
            const fl k = j / 8.0f; const int l = R(-18 + 8 * k), r = R(18 - 8 * k), in = R(-18 + 26 * k), y0 = Y - 8 + j + dy;
            for (int u = l; u <= r; ++u) { if (k < top && u > in && u < -in) continue; const int yy = y0 + R(u * roll * 0.12f); p.Dot(X + u, yy, u == l || u == r ? d : (u > -2 && u < 2 - j / 3) ? fold : c); }
        }
    };
    if (!sinks) { side(0.45f, s, d, -2); Smiley(p, X, Y - 3, face); }
    side(0.5f, w, s, 0);
    for (int u = -10; u <= 10; ++u) p.Dot(X + u, Y + 1 + R(u * roll * 0.12f), i);
}

class BoatGame final : public Stepped {
public:
    explicit BoatGame(uint32_t seed) : Stepped(seed) { hand_.g = this; next_ = 190; for (int i = 0; i < 6; ++i) Put(kLight, 120 + i * 11, 55 + std::sin(i * 0.7f) * 8); }
    int Score() const override { return static_cast<int>(x_ / 8); }
    Player* Auto() override { return &hand_; }

    void Step(const Hands& h, Sink& out) override {
        const fl hard = Sat(x_ / 9000);
        if (over_) { v_ *= 0.95f; x_ += v_ * kDt; if (over_t_ == 0) out.Sound("over"); Lamps(); return; }
        // the hands: how the card is held, the cross key, or a finger that the boat follows
        fl ay = h.tilt_y * 2.2f, ax = h.tilt_x;
        if (h.up || h.down) ay = h.down ? 0.75f : -0.75f;
        if (h.left || h.right) ax = h.right ? 0.8f : -0.8f;
        if (h.point && h.point_down) ay = Sat((static_cast<fl>(h.y) / 2 - y_) * 0.09f, -1, 1);
        vy_ += (Sat(ay, -1, 1) * 78 - vy_) * 0.075f; push_ *= 0.94f;
        const fl want = (44 + 38 * hard + 26 * Sat((x_ - 9000) / 16000)) * (1 + 0.35f * Sat(ax, -1, 1));
        v_ += (want - v_) * 0.03f; x_ += v_ * kDt; y_ += (vy_ + push_) * kDt; roll_ += (Sat(vy_ / 60, -1, 1) - roll_) * 0.12f;
        if (y_ < QUAY + 9) { y_ = QUAY + 9; vy_ = std::max(0.0f, vy_); } if (y_ > 80) { y_ = 80; vy_ = std::min(0.0f, vy_); }
        while (next_ < x_ + 230) Lay(hard);
        safe_ = std::max(0.0f, safe_ - kDt); joy_ = std::max(0.0f, joy_ - kDt); spin_ *= 0.95f;
        for (Thing& q : all_) {
            if (q.what == kNone) continue;
            if (q.x < x_ - 90) { q.what = kNone; continue; }
            const fl sx = q.x - x_, dx = sx, dy = q.y - y_;      // the boat stands at 0
            if (q.what == kLog) q.x -= 9 * kDt; else if (q.what == kDuck) { q.y += q.v * kDt; if (q.y < QUAY + 8 || q.y > 80) q.v = -q.v; }
            switch (q.what) {
                case kLight: if (!q.gone && std::fabs(dx) < 17 && std::fabs(dy) < 9) { q.gone = true; q.what = kNone; ++lights_; ++run_; joy_ = 0.5f; out.Sound("take", (run_ - 1) % 10); Burst(q.x, q.y - 3, 7, 36, 0.5f, 0xffe2a0); if (lights_ % 15 == 0 && dry_ < 5) { ++dry_; out.Sound("friend"); } } else if (!q.gone && dx < -20) q.gone = true, run_ = 0; break;
                case kStone: if (Hits(dx, dy, 19, 7)) Wet(out, dy); break;
                case kLog: if (Hits(dx, dy, 14 + q.size, 7)) Wet(out, dy); break;
                case kDuck: if (Hits(dx, dy, 17, 7)) { if (safe_ <= 0) out.Sound("cat", 1); Wet(out, dy); } break;
                case kPier: if (std::fabs(dx) < 20 && std::fabs(y_ - q.y) > q.size - 5) { push_ += y_ > q.y ? -14 : 14; Wet(out, y_ > q.y ? 1 : -1); } break;
                case kPipe: if (std::fabs(dx) < 16 && y_ < 66) { push_ += (66 - y_) * 0.18f; if (!q.gone) { q.gone = true; out.Sound("splash"); } } break;
                case kDrain: { const fl d = std::sqrt(dx * dx + dy * dy * 2.4f); if (d < 34) { push_ += dy * 0.9f * (1 - d / 34) * 0.35f; spin_ = 1; if (!q.gone) { q.gone = true; out.Sound("wind"); } if (d < 11) Wet(out, dy); } break; }
                default: break;
            }
        }
        if (static_cast<int>(x_ / 800) > hundred_) { ++hundred_; out.Sound("hundred", hundred_); }
        if (std::fmod(t_, 0.13f) < kDt) Fly(x_ - 12, y_ + 1, -v_ * 0.3f, Rnd(-7, 7), 0.6f, LightAt(day_).shine);
        Lamps();
    }

private:
    bool Hits(fl dx, fl dy, fl w, fl h) const { return std::fabs(dx) < w && std::fabs(dy + 1) < h; }
    void Wet(Sink& out, fl from) {
        if (safe_ > 0) return;
        safe_ = 1.6f; --dry_; run_ = 0; v_ *= 0.35f; push_ += from > 0 ? -40 : 40; out.Sound("hit"); out.Sound("splash"); out.Rumble(90); Burst(x_ + 8, y_, 14, 60, 0.6f, 0xe8f1f6, 120);
        if (dry_ <= 0) over_ = true;
    }
    void Lamps() { for (int i = 0; i < 5; ++i) lamps[i] = i < dry_ ? (safe_ > 0 && static_cast<int>(t_ * 10) & 1 ? 0.2 : 0.55) : 0; lamps[5] = joy_ * 1.6f; }
    void Put(What w, fl x, fl y, int size = 0, fl v = 0) { for (Thing& q : all_) if (q.what == kNone) { q = {x, y, v, static_cast<uint8_t>(w), static_cast<uint8_t>(size), false}; return; } }
    // a stretch of the way; the lights lead past what lies in it
    void Lay(fl hard) {
        const fl x = next_, y = Rnd(QUAY + 12, 76); fl long_ = 90; int q = Pick(x < 700 ? 3 : 7);
        auto row = [&](fl x0, fl y0, fl y1, int n) { for (int i = 0; i < n; ++i) { const fl k = n > 1 ? i / (n - 1.0f) : 0; Put(kLight, x0 + i * 12, Sat(Lerp(y0, y1, k * k * (3 - 2 * k)), QUAY + 9, 79)); } };
        const fl other = y > 52 ? y - 26 : y + 26;
        switch (q) {
            case 0: Put(kStone, x + 40, y); row(x + 14, last_, other, 5); last_ = other; break;
            case 1: Put(kStone, x + 30, 36); Put(kStone, x + 34, 74); row(x + 8, last_, 55, 5); if (hard > 0.3f) Put(kStone, x + 84, 55); last_ = 55; break;
            case 2: Put(kLog, x + 60, y, 8 + Pick(6)); row(x + 20, last_, other, 5); last_ = other; break;
            case 3: { const fl gap = Lerp(20, 14, hard), m = Rnd(46, 66); Put(kPier, x + 56, m, R(gap)); row(x + 20, last_, m, 6); last_ = m; long_ = 110; break; }
            case 4: Put(kDrain, x + 50, y); row(x + 20, last_, other, 6); last_ = other; break;
            case 5: for (int i = 0; i < 3; ++i) Put(kDuck, x + 50 + i * 15, 46 + i * 5, 0, 17); long_ = 120; break;
            default: Put(kPipe, x + 40, 0); Put(kStone, x + 78, 70); row(x + 46, 40, 50, 4); last_ = 48; break;
        }
        next_ += long_ * Lerp(1.25f, 0.9f, hard) + Rnd(0, 26);
    }

    void Picture(Pen& p) override {
        day_ = Sat(0.6f + x_ / 14000, 0.6f, 0.97f); const Tones& L = LightAt(day_); const int at = R(x_), BX = 46;
        const uint32_t water = Tint(L.back, 0x31566b, 0.45f), deep = Tint(water, 0x0f1a26, 0.28f), shine = Tint(water, L.low, 0.4f);
        // the other side of the street: houses, lamps, the quay
        p.Rect(0, 0, 160, QUAY, L.mid); p.Rect(0, 0, 160, 7, L.top);
        for (int i = -1; i < 7; ++i) { const int cell = i + at / 90, x = i * 34 - (at * 3 / 8) % 34, n = (cell * 7919 >> 3) & 7; (void)n; const int id = (at * 3 / 8) / 34 + i, h = 10 + (id * 2654435761u >> 28) % 9; p.Rect(x, 19 - h, 31, h + 2, L.back2); p.Rect(x - 1, 18 - h, 33, 1, L.far); for (int u = 0; u < 4; ++u) for (int v = 0; v < (h - 3) / 6 + 1; ++v) p.Rect(x + 4 + u * 7, 22 - h + v * 6, 3, 3, ((id * 31 + u * 7 + v * 13) * 2654435761u >> 29) < 3 + day_ * 4 ? L.lamp : L.back); }
        p.Rect(0, 20, 160, 5, L.back); p.Rect(0, 20, 160, 1, L.edge); for (int i = 0; i < 12; ++i) p.Rect(i * 15 - at * 3 / 4 % 15, 22 + (i & 1), 7, 1, L.back3);
        p.Rect(0, QUAY, 160, kViewH - QUAY, water); p.Rect(0, QUAY, 160, 2, deep);
        for (int i = -1; i < 4; ++i) {      // street lamps, and their light on the water
            const int x = i * 58 - (at * 3 / 4) % 58 + 20; p.Rect(x, 6, 1, 15, L.near); p.Rect(x - 1, 4, 3, 3, L.lamp);
            for (int y = 0; y < 30; y += 2) { const int w = 5 - y / 8, dx = R(std::sin(t_ * 3 + y * 0.8f + i) * (1 + y * 0.05f)); p.Rect(x - w / 2 + dx, QUAY + 3 + y, w, 1, Tint(water, L.lamp, (0.75f - y * 0.02f) * static_cast<fl>(L.warm))); }
        }
        // the flow: short lines, faster the nearer they are
        for (int i = 0; i < 26; ++i) { const int y = QUAY + 4 + i * 37 % (kViewH - QUAY - 4); const fl k = 0.8f + (y - QUAY) * 0.008f; const int x = (i * 71 + 4000 - static_cast<int>(x_ * k + t_ * 14) % 176) % 176 - 8; p.Rect(x, y, 5 + i % 4 * 3, 1, i % 3 ? shine : deep); }
        for (int pass = 0; pass < 2; ++pass) {
            for (const Thing& q : all_) { if (q.what == kNone || (q.y > y_ + 1) != (pass == 1)) continue; DrawThing(p, q, R(q.x - x_) + BX, L, water, deep, shine); }
            if (!pass) {
                const fl bob = std::sin(t_ * 4) * 0.8f; Face f; f.pose = Pose::kSit; f.look[1] = Sat(vy_ / 30, -1, 1); f.mouth = over_ || safe_ > 1 ? Mouth::kO : joy_ > 0 ? Mouth::kOpen : Mouth::kSmile; f.eyes = safe_ > 1.2f ? Eyes::kTight : std::fmod(t_, 3.7f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.tail = -roll_;
                p.Rect(BX - 15, R(y_) + 1, 30, 2, deep);
                if (over_) { const fl k = Sat(over_t_ * 0.8f); Boat(p, BX, y_ + 3 + 6 * k, 0.2f, 1, f, true); f.pose = Pose::kWave; f.leg = static_cast<int>(over_t_ * 5) & 1 ? 2 : 0; f.mouth = Mouth::kSmile; f.front = true; Smiley(p, BX, y_ + 2, f); p.Rect(BX - 13, R(y_) - 1, 26, 8, water); p.Rect(BX - 12, R(y_) - 1, 24, 1, shine); }
                else if (safe_ <= 0 || static_cast<int>(t_ * 14) & 1 || safe_ > 1.3f) Boat(p, BX, y_ + bob, roll_ + spin_ * std::sin(t_ * 9), 1 - dry_ / 5.0f, f);
            }
        }
        Sparks(p, x_ - BX, 0);
        // it still rains a little at the beginning
        const fl rain = Sat(1 - x_ / 2600); for (int i = 0; i < static_cast<int>(rain * 34); ++i) { const int x = static_cast<int>(i * 53 + 4000 - t_ * 60 - x_ * 0.4f) % 160, y = static_cast<int>(i * 31 + t_ * 230) % 86; p.Rect((x + 160) % 160, y, 1, 3, Tint(L.low, 0xffffff, 0.4f)); }
        Number(p, Score(), 5, 5, 0xfbf9f6, 0x1c1b1f);
    }
    void DrawThing(Pen& p, const Thing& q, int x, const Tones& L, uint32_t water, uint32_t deep, uint32_t shine) {
        const int y = R(q.y);
        if (x < -60 || x > 220) return;
        const fl lit = 0.35f + 0.65f * static_cast<fl>(L.warm);
        switch (q.what) {
            case kLight: { const int b = R(std::sin(t_ * 3 + q.x) * 0.7f); for (int j = 0; j < 5; ++j) p.Rect(x - 4 + j / 2, y + 2 + j, 8 - j / 2 * 2, 1, j & 1 ? water : Tint(water, 0xffd27a, 0.5f * lit)); p.Draw(kLampArt, x - 4, y - 5 + b, Inks{{'w', 0xffb75e}, {'f', 0xfff3c4}, {'p', 0xe3a0b2}}); break; }
            case kStone: p.Rect(x - 9, y + 2, 19, 2, shine); p.Draw(kStoneArt, x - 8, y - 5, Inks{{'s', Tint(0x7d7a80, L.back, 0.4f)}, {'l', Tint(0xb8b2b6, L.low, 0.35f)}, {'k', Tint(0x46424a, L.back, 0.4f)}}); break;
            case kLog: { const int w = q.size; const uint32_t a = Tint(0x8a6248, L.back, 0.35f), b = Tint(0xb98a66, L.low, 0.25f), c = Tint(0x5a3d2e, L.back, 0.3f); p.Rect(x - w - 1, y + 3, 2 * w + 3, 1, shine); p.Rect(x - w, y - 3, 2 * w, 6, a); p.Rect(x - w, y - 3, 2 * w, 1, b); p.Rect(x - w, y + 2, 2 * w, 1, c); p.Rect(x - w - 2, y - 2, 3, 4, b); p.Dot(x - w - 1, y, c); p.Rect(x - w + 6, y - 5, 2, 2, a); p.Rect(x + 3, y - 1, 6, 1, c); break; }
            case kDuck: p.Rect(x - 6, y + 1, 13, 1, shine); p.Draw(kDuckArt, x - 5, y - 6 + R(std::sin(t_ * 5 + q.x) * 0.6f), Inks{{'y', Tint(0xf6cf62, L.back, 0.2f)}, {'k', 0x1c1b1f}, {'o', 0xe8793b}}); break;
            case kPier: { const uint32_t a = Tint(0x9a8f92, L.back, 0.35f), b = Tint(0xcfc5c4, L.low, 0.3f), c = Tint(0x5c545b, L.back, 0.35f); const int t = y - q.size, u = y + q.size;
                p.Rect(x - 7, 8, 14, std::max(0, t - 8), a); p.Rect(x - 7, 8, 2, std::max(0, t - 8), b); p.Rect(x + 5, 8, 2, std::max(0, t - 8), c); p.Rect(x - 9, t - 3, 18, 4, b); p.Rect(x - 9, t + 1, 18, 1, deep);
                p.Rect(x - 9, u - 4, 18, 4, b); p.Rect(x - 7, u, 14, 90 - u, a); p.Rect(x - 7, u, 2, 90 - u, b); p.Rect(x + 5, u, 2, 90 - u, c); for (int j = u + 6; j < 90; j += 7) p.Rect(x - 5, j, 9, 1, c); break; }
            case kPipe: { p.Rect(x - 5, 21, 10, 5, 0x3a363f); p.Rect(x - 6, 20, 12, 1, L.edge); for (int j = 0; j < 40; ++j) { const int w = 6 - j / 10; for (int i = -w / 2; i <= w / 2; ++i) if ((i * 5 + j + static_cast<int>(-t_ * 60) + 6000) % 5 < 3) p.Dot(x + i, 25 + j, j > 30 ? shine : 0xdfeaf0); } break; }
            case kDrain: for (int k = 0; k < 4; ++k) { const fl r = 4 + k * 5; for (int i = 0; i < 26; ++i) { if ((i + k * 3 + static_cast<int>(t_ * 14)) % 9 > 5) continue; const fl a = i / 26.0f * 2 * kPiF + k; p.Dot(x + R(std::cos(a) * r * 1.35f), y + R(std::sin(a) * r * 0.7f), k == 0 ? deep : shine); } } p.Rect(x - 4, y - 1, 8, 3, Tint(deep, 0, 0.5f)); p.Rect(x - 2, y - 2, 4, 5, Tint(deep, 0, 0.5f)); break;
            default: break;
        }
    }

    struct Hand final : Player {
        BoatGame* g = nullptr; fl want = 55; int n = 0;
        Hands Step() override {
            Hands h; if (n++ % 6 == 0) {      // looks a second ahead, a few times a second, and prefers lights
                fl best = -1e9f;
                for (int k = 0; k < 12; ++k) {
                    const fl y = QUAY + 10 + k * 4; fl v = -std::fabs(y - g->y_) * 0.05f;
                    for (const Thing& q : g->all_) { const fl dx = q.x - g->x_; if (q.what == kNone || dx < -16 || dx > 95) continue; const fl near = 1 - dx / 130, dy = std::fabs(q.y - y);
                        if (q.what == kLight) v += dy < 8 && !q.gone ? 1.2f * near : 0; else if (q.what == kPier) v -= dy > q.size - 8 ? 12 * near : 0; else if (q.what == kDrain) v -= dy < 18 ? 9 * near : 0; else if (q.what != kPipe) v -= dy < 12 ? 10 * near : 0; }
                    if (v > best) best = v, want = y;
                }
            }
            const fl d = want - g->y_ - g->vy_ * 0.16f; h.tilt_y = Sat(d * 0.05f, -0.5f, 0.5f); return h;
        }
    } hand_;
    Thing all_[40] = {}; fl x_ = 0, y_ = 55, v_ = 30, vy_ = 0, push_ = 0, roll_ = 0, spin_ = 0, next_ = 0, last_ = 55, safe_ = 0, joy_ = 0, day_ = 0.6f; int dry_ = 5, lights_ = 0, run_ = 0, hundred_ = 0;
};
}  // namespace boat_

Game* BeginBoat(uint32_t seed, int) { return new boat_::BoatGame(seed); }
void CoverBoat(Pen& p, num time) {
    using namespace boat_; static const Tones L = Light(0.66); const fl t = static_cast<fl>(time); constexpr int Q = 20;
    const uint32_t water = Tint(L.back, 0x31566b, 0.45f), deep = Tint(water, 0x0f1a26, 0.28f), shine = Tint(water, L.low, 0.4f); const int at = R(t * 30);
    p.Rect(0, 0, 72, 8, L.top); p.Rect(0, 8, 72, Q - 8, L.mid);
    for (int i = -1; i < 4; ++i) { const int id = at / 3 / 26 + i, x = i * 26 - at / 3 % 26, h = 8 + (id * 5 & 7); p.Rect(x, 16 - h, 23, h + 1, L.back2); p.Rect(x - 1, 15 - h, 25, 1, L.far); for (int u = 0; u < 3; ++u) p.Rect(x + 4 + u * 7, 19 - h, 3, 3, (id + u) % 3 ? L.lamp : L.back); }
    p.Rect(0, 16, 72, 4, L.back); p.Rect(0, 16, 72, 1, L.edge); p.Rect(0, Q, 72, 48 - Q, water); p.Rect(0, Q, 72, 1, deep);
    for (int i = 0; i < 12; ++i) { const int y = Q + 3 + i * 11 % 25, x = (i * 29 + 900 - at * (6 + i % 3) / 6 % 84) % 84 - 6; p.Rect(x, y, 4 + i % 3 * 3, 1, i % 3 ? shine : deep); }
    const int lx = 71 - static_cast<int>(t * 30) % 90; for (int j = 0; j < 4; ++j) p.Rect(lx - 3 + j / 2, 33 + j, 7 - j, 1, j & 1 ? water : Tint(water, 0xffd27a, 0.4f)); if (lx > 48 || lx < 10) p.Draw(kLampArt, lx - 4, 27, Inks{{'w', 0xffb75e}, {'f', 0xfff3c4}, {'p', 0xe3a0b2}});
    Face f; f.pose = Pose::kSit; f.eyes = std::fmod(t, 3.3f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.mouth = lx < 52 && lx > 20 ? Mouth::kOpen : Mouth::kSmile; const fl s = std::sin(t * 2.2f);
    p.Rect(17, 38, 30, 2, deep); Boat(p, 32, 37 + s * 0.8f, s * 0.6f, 0, f);
    for (int i = 0; i < 9; ++i) p.Rect((i * 53 + 720 - static_cast<int>(t * 60)) % 72 < 0 ? 0 : (i * 53 + 72000 - static_cast<int>(t * 60)) % 72, (i * 31 + static_cast<int>(t * 200)) % 48, 1, 3, Tint(L.low, 0xffffff, 0.4f));
}
}  // namespace games
