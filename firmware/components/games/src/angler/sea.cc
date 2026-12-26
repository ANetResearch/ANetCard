// Out on the water: the cast, the float, the strike, the fight. This page is what the hand feels, so all its numbers stand together at the top.
//
// Nobody sees the animals: they swim about, but only the signs they give are drawn (Sign), fewer the less clear the water is (World::ClearAt). What is on the hook is
// known when it leaves the water. All bodies have one scale, that of the hero: 24 pixels are 1.2 metres.
//
// Distances: 4 pixels are a metre, the hero stands at x = 30, the line leaves the rod at x = 54 and falls on the water from x = 58 on. A layer of water has 24 rows.
#include <cstdio>

#include "app.h"
#include "label.h"
#include "craft.h"
#include "piece.h"
#include "tale.h"

namespace games::tide {
namespace {
constexpr int kHeroX = 30, kFirst = 58, kPx = 4, kWide = 440, kSurf = 40, kMany = 7, kCW = 100, kCH = 58;
struct Rules {
    fl minutes = 4;                        // of the day in one second while one waits
    fl keys = 0.68f, perfect = 1.08f;      // keys alone reach this part of what the rod can; a perfect cast adds this
    fl meter = 1.35f, top = 0.93f;         // the meter of the keys: seconds up and down, and where perfect begins
    fl fast = 0.24f;                       // a strike within this time is clean
    fl near_x = 40, near_y = 17;           // how close the hook must hang to be noticed
    fl liked = 1.3f, other = 0.38f;        // how soon a fish takes notice, per second, with the bait it likes and with any other
    fl reel = 0.36f, ease = 0.12f;         // what A adds to the pull of the line, and what letting go takes away
    fl up = 3.4f, down = 4.6f;             // how fast the line tightens and loosens
    fl low = 0.42f, high = 0.86f;          // between these the fish tires best
    fl burst = 0.5f, slip = 1.6f;          // seconds above 1 until it breaks, seconds without any pull until the hook falls out
    fl warn = 0.62f;                       // so long before it moves one feels and hears what it is about to do
    fl grade[3] = {0.24f, 0.48f, 0.75f};   // the strike: clean, good (seconds), late (part of the time there is), and what comes after
    fl bite[4] = {1, 0.8f, 0.6f, 0.45f};   // how deep the hook sits then; a leap that is not answered takes `leap` away
    fl leap = 0.32f;
    fl swallow = 3.4f, shark = 5.6f, loose = 2.4f;      // seconds: until the large one has swallowed the small one; until the shark is there; of loose line until it loses interest
    fl against = 1.6f;                     // how much sooner it tires when the rod is held against its pull
};
constexpr Rules K;
enum Do : uint8_t { dReady, dMeter, dFly, dWait, dBite, dFight, dLand, dLost, dHome };
// What it does on the line for a second or two. The last six belong to those that are no fishes: a shrimp flicks its tail, a crab holds on to the ground, a squid pulls in
// beats with a pause between them, an octopus sucks itself fast, a shell is only heavy, and a jellyfish is nearly nothing and tears if one is rough.
enum Way : uint8_t { wRest, wSwim, wRun, wDive, wJump, wShake, wSulk, wSpin, wFlick, wCling, wJet, wSuck, wDead, wSoft, wNear, wWays };      // wNear: it comes towards the one who fishes, and the line hangs
constexpr fl kPull[wWays] = {0.12f, 0.38f, 1.0f, 0.86f, 0.55f, 0.75f, 0.66f, 0.7f, 0.95f, 0.72f, 1.05f, 0.8f, 0.34f, 0.1f, 0.03f};
// What answers it: 1 hold the rod to the left, against its pull; 2 raise it; 3 lower it; 4 reel. 0: nothing.
constexpr int kNeed[wWays] = {0, 0, 1, 2, 3, 0, 2, 0, 0, 2, 1, 2, 0, 0, 4};
struct Sign { uint8_t kind = 0, shape = 0; bool wide = false; fl x = 0, y = 0, v = 0, t = 0, life = 0; int n = 0; };      // what the water shows of somebody: SignId, for `life` seconds
struct Fishy { uint8_t rounds = 0; fl sign = 3; int form = 0; int fish = -2, find = -1, mm10 = 0, n = 0; fl x = 0, y = 0, v = 0, turn = 0, shy = 0, face = 1; bool keen = false, old = false; };
struct Drop { fl x, y, vx, vy, life; uint32_t c; };
int To(fl v) { return R(v); }
int Scale(int mm10) { return std::clamp(R(mm10 * 0.02f), 2, 120); }      // pixels of a body so long

class Sea final : public Page {
public:
    explicit Sea(App& a) : Page(a), cut_(kCW, kCH) {}

    void Enter() override {
        World& w = g.w; if (stay_) { stay_ = false; minute_ = -1; g.swing.Reset(); g.swing.Settle(true); if (do_ == dReady) Mood(); return; }      // back from a film: all is as it was
        place_ = w.s.place; scene_ = kWaters[place_].scene; do_ = dReady; do_t_ = 0; on_ = -1; cam_ = cam_to_ = 0; cam_y_ = 0; w.s.been |= 1ull << place_; if (w.Hint(5)) first_ = true;
        if (g.before != pgCatch && g.before != pgBook && g.before != pgTale && !(g.before == pgFilm && fished_)) { trip_ = 0; met_ = false; for (Fishy& f : all_) f = Fishy{}; for (int i = 0; i < kMany; ++i) Spawn(i, true); depth_ = std::min(26, Deep() - 8); }
        fished_ = false; for (int i = 0; i < kMany; ++i) if (all_[i].fish == -2) Spawn(i, false);
        g.swing.Reset(); g.swing.Settle(true); minute_ = -1; Mood();
        if (g.before == pgCatch && g.got.fish >= 0 && w.s.landed > 8) { again_ = g.got.fish == last_fish_ ? again_ + 1 : 0; last_fish_ = g.got.fish; if (g.got.entry.record && w.s.count[last_fish_] > 1) g.Voice(rcRecord, 0.6f); else if (again_ >= 2) again_ = 0, g.Voice(rcAgain); else if (g.got.mm10 >= 700) g.Voice(rcFine, 0.45f); else if (g.got.mm10 < 130) g.Voice(rcSmall, 0.12f); }
        else if (g.before != pgCatch && w.s.minute >= kNightFall && w.s.landed > 8) g.Voice(rcNight, 0.4f);
        if (w.Kinds() >= kLabelKinds && LabelOpen(w, place_) && box_ != w.s.day * 64 + place_) { box_ = w.s.day * 64 + place_; const Label l = LabelNow(w); if (l.fish >= 0) { char b[96], c[24]; const int mm = LabelOpen(w, place_) == 2 ? l.mm10 : l.gilt; Centi(c, sizeof c, mm, g.zh); std::snprintf(b, sizeof b, mm ? "%s, %s" : "%s", FishName(l.fish, g.zh), c); if (LettersWidth(b) > 130) std::snprintf(b, sizeof b, "%s", FishName(l.fish, g.zh)); g.Toast(LabelOpen(w, place_) == 2 ? g.T("On the matchbox here", "这里的火花上画着") : g.T("For the gilt edge", "想要金边"), b); } }
    }

    void Step(const Keys& k) override {
        World& w = g.w; if (minute_ != w.s.minute / 2) { minute_ = w.s.minute / 2; sky_ = w.SkyNow(); air_ = AirAt(w.s.minute, sky_, place_); clear_ = w.ClearAt(place_); run_ = w.Here(place_, pRun); bloom_ = w.Here(place_, pBloom); }
        g.swing.Read(k.motion, k.motions, do_ == dReady || do_ == dMeter, k.ha);
        g.busy = (do_ >= dBite && do_ <= dLost) || trial_.On(); if (g.Stopped()) return;
        do_t_ += kDt; for (Drop& d : drops_) if (d.life > 0) { d.x += d.vx * kDt; d.y += d.vy * kDt; d.vy += 130 * kDt; d.life -= kDt; }
        if (do_ <= dWait) { g.Clock(K.minutes * (Whole(w.s, psClock) ? 0.9f : 1) * kDt * (do_ == dWait ? 1 : 0.6f)); g.Dirty(); }
        Sounds();
        for (int i = 0; i < kMany; ++i) if (i != on_ || do_ == dWait) Swim(i);
        if (g.sign_test >= 0) { const int i = g.sign_test; g.sign_test = -1; const bool top = i == gsRings || i == gsSwirl || i == gsBirds || i == gsFin || i == gsSheen; Put(i, 112, top ? 0.0f : i == gsWeed ? 44.0f : 24, i == gsBirds ? 9 : i == gsFlash ? 0.34f : 2.6f, i == gsBubbles ? 4 : 9, i == gsShadow ? 22 : i == gsSwirl ? 26 : i == gsBirds ? 3 : i == gsFin ? 6 : i == gsRings ? 3 : i == gsFlash ? 6 : i == gsWeed ? 15 : i == gsBubbles ? 5 : 7); }
        if (g.trial_test >= 0) { const int c = g.trial_test; g.trial_test = -1; on_ = 0; for (int i = 0; i < 40 && all_[0].fish < 0; ++i) Spawn(0, true); bx_ = 118; clean_ = false; if (c <= cfJig) { Set(dWait); hook_ = 22; on_ = 0; tell_ = 0.1f; force_ = 6; } else { Hooked(1); do_t_ = 1; } wants_ = 0; lesson_ = c; Ask(c); }
        if (g.fight_test >= 0) { const int c = g.fight_test; g.fight_test = -1; for (int i = 0; i < 60 && (all_[0].fish < 0 || all_[0].mm10 < 600); ++i) Spawn(0, true); on_ = 0; bx_ = 118; grade_ = 1; Hooked(1); line_ = 14; if (c < wWays) { soon_ = static_cast<Way>(c); soon_t_ = 1; way_t_ = 0; } else if (c == 20) { inner_ = all_[0].fish; swallow_ = K.swallow; hasty_ = 0; ate_ = true; } else if (c == 21) { hunted_ = true; shark_ = K.shark; loose_ = 0; g.Voice(rcShark); } else over_ = K.burst, pull_ = 1.2f, way_ = wRun; }
        for (Sign& q : signs_) if (q.life > 0) { q.t += kDt; q.life -= kDt; q.x += q.v * kDt; } sign_t_ += kDt;
        switch (do_) {
            case dReady: Ready(k); break; case dMeter: Meter(k); break; case dFly: Fly(); break; case dWait: Wait(k); break; case dBite: Bite(k); break; case dFight: Fight(k); break; case dLand: Land(); break;
            case dLost: if (do_t_ > (broke_ ? 1.5f : 2.4f) || (k.a && do_t_ > 0.5f)) { if (broke_ && g.Reel(fiSnap, 0, pgSea, 0, force_ > 7 ? 0.8f : 0.3f)) stay_ = true; broke_ = false; Set(dReady); } break;
            case dHome: if (k.a) Leave(); else if (k.b) Set(dReady); break;
        }
        const fl cq = do_ == dFight || do_ == dLand ? 9 : do_ == dFly ? 7 : 4.5f; cam_ += (cam_to_ - cam_) * std::min(1.0f, cq * kDt); cam_y_ += (cam_y_to_ - cam_y_) * std::min(1.0f, 3.2f * kDt);
        ++frame_;
        if (do_ == dReady && do_t_ > 0.4f && w.s.minute >= (w.s.lantern ? kDayEnd - 10 : kNightFall)) { g.Toast(w.s.lantern ? g.T("Late. Time to sleep.", "很晚了，该睡了。") : g.T("Too dark without a lantern.", "没有船灯，太暗了。")); Leave(); }
        if (w.s.minute >= kNightFall && w.s.minute < kNightFall + 8 && w.s.lantern && !told_dusk_ && !w.s.opened) { told_dusk_ = true; g.Toast(g.T("Visitors at the tower tonight.", "今晚塔里会有客人。")); }
    }

