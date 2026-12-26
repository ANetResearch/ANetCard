// "Night fishing": the smiley sits on the pier. A is held to swing the rod and let go to cast; up and down set how deep the hook hangs. The hand
// feels what happens under water: small ticks of the motor are a fish that tries, a long one with all lamps on is a bite, and then
// A, or a quick lift of the card, sets the hook. Reeling in: A pulls, and the lamps show how tight the line is; when all of them are lit it is about to
// break. A night has 150 seconds, the moon goes round, and at the end all fish are laid in one row.
#include "base.h"

namespace games {
using namespace extra;
const Meta kFishMeta = {"fish", "Night fishing", "夜钓", "{n} cm", "{n} 厘米", 0.94f, Meta::kA, true, false, false};

namespace fish_ {
constexpr int SEA = 42, BED = 84; constexpr fl kNight = 150;
constexpr fl TIPX = 47, TIPY = 17;
enum class Do : uint8_t { kReady, kSwing, kFly, kWait, kBite, kReel, kShow, kLost };
struct Fish { fl x, y, v, len, turn; uint8_t kind; bool on; };      // kind: 0 silver 1 red 2 eel 3 moon fish 4 a letter in a bottle 5 a boot
struct Look { uint32_t body, back, belly; fl from, to, pull; };
constexpr Look kLooks[] = {{0xb9c4cc, 0x7d8fa0, 0xe8eef2, 9, 18, 0.5f}, {0xd9694a, 0x9c3f3a, 0xf2b48a, 20, 34, 0.75f}, {0x6f7f5a, 0x465038, 0xb3bd8a, 42, 64, 0.95f}, {0xf3e3b0, 0xc9ac6a, 0xfffbe8, 66, 96, 1.2f}, {0x7fb08f, 0x4c7a60, 0xcfeadb, 25, 25, 0.3f}, {0x6b4a3a, 0x46302a, 0x8f6650, 0, 0, 0.35f}};

// a fish, its mouth at x when it looks to the right; dark: only its shadow (0..1)
void DrawFish(Pen& p, int kind, fl x, fl y, fl len, int face, fl t, fl dark, uint32_t sea) {
    const Look& k = kLooks[kind]; auto c = [&](uint32_t v) { return Tint(v, sea, dark); }; const int X = R(x), Y = R(y);
    if (kind == 4) { p.Rect(X - 4 * face - 4, Y - 2, 8, 5, c(k.body)); p.Rect(X - 4 * face - 3, Y - 1, 5, 3, c(0xfbf9f6)); p.Rect(X - 4 * face + 4, Y - 1, 3, 3, c(k.back)); p.Rect(X - 4 * face + 7, Y - 1, 2, 3, c(0xa66f4e)); return; }
    if (kind == 5) { p.Rect(X - 5, Y - 5, 5, 8, c(k.body)); p.Rect(X - 5, Y + 1, 10, 3, c(k.body)); p.Rect(X - 5, Y + 4, 11, 1, c(k.back)); p.Rect(X - 5, Y - 5, 5, 1, c(k.belly)); return; }
    const int n = std::max(8, R(6 + len * 0.3f)), h = kind == 2 ? 2 : kind == 3 ? R(n * 0.34f) : R(n * 0.24f) + 1;
    for (int i = 0; i < n; ++i) {
        const fl q = i / (n - 1.0f), w = kind == 2 ? 1.6f * std::min(1.0f, (1 - q) * 5 + 0.4f) : h * std::sin(std::min(1.0f, q * 1.15f + 0.12f) * kPiF * 0.93f), wave = std::sin(t * 9 - q * 5) * q * (kind == 2 ? 2.4f : 1.1f); const int xx = X - face * i, y0 = Y + R(wave - w), y1 = Y + R(wave + w);
        for (int yy = y0; yy <= y1; ++yy) p.Dot(xx, yy, c(yy <= y0 + (y1 - y0) / 3 ? k.back : yy >= y1 - (y1 - y0) / 4 ? k.belly : k.body));
    }
    const int tx = X - face * n, ty = Y + R(std::sin(t * 9 - 5) * (kind == 2 ? 2.4f : 1.1f)); for (int i = 0; i < 3 + n / 9; ++i) p.Rect(tx - face * i, ty - i, 1, 2 * i + 1, c(k.back));
    if (dark < 0.85f) { p.Dot(X - face * 2, Y - 1, c(0x0c0b0e)); if (n > 14) for (int i = 5; i < n - 5; i += 4) p.Dot(X - face * i, Y, c(k.back)); }
}

class FishGame final : public Stepped {
public:
    explicit FishGame(uint32_t seed) : Stepped(seed) { hand_.g = this; for (Fish& f : all_) Spawn(f, true); }
    int Score() const override { return sum_; }
    Player* Auto() override { return &hand_; }

