// How it looks out on the water: the picture in its order from the sky to the letters in front, the signs, the one who fishes, rod and line, and what the fight shows.
// It reads what the rules know (sea.h) and decides nothing.
#include "sea.h"

#include <cstdio>

#include "piece.h"

namespace games::tide {
namespace sea {
namespace {
constexpr int kCW = kPocket ? 1 : 100, kCH = kPocket ? 1 : 58;      // the picture of an animal in the air; the pocket paints it anew each time
}  // namespace

class Sea final : public SeaRules {
public:
    explicit Sea(App& a) : SeaRules(a), cut_(kCW, kCH) {}
    void Draw(Pen& p) override;

private:
    void Murk(Pen& p, int surf);
    void Smudge(Pen& p, int x, int y, int n, int shape, bool right, fl dark, int surf) const;
    void Show(Pen& p, const Sign& q, int cam, int surf) const;
    void Hero(Pen& p, int x, int y);
    void Line(Pen& p, int cam, int surf, int hy);
    void Front(Pen& p, int cam, int surf);
    void Gauge(Pen& p);
    void Sways(Pen& p, fl sx, fl fx, int surf) const;
    void Water(Pen& p, fl fx, int surf) const;
    fl EntryX() const { return bout_.Now() == boHold && !bout_.Showing() ? Around() + (0.5f - bout_.Rod()) * kSwing_ : FishX(); }      // where the line enters the water
    fl ShadowX() const { return bout_.Now() == boHold && !bout_.Showing() ? Around() + (0.5f - bout_.Mark()) * kSwing_ : FishX(); }
    static constexpr fl kSwing_ = 64;      // hold: pixels from the lowest rod to the highest

    void Behind(Pen& p, int cam, int surf, fl t);