    void Draw(Pen& p) override {
        const int cam = To(cam_), surf = kSurf - To(cam_y_) - (do_ == dFight || do_ == dLand ? 4 : 0); const fl t = g.t; const World& w = g.w;
        // What stands and what is under water is painted in turn on a sheet that stays: the whole at once would take the card longer than a picture has.
        Pen& s = Scratch(0); ++drawn_; const bool all = surf != surf_ || minute_ != painted_ || g.Since() < 0.03f, pan = cam != panned_; surf_ = surf; painted_ = minute_; panned_ = cam;
        if (all || (pan ? drawn_ & 1 : drawn_ % 4 == 0)) Heaven(s, air_, surf, t, w.Moon(), w.s.minute, cam), Backdrop(s, air_, place_, cam, surf, t);
        if (all || (pan ? !(drawn_ & 1) : drawn_ % 4 == 2)) UnderWater(s, air_, place_, cam, surf, kWaters[place_].layers, t), Murk(s, surf), Ground(s, air_, place_, cam, surf, kWaters[place_].layers, t);
        std::memcpy(p.data, s.data, 160 * 86 * 4); Skin(p, air_, place_, cam, surf, t); for (const Sign& q : signs_) if (q.life > 0) Show(p, q, cam, surf);
        const int deep = DeepOf(place_); calm_ = deep == 3; if (!deep) Hollow(p, surf, To(do_ == dFight ? FishX() : bx_ - cam), To(surf + (do_ == dFight ? FishY() : hook_)));
        if (on_ >= 0 && all_[on_].find < 0 && do_ == dWait && tell_ == 0 && clear_ > 0.6f && all_[on_].y < 40) Smudge(p, To(all_[on_].x) - cam, To(all_[on_].y) + surf, all_[on_].n, Shape(all_[on_].fish), all_[on_].face > 0, 0.16f * clear_, surf);      // in clear water one sees that something comes
        const fl rock = surf > -30 ? std::sin(t * 1.3f) * (sky_ == kStormy ? 1.9f : 0.7f) : 0; const bool shore = World::Shore(place_); const int hy = surf - (shore ? scene_ == kPier ? 10 : 9 : w.s.boat >= 4 ? 9 : w.s.boat == 3 ? 8 : 7) + (shore ? 0 : To(rock));
        if (cam < 80) { if (shore) Bank(p, air_, place_, cam, surf); else Boat(p, w.s.boat, 26 - cam, surf + 1 + To(rock), t, air_, air_.dark > 0.3f); Hero(p, kHeroX - cam, hy); }
        Line(p, cam, surf, hy);
        for (const Drop& d : drops_) if (d.life > 0) p.Rect(To(d.x) - cam, To(d.y) + surf, 1 + (d.life > 0.35f), 1, d.c);
        Weather(p, air_, t, sky_ == kStormy ? 4 : 1, surf);
        if (flash_ > 0) { flash_ -= 0.016f; if (R(flash_ * 40) & 1) for (int i = 0; i < 160 * std::max(0, surf); ++i) p.data[i] = Tint(p.data[i] & 0xffffff, 0xf1eee6, 0.45f) | kInk; }
        Front(p, cam, surf);
    }

    Keys Play() override {
        Keys k; hand_t_ -= kDt;
        switch (do_) {
            case dReady: if (do_t_ < 0.5f) { to_ = g.Rnd(0.4f, 0.97f); break; } if (g.w.s.hold_n >= g.w.HoldRoom() || (g.w.s.minute > kOpenFrom + 90 && g.w.s.minute < kNightFall + 60 && !g.w.s.opened) || trip_ > 13) { k.b = true; break; } if (const int old = g.w.LegendOf(place_); old >= 0 && g.w.Trail(place_) == 3 && !g.w.s.count[old] && g.w.LegendReady(place_)) { const int want = kFish[old].bait; if (g.w.s.bait != want && g.w.s.baits >> want & 1 && do_t_ < 3) { if (bait_t_ <= 1.4f) k.right = true; break; } } else if (do_t_ > 0.6f && g.Pick(3) == 0) { Best(&k); } if (do_t_ > 1.1f) k.a = k.ha = true; break;
            case dMeter: k.ha = !(power_ > to_ || do_t_ > 2.2f); k.a_up = !k.ha; break;
            case dWait: { if (trial_.On()) { trial_.Play(&k, g); break; } if (g.deep_test && on_ < 0) { k.hdown = true; break; } const Fishy& o = all_[0]; const bool old = o.old && o.fish >= 0 && g.w.Trail(place_) == 3; if (on_ < 0 && old) { k.hup = depth_ > o.y - 1; k.hdown = depth_ < o.y - 5; } else if (const Fishy& z = all_[kMany - 1]; on_ < 0 && z.fish == -1 && z.find >= kPieceFind) { k.hdown = depth_ < z.y - 5; k.hup = depth_ > z.y; const fl d = z.x - bx_; if (std::fmod(g.t, 0.2f) < kDt) k.right = d > 6, k.left = d < -6; } else if (on_ < 0) { if (sign_t_ < 6 && sign_y_ > 0) { k.hup = depth_ > sign_y_ + 3; k.hdown = depth_ < sign_y_ - 3; } else { if (depth_ > Deep() - 9) sweep_ = -1; if (depth_ < 9) sweep_ = 1; if (std::fmod(do_t_, 3) < 0.35f) (sweep_ > 0 ? k.hdown : k.hup) = true; } } if (do_t_ > 26 && on_ < 0 && !(old && do_t_ < 70)) k.b = true; break; }
            case dBite: if (do_t_ < 0.03f) hand_t_ = g.Rnd(0.14f, 0.62f); k.a = hand_t_ <= 0; break;
            case dFight: if (trial_.On() && !g.clumsy) { trial_.Play(&k, g); break; } if (g.clumsy == 1) { k.ha = true; break; } if (g.clumsy == 3) { if (soon_t_ > 0 ? way_t_ < kDt * 1.5f : way_t_ < kDt * 1.5f && !answered_) hand_t_ = 0.3f, held_a_ = g.Rnd() < 0.5f; const bool sees = held_a_ && hand_t_ <= 0; k.ha = pull_ < 0.72f && !(sees && (need_ == 3 || shark_ > 0 || swallow_ > 0)) && !(shark_ > 0 && shark_ < 6) && !(swallow_ > 0 && swallow_ < 2.2f && g.w.s.landed & 1); k.hleft = sees && need_ == 1; k.hup = sees && need_ == 2; k.hdown = sees && need_ == 3; if (hand_t_ > 0) k.ha = k.ha && need_ != 3; break; } if (g.clumsy == 2 && way_t_ < 0.45f) { k.ha = held_a_; break; } { const bool hard = way_ == wRun || way_ == wDive || way_ == wShake || way_ == wSulk || way_ == wSpin || way_ == wCling || way_ == wSuck || way_ == wJet; k.ha = swallow_ > 0 || shark_ > 0 || need_ == 3 ? false : pull_ < (need_ == 4 ? 0.8f : turned_head_ > 0 ? 0.8f : (high_at_ < 0.6f ? 0.42f : hard ? 0.62f : 0.78f)); k.hleft = need_ == 1; k.hup = need_ == 2; k.hdown = need_ == 3; held_a_ = k.ha; if (g.clumsy) k.hleft = k.hup = k.hdown = false; break; }
            case dHome: k.a = do_t_ > 0.4f; break;
            default: break;
        }
        return k;
    }

private:
    // Where the picture begins: the float in it, and the one who fishes either whole or not at all.
    fl Eye() const { const fl to = bx_ - 96; return to <= 0 ? 0 : to < 54 ? std::min(to, 16.0f) : std::min(to, kWide - 160.0f); }
    int Deep() const { return g.w.Layers(place_) * kLayer; }
    void Set(Do d) { do_ = d; do_t_ = 0; soon_t_ = swallow_ = shark_ = 0; if (d != dLost) why_[0] = 0; if (d != dFight) trial_.Stop(); if (d == dReady) { cam_to_ = cam_y_to_ = 0; on_ = -1; g.swing.Reset(); g.swing.Settle(true); Mood(); } }
    void Mood() { const int m = g.w.s.minute; g.Tune(scene_ == kTrench ? 5 : m < 8 * 60 ? 0 : m < 16 * 60 ? 1 : m < kNightFall + 30 ? 2 : 3); }
    void Spray(fl x, fl y, int n, fl hard, uint32_t c = 0) { for (int i = 0; i < n; ++i) { Drop& d = drops_[drop_++ % 36]; const fl a = g.Rnd(-2.6f, -0.5f); d = {x + g.Rnd(-2, 2), y, std::cos(a) * hard * g.Rnd(0.4f, 1), std::sin(a) * hard * g.Rnd(0.5f, 1.1f), g.Rnd(0.35f, 0.8f), c ? c : i % 3 ? air_.foam : 0xf1f4f4}; } }
    void Leave() { World& w = g.w; w.s.minute = static_cast<uint16_t>(std::min<int>(kDayEnd, w.s.minute + w.Trip(place_) / 2)); w.s.place = w.s.base; g.Save(); if (!w.s.day_catch && w.s.day_cast && g.Reel(w.s.empties > 1 && g.Rnd() < 0.5f ? fiEmpty2 : fiEmpty, 0, pgHarbour, 0, 0.8f)) return; if (w.s.hold_n >= w.HoldRoom() && g.Reel(fiFull, 0, pgHarbour, 0, 0.25f)) return; if ((g.Rnd() > (w.s.day_catch ? 0.3f : 0.85f) && !Pressing(w, mHome)) || !g.Tale(mHome, pgHarbour)) g.Go(pgHarbour); }

    // what the sea sounds like: it breathes; wind and rain lie over it; under tension the line sings
    void Sounds() {
        const fl t = g.t; fl level = 0.010f + 0.009f * (0.5f + 0.5f * std::sin(t * 0.8f)) * (0.6f + 0.4f * std::sin(t * 0.23f)); if (sky_ == kRainy) level += 0.016f; if (sky_ == kStormy) level += 0.034f + 0.02f * std::sin(t * 0.5f); if (scene_ == kReed || scene_ == kTrench) level *= 0.5f; if (scene_ == kBrook) level += 0.018f;
        if (do_ == dFight && pull_ > 0.5f) g.Hiss(180 + 520 * pull_ + 14 * std::sin(t * 31), 0.012f + 0.05f * (pull_ - 0.5f), 0.55f - 0.35f * Sat(pull_ - 0.5f)); else g.Hiss(300, level, 1);
        if (sky_ == kStormy && g.Rnd() < kDt * 0.09f) { flash_ = 0.22f; thunder_ = g.Rnd(0.4f, 1.6f); } if (thunder_ > 0 && (thunder_ -= kDt) <= 0) { g.Sound("thunder", g.Rnd() < 0.4f); g.Feel(fThud); }
        if ((sky_ == kFoggy || scene_ == kFarLight || scene_ == kIceEdge) && g.Rnd() < kDt * 0.028f) g.Sound("foghorn"); else if (air_.dark < 0.4f && (scene_ == kPier || scene_ == kKelp || scene_ == kFerry || scene_ == kFarLight) && g.Rnd() < kDt * 0.05f) g.Sound("gull", g.Pick(3));
        if (scene_ == kFerry && g.Rnd() < kDt * 0.035f) g.Sound("creak"); if (scene_ == kReed && air_.dark > 0.4f && g.Rnd() < kDt * 0.14f) g.Sound("frog", g.Pick(2));
    }

