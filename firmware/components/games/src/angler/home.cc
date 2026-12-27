// At home: the quay one walks along, the cat's stall, the workshop, the letterbox.
#include <cstdio>

#include "app.h"
#include "games/portrait.h"
#include "label.h"
#include "works.h"
#include "text.h"
#include "model.h"
#include "piece.h"
#include "tale.h"
#include "cert.h"
#include "film.h"

namespace games::tide {
namespace {
constexpr int kGround = 66, kQuayEnd = 352;
struct Stop { int x; PageId to; const char *en, *zh; };
constexpr Stop kStops[] = {{38, pgTanks, "Tanks", "水缸"}, {92, pgNight, "Sleep", "睡觉"}, {138, pgMail, "Letters", "信箱"}, {198, pgShop, "Workshop", "工坊"}, {232, pgModel, "Models", "模型"}, {262, pgStall, "Sell", "卖鱼"}, {302, pgGlobe, "The world", "远方"}, {338, pgChart, "Set out", "出发"}};
constexpr int kStopN = sizeof kStops / sizeof *kStops;
struct Word { uint8_t who; const char *en, *zh; };
constexpr uint8_t kWordWho[] = {kJules, kJules, kJules, kJules, kXiaohong, kXiaohong, kXiaohong, kXiaohong, kDou, kDou, kDou, kDou, kSeven, kSeven, kSeven, kSeven, kHenrietta, kHenrietta, kHenrietta, kHenrietta};      // who says which row of Word (content/tidings/words.txt)
static_assert(sizeof kWordWho * 2 == nWord);
const struct { Word operator[](int i) const { return {kWordWho[i], Text(xWord + i * 2), Text(xWord + i * 2 + 1)}; } } kWords;

class Harbour final : public Page {
public:
    explicit Harbour(App& a) : Page(a) {}
    void Enter() override {
        World& w = g.w; if (!been_) { been_ = true; x_ = 326; } else if (g.before == pgFilm) x_ = g.film.id < fmOwn ? 302 : 326; else for (const Stop& s : kStops) if (s.to == g.before || (s.to == pgChart && g.before == pgSea) || (s.to == pgTanks && g.before == pgEvening)) x_ = static_cast<fl>(s.x);
        models_ = !kPocket && w.Kinds() >= kModelKinds; if (g.before == pgNight) for (const Model& m : w.s.models) if (PhaseOf(m) == mpShow) { g.Toast(g.T("Jules has something to show", "于勒有东西给你看")); break; }
        if (g.before == pgNight && w.s.day >= 7 && w.s.day % 7 == 0) for (int k = 0, i = static_cast<int>(Dice(w.s.day, w.s.seed) % kFishCount); k < kFishCount; ++k, i = (i + 1) % kFishCount) if (w.Lives(i, w.s.base) && w.s.count[i] && w.Drift(i, w.s.base) > 0) { g.Toast(g.T("Many of them this week", "这一周特别多"), FishName(i, g.zh)); break; }
        w.s.place = w.s.base; said_ = -1; quiet_ = 0.8f; face_ = x_ > 300 ? -1 : 1; if (g.before == pgSea) g.Sound("home"); w.FillOrders(); Mood(); if (!kPocket && g.before != pgFilm && g.before != pgCert) if (const int c = w.Certify(); c >= 0) { g.Dirty(); if (CertAt(c).grade >= cgCopper) g.Reel(fiAward, CertAt(c).grade, pgHarbour); } cam_ = Sat(x_ - 80, 0, 260);
        const int who = Pick_who(1); walk_ = 170 + 90 * g.Rnd(); (void)who; to_ = -1; t_ = 0;
        if (g.before == pgNight && w.s.day >= 2) g.Voice(rcDawn, 0.4f);
    }
    void Step(const Keys& k) override {
        World& w = g.w; t_ += kDt; g.Hiss(300, 0.007f + 0.005f * std::sin(g.t * 0.7f), 1); if (w.s.minute < 19 * 60 && g.Rnd() < kDt * 0.05f) g.Sound("gull", g.Pick(3));
        fl v = 0; if (k.hleft) v = -1; if (k.hright) v = 1; if (k.wheel || k.up || k.down) { const int d = k.wheel > 0 || k.up ? 1 : -1; int at = Near(400); at = std::clamp(at + d, 0, kStopN - 1); if (!There(at)) at += d; goal_ = static_cast<fl>(kStops[at].x); }
        if (v != 0) goal_ = -1; else if (goal_ >= 0) { if (std::fabs(goal_ - x_) < 2) x_ = goal_, goal_ = -1; else v = goal_ > x_ ? 1.5f : -1.5f; }
        run_ = v != 0 ? std::min(1.0f, run_ + kDt * 2) : 0; const fl was = x_; x_ = Sat(x_ + v * (62 + 46 * run_) * kDt, 14, kQuayEnd - 8.0f); if (v) face_ = v > 0 ? 1 : -1, step_ += std::fabs(x_ - was); if (step_ > 11) { step_ = 0; g.Sound("step"); }
        moving_ = std::fabs(x_ - was) > 0.1f; cam_ += (Sat(x_ - 80 + face_ * 12, 0, 260) - cam_) * std::min(1.0f, 5 * kDt);
        const int n = Near(22); if (n != near_) { near_ = n; if (n >= 0) g.Sound("tick", 1); }
        if (quiet_ > 0) quiet_ -= kDt; else Talk();
        if (k.select) { g.Go(pgBook, 2); return; }
        if (k.a && near_ >= 0) Do(kStops[near_].to);
        if (w.s.minute >= kDayEnd && !g.Going()) Night();
    }
    void Draw(Pen& p) override {
        const World& w = g.w; const fl t = g.t; const int cam = R(cam_), sky = w.SkyNow(); if (min_ != w.s.minute || sky_ != sky) min_ = w.s.minute, sky_ = sky, air_ = AirAt(min_, sky, w.s.base); const Air& a = air_; auto X = [&](int x) { return x - cam; }; auto c = [&](uint32_t v) { return Tint(v, a.back, 0.18f + 0.2f * a.dark); }; const bool dark = a.dark > 0.3f;
        Heaven(p, a, 50, t, w.Moon(), w.s.minute, cam); const bool deck = w.Abroad(); const int far = 50 + (deck ? R(std::sin(t * 0.9f) * 1.2f) : 0); for (int y = 50; y < far; ++y) std::memcpy(p.data + y * 160, p.data + 49 * 160, 160 * 4); Backdrop(p, a, w.s.base, cam / 2, far, t); p.Rect(0, far, 160, 86 - far, a.sea); if (!deck) DrawFerry(p, w, cam, far, t, dark, a.back, 0.18f + 0.2f * a.dark); for (int i = 0; i < 24; ++i) p.Rect((i * 53 + R(std::sin(t * 0.8f + i) * 3) - cam / 2 + 640) % 172 - 6, 51 + i * 7 % 15, 4 + i % 4, 1, Tint(a.sea, a.foam, 0.4f));
        if (deck) Rail(p, cam); Tower_big(p, X(38), dark); if (deck) Cabin(p, X(92), dark); else Cottage(p, X(92), dark); Box(p, X(138), dark); Shop(p, X(198), dark); if (!kPocket && models_) Case(p, X(238), dark); Stall(p, X(262), dark); if (w.s.boat >= kShip) Stand(p, X(302), dark);
        if (deck) Deck(p, cam, t); else {
        // the quay
        const uint32_t wood = c(0x8a6248), top = c(0xb98a66), dk = c(0x4a342c), stone = c(0x77707a), st2 = c(0x5a5460); const int join = X(286); p.Rect(0, kGround, std::max(0, join), 20, stone); p.Rect(0, kGround, std::max(0, join), 1, c(0x9d97a0)); for (int i = 0; i < 30; ++i) { const int u = X(i * 19 + (i & 1) * 7 - 8); if (u < join - 10) p.Rect(u, kGround + 4 + i % 3 * 5, 11, 1, st2); }
        p.Rect(join, kGround, X(kQuayEnd) - join, 4, wood); p.Rect(join, kGround, X(kQuayEnd) - join, 1, top); p.Rect(join, kGround + 4, X(kQuayEnd) - join, 1, dk); for (int u = 292; u < kQuayEnd; u += 9) p.Rect(X(u), kGround + 1, 1, 3, dk); for (int u : {296, 322, 347}) { p.Rect(X(u), kGround + 4, 4, 16, wood); p.Rect(X(u) + 3, kGround + 4, 1, 16, dk); p.Rect(X(u) - 1, kGround + 11, 6, 1, Tint(0x55664c, a.sea, 0.3f)); }
        if (w.s.boat) Boat(p, w.s.boat, X(kQuayEnd + 36), 74 + R(std::sin(t * 1.2f) * 0.8f), t, a, dark); else { p.Rect(X(kQuayEnd - 5), kGround - 18, 1, 18, dk); p.Rect(X(kQuayEnd - 7), kGround - 22, 5, 5, dark ? kWarm : c(0xcfc4b0)); }
        }
        if (!deck && w.s.works) DrawWorksBehind(p, w, cam, kGround, t, dark, a.back, 0.18f + 0.2f * a.dark);
        // who is about
        Somebody(p, kJules, X(222), kGround + 1, t, x_ > 222 ? 1 : -1); Somebody(p, kXiaohong, X(250), kGround + 1, t, x_ > 250 ? 1 : -1); Cat(p, X(268), kGround - 14, t, x_ > 268 ? 1 : -1); const int who = Pick_who(1); if (who >= 0) { const fl walk = walk_ + std::sin(t * 0.13f) * 26; Somebody(p, who, X(R(who == kDou ? walk : 160)), kGround + 1, t, who == kDou ? (std::cos(t * 0.13f) > 0 ? 1 : -1) : x_ > 160 ? 1 : -1, who == kDou ? static_cast<int>(t * 5) & 3 : -1); }
        Face f; f.face = face_; f.frame = moving_ ? static_cast<int>(x_ / 5) & 3 : -1; f.eyes = std::fmod(t, 3.3f) < 0.12f ? Eyes::kShut : Eyes::kOpen; if (w.s.hold_n && !moving_ && t_ < 2 && g.before == pgSea) f.mouth = Mouth::kOpen; Cole(p, R(x_) - cam, kGround + 1, f);
        Weather(p, a, t, 2, kGround + 3);
        // in front: the day, the money, what A does
        char b[24]; const int m = w.s.minute % 1440; std::snprintf(b, sizeof b, "%d:%02d", m / 60, m % 60 / 10 * 10); SkySign(p, sky, w.Moon(), a.dark > 0.5f, 3, 2); int bx = Tiny(p, b, 17, 4, kCardWhite, kCardInk); if (Whole(w.s, psGlass)) { bx = 17 + TinyWidth(b) + 5; p.Rect(bx, 5, 1, 1, kPale); p.Rect(bx + 2, 5, 1, 1, kPale); p.Rect(bx + 1, 6, 1, 1, kPale); SkySign(p, w.SkyAt(w.s.day + 1, 720, w.Now()), w.Moon(), false, bx + 5, 2); }      // the barometer: tomorrow
        Money(p, w.s.stamps, 157, 4, kCardWhite, kCardInk);
        if (near_ >= 0 && !moving_) { const Stop& s = kStops[near_]; const char* what = Name(s); const int wide = LettersWidth(what) + 19, x = std::clamp(R(x_) - cam - wide / 2, 2, 158 - wide); p.Rect(x, 71, wide, 14, kGlass); Tag(p, Mark::kA, what, x + 2, 73, false, false, kCardWhite, 0); }
        if (said_ >= 0 && talk_t_ > 0 && X(talk_x_) > -6 && X(talk_x_) < 166) { const char* s = g.zh ? kWords[said_].zh : kWords[said_].en; int l[4][2]; const int n = std::min(2, LettersWrap(s, 118, 1, l, 4)); int wide = 0; for (int i = 0; i < n; ++i) { char q[80]; const int c2 = std::min<int>(79, l[i][1] - l[i][0]); std::memcpy(q, s + l[i][0], c2); q[c2] = 0; wide = std::max(wide, LettersWidth(q)); } const int x = std::clamp(X(talk_x_) - wide / 2 - 5, 2, 158 - wide - 10), y = 14; Sheet(p, x, y, wide + 10, n * 12 + 5); SayWrap(p, s, x + 5, y + 12, 118, 2, kPaperInk, 0, 12); const int tip = std::clamp(X(talk_x_), x + 4, x + wide + 4); for (int i = 0; i < 4; ++i) p.Rect(tip - 3 + i, y + n * 12 + 4 + i, 7 - 2 * i, 1, kPaper); }
    }
    Keys Play() override {
        Keys k; if (t_ < 0.4f) return k; const World& w = g.w; if (to_ < 0) to_ = Wish(); const fl d = kStops[to_].x - x_; if (std::fabs(d) > 3) { k.hright = d > 0; k.hleft = d < 0; } else if (!moving_) { k.a = true; done_ |= 1 << to_; if (kStops[to_].to == pgNight || kStops[to_].to == pgChart) done_ = 0; to_ = -1; t_ = 0.1f; } (void)w; return k;
    }

private:
    int Wish() const { const World& w = g.w; if (w.s.hold_n && !(done_ & 1) && w.s.minute < kNightFall) return 0; if (w.s.hold_n && !(done_ & 4)) return 2; if (w.s.hold_n && !(done_ & 32)) return 5; if (!(done_ & 8)) return 3; if (models_ && !(done_ & 16)) { bool show = w.s.stamps > 6000 && w.s.day % 3 == 2; for (const Model& m : w.s.models) show |= PhaseOf(m) == mpShow; if (show) return 4; } bool any = false; for (const Pet& q : w.s.pets) any |= q.fish != kNoFish; if (any && w.s.minute >= kOpenFrom && !w.s.opened) return 0; if (w.s.opened || w.s.minute >= kNightFall - 60) return w.s.lantern && w.s.day % 3 == 1 && w.s.minute < 23 * 60 ? 7 : 1; if (w.s.boat >= kShip && !(done_ & 64) && Time_to_go()) return 6; return 7; }
    bool Time_to_go() const { const World& w = g.w; int of = 1; const int n = w.Known(w.s.base, &of); if (w.Kinds() >= 300) { if (!w.s.base) return w.s.day % 5 >= 2; return LabelOpen(w, w.s.base) != 2 || w.s.day % 5 == 4; }      // the matchbox labels: four days for each, then on
        if (!w.s.base && w.Wanted() >= 0 && w.s.day % 12) return false; return w.s.base ? (w.Wanted() >= 0 && w.s.day % 3 == 0) || n * 10 >= of * 7 || w.s.day % 6 == 5 : w.s.day % 4 == 3; }
    void Night() { if (!g.Reel(g.Rnd() < 0.7f ? fiSleep : fiSheep, 0, pgNight, 0, 0.3f)) g.Go(pgNight); }
    int Pick_who(int) const { if (g.w.Abroad()) return kSeven; const uint32_t d = Dice(g.w.s.day, 77) % 3; return g.w.s.day == 0 ? kDou : d == 0 ? kDou : d == 1 ? kSeven : kHenrietta; }
    int Near(int reach) const { int best = -1; fl d = static_cast<fl>(reach); for (int i = 0; i < kStopN; ++i) if (There(i) && std::fabs(kStops[i].x - x_) < d) d = std::fabs(kStops[i].x - x_), best = i; return best; }
    bool Evening() const { return g.w.s.minute >= kOpenFrom && !g.w.s.opened; }
    bool There(int i) const { return kStops[i].to == pgGlobe ? g.w.s.boat >= kShip : kStops[i].to != pgModel || (!kPocket && g.w.Kinds() >= kModelKinds); }
    bool Choice() const { if (g.w.Abroad()) return false; for (int i = 1; i < kPlaces; ++i) if (g.w.Open(i)) return true; return false; }
    const char* Name(const Stop& s) const { if (s.to == pgTanks && Evening()) return g.T("Open the tower", "开放灯塔"); if (s.to == pgChart && !Choice()) return g.T("Fish", "钓鱼"); if (s.to == pgTanks && g.w.Abroad()) return g.T("Lamp room", "灯舱"); return g.zh ? s.zh : s.en; }
    void Do(PageId to) {
        World& w = g.w; if (to == pgTanks && Evening()) { bool any = false; for (const Pet& q : w.s.pets) any |= q.fish != kNoFish; if (any) { g.Sound("door"); if (w.s.visitors < 40 || !g.Reel(fiCrowd, 0, pgEvening, 0, 0.12f)) g.Go(pgEvening); return; } } if (to == pgNight) { Night(); return; }
        if (to == pgChart && !Choice()) { g.Sound("set-out"); g.Feel(fPull); if (w.s.been >> w.s.place & 1 || !g.Arrive()) g.Go(pgSea); return; }
        if (!kPocket && to == pgGlobe) { g.Sound("door"); g.Show(fmWhere, 0, pgGlobe); return; }
        g.Sound(to == pgMail ? "letter" : to == pgStall || to == pgShop || to == pgTanks ? "door" : "page"); g.Feel(fPage); g.Go(to);
    }
    void Mood() { const int m = g.w.s.minute; g.Tune(m < 9 * 60 ? 0 : m < 16 * 60 ? 1 : m < 20 * 60 ? 2 : 3); }
    void Talk() {
        if (g.Telling() && talk_t_ <= 0) return;
        if (talk_t_ > 0) { talk_t_ -= kDt; if (talk_t_ <= 0) quiet_ = 2.5f; return; } const int guest = Pick_who(1); const int gx = guest == kDou ? R(walk_ + std::sin(g.t * 0.13f) * 26) : 160; const struct { int who, x; } all[3] = {{kJules, 222}, {kXiaohong, 250}, {guest, gx}};
        for (const auto& q : all) if (std::fabs(q.x - x_) < 24 && !(told_ >> q.who & 1)) { told_ |= 1 << q.who; talk_x_ = q.x; int n = Dice(g.w.s.day, q.who) & 3; for (int i = 0; i < nWord / 2; ++i) if (kWords[i].who == q.who && n-- == 0) { said_ = i; break; } talk_t_ = 3.4f; g.Speak(q.who, 4); return; }
        if (day_ != g.w.s.day) day_ = g.w.s.day, told_ = 0;
    }
    // the buildings; x: the middle of the door
    uint32_t C(uint32_t v) const { return Tint(v, air_.back, 0.2f + 0.2f * air_.dark); }
    void Tower_big(Pen& p, int x, bool dark) {
        if (x < -60 || x > 220) return; const World& w = g.w; const bool lamp = w.s.lights & 1; const fl turn = std::cos(g.t * 0.35f * 6.283f);
        if (lamp && dark && std::fabs(turn) > 0.15f) { const int dir = turn > 0 ? 1 : -1, n = R(std::fabs(turn) * 120); for (int i = 6; i < n; ++i) for (int v = -1 - i / 12; v <= 1 + i / 12; ++v) { const int u = x + dir * i, q = 7 + v; if (u < 0 || u >= 160 || q < 0 || ((u + q) & 1)) continue; uint32_t& d = p.data[q * 160 + u]; d = Tint(d & 0xffffff, kWarm, 0.36f * (1 - i / static_cast<fl>(n + 8))) | kInk; } }
        for (int j = 13; j < kGround; ++j) { const int wd = 9 + (j - 13) / 6; const uint32_t v = C((j - 13) / 11 & 1 ? 0x8d5a6a : 0xf1e8d8); p.Rect(x - wd, j, 2 * wd + 1, 1, v); p.Rect(x + wd - 4, j, 5, 1, Tint(v, 0x17151d, 0.18f)); p.Rect(x - wd, j, 1, 1, Tint(v, 0xffffff, 0.2f)); }
        p.Rect(x - 12, 12, 25, 2, C(0x3a3642)); for (int u = -12; u <= 12; u += 4) p.Rect(x + u, 8, 1, 4, C(0x3a3642)); p.Rect(x - 12, 8, 25, 1, C(0x3a3642)); p.Rect(x - 6, 2, 13, 10, lamp ? (std::fabs(turn) > 0.85f && dark ? 0xfffbe8 : kWarm) : C(0x5a5560)); p.Rect(x - 1, 2, 1, 10, C(0x3a3642)); p.Rect(x + 6, 2, 1, 10, C(0x3a3642)); p.Rect(x - 6, 2, 1, 10, C(0x3a3642)); p.Rect(x - 8, 1, 17, 1, C(0x3a3642)); p.Rect(x - 5, 0, 11, 1, C(0x3a3642));
        for (int i = 0; i < 3; ++i) { const int y = 20 + i * 11, u = i & 1 ? 4 : -7; const bool full = w.TankCount(std::min(kMostTanks - 1, i)) > 0; p.Rect(x + u - 1, y - 1, 6, 8, C(0x4d4654)); p.Rect(x + u, y, 4, 6, full ? Tint(0x5f9c9a, kWarm, 0.3f + 0.1f * std::sin(g.t + i)) : dark ? 0xf6c98a : C(0x6c7488)); if (full) p.Rect(x + u + (static_cast<int>(g.t * 1.4f + i) & 3) % 3, y + 2 + (i & 1), 2, 1, C(0xc48464)); }
        p.Rect(x - 6, kGround - 17, 13, 17, C(0x4d4654)); p.Rect(x - 5, kGround - 16, 11, 16, C(0x6b4c3a)); p.Rect(x, kGround - 16, 1, 16, C(0x4a3630)); p.Dot(x + 2, kGround - 8, kHoneyC); if (Evening()) { p.Rect(x - 5, kGround - 16, 11, 16, 0xf6c98a); p.Rect(x - 5, kGround - 16, 3, 16, C(0x6b4c3a)); p.Rect(x + 11, kGround - 19, 5, 6, kWarm); p.Rect(x + 11, kGround - 20, 5, 1, C(0x3a3642)); }
    }
    // ---- the ship as a harbour ----
    void Rail(Pen& p, int cam) { const uint32_t c = C(0xe6e0d6), d = C(0x9a948e); for (int x = 6 - cam; x < kQuayEnd - 6 - cam; x += 9) if (x > -3 && x < 163) p.Rect(x, kGround - 9, 1, 9, d); p.Rect(std::max(0, 6 - cam), kGround - 10, std::min(160, kQuayEnd - 6 - cam) - std::max(0, 6 - cam), 1, c); p.Rect(std::max(0, 6 - cam), kGround - 6, std::min(160, kQuayEnd - 6 - cam) - std::max(0, 6 - cam), 1, d); }
    void Deck(Pen& p, int cam, fl t) {
        const uint32_t hull = C(0x8d3751), dark = C(0x662638), white = C(0xf1e8d8), wood = C(0xb98a66), top = C(0xd0a47c); const int l = -cam, e = kQuayEnd - cam;
        for (int j = 0; j < 20; ++j) { const int in = j < 4 ? 0 : (j - 4) / 3, bow = j < 13 ? 10 - j * 3 / 4 : 0, x0 = std::max(0, l + 2 + in), x1 = std::min(160, e + bow - in); if (x1 > x0) p.Rect(x0, kGround + j, x1 - x0, 1, j == 0 ? top : j < 3 ? wood : j == 4 || j == 5 ? white : j == 3 ? dark : hull); }
        for (int k = 0; k < 40; ++k) { const int u = k * 9 + 5 - cam; if (u > 0 && u < 159) p.Rect(u, kGround + 1, 1, 2, C(0x9a7050)); } for (int k = 0; k < 12; ++k) { const int u = 18 + k * 29 - cam; if (u < -6 || u > 165) continue; p.Rect(u - 1, kGround + 9, 4, 4, dark); p.Rect(u, kGround + 9, 2, 4, air_.dark > 0.3f ? 0xf6c98a : C(0x4d5a6a)); }
        if (e < 170) { p.Rect(e - 5, kGround - 3, 12, 3, hull); p.Rect(e - 5, kGround - 4, 14, 1, white); p.Rect(e + 2, kGround - 14, 1, 10, C(0x6b5a50)); p.Rect(e + 3, kGround - 14, 5 + (std::sin(t * 4) > 0), 3, C(0xf1e8d8)); }
        for (int x = 0; x < 160; ++x) { const int h = R(std::sin((x + cam) * 0.17f + t * 1.9f) + std::sin((x + cam) * 0.07f - t)); p.Rect(x, 84 - h, 1, 3 + h, air_.sea); if (H2(x + cam, static_cast<int>(t * 2)) % 7 < 2) p.Dot(x, 84 - h, air_.foam); }
    }
    static int H2(int a, int b) { return static_cast<int>(Dice(static_cast<uint32_t>(a + 999), static_cast<uint32_t>(b)) & 0xffff); }
    void Cabin(Pen& p, int x, bool dark) {
        if (x < -40 || x > 200) return; p.Rect(x - 18, kGround - 23, 38, 23, C(0xe9e2d6)); p.Rect(x - 20, kGround - 25, 42, 2, C(0x5a5460)); p.Rect(x + 10, kGround - 37, 6, 12, C(0x8d3751)); p.Rect(x + 10, kGround - 34, 6, 2, C(0xf1e8d8)); p.Rect(x - 5, kGround - 17, 10, 17, C(0x5f757a)); p.Dot(x + 3, kGround - 8, kHoneyC); for (int u : {-12, 13}) { Blob(p, x + u, kGround - 13, 3.6f, C(0xb98238)); Blob(p, x + u, kGround - 13, 2.3f, dark ? 0xf6c98a : C(0x6c7488)); }
        p.Rect(x - 16, kGround - 5, 8, 1, C(0x6b4c3a)); for (int i = 0; i < 3; ++i) p.Rect(x - 16 + i * 3, kGround - 8 - (i & 1), 2, 3 + (i & 1), C(i & 1 ? 0xc46a5e : 0x7c9559));
    }
    void Stand(Pen& p, int x, bool dark) {      // the globe, in the open, under a small roof
        if (x < -20 || x > 180) return; for (int u : {-9, 9}) p.Rect(x + u, kGround - 27, 1, 27, C(0x6b4c3a)); for (int j = 0; j < 4; ++j) p.Rect(x - 12 + j * 2, kGround - 28 - j, 25 - 4 * j, 1, C(j & 1 ? 0xf1e8d8 : 0x5f757a)); p.Rect(x - 4, kGround - 2, 9, 2, C(0x6b4c3a)); p.Rect(x, kGround - 7, 1, 5, C(0xb98238)); Earth e; e.lon = std::fmod(g.t * 20, 360.0f) - 180; e.lat = 15; e.sun = e.lon - 30; e.tilt = 10; DrawEarth(p, static_cast<fl>(x), kGround - 14.0f, 7, e); Hoop(p, static_cast<fl>(x), kGround - 14.0f, 9, C(0xb98238), -1.9f, 1.75f); if (dark) p.Rect(x - 1, kGround - 26, 3, 3, kWarm);
    }
    void Cottage(Pen& p, int x, bool dark) {
        if (x < -40 || x > 200) return; p.Rect(x - 16, kGround - 21, 34, 21, C(0xd9cdb8)); p.Rect(x - 16, kGround - 21, 34, 1, C(0xb5a68c)); for (int j = 0; j < 12; ++j) { p.Rect(x - 20 + j, kGround - 22 - j, 42 - 2 * j, 1, C(j % 3 == 2 ? 0x54414e : 0x6b5260)); } p.Rect(x + 9, kGround - 38, 5, 9, C(0x7a6a70)); for (int i = 0; i < 3; ++i) { const fl q = std::fmod(g.t * 0.35f + i / 3.0f, 1.0f); Blob(p, x + 11 + q * 6, kGround - 40 - q * 11, 1 + q * 1.6f, Tint(air_.mid, 0xc8c2c6, 0.45f * (1 - q))); }
        p.Rect(x - 5, kGround - 15, 10, 15, C(0x5f757a)); p.Dot(x + 3, kGround - 7, kHoneyC); p.Rect(x + 8, kGround - 15, 7, 7, C(0x4d4654)); p.Rect(x + 9, kGround - 14, 5, 5, dark ? 0xf6c98a : C(0x8b929c)); p.Rect(x + 11, kGround - 14, 1, 5, C(0x4d4654)); p.Rect(x - 13, kGround - 15, 6, 7, C(0x4d4654)); p.Rect(x - 12, kGround - 14, 4, 5, dark ? 0xf6c98a : C(0x8b929c)); p.Rect(x + 8, kGround - 7, 7, 2, C(0x6b4c3a)); for (int i = 0; i < 3; ++i) p.Rect(x + 8 + i * 2, kGround - 9, 2, 2, C(i & 1 ? 0xc46a5e : 0x7c9559));
    }
    void Box(Pen& p, int x, bool) {      // the letterbox: its flag is up when there is something in it
        if (x < -20 || x > 180) return; const World& w = g.w; bool full = false; for (const Order& o : w.s.orders) if (o.kind) for (int i = 0; i < w.s.hold_n; ++i) full |= w.Fits(o, w.s.hold[i].fish, w.s.hold[i].mm10); full |= w.s.spare != w.s.mail_n; p.Rect(x - 1, kGround - 11, 3, 11, C(0x6b4c3a)); p.Rect(x - 6, kGround - 19, 13, 9, C(0x8d3751)); p.Rect(x - 5, kGround - 20, 11, 1, C(0x8d3751)); p.Rect(x - 6, kGround - 19, 13, 1, C(0xb0607a)); p.Rect(x - 4, kGround - 16, 8, 1, C(0x3a2430)); const int f = full ? -5 : 0; p.Rect(x + 7, kGround - 16 + f, 1, 6, C(0x4a3630)); p.Rect(x + 7, kGround - 17 + f, 4, 3, full ? kWarm : C(0xcfc4b0)); if (full) { const int y = kGround - 31 - (static_cast<int>(g.t * 2) & 1); p.Rect(x - 5, y, 11, 7, kPaper); p.Line(x - 5, y, x, y + 4, kPaperInk); p.Line(x + 5, y, x, y + 4, kPaperInk); }
    }
    void Shop(Pen& p, int x, bool dark) {
        if (x < -50 || x > 210) return; p.Rect(x - 24, kGround - 25, 50, 25, C(0x8a6a50)); for (int j = 0; j < 25; j += 5) p.Rect(x - 24, kGround - 25 + j, 50, 1, C(0x6b4f3c)); for (int j = 0; j < 7; ++j) p.Rect(x - 28 + j * 2, kGround - 26 - j, 58 - 4 * j, 1, C(j & 1 ? 0x46525a : 0x55646c)); p.Rect(x - 9, kGround - 18, 19, 18, C(0x2c2630)); if (dark) p.Rect(x - 8, kGround - 17, 17, 17, 0x8a5f3c); p.Rect(x - 6, kGround - 7, 13, 2, C(0xb98a66)); p.Rect(x - 5, kGround - 5, 1, 5, C(0xb98a66)); p.Rect(x + 5, kGround - 5, 1, 5, C(0xb98a66)); p.Rect(x - 3, kGround - 9, 6, 2, C(0x97a0ae));
        for (int i = 0; i < 3; ++i) p.Line(x + 14 + i * 4, kGround - 2, x + 16 + i * 4, kGround - 22, C(i == 1 ? 0xd59a56 : 0xb98a56)); Hoop(p, x - 17, kGround - 13, 4.5, C(0xf1e8d8), 2.4, 5.2); p.Rect(x - 18, kGround - 18, 2, 3, C(0x8d5a6a)); p.Rect(x - 18, kGround - 10, 2, 3, C(0x8d5a6a));
        const int y = kGround - 38; p.Rect(x - 6, y, 13, 6, C(0xd9cdb8)); p.Line(x - 3, y + 4, x + 3, y + 1, C(0x5f757a)); p.Rect(x + 2, y + 1, 2, 2, C(0x5f757a));
    }
    void Case(Pen& p, int x, bool dark) {      // the newest model under glass, for whoever passes
        if (x < -30 || x > 190) return; p.Rect(x - 13, kGround - 8, 27, 8, C(0x6b4c3a)); p.Rect(x - 14, kGround - 9, 29, 2, C(0x8a6248)); p.Rect(x - 12, kGround - 26, 25, 17, dark ? 0x8a7a5c : C(0xaebcc0)); const Model* m = nullptr; for (const Model& q : g.w.s.models) if (PhaseOf(q) == mpStands && (!m || q.day >= m->day)) m = &q;
        if (m) { ModelLook k = LookOf(*m); k.pose = moSwim; k.base = baPlank; int n = 22; while (n > 9 && FishHeight(m->fish, n) > 9) --n; DrawModel(p, m->fish, n, k, x, kGround - 9, 0.35f * std::sin(g.t * 0.5f), g.t); } p.Rect(x - 12, kGround - 26, 25, 1, C(0xe6eef2)); p.Rect(x - 12, kGround - 26, 1, 17, C(0xdfe6ea)); p.Rect(x + 12, kGround - 26, 1, 17, C(0xdfe6ea)); p.Rect(x + 7, kGround - 24, 1, 8, C(0xdfe6ea));
    }
    void Stall(Pen& p, int x, bool dark) {
        if (x < -40 || x > 200) return; for (int u : {-19, 18}) p.Rect(x + u, kGround - 32, 2, 32, C(0x6b4c3a)); p.Rect(x - 18, kGround - 13, 37, 13, C(0xb8946c)); p.Rect(x - 20, kGround - 14, 41, 2, C(0xe0c89c)); for (int i = 0; i < 4; ++i) p.Rect(x - 15 + i * 9, kGround - 10, 1, 10, C(0x8f6b50)); for (int i = 0; i < 6; ++i) { const uint32_t v = C(i & 1 ? 0xf1e8d8 : 0x8d5a6a); p.Rect(x - 21 + i * 7, kGround - 36, 7, 6, v); p.Rect(x - 20 + i * 7, kGround - 30, 5, 1, v); } p.Rect(x - 22, kGround - 37, 44, 1, C(0x4d4654));
        for (int i = 0; i < 4; ++i) { p.Rect(x - 16 + i * 5, kGround - 16, 4, 2, C(i & 1 ? 0x97a0ae : 0xbcc4cc)); p.Dot(x - 12 + i * 5, kGround - 17, C(0x97a0ae)); } p.Rect(x + 12, kGround - 21, 6, 7, C(0x4d4654)); p.Rect(x + 13, kGround - 20, 4, 3, C(0x97a0ae)); if (dark) { p.Rect(x, kGround - 29, 4, 4, kWarm); p.Rect(x, kGround - 30, 4, 1, C(0x3a3642)); }
    }
    fl x_ = 326, cam_ = 0, goal_ = -1, step_ = 0, run_ = 0, quiet_ = 0, talk_t_ = 0, walk_ = 200, t_ = 0; bool models_ = false; int face_ = 1, near_ = -1, min_ = -1, sky_ = -1, said_ = -1, talk_x_ = 0, day_ = -1, to_ = -1, done_ = 0; uint32_t told_ = 0; bool been_ = false, moving_ = false; Air air_;
};

// ---- the cat's stall ----
class StallPage final : public Page {
public:
    explicit StallPage(App& a) : Page(a) {}
    void Enter() override { at_ = -1; t_ = 0; count_ = 0; got_ = 0; sum_ = 0; from_ = g.w.s.stamps; fresh_ = 0; n_ = g.w.s.hold_n; g.Tune(1); }
    void Step(const Keys& k) override {
        World& w = g.w; t_ += kDt; happy_ = std::max(0.0f, happy_ - kDt); if (count_ < got_) { roll_ += kDt; if (roll_ > 0.05f) { roll_ = 0; count_ = std::min(got_, count_ + std::max(1, (got_ - count_) / 5)); g.Sound("coin", std::min(9, count_ * 10 / std::max(1, got_))); g.Feel(fCoin); g.Light(count_ % 5, 0.8f); } }
        const int n = w.s.hold_n, was = at_; if (k.right || k.wheel > 0) at_ = at_ + 1 >= n ? -1 : at_ + 1; if (k.left || k.wheel < 0) at_ = at_ < 0 ? n - 1 : at_ - 1; if (k.down) at_ = at_ < 0 ? 0 : std::min(n - 1, at_ + 8); if (k.up) at_ = at_ - 8 < -1 ? -1 : at_ - 8; if (was != at_) g.Sound("tick"), t_ = std::max(t_, 0.3f);
        if (k.b) { g.Sound("door"); if (sum_ < 260 || !g.Reel(fiRich, 0, pgHarbour, 0, 0.7f)) g.Go(pgHarbour); return; }
        if (k.a && t_ > 0.25f) { if (!n) { g.Go(pgHarbour); return; } int pay; if (at_ < 0) { pay = w.SellAll(); } else { pay = w.Price(w.s.hold[at_].fish, w.s.hold[at_].mm10); w.Earn(pay); w.Drop(at_); at_ = std::min(at_, w.s.hold_n - 1); } if (pay) { sum_ += pay; got_ = count_ < got_ ? got_ + pay : pay; count_ = 0; happy_ = 2.2f; g.Sound("cat"); w.Check(); g.Dirty(); } else g.Sound("nope"); fresh_ = 0; t_ = 0; at_ = w.s.hold_n ? at_ : -1; }
    }
    void Draw(Pen& p) override {
        const World& w = g.w; const fl t = g.t; char b[48]; const bool zh = g.zh; p.Rect(0, 0, 160, 86, 0x2e2833); for (int i = 0; i < 7; ++i) { const uint32_t v = i & 1 ? 0xd9cdb8 : 0x7d4d5c; p.Rect(i * 24 - 4, 0, 24, 9, v); p.Rect(i * 24 - 2, 9, 20, 2, v); p.Rect(i * 24 + 1, 11, 14, 1, v); p.Rect(i * 24 - 4, 0, 24, 2, Tint(v, 0x17151d, 0.3f)); }
        p.Rect(74, 12, 1, 7, 0x17151d); p.Rect(71, 19, 7, 6, kWarm); p.Rect(72, 20, 5, 4, 0xfffbe8); p.Rect(70, 18, 9, 1, 0x4a3630); for (int r = 22; r > 8; r -= 7) for (int j = -r; j <= r; ++j) for (int i = -r; i <= r; i += 2) if (i * i + j * j < r * r && 22 + j > 12 && 22 + j < 43 && ((i + j) & 1)) { uint32_t& d = p.data[(22 + j) * 160 + 74 + i]; d = Tint(d & 0xffffff, kWarm, 0.07f) | kInk; }
        p.Rect(39, 20, 19, 23, 0x4a3630); p.Rect(41, 22, 15, 21, 0x8d7466); p.Rect(41, 22, 15, 3, 0xb0937c); Somebody(p, kXiaohong, 48, 47, t, 1, -1, happy_ > 0); Cat(p, 24, 44, t * (happy_ > 0 ? 2.4f : 1), 1); p.Rect(0, 43, 160, 43, 0x9a7a58); p.Rect(0, 43, 160, 2, 0xc8a87c); p.Rect(0, 45, 160, 1, 0x7a5f46);
        if (happy_ > 0) for (int i = 0; i < 3; ++i) { const fl q = std::fmod(happy_ * 0.8f + i * 0.33f, 1.0f); Heart(p, 60 + i * 6, 30 - R((1 - q) * 9), 0xd59aa0); }
        Money(p, w.s.stamps - (got_ - count_), 155, 16, kCardWhite, kCardInk);
        if (got_ && (count_ < got_ || happy_ > 0)) { std::snprintf(b, sizeof b, "+%d", count_); Tiny(p, b, 156 - TinyWidth(b), 26, kWarm, kCardInk); }
        // the fish on ice, eight in a row
        const int n = w.s.hold_n, row = at_ < 0 ? 0 : std::clamp(at_ / 8 - 1, 0, std::max(0, (n + 7) / 8 - 2)); Ice(p, row);
        if (!n) { Say(p, happy_ > 0 ? g.T("Good fish", "好鱼") : g.T("Nothing to sell", "没有鱼可卖"), 80, 80, kPaperInk, Align::kCenter); return; }
        int orders = 0; for (int i = 0; i < n; ++i) orders += Wanted(i);
        for (int i = row * 8; i < std::min(n, row * 8 + 16); ++i) { const int x = 8 + i % 8 * 18, y = 48 + (i / 8 - row) * 12; if (Wanted(i)) { p.Rect(x + 11, y - 1, 6, 4, kPaper); p.Dot(x + 12, y, kPaperInk); p.Dot(x + 13, y + 1, kPaperInk); p.Dot(x + 14, y, kPaperInk); } if (i == at_) p.Box(x - 1, y - 1, 19, 12, static_cast<int>(t * 4) & 1 ? 0xffffff : kBerryC); }
        p.Rect(0, 73, 160, 13, kGlass); if (at_ < 0) { int pay = 0; for (int i = 0; i < n; ++i) if (!Wanted(i)) pay += w.Price(w.s.hold[i].fish, w.s.hold[i].mm10); DrawSign(p, Mark::kA, 3, 75, 0); Say(p, orders ? g.T("Sell, keep orders", "卖掉，留下订单的") : g.T("Sell all", "全部卖掉"), 16, 84, kCardWhite); Money(p, pay, 156, 77, kWarm); }
        else { const Caught& c = w.s.hold[at_]; DrawSign(p, Mark::kA, 3, 75, 0); const char* name = FishName(c.fish, zh); Say(p, name, 16, 84, kCardWhite); const int left = 156 - TinyWidth("8888") - 10; if (LettersWidth(name) > left - 18) p.Rect(left - 2, 73, 60, 13, kGlass); Money(p, w.Price(c.fish, c.mm10), 156, 77, kWarm); Medal(p, w.Rank(c.fish, c.mm10), 147, 34); std::snprintf(b, sizeof b, "%d.%d", c.mm10 / 10, c.mm10 % 10); Tiny(p, b, 143 - TinyWidth(b), 35, kPale); }
    }
    Keys Play() override { Keys k; if (t_ > 0.7f && count_ >= got_) { k.a = g.w.s.hold_n && !sold_; if (k.a) sold_ = true; else k.b = true, sold_ = false; } return k; }

private:
    bool Wanted(int i) const { const World& w = g.w; for (const Order& o : w.s.orders) if (o.kind && w.Fits(o, w.s.hold[i].fish, w.s.hold[i].mm10)) return true; return false; }
    void Ice(Pen& p, int row) {      // painted a few fish at a time, then only laid down again
        const World& w = g.w; Pen& ice = Spare<0>(148, 26); if (wiped_ != Wiped()) wiped_ = Wiped(), fresh_ = 0; if (row != row_ || n_ != w.s.hold_n || !fresh_) { row_ = row; n_ = w.s.hold_n; fresh_ = 1; next_ = 0; ice.Rect(0, 0, 148, 26, 0xcfdae0); for (int i = 0; i < 90; ++i) { const uint32_t d = Dice(i, 9); ice.Rect(d % 148, d / 148 % 26, 2, 1, d & 4096 ? 0xe8eff2 : 0xaebfca); } ice.Rect(0, 0, 148, 1, 0xf3f7f8); }
        for (int k = 0; k < 2 && next_ < 16; ++k, ++next_) { const int i = row * 8 + next_; if (i >= w.s.hold_n) { next_ = 16; break; } Dress d; d.swim = 0; d.plate = false; const Caught& c = w.s.hold[i]; d.form = c.form; int s = 17; while (s > 9 && FishHeight(c.fish, s) > 11) --s; DrawFish(ice, c.fish, 2 + next_ % 8 * 18 + 8, 1 + next_ / 8 * 12 + 6, s, d); } p.Lay(ice, 6, 47);
    }
    unsigned wiped_ = ~0u; int at_ = -1, count_ = 0, got_ = 0, from_ = 0, n_ = 0, row_ = -1, fresh_ = 0, next_ = 0; int sum_ = 0; fl t_ = 0, roll_ = 0, happy_ = 0; bool sold_ = false;
};

// ---- Jules's workshop ----
class ShopPage final : public Page {
public:
    explicit ShopPage(App& a) : Page(a) {}
    enum What : uint8_t { sBoat, sRod, sLine, sReel, sCrate, sLantern, sBait1, sBait2, sBait3, sBait4, sBait5, sWorks, sAll };
    void Enter() override { t_ = 0; bought_ = 0; for (int i = 0; i < sAll && Done(at_); ++i) at_ = (at_ + 1) % sAll; Look(); g.Tune(1); no_ = 0; }
    void Step(const Keys& k) override {
        World& w = g.w; t_ += kDt; bought_ = std::max(0.0f, bought_ - kDt); no_ = std::max(0.0f, no_ - kDt); const int was = at_; const bool several = Tackle(at_) && Level(at_) > 0;      // up and down: among those one has
        if (several && (k.up || k.down)) { const int n = std::min(kLevels, Level(at_) + 2); view_ = (view_ + (k.down ? 1 : n - 1)) % n; g.Sound("tick"); }
        if (k.right || (k.down && !several) || k.wheel > 0) at_ = (at_ + 1) % sAll; if (k.left || (k.up && !several) || k.wheel < 0) at_ = (at_ + sAll - 1) % sAll; if (at_ != was) g.Sound("tick"), Look(), slide_ = at_ == (was + 1) % sAll ? 1 : -1;
        slide_ *= 0.8f; if (k.b) { g.Sound("door"); g.Go(pgHarbour); return; }
        if (k.a && t_ > 0.2f && Owned()) { const int what = at_ - sRod; if (view_ == w.InUse(what)) { g.Sound("nope"); return; } w.s.back[what] = static_cast<uint8_t>(Level(at_) - view_); g.Sound("place"); g.Feel(fThud); g.Dirty(); return; }
        if (k.a && t_ > 0.2f) { if (Done(at_)) { g.Sound("nope"); return; } const Ware q = Next(at_); if (!w.Pay(q.price)) { no_ = 0.5f; g.Sound("nope"); g.Feel(fPeck); return; } Take(at_); if (Tackle(at_)) w.s.back[at_ - sRod] = 0; bought_ = 1.6f; if (at_ == sWorks) g.Toast(g.T("On the quay from today", "今天起就在码头上"), g.zh ? q.zh : q.en); g.Sound("built"); g.Sound("coin", 4); g.Feel(fNew); g.Shake(0.2f, 1.4f); w.Check(); g.Dirty(); if (at_ == sBoat && w.s.boat <= 2) g.Toast(g.T("New waters on the chart", "海图上有了新的水域")); if (at_ == sBoat) g.Reel(fiBoat, w.s.boat, pgShop); if (at_ == sRod) g.Reel(fiNewrod, 0, pgShop); }
    }
    void Draw(Pen& p) override {
        const World& w = g.w; const bool zh = g.zh; const fl t = g.t; char b[40]; const auto wall = [&] { p.Rect(0, 0, 160, 86, 0x3a2e2c); for (int j = 0; j < 48; j += 8) { p.Rect(0, j, 160, 1, 0x2e2422); p.Rect((j * 13) % 40, j, 1, 8, 0x2e2422); p.Rect(80 + (j * 7) % 40, j, 1, 8, 0x2e2422); } }; wall();
        const bool own = Owned(), done = own || Done(at_); const Ware q = own ? At(at_, view_) : done ? Have(at_) : Next(at_); const int dx = R(slide_ * 60);
        // the thing itself, in the light of the window
        p.Rect(5, 5, 74, 40, 0x211b22); const Air a = AirAt(17 * 60 + 40, kClear, kPier); if (at_ == sBoat) { Pen& pic = kPocket ? p : Scratch(1); const int nr = std::min(5, w.s.boat + (done || bought_ > 0 ? 0 : 1)); extra::Sky(pic, a, nr > 3 ? 33 : 28); pic.Rect(0, nr > 3 ? 33 : 28, 160, 40, a.sea); Boat(pic, std::max(1, nr), 37 + dx, (nr > 3 ? 36 : 31) + R(std::sin(t * 1.4f) * 0.7f), t, a, true); 
            if (kPocket) { Pen& w1 = Spare<0>(72, 38); for (int y = 0; y < 38; ++y) std::memcpy(w1.data + y * 72, p.data + y * 160, 72 * 4); wall(); p.Lay(w1, 6, 6); }      // painted in the picture itself, and then brought to its place
            else for (int y = 0; y < 38; ++y) std::memcpy(p.data + (6 + y) * 160 + 6, pic.data + y * 160, 72 * 4); }
        else { p.Rect(6, 6, 72, 38, 0x2b232a); p.Rect(6, 36, 72, 8, 0x8a6a50); p.Rect(6, 36, 72, 1, 0xb98a66); Thing(p, 42 + dx, 36, done || bought_ > 0); p.Rect(0, 5, 5, 40, 0x3a2e2c); p.Rect(79, 5, 81, 40, 0x3a2e2c); }
        p.Box(5, 5, 74, 40, 0x17151d);
        Somebody(p, kJules, 122, 52, t, -1, -1, bought_ > 0); p.Rect(82, 46, 78, 3, 0x8a6a50); if (bought_ > 0) for (int i = 0; i < 6; ++i) { const fl u = 1.6f - bought_; p.Rect(R(42 + std::cos(i * 1.05f) * u * 30), R(25 - std::sin(i * 1.05f) * u * 18), 2, 2, Tint(0x2b232a, kWarm, Sat(bought_))); }
        Money(p, w.s.stamps, 155, 6, no_ > 0 && std::fmod(no_, 0.16f) < 0.08f ? kSignal : kCardWhite, kCardInk);
        for (int i = 0; i < 5 && at_ < sLantern && i < Steps(at_); ++i) { p.Rect(85 + i * 6, 8, 4, 4, i <= Level(at_) - (at_ == sBoat ? 1 : 0) ? kHoneyC : 0x5a4a44); if (Tackle(at_) && i == view_) p.Rect(85 + i * 6, 13, 4, 1, kWarm); }
        for (int i = 0; i < sAll; ++i) p.Rect(80 - sAll * 2 + i * 4, 47, 2, 2, i == at_ ? kWarm : Done(i) ? 0x5a4a44 : 0x8f7a68);
        Sheet(p, 3, 51, 153, 33); Say(p, zh ? q.zh : q.en, 8, 63, kPaperInk); if (own && view_ != w.InUse(at_ - sRod)) { const char* s = g.T("Take", "换上"); Say(p, s, 137, 63, kPaperInk, Align::kRight); DrawSign(p, Mark::kA, 141, 53, 0); } else if (done) { const char* s = own ? g.T("In use", "在用") : g.T("Yours", "已有"); Say(p, s, 151, 63, kFaint, Align::kRight); } else { DrawSign(p, Mark::kA, 141, 53, 0); std::snprintf(b, sizeof b, "%d", q.price); Money(p, q.price, 138, 55, w.s.stamps >= q.price ? kPaperInk : 0xb0a08c); }
        const char* say = zh ? q.say_zh : q.say_en; const int n = LettersWidth(say); if (n <= 145) Say(p, say, 8, 78, kFaint); else { Pen& s = Spare<2736>(145, 16); s.Clear(); const fl u = std::fmod(t, 8.0f); Say(s, say, -R((n - 145) * Sat((u - 1.2f) / ((n - 145) / 24.0f + 0.5f))), 12, kFaint); p.Lay(s, 8, 66); }
    }
    Keys Play() override { Keys k; if (t_ > 0.45f) { t_ = 0.3f; static constexpr uint8_t order[] = {sRod, sBoat, sReel, sLine, sBait1, sCrate, sLantern, sBait2, sBait3, sBait4, sBait5, sWorks}; int want = -1; uint32_t least = 1u << 30; for (int i : order) if (!Done(i) && Next(i).price < least) least = Next(i).price, want = i; if (g.w.s.boat < kMostBoat && g.w.s.rod >= std::min<int>(3, g.w.s.boat)) { want = sBoat; least = Next(sBoat).price; } if (want >= 0 && g.w.s.stamps >= least) { if (at_ != want) k.right = true; else if (Tackle(at_) && view_ != Level(at_) + 1) k.down = true; else k.a = true; } else if (Tackle(at_) && Level(at_) && g.Pick(12) == 0) { if (Owned()) k.a = true; else k.up = true; } else k.b = true; } return k; }

private:
    static bool Tackle(int i) { return i >= sRod && i <= sReel; }
    bool Owned() const { return Tackle(at_) && view_ <= Level(at_); }
    void Look() { if (Tackle(at_)) view_ = Done(at_) ? g.w.InUse(at_ - sRod) : Level(at_) + 1; }      // first what is still to be had
    static int Steps(int i) { return i == sCrate ? 4 : i == sBoat ? kMostBoat : kLevels; }
    int Level(int i) const { const Saved& s = g.w.s; return i == sBoat ? s.boat : i == sRod ? s.rod : i == sLine ? s.line : i == sReel ? s.reel : i == sCrate ? s.crate : i == sWorks ? s.works : 0; }
    bool Done(int i) const { const Saved& s = g.w.s; return i == sBoat ? s.boat >= kMostBoat : i == sCrate ? s.crate >= 3 : i <= sReel ? Level(i) >= kLevels - 1 : i == sLantern ? s.lantern : i == sWorks ? s.works >= kWorkCount : s.baits >> (i - sBait1 + 1) & 1; }
    Ware At(int i, int l) const { return i == sBoat ? kBoats[l] : i == sRod ? kRods[l] : i == sLine ? kLines[l] : i == sReel ? kReels[l] : i == sCrate ? kCrates[l] : i == sLantern ? kLanternWare[0] : kBaitWares[i - sBait1 + 1]; }
    Ware Next(int i) const { if (i == sWorks) return kWorks[g.w.s.works]; return At(i, i < sLantern ? Level(i) + 1 : 0); }
    Ware Have(int i) const { if (i == sWorks) return kWorks[std::max(0, g.w.s.works - 1)]; return At(i, Level(i)); }
    void Take(int i) { Saved& s = g.w.s; switch (i) { case sBoat: ++s.boat; break; case sRod: ++s.rod; break; case sLine: ++s.line; break; case sReel: ++s.reel; break; case sCrate: ++s.crate; break; case sLantern: s.lantern = 1; break; case sWorks: ++s.works; break; default: s.baits |= 1 << (i - sBait1 + 1); s.bait = static_cast<uint8_t>(i - sBait1 + 1); break; } }
    void Thing(Pen& p, int x, int y, bool have) const {      // y: the bench it stands on
        const int l = Tackle(at_) && bought_ <= 0 ? view_ : std::min(4, Level(at_) + (have ? 0 : 1));
        switch (at_) {
            case sRod: { static constexpr uint32_t c[kLevels][2] = {{0xb98a56, 0xd9b27c}, {0xa8875e, 0xe0cfa8}, {0x8a5a34, 0xd59a56}, {0x45424e, 0x7c8498}, {0x8d3751, 0xe2c893}}; for (int k = 0; k < 2; ++k) p.Line(x - 30, y - 3 - k, x + 4, y - 14 - k, c[l][0]); p.Line(x + 4, y - 15, x + 31, y - 27, c[l][1]); p.Line(x - 30, y - 2, x - 20, y - 5, 0x6b4c3a); for (int i = 0; i < 4; ++i) p.Rect(x - 12 + i * 12, y - 10 - i * 5, 2, 2, 0xe2c893); p.Rect(x - 20, y - 3, 5, 4, 0x97a0ae); break; }
            case sLine: { static constexpr uint32_t c[kLevels] = {0xe0d6c0, 0x9fc0c4, 0x7c9559, 0xa7adb8, 0xe2c893}; p.Rect(x - 10, y - 18, 21, 3, 0x8a6248); p.Rect(x - 10, y - 2, 21, 2, 0x8a6248); p.Rect(x - 7, y - 15, 15, 13, c[l]); for (int j = 0; j < 13; j += 2) p.Rect(x - 7, y - 15 + j, 15, 1, Tint(c[l], 0x17151d, 0.22f)); p.Line(x + 8, y - 6, x + 20, y - 1, c[l]); break; }
            case sReel: { static constexpr uint32_t c[kLevels] = {0xb98a66, 0xdda54c, 0x3a3642, 0x97a0ae, 0x8d3751}; Blob(p, x, y - 13, 11, c[l]); Blob(p, x, y - 13, 8, Tint(c[l], 0x17151d, 0.35f)); const fl t = g.t * 1.5f; for (int i = 0; i < 5; ++i) Blob(p, x + std::cos(t + i * 1.257f) * 5, y - 13 + std::sin(t + i * 1.257f) * 5, 1.4, c[l]); Blob(p, x, y - 13, 2, 0xe8e4de); const fl hx = x + std::cos(t) * 8, hy = y - 13 + std::sin(t) * 8; p.Line(x, y - 13, hx, hy, 0xe8e4de); p.Rect(R(hx) - 1, R(hy) - 1, 4, 4, 0x6b4c3a); p.Rect(x - 6, y - 2, 13, 2, 0x5a5560); break; }
            case sCrate: { const int c = std::min(3, l); if (c == 0) { for (int j = 0; j < 14; ++j) p.Rect(x - 8 + j / 5, y - 14 + j, 17 - j / 5 * 2, 1, 0x97a0ae); } else if (c == 1) { p.Rect(x - 13, y - 15, 27, 15, 0xb98a66); for (int j : {0, 5, 10}) p.Rect(x - 13, y - 11 + j, 27, 1, 0x7c5a42); p.Rect(x - 13, y - 15, 2, 15, 0x8a6248); p.Rect(x + 12, y - 15, 2, 15, 0x8a6248); } else if (c == 2) { p.Rect(x - 15, y - 18, 31, 18, 0xd8dee2); p.Rect(x - 16, y - 20, 33, 4, 0x5f757a); p.Rect(x - 3, y - 17, 7, 3, 0x97a0ae); } else { p.Rect(x - 18, y - 28, 37, 28, 0xbcc4cc); p.Rect(x - 12, y - 24, 19, 24, 0xe2e8ec); p.Rect(x + 3, y - 14, 2, 6, 0x4d4654); for (int i = 0; i < 3; ++i) p.Rect(x + 11, y - 23 + i * 5, 5, 2, 0x8b929c); } break; }
            case sWorks: { const int n = std::clamp(Level(at_) - (have ? 1 : 0), 0, kWorkCount - 1); DrawWork(p, n, n == woFlags ? x - 23 : x, n == woFlags ? y - 22 : n == woClock || n == woGulls ? y + 8 : y, g.t, g.w.s.minute, n == woLamps, 0x2b232a, 0); if (n == woClock || n == woGulls) p.Rect(6, y, 72, 8, 0x8a6a50), p.Rect(6, y, 72, 1, 0xb98a66); break; }      // the tall ones stand behind the bench
            case sLantern: p.Rect(x - 7, y - 3, 15, 3, 0x5a3f36); p.Rect(x - 5, y - 17, 11, 14, kWarm); p.Rect(x - 2, y - 13, 5, 9, 0xfffbe8); p.Rect(x - 7, y - 19, 15, 2, 0x5a3f36); p.Rect(x - 3, y - 22, 7, 3, 0x5a3f36); Hoop(p, x, y - 24, 3, 0x8a6248); for (int r = 9; r < 20; r += 4) Hoop(p, x, y - 10, r + std::sin(g.t * 3) * 0.6f, Tint(0x2b232a, kWarm, 0.16f - r * 0.006f)); break;
            default: { Pen& one = Spare<5056>(9, 9); one.Clear(); BaitSign(one, at_ - sBait1 + 1, 0, 0); p.Rect(x - 17, y - 2, 35, 2, 0xd9cdb8); for (int j = 0; j < 9; ++j) for (int i = 0; i < 9; ++i) if (one.data[j * 9 + i]) p.Rect(x - 13 + i * 3, y - 29 + j * 3, 3, 3, one.data[j * 9 + i]); break; }
        }
    }
    int at_ = sRod, view_ = 1; fl t_ = 0, bought_ = 0, slide_ = 0, no_ = 0;
};

// ---- the letterbox: orders first, then letters, the newest in front ----
class MailPage final : public Page {
public:
    explicit MailPage(App& a) : Page(a) {}
    void Enter() override { visit_.Begin(g, fcBartleby); t_ = 0; from_ = 0; at_ = 0; Saved& s = g.w.s; sent_ = s.delivered; New_ = s.mail_n - std::min<int>(s.spare, s.mail_n); if (New_ > 0) at_ = Orders(); s.spare = s.mail_n; g.Dirty(); g.Tune(2); Gift(); }
    void Step(const Keys& k) override {
        if (visit_.Step(g, k)) return; World& w = g.w; t_ += kDt; const int n = Orders() + w.s.mail_n; if (!n) { g.Go(pgHarbour); return; } at_ = std::min(at_, n - 1); const int was = at_; if (k.right || k.wheel > 0) at_ = (at_ + 1) % n; if (k.left || k.wheel < 0) at_ = (at_ + n - 1) % n; if (at_ != was) { g.Sound("page"); t_ = 0; from_ = 0; Gift(); return; }
        if (k.down && from_ + 3 < lines_) ++from_, g.Sound("tick"); if (k.up && from_ > 0) --from_, g.Sound("tick"); if (k.b) { g.Sound("page"); g.Go(pgHarbour); return; }
        if (k.a && t_ > 0.2f) { const int o = At(at_); if (o < 0) { if (from_ + 3 < lines_) from_ = std::min(from_ + 3, lines_ - 3), g.Sound("page"); else if (Asks(at_)) { const int row = Row(at_); g.tale = {row, pgMail, 0, -1, -1, true}; g.Sound("page"); g.Go(pgTale); } else { at_ = (at_ + 1) % n; from_ = 0; g.Sound("page"); t_ = 0; Gift(); } return; } if (!Fit(o)) { g.Sound("nope"); return; } const uint32_t had = w.s.stamps; w.Give(o); g.Sound("stamp"); g.Feel(fThud); g.Shake(0.16f, 1.5f); if (w.s.stamps > had) g.Sound("coin", 6), g.Feel(fNew); g.Dirty(); t_ = 0; if (w.s.delivered > sent_) sent_ = w.s.delivered, g.Reel(fiOrder, 0, pgMail, 0, 0.4f); }
    }
    void Draw(Pen& p) override {
        if (visit_.Draw(p, g)) return; const World& w = g.w; const bool zh = g.zh; char b[220]; p.Rect(0, 0, 160, 86, 0x4a3a36); for (int j = 0; j < 86; j += 11) p.Rect(0, j, 160, 1, 0x3e302d); const int n = Orders() + w.s.mail_n; if (!n) return; const int at = std::min(at_, n - 1), o = At(at); const int in = R((1 - EaseOut(t_ / 0.18f)) * 24);
        p.Rect(9, 8, 146, 74, 0xd9cdb8);
        if (o < 0) { const Stub& l = Letter_(at); lines_ = DrawLetter(p, g, TaleOf(l.slot), l.day, 5 + in, from_, t_); std::snprintf(b, sizeof b, "%d/%d", at + 1, n); if (from_ + 3 >= lines_ && Asks(at)) Tag(p, Mark::kA, g.T("Answer", "回信"), 142 + in, 66, static_cast<int>(g.t * 2) & 1, true, kPaperInk, 0); for (int i = 0; i < n && n <= 15; ++i) p.Rect(158, 43 - n * 2 + i * 4, 2, 2, i == at ? kWarm : 0x7a655c); return; }
        Sheet(p, 5 + in, 4, 148, 76); const int who = w.s.orders[o].who; Head(p, who, 13 + in, 8); Say(p, zh ? kPeople[who].zh : kPeople[who].en, 34 + in, 19, kPaperInk); std::snprintf(b, sizeof b, "%d/%d", at + 1, n);
        Sheet(p, 131 + in, 8, 16, 16, true); const uint32_t line = kPeople[who].line; p.Rect(134 + in, 11, 10, 10, Tint(line, kPaper, 0.35f)); p.Rect(134 + in, 17, 10, 4, Tint(line, kPaperInk, 0.2f)); p.Rect(138 + in, 13, 2, 4, kWarm); Postmark(p, 126 + in, 17, 7, 0xb98a96); p.Rect(10 + in, 27, 138, 1, kPaper2);
        { const Order& q = w.s.orders[o]; w.OrderText(q, zh, b, sizeof b); lines_ = SayWrap(p, b, 12 + in, 39, 134, 3, kPaperInk, from_, 12); std::snprintf(b, sizeof b, "%d/%d", q.got, q.need); for (int i = 0; i < q.need && i < 8; ++i) { p.Box(12 + in + i * 9, 68, 7, 7, kFaint); if (i < q.got) p.Rect(14 + in + i * 9, 70, 3, 3, kBerryC); } if (Fit(o)) { Tag(p, Mark::kA, g.T("Send", "寄出"), 138 + in, 66, static_cast<int>(g.t * 2) & 1, true, kPaperInk, 0); Money(p, q.pay, 100 + in, 69, kPaperInk); } else Money(p, q.pay, 147 + in, 69, kPaperInk); }
        for (int i = 0; i < n && n <= 15; ++i) p.Rect(158, 43 - n * 2 + i * 4, 2, 2, i == at ? kWarm : 0x7a655c);
    }
    Keys Play() override { Keys k; if (t_ > 0.6f) { const int o = At(std::min(at_, std::max(0, Orders() + g.w.s.mail_n - 1))); if (o >= 0 && Fit(o)) k.a = true; else if (o < 0 && from_ + 3 >= lines_ && Asks(at_)) k.a = true; else if (++seen_ > Orders() + 1) k.b = true, seen_ = 0; else k.right = true; t_ = 0.2f; } return k; }

private:
    Visit visit_;
    int Orders() const { int n = 0; for (const Order& o : g.w.s.orders) n += o.kind > 0; return n; }
    int At(int i) const { for (int k = 0; k < kOrders; ++k) if (g.w.s.orders[k].kind && i-- == 0) return k; return -1; }
    const Stub& Letter_(int i) const { return g.w.s.mail[std::clamp(g.w.s.mail_n - 1 - (i - Orders()), 0, kMostMail - 1)]; }
    int Row(int i) const { return std::max(0, TaleOf(Letter_(i).slot)); }
    bool Asks(int i) const { return tide::Asks(g.w, Row(i)); }
    bool Fit(int o) const { const World& w = g.w; for (int i = 0; i < w.s.hold_n; ++i) if (w.Fits(w.s.orders[o], w.s.hold[i].fish, w.s.hold[i].mm10)) return true; return false; }
    void Gift() { if (g.w.s.mail_n && At(at_) < 0 && at_ - Orders() < New_) { const int i = at_ - Orders(); if (!(opened_ >> i & 1)) { opened_ |= 1 << i; const int q = TaleAt(Row(at_)).gift; if (q) { g.Sound("coin", 5); g.Feel(fCoin); } } } }
    void Head(Pen& p, int who, int x, int y) { Pen& s = Spare<5200>(28, 40); s.Clear(); Somebody(s, who, 13, 36, g.t, 1); const int from = HeadOf(who); for (int j = 0; j < 18; ++j) for (int i = 0; i < 24; ++i) if (s.data[(from + j) * 28 + i + 2]) p.Dot(x - 4 + i, y + j, s.data[(from + j) * 28 + i + 2]); }
    int at_ = 0, from_ = 0, lines_ = 0, New_ = 0, seen_ = 0; uint32_t opened_ = 0, sent_ = 0; fl t_ = 0;
};
}  // namespace
Page* NewHarbour(App& a) { return new Harbour(a); }
Page* NewStall(App& a) { return new StallPage(a); }
Page* NewShop(App& a) { return new ShopPage(a); }
Page* NewMail(App& a) { return new MailPage(a); }
}  // namespace games::tide