    fl passed_ = 0.016f, at_ = 0;      // seconds since the picture before (the full edition is steady enough to take them as given)
    Pen cut_; fl spun_ = 0; int drawn_ = 0, surf_ = -99, painted_ = -1, panned_ = 0;      // the animal in the air, painted for every second picture; what the sheet behind the picture shows
};

void Sea::Draw(Pen& p) {
    const int cam = To(cam_), surf = kSurf - To(cam_y_) - (do_ == dFight || do_ == dLand ? 4 : 0); const fl t = g.t; const World& w = g.w;
    if (kPocket) passed_ = Sat(g.t - at_, 0.005f, 0.2f), at_ = g.t; Behind(p, cam, surf, t); Skin(p, air_, place_, cam, surf, t); for (const Sign& q : signs_) if (q.life > 0) Show(p, q, cam, surf);
    const int deep = DeepOf(place_); if (!deep) Hollow(p, surf, To(do_ == dFight ? FishX() : bx_ - cam), To(surf + (do_ == dFight ? FishY() : hook_)));
    if (on_ >= 0 && all_[on_].find < 0 && do_ == dWait && tell_ == 0 && clear_ > 0.6f && all_[on_].y < 40) Smudge(p, To(all_[on_].x) - cam, To(all_[on_].y) + surf, all_[on_].n, Shape(all_[on_].fish), all_[on_].face > 0, 0.16f * clear_, surf);      // in clear water one sees that something comes
    const fl rock = surf > -30 ? std::sin(t * 1.3f) * (sky_ == kStormy ? 1.9f : 0.7f) : 0; const bool shore = World::Shore(place_); const int hy = surf - (shore ? scene_ == kPier ? 10 : 9 : w.s.boat >= 4 ? 9 : w.s.boat == 3 ? 8 : 7) + (shore ? 0 : To(rock));
    if (cam < 80) { if (shore) Bank(p, air_, place_, cam, surf); else Boat(p, w.s.boat, 26 - cam, surf + 1 + To(rock), t, air_, air_.dark > 0.3f); Hero(p, kHeroX - cam, hy); }
    Line(p, cam, surf, hy);
    for (const Drop& d : drops_) if (d.life > 0) p.Rect(To(d.x) - cam, To(d.y) + surf, 1 + (d.life > 0.35f), 1, d.c);
    Weather(p, air_, t, sky_ == kStormy ? 4 : 1, surf);
    if (flash_ > 0) { flash_ -= passed_; if (R(flash_ * 40) & 1) for (int i = 0; i < 160 * std::max(0, surf); ++i) p.data[i] = Tint(p.data[i] & 0xffffff, 0xf1eee6, 0.45f) | kInk; }
    Front(p, cam, surf);
}
// What stands and what is under water is painted in turn on a sheet that stays: the whole at once would take the card longer than a picture has.
void Sea::Behind(Pen& p, int cam, int surf, fl t) {
    const World& w = g.w; ++drawn_; const bool all = surf != surf_ || (!kPocket && minute_ != painted_) || g.Since() < 0.03f || (kPocket && pocket_room.anew), pan = cam != panned_; surf_ = surf; painted_ = minute_; panned_ = cam;
    const bool above = all || (pan ? drawn_ & 1 : drawn_ % 4 == 0), below = all || (pan ? !(drawn_ & 1) : drawn_ % 4 == 2); const auto sky = [&](Pen& s) { Heaven(s, air_, surf, t, w.Moon(), w.s.minute, cam); Backdrop(s, air_, place_, cam, surf, t); };
    const auto water = [&](Pen& s) { UnderWater(s, air_, place_, cam, surf, kWaters[place_].layers, t); Murk(s, surf); Ground(s, air_, place_, cam, surf, kWaters[place_].layers, t); };
    if constexpr (kPocket) {      // painted in the picture itself; what is new goes to the sheet, what is old comes from there
        const int cut = std::clamp(surf, 0, 86); pocket_room.anew = false; if (above) sky(p), KeepRows(p, 0, cut); else TakeRows(p, 0, cut); if (below) water(p), KeepRows(p, cut, 86); else TakeRows(p, cut, 86);
    } else { Pen& s = Scratch(0); if (above) sky(s); if (below) water(s); std::memcpy(p.data, s.data, 160 * 86 * 4); }
}
void Sea::Murk(Pen& p, int surf) {      // what one does not see: the water closes over the ground, the sooner the less clear it is
    const fl m = 1 - clear_; for (int y = std::max(0, surf + 1); y < 86; ++y) { const fl d = static_cast<fl>(y - surf), k = Sat(m * (0.18f + d / 34) * 1.15f - 0.08f, 0, 0.94f); if (k < 0.03f) continue; const uint32_t c = Tint(air_.sea, air_.deep, Sat(d / (kWaters[place_].layers * kLayer))); const int a = R(k * 256), b = 256 - a; const uint32_t rb = (c & 0xff00ff) * a, gg = (c & 0xff00) * a; uint32_t* o = p.data + y * 160; for (int x = 0; x < 160; ++x) o[x] = kInk | (((o[x] & 0xff00ff) * b + rb) >> 8 & 0xff00ff) | (((o[x] & 0xff00) * b + gg) >> 8 & 0xff00); }
}
void Sea::Smudge(Pen& p, int x, int y, int n, int shape, bool right, fl dark, int surf) const {      // a body as one sees it from above through moving water: no more than a darker place
    static constexpr fl high[4] = {0.24f, 0.46f, 0.1f, 0.34f}; const uint32_t ink = Tint(air_.deep, 0x07080e, 0.6f); const fl h = std::max(1.0f, n * high[shape]) * 0.5f, half = n * 0.5f;
    for (int i = -To(half); i <= To(half); ++i) { const fl u = (right ? i : -i) / std::max(1.0f, half); fl v = u > -0.55f ? std::sqrt(std::max(0.0f, 1 - (u - 0.2f) * (u - 0.2f) / (u > 0.2f ? 0.64f : 0.72f))) : n > 9 ? 0.18f + (-0.55f - u) * 1.5f : 0.3f; if (shape == 3) v = 1 - std::fabs(u); const int w = To(h * v); const int X = x + i; if (X < 0 || X >= 160) continue; for (int j = -w; j <= w; ++j) { const int Y = y + j + To(std::sin(g.t * 5 + i * 0.35f) * 0.6f); if (Y < 0 || Y <= surf + 1 || Y >= 86) continue; if (clear_ < 0.7f && ((X + Y) & 1)) continue; uint32_t& o = p.data[Y * 160 + X]; o = Tint(o & 0xffffff, ink, dark) | kInk; } }
}
void Sea::Show(Pen& p, const Sign& q, int cam, int surf) const {
    const int x = To(q.x) - cam, y = To(q.y) + surf; if (x < -40 || x > 200) return; const fl all = q.t + q.life, u = q.t / all, fade = std::min(1.0f, std::min(q.t, q.life) * 3); const uint32_t foam = air_.foam, thin = Tint(foam, air_.sea, 0.45f);
    auto dash = [&](int a, int w, int v, uint32_t c) { if (v >= 0 && v < 86) p.Rect(a, v, w, 1, c); };
    switch (q.kind) {
        case gsShadow: Smudge(p, x, y, q.n, q.shape, q.v > 0, 0.6f * fade * clear_, surf); break;
        case gsRings: for (int i = 0; i < q.n; ++i) {      // flat rings, as one sees them from the side: a rim in front, a rim behind, and the drop in the middle
            const fl k = q.t * (q.n > 1 ? 1.5f : 0.9f) - i * 0.42f; if (k < 0 || k > 1.5f) continue; const int r = 2 + To(k * (q.n > 1 ? 7 : 14)), o = x + (i * 9) % 17 - (q.n > 1 ? 8 : 0); const uint32_t c = Tint(0xf1f6f6, air_.sea, k * 0.5f); dash(o - r + 2, 2 * r - 3, surf - 1, c); dash(o - r, 2, surf, c); dash(o + r - 1, 2, surf, c); dash(o - r + 2, 2 * r - 3, surf + 1, c); if (r > 6) dash(o - r / 2, r, surf, Tint(air_.sea, 0x17151d, 0.18f)); if (k < 0.4f) p.Rect(o, surf - 2 - To(std::sin(k * 7.8f) * 4), 1, 2, 0xffffff);
        } break;
        case gsSwirl: { const int r = 3 + To(u * (4 + q.n * 0.4f)); dash(x - r, 2 * r, surf, q.t < 0.8f ? foam : thin); dash(x - r / 2, r, surf - 1, foam); dash(x - r / 3, r * 2 / 3, surf - (q.t < 0.5f ? 2 : 1), 0xf1f6f6); dash(x - r + 2, 2 * r - 4, surf + 2, thin); dash(x - r - 3, 2, surf + 1, thin); dash(x + r + 1, 2, surf + 1, thin); if (clear_ > 0.3f) Smudge(p, x, surf + 5, q.n, 0, q.v > 0, 0.3f * fade * clear_, surf); break; }
        case gsBubbles: for (int i = 0; i < q.n * 2; ++i) {
            const fl k = q.t * 30 - i * 8, v = q.y - k; if (k < 0) continue; const int w = 1 + (i % 3 == 0); if (v > 0) { if (clear_ > 0.3f && v < 24 + clear_ * 70) { const int a = x + To(std::sin(k * 0.24f + i) * 2), b = surf + To(v); if (b < 86) p.Rect(a, b, w, w, Tint(0xf1f6f6, air_.sea, 0.25f)); } }
            else if (v > -14) { const int a = x + (i * 5) % 11 - 5; p.Rect(a, surf - 1 - (i & 1), 2, 2, 0xf1f6f6); dash(a - 1, 4, surf + 1, foam); }
        } break;
        case gsFlash: { const uint32_t c = Tint(0xffffff, air_.sea, Sat(q.y / 130) * 0.5f); for (int i = 0; i < q.n; ++i) if (y - i / 3 > surf + 1 && y - i / 3 < 86) p.Rect(x + i, y - i / 3, 1, i && i < q.n - 1 && q.n > 3 ? 2 : 1, i == q.n / 2 ? 0xffffff : c); break; }
        case gsFry: for (int i = 0; i < q.n; ++i) { const int d = static_cast<int>(Dice(i + 3, 9) % 13); const int a = x + d - 6 + To(q.t * (d - 4) * 2.2f), b = y + static_cast<int>(Dice(i, 5) % 9) - 4 - To(q.t * (d & 3) * 2); if (b > surf && b < 86) p.Rect(a, b, 1 + (i & 1), 1, Tint(i & 1 ? 0xdfe2e2 : air_.deep, air_.sea, 0.35f)); else if (b > surf - 4) p.Dot(a, surf - 1, foam); } break;
        case gsBirds: for (int i = 0; i < 6; ++i) {      // a close flock, low and dark, not to be taken for the gulls of the shore; now and then one falls on the water
            const fl a = q.t * 2.2f + i * 1.05f, dive = i % 3 == 0 ? std::fmod(q.t + i * 0.7f, 2.4f) : 9; const int o = x + To(std::cos(a) * (9 + i * 1.5f)); int b = surf - 15 + To(std::sin(a) * 5) - To((1 - fade) * 16); const uint32_t c = Tint(0x2b2834, air_.back, 0.15f);
            if (dive < 0.5f) { b = surf - 1 - To((0.5f - dive) * 28); p.Rect(o, b - 2, 1, 3, c); if (dive > 0.38f) dash(o - 2, 5, surf - 1, 0xf1f6f6), p.Dot(o - 2, surf - 3, foam), p.Dot(o + 2, surf - 3, foam); continue; }
            const int k = std::sin(q.t * 11 + i * 2) > 0; p.Rect(o - 2, b - k, 2, 1, c); p.Dot(o, b, c); p.Rect(o + 1, b - k, 2, 1, c);
        } break;
        case gsFin: { const int h = To(q.n * fade); for (int j = 0; j < h; ++j) p.Rect(x - (q.v > 0 ? j * 2 / 3 : 0), surf - h + j, 1 + j * 2 / 3, 1, Tint(0x33313c, air_.back, 0.25f)); dash(x - (q.v > 0 ? 9 : -5), 5, surf, foam); break; }
        case gsWeed: for (int i = 0; i < 5; ++i) for (int j = 0; j < q.n - i % 2 * 5; ++j) { const int a = x + i * 3 - 6 + To(std::sin(q.t * 10 + i * 0.7f + j * 0.3f) * fade * j * 0.26f), b = surf + To(q.y) - j; if (b > surf && b < 86) p.Rect(a, b, 1 + (j < q.n / 2), 1, Tint(i & 1 ? 0x7c9559 : 0x8f8a4a, Tint(air_.sea, air_.deep, 0.6f), 0.2f + 0.4f * (1 - clear_))); } break;
        case gsGlow: { const fl k = fade * (0.55f + 0.45f * std::sin(q.t * 5)); if (y > surf + 1 && y < 84) { Blob(p, x, y, 5, Tint(Tint(air_.sea, air_.deep, 0.5f), 0x5fa8a0, 0.22f * k)); Blob(p, x, y, 2.4f, Tint(air_.deep, 0x9be0d0, 0.6f * k)); p.Rect(x, y, 2, 1, Tint(air_.deep, 0xe6fff6, k)); for (int i = 1; i < 4; ++i) p.Dot(x + i * 4, y + (i & 1), Tint(air_.deep, 0x9be0d0, 0.7f * fade * (std::fmod(q.t * 3 + i, 3.0f) < 1.2f))); } break; }
        case gsSheen: { static constexpr uint32_t c[4] = {0xb48aa8, 0xc9a86c, 0x7fb0a6, 0x8f8fc0}; for (int i = 0; i < 8; ++i) dash(x - 15 + i * 4 + To(std::sin(q.t * 0.8f + i) * 1.5f), 4, surf + i % 3, Tint(c[i % 4], air_.sea, 0.2f + 0.6f * (1 - fade))); break; }
        default: break;
    }
}
void Sea::Hero(Pen& p, int x, int y) {
    Face f; const fl t = g.t; f.mouth = Mouth::kSmile; f.eyes = std::fmod(t, 3.3f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.leg = 0;
    switch (do_) { case dMeter: f.lean = -1; f.mouth = Mouth::kFlat; break; case dFly: f.lean = 1; f.mouth = Mouth::kOpen; break; case dWait: f.pose = Pose::kSit; f.leg = To(std::sin(t * 1.4f)); f.look[1] = tell_ > 0; f.mouth = tell_ > 0 ? Mouth::kFlat : Mouth::kSmile; break; case dBite: f.mouth = Mouth::kO; f.bob = -1; break; case dFight: f.lean = bout_.Now() == boHammer ? 0 : -1; f.eyes = pull_ > 0.72f ? Eyes::kTight : Eyes::kOpen; f.mouth = pull_ > 0.72f ? Mouth::kFlat : Mouth::kSmile; f.squash = pull_ > 0.85f ? 1 : 0; break; case dLand: f.mouth = Mouth::kOpen; break; case dLost: f.mouth = Mouth::kO; f.look[1] = 1; break; default: break; }
    if (do_ == dReady && do_t_ > 12) f.pose = Pose::kSit, f.leg = To(std::sin(t * 1.4f));
    Cole(p, x, y, f, do_ != dLost && do_ != dHome);
}
void Sea::Line(Pen& p, int cam, int surf, int hy) {      // rod, line, float and hook
    static constexpr uint32_t kRod[kLevels][2] = {{0xb98a56, 0xd9b27c}, {0xa8875e, 0xe0cfa8}, {0x8a5a34, 0xd59a56}, {0x35323c, 0x6c7488}, {0x8d3751, 0xe2c893}}; const uint32_t* c = kRod[g.w.InUse(0)]; const fl t = g.t;
    fl back = do_ == dMeter ? (swung_ ? Sat(g.swing.Back() / 70) : 0.25f + 0.75f * power_) * (g.swing.Moving() ? -0.4f : 1) : do_ == dFly ? -Sat(1 - do_t_ * 5) * 0.8f : 0; const fl bend = do_ == dFight ? Sat(pull_, 0, 1.1f) : do_ == dBite ? 0.45f + 0.1f * std::sin(t * 30) : do_ == dLand ? 0.3f : 0;
    const fl hx = kHeroX + 7 - cam, h0 = hy - 5; fl tx = 54 - cam - back * 40 - bend * 3 + (back < 0 ? -back * 6 : 0), ty = hy - 27 + std::fabs(back) * 4 + bend * 15; if (do_ == dFight) { ty += 11; if (bout_.Now() == boHold) ty += (0.5f - bout_.Rod()) * 18, tx -= bout_.Rod() * 7; ty += nod_ * 8; tx += nod_ * 3; if (hit_ > 0) ty -= hit_ * 5, tx -= hit_ * 3; if (bout_.Warned() > 0) tx += std::sin(t * 55) * 1.3f, ty += std::sin(t * 47) * 1.3f; if (bout_.Between() == evSnag) tx += std::sin(t * 19) * 2; }
    const fl mx = Lerp(hx, tx, 0.55f) - bend * 3, my = Lerp(h0, ty, 0.55f) - bend * 7 - 1; if (cam < 90) { p.Line(hx - 3, h0 + 2, mx, my, c[0], 1); p.Line(hx - 3, h0 + 3, Lerp(hx, mx, 0.4f), Lerp(h0, my, 0.4f) + 1, c[0]); p.Line(mx, my, tx, ty, c[1]); if (do_ == dFight) p.Rect(To(tx) - 1, To(ty) - 1, 3, 3, kCardInk), p.Rect(To(tx), To(ty) - 1, 2, 2, nod_ > 0.3f ? kWarm : kSignal); p.Rect(hx + 1, h0 + 1, 3, 3, g.w.InUse(2) ? 0xb98238 : 0x8f6b50); }
    if (do_ == dReady || do_ == dMeter || do_ == dHome || do_ == dLost || do_ == dPond) { p.Line(tx, ty, tx + 1, ty + 9, Tint(0xb0a9ae, air_.top, 0.2f)); if (do_ != dLost) { p.Rect(To(tx), To(ty) + 9, 3, 2, kSignal); p.Rect(To(tx), To(ty) + 11, 3, 1, kCardWhite); } return; }
    if (do_ == dLand && on_ < 0) return;      // it is on its way to the next page
    if (do_ == dLand) { const fl q = Sat(do_t_ / 0.72f), x = Lerp(66, 38, q), y = Lerp(4, -22, q) - std::sin(q * kPiF) * 22 + surf; const Fishy& f = all_[on_]; p.Line(tx, ty, x, y - 8, 0xd8d2d5); if (f.find >= 0) DrawFind(p, f.find, To(x), To(y)); else { Dress d; d.form = f.form; d.t = t * 2.4f; d.turn = 1; d.face = 1; const bool big = f.n > 52; if (big) d.turn = 0, d.face = -1; int n = std::clamp(f.n, 6, 92); while (kPocket && n > 12 && FishHeight(f.fish, n) > kSmallH - 5) n -= 4; DrawFish(p, f.fish, x + (big ? 16 : 0), y + (big ? 4 : 0), n, d); } return; }
    if (do_ == dFight) {
        const Fishy& f = all_[on_]; const bool sways = bout_.Now() == boHold && !bout_.Showing() && jump_ < 0; const fl fx = EntryX(), fy = sways ? static_cast<fl>(surf) : FishY() + surf, tight = std::max(pull_, bout_.Heat()); const fl shake = tight > 0.85f ? std::sin(t * 60) * 0.9f : 0; const uint32_t burn = Tint(0xe8e5e2, kSignal, Sat(tight * 1.9f - 0.8f));
        fl enters = -1; const fl sag = bout_.Now() == boHammer ? 2 + 15 * Sat(bout_.Slack() / bout_.Slackest()) : (1 - Sat(pull_ * 1.3f)) * 9; fl ox = tx, oy = ty; for (int i = 1; i <= 9; ++i) { const fl q = i / 9.0f, x = Lerp(tx, fx, q), y = Lerp(ty, fy, q) + std::sin(q * kPiF) * sag + (i < 9 ? shake * std::sin(q * 9) : 0); if (enters < 0 && y >= surf) enters = y > oy ? ox + (x - ox) * (surf - oy) / (y - oy) : x; p.Line(ox, oy, x, y, y > surf ? Tint(burn, air_.sea, 0.35f) : burn); ox = x; oy = y; }
        if (fy < surf) { if (f.find >= 0) DrawFind(p, f.find, To(fx) + 4, To(fy)); else { Dress d; d.form = f.form; d.t = t * 2.2f; d.turn = f.n > 52 ? 0 : 1; d.face = -1; int n = std::min(f.n, 92); const int x = To(fx + (d.turn ? 0 : -n * 0.42f) + shake), y = To(fy + (d.turn ? n * 0.4f : 0)); if (kPocket) { while (n > 12 && FishHeight(f.fish, n) > kSmallH - 5) n -= 4; DrawFish(p, f.fish, static_cast<fl>(x), static_cast<fl>(y), n, d); } else { Pen& c = cut_; if (look_ != 1 || (drawn_ & 1)) look_ = 1, c.Clear(), DrawFish(c, f.fish, kCW / 2, kCH / 2, n, d); p.Lay(c, x - kCW / 2, y - kCH / 2); } } }
        else {      // below: a darker place, if at all, and air that rises
            const fl sx = ShadowX(); if (sways) Sways(p, sx, fx, surf); else if (FishY() < 10 + clear_ * 30 && clear_ > 0.12f) Smudge(p, To(fx + (way_ == wRun || way_ == wDive ? 1 : -1) * f.n * 0.4f + shake), To(fy) + 1, f.find >= 0 ? 9 : f.n, f.find >= 0 ? 1 : Shape(f.fish), way_ == wRun, 0.5f * clear_, surf);
            for (int i = 0; i < 4; ++i) { const fl k = std::fmod(t * 1.3f + i * 0.27f, 1.0f); const int b = To((sways ? surf + 14.0f : fy) - k * 13), a = To(sx + std::sin(t * 4 + i * 2) * 3) + i * 2 - 3; if (b > surf && b < 86) p.Dot(a, b, Tint(air_.foam, air_.sea, 0.3f + 0.4f * k)); }
        }
        Water(p, enters < 0 ? fx : enters, surf);
        return;
    }
    // the float, and the line to it, that hangs a little
    const fl fx = bx_ - cam, fy = do_ == dFly ? by_ + surf : surf + (calm_ ? 0 : dip_ - lift_) + (surf > -2 ? std::sin(t * 1.7f + bx_ * 0.13f) * 0.7f : 0); const uint32_t c2 = Tint(0xcfc8cc, air_.top, 0.25f); const fl sag = do_ == dFly ? -6 : 13; fl ox = tx, oy = ty; const int parts = 12; for (int i = 1; i <= parts; ++i) { const fl q = i / static_cast<fl>(parts), x = Lerp(tx, fx, q), y = std::min(Lerp(ty, fy - 3, q) + std::sin(q * kPiF) * sag, do_ == dFly ? 200.0f : static_cast<fl>(surf)); if (x > -30 && ox < 190) p.Line(ox, oy, x, y, c2); ox = x; oy = y; }
    const int X = To(fx), Y = To(fy); if (Y > -6) { const bool lies = lift_ > 2.5f; if (lies) { p.Rect(X - 3, Y + 2, 3, 2, kCardWhite); p.Rect(X, Y + 2, 3, 2, kSignal); } else { p.Rect(X - 1, Y - 4, 3, 3, kSignal); p.Rect(X - 1, Y - 1, 3, 2, kCardWhite); p.Dot(X, Y - 5, kCardInk); } if (do_ != dFly && surf > 0) { const int w = 4 + static_cast<int>(std::fmod(t * (dip_ > 1 ? 12 : 3), 7)); p.Rect(X - w - 1, surf, 2, 1, air_.foam); p.Rect(X + w, surf, 2, 1, air_.foam); } }
    if (do_ != dFly) { const int hy2 = To(surf + hook_ + (do_ == dBite ? dip_ : dip_ * 0.4f)); const fl sway = std::sin(t * 1.1f) * 1.2f + (dip_ > 1.5f && surf < 0 ? std::sin(t * 40) * dip_ * 0.4f : 0); p.Line(X, std::max(0, surf + 1), X + sway, hy2, Tint(0xb0a9ae, air_.sea, 0.5f)); const int hx2 = X + To(sway); if (g.w.s.bait == bGlow) Blob(p, hx2, hy2 + 2, 2.6, Tint(air_.deep, 0x9be0d0, 0.35f + 0.1f * std::sin(t * 3))); static constexpr uint32_t b[kBaits] = {0xc48464, 0xf3e6cd, 0xecb68e, 0xdfe2e2, 0x8f6b50, 0x9be0d0}; p.Rect(hx2 - 1, hy2 + 1, 3, 2, b[g.w.s.bait]); p.Dot(hx2, hy2 + 3, 0xcfc8cc); p.Dot(hx2 - 1, hy2 + 3, 0xcfc8cc); }
}
// The heavy rod: under the water the animal swims to and fro, on the water the line cuts along. It has to stay over the body.
void Sea::Sways(Pen& p, fl sx, fl fx, int surf) const {
    const bool over = std::fabs(bout_.Rod() - bout_.Mark()) <= bout_.Width(); const int half = To(bout_.Width() * kSwing_), x = To(sx); const uint32_t ink = Tint(air_.deep, 0x07080e, 0.65f), rim = over ? kWarm : Tint(air_.foam, air_.sea, 0.35f); static constexpr uint8_t high[8] = {1, 2, 4, 5, 6, 6, 7, 7};
    for (int i = -half; i <= half; ++i) { const int h = high[std::min(7, (half - std::abs(i)) * 8 / std::max(1, half))], y = surf + 11; for (int j = -h / 2; j <= h / 2; ++j) if ((x + i + y + j) & 1 || std::abs(j) < h / 2) p.Dot(x + i, y + j, ink); if (h > 1) p.Dot(x + i, y - h / 2 - 1, rim); }
    p.Rect(x - half, surf + 2, 1, 3, rim); p.Rect(x + half, surf + 2, 1, 3, rim); p.Line(fx, surf + 1, fx + (sx - fx) * 0.3f, surf + 8, Tint(0xe8e5e2, air_.sea, 0.35f)); p.Rect(To(fx) - 2, surf - 1, 5, 2, over ? kWarm : kSignal);
}
// What the water shows where the line enters it: the ring of the beat, the wake of one that comes nearer, the furrow of one that leaves.
void Sea::Water(Pen& p, fl fx, int surf) const {
    const int x = To(fx); const fl t = g.t; if (surf <= 0 || jump_ >= 0) return; const auto dash = [&](int a, int v, int w, uint32_t c) { p.Rect(a, surf + v, w, 1, c); };
    if (bout_.Between() == evSnag) { for (int i = 0; i < 2; ++i) dash(x - 4 - i * 3, i, 9 + i * 6, i ? air_.foam : 0xf1f6f6); return; } if (bout_.Showing()) { for (int i = 0; i < 3; ++i) dash(x + 2 + i * 6, (i & 1), 4, air_.foam); return; }
    switch (bout_.Now()) {
        case boRhythm: {      // it closes on the line and is there at the nod
            const int d = hit_ > 0 ? To((1 - hit_) * 10) : 0, r = 4 + To(26 * std::max(0.0f, bout_.BeatLeft())) + d; const uint32_t c = hit_ > 0 ? 0xffffff : hit_ < 0 ? kSignal : nod_ > 0.3f ? kWarm : 0xf1f6f6;
            for (int side = -1; side <= 1; side += 2) { const int a = x + side * r; p.Rect(a - 2, surf - 2, 5, 4, kCardInk); p.Rect(a - 1, surf - 1, 3, 2, c); } dash(x - r + 3, 2, std::max(0, 2 * r - 5), Tint(c, air_.sea, 0.6f));
            p.Rect(x - 2, surf - 2, 5, 4, kCardInk); p.Rect(x - 1, surf - 1, 3, 2, nod_ > 0.3f ? kWarm : air_.foam); for (int i = 0; i < std::min(6, bout_.Row()); ++i) p.Rect(x - 9 + i * 4, surf + 6, 2, 2, kWarm); break;
        }
        case boHammer: for (int i = 0; i < 4; ++i) { const int d = i * 5 + static_cast<int>(std::fmod(t * 14, 5)); const uint32_t c = Tint(0xf1f6f6, air_.sea, i * 0.22f); dash(x + d - 3, -1 - i / 2, 4, c); dash(x + d - 3, 2 + i, 4, c); } p.Rect(x - 4, surf, 4, 2, 0xffffff); break;
        case boGive: { const int n = 2 + std::min(4, static_cast<int>(bout_.Speed())); for (int i = 0; i < n; ++i) dash(x - 5 - i * 6 - static_cast<int>(std::fmod(t * 25, 6)), i & 1, 4, Tint(0xf1f6f6, air_.sea, i * 0.15f)); break; }
        default: break;
    }
}
void Sea::Front(Pen& p, int cam, int surf) {
    const World& w = g.w; const fl t = g.t; char b[40]; const bool zh = g.zh;
    // the clock and the sky, small, in the corner
    if (do_ != dFight && do_ != dLand && do_ != dFly && !trial_.On()) { const int m = w.s.minute % 1440; std::snprintf(b, sizeof b, "%d:%02d", m / 60, m / 10 * 10); std::snprintf(b, sizeof b, "%d:%02d", m / 60, m % 60 / 10 * 10); const int x = 157 - TinyWidth(b); Tiny(p, b, x, 4, kCardWhite, kCardInk); SkySign(p, sky_, w.Moon(), air_.dark > 0.5f, x - 14, 2); }
    if (do_ == dReady || do_ == dHome) { p.Rect(3, 71, 13, 13, kGlass); BaitSign(p, w.s.bait, 5, 73); if (bait_t_ > 0) Say(p, zh ? kBaitWares[w.s.bait].zh : kBaitWares[w.s.bait].en, 20, 82, kCardWhite, Align::kLeft, 1); std::snprintf(b, sizeof b, "%d/%d", w.s.hold_n, w.HoldRoom()); if (bait_t_ <= 0 && w.s.casts >= 3) Tiny(p, b, 19, 75, w.s.hold_n >= w.HoldRoom() ? kHoneyC : kPale, kCardInk); }
    if (do_ == dMeter && !swung_) { const int x = 58, y = kSurf - 12; p.Rect(x - 1, y - 1, 52, 6, kCardInk); p.Rect(x, y, 50, 4, 0x3a363f); p.Rect(x, y, To(50 * power_), 4, power_ > K.top ? kWarm : 0xb8946c); p.Rect(x + To(50 * K.top), y, 50 - To(50 * K.top), 4, power_ > K.top ? 0xffffff : 0x8a7350); }
    if (do_ == dFly || (do_ == dWait && do_t_ < 1.3f)) { const fl q = do_ == dFly ? Sat(do_t_ / fly_) : 1; std::snprintf(b, sizeof b, zh ? "%d 米" : "%d m", To(dist_ * q)); const int y = std::max(14, To(surf + (do_ == dFly ? by_ : 0) - 9)); Say(p, b, To(bx_) - cam, y, perfect_ ? kWarm : kCardWhite, Align::kCenter, 1); if (do_ == dWait && (perfect_ || farther_)) Say(p, perfect_ ? g.T("Perfect", "完美") : g.T("Farthest yet", "目前最远"), To(bx_) - cam, y - 13 > 11 ? y - 13 : y + 13, kWarm, Align::kCenter, 1); else if (do_ == dWait && timing_) Say(p, timing_ < 0 ? g.T("A little early", "松手早了点") : g.T("A little late", "松手晚了点"), To(bx_) - cam, y - 13 > 11 ? y - 13 : y + 13, kPale, Align::kCenter, 1); }
    if ((do_ == dWait || do_ == dBite) && cam > 24 && !trial_.On()) {      // the hero looks out of a small window while the float is far away
        p.Rect(2, 61, 27, 25, kCardInk); p.Rect(3, 62, 25, 24, Tint(air_.mid, air_.top, 0.4f)); Face f; f.look[0] = 1; const bool up = tell_ > 0 || do_ == dBite; f.mouth = do_ == dBite ? Mouth::kO : up ? Mouth::kFlat : Mouth::kSmile; f.eyes = std::fmod(t, 3.3f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.look[1] = up ? 0 : 1; Cole(p, 15, 92 + (do_ == dBite ? -2 : 0), f);
    }
    if (do_ == dBite && !calm_) { const int x = To(bx_) - cam, y = std::max(4, surf - 22 + (static_cast<int>(t * 12) & 1)); p.Rect(x - 2, y - 1, 5, 14, kCardInk); p.Rect(x - 1, y, 3, 7, kWarm); p.Rect(x - 1, y + 9, 3, 3, kWarm); if (w.s.landed < 8) DrawSign(p, Mark::kA, x + 8, y + 1, static_cast<int>(t * 10) & 1); }
    if (trial_.On()) trial_.Draw(p, g, To(do_ == dFight ? FishX() : bx_ - cam), std::max(8, surf)); else if (do_ == dFight) Gauge(p);
    if (said_t_ > 0) { said_t_ -= passed_; Say(p, said_, std::min(157 - LettersWidth(said_) / 2, std::max(80, 48 + LettersWidth(said_) / 2)), 24, kCardWhite, Align::kCenter, 1); if (do_ == dLost && why_[0] && do_t_ > 0.35f) Say(p, why_, 80, 38, kHoneyC, Align::kCenter, 1); }
    if (do_ == dHome) { Panel(p, 22, 46, 116, 34); Say(p, g.T("Go home?", "回去吗？"), 80, 59, kCardWhite, Align::kCenter); Tag(p, Mark::kB, g.T("Stay", "再等等"), 27, 66, false, false, kPale, 0); Tag(p, Mark::kA, g.T("Home", "回去"), 123, 66, false, true, kCardWhite, 0); }
    if (do_ == dPond) {
        static constexpr const char *en[] = {"The beat", "The rush", "The heavy rod", "Giving line"}, *z[] = {"节拍", "连打", "压竿", "放线"}, *how[] = {"Press A at each nod", "Slack. Press A fast", "Hold A: up. Let go: down", "Let go. Tap A to brake"}, *so[] = {"竿尖一点头，就按 A", "线松了，快按 A", "按住 A 抬竿，松开放低", "松手，短短地点按 A"};
        Panel(p, 2, 24, 156, 60); Say(p, g.T("Practice", "练习"), 8, 36, kWarm); Tag(p, Mark::kB, g.T("Back", "回去"), 143, 26, false, true, kPale, 0); for (int i = 0; i < 4; ++i) { const int x = 8 + (i & 1) * 74, y = 41 + (i >> 1) * 14; if (i == pond_) p.Rect(x - 2, y - 1, 74, 13, kBerryC); Say(p, zh ? z[i] : en[i], x + 2, y + 10, i == pond_ ? kCardWhite : kPale); } Say(p, zh ? so[pond_] : how[pond_], 8, 81, kHoneyC); return;
    }
    const char* hint = nullptr; if (do_ == dReady && w.s.casts < 3 && do_t_ > 0.6f && bait_t_ <= 0) hint = w.s.casts == 1 ? g.T("Swing the card for more", "挥动卡片，能抛得更远") : g.T("Hold A, then let go", "按住 A，再松开"); else if (do_ == dReady && place_ == 0 && w.s.landed < 20 && w.s.casts >= 3 && do_t_ > 1.2f && bait_t_ <= 0) hint = g.T("Down: practice", "按下：练习"); else if (do_ == dWait && w.s.landed < 2 && on_ < 0 && do_t_ > 1.6f) hint = g.T("Up, down: how deep", "上下键：钩子深浅"); else if (do_ == dWait && w.s.landed < 2 && on_ >= 0) hint = g.T("Wait until it goes under", "等浮漂沉下去"); else if (do_ == dFight && bout_.Showing() && force_ > 6 && all_[on_].find < 0) hint = g.T("B: let it go", "B：放了它"); else if (do_ == dFight && !bout_.Between() && !bout_.Showing() && (practice_ >= 0 || w.s.landed < 12 || w.s.lost > w.s.landed)) { static constexpr const char *en[] = {"Press A at each nod", "Slack. Press A fast", "Hold A: up. Let go: down", "Let go. Tap A to brake"}, *z[] = {"竿尖一点头，就按 A", "线松了，快按 A", "按住 A 抬竿，松开放低", "松手，短短地点按 A"}; const int i = bout_.Warned() > 0 ? bout_.Soon() : bout_.Now(); hint = zh ? z[i] : en[i]; }
    if (hint && !trial_.On() && !g.radio.On() && shark_ <= 0 && swallow_ <= 0) { const int w0 = LettersWidth(hint); p.Rect(158 - w0 - 6, 72, w0 + 7, 14, kGlass); Say(p, hint, 156, 83, kCardWhite, Align::kRight); }
}
void Sea::Gauge(Pen& p) {      // how tight or how hot the line is, how fresh the fish, how far it is
    const int x = 70, y = 4, W = 54; const fl t = g.t, hot = bout_.Heat(), v = std::max(pull_, hot); const bool alarm = v > 0.88f && std::fmod(t, 0.14f) < 0.07f; p.Rect(x - 2, y - 2, W + 4, 12, kCardInk); p.Rect(x, y, W, 4, 0x35313b); p.Rect(x + To(W * 0.88f), y, W - To(W * 0.88f), 4, 0x5c2f2c); p.Rect(x, y, To(W * std::min(1.0f, v)), 4, alarm ? 0xffffff : v > 0.88f ? kSignal : v > 0.6f ? kHoneyC : 0x97a0ae); p.Rect(x + std::max(0, To(W * std::min(1.0f, v)) - 1), y - 1, 2, 6, kCardWhite);
    p.Rect(x, y + 6, W, 2, 0x35313b); p.Rect(x, y + 6, To(W * stam_), 2, 0x5f9c9a); for (int i = 0; i < 4; ++i) p.Rect(x + W + 5, y + 7 - i * 3, 3, 2, hooked_ * 4 > i ? hooked_ < 0.3f ? kSignal : kHoneyC : 0x35313b);      // how fast the hook sits
    char b[16]; std::snprintf(b, sizeof b, g.zh ? "%d 米" : "%d m", std::max(0, To(line_))); Say(p, b, 157, 13, kCardWhite, Align::kRight, 1);
    if (swallow_ > 0) { if (swallow_ < K.swallow - 0.7f) { DrawSign(p, Mark::kA, 8, 45, false); p.Line(6, 56, 20, 43, kSignal); p.Line(6, 57, 20, 44, kSignal); Say(p, g.T("Wait", "等它咽下"), 24, 54, kWarm, Align::kLeft, 1); p.Rect(24, 57, 40, 2, 0x35313b); p.Rect(24, 57, To(40 * Sat(1 - swallow_ / (K.swallow - 0.7f))), 2, kWarm); } return; }
    if (shark_ > 0) { const int fx = To(FishX()), hx = To(Lerp(fx + 9.0f, 172, Sat(shark_ / K.shark))), hy = kSurf - To(cam_y_) - 4 + (static_cast<int>(t * 4) & 1); for (int i = 0; i < 6; ++i) p.Rect(hx + 5 - i, hy - i, 1 + i / 2 + (5 - i) / 2 + 1, 1, 0x3a4450); p.Rect(hx - 3, hy + 1, 13, 1, air_.foam); Say(p, g.T("Let go", "松手"), 24, 54, static_cast<int>(t * 5) & 1 ? kWarm : kCardWhite, Align::kLeft, 1); p.Rect(24, 57, 40, 2, 0x35313b); p.Rect(24, 57, To(40 * Sat(loose_ / K.loose)), 2, kWarm); DrawSign(p, Mark::kA, 8, 45, false); p.Line(6, 56, 20, 43, kSignal); p.Line(6, 57, 20, 44, kSignal); return; }
    if (bout_.Showing()) return; const int cx = 13, cy = 47; if (bout_.Between()) { const Event1 e = bout_.Between(); if (e == evBird) DrawSign(p, Mark::kB, 7, 42, static_cast<int>(t * 9) & 1); else for (int i = 0; i < 6; ++i) { const uint32_t c = static_cast<int>(t * 6) & 1 ? kWarm : kCardWhite; if (e == evJump) p.Rect(cx - i, cy + 5 - i, 2 * i + 1, 1, c); else p.Rect(cx - 9 + i, cy - i, 1, 2 * i + 1, c), p.Rect(cx + 9 - i, cy - i, 1, 2 * i + 1, c); } return; }
    if ((bout_.Warned() > 0 ? bout_.Soon() : bout_.Now()) == boGive) {      // the spool: it turns as fast as the line runs, and is thinner the less there is
        const fl v = bout_.Warned() > 0 ? 0.6f : bout_.Speed(); spun_ += v * passed_ * 3; const uint32_t c = v > 3 ? kSignal : v > 2.2f ? kHoneyC : 0xb98238; Blob(p, cx, cy, 10, kCardInk); Blob(p, cx, cy, 9, 0x4a4450); Blob(p, cx, cy, 3 + 5 * Sat(1 - line_ / std::max(40.0f, g.w.Spool())), 0xe6dcc4); for (int i = 0; i < 3; ++i) { const fl a = spun_ + i * 2.094f; p.Line(cx, cy, cx + std::cos(a) * 8, cy + std::sin(a) * 8, c); } Blob(p, cx, cy, 2, c);
    }
}
}  // namespace sea
Page* NewSea(App& a) { return new sea::Sea(a); }
}  // namespace games::tide
