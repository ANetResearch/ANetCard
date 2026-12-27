// Where to: the globe on the desk. One turns it with the cross, the wheel or by leaning the card, reads what waits there, and sets sail.
#include <cstdio>

#include "label.h"
#include "film.h"
#include "text.h"
#include "piece.h"

namespace games::tide {
namespace {
constexpr fl kCx = 44, kCy = 47, kR = 34;
class GlobePage final : public Page {
public:
    explicit GlobePage(App& a) : Page(a) {}
    void Enter() override { fresh_ = true; at_ = g.w.s.base; t_ = 0; e_.lon = kWaters[at_].lon - 60; e_.lat = kWaters[at_].lat * 0.7f; free_ = 0; no_ = 0; sure_ = false; want_ = -1; tries_ = 0; g.Tune(1); }
    void Step(const Keys& k) override {
        World& w = g.w; t_ += kDt; no_ = std::max(0.0f, no_ - kDt); const int was = at_;
        if (sure_) { if (k.b) { sure_ = false; g.Sound("tick"); } if (k.a) Go(); }
        else {
            if (k.left || k.right || k.up || k.down) Seek(k.right - k.left, k.up - k.down), free_ = 0; if (k.wheel) Turn(k.wheel > 0 ? 1 : -1), free_ = 0;
            if (std::fabs(k.tilt_x) > 0.28f || std::fabs(k.tilt_y) > 0.42f) { free_ = 0.7f; e_.lon = Around(e_.lon + k.tilt_x * 150 * kDt); e_.lat = Sat(e_.lat - k.tilt_y * 50 * kDt, -62, 62); at_ = Middle(); }
            if (k.b) { g.Sound("page"); g.Go(pgHarbour); return; } if (k.select) { g.Go(pgBook, 2 + at_ * 4); return; }
            if (k.a && t_ > 0.3f) Ask();
        }
        if ((free_ -= kDt) <= 0) { const fl q = std::min(1.0f, 4.5f * kDt), d = Around(kWaters[at_].lon + 14 - e_.lon); e_.lon = Around(e_.lon + d * q); e_.lat += (Sat(kWaters[at_].lat * 0.8f, -58, 58) - e_.lat) * q; }
        if (at_ != was) { g.Sound("wheel", 5); g.Feel(fTick); t_ = 0.3f; } (void)w;
    }
    void Draw(Pen& p) override {
        const World& w = g.w; const bool zh = g.zh; char b[80]; const Water& a = kWaters[at_]; const World::Voyage v = w.To(at_); const bool here = at_ == w.s.base;
        Earth e = e_; e.sun = Around(kWaters[w.s.base].lon - (w.s.minute - 720) * 0.25f); e.tilt = 20 * std::sin((w.s.day % (4 * kSeasonDays)) / static_cast<fl>(4 * kSeasonDays) * 6.28f); Ball(p, e);
        int x, y; if (!here) Way(p, e, a); for (int i = 0; i < kWaterCount; ++i) { if (!There(i)) continue; if (!OnEarth(e, kWaters[i].lat, kWaters[i].lon, kCx, kCy, kR, &x, &y)) continue; const bool lit = w.s.lights >> i & 1, been = i == 0 || w.s.visited >> i & 1, may = w.To(i).chart; if (lit) { for (int d : {-1, 1}) p.Dot(x + d, y, 0xdda54c), p.Dot(x, y + d, 0xdda54c); p.Dot(x, y, 0xfffbe8); } else p.Dot(x, y, been ? kWarm : may ? 0xf3e6cd : 0x9b8d86); if (i == w.s.base) { p.Rect(x - 1, y - 4, 3, 2, kSignal); p.Rect(x - 1, y - 4, 1, 4, kCardWhite); } }
        if (OnEarth(e, a.lat, a.lon, kCx, kCy, kR, &x, &y)) { const int o = 4 + (std::fmod(g.t, 0.8f) < 0.4f), s = no_ > 0 ? R(std::sin(no_ * 60) * 2) : 0; for (int i : {-1, 1}) for (int j : {-1, 1}) { p.Rect(x + s + i * o - (i > 0), y + j * o, 2, 1, kCardWhite); p.Rect(x + s + i * o, y + j * o - (j > 0), 1, 2, kCardWhite); } }
        // what is written about it
        Sheet(p, 86, 3, 73, 80); int lines[4][2]; const char* name = WaterName(at_, zh); const int n = std::min(2, LettersWrap(name, 66, 1, lines, 4)); SayWrap(p, name, 91, 14, 66, 2, kPaperInk, 0, 12); int yy = 14 + n * 12 - 7;
        std::snprintf(b, sizeof b, "%d.%d%s %d.%d%s", R(std::fabs(a.lat) * 10) / 10, R(std::fabs(a.lat) * 10) % 10, a.lat < 0 ? "S" : "N", R(std::fabs(a.lon) * 10) / 10, R(std::fabs(a.lon) * 10) % 10, a.lon < 0 ? "W" : "E"); Fine(p, b, 91, yy); int of; const int known = w.Known(at_, &of); std::snprintf(b, sizeof b, "%d/%d", known, of); Tiny(p, b, 91, 74, kPaperInk); yy += 7;
        p.Rect(91, yy, 63, 1, kPaper2); yy += 2; SkySign(p, w.SkyAt(w.s.day + v.days, 720, at_), w.Moon(), false, 90, yy); Say(p, SeasonName(w.SeasonAt(at_), zh), 104, yy + 9, kFaint); yy += 12;
        if (here) { Say(p, g.T("Here now", "你在这里"), 91, yy + 9, kBerryC); return; }
        if (!v.ship) { SayWrap(p, a.route == 4 && w.s.boat == kShip ? g.T("Needs an ice bow", "需要破冰船头") : g.T("Needs a lightship", "需要一艘灯船"), 91, yy + 9, 63, 2, kFaint, 0, 12); return; }
        if (!v.chart && a.route >= kDeepRoute) { const int set = psHole + DeepOf(at_); SayWrap(p, g.T("The chart is not whole", "海图还没有凑齐"), 91, yy + 9, 63, 2, kFaint, 0, 12); std::snprintf(b, sizeof b, "%d/%d", PiecesOf(w.s, set), 9); Tiny(p, b, 155 - TinyWidth(b), 74, kBerryC); return; }
        if (!v.chart) { const Route& r = kRouteCharts[a.route]; const int m = std::min(2, SayWrap(p, zh ? r.zh : r.en, 91, yy + 9, 63, 2, kFaint, 0, 12)); if (a.route == w.s.routes + 1) { Money(p, r.price, 141, 73, w.s.stamps >= r.price ? kPaperInk : kFaint); DrawSign(p, Mark::kA, 145, 69, 0); } else Say(p, g.T("later", "以后"), 91, yy + 9 + m * 12, kFaint); return; }
        std::snprintf(b, sizeof b, zh ? "%d 天" : v.days == 1 ? "%d day" : "%d days", v.days); Say(p, b, 91, yy + 9, kFaint); if (v.fare) Money(p, v.fare, 155, yy + 3, w.s.stamps >= static_cast<uint32_t>(v.fare) ? kPaperInk : kFaint); else Say(p, g.T("free", "免费"), 155, yy + 9, kFaint, Align::kRight);
        if (sure_) { const bool on = std::fmod(g.t, 0.5f) < 0.36f; p.Rect(88, 70, 69, 12, kBerryC); if (on) Say(p, g.T("Set sail", "启航"), 122, 79, kCardWhite, Align::kCenter); } else Tag(p, Mark::kA, g.T("Sail", "启航"), 145, 70, false, true, kPaperInk, 0);
    }
    Keys Play() override {
        Keys k; if (t_ < 0.5f) return k; const World& w = g.w; if (want_ < 0) { int open[kWaterMost], n = 0; for (int i = 0; i < kWaterCount; ++i) if ((i == 0 || i >= kPlaces) && i != w.s.base) { const World::Voyage v = w.To(i); int of = 1; if (v.ship && v.chart && static_cast<uint32_t>(v.fare) <= w.s.stamps && (i == 0 || w.Known(i, &of) * 10 < of * 8 || (g.Pick(3) == 0 && PieceIn(w.s, i, 5) >= 0))) open[n++] = i; } if (w.s.boat >= kShip && w.s.routes + 1 < kRoutes && w.s.stamps > kRouteCharts[w.s.routes + 1].price * 12 / 10) for (int i = kPlaces; i < kWaterCount; ++i) if (kWaters[i].route == w.s.routes + 1) { want_ = i; break; } if (want_ < 0 && w.Kinds() >= 300 && g.Pick(4)) { int m = 0, far[kWaterMost]; for (int level = 2; level > 0 && !m; --level) for (int i = 0; i < kWaterCount; ++i) if ((i == 0 || i >= kPlaces) && i != w.s.base && LabelOpen(w, i) == level) { const World::Voyage v = w.To(i); if (v.ship && v.chart && static_cast<uint32_t>(v.fare) * 3 <= w.s.stamps) far[m++] = i; } if (m) want_ = far[g.Pick(m)]; }      // late in the game: where the label of this season is still missing
        if (want_ < 0 && w.s.base && w.Wanted() >= 0 && g.Pick(3)) want_ = 0; if (want_ < 0) want_ = n ? open[g.Pick(n)] : w.s.base; }
        if (want_ == w.s.base) { k.b = true; want_ = -1; return k; } if (at_ != want_) { at_ = want_; t_ = 0.2f; return k; } if (tries_++ > 3) { tries_ = 0; want_ = -1; k.b = true; return k; } k.a = true; t_ = 0.31f; return k;
    }

private:
    // The desk and the ball stand on a sheet of their own: while the ball turns, its upper and its lower half are painted in turn, and while it stands still only what has changed.
    void Ball(Pen& p, const Earth& e) {
        if constexpr (kPocket) {      // the same, but what stays lies on the sheet behind the picture
            const auto same = [&](const Earth& a) { return a.lon == e.lon && a.lat == e.lat && a.sun == e.sun && a.tilt == e.tilt; }; constexpr int kMid = static_cast<int>(kCy + 0.5f);
            if (fresh_ || wiped_ != Wiped()) { wiped_ = Wiped(); fresh_ = false; had_[0] = had_[1] = e; Desk(p); DrawEarth(p, kCx, kCy, kR, e); KeepRows(p, 0, 86); return; }
            TakeRows(p, 0, 86); const bool up = !same(had_[0]), down = !same(had_[1]); if (!up && !down) return;
            const int half = up && down ? (half_ ^= 1) : down; DrawEarth(p, kCx, kCy, kR, e, half); had_[half] = e; KeepRows(p, half ? kMid : 0, half ? 86 : kMid); return;
        }
        Pen& s = Scratch(1); const auto same = [&](const Earth& a) { return a.lon == e.lon && a.lat == e.lat && a.sun == e.sun && a.tilt == e.tilt; }; if (fresh_) Desk(s), DrawEarth(s, kCx, kCy, kR, e), had_[0] = had_[1] = e, fresh_ = false;
        const bool up = !same(had_[0]), down = !same(had_[1]); if (up || down) { const int half = up && down ? (half_ ^= 1) : down; DrawEarth(s, kCx, kCy, kR, e, half); had_[half] = e; }
        std::memcpy(p.data, s.data, 160 * 86 * 4);
    }
    static void Desk(Pen& p) {
        p.Rect(0, 0, 160, 86, 0x3a2c32); for (int i = 0; i < 20; ++i) p.Rect(0, i * 5, 88, 1, 0x35282e); for (int r = 60; r > 36; r -= 8) for (int y = -r; y <= r; ++y) { const int yy = R(kCy) + y, wd = R(std::sqrt(static_cast<fl>(r * r - y * y))); if (yy < 0 || yy > 85) continue; for (int x = std::max(0, R(kCx) - wd); x <= std::min(88, R(kCx) + wd); ++x) if ((x + yy) & 1) p.data[yy * 160 + x] = Tint(p.data[yy * 160 + x] & 0xffffff, 0xd99a5c, 0.08f) | kInk; }
        // the stand, the earth, the lamps on it
        p.Rect(0, 80, 90, 6, 0x7a5644); p.Rect(0, 80, 90, 1, 0xa9795a); p.Rect(38, 81, 13, 2, 0x6b4c3a); Hoop(p, kCx, kCy, kR + 3, 0xb98238, -1.95f, 1.7f); Hoop(p, kCx, kCy, kR + 4, 0x8a5f2c, -1.9f, 1.65f);
    }
    Earth had_[2]; int half_ = 0; bool fresh_ = true; unsigned wiped_ = 0;
    static void Fine(Pen& p, const char* s, int x, int y) {      // figures and the four letters of the winds
        for (; *s; ++s) { const char q[2] = {*s, 0}; if (*s == ' ') x += 3; else if (*s >= 'A') { static constexpr const char* k[4] = {"NkkNkkNkNNNkkNkk", "", "", ""}; (void)k; static constexpr uint8_t n[5] = {9, 13, 11, 9, 9}, so[5] = {7, 8, 6, 1, 14}, ea[5] = {15, 8, 14, 8, 15}, we[5] = {17, 17, 21, 21, 10}; const uint8_t* f = *s == 'N' ? n : *s == 'S' ? so : *s == 'E' ? ea : we; const int w = *s == 'W' ? 5 : 4; for (int j = 0; j < 5; ++j) for (int i = 0; i < w; ++i) if (f[j] >> (w - 1 - i) & 1) p.Dot(x + i, y + j, kFaint); x += w + 1; } else x += Tiny(p, q, x, y, kFaint) + (*s == '.' ? 0 : 0); }
    }
    void Way(Pen& p, const Earth& e, const Water& to) {      // the great circle, in dashes that move
        const Water& a = kWaters[g.w.s.base]; constexpr fl d = kPiF / 180; const fl x0 = std::cos(a.lat * d) * std::cos(a.lon * d), y0 = std::cos(a.lat * d) * std::sin(a.lon * d), z0 = std::sin(a.lat * d), x1 = std::cos(to.lat * d) * std::cos(to.lon * d), y1 = std::cos(to.lat * d) * std::sin(to.lon * d), z1 = std::sin(to.lat * d);
        for (int i = 0; i <= 48; ++i) { if ((i + 48 - static_cast<int>(g.t * 9) % 48) % 3 == 0) continue; const fl q = i / 48.0f; fl x = Lerp(x0, x1, q), y = Lerp(y0, y1, q), z = Lerp(z0, z1, q); const fl n = std::sqrt(x * x + y * y + z * z) + 1e-4f; int u, v; if (OnEarth(e, std::asin(z / n) / d, std::atan2(y, x) / d, kCx, kCy, kR, &u, &v)) p.Dot(u, v, kSignal); }
    }
    bool There(int i) const { const int d = DeepOf(i); return i == 0 || (i >= kPlaces && (d < 0 || PiecesOf(g.w.s, psHole + d))); }      // the deep waters are on the globe only when one has a piece of their chart
    int Middle() const { int best = 0; fl d = 1e9f; for (int i = 0; i < kWaterCount; ++i) if (There(i)) { const fl k = Between(e_.lat, e_.lon, kWaters[i].lat, kWaters[i].lon); if (k < d) d = k, best = i; } return best; }
    void Turn(int way) { int best = at_; fl d = 1e9f; for (int i = 0; i < kWaterCount; ++i) if (There(i) && i != at_) { fl k = Around(kWaters[i].lon - kWaters[at_].lon) * way; if (k <= 0) k += 360; if (k < d) d = k, best = i; } at_ = best; }
    void Seek(int dx, int dy) {      // the nearest in this direction, as one sees it from the place where one is
        int best = -1; fl d = 1e9f; const Water& a = kWaters[at_]; for (int i = 0; i < kWaterCount; ++i) { if (!There(i) || i == at_) continue; const fl y = kWaters[i].lat - a.lat, x = Around(kWaters[i].lon - a.lon) * std::cos((a.lat + kWaters[i].lat) * 0.5f * kPiF / 180), along = x * dx + y * dy, side = std::fabs(dx ? y : x); if (along < 1.5f || side > along * 1.6f + 6) continue; const fl k = along + side * 1.4f; if (k < d) d = k, best = i; }
        if (best >= 0) at_ = best; else g.Sound("nope");
    }
    void Ask() {
        World& w = g.w; const World::Voyage v = w.To(at_); const int r = kWaters[at_].route; if (at_ == w.s.base) { g.Go(pgHarbour); return; }
        if (v.ship && !v.chart && r == w.s.routes + 1 && w.Pay(kRouteCharts[r].price)) { w.s.routes = static_cast<uint8_t>(r); g.Sound("built"); g.Feel(fNew); g.Toast(g.zh ? kRouteCharts[r].zh : kRouteCharts[r].en, g.zh ? kRouteCharts[r].say_zh : kRouteCharts[r].say_en); g.Dirty(); return; }
        if (!v.ship || !v.chart || w.s.stamps < static_cast<uint32_t>(v.fare)) { g.Sound("nope"); g.Feel(fPeck); no_ = 0.4f; return; } sure_ = true; g.Sound("tick", 1); g.Feel(fPeck);
    }
    void Go() { g.Sound("horn"); g.Feel(fPull); g.w.Sail(at_); g.Save(); if (kPocket) { g.Toast(WaterName(g.w.s.base, g.zh), WaterSay(g.w.s.base, g.zh)); g.Go(pgHarbour); return; } if (!g.w.s.base && g.Rnd() < 0.6f) g.Show(fiHomecome, 0, pgHarbour); else g.Show(fmVoyage, g.w.s.base, pgHarbour); }
    int at_ = 0, want_ = -1, tries_ = 0; fl t_ = 0, free_ = 0, no_ = 0; Earth e_; bool sure_ = false;
};
}  // namespace
Page* NewGlobe(App& a) { return new GlobePage(a); }
}  // namespace games::tide
