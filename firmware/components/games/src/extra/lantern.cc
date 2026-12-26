// "Sky lantern": a paper lantern in the night, and the smiley under it. A hum or a breath feeds the flame and it rises; when it is quiet it sinks. A
// card without a microphone, or a room in which nobody wants to hum: A does the same. Stars are gathered, each is a note, and a chain
// of them a tune; from clouds that rain, from birds and from the wires one keeps away. The lamps of the card are the flame.
#include "base.h"

namespace games {
using namespace extra;
const Meta kLanternMeta = {"lantern", "Sky lantern", "天灯", "{n} stars", "{n} 颗星", 0.88f, Meta::kVoice, false, true, false};

namespace lantern_ {
enum What : uint8_t { kNone, kStar, kCloud, kBird, kKite, kTower };
struct Thing { fl x, y, v; uint8_t what, n; bool gone; };
constexpr const char* kStarArt[] = {"...w...", "...w...", "..wyw..", "wwyyyww", "..wyw..", "...w...", "...w..."};
constexpr const char* kCloudArt[] = {".........cccccc.........", ".....cccccccccccc.......", "....ccccccccccccccccc...", "..cccccccccccccccccccc..", ".cccccccccccccccccccccc.", "cccccccccccccccccccccccc", ".ddddddddddddddddddddd..", "...dddddddd..ddddd......"};
constexpr const char* kBirdA[] = {"b.......b", "bb.....bb", ".bbb.bbb.", "...bbb...", "....b...."};
constexpr const char* kBirdB[] = {".........", "...bbb...", ".bbbbbbb.", "bb..b..bb", "b.......b"};

// the lantern: its lower rim at y; heat 0..1
void Lantern(Pen& p, fl x, fl y, fl heat, fl sway, const Face& f, bool out = false) {
    const int X = R(x), Y = R(y);
    static constexpr int8_t half[] = {4, 7, 8, 9, 9, 10, 10, 10, 10, 9, 9, 8, 8, 7};
    const uint32_t cold = 0x7c3a43, warm = 0xf29a56, core = 0xffe9b0; const fl h = out ? 0 : 0.25f + 0.75f * heat;
    if (h > 0.3f) for (int r = 15; r > 12; --r) for (int i = 0; i < 40; ++i) { const fl a = i / 40.0f * 2 * kPiF; if ((i + r) & 1) p.Dot(X + R(std::cos(a) * r), Y - 8 + R(std::sin(a) * r), 0x6b3f4d); }
    for (int j = 0; j < 14; ++j) for (int i = -half[j]; i <= half[j]; ++i) {
        const int xx = X + i + R(sway * (13 - j) * 0.12f); const fl d = std::sqrt(static_cast<fl>(i * i) * 1.1f + (j - 12) * (j - 12) * 0.8f) / 13, k = Sat(h * 1.25f - d * 0.75f);
        uint32_t c = k > 0.55f ? Tint(warm, core, (k - 0.55f) * 2.2f) : Tint(cold, warm, k * 1.8f); if (i == -half[j] || i == half[j] || j == 0) c = Tint(c, 0x2a1620, 0.35f); else if (i == -4 || i == 4) c = Tint(c, 0x2a1620, 0.14f); p.Dot(xx, Y - 14 + j, c);
    }
    p.Rect(X - 7, Y, 15, 1, 0x8b8885);
    if (!out) { const int q = R(2 + heat * 4); p.Rect(X - 1, Y - q, 3, q, 0xf6a13a); p.Rect(X, Y - q - 1, 1, q + 1, 0xfff6e2); }
    p.Line(X - 6, Y + 1, X - 5, Y + 6, 0x8b8885); p.Line(X + 6, Y + 1, X + 5, Y + 6, 0x8b8885);
    Smiley(p, X, Y + 26, f);
}

class LanternGame final : public Stepped {
public:
    explicit LanternGame(uint32_t seed) : Stepped(seed) { hand_.g = this; hand_.skill = Rnd(0.5f, 1.2f); next_ = 190; }
    int Score() const override { return stars_; }
    Player* Auto() override { return &hand_; }