    // ---- the fish that pass ----
    void Spawn(int i, bool anywhere) {
        Fishy& f = all_[i]; const int layers = kWaters[place_].layers; const fl far = Sat((cam_ + 60) / (80 * kPx)); f = Fishy{};
        for (int k = 0; k < 6; ++k) {
            const int near = std::clamp(To(depth_) / kLayer, 0, layers - 1), layer = g.Rnd() < 0.55f ? std::clamp(near + g.Pick(3) - 1, 0, layers - 1) : g.Pick(layers); const int s = g.w.Choose(place_, layer, std::max(far, cast_far_), g.w.s.bait); if (s == -2) continue;
            f.fish = s; if (s == -1) { f.find = g.Pick(kFindCount); for (int t = 0; t < 3 && g.w.s.finds[f.find]; ++t) f.find = g.Pick(kFindCount); f.n = 14; f.y = layers * kLayer - 5; f.v = 0; f.x = g.Rnd(70, kWide - 20); f.face = 1; return; }
            f.mm10 = g.w.SizeOf(s, std::max(far, cast_far_)); f.form = g.w.FormOf(); if (const Saved& q = g.w.s; q.fled.fish != kNoFish && q.fled_at == place_ && q.day > q.fled_day && g.Rnd() < 0.05f && kFish[q.fled.fish].layers >> layer & 1) f.fish = q.fled.fish, f.mm10 = std::min(30000, q.fled.mm10 + q.fled.mm10 / 40), f.form = oAgain;      // it has grown since
            f.n = Scale(f.mm10); f.sign = g.Rnd(0.4f, 5); f.y = layer * kLayer + g.Rnd(7, 21); f.y = std::max<fl>(f.y, FishHeight(f.fish, f.n) / 2 + 3); break;
        }
        if (f.fish == -2) { f.shy = 3; return; }
        const bool right = g.Rnd() < 0.5f; f.v = (right ? 1 : -1) * (6 + 11 * g.Rnd()) * (kFish_(i).fight == gRun ? 1.4f : kFish_(i).fight == gDrift ? 0.55f : 1); f.face = right ? 1 : -1; f.x = anywhere ? g.Rnd(64, kWide) : right ? std::max<fl>(56, cam_ - f.n) : cam_ + 170 + f.n * 0.5f;
    }
    const Species& kFish_(int i) const { return kFish[std::max(0, all_[i].fish)]; }
    void Swim(int i) {
        Fishy& f = all_[i]; if (f.fish == -2) { if ((f.shy -= kDt) < 0) Spawn(i, false); return; }
        f.shy = std::max(0.0f, f.shy - kDt); if (f.find >= 0 && (f.sign -= kDt) <= 0) { f.sign = g.Rnd(7, 15); if (clear_ > 0.12f && do_ <= dWait) Put(gsSheen, f.x, 0, 5, 0, 12); } if (i == on_ || f.find >= 0) return;
        const fl fast = f.shy > 2 ? 4.2f : 1; f.x += f.v * fast * kDt; f.y += std::sin(g.t * 0.9f + i * 2) * 1.6f * kDt; if (f.v) f.face = f.v > 0 ? 1 : -1;
        if (f.x < 58 && f.v < 0) f.v = -f.v; if (f.old && f.rounds > 0 && f.shy <= 0 && (f.x - bx_) * f.v > 0 && std::fabs(f.x - bx_) > 58) f.v = -f.v, --f.rounds;      // it goes round the bait: as often as one knows something about it
        if (f.old ? f.x > bx_ + 260 || f.x < bx_ - 200 : f.x > cam_ + 200 + f.n || f.x < cam_ - 60 - f.n || f.x > kWide + 40) { if (!f.old) Spawn(i, false); else f.fish = -2, f.shy = 4; }
        if ((f.sign -= kDt) <= 0) { f.sign = g.Rnd(2.6f, 7.5f); if (!calm_ && i != on_ && f.x > cam_ - 6 && f.x < cam_ + 166) Emit(f); }
    }
    // ---- the signs ----
    static int Shape(int fish) { return Has(fish, qLong) ? 2 : Has(fish, qFlat) ? 3 : Has(fish, qRound) ? 1 : 0; }      // slim, high, long, flat: a group, never a kind
    void Put(int kind, fl x, fl y, fl life, fl v, int n, int shape = 0) { Sign& q = signs_[sign_++ % 12]; if (Whole(g.w.s, psSpyglass)) life *= 1.4f; q = Sign{static_cast<uint8_t>(kind), static_cast<uint8_t>(shape), false, x, y, v, 0, life, n}; sign_x_ = x; sign_y_ = y; sign_t_ = 0; sign_kind_ = kind; }
    void Emit(const Fishy& f) {
        if (clear_ < 0.12f || do_ > dWait) return; const Species& s = kFish[f.fish]; const fl cm = f.mm10 * 0.1f, floor = static_cast<fl>(kWaters[place_].layers * kLayer); const bool low = f.y > floor * 0.62f || s.fight == gCling || s.fight == gSuck || s.fight == gDead, top = f.y < 28, night = air_.dark > 0.5f, sea = scene_ != kReed && scene_ != kBrook && scene_ != kRain && scene_ != kMangrove, plants = scene_ == kKelp || scene_ == kReed || scene_ == kMangrove || scene_ == kBrook || scene_ == kFerry;
        const fl k[kSigns] = {top && clear_ > 0.5f && !night ? 4.0f : 0, top && cm < 60 ? 4.0f : 0, top && cm >= 60 ? 4.0f : 0, low ? 3.0f : 0, !night && !low && f.y < 80 && clear_ > 0.3f && cm < 110 ? 3.0f : 0, clear_ > 0.3f && f.y < 70 && cm > 45 && s.bait == bSpoon ? 2.5f : 0, !night && sea && run_ ? 5.0f : !night && sea && f.y < 60 && s.fight == gRun ? 1.2f : 0, f.y < 44 && Has(f.fish, qShark) && cm > 90 ? 1.5f : 0, plants && low && clear_ > 0.3f ? 2.5f : 0, (night || scene_ == kTrench) && (bloom_ || Has(f.fish, qGlow)) ? 6.0f : 0, 0};
        fl sum = 0; for (fl v : k) sum += v; if (sum <= 0) return; fl v = g.Rnd() * sum; int i = 0; while (i < kSigns - 1 && (v -= k[i]) >= 0) ++i;
        switch (i) {
            case gsShadow: Put(i, f.x, f.y, 1.5f, f.v, f.n, Shape(f.fish)); break; case gsRings: Put(i, f.x, 0, 2.2f, 0, s.bite == iNibble ? 3 : 1); if (g.Rnd() < 0.3f && do_ != dBite) g.Sound("drip"); break;
            case gsSwirl: Put(i, f.x, 0, 1.6f, f.v * 0.3f, std::min(f.n, 40)); g.Sound("dip-small"); break; case gsBubbles: Put(i, f.x, std::min(f.y, floor - 4), 3.4f, s.fight == gCling || s.fight == gSuck || s.fight == gDead ? 0 : f.v * 0.5f, 5); break;
            case gsFlash: Put(i, f.x, f.y, 0.42f, f.v * 2, std::max(2, f.n / 3)); break; case gsFry: Put(i, f.x + f.face * 10, std::max(5.0f, f.y - 6), 1.7f, f.face * 14.0f, 7); break; case gsBirds: Put(i, f.x, 0, 9, f.v * 0.5f, 3); break;
            case gsFin: Put(i, f.x, 0, 2.6f, f.v * 1.2f, std::clamp(f.n / 6, 3, 7)); break; case gsWeed: Put(i, f.x, std::min(floor, 43.0f + 12 * g.Rnd()), 2.2f, 0, 15); break; default: Put(i, f.x, f.y, 1.8f, f.v * 0.4f, 1); break;
        }
    }
    void Murk(Pen& p, int surf) {      // what one does not see: the water closes over the ground, the sooner the less clear it is
        const fl m = 1 - clear_; for (int y = std::max(0, surf + 1); y < 86; ++y) { const fl d = static_cast<fl>(y - surf), k = Sat(m * (0.18f + d / 34) * 1.15f - 0.08f, 0, 0.94f); if (k < 0.03f) continue; const uint32_t c = Tint(air_.sea, air_.deep, Sat(d / (kWaters[place_].layers * kLayer))); const int a = R(k * 256), b = 256 - a; const uint32_t rb = (c & 0xff00ff) * a, gg = (c & 0xff00) * a; uint32_t* o = p.data + y * 160; for (int x = 0; x < 160; ++x) o[x] = kInk | (((o[x] & 0xff00ff) * b + rb) >> 8 & 0xff00ff) | (((o[x] & 0xff00) * b + gg) >> 8 & 0xff00); }
    }
    void Smudge(Pen& p, int x, int y, int n, int shape, bool right, fl dark, int surf) const {      // a body as one sees it from above through moving water: no more than a darker place
        static constexpr fl high[4] = {0.24f, 0.46f, 0.1f, 0.34f}; const uint32_t ink = Tint(air_.deep, 0x07080e, 0.6f); const fl h = std::max(1.0f, n * high[shape]) * 0.5f, half = n * 0.5f;
        for (int i = -To(half); i <= To(half); ++i) { const fl u = (right ? i : -i) / std::max(1.0f, half); fl v = u > -0.55f ? std::sqrt(std::max(0.0f, 1 - (u - 0.2f) * (u - 0.2f) / (u > 0.2f ? 0.64f : 0.72f))) : n > 9 ? 0.18f + (-0.55f - u) * 1.5f : 0.3f; if (shape == 3) v = 1 - std::fabs(u); const int w = To(h * v); const int X = x + i; if (X < 0 || X >= 160) continue; for (int j = -w; j <= w; ++j) { const int Y = y + j + To(std::sin(g.t * 5 + i * 0.35f) * 0.6f); if (Y < 0 || Y <= surf + 1 || Y >= 86) continue; if (clear_ < 0.7f && ((X + Y) & 1)) continue; uint32_t& o = p.data[Y * 160 + X]; o = Tint(o & 0xffffff, ink, dark) | kInk; } }
    }
    void Show(Pen& p, const Sign& q, int cam, int surf) const {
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

    // ---- the cast ----
    void Ready(const Keys& k) {
        World& w = g.w; if (k.b) { Set(dHome); g.Sound("tick"); return; } if (k.select) { g.Go(pgBook, 1); return; }
        if (k.left || k.right || k.wheel) { const int d = k.left || k.wheel < 0 ? kBaits - 1 : 1; do w.s.bait = static_cast<uint8_t>((w.s.bait + d) % kBaits); while (!(w.s.baits >> w.s.bait & 1)); g.Sound("wheel", 6); bait_t_ = 1.6f; g.Dirty(); }
        bait_t_ = std::max(0.0f, bait_t_ - kDt); Cast c; if (g.swing.Free(&c)) { Throw(c.power, c.perfect, true, c.side); return; }
        if (k.a) { Set(dMeter); swung_ = false; power_ = 0; g.Sound("creak-rod"); g.Feel(fTick); }
    }
    void Meter(const Keys& k) {
        if (g.swing.Winding() || g.swing.Moving()) swung_ = true;
        if (!swung_) { const fl u = std::fmod(do_t_, 2 * K.meter) / K.meter; power_ = u < 1 ? u * u * (3 - 2 * u) : 1 - (u - 1) * (u - 1) * (5 - 2 * u); for (int i = 0; i < 5; ++i) g.Light(i, power_ * 5 > i ? 0.75f : 0.05f); if (power_ > K.top) { g.Light(5, 1); if (!top_) g.Feel(fTick), g.Sound("tick", 1); top_ = true; } else top_ = false; }
        else for (int i = 0; i < 5; ++i) g.Light(i, 0.12f + 0.6f * Sat(g.swing.Back() / 60) * (i == 0));
        if (g.swing.Late()) { const Cast c = g.swing.Let(); Throw(c.power, false, true, c.side); return; }
        if (k.a_up || !k.ha) { if (g.swing.Moving()) { const Cast c = g.swing.Let(); Throw(c.power, c.perfect, true, c.side); timing_ = c.timing; } else if (swung_ && do_t_ < 0.25f) Set(dReady); else Throw(swung_ ? 0.3f : 0.2f + 0.8f * power_, !swung_ && power_ > K.top, false, false); }
    }
    void Throw(fl power, bool perfect, bool swing, bool side) {
        World& w = g.w; dist_ = w.Range() * (swing ? 0.28f + 0.72f * power : K.keys * (0.22f + 0.78f * power)) * (perfect ? K.perfect : 1); dist_ = std::min(dist_, (kWide - kFirst - 30.0f) / kPx); cast_far_ = Sat(dist_ / 80 + (perfect ? 0.08f : 0)); perfect_ = perfect; swing_ = swing; low_ = side; timing_ = 0; trail_ = 0;
        Set(dFly); fly_ = 0.45f + dist_ * 0.0135f; ++w.s.casts; w.s.day_cast = 1; if (swing) ++w.s.swings; if (perfect) ++w.s.perfect; const int dm = R(dist_ * 10); if (dm > w.s.farthest) { farther_ = w.s.farthest > 0; w.s.farthest = static_cast<uint16_t>(dm); } else farther_ = false;
        g.Sound("whoosh", std::min(4, static_cast<int>(power * 5))); if (perfect) g.Sound("perfect"); g.Feel(swing ? fStrike : fPull); w.Check(); first_ = false; cast_++;
    }
    void Fly() {
        const fl q = Sat(do_t_ / fly_), high = (low_ ? 5 : 13) + dist_ * (low_ ? 0.16f : 0.42f); bx_ = Lerp(54, kFirst + dist_ * kPx, q); by_ = Lerp(-27, 0, q) - std::sin(q * kPiF) * high; cam_to_ = Eye();
        for (int i = 0; i < 5; ++i) g.Light(i, Sat(1 - std::fabs(q * 5 - i) * 0.8f)); g.Hum(0.12f * (1 - q)); if (static_cast<int>(do_t_ * 60) % 3 == 0) g.Sound("wheel", 2 + static_cast<int>(12 * (1 - q)));
        if (perfect_ && (trail_ += kDt) > 0.03f) { trail_ = 0; Drop& d = drops_[drop_++ % 36]; d = {bx_, by_, g.Rnd(-6, 6), -14, 0.6f, kWarm}; }
        if (q >= 1) { Set(dWait); by_ = 0; hook_ = 0; dip_ = low_ ? 2 : 4; tell_ = 0; nudge_ = 0; g.Sound(low_ ? "dip" : "splash", low_); g.Feel(fPeck); Spray(bx_, 0, low_ ? 5 : 10, low_ ? 24 : 42); if (!low_) for (Fishy& f : all_) if (std::fabs(f.x - bx_) < 22 && f.y < 22) f.shy = std::max(f.shy, 3.0f), f.v = f.x > bx_ ? 12.0f : -12.0f; Gather(); Old(); Scrap(); sea_at_ = trip_ > 0 && g.Rnd() < 0.09f ? g.Rnd(4, 9) : 0; }
    }
    // Those that swim somewhere else come to the edge of the picture: nobody waits for a fish that is sixty metres away.
    void Gather() { for (Fishy& f : all_) { const fl eye = Eye(); if (f.fish < 0 || f.old || (f.x > eye - 50 && f.x < eye + 210)) continue; const bool right = g.Rnd() < 0.5f; f.x = right ? eye - f.n * 0.6f - g.Rnd(0, 40) : eye + 160 + f.n * 0.6f + g.Rnd(0, 40); f.x = std::max<fl>(f.x, 60); f.v = std::fabs(f.v) * (right ? 1 : -1); f.face = right ? 1 : -1; } }
    // A piece of something larger lies on the ground near the hook. It glints until it is taken or the boat goes home.
    void Scrap() {
        Saved& s = g.w.s; Fishy& f = all_[kMany - 1]; if (f.fish == -1 && f.find >= kPieceFind) { f.x = Sat(f.x, bx_ - 60, bx_ + 60); return; } if (g.Rnd() > PieceChance(s)) return;
        const int n = PieceIn(s, place_, Dice(s.casts, s.seed)); if (n < 0) return; f = Fishy{}; f.fish = -1; f.find = kPieceFind + n; f.n = 14; f.y = std::min<fl>(kWaters[place_].layers * kLayer - 5, Deep() - 8); f.x = Sat(bx_ + g.Rnd(-26, 30), 70, kWide - 24); f.sign = 0.6f; Tell(g.T("Something glints below", "底下有东西在闪"), 2.2f); g.Sound("coin"); g.Feel(fLift);
    }
    // the one that is in no book: it comes when the lamp of the place burns and the hour is right
    void Old() {
        World& w = g.w; if (met_ || !w.LegendReady(place_) || g.Rnd() > (w.s.count[w.LegendOf(place_)] ? 0.02f : w.Trail(place_) == 3 ? 0.16f : 0.003f) * (1 + 0.3f * w.s.luck)) return; met_ = true; const int i = w.LegendOf(place_); Fishy& f = all_[0]; f = Fishy{}; f.fish = i; f.old = true; f.rounds = static_cast<uint8_t>(1 + w.Trail(place_)); f.mm10 = w.SizeOf(i, 1); f.n = Scale(f.mm10); const int l = kFish[i].layers; int layer = 0; for (int k = 0; k < 7; ++k) if (l >> k & 1) layer = k;
        f.y = std::min<fl>(layer * kLayer + 12, Deep() - 16); f.y = std::max(f.y, 26.0f); f.x = bx_ + 150; f.v = -11; f.face = -1; for (int k = 1; k < kMany; ++k) all_[k].shy = 6, all_[k].v = all_[k].x > bx_ ? 14.0f : -14.0f; g.Tune(-1); g.Sound("old"); g.Feel(fOld); hush_ = 5; Put(gsShadow, bx_ + 90, std::min(f.y, 26.0f), 4, -16, std::max(46, f.n), Shape(i)); if (g.w.Hint(6)) g.Toast(g.T("It goes very quiet.", "周围忽然很安静。")); if (g.Reel(fiOld, w.s.boat, pgSea, 0, 0.8f)) stay_ = true;
    }

    // ---- waiting ----
    void Wait(const Keys& k) {
        World& w = g.w; const fl most = Deep() - 6.0f; if (k.hup) depth_ -= 30 * kDt; if (k.hdown) depth_ += 30 * kDt; if (k.wheel) depth_ += k.wheel * 3; depth_ = Sat(depth_, 6, most);
        hook_ += Sat(depth_ - hook_, -40 * kDt, 34 * kDt); dip_ *= 0.9f; nudge_ = std::max(0.0f, nudge_ - kDt); hush_ = std::max(0.0f, hush_ - kDt);
        if (k.left || k.right) { bx_ = Sat(bx_ + (k.right ? 2 : -3), 60, kWide - 20.0f); nudge_ = 1.2f; dip_ = 1.4f; g.Sound("dip-small"); }      // a small pull makes the bait look alive
        cam_to_ = Eye(); const fl bottom = kWaters[place_].layers * kLayer + (DeepOf(place_) == 1 || DeepOf(place_) == 2 ? 34 : 8) - 46.0f; cam_y_to_ = Sat(hook_ - 30, 0, std::max(0.0f, bottom));
        g.Light(2, 0.10f + 0.08f * std::sin(g.t * 2.2f));
        if (k.b) { Pull_in(); return; }
        if (sea_at_ > 0 && do_t_ > sea_at_ && on_ < 0 && !(all_[0].old && all_[0].fish >= 0)) { sea_at_ = 0; if (g.Tale(mSea, pgSea)) { stay_ = true; return; } }      // while nothing bites, something else happens
        const fl jerk = g.swing.Jerk(); if (k.a || jerk > 0) { if (on_ >= 0 && tell_ > 0 && (k.a || jerk > kSwing.wild)) { Fishy& f = all_[on_]; f.shy = 5; f.v = f.x > bx_ ? 14.0f : -14.0f; f.y += 2; on_ = -1; tell_ = 0; Tell(g.T("Too soon", "太早了"), 1.2f); g.Sound("flee"); ++w.s.lost; } else if (k.a && on_ < 0 && do_t_ > 0.6f) Pull_in(); return; }
        if (on_ < 0) {
            if (do_t_ > 16 && w.s.landed > 8 && g.Rnd() < kDt * 0.05f) g.Voice(rcIdle);
            for (int i = 0; i < kMany; ++i) {
                Fishy& f = all_[i]; if (f.fish == -2 || f.shy > 0) continue; const fl dx = bx_ - f.x, dy = hook_ + 3 - f.y, reach = K.near_x + f.n * 0.4f; if (std::fabs(dx) > reach || std::fabs(dy) > K.near_y + f.n * 0.1f || hook_ < 4) continue;
                if (f.find >= 0) { if (std::fabs(dx) < 9 && std::fabs(dy) < 9) { Notice(i); break; } continue; }
                const Species& s = kFish[f.fish]; if (dx * f.v < 0 && std::fabs(dx) > 14) continue; const fl keen = (s.bait == w.s.bait ? K.liked : f.old ? (w.Trail(place_) == 3 ? 0.1f : 0.04f) : K.other) * (nudge_ > 0 ? 1.9f : 1) * (sky_ == kRainy ? 1.25f : 1); if (g.Rnd() < keen * kDt) { Notice(i); break; }
            }
            return;
        }
        if (trial_.On()) { cam_to_ = Eye(); trial_.What() == cfPluck ? dip_ = 1.2f * trial_.Pull() : nudge_ = 1; if (trial_.Step(k, g)) { Learn(trial_.Well()); if (!trial_.Well()) { all_[on_].shy = 3; on_ = -1; tell_ = 0; Tell(g.T("It turns away", "它游开了"), 1.1f); g.Sound("flee"); } trial_.Stop(); g.swing.Jerk(); } return; }
        Fishy& f = all_[on_]; const Species& s = kFish_(on_); const fl nose = f.find >= 0 ? 0 : f.n * 0.46f; const fl to = bx_ - f.face * nose, dx = to - f.x, dy = hook_ + 3 - f.y, d = std::sqrt(dx * dx + dy * dy);
        if (f.find >= 0) { tell_ += kDt; if (tell_ > 0.7f) { Hooked(0.9f); } return; }
        if (tell_ == 0) {      // it comes nearer, slower and slower
            const fl v = (s.bite == iTake ? 46 : 20) * Sat(0.25f + d / 26); if (d > 1.5f) f.x += dx / d * v * kDt, f.y += dy / d * v * kDt; else { tell_ = 0.01f; tells_ = s.bite == iNibble ? 2 + g.Pick(3) : s.bite == iTake ? 0 : s.bite == iSide ? 1 : 1 + g.Pick(2); next_ = s.bite == iTake ? g.Rnd(0.05f, 0.4f) : g.Rnd(0.4f, 1.0f); } if (std::fabs(dx) > 2 && std::fabs(bx_ - f.x) > nose * 0.7f) f.face = bx_ > f.x ? 1 : -1;
            if (std::fabs(depth_ - hook_) > 6 && g.Rnd() < kDt * 0.8f) { f.shy = 2.5f; on_ = -1; } return;      // the bait runs away from it
        }
        if (wants_ & (1u << cfPluck | 1u << cfJig)) { const int c = wants_ >> cfPluck & 1 ? cfPluck : cfJig; wants_ &= ~(1u << c); Ask(c); return; }      // it looks at the bait, and waits for something
        tell_ += kDt; f.x += dx * 0.12f; f.y += dy * 0.12f; if ((next_ -= kDt) > 0) { if (s.bite == iSide && tells_ == 0) bx_ += f.face * 7 * kDt; if (s.bite == iLift && tells_ == 0) lift_ = std::min(4.0f, lift_ + 6 * kDt); return; }
        if (tells_-- > 0) {      // what the float says before
            switch (s.bite) { case iNibble: dip_ = 2.4f; g.Feel(fPeck); g.Sound("bob"); break; case iLift: dip_ = -1.6f; g.Feel(fLift); g.Sound("bob", 1); break; case iSide: dip_ = 1; bx_ += f.face * 2; g.Feel(fLift); g.Sound("bob"); break; default: dip_ = 3.2f; g.Feel(fSlow); g.Sound("bob", 1); break; }
            for (int i = 1; i < 4; ++i) g.Light(i, 0.45f); if (hook_ < 60 && !calm_) Spray(bx_, 0, 2, 14); next_ = s.bite == iSide || s.bite == iLift ? g.Rnd(0.5f, 0.9f) : g.Rnd(0.28f, 0.95f); return;
        }
        static constexpr fl kOpen[] = {0.78f, 0.62f, 1.05f, 0.9f, 1.3f}; window_ = kOpen[s.bite] + (w.s.landed < 6 ? 0.45f : 0) + (f.old ? 0.25f : 0); Set(dBite); g.swing.Jerk(); g.Sound("gulp"); g.Feel(fBite); if (hook_ < 60 && !calm_) Spray(bx_, 0, 8, 36);
    }
    void Notice(int i) { Wants(i); if (sign_kind_ >= 0 && sign_t_ < 9 && std::fabs(sign_x_ - bx_) < 46 && g.w.s.signs[sign_kind_] < 250) ++g.w.s.signs[sign_kind_], sign_kind_ = -1; on_ = i; tell_ = 0; lift_ = 0; all_[i].keen = true; g.Sound("notice"); }
    void Pull_in() { on_ = -1; g.Sound("reel-in"); Set(dReady); lift_ = 0; }
    void Bite(const Keys& k) {
        Fishy& f = all_[on_]; const Species& s = kFish_(on_); dip_ = s.bite == iLift ? -3.5f : 7 + std::sin(do_t_ * 34) * 1.6f; for (int i = 0; i < 6; ++i) g.Light(i, std::fmod(do_t_, 0.16f) < 0.1f ? 1 : 0.2f); g.Hum(0.75f); if (s.bite == iSide) bx_ += f.face * 16 * kDt; f.x = bx_ - f.face * f.n * 0.46f;
        if (k.a || g.swing.Jerk() > 0) { grade_ = do_t_ < K.grade[0] ? 0 : do_t_ < K.grade[1] ? 1 : do_t_ < window_ * K.grade[2] ? 2 : 3; clean_ = grade_ == 0; static constexpr const char *en[] = {"Clean", "Good", "A little late", "Just caught it"}, *zh[] = {"干净", "稳", "慢了些", "勉强挂住"}; Tell(g.zh ? zh[grade_] : en[grade_], 0.8f); if (clean_) ++g.w.s.clean, g.Sound("perfect"); Hooked(1); return; }
        if (do_t_ > window_) { f.shy = 6; f.v = f.x > bx_ ? 15.0f : -15.0f; on_ = -1; ++g.w.s.lost; Tell(g.T("Too late", "太晚了"), 1.2f); g.Sound("flee"); do_ = dWait; do_t_ = 1; tell_ = 0; lift_ = 0; dip_ = 3; if (f.old) f.fish = -2; Mood(); }
    }

    // ---- the techniques ----
    // What this one will ask for: what is being learned just now; else what its kind can ask for and the hand knows, two at the most, not every time.
    void Wants(int i) {
        const World& w = g.w; const Fishy& f = all_[i]; wants_ = 0; asked_ = 0; lesson_ = -1; if (f.find >= kPieceFind) wants_ = w.s.crafts & (1u << cfPump | 1u << cfShake) & (w.s.craft[cfPump] ? ~0u : ~(1u << cfPump)) & (w.s.craft[cfShake] ? ~0u : ~(1u << cfShake)); if (f.find >= 0 || !w.s.crafts) return; for (int c = 0; c < kCrafts; ++c) if (w.s.crafts >> c & 1 && !w.s.craft[c]) { lesson_ = c; wants_ = 1u << c; return; }
        uint32_t can = CraftsOf(f.fish, f.mm10, place_) & w.s.crafts; int n = f.old ? 3 : 2; if (f.old) can |= w.s.crafts & (1u << cfTrace | 1u << cfRush); for (int c = kCrafts - 1; c >= 0 && n > 0; --c) if (can >> c & 1 && g.Rnd() < (c == cfTrace ? 0.9f : 0.55f)) wants_ |= 1u << c, --n;
    }
    void Ask(int c) { said_t_ = 0; const int level = CraftLevel(g.w.s.craft[c]); trial_.Begin(c, lesson_ == c, level, do_ == dFight ? force_ : kFish_(on_).force, Dice(static_cast<uint32_t>(g.w.s.casts), static_cast<uint32_t>(c + 97))); asked_ |= 1u << c; g.swing.Jerk(); g.swing.Nods(); fl x, y; g.swing.Aim(&x, &y); g.Sound("notice"); g.Feel(fPeck); }
    void Learn(bool well) {
        World& w = g.w; const int c = trial_.What(); if (!well) return; const int was = CraftLevel(w.s.craft[c]); if (w.s.craft[c] < 65000) ++w.s.craft[c]; lesson_ = lesson_ == c ? -1 : lesson_; if (const int now = CraftLevel(w.s.craft[c]); now > was) { static constexpr const char *en[] = {"", "Learned", "Well used to it", "A good hand", "Master"}, *zh[] = {"", "学会了", "熟练了", "很有手感", "大师"}; char b[60]; std::snprintf(b, sizeof b, g.zh ? "%s：%s" : "%s: %s", CraftName(c, g.zh), g.zh ? zh[now] : en[now]); g.Toast(b); g.Sound("fanfare"); g.Feel(fNew); } else g.Sound("perfect"); g.Dirty();
    }
    // The moment for one of them during a fight.
    int Due() const {
        auto want = [&](int c) { return wants_ >> c & 1; }; const bool learn = lesson_ >= 0; if (want(cfTwice) && do_t_ < 0.1f) return cfTwice; if (do_t_ < 0.8f) return -1; if (want(cfGive) && (way_ == wRun || (learn && do_t_ > 1.2f)) && way_t_ < 0.3f) return cfGive; if (want(cfPump) && (way_ == wCling || way_ == wSulk || way_ == wDead || way_ == wDive || learn) && way_t_ > 0.2f) return cfPump;
        if (want(cfShake) && stam_ < 0.72f && (way_ == wDive || way_ == wCling || way_ == wSuck || do_t_ > 4)) return cfShake; if (want(cfTrace) && stam_ < 0.55f) return cfTrace; return want(cfRush) && line_ < 5.5f ? cfRush : -1;
    }
    bool Trying(const Keys& k) {      // true: the fight stands still for it
        if (!trial_.On()) { if (jump_ >= 0 || soon_t_ > 0 || swallow_ > 0 || shark_ > 0) return false; const int c = Due(); if (c < 0) return false; wants_ &= ~(1u << c); Ask(c); }
        const bool over = trial_.Step(k, g); pull_ += (trial_.Pull() - pull_) * std::min(1.0f, kDt * 12); line_ = Sat(line_ + trial_.Gives() * kDt, 3.2f, g.w.Spool() - 1.0f); need_ = 0; good_ = 0; over_ = slack_ = 0; if (!over) return true;
        const int c = trial_.What(); const bool well = trial_.Well(); Learn(well); trial_.Stop(); g.swing.Jerk(); way_t_ = 0; way_end_ = 0.8f; pull_ = 0.5f;
        if (well) { stam_ = std::max(0.0f, stam_ - (c == cfTrace ? 0.45f : c == cfTwice ? 0.16f : 0.26f)); way_ = wRest; g.Feel(fThud); if (c == cfRush) line_ = 2.9f, last_ = true; if (c == cfPump) depth_px_ = std::max(6.0f, depth_px_ - 16); }
        else { stam_ = std::min(1.0f, stam_ + 0.1f); if (c == cfTwice) slack_ = K.slip * 0.4f, Tell(g.T("The hook sits loosely", "钩子挂得不牢"), 1.2f); else way_ = wRun, way_end_ = 1.1f, g.Sound("run"), g.Feel(fPull), line_ = std::min(g.w.Spool() - 2.0f, line_ + 1.5f); }
        return true;
    }

    // ---- the fight ----
    void Hooked(fl) {
        Fishy& f = all_[on_]; const Species& s = kFish_(on_); lift_ = 0; line_ = std::max(6.0f, (bx_ - kFirst) / kPx + 4); depth_px_ = f.y; pull_ = 0.4f; over_ = slack_ = 0; way_ = wSwim; way_t_ = 0; way_end_ = g.Rnd(0.3f, 0.7f); last_ = false; look_ = -99; jump_ = -1; good_ = 0;
        ++g.tally[0]; Weigh(); hooked_ = f.find >= 0 ? 1 : K.bite[grade_]; ate_ = false; hunted_ = false; { const World& w = g.w; const bool sea = scene_ != kReed && scene_ != kBrook && scene_ != kRain && scene_ != kIceEdge && DeepOf(place_) != 1, may = sea && f.find < 0 && !f.old && f.mm10 >= 600 && s.fight < gFlick && w.s.landed >= 20; hunt_at_ = may && g.Rnd() < (!(w.s.told >> 4 & 1) && w.s.landed > 60 ? 0.5f : 0.035f) ? g.Rnd(1.5f, 3.5f) : 0; } row_ = 0; well_ = 0; half_ = false; inner_ = -1; soon_ = wRest;
        stam_ = clean_ ? 0.82f : grade_ == 1 ? 0.92f : 1; Set(dFight); if (force_ > 7 && f.find < 0) g.Voice(rcBig, 0.6f); cam_to_ = 0; cam_y_to_ = 0; g.swing.Settle(false); g.Stop(0.085f); g.Shake(0.22f, 1.6f); g.Sound("strike"); g.Feel(fStrike); if (force_ > 5) g.Tune(6); else g.Tune(-1);
    }
    void Weigh() {      // how hard it pulls, and for how long
        const Fishy& f = all_[on_]; const Species& s = kFish_(on_); if (f.find >= 0) { force_ = f.find >= kPieceFind ? 5 : 2; tough_ = f.find >= kPieceFind ? 3.2f : 2; } else { const fl q = Sat((f.mm10 * 0.1f - s.from) / std::max(1, s.to - s.from)); force_ = s.force * (0.72f + 0.5f * q); tough_ = 3.2f + force_ * 0.92f; if (f.old) tough_ *= 1.35f; } ratio_ = force_ / g.w.Strength();
    }
    // What it does next. Whatever has an answer is announced: for a moment it holds its breath, the tip of the rod trembles, and hand and ear are told what is coming.
    void Next() {
        const Way w = Choose(); if (!kNeed[w] || all_[on_].find >= 0) { Start(w); return; } ++g.tally[1]; soon_ = w; soon_t_ = K.warn * (g.w.s.landed < 12 ? 1.5f : 1); answered_ = false; way_ = wRest; way_t_ = 0; way_end_ = 9; static constexpr Beat feel[] = {fTick, fSoonRun, fSoonDive, fSoonJump, fSoonNear}; g.Feel(feel[kNeed[w]]); static constexpr int note[] = {0, 12, 3, 9, 6}; g.Sound(kNeed[w] == 2 ? "pluck-low" : "pluck", note[kNeed[w]]); if (w == wJump) Spray(FishX(), 0, 3, 16), g.Voice(rcJump, 0.35f);
    }
    // Answered in time: it is only half as strong. Three in a row, and it turns its head: then one reels as fast as one can.
    void Met() {
        answered_ = true; ++g.tally[2]; well_ = 0.45f; g.Feel(fGot); g.Sound("pluck", 14 + std::min(row_, 2)); stam_ = std::max(0.0f, stam_ - 0.05f); if (++row_ >= (force_ > 6 ? 3 : 2)) row_ = 0, turned_head_ = 2.2f, Tell(g.T("It turns its head. Reel", "它转头了，快收"), 1.3f), g.Sound("perfect"), g.Feel(fThud);
    }
    bool Answers(int need, bool left, bool up, bool down, bool reel) const { return need == 1 ? left : need == 2 ? up : need == 3 ? down || !reel : need == 4 && reel; }
    // Something large takes the small one off the hook. One must let it swallow; whoever reels has nothing in the end.
    bool Eaten() {
        const World& w = g.w; const Fishy& f = all_[on_]; if (ate_ || f.find >= 0 || f.old || force_ > 4.5f || do_t_ < 2 || line_ < 5 || w.s.landed < 12) return false; const bool first = !(w.s.told >> 7 & 1) && w.s.landed > 30; if (g.Rnd() > kDt * (first ? 0.05f : 0.009f)) return false; ate_ = true;
        int best = -1, mm = f.mm10 * 5 / 2; for (int i = 0; i < 24; ++i) { const int k = g.w.Choose(place_, std::clamp(To(f.y) / kLayer, 0, kWaters[place_].layers - 1), 1, w.s.bait); if (k < 0 || kFish[k].fight >= gFlick || kFish[k].force < force_ * 1.5f || kFish[k].force > w.Strength() * 1.3f) continue; const int n = g.w.SizeOf(k, 1); if (n > mm) best = k, mm = n; }
        if (best < 0) return false; inner_ = f.fish; Fishy& a = all_[on_]; a.fish = best; a.mm10 = mm; a.form = 0; a.n = Scale(mm); swallow_ = K.swallow; ++g.tally[3]; hasty_ = 0; soon_t_ = 0; way_ = wRest; pull_ = 0; g.w.Hint(7); g.Tune(-1); g.Hum(0); g.Shake(0.12f, 1); g.Sound("gulp"); return true;
    }
    bool Swallows(bool reel) {
        if (swallow_ <= 0 && !Eaten()) return false; const fl was = swallow_; swallow_ -= kDt; pull_ += ((reel ? 0.5f : 0.08f) - pull_) * kDt * 6; need_ = 0; good_ = 0; over_ = slack_ = 0; if (was > K.swallow - 0.7f && swallow_ <= K.swallow - 0.7f) g.Feel(fSlow), g.Sound("old"), g.Voice(rcEaten), Tell(g.T("Your fish was eaten", "钩上的鱼被吃掉了"), 1.6f);
        if (swallow_ < K.swallow - 1.2f) { if (reel) hasty_ += kDt; if (std::fmod(swallow_, 0.7f) < kDt) g.Feel(fPeck); } if (hasty_ > 0.4f) { ++g.w.s.lost; g.Sound("flee"); Gone(g.T("Both are gone", "两条都没了"), g.T("It had not swallowed yet", "收得太早，它还没咽下去"), rcEatenOff); return true; }
        if (swallow_ <= 0) { swallow_ = 0; Weigh(); hooked_ = 0.8f; stam_ = 1; line_ = std::min(g.w.Spool() - 4, line_ + 6); way_ = wRun; way_t_ = 0; way_end_ = 1.6f; pull_ = 0.6f; g.Stop(0.1f); g.Shake(0.3f, 2); g.Sound("strike"); g.Sound("run"); g.Feel(fStrike); g.Tune(6); Spray(FishX(), 0, 14, 50); Tell(g.T("Now it is on", "它咽下去了"), 1.0f); } return true;
    }
    // A shark follows a large one. Only a loose line lets the fish swim for its life; whoever is nearly done may also be quicker.
    bool Hunted(bool reel) {
        if (shark_ <= 0) {
            if (hunted_ || hunt_at_ <= 0 || do_t_ < hunt_at_ || line_ < 6) return false;
            hunted_ = true; ++g.tally[5]; shark_ = K.shark; loose_ = 0; soon_t_ = 0; way_ = wRun; way_t_ = 0; way_end_ = 3; g.w.Hint(4); g.Tune(-1); g.Sound("old"); g.Feel(fOld); g.Voice(rcShark); Tell(g.T("A shark. Let go of the line", "有鲨鱼。松开线，让鱼跑"), 2.4f); hush_ = 3; return false;
        }
        const fl was = shark_; shark_ -= kDt; slack_ = 0; if (!reel) loose_ += kDt; else loose_ = std::max(0.0f, loose_ - kDt * 0.5f); if (was > 3.8f && shark_ <= 3.8f) g.Voice(line_ < 8 ? rcSharkNear : rcSharkLet); if (std::fmod(shark_, 0.9f) < kDt) g.Feel(fSlow);
        if (loose_ > K.loose) { shark_ = 0; stam_ = std::min(1.0f, stam_ + 0.12f); line_ = std::min(g.w.Spool() - 3, line_ + 3); g.Voice(rcSharkGone); Tell(g.T("It swims away", "它游走了"), 1.4f); g.Sound("friend"); g.Feel(fHeart); if (force_ > 5) g.Tune(6); return false; }
        if (shark_ <= 0) { shark_ = 0; ++g.tally[6]; ++g.w.s.lost; g.Sound("strike"); g.Feel(fSnap); g.Shake(0.35f, 2.4f); Spray(FishX(), 0, 24, 70); Gone(g.T("The shark took it", "被鲨鱼吃了"), g.T("A loose line lets it flee", "松开线，鱼才逃得掉"), rcSharkTook); return true; } return false;
    }
    Way Choose() {
        const Species& s = kFish_(on_); static constexpr uint8_t k[gSoft + 1][wWays] = {{35, 45, 20}, {24, 14, 62}, {28, 18, 8, 46}, {24, 14, 22, 0, 40}, {24, 6, 22, 0, 0, 48}, {12, 0, 0, 32, 0, 0, 56}, {28, 6, 0, 18, 0, 0, 0, 48}, {24, 70, 6},
            {30, 8, 0, 0, 0, 0, 0, 0, 62}, {26, 8, 0, 6, 0, 0, 0, 0, 0, 60}, {20, 6, 10, 0, 0, 0, 0, 0, 0, 0, 64}, {22, 10, 0, 6, 0, 0, 0, 0, 0, 0, 0, 62}, {16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 84}, {24, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 76}};
        const uint8_t* q = k[all_[on_].find >= 0 ? static_cast<int>(gDrift) : s.fight]; int v = g.Pick(100), i = 0; while (i < wWays - 1 && v >= q[i]) v -= q[i++]; if (i == way_ && i == wRest) i = wSwim; if (i == wSwim && force_ > 2.5f && line_ > 11 && s.fight <= gSpin && g.Rnd() < 0.22f) i = wNear; if (stam_ < 0.12f) i = i == wJump ? wSwim : wRest; return static_cast<Way>(i);
    }
    void Start(Way w) {
        const int i = way_ = w; way_t_ = 0; static constexpr fl a[wWays] = {0.8f, 0.7f, 0.9f, 0.9f, 0.95f, 0.9f, 1.4f, 1.0f, 0.9f, 1.5f, 1.8f, 1.4f, 2.0f, 1.5f, 1.2f}, b[wWays] = {1.7f, 1.6f, 2.1f, 1.9f, 0.95f, 1.9f, 2.8f, 1.9f, 1.8f, 2.8f, 3.6f, 2.6f, 4.0f, 3.0f, 2.0f}; way_end_ = g.Rnd(a[i], b[i]) * (0.65f + 0.35f * stam_); jump_ = way_ == wJump ? 0 : -1; if (answered_ && way_ != wJump && way_ != wNear) way_end_ *= 0.65f, good_ = 1;
        switch (way_) { case wRun: g.Sound("run"); g.Feel(fPull); Spray(FishX(), 0, 5, 34); break; case wDive: g.Sound("dive"); g.Feel(fPull); break; case wJump: g.Sound("splash", 0); g.Feel(fPull); Spray(FishX(), 0, 12, 60); break; case wSulk: case wCling: case wSuck: g.Sound("dive"); g.Feel(fSlow); break; case wJet: g.Sound("run"); Spray(FishX(), FishY(), 9, 16, Tint(0x1c1824, air_.sea, 0.25f)); break; default: break; }
    }
    fl FishX() const { return 62 + 88 * (1 - std::exp(-line_ / 30)); }
    fl FishY() const { if (jump_ >= 0 && way_ == wJump) return -std::sin(Sat(jump_ / 0.95f) * kPiF) * (12 + std::min(16.0f, force_)); return 7 + 34 * (1 - std::exp(-depth_px_ / 44)); }
    void Fight(const Keys& k) {
        if (Trying(k)) return;
        World& w = g.w; Fishy& f = all_[on_]; way_t_ += kDt;
        const fl lx = g.swing.Alive() ? g.swing.LeanX() : k.tilt_x, ly = g.swing.Alive() ? g.swing.LeanY() : k.tilt_y; const bool left = k.hleft || lx < -0.4f, up = k.hup || ly > 0.4f, down = k.hdown || ly < -0.4f;
        const bool reeling = k.ha || k.wheel < 0 || turned_ > 0; if (Swallows(reeling)) return; if (Hunted(reeling)) return; well_ = std::max(0.0f, well_ - kDt); turned_head_ = std::max(0.0f, turned_head_ - kDt);
        if (soon_t_ > 0) { soon_t_ -= kDt; if (!answered_ && way_t_ > 0.08f && Answers(kNeed[soon_], left, up, down, reeling)) Met(); if (soon_t_ <= 0) { if (!answered_ && kNeed[soon_] != 4) row_ = 0; Start(soon_); } } else if (way_t_ > way_end_) { answered_ = false; if (turned_head_ > 0) Start(wRest); else Next(); }
        need_ = soon_t_ > 0 ? kNeed[soon_] : kNeed[way_]; const bool against = need_ && need_ != 4 && Answers(need_, left, up, down, k.ha); good_ = against ? std::min(1.0f, good_ + kDt * 5) : std::max(0.0f, good_ - kDt * 4);
        const bool reel = k.ha || k.wheel < 0 || (turned_ > 0); if (k.wheel) turned_ = 0.16f; turned_ = std::max(0.0f, turned_ - kDt);
        fl level = kPull[way_] * std::min(1.0f, 0.25f + way_t_ * 3) * (0.38f + 0.62f * stam_); if (way_ == wShake) level += 0.22f * std::sin(way_t_ * 26) * stam_; if (answered_ && soon_t_ <= 0) level *= 0.6f; if (way_ == wSpin) level += 0.16f * std::sin(way_t_ * 13) * stam_;
        const bool soft = f.find < 0 && kFish_(on_).fight == gSoft; low_at_ = soft ? 0.16f : K.low; high_at_ = soft ? 0.5f : K.high; const fl part = std::fmod(way_t_, way_ == wJet ? 0.9f : 0.46f);
        if (way_ == wFlick) level *= part < 0.15f ? 1.25f : 0.2f; if (way_ == wJet) level *= part < 0.36f ? 1.15f : 0.12f; if (way_ == wSuck) level *= std::min(1.3f, 0.5f + 0.5f * way_t_);
        if (way_ == wJump) { jump_ += kDt; if (jump_ > 0.95f && jump_ - kDt <= 0.95f) { g.Sound("slap"); g.Feel(fThud); g.Stop(0.05f); g.Shake(0.2f, 1.8f); Spray(FishX(), 0, 16, 66); } if (jump_ > 0.34f && jump_ - kDt <= 0.34f && !answered_ && reel && !down && f.find < 0) { ++g.tally[7]; hooked_ -= K.leap; g.Feel(fSnap); if (hooked_ <= 0) { ++w.s.lost; g.Sound("flee"); Gone(g.T("It shook the hook off", "跳起来，把钩甩掉了"), grade_ > 1 ? g.T("A late strike sits shallow", "提竿迟了，钩得浅") : g.T("Lower the rod when it leaps", "它跳时，竿要放低"), rcOff); return; } } if (jump_ < 0.95f) { if (reel && !down) level += 0.75f; else stam_ -= kDt * 0.14f; } }
        const fl to = level * ratio_ * 0.8f + (reel ? (soft ? 0.62f : K.reel) : -K.ease) - (against && way_ != wJump ? 0.1f : 0); pull_ += (to - pull_) * kDt * (to > pull_ ? K.up : K.down); pull_ = Sat(pull_, 0, 1.25f);
        const fl hold = Sat(level * std::sqrt(ratio_)), was = line_; if (reel) line_ -= w.ReelSpeed() * (turned_head_ > 0 ? 1.9f : way_ == wNear ? 1.5f : 1) * (1 - 0.92f * Sat(hold * 1.05f)) * (pull_ > 0.95f ? 0.5f : 1) * kDt; line_ += hold * (4.2f + force_ * 0.32f) * (reel ? 0.12f : 0.85f) * (against ? 0.5f : 1) * kDt * (way_ == wRest ? 0.3f : 1); if (way_ == wNear) line_ = std::max(4.0f, line_ - 1.5f * kDt), slack_ += reel ? 0 : kDt * 0.8f; clicks_ += std::fabs(line_ - was);
        depth_px_ += (way_ == wDive ? 20 : way_ == wSulk || way_ == wDead ? 8 : way_ == wCling || way_ == wSuck ? 14 : way_ == wFlick ? (part < 0.15f ? -30 : 6) : reel ? -13 : 3) * kDt * (against ? 0.4f : 1); depth_px_ = Sat(depth_px_, 6, static_cast<fl>(kWaters[place_].layers * kLayer - 8));
        stam_ -= kDt / tough_ * (pull_ > high_at_ ? 1.5f : pull_ > low_at_ ? 1.4f : 0.4f) * (1 + (K.against - 1) * good_); stam_ = std::max(0.0f, stam_); if (!half_ && stam_ < 0.45f && force_ > 5) half_ = true, g.Voice(rcHalf, 0.5f);
        // what the hand feels: each way of fighting has its own
        const fl heavy = Sat(0.25f + force_ * 0.045f); if (soon_t_ > 0) g.Hum(0); else switch (way_) { case wNear: break; case wRun: g.Hum(heavy * (0.5f + 0.5f * pull_)); break; case wDive: g.Hum(heavy * 0.7f * (0.6f + 0.4f * std::sin(way_t_ * 9))); break; case wShake: g.Hum(std::sin(way_t_ * 26) > 0.2f ? heavy : 0); break; case wSpin: g.Hum(std::sin(way_t_ * 13) > 0.5f ? heavy * 0.8f : 0); break; case wSulk: g.Hum(std::fmod(way_t_, 0.8f) < 0.14f ? heavy : 0); break; case wJump: case wSoft: break; case wFlick: g.Hum(part < 0.15f ? 0.35f + heavy : 0); break; case wCling: g.Hum(std::fmod(way_t_, 0.13f) < 0.045f ? 0.25f + heavy * 0.5f : 0); break; case wJet: g.Hum(part < 0.36f ? heavy * (1 - part * 1.6f) : 0); break;
            case wSuck: g.Hum(heavy * Sat(0.3f + 0.5f * way_t_)); break; case wDead: g.Hum(std::fmod(way_t_, 1.5f) < 0.5f ? heavy * 0.45f : 0); break; default: g.Hum(way_ == wSwim ? heavy * 0.22f : 0); break; }
        if (clicks_ > 0.42f) { clicks_ = 0; if (line_ > was) g.Sound("drag"); else g.Sound("wheel", 3 + R(pull_ * 9)); }
        const fl most = soft ? 0.62f : 1; const bool alarm = pull_ > most - 0.1f; for (int i = 0; i < 5; ++i) g.Light(i, pull_ * 5 > i ? (alarm && std::fmod(g.t, 0.14f) < 0.07f ? 0.15f : 0.8f) : 0.03f); g.Light(5, alarm ? 1 : 0); if (alarm && std::fmod(g.t, 0.22f) < kDt) g.Sound("strain"), g.Feel(fTick);
        over_ = pull_ > most ? over_ + kDt : std::max(0.0f, over_ - 2 * kDt); slack_ = pull_ < 0.06f ? slack_ + kDt : std::max(0.0f, slack_ - kDt * 2);
        if (static_cast<int>(g.t * 60) % 7 == 0 && (way_ == wRun || way_ == wShake) && depth_px_ < 40) Spray(FishX(), 0, 2, 26);
        if (over_ > K.burst || line_ > w.Spool()) { ++w.s.snapped; ++w.s.lost; g.Sound("snap"); g.Feel(fSnap); g.Shake(0.25f, 2); broke_ = true; if (line_ > w.Spool()) Gone(g.T("No line left", "线放完了"), g.T("Hold the rod against its run", "它冲的时候，向反方向压竿"), rcBroke); else if (soft) Gone(g.T("Too rough. It slipped off", "太用力，它滑走了"), g.T("Reel this one softly", "这一种要轻轻地收"), rcOff);
            else Gone(g.T("The line broke", "线断了"), way_ == wJump ? g.T("Reeled in while it leapt", "它跳起来，你还在收") : reel && (way_ == wRun || way_ == wJet) ? g.T("Reeled in while it ran", "它往外冲，你还在收") : reel && need_ == 2 ? g.T("Reeled in while it dived", "它往下钻，你还在收") : ratio_ > 1.1f ? g.T("Too strong for this rod", "这根竿子拉不动它") : g.T("Pulled too hard for too long", "拉得太紧，太久"), rcBroke); return; }
        if (slack_ > K.slip * (0.55f + 0.45f * hooked_)) { ++w.s.lost; g.Sound("flee"); g.Feel(fPeck); Gone(g.T("It let go", "脱钩了"), way_ == wNear ? g.T("It came closer. Reel then", "它朝你游来时，要快收") : grade_ > 1 ? g.T("A late strike sits shallow", "提竿迟了，钩得浅") : g.T("The line hung loose too long", "线松得太久"), rcOff); return; }
        if (line_ < 3) { if (force_ > 7.5f && !last_ && stam_ > 0.02f) { last_ = true; way_ = wRun; way_t_ = 0; way_end_ = 0.9f; line_ = 5; stam_ = std::max(stam_, 0.25f); g.Sound("run"); g.Feel(fPull); Spray(FishX(), 0, 10, 50); g.Voice(rcNear, 0.6f); return; } if (inner_ >= 0) ++g.tally[4], g.Voice(rcEatenGot), g.Toast(g.T("Inside it", "它肚子里有"), FishName(inner_, g.zh)); if (ratio_ > 0.95f && f.find < 0 && inner_ < 0) g.Voice(rcThin, 0.5f); Set(dLand); g.Tune(-1); g.Sound("lift"); g.Stop(0.06f); g.Feel(fPull); Spray(64, 0, 16, 60); slap_ = false; }
        (void)f;
    }
    void Gone(const char* what, const char* why, Call c) { Fishy& f = all_[on_]; if (f.find < 0 && (f.mm10 >= 700 || g.w.GradeOf(f.fish, place_) >= rRare)) g.w.Fled(f.fish, f.mm10); f.x = 150; f.shy = 7; f.v = 16; if (f.old) f.fish = -2, f.shy = 5; on_ = -1; Set(dLost); g.Tune(-1); Tell(what, 2.4f); std::snprintf(why_, sizeof why_, "%s", why); g.Voice(c, c >= rcEaten ? 1 : 0.4f); g.w.Check(); g.Dirty(); }
    void Land() {      // out of the water, slowly, into the arms
        const fl q = Sat(do_t_ / 0.72f); if (q > 0.5f && !slap_) { slap_ = true; g.Sound("drip"); g.Stop(0.07f); } if (static_cast<int>(do_t_ * 60) % 4 == 0) Spray(Lerp(66, 36, q), -std::sin(q * kPiF) * 26, 1, 12); for (int i = 0; i < 5; ++i) g.Light(i, q);
        if (q < 1) return;
        const Fishy f = all_[on_]; if (g.w.s.piece_dry < 60000) ++g.w.s.piece_dry; g.got.fish = f.fish; g.got.find = f.find; g.got.mm10 = f.mm10; g.got.legend = f.old; g.got.form = f.form; g.got.metres = dist_; g.got.far = swing_ && perfect_; all_[on_] = Fishy{}; on_ = -1; ++trip_; fished_ = true; g.Dirty(); if (f.find == 0 && g.Reel(fiBoot, 0, pgCatch, 0, 0.9f)) return; if (f.find < 0 || f.find >= kPieceFind || g.Rnd() > 0.72f || !(g.Tale(g.Rnd() < 0.5f ? mBottle : mBite, pgSea) || g.Tale(mBite, pgSea))) g.Go(pgCatch);
    }

    // ---- what is seen in front ----
    void Tell(const char* s, fl secs) { std::snprintf(said_, sizeof said_, "%s", s); said_t_ = secs; }
    void Best(Keys* k) const { if (g.w.s.baits & (g.w.s.baits - 1) && bait_t_ <= 0) k->right = true; }
    void Hero(Pen& p, int x, int y) {
        Face f; const fl t = g.t; f.mouth = Mouth::kSmile; f.eyes = std::fmod(t, 3.3f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.leg = 0;
        switch (do_) { case dMeter: f.lean = -1; f.mouth = Mouth::kFlat; break; case dFly: f.lean = 1; f.mouth = Mouth::kOpen; break; case dWait: f.pose = Pose::kSit; f.leg = To(std::sin(t * 1.4f)); f.look[1] = tell_ > 0; f.mouth = tell_ > 0 ? Mouth::kFlat : Mouth::kSmile; break; case dBite: f.mouth = Mouth::kO; f.bob = -1; break; case dFight: f.lean = way_ == wRest ? 0 : -1; f.eyes = pull_ > 0.72f ? Eyes::kTight : Eyes::kOpen; f.mouth = pull_ > 0.72f ? Mouth::kFlat : Mouth::kSmile; f.squash = pull_ > 0.85f ? 1 : 0; break; case dLand: f.mouth = Mouth::kOpen; break; case dLost: f.mouth = Mouth::kO; f.look[1] = 1; break; default: break; }
        if (do_ == dReady && do_t_ > 12) f.pose = Pose::kSit, f.leg = To(std::sin(t * 1.4f));
        Smiley(p, x, y, f);
    }
    void Line(Pen& p, int cam, int surf, int hy) {      // rod, line, float and hook
        static constexpr uint32_t kRod[kLevels][2] = {{0xb98a56, 0xd9b27c}, {0xa8875e, 0xe0cfa8}, {0x8a5a34, 0xd59a56}, {0x35323c, 0x6c7488}, {0x8d3751, 0xe2c893}}; const uint32_t* c = kRod[g.w.s.rod]; const fl t = g.t;
        fl back = do_ == dMeter ? (swung_ ? Sat(g.swing.Back() / 70) : 0.25f + 0.75f * power_) * (g.swing.Moving() ? -0.4f : 1) : do_ == dFly ? -Sat(1 - do_t_ * 5) * 0.8f : 0; const fl bend = do_ == dFight ? Sat(pull_, 0, 1.1f) : do_ == dBite ? 0.45f + 0.1f * std::sin(t * 30) : do_ == dLand ? 0.3f : 0;
        const fl hx = kHeroX + 7 - cam, h0 = hy - 5; fl tx = 54 - cam - back * 40 - bend * 3 + (back < 0 ? -back * 6 : 0), ty = hy - 27 + std::fabs(back) * 4 + bend * 15; if (do_ == dFight && need_ == 1 && good_ > 0) tx -= 8 * good_; if (do_ == dFight && need_ == 2 && good_ > 0) ty -= 6 * good_; if (do_ == dFight && need_ == 3 && good_ > 0) ty += 5 * good_; if (soon_t_ > 0) tx += std::sin(t * 55) * 1.2f, ty += std::sin(t * 47) * 1.2f;
        const fl mx = Lerp(hx, tx, 0.55f) - bend * 3, my = Lerp(h0, ty, 0.55f) - bend * 7 - 1; if (cam < 90) { p.Line(hx - 3, h0 + 2, mx, my, c[0], 1); p.Line(hx - 3, h0 + 3, Lerp(hx, mx, 0.4f), Lerp(h0, my, 0.4f) + 1, c[0]); p.Line(mx, my, tx, ty, c[1]); p.Rect(hx + 1, h0 + 1, 3, 3, g.w.s.reel ? 0xb98238 : 0x8f6b50); }
        if (do_ == dReady || do_ == dMeter || do_ == dHome || do_ == dLost) { p.Line(tx, ty, tx + 1, ty + 9, Tint(0xb0a9ae, air_.top, 0.2f)); if (do_ != dLost) { p.Rect(To(tx), To(ty) + 9, 3, 2, kSignal); p.Rect(To(tx), To(ty) + 11, 3, 1, kCardWhite); } return; }
        if (do_ == dLand && on_ < 0) return;      // it is on its way to the next page
        if (do_ == dLand) { const fl q = Sat(do_t_ / 0.72f), x = Lerp(66, 38, q), y = Lerp(4, -22, q) - std::sin(q * kPiF) * 22 + surf; const Fishy& f = all_[on_]; p.Line(tx, ty, x, y - 8, 0xd8d2d5); if (f.find >= 0) DrawFind(p, f.find, To(x), To(y)); else { Dress d; d.form = f.form; d.t = t * 2.4f; d.turn = 1; d.face = 1; const bool big = f.n > 52; if (big) d.turn = 0, d.face = -1; DrawFish(p, f.fish, x + (big ? 16 : 0), y + (big ? 4 : 0), std::clamp(f.n, 6, 92), d); } return; }
        if (do_ == dFight) {
            const Fishy& f = all_[on_]; const fl fx = FishX(), fy = FishY() + surf; const fl shake = way_ == wShake ? std::sin(t * 30) * 2 : pull_ > 0.9f ? std::sin(t * 60) * 0.7f : 0; const uint32_t burn = Tint(0xe8e5e2, kSignal, Sat(pull_ * 1.9f - 0.9f));
            const fl sag = (1 - Sat(pull_ * 1.3f)) * 9; fl ox = tx, oy = ty; for (int i = 1; i <= 9; ++i) { const fl q = i / 9.0f, x = Lerp(tx, fx, q), y = Lerp(ty, fy, q) + std::sin(q * kPiF) * sag + (i < 9 ? shake * std::sin(q * 9) : 0); p.Line(ox, oy, x, y, y > surf ? Tint(burn, air_.sea, 0.35f) : burn); ox = x; oy = y; }
            if (fy < surf) { if (f.find >= 0) DrawFind(p, f.find, To(fx) + 4, To(fy)); else { Dress d; d.form = f.form; d.t = t * 2.2f; d.turn = f.n > 52 ? 0 : 1; d.face = -1; Pen& c = cut_; const int n = std::min(f.n, 92); if (look_ != 1 || (drawn_ & 1)) look_ = 1, c.Clear(), DrawFish(c, f.fish, kCW / 2, kCH / 2, n, d); p.Lay(c, To(fx + (d.turn ? 0 : -n * 0.42f) + shake) - kCW / 2, To(fy + (d.turn ? n * 0.4f : 0)) - kCH / 2); } }
            else {      // below: a darker place, if at all, and air that rises
                if (FishY() < 10 + clear_ * 30 && clear_ > 0.12f) Smudge(p, To(fx + (way_ == wRun ? 1 : -1) * f.n * 0.4f + shake), To(fy) + 1, f.find >= 0 ? 9 : f.n, f.find >= 0 ? 1 : Shape(f.fish), way_ == wRun, 0.5f * clear_, surf); for (int i = 0; i < 4; ++i) { const fl k = std::fmod(t * 1.3f + i * 0.27f, 1.0f); const int b = To(fy - k * 13), a = To(fx + std::sin(t * 4 + i * 2) * 3) + i * 2 - 3; if (b > surf && b < 86) p.Dot(a, b, Tint(air_.foam, air_.sea, 0.3f + 0.4f * k)); }
            }
            if (surf > 0) for (int i = 0; i < 3; ++i) { const int w = 3 + ((static_cast<int>(t * 9) + i * 3) % 9); if (FishY() < 26 && FishY() > 0) { p.Rect(To(fx) - w - 2, surf + (i & 1), 3, 1, air_.foam); p.Rect(To(fx) + w, surf + (i & 1), 3, 1, air_.foam); } }
            return;
        }
        // the float, and the line to it, that hangs a little
        const fl fx = bx_ - cam, fy = do_ == dFly ? by_ + surf : surf + (calm_ ? 0 : dip_ - lift_) + (surf > -2 ? std::sin(t * 1.7f + bx_ * 0.13f) * 0.7f : 0); const uint32_t c2 = Tint(0xcfc8cc, air_.top, 0.25f); const fl sag = do_ == dFly ? -6 : 13; fl ox = tx, oy = ty; const int parts = 12; for (int i = 1; i <= parts; ++i) { const fl q = i / static_cast<fl>(parts), x = Lerp(tx, fx, q), y = std::min(Lerp(ty, fy - 3, q) + std::sin(q * kPiF) * sag, do_ == dFly ? 200.0f : static_cast<fl>(surf)); if (x > -30 && ox < 190) p.Line(ox, oy, x, y, c2); ox = x; oy = y; }
        const int X = To(fx), Y = To(fy); if (Y > -6) { const bool lies = lift_ > 2.5f; if (lies) { p.Rect(X - 3, Y + 2, 3, 2, kCardWhite); p.Rect(X, Y + 2, 3, 2, kSignal); } else { p.Rect(X - 1, Y - 4, 3, 3, kSignal); p.Rect(X - 1, Y - 1, 3, 2, kCardWhite); p.Dot(X, Y - 5, kCardInk); } if (do_ != dFly && surf > 0) { const int w = 4 + static_cast<int>(std::fmod(t * (dip_ > 1 ? 12 : 3), 7)); p.Rect(X - w - 1, surf, 2, 1, air_.foam); p.Rect(X + w, surf, 2, 1, air_.foam); } }
        if (do_ != dFly) { const int hy2 = To(surf + hook_ + (do_ == dBite ? dip_ : dip_ * 0.4f)); const fl sway = std::sin(t * 1.1f) * 1.2f + (dip_ > 1.5f && surf < 0 ? std::sin(t * 40) * dip_ * 0.4f : 0); p.Line(X, std::max(0, surf + 1), X + sway, hy2, Tint(0xb0a9ae, air_.sea, 0.5f)); const int hx2 = X + To(sway); if (g.w.s.bait == bGlow) Blob(p, hx2, hy2 + 2, 2.6, Tint(air_.deep, 0x9be0d0, 0.35f + 0.1f * std::sin(t * 3))); static constexpr uint32_t b[kBaits] = {0xc48464, 0xf3e6cd, 0xecb68e, 0xdfe2e2, 0x8f6b50, 0x9be0d0}; p.Rect(hx2 - 1, hy2 + 1, 3, 2, b[g.w.s.bait]); p.Dot(hx2, hy2 + 3, 0xcfc8cc); p.Dot(hx2 - 1, hy2 + 3, 0xcfc8cc); }
    }
    void Front(Pen& p, int cam, int surf) {
        const World& w = g.w; const fl t = g.t; char b[40]; const bool zh = g.zh;
        // the clock and the sky, small, in the corner
        if (do_ != dFight && do_ != dLand && do_ != dFly && !trial_.On()) { const int m = w.s.minute % 1440; std::snprintf(b, sizeof b, "%d:%02d", m / 60, m / 10 * 10); std::snprintf(b, sizeof b, "%d:%02d", m / 60, m % 60 / 10 * 10); const int x = 157 - TinyWidth(b); Tiny(p, b, x, 4, kCardWhite, kCardInk); SkySign(p, sky_, w.Moon(), air_.dark > 0.5f, x - 14, 2); }
        if (do_ == dReady || do_ == dHome) { p.Rect(3, 71, 13, 13, kGlass); BaitSign(p, w.s.bait, 5, 73); if (bait_t_ > 0) Say(p, zh ? kBaitWares[w.s.bait].zh : kBaitWares[w.s.bait].en, 20, 82, kCardWhite, Align::kLeft, 1); std::snprintf(b, sizeof b, "%d/%d", w.s.hold_n, w.HoldRoom()); if (bait_t_ <= 0) Tiny(p, b, 19, 75, w.s.hold_n >= w.HoldRoom() ? kHoneyC : kPale, kCardInk); }
        if (do_ == dMeter && !swung_) { const int x = 58, y = kSurf - 12; p.Rect(x - 1, y - 1, 52, 6, kCardInk); p.Rect(x, y, 50, 4, 0x3a363f); p.Rect(x, y, To(50 * power_), 4, power_ > K.top ? kWarm : 0xb8946c); p.Rect(x + To(50 * K.top), y, 50 - To(50 * K.top), 4, power_ > K.top ? 0xffffff : 0x8a7350); }
        if (do_ == dFly || (do_ == dWait && do_t_ < 1.3f)) { const fl q = do_ == dFly ? Sat(do_t_ / fly_) : 1; std::snprintf(b, sizeof b, zh ? "%d 米" : "%d m", To(dist_ * q)); const int y = std::max(14, To(surf + (do_ == dFly ? by_ : 0) - 9)); Say(p, b, To(bx_) - cam, y, perfect_ ? kWarm : kCardWhite, Align::kCenter, 1); if (do_ == dWait && (perfect_ || farther_)) Say(p, perfect_ ? g.T("Perfect", "完美") : g.T("Farthest yet", "目前最远"), To(bx_) - cam, y - 13 > 11 ? y - 13 : y + 13, kWarm, Align::kCenter, 1); else if (do_ == dWait && timing_) Say(p, timing_ < 0 ? g.T("A little early", "松手早了点") : g.T("A little late", "松手晚了点"), To(bx_) - cam, y - 13 > 11 ? y - 13 : y + 13, kPale, Align::kCenter, 1); }
        if ((do_ == dWait || do_ == dBite) && cam > 24 && !trial_.On()) {      // the hero looks out of a small window while the float is far away
            p.Rect(2, 61, 27, 25, kCardInk); p.Rect(3, 62, 25, 24, Tint(air_.mid, air_.top, 0.4f)); Face f; f.look[0] = 1; const bool up = tell_ > 0 || do_ == dBite; f.mouth = do_ == dBite ? Mouth::kO : up ? Mouth::kFlat : Mouth::kSmile; f.eyes = std::fmod(t, 3.3f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.look[1] = up ? 0 : 1; Smiley(p, 15, 92 + (do_ == dBite ? -2 : 0), f);
        }
        if (do_ == dBite && !calm_) { const int x = To(bx_) - cam, y = std::max(4, surf - 22 + (static_cast<int>(t * 12) & 1)); p.Rect(x - 2, y - 1, 5, 14, kCardInk); p.Rect(x - 1, y, 3, 7, kWarm); p.Rect(x - 1, y + 9, 3, 3, kWarm); if (w.s.landed < 8) DrawSign(p, Mark::kA, x + 8, y + 1, static_cast<int>(t * 10) & 1); }
        if (trial_.On()) trial_.Draw(p, g, To(do_ == dFight ? FishX() : bx_ - cam), std::max(8, surf)); else if (do_ == dFight) Gauge(p);
        if (said_t_ > 0) { said_t_ -= 0.016f; Say(p, said_, std::max(80, 48 + LettersWidth(said_) / 2), 24, kCardWhite, Align::kCenter, 1); if (do_ == dLost && why_[0] && do_t_ > 0.35f) Say(p, why_, 80, 38, kHoneyC, Align::kCenter, 1); }
        if (do_ == dHome) { Panel(p, 22, 46, 116, 34); Say(p, g.T("Go home?", "回去吗？"), 80, 59, kCardWhite, Align::kCenter); Tag(p, Mark::kB, g.T("Stay", "再等等"), 27, 66, false, false, kPale, 0); Tag(p, Mark::kA, g.T("Home", "回去"), 123, 66, false, true, kCardWhite, 0); }
        const char* hint = nullptr; if (do_ == dReady && w.s.casts < 3 && do_t_ > 0.6f && bait_t_ <= 0) hint = w.s.casts == 1 ? g.T("Swing the card for more", "挥动卡片，能抛得更远") : g.T("Hold A, then let go", "按住 A，再松开"); else if (do_ == dWait && w.s.landed < 2 && on_ < 0 && do_t_ > 1.6f) hint = g.T("Up, down: how deep", "上下键：钩子深浅"); else if (do_ == dWait && w.s.landed < 2 && on_ >= 0) hint = g.T("Wait until it goes under", "等浮漂沉下去"); else if (do_ == dFight && w.s.landed < 3) hint = way_ == wRun || way_ == wDive || way_ == wSulk || way_ == wCling || way_ == wSuck ? g.T("It pulls. Let go of A", "它在拉，松开 A") : g.T("Hold A to reel in", "按住 A 收线");
        if (hint && !trial_.On() && !g.radio.On() && soon_t_ <= 0 && shark_ <= 0 && swallow_ <= 0) { const int w0 = LettersWidth(hint); p.Rect(158 - w0 - 6, 72, w0 + 7, 14, kGlass); Say(p, hint, 156, 83, kCardWhite, Align::kRight); }
    }
    void Gauge(Pen& p) {      // how tight the line is, how fresh the fish, how far it is
        const int x = 44, y = 4, W = 72; const fl t = g.t; const fl top = high_at_ < 0.6f ? 0.62f : 1; const bool alarm = pull_ > top - 0.1f && std::fmod(t, 0.14f) < 0.07f; p.Rect(x - 2, y - 2, W + 4, 12, kCardInk); p.Rect(x, y, W, 4, 0x35313b); p.Rect(x + To(W * low_at_), y, To(W * (high_at_ - low_at_)), 4, 0x5c4a3e); if (top < 1) p.Rect(x + To(W * top), y, 1, 4, kSignal); const int v = To(W * std::min(1.0f, pull_)); const uint32_t c = pull_ > top - 0.1f ? kSignal : pull_ > low_at_ ? kHoneyC : 0x97a0ae; p.Rect(x, y, v, 4, alarm ? 0xffffff : c); p.Rect(x + std::max(0, v - 1), y - 1, 2, 6, kCardWhite);
        p.Rect(x, y + 6, W, 2, 0x35313b); p.Rect(x, y + 6, To(W * stam_), 2, 0x5f9c9a);
        char b[16]; std::snprintf(b, sizeof b, g.zh ? "%d 米" : "%d m", std::max(0, To(line_))); Say(p, b, 157, 13, kCardWhite, Align::kRight, 1);
        if (swallow_ > 0) { if (swallow_ < K.swallow - 0.7f) { DrawSign(p, Mark::kA, 8, 45, false); p.Line(6, 56, 20, 43, kSignal); p.Line(6, 57, 20, 44, kSignal); Say(p, g.T("Wait", "等它咽下"), 24, 54, kWarm, Align::kLeft, 1); p.Rect(24, 57, 40, 2, 0x35313b); p.Rect(24, 57, To(40 * Sat(1 - swallow_ / (K.swallow - 0.7f))), 2, kWarm); } return; }
        if (shark_ > 0) { const int fx = To(FishX()), hx = To(Lerp(fx + 9.0f, 172, Sat(shark_ / K.shark))), hy = kSurf - To(cam_y_) - 4 + (static_cast<int>(t * 4) & 1); for (int i = 0; i < 6; ++i) p.Rect(hx + 5 - i, hy - i, 1 + i / 2 + (5 - i) / 2 + 1, 1, 0x3a4450); p.Rect(hx - 3, hy + 1, 13, 1, air_.foam); Say(p, g.T("Let go", "松手"), 24, 54, static_cast<int>(t * 5) & 1 ? kWarm : kCardWhite, Align::kLeft, 1); p.Rect(24, 57, 40, 2, 0x35313b); p.Rect(24, 57, To(40 * Sat(loose_ / K.loose)), 2, kWarm); DrawSign(p, Mark::kA, 8, 45, false); p.Line(6, 56, 20, 43, kSignal); p.Line(6, 57, 20, 44, kSignal); return; }
        if (need_ == 4) DrawSign(p, Mark::kA, 7, 45, static_cast<int>(t * 9) & 1);
        else if (need_) { const int cx = 12, cy = 50; const bool on = good_ > 0.3f || well_ > 0, blink = std::fmod(t, soon_t_ > 0 ? 0.16f : 0.4f) < (soon_t_ > 0 ? 0.1f : 0.26f); const uint32_t k = on ? kWarm : blink ? kCardWhite : kDim; for (int pass = 0; pass < 2; ++pass) for (int i = 0; i < 6; ++i) { const int w = i + (pass ? 0 : 1), o = pass ? 0 : 1; const uint32_t q = pass ? k : kCardInk; if (need_ == 1) { p.Rect(cx - 5 + i - o, cy - w, 1 + 2 * o, 2 * w + 1, q); if (i > 3) p.Rect(cx, cy - 2 - o, 7 + o, 5 + 2 * o, q); } else { const int s = need_ == 2 ? 1 : -1; p.Rect(cx - w, cy - s * (5 - i) - o, 2 * w + 1, 1 + 2 * o, q); if (i > 3) p.Rect(cx - 2 - o, need_ == 2 ? cy : cy - 6 - o, 5 + 2 * o, 7 + o, q); } } }      // hold against it
        if (need_ && g.w.s.landed < 60 && (soon_t_ > 0 || need_ == 4)) { static constexpr const char *en[] = {"", "Lean left", "Raise it", "Lower it", "Reel fast"}, *zh[] = {"", "向左压", "抬起来", "放低", "快收"}; Say(p, g.zh ? zh[need_] : en[need_], 24, 55, well_ > 0 ? kWarm : kCardWhite, Align::kLeft, 1); }
        for (int i = 0; i < row_; ++i) p.Rect(24 + i * 5, 58, 3, 3, kWarm);      // answered in a row
        if (hooked_ < 0.5f) for (int i = 0; i < 3; ++i) p.Rect(x + W + 6 + i * 3, y + 6, 2, 2, i < R(hooked_ * 6) ? kHoneyC : 0x35313b);      // the hook hardly holds
    }

    bool calm_ = false;                                                  // in the calm nothing is to be seen: neither signs nor what the float does; one feels it
    Trial trial_; uint32_t wants_ = 0, asked_ = 0; int lesson_ = -1;
    int drawn_ = 0, made_ = 0, turn_ = 0, surf_ = -99, painted_ = -1, panned_ = 0, look_ = -99, place_ = 0, scene_ = 0, minute_ = -1, sky_ = 0, on_ = -1, tells_ = 0, need_ = 0, frame_ = 0, timing_ = 0, trip_ = 0, cast_ = 0; uint32_t drop_ = 0; Do do_ = dReady; Way way_ = wRest; Air air_; Fishy all_[kMany]; Drop drops_[36] = {}; Pen cut_; Sign signs_[12]; fl clear_ = 0.5f, sign_x_ = 0, sign_y_ = 0, sign_t_ = 99; int sign_ = 0, sign_kind_ = -1, sweep_ = 1; char said_[44] = "";
    // the fight: what comes next and for how long it is announced, whether it was answered, how many in a row; how deep the hook sits; the one that eats, the one that hunts
    Way soon_ = wRest; fl soon_t_ = 0, well_ = 0, turned_head_ = 0, hooked_ = 1, swallow_ = 0, hasty_ = 0, shark_ = 0, loose_ = 0, hunt_at_ = 0; bool answered_ = false, ate_ = false, hunted_ = false, half_ = false; int row_ = 0, grade_ = 1, inner_ = -1, last_fish_ = -1, again_ = 0; char why_[44] = "";
    int box_ = -1; fl sea_at_ = 0; bool broke_ = false, stay_ = false, fished_ = false, run_ = false, bloom_ = false; bool held_a_ = false, swung_ = false, perfect_ = false, swing_ = false, low_ = false, farther_ = false, clean_ = false, last_ = false, slap_ = false, top_ = false, met_ = false, first_ = false, told_dusk_ = false;
    fl do_t_ = 0, power_ = 0, dist_ = 20, cast_far_ = 0.2f, fly_ = 1, bx_ = 0, by_ = 0, hook_ = 0, depth_ = 22, dip_ = 0, lift_ = 0, nudge_ = 0, tell_ = 0, next_ = 0, window_ = 1, cam_ = 0, cam_to_ = 0, cam_y_ = 0, cam_y_to_ = 0, bait_t_ = 0, said_t_ = 0, flash_ = 0, thunder_ = 0, trail_ = 0, hush_ = 0;
    fl line_ = 0, depth_px_ = 0, pull_ = 0, stam_ = 1, over_ = 0, slack_ = 0, way_t_ = 0, way_end_ = 0, force_ = 1, tough_ = 4, ratio_ = 1, jump_ = -1, good_ = 0, low_at_ = K.low, high_at_ = K.high, clicks_ = 0, turned_ = 0, hand_t_ = 0, to_ = 0.8f;
};
}  // namespace
Page* NewSea(App& a) { return new Sea(a); }
}  // namespace games::tide
