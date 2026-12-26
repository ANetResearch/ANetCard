#include "player.h"

namespace games::quiet_ {
namespace {
constexpr num kPace = 1.36;                                 // pixels a step on the cross key
constexpr num kWays[][2] = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {0.71, 0.71}, {-0.71, 0.71}, {0.71, -0.71}, {-0.71, -0.71}};
// The one whom visitors watch (SHOWN on the page): better than most. It shows what there is: what A does, when the moon is full and the air as well
// (from kShows things on), that a window has a cross, that two balloons can be led to each other.
constexpr num kSees = 13, kSpread = 2, kEvery = 10, kBlur = 1, kDreams = 0.02, kSlips = 0.012, kKnows = 0.9, kWide = 3.4, kDares = 1.2;
constexpr int kSleeps = 40, kShows = 5;
}  // namespace

// where each thing has been in the last steps, and since when it is known
void Thumb::Watch() {
    for (int i = 0; i < g_.things_n; ++i) {
        const Thing& q = *g_.things[i]; Known& m = known_[q.slot];
        if (m.id != q.id) {
            m = {}; m.id = q.id; m.from = n_;
            m.sees = Round(Within(kSees + Bell() * kSpread * 1.7, 9, 28)); m.dreams = r_() < kDreams && !q.w; m.knows = r_() < kKnows;
            m.ex = Bell() * kBlur; m.ey = Bell() * kBlur;
        }
        m.x[n_ % kKeep] = static_cast<float>(q.x); m.y[n_ % kKeep] = static_cast<float>(q.y);
        if (m.dreams && Hypot(q.x - g_.x, q.y - g_.y) < 22 && r_() < 0.12) { m.dreams = false; m.from = n_ - 6; }      // close by it is noticed after all
    }
}

