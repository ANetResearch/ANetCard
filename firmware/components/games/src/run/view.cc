#include "view.h"

namespace games::run_ {
namespace {

constexpr int kLamps[5] = {37, 57, 76, 95, 115}, LY = 79;      // above the lamps of the card
constexpr uint32_t kFriend = 0xc9c3c7, kWhite = 0xfbf9f6, kDark = 0x1c1b1f, kBerry = 0x8d3751;
num Over(num a, num b, num k) { return a + (b - a) * k; }

// The light of a year: where it stands when a hundred begins. In the next year every place has another light; the day between flies by.
constexpr num kDay[11] = {0.02, 0.13, 0.26, 0.46, 0.6, 0.875, 0.955, 1, 1.09, 0, 0.11};
num Hour(int k, bool end) { const int i = (k + k / 10 * 4) % 10; return end ? (i == 8 ? 1.15 : kDay[i + 1]) : i || k < 10 ? kDay[i] : 0.11; }
num DayAt(num beat, int from) {
    const int h = Floor(beat / 16), k = h + from; const num s = beat / 16 - h, now = Over(Hour(k, false), Hour(k, true), s), was = h ? Hour(k - 1, true) : now, e = std::min(1.0, s * 5);
    return was > 1.14 ? now : Over(was, now, std::abs(was - now) < 0.02 ? 1 : e * e * (3 - 2 * e));
}

constexpr const char* kWhale[12] = {
    "......aaaaaaaaaaaaa.....................",
    "...aaaaaaaaaaaaaaaaaaaa..............aa.",
    "..aaaaaaaaaaaaaaaaaaaaaaaaa.........aaa.",
    ".aaaaaaaaaaaaaaaaaaaaaaaaaaaaa....aaaa..",
    ".aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa...",
    "aaaaakaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa....",
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa...",
    "wwwwwaaaaaaaaaaaaaaaaaaaaaaaaaa...aaaa..",
    ".wawawwwwaaaaaaaaaaaaaaaaaa.........aaa.",
    ".wawawawawwwwaaaaaaaa.................a.",
    "..wawawawawww...........................",
    "....wwwwwww............................."};
constexpr Bar kPost[] = {{'n', 0, 26, 2, 44}, {'n', -1, 67, 4, 3}, {'n', -3, 21, 8, 1}, {'n', -1, 20, 4, 1}}, kMast[] = {{'n', -4, 24, 10, 1}, {'n', -6, 28, 14, 1}, {'n', -8, 32, 18, 1}};
constexpr Bar kPoles[] = {{'n', -27, 14, 2, 56}, {'n', -28, 67, 4, 3}, {'n', 26, 14, 2, 56}, {'n', 25, 67, 4, 3}};
constexpr Bar kBike[] = {{'U', 5, 0, 8, -8}, {'U', 6, 0, 9, -8}, {'U', 8, -6, 17, -6}, {'U', 8, -5, 13, 0}, {'U', 13, 0, 17, -7}, {'U', 13, 0, 20, 0}, {'U', 17, -6, 20, 0}, {'k', 15, -9, 6, 2}, {'k', 6, -10, 4, 1}, {'k', 5, -9, 1, 1}, {'k', 12, -1, 3, 3}};
constexpr Bar kBasket[] = {{'k', -3, -9, 9, 6}, {'c', -2, -8, 7, 4}, {'d', -1, -8, 1, 4}, {'d', 1, -8, 1, 4}, {'d', 3, -8, 1, 4}};

// For each kind: its drawing; what comes to sit on one's head who has run into it (all others send a bird), and what stays where it was
struct Find { Sprite art, head; What stays; };
constexpr Find kFinds[oFallen] = {
    {sParcel, sParcel, oNone}, {sTower, sPresent, oParcel}, {sCat, sAsleep, oNone}, {sNone, sKitten, oCat}, {sNone, sBird, oBike}, {sNone, sAsleep, oBike}, {sLog, sBird, oLog},      // parcel tower cat cats bike comes log
    {sHedgehog, sSmall, oNone}, {sNone, sSmall, oHedgehog}, {sBush, sBird, oBush}, {sCrate, sBird, oCrate}, {sBollard, sBird, oBollard}, {sNone, sBird, oBollards},                      // hedgehog hedgehogs bush crate bollard bollards
    {sChimney, sBird, oChimney}, {sNone, sBird, oChimneys}, {sSledge, sBird, oSledge}, {sFir, sCap, oFir}, {sNone, sCap, oFirs}, {sSnowman, sHat, oBald},                                // chimney chimneys sledge fir firs snowman
    {sNone, sCap, oNone}, {sNone, sPlane, oNone}, {sNone, sPlane, oNone}, {sNone, sBoat, oPuddle}, {sBald, sBird, oBald}};                                                               // snowball high low puddle bald

}  // namespace

void View::Dust(int n, num x, num h, num k) {
    while (n--) { const num a = r_(), b = r_(), c = r_(), d = r_(), e = r_(); Spark(x + (a - 0.5) * 8, GY - 1 - h, (b - 0.7) * 38 * k, -c * 18 * k, 24, 0.2 + d * 0.2, e < 0.5 ? 2 : 1, 0); }
}
void View::Drops(int n, num x, num h) {
    for (int i = 0; i < n; ++i) { const num a = -kPi * (0.12 + 0.76 * (i + r_() * 0.6) / n), b = r_(), c = r_(), d = r_(); Spark(x, GY - 1 - h, std::cos(a) * (28 + b * 26), std::sin(a) * (60 + c * 45), 260, 0.7, d < 0.4 ? 2 : 1, 1); }
}
void View::Sparks(num x, num y, int n, num k, int c, num life, num g) {
    for (int i = 0; i < n; ++i) { const num a = i * 2 * kPi / n + 0.4, u = std::cos(a), v = std::sin(a); Spark(x + u * 7, y + v * 7, u * k, v * k, g, life, c > 2 ? 2 : 1, c); }
}
void View::Hit(const Item& q) {
    const num x = w.x, h = w.b.h;
    shake_ = 0.2; sat_ = q.kind == oPuddle ? std::max(0.0, std::min(12.0, q.x + q.w / 2.0 - x - 2)) : -5;
    if (q.kind == oPuddle) Drops(16, x, h);
    else if (q.kind != oFallen) { Dust(6, x + 5, h + 6, 1.4); Sparks(x + 9, GY - h - 10, 5, 46, 0); }
    else {
        auto& F = w.c.floors; int i = 0; while (i + 2 < F.size() && F[i + 1].x0 < x - 9) ++i;
        hole_ = (F[i].x1 + F[i + 1].x0) / 2; if (F[i].place == pHarbour) Drops(18, x, -4);
    }
}

void View::Update(num dt, const Events& out) {
    const num x = w.x, h = w.b.h;
    land_ += dt; joy_ += dt; pop += dt; paper_ += dt;
    for (const Event& e : out) switch (e.type) {
        case eJump: Dust(3, x - 3, h, 0.9); break;
        case eLand: fell_ = e.v; if (e.v > 60) { land_ = 0; Dust(std::min(6, Cut(1 + e.v / 45)), x, h); } break;
        case eNear: Sparks(x, GY - h, 4, 26); break;
        case eTake: {
            const Gift& q = *e.gift; const num y = GY - q.h; joy_ = 0;
            Taken* f = fly_; for (Taken& o : fly_) if (o.t > 1) { f = &o; break; }
            *f = {0, q.x - x + SX, y, q.kind, (w.lamps + 4) % 5}; Sparks(q.x, y); break;
        }
        case eHundred: pop = 0; if (e.n % 10 == 0) paper_ = 0; break;
        case eRecord: joy_ = 0; Sparks(x + 6, GY - 24, 14, 50, 3, 0.7, 60); break;
        case eFriend: friend_x_ = -14; joy_ = 0; break;
        case eOff: away_ = 0.01; break;
        case eSaved: gone_ = true; gone_x_ = x; gone_h_ = e.v; friend_x_ = -30; shake_ = 0.12; break;
        case eHit: Hit(*e.hit); break;
        default:;
    }
    for (Bit& b : bits_) if (b.t < b.life) { b.t += dt; b.vy += b.g * dt; b.x += b.vx * dt; b.y += b.vy * dt; if (b.c == 1 && b.y > GY + 6) b.t = 9; }
    for (Taken& f : fly_) f.t += dt;
    if (away_) away_ += dt;
    if ((blink_ -= dt) < -0.12) blink_ = 1.4 + r_() * 3;
    shake_ = std::max(0.0, shake_ - dt);
    if (w.with_friend) friend_x_ += (SX - 17 - friend_x_) * std::min(1.0, dt * 5);
    // the friend who shows the way: ahead, off and away after the first hundred; or, when it is over before, back again
    if (w.c.guide && lead_ < 140) lead_ += w.over ? w.mode_t < 0.7 ? 0 : std::max(-70 * dt, sat_ + 29 - lead_) : w.beat() < 13.5 ? (40 - lead_) * dt * 2 : (lead_ - 30) * dt * 1.6;
    if (w.n % 14 == 0 && w.b.ground && w.speed() > 2.2 && !w.over) Dust(1, x - 5, h, 0.7);
}

Pen& View::Draw() {
    Course& c = w.c; day_ = DayAt(w.beat(), c.from);
    L.Make(day_); t = w.beat() + (w.over ? w.mode_t * 2 : 0); cam = Floor(w.x) - SX + (shake_ > 0 ? (Floor(shake_ * 60) >> 1) % 2 * 2 - 1 : 0);
    // the places in view, from left to right
    np_ = 0;
    for (int i = 0; i < c.floors.size() && np_ < 8; ++i) if (const Stretch& f = c.floors[i]; !np_ || places_[np_ - 1].place != f.place) places_[np_++] = {f.place, X(f.x0)};
    Sky(); Lights(day_);
    if (L.dark > 0.5 && pop < 0.5) for (int i = 0; i < 9; ++i) p.Dot(150 - pop * 150 + i, 8 + pop * 34 - (i >> 1), i ? L.star2 : L.star);      // a shooting star for every hundred
    Far(places_, np_); Behind(places_, np_);
    Ground();
    for (int i = 0; i < c.posts.size(); ++i) if (const num x = c.posts[i]; Seen(X(x))) { Post(X(x), Under(x)); Birds(x); }
    for (int i = 0; i < c.arches.size(); ++i) if (const Arch& a = c.arches[i]; Seen(X(a.x)) && c.place(a.k) != pFlight) Gate(X(a.x), a);
    if (w.best_at) Flag(X(w.best_x));
    Shadow(w.x, w.b.h);
    for (int i = 0; i < c.items.size(); ++i) { const Item& q = c.items[i]; const int x = X(Course::Left(q, w.n)); if (Seen(x)) Thing(q, x); }
    for (int i = 0; i < c.gifts.size(); ++i) {
        const Gift& q = c.gifts[i]; const int x = X(q.x); if (q.taken || !Seen(x)) continue;
        const int y = GY - Round(q.h) + Round(std::sin(t * kPi + q.id) * 1.1);
        games::Thing(p, q.kind, x, y); if (Mod(t + Own(q.id) * 4, 4) < 0.25) p.Dot(x - 4 + Floor(Mod(t * 4, 1) * 8), y - 4, 0xffffff);
    }
    Flight(); Friends(); Figure();
    for (const Bit& b : bits_) if (b.t < b.life) p.Rect(X(b.x), Round(b.y), b.s, b.s, L.bits[b.c]);
    Weather(); Board();
    return p;
}
// what one stands on at x
const Stretch& View::Under(num x) { auto& F = w.c.floors; int i = F.size() - 1; while (i && F[i].x0 > x) --i; return F[i]; }

// ---- the ground ------------------------------------------------------------------------------------------------------------------------
void View::Ground() {
    auto& F = w.c.floors;
    p.Rect(0, GY, VW, 16, L.near2);
    for (int i = 0; i < F.size(); ++i) {
        const Stretch& f = F[i]; const Place q = f.place; const int a = X(f.x0), b = std::min(999, X(f.x1)), x0 = std::max(0, a), x1 = std::min(VW, b), k = x1 - x0, y = GY - f.h;
        const bool snow = q == pSnow; const uint32_t top = snow ? L.snow : L.edge;
        if (i + 1 < F.size() && b < VW && q != pFlight) if (const int to = X(F[i + 1].x0); to > 0) Gap(b, to, q == pHarbour, f.wide);
        if (k <= 0) continue;
        p.Rect(x0, y, k, 16, snow ? L.snow2 : L.ground); p.Rect(x0, y, k, 1, top); p.Rect(x0, y + 1, k, 1, snow ? top : Mix(top, L.ground, 0.55));
        if (q == pHarbour) { p.Rect(a, y, 5, 2, L.edge); p.Rect(a, y + 2, 2, 14, L.ground3); p.Rect(b - 5, y, 5, 2, L.edge); p.Rect(b - 2, y + 2, 2, 14, L.ground3); }
        if (q == pRoofs) { p.Rect(x0, y + 1, k, 4, L.tile); p.Rect(x0, y + 5, k, 1, L.near); p.Rect(x0, y + 6, k, 30, L.wall); }
        for (int x = x0; x < x1; ++x) {
            const int u = x + cam;
            switch (q) {
                case pStreet: {
                    const int j = u % 8, l = (u + 4) % 8; if (j > 1 && j < 6) p.Dot(x, y + 3, L.ground3); if (l > 1 && l < 6) p.Dot(x, y + 6, L.ground3);
                    if (u % 30 == 0) p.Rect(x, y + 9, 1, 7, L.ground2);
                    p.Dot(x, y + 9, L.ground2); break;
                }
                case pPark: { const num r = Own(u); if (r < 0.1) p.Dot(x, y - 1, L.b); else if (r < 0.2) p.Rect(x, y + 3 + Floor(Own(u + 9) * 3), 2, 1, L.bloom); else if (r < 0.3) p.Dot(x, y + 8 + Floor(Own(u + 5) * 7), L.ground3); break; }
                case pSnow:
                    p.Rect(x, y - (Own(u >> 2) < 0.4 ? 1 : 0), 1, Depth(u), top);
                    if (Own(u) < 0.05) p.Rect(x, y + 10 + Floor(Own(u + 3) * 5), 3, 1, top);
                    break;
                case pHarbour:
                    if (u % 19 == 0) p.Rect(x, y + 2, 1, 6, L.ground2);
                    if ((u + 9) % 19 == 0) p.Rect(x, y + 9, 1, 7, L.ground2);
                    p.Dot(x, y + 8, L.ground2); if ((u * 5) % 23 < 2) p.Dot(x, y + 4, L.ground3);
                    break;
                // tiles, the gutter, and the wall below with the windows of those who are still awake
                case pRoofs: {
                    const int j = u % 21; if (u % 5 == 0) p.Rect(x, y + 1, 1, 3, L.tile2); if (u % 5 < 3) p.Dot(x, y + 4, L.tile2);
                    if (j < 6 && j != 3 && u - j > f.x0 + 8 && u - j < f.x1 - 14) p.Rect(x, y + 9, 1, 7, Own(u - j) < 0.5 ? L.pane : L.near);
                    break;
                }
                default:;
            }
        }
    }
}
// how deep the snow is; it stays the same while the picture moves over it
int View::Depth(int u) { Drift& o = drifts_[u & 255]; if (o.u != u) o = {u, 7 + Round(1.6 * std::sin(u * 0.11) + std::sin(u * 0.043))}; return o.depth; }
// between two roofs, between two quays; in a wide one something swims or hangs, so that one sees at its beginning that it is wide
void View::Gap(int a, int b, bool water, bool wide) {
    const int s = Floor(t * 2);
    if (water) p.Rect(a, GY + 4, b - a, 16, L.sea); else { p.Rect(a, GY, b - a, 16, L.h); p.Rect(a, GY + 8, b - a, 8, Mix(L.h, L.low, 0.5)); }
    for (int x = std::max(0, a); x < std::min(VW, b); ++x) {
        const int u = x + cam, i = x - a, k = i >> 3;
        if (water) { if (std::sin(u * 0.55 + t * kPi) > 0.3) p.Dot(x, GY + 4, L.low); if ((u + s) % 11 < 4) p.Dot(x, GY + 8, L.h); if ((u + 5 - s) % 13 < 4) p.Dot(x, GY + 12, L.f); continue; }
        if (u % 9 < 2) p.Dot(x, GY + 11, L.l);
        if (wide) { const int y = GY + 1 + Round(4 * std::sin(num(i) / (b - a) * kPi)); p.Dot(x, y, L.b); if (i & 7 && k * 8 < b - a - 8) p.Rect(x + Swing(t + k), y + 1, 1, 4 + k % 3 * 2, k & 1 ? L.r : L.c); }
    }
    if (wide && water) Put(sBoat, a + 7, GY + 6 + Swing(t));
}
// Round(3 + 4 |sin a| + 3 |sin b|), 480 times a picture: in float, and exactly only where that is too near a half to tell
static int Crest(num a, num b) {
    auto sine = [](num v) { v *= 0.5 / kPi; return std::abs(std::sin(static_cast<float>(v - std::floor(v)) * static_cast<float>(2 * kPi))); };
    const float f = 3.5f + 4 * sine(a) + 3 * sine(b), n = std::floor(f);
    return f - n > 1e-3f && f - n < 0.999f ? static_cast<int>(n) : Round(3 + 4 * std::abs(std::sin(a)) + 3 * std::abs(std::sin(b)));
}
// the clouds under the paper plane, a whale in them, and the plane: it waits at the end of the roof, and flies on alone
void View::Flight() {
    if (!w.c.flights.size()) return;
    const auto& f = w.c.flights[0]; const int y = GY - Round(w.b.h), a = X(f.x0), b = X(f.x1); const num s = away_, k = (w.n - f.n0) / (f.n1 - f.n0) * 2 - 0.5;
    if (k > 0 && k < 1) for (int i = 0; i < 40; ++i) {
        const int up = Round(26 * std::sin(std::min(1.0, std::max(0.0, k * 1.6 - i / 66.0)) * kPi)); const num x = 170 - k * 210 + i;
        for (int j = 0; j < 12; ++j) if (const char c = kWhale[j][i]; c != '.') p.Dot(x, GY + 4 + j - up, c == 'a' ? L.whale : c == 'k' ? L.d : L.shine);
    }
    for (int x = std::max(0, a); x < std::min(VW, b + 28); ++x) for (int i = 0; i < 3; ++i) {
        const num u = x + cam * (1 + i * 0.35), e = std::max(0, x - b), h = GY + i * 7.5 + e * e / 18 - Crest(u * 0.06 + i * 2, u * 0.137 + i);
        p.Rect(x, h, 1, 30, L.cloud[i]); if (!i) p.Dot(x, h, L.shine);
    }
    if (w.mode == Race::kFlight) p.Draw(kArt[sWing], SX - 19, y - 4, L.ink); else if (w.n < f.n0) p.Draw(kArt[sWing], a - 23, GY - 4, L.ink); else if (s < 3) p.Draw(kArt[sWing], SX - 19 + s * s * 60, y - 4 - s * 40, L.ink);
}
// a post at every bar: the beat of the way; on the roofs it is an aerial
void View::Post(int x, const Stretch& f) {
    if (f.place == pFlight) return;
    if (f.place == pRoofs) { Stamp(kMast, x); p.Rect(x, 20, 2, GY - 20 - f.h, L.n); return; }
    Stamp(kPost, x); p.Rect(x - 2, 22, 6, 4, L.warm > 0.25 ? L.l : L.b); if (f.place == pSnow) p.Rect(x - 3, 21, 8, 1, L.snow);
}
// small birds beside every second post; they fly up when somebody comes running
void View::Birds(num px) {
    const int x = Floor(px); if (!(Own(x) > 0.4)) return;
    for (int i = 0; i < 4; ++i) {
        const num r = Own(x + i); const int b = Floor(px + 9 + i * 7 + r * 4); const Stretch& f = Under(b); if (f.place == pFlight || f.x1 < b + 4) continue;
        const int d = SX + 34 + i * 3 - b + cam; const num s = d > 0 ? d + (w.over ? w.mode_t * 90 : 0) : 0;
        const int u = X(b) + Round(s * 1.4), y = GY - f.h - 2 - Round(s * (0.6 + r * 0.4)), k = Floor(s / 5) & 1 ? 1 : -1;
        if (d > 0) { p.Rect(u, y, 2, 1, L.n); p.Dot(u - 1, y + k, L.n); p.Dot(u + 2, y + k, L.n); } else { p.Rect(u, y, 3, 2, L.n); p.Dot(u + 3, y - (Cut(t * 2 + r * 8) % 4 ? 1 : -1), L.n); }
    }
}
// every hundred: a string of lamps, which go on as the smiley passes
void View::Gate(int x, const Arch& a) {
    const num k = w.beat() - a.k * 16 - 16; const int n = a.n > 999 ? 23 : 18, l = x - (n >> 1), y = 22 + (pop < 0.5 && std::abs(k) < 1.2 ? Round(std::sin(pop * 25)) : 0);
    Stamp(kPoles, x);
    for (int u = 0; u < 53; ++u) {
        const int s = Round(17 + u * (52 - u) / 113.0), q = x - 26 + u; p.Dot(q, s, L.n);
        if (u % 7 == 3 && std::abs(u - 26) > 9) { const bool on = k > u / 52.0 - 0.5; if (on) { p.Rect(q - 2, s + 1, 5, 2, L.glow); p.Rect(q - 1, s, 3, 4, L.glow); } p.Rect(q, s + 1, 1, 2, on ? 0xffefcf : L.b); }
    }
    p.Rect(l, y, n, 10, kBerry); p.Rect(l + 1, y + 1, n - 2, 8, kWhite); Number(p, a.n, l + 2, y + 2, kDark, kWhite);
}
// where the best round of this visit ended
void View::Flag(int x) {
    if (!Seen(x)) return;
    p.Rect(x, GY - 27, 1, 27, kDark); for (int i = 0; i < 9; ++i) p.Rect(x + 1 + i, GY - 26 + Round(std::sin(t * kPi + i * 0.7) * 0.8 + i * 0.15), 1, 6 - (i >> 1 & 1), i < 8 ? kBerry : kDark);
    p.Dot(x, GY - 28, kWhite);
}
// where one will come down
void View::Shadow(num x, num h) { const Stretch& f = Under(x); const num s = h - f.h; const int r = std::max(3, Cut(8 - s / 8)); if (s > 2 && x < f.x1 && f.place != pFlight) p.Rect(X(x) - r, GY - f.h, 2 * r + 1, 1, L.ground3); }

// ---- what is in the way --------------------------------------------------------------------------------------------------------------------
void View::Thing(const Item& q, int x) {
    What k = &q == w.cause && w.mode_t > 0.07 ? kFinds[q.kind].stays : q.kind;
    const int y = GY - q.base, n = q.w; const bool two = Floor(t * 2) & 1;
    switch (k) {      // two or three of a kind: who else, and where
        case oCats: Put(sKitten, x + 15, y); k = oCat; break;
        case oHedgehogs: Put(sSmall, x + 13, y); Put(sSmall, x + 20, y); k = oHedgehog; break;
        case oBollards: Put(sBollard, x + 15, y); for (int i = 0; i < 7; ++i) p.Dot(x + 8 + i, y - 7 + Round(3 * std::sin(i / 6.0 * kPi)), kDark); k = oBollard; break;
        case oChimneys: Put(sChimney, x + 10, y); k = oChimney; break;
        case oFirs: Put(sFir, x + 13, y); k = oFir; break;
        default:;
    }
    switch (k) {
        case oPuddle: {
            // water: a dark rim, a cool face, and a light that runs over it
            const int g = Round((std::sin(t * kPi / 2 + q.id) + 1) * (n - 11) / 2);
            p.Rect(x + 1, y - 1, n - 2, 1, L.water2); p.Rect(x - 1, y, n + 2, 4, kDark); p.Rect(x, y, n, 3, L.water); p.Rect(x + 2, y + 3, n - 4, 1, L.water); p.Rect(x + 2, y + 4, n - 4, 1, kDark);
            p.Rect(x + 3 + g, y + 2, 5, 1, L.water2); p.Rect(x + 2 + (g + (n >> 1)) % (n - 6), y + 1, 3, 1, L.water2); if (q.wide) Put(sBoat, x + 5, y + 1 + Swing(t + q.id));
            break;
        }
        case oSnowball: p.Disc(x + 5, y - 6, 5.4, kDark); p.Disc(x + 5, y - 6, 4.4, L.ink['W']); for (int i = 0; i < 3; ++i) { const num a = i * 2.1 - t * 3; p.Dot(x + 5 + Round(std::cos(a) * 2.6), y - 6 + Round(std::sin(a) * 2.6), L.ink['g']); } break;
        case oBike: case oComes: Bike(x, y - 6, k == oComes); break;
        case oHigh: case oLow: Put(w.c.place(Floor(w.c.Beat(Round(q.n)) / 16)) == pHarbour ? two ? sGull : sGull2 : sPlane, x, y - kWays[k].hit[2] + 2 - Round(std::sin(t * kPi) * 0.9)); break;
        case oCat: Put(Floor(t + q.id) & 1 ? sCat2 : sCat, x, y); break;
        case oHedgehog: Put(two ? sHedgehog2 : sHedgehog, x, y); break;
        case oNone: break;
        default: Put(kFinds[k].art, x, y); if (k == oChimney) Smoke(x + 4, y - 18, t * 0.5, 10, 14, L.g2);
    }
}
void View::Bike(int x, int y, bool comes) {
    for (int u = 5; u < 21; u += 15) {
        p.Ring(x + u, y, 5, kDark);
        for (int i = 0; i < 2; ++i) { const num s = i * 1.57 - (comes ? t * 4 : 0.6); const int c = Round(std::cos(s) * 4), d = Round(std::sin(s) * 4); p.Line(x + u - c, y - d, x + u + c, y + d, L.ink['s']); }
        p.Dot(x + u, y, kDark);
    }
    Stamp(kBike, 11, x, y, L.ink); if (comes) { Put(sCat, x - 5, y - 8); Stamp(kBasket, 5, x, y, L.ink); }
}

// ---- the smiley and its friend ---------------------------------------------------------------------------------------------------------------
Face View::Who(uint32_t line) const { Face o; o.eyes = blink_ < 0 ? Eyes::kShut : Eyes::kOpen; o.mouth = joy_ < 0.5 ? Mouth::kOpen : Mouth::kSmile; o.tail = -1; o.line = line; return o; }
void View::Runs(num x, num h, bool air, num fast, num beat, Face& o, num land) {
    if (air) { o.pose = fast > 25 ? Pose::kJump : Pose::kFall; o.squash = fast > 100 ? -1 : 0; o.look[1] = fast > 25 ? -1 : 1; if (fast < -200) o.mouth = Mouth::kO; }
    else if (land < 0.09) o.squash = land < 0.04 ? 3 : 1;
    else { o.frame = Floor(beat * 16) & 7; o.lean = 1; }
    o.look[0] = 1; Show(x, h, o);
}
void View::Sits(num x, num h, num beat, Face& o) { o.pose = Pose::kSit; o.leg = Floor(beat * 2) & 1 ? 1 : -1; o.lean = 1; o.mouth = Mouth::kOpen; Show(x, h, o); }
// flat on the ground, the legs before it
void View::Rests(num x, int y, Face& o) { if (!o.squash) o.squash = 3; Smiley(p, x, y, o); for (int i = 0; i < 2; ++i) p.Rect(x + o.face * (i ? 13 : 11) - (i ? 1 : 3), y - 2 - i * 2, i ? 2 : 6, 2, o.line); }
void View::Waves(num x, num h, num beat, Face& o) { o.front = true; o.pose = Pose::kWave; o.leg = Floor(beat * 4) & 1 ? 3 : 0; o.mouth = Mouth::kOpen; Show(x, h, o); }
void View::Figure() {
    const Body& b = w.b; Face o = Who(w.safe > 0 && (w.n >> 2) & 1 ? 0xffb9a8 : kRed);
    if (w.over) Ends(o); else if (w.mode == Race::kFlight) Sits(SX + 3, b.h, t, o); else if (w.speed() < 0.2 && b.ground) Show(SX, b.h, o); else Runs(SX, b.h, !b.ground, b.v, t, o, fell_ > 60 ? land_ : 9);
}
void View::Friends() {
    Course& c = w.c; Face o = Who(kFriend);
    // the one who has taken one's place sits there and waves
    if (gone_ && X(gone_x_) > -14) { Face g = o; Waves(X(gone_x_), gone_h_, t, g); }
    // the one who runs along goes the same way, a little later
    if (w.with_friend && !w.over) {
        const int x = Round(friend_x_), late = std::max(1, std::min(60, Round((SX - x) / std::max(0.5, w.speed())))); const num h = w.trail[(w.n - late) & 63], up = (h - w.trail[(w.n - late - 1) & 63]) * 60;
        Face g = o; if (w.mode == Race::kFlight) Sits(SX - 14, w.b.h - 1, t + 0.5, g); else Runs(x, h, w.n > late && std::abs(up) > 12, up, t + 0.2, g);
    }
    // the very first time a friend runs ahead and shows how it is done
    if (c.guide && lead_ < 130) {
        const Heights& a = c.Arc(30, 9); const num s = w.x + lead_, x = SX + lead_; int q = c.cues.size(); while (q > 0 && c.cues[q - 1] > s) --q;
        const int i = q ? Round((s - c.cues[q - 1]) / 1.5) : 99; const num y = i < a.n - 4 ? std::max(0.0, a.h[i]) : 0;
        if (w.over && w.mode_t > 0.7) { o.face = -1; if (lead_ > sat_ + 29) Runs(x, 0, false, 0, w.mode_t * 2.4, o); else Rests(x, GY, o); }
        else if (w.beat() < 0.4) Waves(x, 0, t * 3, o); else Runs(x, y, y > 0, y > 0 && a.h[i + 1] > y ? 60 : -60, t + 0.1, o);
    }
}

// ---- the end: never cruel. It sits where it has come to, what it has run into sits on its head, and it falls asleep ----------------------------------
void View::Ends(Face& o) {
    const num m = w.mode_t; const Item& hit = *w.cause; const bool sleep = m > 2.2; const int base = hit.base;
    o.tail = 0; o.eyes = sleep || blink_ < 0 ? Eyes::kShut : m < 0.35 ? Eyes::kTight : Eyes::kOpen; o.mouth = m < 0.35 ? Mouth::kO : m < 1.5 ? Mouth::kOpen : Mouth::kSmile;
    int x = SX, y = GY - base;
    if (m < 0.07) { o.pose = Pose::kFall; Show(x, w.b.h, o); return; }
    if (hit.kind == oFallen) {
        x = Round(Over(SX, hole_ - cam, std::min(1.0, m * 4)));
        if (Under(hole_).place == pHarbour) {
            // it comes up again with a lifebelt
            const int s = GY + 5 + Swing(t); y = s + 5 + Round(std::max(0.0, 0.45 - m) * 60);
            Smiley(p, x, y, o); p.Rect(x - 12, s - 3, 25, 5, kDark); p.Rect(x - 11, s - 2, 23, 3, kWhite); for (int u = -10; u < 7; u += 8) p.Rect(x + u, s - 2, 4, 3, kBerry);
            p.Rect(x - 13, s + 1, 27, 20, L.sea); p.Rect(x - 13, s + 1, 27, 1, L.water2);
        } else {
            // an umbrella opens, and it hangs there and sways
            const num r = 4 + 9 * std::min(1.0, m * 5); y = GY + 3 - Round(std::min(1.0, m * 2) * 4) + Swing(t); x += Swing(t / 2 + 1, 2.4); o.pose = Pose::kFall; Smiley(p, x, y, o); p.Rect(x, y - 24, 1, 5, kWhite); p.Rect(x, y - 33, 1, 2, kDark);
            for (int j = 0; j < 7; ++j) { const num f = (6 - j) / 7.0; const int q = Round(r * std::sqrt(1 - f * f)), s = y - 31 + j; p.Rect(x - q - 1, s, 2 * q + 3, 1, kDark); p.Rect(x - q, s, 2 * q + 1, 1, kBerry); if (q > 3) p.Rect(x - Round(q * 0.35), s, Round(q * 0.7) + 1, 1, 0xb4576f); }
        }
        y -= 4;
    } else {
        // it slides on into the middle of the puddle, or is thrown back a little; then the thing comes down on its head
        const bool wet = hit.kind == oPuddle; const Sprite a = kFinds[hit.kind].head; const bool late = wet || a == sBird; const num m0 = late ? 1 : 0.07, e = std::min(1.0, (m - m0) / (late ? 0.8 : 0.5)), f = m / 0.3;
        const int hop = m < 0.3 ? Round(std::max(std::sin(f * kPi) * (wet ? 3 : 5), (w.b.h - base) * (1 - f * f))) : 0;
        x += Round(sat_ * std::min(1.0, m * (wet ? 3 : 8)));
        o.squash = hop ? 0 : e == 1 && m < m0 + (late ? 0.9 : 0.6) ? 4 : sleep ? 2 + (Floor(t / 2) & 1) : 3; if (e == 1 && !sleep) o.look[1] = -1;
        if (hop) Smiley(p, x, y - hop, o); else Rests(x, y, o);
        if (wet) { p.Rect(x - 12, y, 25, 2, L.water); p.Rect(x - 11 + (Floor(t) & 1), y, 7, 1, L.water2); p.Rect(x + 5, y + 1, 8, 1, L.water2); }
        if (e > 0) { const num top = y - 19 + o.squash - hop; Put(a, Round(Over(x + (late ? 60 : 9), x - (kArt[a].w >> 1), e) + (wet ? std::sin(e * 9) * 8 * (1 - e) : 0)), Round(Over(top - (late ? 40 : -14), top + 1, e) - std::sin(e * kPi) * (late ? 0 : 24))); }
    }
    for (int i = 0; i < 2 && sleep; ++i) {
        const num s = Mod(t * 0.25 + i / 2.0, 1); const int u = w.c.guide && lead_ < 130 ? x - 16 - Round(s * 8) : x + 12 + Round(s * 8), z = y - 11 - Round(s * 15);
        if (s < 0.9) { p.Rect(u - 1, z - 1, 6, 6, kWhite); p.Rect(u, z, 4, 1, kDark); p.Dot(u + 2, z + 1, kDark); p.Dot(u + 1, z + 2, kDark); p.Rect(u, z + 3, 4, 1, kDark); }
    }
}

// ---- petals in the park, flakes over the snow, a shower when the day is grey, and paper for a thousand ------------------------------------------------------------------
static int Wrap(num x) { return Floor(Mod(Mod(x, 172) + 172, 172)) - 6; }
void View::Weather() {
    const num wet = std::min(1.0, 5 - std::abs(day_ - 0.685) * 80), s = paper_;
    if (s < 4) for (int i = 0; i < 60; ++i) { const int y = Floor(s * (50 + Own(i + 9) * 30) - Own(i) * 80), k = Floor(s * 9 + i) & 1; if (y < GY) p.Rect(Wrap(Own(i + 13) * 220 + std::sin(s * 3 + i) * 6 - cam * 0.2), y, 3 - k, 1 + k, i & 1 ? kBerry : i & 2 ? kWhite : 0xf6c98a); }
    for (int i = 0; i < 44 * wet; ++i) {
        const int y = Floor(Mod(Own(i + 7) * 90 + t * (80 + Own(i) * 30), 90)) - 10, x = Wrap(Own(i + 13) * 220 - y * 0.5 - cam * 1.1);
        if (y < GY - 5) p.Line(x, y, x - 2, y + 4, i & 1 ? L.star : L.shine); else if (y < GY + 3) { p.Dot(x - 2, GY - 2, L.shine); p.Dot(x + 1, GY - 1, L.shine); }
    }
    for (int j = 0; j < np_; ++j) {
        const Part& q = places_[j]; const bool snow = q.place == pSnow; const int end = j + 1 < np_ ? places_[j + 1].s : VW;
        if (q.s >= VW || end <= -6) continue;
        for (int i = 0; i < (snow ? 22 : q.place == pPark ? 9 : 0); ++i) {
            const num k = 0.9 + Own(i) * 0.6; const int x = Wrap(Own(i + 7) * 400 - cam * k - t * 5 + std::sin(t * 1.3 + i) * 3), y = Floor(Mod(Own(i + 20) * 90 + t * (snow ? 9 : 5) * k, 74));
            if (x > q.s && x < end) p.Rect(x, y, snow && i % 3 ? 1 : 2, 1, snow ? L.white : i & 1 ? L.bloom2 : L.bloom);
        }
    }
}
// ---- what one has: the points at the upper right, the lamps at the lower edge; after the end the shelf has the place for itself -----------------------
void View::Board() {
    const num q = pop, late = std::min(9.0, w.mode_t); const int n = w.with_friend ? 5 : w.lamps, s = w.score(), y = LY + (w.over ? Round(late * late * 90) : 0);
    for (int i = 0; i < 5; ++i) {
        const int x = kLamps[i]; const bool on = (i < n) != (q < 0.7 && std::abs(q / 0.12 - i) < 1);
        p.Rect(x - 2, y - 1, 5, 5, kDark); p.Rect(x - 1, y, 3, 3, on ? 0xffe9c4 : 0x5a5158); if (on) p.Dot(x - 1, y, 0xffffff);
    }
    for (const Taken& f : fly_) if (f.t < 0.36) { const num k = f.t / 0.36, e = k * k * (3 - 2 * k); games::Thing(p, f.kind, Round(Over(f.x, kLamps[f.to], e)), Round(Over(f.y, LY, e) - std::sin(k * kPi) * 9)); }
    if (!w.over && w.n) Number(p, s, VW - 6 - (s > 999 ? 4 : s > 99 ? 3 : s > 9 ? 2 : 1) * 5, 7 - (q < 0.1 ? 1 : 0), w.record || (q < 1.1 && Floor(q * 7) % 2 == 0) ? kBerry : kDark, kWhite);
}

}  // namespace games::run_