    void Step(const Hands& h, Sink& out) override {
        const fl hard = Sat(x_ / 8000);
        // the breath: what is louder than the room; the room is learnt while it is quiet
        room_ += (h.loud - room_) * (h.loud < room_ ? 0.05f : 0.0006f);
        const fl voice = Sat((h.loud - room_ - 0.06f) * 2.6f), blow = std::max(voice, h.a || h.up || (h.point && h.point_down) ? 1.0f : 0.0f);
        breath_ += (blow - breath_) * 0.2f;
        if (over_) { heat_ *= 0.94f; vy_ = std::min(46.0f, vy_ + 0.6f); y_ = std::min(150.0f, y_ + vy_ * kDt); x_ += 14 * kDt; if (over_t_ == 0) { out.Sound("puff"); out.Sound("over"); } for (int i = 0; i < 6; ++i) lamps[i] = 0; return; }
        heat_ += ((breath_ > heat_ ? breath_ : 0) - heat_) * (breath_ > heat_ ? 0.09f : 0.022f);
        vy_ += ((0.36f - heat_) * 105 - vy_) * 0.045f; y_ += vy_ * kDt; x_ += (34 + 24 * hard + 18 * Sat((x_ - 8000) / 12000)) * kDt; sway_ += (std::sin(t_ * 1.1f) * 0.5f - vy_ * 0.02f - sway_) * 0.05f;
        if (y_ < 13) { y_ = 13; vy_ = std::max(vy_, 0.0f); }
        safe_ = std::max(0.0f, safe_ - kDt); joy_ = std::max(0.0f, joy_ - kDt); 
        if (y_ > 62) { if (safe_ <= 0) { out.Sound("land"); } y_ = 62; vy_ = -26; Hurt(out, 0.34f); }      // the roofs
        while (next_ < x_ + 230) Lay(hard);
        for (Thing& q : all_) {
            if (q.what == kNone) continue;
            if (q.x < x_ - 110) { q.what = kNone; continue; }
            if (q.what == kBird) { q.x -= 16 * kDt; q.y += std::sin(t_ * 2 + q.n) * 9 * kDt; } else if (q.what == kKite) q.y += std::sin(t_ * 1.4f + q.n) * 16 * kDt;
            const fl dx = q.x - x_, dy = q.y - (y_ + 4);
            if (q.what == kStar) {
                if (!q.gone && std::fabs(dx) < 14 && std::fabs(dy) < 20) { q.what = kNone; ++stars_; ++run_; joy_ = 0.4f; cold_ = std::max(0.0f, cold_ - 0.012f); out.Sound("note", q.n); Burst(q.x, q.y, 6, 30, 0.6f, 0xffe9b0); if (stars_ % 25 == 0) out.Sound("hundred", stars_ / 25); }
                else if (dx < -20 && !q.gone) q.gone = true, run_ = 0;
            } else if (q.what == kCloud) { if (std::fabs(dx) < 17 && dy > -34 && dy < 14) { heat_ *= 0.985f; if (dy < -10) { if (safe_ <= 0) out.Sound("splash", 1); Hurt(out, 0.24f); } else if (dy < 14 && std::fabs(dy) < 14) { if (safe_ <= 0) out.Sound("thunder"); Hurt(out, 0.3f); } } }
            else if (q.what == kBird) { if (std::fabs(dx) < 12 && std::fabs(dy) < 15) { if (safe_ <= 0) out.Sound("wind"); Hurt(out, 0.34f); } }
            else if (q.what == kKite) { if (std::fabs(dx) < 13 && std::fabs(dy) < 17) { if (safe_ <= 0) out.Sound("wind"); Hurt(out, 0.34f); } }
            else if (q.what == kTower) { if (std::fabs(dx) < 11 && y_ + 24 > q.y) { if (safe_ <= 0) out.Sound("bell"); vy_ = -30; Hurt(out, 0.34f); } }
        }
        for (int i = 0; i < 5; ++i) lamps[i] = Sat(heat_ * 6 - i * 0.9f) * (safe_ > 0 && static_cast<int>(t_ * 12) & 1 ? 0.3f : 0.8f) + 0.06; lamps[5] = joy_ * 2;
    }

private:
    void Hurt(Sink& out, fl much) { if (safe_ > 0) return; safe_ = 1.7f; cold_ += much; run_ = 0; out.Rumble(80); Burst(x_, y_, 9, 40, 0.7f, 0xf6a13a, 60); if (cold_ >= 1) over_ = true; }
    void Put(What w, fl x, fl y, int n = 0) { for (Thing& q : all_) if (q.what == kNone) { q = {x, y, 0, static_cast<uint8_t>(w), static_cast<uint8_t>(n), false}; return; } }
    void Lay(fl hard) {
        // a wave of stars that goes up and down like a line of music; what stands in the way keeps to the other side
        static constexpr uint8_t tunes[5][8] = {{0, 2, 4, 5, 7, 5, 4, 2}, {4, 5, 7, 9, 7, 5, 4, 5}, {0, 4, 2, 5, 4, 7, 5, 9}, {7, 5, 4, 2, 4, 5, 2, 0}, {2, 4, 7, 4, 5, 9, 7, 10}};
        const auto& tune = tunes[Pick(5)]; const int n = 6 + Pick(3), kind = Pick(x_ < 500 ? 2 : 5); const fl y0 = last_, y1 = Sat(last_ + Rnd(-34, 34), 20, 60);
        for (int i = 0; i < n; ++i) { const fl k = i / (n - 1.0f); Put(kStar, next_ + i * 15, Sat(Lerp(y0, y1, k * k * (3 - 2 * k)) - (tune[i] - 4) * 0.8f + 4, 14, 70), tune[i] + 3); }
        const fl m = next_ + n * 7.5f, my = (y0 + y1) / 2, away = my > 40 ? my - Rnd(33, 40) : my + Rnd(33, 40);
        if (kind == 1) Put(kCloud, m, my > 38 ? std::max(-6.0f, my - 40) : 200); else if (kind == 2) for (int i = 0; i < 2 + Pick(2); ++i) Put(kBird, m + 30 + i * 15, away + (i & 1) * 8, Pick(9));
        else if (kind == 3) Put(kKite, m + 10, away, Pick(9)); else if (kind == 4 && std::max(y0, y1) < 52) Put(kTower, m, 63);
        last_ = y1; next_ += n * 15 + Lerp(52, 26, hard) + Rnd(0, 20);
    }