    void Step(const Hands& h, Sink& out) override {
        if (over_) { if (over_t_ == 0) out.Sound("over"); return; }
        const bool a = h.a || (h.point && h.point_down), press = a && !was_; was_ = a;
        lift_ += (h.tilt_y - lift_) * 0.08f; const bool flick = h.tilt_y - lift_ < -0.28f;      // a quick lift of the upper edge
        do_t_ += kDt; joy_ = std::max(0.0f, joy_ - kDt); tug_ *= 0.86f; for (num& l : lamps) l *= 0.86;
        if (h.up) deep_ -= 22 * kDt; if (h.down) deep_ += 22 * kDt; if (h.wheel) deep_ += h.wheel * 2; deep_ = Sat(deep_, 5, BED - SEA - 5);
        for (int i = 0; i < kFish; ++i) if (i != on_) Swim(all_[i], i);
        switch (do_) {
            case Do::kReady: if (t_ > kNight) { over_ = true; break; } if (press) Go(Do::kSwing); break;
            case Do::kSwing: power_ = 0.5f - 0.5f * std::cos(do_t_ * 2.6f); for (int i = 0; i < 5; ++i) lamps[i] = power_ * 5 > i ? 0.7 : 0.05; if (!a) { bx_ = TIPX; by_ = TIPY; vx_ = 52 + 68 * power_; vy_ = -62; out.Sound("wind"); Go(Do::kFly); } break;
            case Do::kFly: bx_ += vx_ * kDt; by_ += vy_ * kDt; vy_ += 150 * kDt; if (by_ > SEA) { by_ = SEA; hook_ = 0; out.Sound("splash", 1); Burst(bx_, SEA, 8, 34, 0.5f, 0xcfe3ee, 90); Go(Do::kWait); } break;
            case Do::kWait: {
                hook_ += (deep_ - hook_) * 0.05f; by_ = SEA + tug_;
                if (press) { Go(Do::kReady); out.Sound("wheel", 4); break; }
                if (bite_ < 0) { for (int i = 0; i < kFish; ++i) { Fish& f = all_[i]; const fl dx = bx_ - f.x, dy = SEA + hook_ - f.y; if (hook_ > 4 && std::fabs(dx) < 15 && std::fabs(dy) < 7 && dx * f.v > 0 && f.turn <= 0) { on_ = bite_ = i; tries_ = 1 + Pick(3); try_ = 0.35f; break; } } break; }
                Fish& f = all_[on_]; const fl dir = f.v > 0 ? 1 : -1; f.x += (bx_ - dir * 3 - f.x) * 0.1f; f.y += (SEA + hook_ - f.y) * 0.1f; try_ -= kDt;
                if (try_ <= 0) {
                    if (tries_-- > 0) { tug_ = 2.4f; out.Sound("tick", 1); out.Rumble(22); lamps[2] = 0.8; try_ = Rnd(0.35f, 1.0f); }
                    else { tug_ = 7; out.Sound("ping", 4); out.Rumble(110); Go(Do::kBite); }
                } break;
            }
            case Do::kBite: tug_ = 6 + std::sin(do_t_ * 30) * 2; by_ = SEA + tug_; for (num& l : lamps) l = 1;
                if (press || flick) { Go(Do::kReel); tired_ = 0; pull_ = 0.45f; slack_ = 0; out.Sound("take", 3); out.Rumble(40); }
                else if (do_t_ > 0.75f) { Fish& f = all_[on_]; f.turn = 4; f.v = -f.v * 1.6f; Free(); out.Sound("puff"); Go(Do::kWait); }
                break;
            case Do::kReel: {      // the fish pulls in bouts; A pulls, too
                Fish& f = all_[on_]; const Look& k = kLooks[f.kind]; const fl big = (0.55f + f.len * 0.009f) * std::max(0.35f, 1 - tired_); tired_ += kDt * (a ? 0.045f : 0.02f); bout_ -= kDt; if (bout_ <= 0) { strong_ = !strong_; bout_ = strong_ ? Rnd(0.5f, 1.3f) : Rnd(0.6f, 1.5f); if (strong_) out.Rumble(45); }
                const fl fish = strong_ ? k.pull * big : k.pull * 0.2f; pull_ += ((a ? 0.42f : -0.5f) + fish * (a ? 0.62f : 0.32f)) * kDt * 1.25f; pull_ = std::max(0.0f, pull_);
                const fl come = a ? 27 - fish * 16 : -fish * 13; bx_ -= come * kDt; hook_ += ((a ? 6 : 16) + std::sin(t_ * 5) * 5 - hook_) * 0.03f; bx_ = std::min(156.0f, bx_); by_ = SEA; f.x = bx_; f.y = SEA + hook_ + std::sin(t_ * 11) * (strong_ ? 1.6f : 0.4f); f.v = std::fabs(f.v);
                if (a && std::fmod(do_t_, 0.12f) < kDt) out.Sound("wheel", 2 + R(pull_ * 6)); if (strong_ && std::fmod(do_t_, 0.2f) < kDt) Fly(bx_ + Rnd(-3, 3), SEA, Rnd(-20, 20), -30, 0.4f, 0xcfe3ee, 120);
                for (int i = 0; i < 5; ++i) lamps[i] = pull_ * 5 > i ? (pull_ > 0.8f && static_cast<int>(t_ * 14) & 1 ? 0.2 : 0.8) : 0.03; lamps[5] = pull_ > 0.8f;
                slack_ = pull_ < 0.04f ? slack_ + kDt : 0;
                if (pull_ > 1) { out.Sound("hit"); out.Rumble(70); f.turn = 5; f.v = 40; Free(); Go(Do::kLost); } else if (slack_ > 1.3f) { f.turn = 4; Free(); out.Sound("puff"); Go(Do::kLost); }
                else if (bx_ < 58) { caught_ = f; const int cm = R(f.len); sum_ += cm; if (row_ < 24) laid_[row_++] = f; joy_ = 1.6f; out.Sound(cm > 60 ? "best" : "friend"); if (f.kind == 4) out.Sound("bell"); out.Rumble(60); Burst(56, SEA, 14, 50, 0.7f, 0xe8f1f6, 100); Spawn(f, false); Free(); Go(Do::kShow); }
                break;
            }
            case Do::kShow: if (do_t_ > 1.5f || (press && do_t_ > 0.4f)) Go(Do::kReady); break;
            case Do::kLost: if (do_t_ > 0.8f) Go(Do::kReady); break;
        }
        if (t_ > kNight + (do_ == Do::kReel ? 25 : 2)) { over_ = true; Free(); }      // morning; a fish on the line may still come in
        if (t_ > kNight - 10 && std::fmod(t_, 1.0f) < kDt && t_ < kNight) out.Sound("tick", static_cast<int>(t_));
    }

private:
    static constexpr int kFish = 9;
    void Go(Do d) { do_ = d; do_t_ = 0; }
    void Free() { on_ = bite_ = -1; }
    void Spawn(Fish& f, bool first) {
        const fl q = Rnd(); f.kind = q < 0.42f ? 0 : q < 0.7f ? 1 : q < 0.83f ? 2 : q < 0.9f ? 3 : q < 0.95f ? 4 : 5; const Look& k = kLooks[f.kind]; f.len = Rnd(k.from, k.to); const bool right = Rnd() < 0.5f; f.v = (right ? 1 : -1) * Rnd(6, 14) * (f.kind == 0 ? 1.4f : f.kind > 3 ? 0.4f : 1);
        f.x = first ? Rnd(60, 160) : right ? 40 : 184; f.y = SEA + (f.kind == 0 ? Rnd(6, 20) : f.kind == 3 ? Rnd(26, 36) : f.kind == 5 ? 38 : Rnd(10, 36)); f.turn = first ? 0 : 1; f.on = true;
    }
    void Swim(Fish& f, int) { f.turn = std::max(0.0f, f.turn - kDt); f.x += f.v * kDt * (f.turn > 1 ? 2.4f : 1); f.y += std::sin(t_ * 1.3f + f.len) * 2 * kDt; if (f.x > 186 || f.x < 38) { if (Rnd() < 0.5f) f.v = -f.v, f.x = Sat(f.x, 39, 185); else Spawn(f, false); } }