// imagines the next second or so. Of things it has met often it knows the way, for others it goes on in a straight line
void Thumb::Imagine() {
    num b[kAhead], gb[kAhead];
    for (int s = 0; s < kAhead; ++s) { b[s] = g_.b + (s + 1) * kEach / g_.Beat(); gb[s] = Groove(b[s]); }
    seen_n_ = 0;
    for (int t = 0; t < g_.things_n && seen_n_ < kMost; ++t) {
        const Thing& q = *g_.things[t]; const Known& m = known_[q.slot]; const int d = m.sees;
        if (m.dreams || n_ - m.from < d) continue;
        Seen& o = seen_[seen_n_++]; o.q = &q;
        const int back = std::min(8, n_ - m.from - d), i = (n_ - d + kKeep) % kKeep, j = (n_ - d - back + kKeep) % kKeep;
        const num vx = back > 1 ? (num(m.x[i]) - m.x[j]) / back : 0, vy = back > 1 ? (num(m.y[i]) - m.y[j]) / back : 0;
        Thing w = q;                                        // Place works on a copy
        for (int s = 0; s < kAhead; ++s) {
            const int a = (s + 1) * kEach; num x, y = 0; bool on = true;
            if (q.way == Way::kWindow || q.way == Way::kStill) { x = q.x; y = q.y; on = b[s] >= q.go - 0.2 && b[s] < q.go + q.stay; }
            else if (q.way == Way::kRing) { x = q.r0 + q.v * std::max(0.0, gb[s] - q.gg); on = !(b[s] < q.go - 0.5); }
            else if (m.knows && q.way != Way::kChase) { Place(w, b[s], gb[s]); x = w.x + m.ex; y = w.y + m.ey; }
            else { x = m.x[i] + vx * (a + d) + m.ex; y = m.y[i] + vy * (a + d) + m.ey; }
            o.x[s] = static_cast<float>(x); o.y[s] = static_cast<float>(y); o.on[s] = on;
        }
    }
}
// how bad is it to be at (x, y) at look s?
num Thumb::Price(num x, num y, int s) const {
    const float fx = static_cast<float>(x), fy = static_cast<float>(y); num c = 0;
    for (int k = 0; k < seen_n_; ++k) {
        const Seen& o = seen_[k]; const Thing& q = *o.q;
        if (!o.on[s]) continue;
        if (q.way == Way::kRing) {
            const num dx = x - q.x, dy = y - q.y, d = std::sqrt(dx * dx + dy * dy) + 0.01, e = std::abs(d - o.x[s]);
            if (e > 9) continue;
            const num a = std::atan2(std::min(0.0, dy), dx); num free = -9;
            for (auto& h : q.holes) { num u = std::abs(a - h[0]); if (u > kPi) u = 2 * kPi - u; free = std::max(free, (h[1] - u) * d); }
            if (free < 4 + kWide * 0.5) c += (e < 5 ? 60 : 14) * (free < 2.5 ? 1 : 0.4);
            continue;
        }
        // most are far away: that much the small numbers of the chip can tell
        constexpr float kFar = kCore + kWide + 6 + 0.01;
        if (std::abs(fx - o.x[s]) > static_cast<float>(q.hx) + kFar || std::abs(fy - o.y[s]) > static_cast<float>(q.hy) + kFar) continue;
        const num ex = std::abs(x - o.x[s]) - q.hx - kCore; if (ex > kWide + 6) continue;
        const num ey = std::abs(y - o.y[s]) - q.hy - kCore; if (ey > kWide + 6) continue;
        const num e = ex > ey ? ex : ey;
        c += e < 0 ? 60 - e * 4 : e < kWide ? 26 - 22 * e / kWide : 1.2 * (1 - (e - kWide) / 6);
    }
    return c;
}
// What draws it: a quiet thing; else the cross of a window, the middle between two balloons or a stroll.
// The nearer it gets, the better (haste), or it would always go later.
void Thumb::Goal() {
    const World& g = g_; const Thing* a = nullptr;
    auto go = [&](num x, num y, num pull, num haste) { tx_ = Within(x, kField.x0, kField.x1); ty_ = Within(y, kField.y0, kField.y1); pull_ = pull; haste_ = haste; };
    go(80 + 40 * std::sin(g.b * 0.7), 46 + 14 * std::sin(g.b * 0.5), 0.07, 0);      // it strolls rather than waits
    for (int i = 0; i < g.things_n; ++i) {
        const Thing& q = *g.things[i];
        if (q.way == Way::kWindow && g.b > q.go && g.b < q.go + q.stay - 1) go(q.x + q.w / 2 + 5, q.y - q.h / 2 - 5, 0.12, 0.1);
        if (q.kind == What::kTalk && g.b > q.go) { if (a && std::abs(a->y - q.y) < 30) go((a->x + q.x) / 2, (a->y + q.y) / 2, 0.08, 0.05); a = &q; }
    }
    for (int i = 0; i < g.quiet_n; ++i) if (const Thing& q = *g.quiet[i]; g.b - q.go > 1.2 && q.y < 72) go(q.x, q.y + q.v * std::min(50.0, Hypot(q.x - g.x, q.y - g.y) / kPace) / g.Beat(), 0.11 * kDares, 0.02);
}
void Thumb::Think() {
    Imagine(); Goal();
    num best = 1e9; int way = 0;
    auto step = [&](num& x, num& y, int i) { x = Within(x + kWays[i][0] * kPace * kEach, kField.x0, kField.x1); y = Within(y + kWays[i][1] * kPace * kEach, kField.y0, kField.y1); };
    auto cost = [&](num x, num y, int s) { return Price(x, y, s) * (1.25 - num(s + 1) / kAhead * 0.75) + (haste_ ? Hypot(x - tx_, y - ty_) * haste_ : 0); };
    auto end = [&](num x, num y, num c, int i, int j) {
        c += Hypot(x - tx_, y - ty_) * pull_ + (i || j ? 0.5 : 1.5) + (x < 16 || x > 144 ? 1.6 : 0) + (y < 14 ? 1.4 : 0);
        if (c < best) { best = c; way = i; }
    };
    for (int i = 0; i < 9; ++i) {
        num x = g_.x, y = g_.y, c = i == want_ ? 0 : 1.1;
        for (int s = 0; s < kAhead && c < best; ++s) {
            step(x, y, i); c += cost(x, y, s);
            if (s == kAhead - 1) end(x, y, c, i, i);
            if (s != 1 && s != 3 && s != 7) continue;       // after two, four or eight looks it may stop, or turn to one of four sides
            for (int j = 0; j < 5; ++j) {
                if (j == i) continue;
                num u = x, v = y, d = c;
                for (int t = s + 1; t < kAhead && d < best; ++t) { step(u, v, j); d += cost(u, v, t); }
                if (d < best) end(u, v, d, i, j);
            }
        }
    }
    fear_ = best;
    if (r_() < kSlips) { way = 1 + Floor(r_() * 8); slip_to_ = n_ + 7 + Floor(r_() * 5); }
    want_ = way;
}

// the keys for the next step
Hands Thumb::Step() {
    const World& g = g_; Hands& k = keys_; const int n = ++n_;
    Watch();
    if (n >= next_ && n >= slip_to_) { Think(); next_ = n + std::max(5, Round(kEvery * (1 + Bell() * 0.35))); }
    const auto& w = kWays[g.over ? 0 : want_];
    Press(0, k.left, w[0] < 0); Press(1, k.right, w[0] > 0); Press(2, k.up, w[1] < 0); Press(3, k.down, w[1] > 0);      // it does not change its mind faster than ten times a second
    if (k.left && k.right) (w[0] > 0 ? k.left : k.right) = false;
    if (k.up && k.down) (w[1] > 0 ? k.up : k.down) = false;
    // the moon is full: when it gets tight, A
    if (g.moon < 1) full_at_ = -1; else if (full_at_ < 0) full_at_ = n;
    const bool ready = full_at_ > 0 && n - full_at_ > kSleeps;
    if (!k.a && ready && n - a_at_ > 30 && ((fear_ > 70 && g.things_n > 2) || (g.badge > 1 && fear_ > 40) || (g.things_n >= kShows && g.name != Name::kTalk))) { k.a = true; a_at_ = n; }
    else if (k.a && n - a_at_ > 6) k.a = false;
    return k;
}

}  // namespace games::quiet_