    void Picture(Pen& p) override {
        const fl day = Sat(0.87f + x_ / 26000, 0.87f, 1); const Tones& L = LightAt(day); const int at = R(x_), LX = 48;
        Sky(p, L, kViewH); Stars(p, L.top, 58, Sat((day - 0.82f) * 7), t_);
        p.Disc(126, 17, 8, Tint(L.top, 0xffe9b0, 0.22f)); p.Disc(126, 17, 6, 0xfff3d6); p.Rect(123, 14, 2, 2, 0xe8d9b4); p.Rect(128, 18, 2, 1, 0xe8d9b4);
        // other lanterns, very far away
        for (int i = 0; i < 6; ++i) { const int x = (i * 41 + 4000 - at / 9) % 180 - 10, y = 14 + (i * 23) % 38 + R(std::sin(t_ * 0.5f + i) * 2); const bool b = std::sin(t_ * 2 + i * 2) > -0.7f; p.Rect(x, y, 2, 3, b ? 0xf2a45e : 0xb96f4a); p.Dot(x, y - 1, 0x7c3a43); p.Dot(x + 1, y - 1, 0x7c3a43); }
        for (int i = -1; i < 5; ++i) { const int id = at / 5 / 46 + i, x = i * 46 - at / 5 % 46, h = 9 + (id * 7 & 7); p.Disc(x + 23, 86 + 10, 22 + h, L.far); }
        for (int i = -1; i < 9; ++i) { const int id = at * 3 / 4 / 23 + i, x = i * 23 - at * 3 / 4 % 23; const uint32_t q = id * 2654435761u; const int h = 5 + (q >> 28) % 8; p.Rect(x, 86 - h, 20, h, L.back3); if (q >> 20 & 1) for (int j = 0; j < 5; ++j) p.Rect(x + 1 + j * 2, 85 - h - j, 18 - 4 * j, 1, L.back); else p.Rect(x - 1, 85 - h, 22, 1, L.back); for (int u = 0; u < 3; ++u) if (q >> (8 + u) & 1) p.Rect(x + 3 + u * 6, 88 - h, 2, 3, L.lamp); }
        for (const Thing& q : all_) {
            const int x = R(q.x - x_) + LX, y = R(q.y); if (q.what == kNone || x < -30 || x > 190) continue;
            switch (q.what) {
                case kStar: { const fl b = std::sin(t_ * 5 + q.x); p.Draw(kStarArt, x - 3, y - 3 + R(b * 0.6f), Inks{{'w', b > 0 ? 0xffe2a0u : 0xd9b36au}, {'y', 0xfffbe8}}); break; }
                case kCloud: if (y > -20) { p.Draw(kCloudArt, x - 12, y - 4, Inks{{'c', Tint(L.far, 0xc8c2d4, 0.35f)}, {'d', Tint(L.far, 0x8e88a4, 0.3f)}}); for (int i = 0; i < 12; ++i) p.Rect(x - 10 + i * 19 % 21, y + 5 + static_cast<int>(i * 11 + t_ * 70) % 28, 1, 3, 0x8fa6c8); } break;
                case kBird: p.Draw(static_cast<int>(t_ * 7 + q.n) & 1 ? Art(kBirdA) : Art(kBirdB), x - 4, y - 2, Inks{{'b', 0xd9d3d7}}); break;
                case kKite: { p.Line(x, y + 5, x + 22, 86, 0x8b8389); for (int j = -5; j <= 5; ++j) { const int w = 5 - std::abs(j); p.Rect(x - w, y + j, w, 1, 0xe93024); p.Rect(x, y + j, w + 1, 1, 0xfbf9f6); } for (int j = 0; j < 4; ++j) p.Rect(x + R(std::sin(t_ * 6 + j) * 2), y + 6 + j * 3, 2, 2, j & 1 ? 0xfbf9f6 : 0xe93024); break; }
                case kTower: { p.Rect(x - 6, y + 8, 13, 90, L.back3); for (int j = 0; j < 9; ++j) p.Rect(x - j * 3 / 4, y - 2 + j, j * 3 / 2 + 1, 1, L.back); p.Rect(x, y - 6, 1, 5, 0xd0a468); p.Disc(x, y + 14, 3, L.lamp); p.Rect(x, y + 12, 1, 3, L.back3); break; }
                default: break;
            }
        }
        Face f; f.face = 1; f.pose = Pose::kFall; f.look[1] = vy_ < -8 ? -1 : 0; f.mouth = breath_ > 0.4f ? Mouth::kO : safe_ > 1 ? Mouth::kO : joy_ > 0 ? Mouth::kOpen : Mouth::kSmile; f.eyes = safe_ > 1.2f ? Eyes::kTight : std::fmod(t_, 3.9f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.tail = Sat(-sway_ * 2, -1, 1);
        if (safe_ <= 0 || safe_ > 1.4f || static_cast<int>(t_ * 14) & 1) Lantern(p, LX, y_, heat_ * (1 - cold_ * 0.4f), sway_, f, over_);
        if (breath_ > 0.3f && !over_) for (int i = 0; i < 3; ++i) { const int k = static_cast<int>(t_ * 26 + i * 4) % 12; p.Dot(LX + 3 + i, R(y_) + 11 - k, 0xfbf9f6); }
        Sparks(p, x_ - LX, 0);
        Number(p, stars_, 5, 5, 0xffe9b0, 0x1c1b1f);
        for (int i = 0; i < 3; ++i) { const bool on = cold_ < (3 - i) * 0.34f - 0.02f; p.Rect(5 + i * 5, 14, 3, 4, 0x1c1b1f); p.Rect(6 + i * 5, 14, 1, 3, on ? 0xf6a13a : 0x5b4a52); }
    }

    struct Hand final : Player {
        LanternGame* g = nullptr; fl skill = 1, want = 40; int n = 0;
        Hands Step() override {
            Hands h;
            if (n++ % 9 == 0) {
                fl best = 1e9f; want = 40;
                for (const Thing& q : g->all_) { const fl dx = q.x - g->x_; if (q.what == kStar && dx > 4 && dx < best) best = dx, want = q.y - 4; }
                for (const Thing& q : g->all_) { const fl dx = q.x - g->x_; if (q.what > kStar && dx > -14 && dx < 46 && q.y < 100 && std::fabs(q.y - want) < 24) want = q.what == kTower ? q.y - 34 : q.what == kCloud ? q.y + 44 > 60 ? q.y - 20 : q.y + 44 : q.y > want ? q.y - 26 : q.y + 26; }
                want = Sat(want + g->Rnd(-3, 3) * skill, 14, 56);
            }
            const fl ahead = g->y_ + g->vy_ * 0.42f; h.loud = ahead > want ? 0.55f : 0.02f; return h;
        }
    } hand_;
    Thing all_[36] = {}; fl x_ = 0, y_ = 44, vy_ = 0, heat_ = 0.36f, breath_ = 0, room_ = 0.02f, sway_ = 0, next_ = 0, last_ = 40, safe_ = 0, joy_ = 0, cold_ = 0; int stars_ = 0, run_ = 0;
};
}  // namespace lantern_

Game* BeginLantern(uint32_t seed, int) { return new lantern_::LanternGame(seed); }
void CoverLantern(Pen& p, num time) {
    using namespace lantern_; static const Tones L = Light(0.93); const fl t = static_cast<fl>(time); Sky(p, L, 48); Stars(p, L.top, 30, 0.8f, t);
    for (int i = 0; i < 5; ++i) { const int x = (i * 37 + 700 - static_cast<int>(t * (3 + i % 3))) % 84 - 6, y = 8 + i * 17 % 27 - R(std::sin(t * 0.6f + i) * 2); p.Rect(x, y, 2, 3, std::sin(t * 2 + i * 2) > -0.7f ? 0xf2a45e : 0xb96f4a); p.Rect(x, y - 1, 2, 1, 0x7c3a43); }
    for (int i = 0; i < 5; ++i) { const int h = 4 + i * 5 % 7; p.Rect(i * 16 - 2, 48 - h, 14, h, L.back3); p.Rect(i * 16 - 3, 47 - h, 16, 1, L.back); p.Rect(i * 16 + 2, 50 - h, 2, 2, L.lamp); }
    const fl q = std::fmod(t, 2.6f), heat = q < 1.1f ? 0.95f : 0.45f + 0.3f * std::sin(t * 9) * 0.2f, y = 19 + std::sin((t - 0.6f) / 2.6f * 2 * kPiF) * 3.4f;
    Face f; f.pose = Pose::kFall; f.look[1] = -1; f.mouth = q < 1.1f ? Mouth::kO : Mouth::kSmile; f.tail = std::sin(t); f.eyes = q > 2 && q < 2.12f ? Eyes::kShut : Eyes::kOpen; Lantern(p, 36, y, heat, std::sin(t * 1.2f) * 0.6f, f);
}
}  // namespace games