    void Picture(Pen& p) override {
        const fl day = Sat(0.9f + t_ / kNight * 0.1f, 0.9f, 1); const Tones& L = LightAt(day); const uint32_t sea = Tint(L.back, 0x1b3b52, 0.6f), deep = Tint(sea, 0x060a12, 0.55f), shine = Tint(sea, 0xfff3d6, 0.5f);
        Sky(p, L, SEA); Stars(p, L.top, 34, 0.9f, t_);
        const fl m = Sat(t_ / kNight); const int mx = R(60 + 92 * m), my = R(13 - 8 * std::sin(m * kPiF) + 14 * std::max(0.0f, m - 0.8f) * 5); p.Disc(mx, my, 7, Tint(L.top, 0xffe9b0, 0.22f)); p.Disc(mx, my, 5, 0xfff3d6); p.Rect(mx - 2, my - 2, 2, 2, 0xe8d9b4);
        for (int i = 0; i < 7; ++i) { const int h = 3 + i * 29 % 7; p.Rect(60 + i * 15, SEA - h, 13, h, L.back3); if (i & 1) p.Rect(64 + i * 15, SEA - h + 2, 2, 2, L.lamp); }
        // the sea, darker towards its bed, and the path of the moon
        for (int y = SEA; y < BED; ++y) p.Rect(0, y, 160, 1, Tint(sea, deep, (y - SEA) / static_cast<fl>(BED - SEA)));
        for (int i = 0; i < 14; ++i) { const int w = 9 - i / 2, x = mx + R(std::sin(t_ * 2 + i * 1.7f) * (2 + i * 0.3f)); if (i & 1) p.Rect(x - w / 2, SEA + 1 + i, w, 1, Tint(shine, sea, i * 0.07f)); }
        for (int x = 0; x < 160; ++x) p.Dot(x, SEA + (std::sin(x * 0.22f + t_ * 1.6f) > 0.55f ? -1 : 0), shine);
        p.Rect(0, BED, 160, 2, L.ground2); for (int i = 0; i < 9; ++i) { const int x = 50 + i * 13; for (int j = 0; j < 5 + i % 4; ++j) p.Dot(x + R(std::sin(t_ * 1.2f + j * 0.7f + i) * j * 0.25f), BED - j, Tint(0x3f6b57, deep, 0.4f)); }
        for (const Fish& f : all_) { const bool on = &f == &all_[on_ < 0 ? 0 : on_] && on_ >= 0; const int face = on && do_ == Do::kReel ? -1 : f.v > 0 ? 1 : -1; const fl d = (f.y - SEA) / 60; DrawFish(p, f.kind, f.x, f.y, f.len, face, t_ + f.len, on ? 0.1f : 0.25f + d * 0.5f, deep); }
        // the pier
        const uint32_t wood = Tint(0x8a6248, L.back, 0.45f), top = Tint(0xb98a66, L.low, 0.2f), dark = Tint(0x3f2c26, L.back, 0.3f);
        for (int x : {6, 24, 41}) { p.Rect(x, 36, 4, 50, wood); p.Rect(x, 36, 1, 50, top); p.Rect(x + 3, 36, 1, 50, dark); }
        p.Rect(0, 32, 48, 5, wood); p.Rect(0, 32, 48, 1, top); p.Rect(0, 36, 48, 1, dark); for (int x = 7; x < 48; x += 8) p.Rect(x, 33, 1, 3, dark);
        p.Rect(3, 22, 1, 10, dark); p.Rect(1, 17, 5, 5, 0xffe2a0); p.Rect(1, 16, 5, 1, dark); p.Rect(0, 22, 7, 1, dark);      // a lamp
        { const int up = std::sin(t_ * 1.7f) > 0.2f; const uint32_t c = 0x1c1b1f; p.Rect(9, 27, 7, 5, c); p.Rect(13, 23, 5, 5, c); p.Dot(13, 22, c); p.Dot(17, 22, c); p.Rect(8, 25 - up, 1, 5, c); p.Dot(7, 25 - up, c); if (std::fmod(t_, 4.1f) > 0.15f) { p.Dot(15, 25, 0xf6df8a); p.Dot(17, 25, 0xf6df8a); } }      // the cat waits for its share
        const fl bend = do_ == Do::kSwing ? -power_ * 9 : do_ == Do::kReel ? pull_ * 7 : do_ == Do::kBite ? 4 : 0;
        Face f; f.pose = Pose::kSit; f.leg = R(std::sin(t_ * 1.4f)); f.mouth = joy_ > 0 ? Mouth::kOpen : do_ == Do::kBite || do_ == Do::kLost ? Mouth::kO : do_ == Do::kReel ? Mouth::kFlat : Mouth::kSmile; f.eyes = do_ == Do::kReel && pull_ > 0.6f ? Eyes::kTight : std::fmod(t_, 3.3f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.look[1] = do_ == Do::kWait ? 1 : 0; Smiley(p, 28, 33, f);
        const fl tx = TIPX + (do_ == Do::kSwing ? -power_ * 22 : 0) + bend * 0.3f, ty = TIPY + (do_ == Do::kSwing ? -power_ * 6 : std::fabs(bend)); p.Line(33, 28, tx - 6, ty + 3, 0xd9a77c); p.Line(tx - 6, ty + 3, tx, ty, 0xf0cf9e);
        if (do_ == Do::kFly || do_ == Do::kWait || do_ == Do::kBite || do_ == Do::kReel) {
            const uint32_t line = do_ == Do::kReel ? Tint(0xe8e5e2, 0xe93024, Sat(pull_ * 1.4f - 0.4f)) : 0xb0a9ae; const fl sag = do_ == Do::kReel ? (1 - pull_) * 8 : do_ == Do::kWait ? 9 : 2; fl ox = tx, oy = ty;
            for (int i = 1; i <= 8; ++i) { const fl k = i / 8.0f, x = Lerp(tx, bx_, k), y = Lerp(ty, by_, k) + std::sin(k * kPiF) * sag; p.Line(ox, oy, x, std::min(y, static_cast<fl>(do_ == Do::kFly ? 90 : SEA)), line); ox = x; oy = y; }
            if (do_ != Do::kReel) { const int X = R(bx_), Y = R(by_); p.Rect(X - 1, Y - 3, 3, 3, 0xe93024); p.Rect(X - 1, Y, 3, 2, 0xfbf9f6); p.Dot(X, Y - 4, 0x1c1b1f); }
            if (do_ != Do::kFly) { p.Line(bx_, SEA + 2, bx_, SEA + hook_, Tint(0xb0a9ae, sea, 0.45f)); if (do_ == Do::kWait) { p.Dot(R(bx_), R(SEA + hook_) + 1, 0xe8e5e2); p.Dot(R(bx_) - 1, R(SEA + hook_) + 1, 0xe8e5e2); p.Dot(R(bx_) - 2, R(SEA + hook_), 0xe8e5e2); } }
        }
        if (do_ == Do::kBite) { p.Rect(R(bx_) - 1, SEA - 17, 3, 7, 0xe93024); p.Rect(R(bx_) - 1, SEA - 8, 3, 3, 0xe93024); p.Box(R(bx_) - 2, SEA - 18, 5, 14, 0x1c1b1f); }
        if (do_ == Do::kShow && do_t_ < 1.5f) {      // what it was, held up
            const fl k = Sat(do_t_ * 5), w = 6 + caught_.len * 0.3f + 4; const int cx = 96, y = R(26 - 4 * k); p.Rect(cx - R((w / 2 + 14) * k), y - 12, R((w + 28) * k), 25, 0x1c1b1f); if (k >= 1) { p.Box(cx - R(w / 2 + 14), y - 12, R(w + 28), 25, 0x8a8388); DrawFish(p, caught_.kind, cx + w / 2 - 2, y - 3, caught_.len, 1, 0, 0, 0); const int cm = R(caught_.len); Number(p, cm, cx - (cm > 9 ? 5 : 2), y + 5, cm > 60 ? 0xf6d28d : 0xfbf9f6, 0x1c1b1f); }
        }
        if (over_) for (int i = 0; i < row_ && i < over_t_ * 14; ++i) DrawFish(p, laid_[i].kind, 62 + i % 6 * 18, SEA + 8 + i / 6 * 9, std::min(30.0f, laid_[i].len), 1, 0, 0, 0);
        Sparks(p); Number(p, sum_, 160 - (sum_ > 999 ? 24 : sum_ > 99 ? 19 : sum_ > 9 ? 14 : 9), 5, 0xfbf9f6, 0x1c1b1f);
    }

    struct Hand final : Player {
        FishGame* g = nullptr; fl wait = 0, to = 0.6f, late = 0.2f;
        Hands Step() override {
            Hands h; wait -= kDt;
            switch (g->do_) {
                case Do::kReady: if (wait < -0.4f) { to = g->Rnd(0.35f, 1); late = g->Rnd(0.12f, 0.8f); h.a = true; } break;
                case Do::kSwing: h.a = g->power_ < to || g->do_t_ < 0.2f; wait = 0; break;
                case Do::kWait: { fl best = 1e9f, y = 20; for (const Fish& f : g->all_) { const fl d = std::fabs(f.x - g->bx_) + (f.v * (g->bx_ - f.x) < 0 ? 60 : 0) - f.len * 0.3f; if (d < best) best = d, y = f.y - SEA; } h.down = g->deep_ < y - 2; h.up = g->deep_ > y + 2; if (g->do_t_ > 16 && g->bite_ < 0) h.a = true; wait = 0; break; }
                case Do::kBite: if (g->do_t_ < 0.02f) late = g->Rnd(0.12f, 0.95f); h.a = g->do_t_ > late; break;
                case Do::kReel: h.a = g->pull_ < (g->strong_ ? 0.62f : 0.8f); wait = 0; break;
                default: break;
            }
            return h;
        }
    } hand_;
    Fish all_[kFish] = {}, caught_{}, laid_[24] = {}; Do do_ = Do::kReady; bool was_ = true, strong_ = false; int on_ = -1, bite_ = -1, tries_ = 0, sum_ = 0, row_ = 0;
    fl do_t_ = 0, power_ = 0, bx_ = 0, by_ = 0, vx_ = 0, vy_ = 0, hook_ = 0, deep_ = 16, try_ = 0, tug_ = 0, pull_ = 0, tired_ = 0, slack_ = 0, bout_ = 0, joy_ = 0, lift_ = 0;
};
}  // namespace fish_

Game* BeginFish(uint32_t seed, int) { return new fish_::FishGame(seed); }
void CoverFish(Pen& p, num time) {
    using namespace fish_; static const Tones L = Light(0.95); const fl t = static_cast<fl>(time); constexpr int S = 27; const uint32_t sea = Tint(L.back, 0x1b3b52, 0.6f), deep = Tint(sea, 0x060a12, 0.55f), shine = Tint(sea, 0xfff3d6, 0.5f);
    Sky(p, L, S); Stars(p, L.top, 22, 0.9f, t); p.Disc(56, 9, 6, Tint(L.top, 0xffe9b0, 0.22f)); p.Disc(56, 9, 4, 0xfff3d6);
    for (int y = S; y < 48; ++y) p.Rect(0, y, 72, 1, Tint(sea, deep, (y - S) / 21.0f)); for (int x = 0; x < 72; ++x) p.Dot(x, S + (std::sin(x * 0.25f + t * 1.6f) > 0.5f ? -1 : 0), shine); for (int i = 1; i < 8; i += 2) p.Rect(56 - (8 - i / 2) / 2 + R(std::sin(t * 2 + i)), S + 1 + i, 8 - i / 2, 1, shine);
    const fl u = std::fmod(t, 4.2f), tug = u > 2.6f && u < 3.4f ? 3 + std::sin(t * 30) : u > 1.5f && u < 1.6f ? 1.5f : 0;
    DrawFish(p, 1, u < 2.6f ? Lerp(-4, 44, std::min(1.0f, u / 2.4f)) : 46 + (u > 3.4f ? (u - 3.4f) * 60 : 0), 39, 26, 1, t, 0.25f, deep); DrawFish(p, 0, 78 - std::fmod(t * 9, 100), 33, 12, -1, t, 0.5f, deep);
    p.Rect(4, 24, 3, 24, 0x4b3a3a); p.Rect(18, 24, 3, 24, 0x4b3a3a); p.Rect(0, 22, 26, 3, 0x7a5a48); p.Rect(0, 22, 26, 1, 0xa88468);
    Face f; f.pose = Pose::kSit; f.leg = R(std::sin(t * 1.4f)); f.mouth = tug > 2 ? Mouth::kO : Mouth::kSmile; Smiley(p, 13, 23, f); p.Line(19, 18, 35, 9 + tug * 0.6f, 0xd9a77c); p.Line(35, 9 + tug * 0.6f, 47, S - 2 + tug, 0xb0a9ae); p.Line(47, S, 47, 38, Tint(0xb0a9ae, sea, 0.5f)); p.Rect(46, S - 3 + R(tug), 3, 2, 0xe93024); p.Rect(46, S - 1 + R(tug), 3, 2, 0xfbf9f6);
}
}  // namespace games
