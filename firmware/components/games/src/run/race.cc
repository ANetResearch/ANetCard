#include "race.h"

namespace games::run_ {
namespace {

constexpr int kFoot = 3, kTall = 18;           // narrower than the picture: a graze is not a hit
constexpr int kGrace = 6, kEarly = 8;          // steps: a jump counts just after the edge, and just before the landing
constexpr int kTake = 13;

// the highest thing one can stand on at x between two heights; -99: nothing
num Under(Course& c, const Body& b, num x, int n, num from, num to) {
    num best = -99;
    for (int i = b.f0; i < c.floors.size(); ++i) {
        const Stretch& f = c.floors[i]; if (!(f.x0 - kFoot <= x)) break;
        if (x <= f.x1 + kFoot && f.h <= from && f.h >= to && f.h > best) best = f.h;
    }
    for (int i = b.i0; i < c.items.size(); ++i) {
        const Item& q = c.items[i]; if (!(q.n < n + 40)) break;
        const Way& w = q.way(); if (!w.top) continue;
        const int t = q.base + w.top; if (t > from || t < to || t <= best) continue;
        const num l = Course::Left(q, n); if (x >= l + w.hit[0] - kFoot && x <= l + w.hit[1] + kFoot) best = t;
    }
    return best;
}

}  // namespace

const Item kFallen{0, 0, 0, 0, -1, oFallen, false, false, false};

void Seek(Course& c, Body& b, int n) {
    while (b.i0 < c.items.size() && c.items[b.i0].n < n - 40) ++b.i0;
    const num x = c.X(n) - 20;
    while (c.floors[b.f0].x1 < x) ++b.f0;
}

const Item* Move(Course& c, Body& b, int n, bool a, bool down, bool safe) {
    const num x = c.X(n), u = c.Clock(n); const bool press = a && !b.was;
    b.was = a; b.jumped = false; b.landed = 0;
    Seek(c, b, n);
    auto stand = [&](num h) { b.h = h; b.v = 0; b.ground = true; b.up = false; b.grace = kGrace; };
    b.early = press ? kEarly : b.early > 0 ? b.early - 1 : 0;
    if (b.early && b.grace > 0) { b.v = Jump::V; b.ground = false; b.up = true; b.held = 0; b.early = b.grace = 0; b.jumped = true; }
    if (b.ground) {
        const num t = Under(c, b, x, n, b.h + kEdge, b.h - kEdge);
        if (t > -99) { b.h = t; b.grace = kGrace; } else if (safe) b.grace = kGrace; else { b.ground = false; b.v = 0; b.up = false; b.grace = kGrace - 1; }
    } else {
        if (b.grace > 0) --b.grace;
        if (b.up && !a && b.held >= Jump::MIN) { b.up = false; if (b.v > Jump::CUT) b.v = Jump::CUT; }
        b.held += u;
        if (b.v <= 0) b.up = false;
        if (down) { b.up = false; if (b.v > -Jump::DOWN) b.v = std::max(-Jump::DOWN, b.v - Jump::DOWN * 0.34); }
        b.v -= (b.v > 0 ? Jump::G : Jump::F) * kStep * u;
        const num from = b.h;
        b.h += b.v * kStep * u;
        if (b.v <= 0) {
            num t = Under(c, b, x, n, from + 0.01, b.h);
            if (t == -99 && safe && b.h <= 0) t = 0;
            if (t > -99) { b.landed = -b.v; stand(t); }
        }
    }
    if (safe) return nullptr;
    // what is in the way
    const num l = x - kHalf, r = x + kHalf;
    for (int i = b.f0; i < c.floors.size(); ++i) {
        const Stretch& f = c.floors[i]; if (!(f.x0 < r)) break;
        if (f.x1 < x || f.h <= b.h) continue;
        if (f.h - b.h <= kEdge) { if (b.v <= 0) stand(f.h); } else if (f.x0 > x - 8) return &kFallen;
    }
    if (b.h < -9) return &kFallen;
    for (int i = b.i0; i < c.items.size(); ++i) {
        const Item& q = c.items[i]; if (!(q.n < n + 40)) break;
        if (q.kind == oPuddle) { if (b.ground && b.h == q.base && x + 2 > q.x + 3 && x - 2 < q.x + q.w - 3) return &q; continue; }
        const Way& w = q.way(); const num p = Course::Left(q, n);
        if (r <= p + w.hit[0] || l >= p + w.hit[1]) continue;
        const int top = q.base + w.hit[3];
        if (b.h >= top - 0.01 || b.h + kTall <= q.base + w.hit[2]) continue;
        if (w.top && top - b.h <= kEdge) { if (b.v <= 40) { if (!b.ground) b.landed = 1; stand(top); } continue; }
        return &q;
    }
    return nullptr;
}

const Events& Race::Step(bool a, bool down) {
    out_.n = 0;
    t += kStep; mode_t += kStep;
    if (stop > 0) { --stop; b.was = a; return out_; }
    if (over) return out_;
    ++n;
    c.Ahead(n);
    x = c.X(n);
    const bool flies = c.flights.size() > 0; const Flight& f = c.flights[0];
    if (mode == kRun && flies && n >= f.n0 && n < f.n1) { mode = kFlight; b.v = 40; b.ground = false; b.h = std::max(0.0, b.h); Say({eFly}); }
    if (mode == kFlight) Fly(f, a);
    else {
        const Item* hit = Move(c, b, n, a, down, safe > 0);
        if (b.jumped) Say({eJump});
        if (b.landed) Say({eLand, 0, b.landed}); else if (!b.ground && !safe) Graze();
        if (safe > 0 && b.ground && --safe == 0 && Inside()) safe = 1;
        if (hit) Mistake(hit);
    }
    trail[n & 63] = static_cast<float>(b.h);
    Gather();
    // the best of this visit has a flag where it ended
    if (best > 60 && !best_at && c.LastBeat() * kScore > best) { int i = n; while (c.Beat(i) * kScore < best) ++i; best_at = i; best_x = c.X(i); }
    if (n == best_at) { record = true; Say({eRecord}); }
    const num now = c.Beat(n);
    if (Floor(now + 1e-9) > Floor(c.Beat(n - 1) + 1e-9)) {
        const int k = Round(now); Say({eBeat, k});
        if (k % 16 == 0) { Say({eHundred, k / 16}); const Place p = c.place(k / 16); if (p != c.place(k / 16 - 1) && p != pFlight) Say({ePlace}); }
    }
    for (int i = 0; i < c.items.size(); ++i) { Item& q = c.items[i]; if (q.kind == oComes && !q.rung && q.n < n + 75) { q.rung = true; Say({eBell}); } }
    // what is left behind is forgotten; the ground later than the rest, because its hills are still in the picture
    while (c.items.size() && c.items[0].n < n - 300) { c.items.shift(); b.i0 = std::max(0, b.i0 - 1); }
    while (c.gifts.size() && c.gifts[0].x < x - 260) c.gifts.shift();
    while (c.floors.size() > 1 && c.floors[0].x1 < x - 900) { c.floors.shift(); b.f0 = std::max(0, b.f0 - 1); }
    while (c.arches.size() && c.arches[0].x < x - 260) c.arches.shift();
    if (flies && f.x1 < x - 260) c.flights.shift();
    return out_;
}

void Race::Fly(const Flight& f, bool a) {
    const num u = c.Clock(n); const bool end = f.n1 - n < 45; const num goal = end ? (2 - b.h) * 3 : a ? 62 : -52, by = 300 * kStep * u;
    b.v += std::max(-by, std::min(by, goal - b.v));
    b.h += b.v * kStep * u;
    if (b.h < 6 && !end) { b.h = 6; b.v = std::max(0.0, b.v); }
    if (b.h > 46) { b.h = 46; b.v = std::min(0.0, b.v); }
    b.was = a;
    if (n >= f.n1 - 1) { mode = kRun; b.v = 60; b.up = false; b.held = 9; b.grace = 0; Say({eOff}); }
}

// so close that the feet nearly touched it
void Race::Graze() {
    for (int i = b.i0; i < c.items.size(); ++i) {
        Item& q = c.items[i]; if (!(q.n < n + 9)) break;
        const Way& w = q.way(); const num d = b.h - q.base - w.hit[3]; if (q.kind == oPuddle || q.near || w.top || d < 0 || d > 2.5) continue;
        const num l = Course::Left(q, n); if (x + kHalf > l + w.hit[0] && x - kHalf < l + w.hit[1]) { q.near = true; Say({eNear, near++ % 5}); }
    }
}
// still inside something after a friend has helped?
bool Race::Inside() { Body o = b; return Move(c, o, n, false) != nullptr; }

void Race::Mistake(const Item* hit) {
    if (with_friend) {
        // the friend takes one's place, and one runs on: a high jump, and nothing can happen until a little after it
        const num h = b.h = std::max(0.0, b.h);
        b.v = std::sqrt(std::max(9e3, 2 * Jump::G * (44 - h))); b.ground = b.up = with_friend = false; b.held = 9; b.early = b.grace = 0;
        safe = 24; stop = 7;
        Say({eSaved, 0, h});
        return;
    }
    mode = kEnd; mode_t = 0; over = true; cause = hit; stop = 0;
    Say({eHit, 0, 0, nullptr, hit});
}

// the small things: five of them, and a friend comes
void Race::Gather() {
    for (int i = 0; i < c.gifts.size(); ++i) {
        Gift& q = c.gifts[i]; if (!(q.x < x + kTake)) break;
        if (q.taken || q.x < x - kTake || std::abs(q.h - b.h - 12) > 14) continue;
        q.taken = true; q.at = t; ++taken;
        lamps = std::min(5, lamps + 1);
        Say({eTake, taken - 1, 0, &q});
    }
    if (lamps == 5 && !with_friend && mode == kRun && !over && safe == 0) { with_friend = true; lamps = 0; Say({eFriend}); }
}

}  // namespace games::run_
