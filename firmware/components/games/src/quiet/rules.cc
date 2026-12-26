#include "rules.h"

namespace games::quiet_ {
namespace {
constexpr num kPace = 1.4, kTurn = 0.5;                     // the cross key: pixels a step, and how fast it gets there
constexpr num kDraw = 0.32, kRush = 3.4, kStretch = 1.25;   // the pointer: part of the way in a step, at most; a finger goes further than it moves
constexpr num kEarly = 0.22, kSafe = 1.5, kSees = 34, kGrown = 0.17;
constexpr int kHurt = 3, kFreeze = 5;

num Turn(num a) { a = Mod(a, kTau); return a > kPi ? a - kTau : a < -kPi ? a + kTau : a; }
bool Outside(const Thing& q) { return q.x < -16 || q.x > kViewW + 16 || q.y > kViewH + 9 || q.y < -14; }

// half of what can touch, always inside what is drawn
void Size(Thing& q) {
    auto set = [&](num x, num y) { q.hx = x; q.hy = y; };
    switch (q.kind) {
        case What::kLetter: case What::kLate: set(5, 2.5); break;
        case What::kBell: set(3.5, 3.5); break;
        case What::kDot: set(3, 3); break;
        case What::kDay: set(3.5, 4); break;
        case What::kTalk: set(5.5, 3.5); break;
        case What::kWord: set(3, 1.5); break;
        case What::kPhone: set(7, 5); break;
        case What::kBox: set(8, 5); break;
        case What::kBig: set(7, 7); break;
        case What::kMid: set(4.5, 4.5); break;
        case What::kClock: set(5, 6); break;
        default: break;
    }
}

// Does the core of the face at (x, y), grown by more, touch q?
bool Touches(const Thing& q, num x, num y, num more = 0) {
    if (q.way == Way::kRing) {
        if (q.r <= q.r0) return false;
        const num dx = x - q.x, dy = y - q.y, d = std::sqrt(dx * dx + dy * dy);
        if (std::abs(d - q.r) > kCore + 0.8 + more) return false;
        const num a = std::atan2(std::min(0.0, dy), dx);      // below its middle is the roof, no sound
        for (auto& h : q.holes) if (!(std::abs(Turn(a - h[0])) * d >= h[1] * d - 2 - more)) return false;
        return true;
    }
    if (q.way == Way::kWindow && !q.open) return false;
    const num e = kCore + more;
    return std::abs(x - q.x) < q.hx + e && std::abs(y - q.y) < q.hy + e;
}
}  // namespace

void Place(Thing& q, num b, num gb) {
    const num u = gb - q.gg; const bool before = b < q.go;
    if (q.way == Way::kGo) {
        // before it goes, it looks in: from further out to its first place
        const num k = before ? std::min(1.0, (b - q.at) / (q.go - q.at)) : 1, back = before ? 5 * (1 - k * (2 - k)) : 0;
        const num s = q.s ? q.s * std::sin(kTau * (std::max(0.0, u) / q.p + q.f)) : 0, d = before ? -back : q.v * u;
        q.x = q.ox + q.dx * d - q.dy * s; q.y = q.oy + q.dy * d + q.dx * s;
    } else if (q.way == Way::kBelt) {
        const num d = before ? -5 * (1 - (b - q.at) / (q.go - q.at)) : q.v * u;
        q.x = Mod(Mod(q.ox + q.w * u, q.len) + q.len, q.len) - 10; q.y = q.oy + d;
    } else if (q.way == Way::kHop) {
        const num n = std::max(0.0, u) / q.p, f = n - std::floor(n);
        q.x = q.ox + q.v * std::max(0.0, u); q.y = q.oy - q.h * 4 * f * (1 - f); q.f = f;
    } else if (q.way == Way::kRing) q.r = before ? q.r0 * (b - q.at) / (q.go - q.at) : q.r0 + q.v * u;
}

Thing* Pool::New(const Thing& o) {
    if (!n_) return nullptr;
    const uint8_t slot = free_[--n_]; Thing& q = all_[slot];
    q = o; q.slot = slot; q.id = ++id_;
    if (!q.hx) Size(q);
    return &q;
}

World::World(uint32_t s) : seed(s), r_(s ^ 0x51e7u) { Order(r_, plan_, true); }

num World::LightNow() const { return Night() ? 1 : Within((wave + Within((b - from_) / std::max(1.0, to_ - from_), 0, 1)) / kDay, 0, 1) * 0.93; }

// ---- what comes ----
void World::Next() {
    wave++;
    if (wave > kDay) { wave = 0; day++; Order(r_, plan_, false); }
    from_ = std::ceil(std::max(b - 0.02, still));
    name = wave == kDay ? Name::kLate : plan_[wave];
    const num part = static_cast<num>(wave) / (kDay - 1);
    const num k = wave == kDay ? std::min(1.0, day * 0.5) : day == 0 ? part * 0.9 : std::min(day < 3 ? 1.6 : 1.9, 0.4 + day * 0.3 + part * 0.6);
    while (head_ < list_n_) pool_.Free(list_[head_++]);
    head_ = list_n_ = 0;
    const num length = MakeWave(name, seed, day * 16 + wave, k, day, pool_, list_, list_n_);
    for (int i = 0; i < list_n_; ++i) { list_[i]->at += from_; list_[i]->go += from_; }
    to_ = from_ + length;
    Say({Night() ? Told::kNight : Told::kWave});
}

void World::Enter(Thing* p) {
    Thing& q = *p; q.gg = Groove(q.go);
    if ((q.by && q.by == asleep_) || things_n >= kMaxThings || (q.quiet && quiet_n >= 8)) { pool_.Free(p); return; }      // the one that sends it is asleep
    if (q.quiet) { quiet[quiet_n++] = p; return; }
    if (q.aim == Aim::kX || q.aim == Aim::kXY) q.ox = x;
    if (q.aim == Aim::kY || q.aim == Aim::kXY) q.oy = y;
    if (q.way == Way::kWindow) {
        // The first window of a round opens at the left of the face or below it, its cross sixteen pixels away: sooner or later somebody touches it.
        if (!asked_) { asked_ = true; const bool l = q.ox > q.w + 18; q.ox += (l ? -15 : 14) - q.w / 2; q.oy += q.h / 2 + (l ? 0 : 6); }
        q.ox = Within(q.ox, q.w / 2 + 2, kViewW - q.w / 2 - 2); q.oy = Within(q.oy, q.h / 2 + 5, 80 - q.h / 2); q.hx = q.w / 2 - 2; q.hy = q.h / 2 - 2; q.open = false;
    }
    q.x = q.ox; q.y = q.oy;
    Place(q, b, gb_);
    things[things_n++] = p;
    Say({Told::kCome, p});
}

Thing* World::Born(Thing&& o) {
    if (things_n >= kMaxThings) return nullptr;
    o.at = b; if (!o.go) o.go = b;
    o.gg = Groove(o.go); o.x = o.ox; o.y = o.oy;
    Thing* q = pool_.New(o);
    if (q) things[things_n++] = q;
    return q;
}

// ---- the hand ----
// Moves the face, and says whether "do not disturb" is asked for. A mouse: the face goes where it points. A finger would hide the face, so the
// face follows its movement, wherever the finger lies; a short tap is A. The cross key: eight ways.
bool World::Lead(const Hands& keys) {
    const int dx = keys.right - keys.left, dy = keys.down - keys.up;
    bool ask = keys.a && !was_a_;
    was_a_ = keys.a;
    if (keys.point && std::isfinite(keys.x + keys.y)) {
        const num x1 = keys.x / 2, y1 = keys.y / 2; const bool down = keys.point_down, pressed = down && !was_down_, was = hover_ || was_down_;
        if (keys.touch) {
            if (pressed || !was || n == 1) { down_at_ = pressed ? t : -9; far_ = 0; tx_ = x; ty_ = y; ask = false; }
            else {
                const num u = x1 - px_, v = y1 - py_;
                if (u || v) { far_ += std::abs(u) + std::abs(v); hand = Hand::kFinger; tx_ = Within(tx_ + u * kStretch, kField.x0, kField.x1); ty_ = Within(ty_ + v * kStretch, kField.y0, kField.y1); }
                if (!down && was_down_) ask = ask || Tapped();
            }
        } else {
            if (pressed) ask = true;
            // a mouse that merely lies there does not take the lead from the cross key: a press or four pixels of the display do
            if (pressed || hand != Hand::kKeys || Hypot(x1 - kx_, y1 - ky_) > 2) { hand = Hand::kMouse; tx_ = Within(x1, kField.x0, kField.x1); ty_ = Within(y1, kField.y0, kField.y1); }
        }
        px_ = x1; py_ = y1; was_down_ = down; finger_ = keys.touch && down; hover_ = !keys.touch;
    } else {
        if (finger_ && was_down_) ask = ask || Tapped();      // the finger has gone
        was_down_ = hover_ = finger_ = false;
        if (hand != Hand::kKeys) hand = Hand::kNone;
    }
    if (dx || dy) { hand = Hand::kKeys; kx_ = px_; ky_ = py_; }
    if (hand == Hand::kMouse || hand == Hand::kFinger) {
        vx = (tx_ - x) * kDraw; vy = (ty_ - y) * kDraw;
        if (const num v = Hypot(vx, vy); v > kRush) { vx *= kRush / v; vy *= kRush / v; }
    } else {
        const num f = dx && dy ? kPace * 0.7071067811865476 : kPace;
        vx += (dx * f - vx) * kTurn; vy += (dy * f - vy) * kTurn;
        if (std::abs(vx) + std::abs(vy) < 0.02) vx = vy = 0;
    }
    return ask;
}

// ---- a step ----
void World::Step(const Hands& keys) {
    out_n = told_n_ = 0;
    while (gone_n_) pool_.Free(gone_[--gone_n_]);
    if (over) return;
    n++; t += kStep;
    const bool ask = Lead(keys);
    early_ = ask ? kEarly : std::max(0.0, early_ - kStep);
    if (freeze > 0) {
        // a moment stands still; whoever presses A now has been in time
        freeze--;
        if (early_ && moon >= 1) { badge = was_badge_; freeze = 0; DisturbNot(); } else if (!freeze) Hit();
        return;
    }
    x = Within(x + vx, kField.x0, kField.x1); y = Within(y + vy, kField.y0, kField.y1);
    slow_ = std::max(0.0, slow_ - kStep); safe = std::max(0.0, safe - kStep);
    if (row_ && (row_t_ -= kStep) <= 0) row_ = 0;
    const num was = b;
    rate_ = (slow_ > 0 ? 0.45 + 0.55 * std::max(0.0, 1 - slow_ / 0.12) : 1) * (safe > kSafe - 0.6 ? 0.55 : 1);
    b += rate_ / Beat(); gb_ = Groove(b);
    if (Floor(b) != Floor(was)) Say({.type = Told::kBeat, .n = Floor(b) & 3});
    if (early_ && moon >= 1) DisturbNot(); else if (ask) Say({Told::kNotYet});
    if (b >= to_) { bool some = false; for (int i = 0; i < things_n; ++i) some |= !things[i]->dead; if (!some || wave < 0) Next(); }
    while (head_ < list_n_ && list_[head_]->at <= b) Enter(list_[head_++]);
    Move();
    Meet();
}

void World::Move() {
    const num moved = gb_ - Groove(b - rate_ / Beat());
    for (int i = 0; i < things_n; ++i) {      // what is born meanwhile moves as well
        Thing& q = *things[i];
        if (!q.off && b >= q.go) { q.off = true; Say({Told::kGo, &q}); }
        if (q.way == Way::kChase) Chase(q, moved);
        else if (q.way == Way::kWindow) {
            const bool was = q.open; q.open = b >= q.go && b < q.go + q.stay;
            if (q.open && !was) Say({Told::kOpen, &q});
            if (b >= q.go + q.stay) { q.dead = true; score++; Say({Told::kShut, &q}); }
        } else if (q.way == Way::kStill) { if (b > q.go + q.stay) q.dead = true; }
        else {
            Place(q, b, gb_);
            if (q.way == Way::kHop) Hop(q);
            if (q.way == Way::kRing ? q.r > 190 : b > q.go + 1 && Outside(q)) { q.dead = true; score++; }
        }
    }
    for (int i = 0; i < quiet_n; ++i) {      // quiet things float evenly
        Thing& q = *quiet[i]; const num u = b - q.go;
        q.x = q.ox + q.dx * q.v * u + q.s * std::sin(u * 0.8 + q.f); q.y = q.oy + q.dy * q.v * u + 2 * std::sin(u * 1.1);
        if (u > 2 && Outside(q)) q.dead = true;
    }
    Sweep(things, things_n); Sweep(quiet, quiet_n);
}
void World::Sweep(Thing** a, int& n) {
    int k = 0;
    for (int i = 0; i < n; ++i) if (a[i]->dead) gone_[gone_n_++] = a[i]; else a[k++] = a[i];
    n = k;
}

// a balloon goes after the face; two of them talk to each other; whoever finds nobody says it aloud
void World::Chase(Thing& q, num moved) {
    if (q.dead) return;
    if (b < q.go) { const num k = (b - q.at) / (q.go - q.at); q.x = q.ox + (q.ox < 80 ? 1 : -1) * 9 * k; q.y = q.oy; return; }
    if (b < q.go + q.stay) {
        num to_x = x, to_y = y; q.met = false;
        for (int i = 0; i < things_n; ++i) {
            Thing& o = *things[i];
            if (&o == &q || o.kind != What::kTalk || o.dead || b < o.go) continue;
            const num u = std::abs(o.x - q.x), v = std::abs(o.y - q.y);
            if (u < 13 && v < 11) { o.dead = q.dead = true; score += 10; moon = std::min(1.0, moon + 0.2); Say({Told::kFriends, &q, &o}); TellFull(); return; }
            if (u < kSees && v < kSees) { to_x = o.x; to_y = o.y; q.met = true; }      // they have seen each other, and the face is forgotten
        }
        const num dx = to_x - q.x, dy = to_y - q.y, h = Hypot(dx, dy), d = h ? h : 1, f = std::min(1.0, moved * 3);
        q.vx += (dx / d * q.v - q.vx) * f; q.vy += (dy / d * q.v - q.vy) * f;
        q.x += q.vx * moved; q.y = Within(q.y + q.vy * moved, 8, 78);
        return;
    }
    if (b >= q.go + q.stay + 1) {
        q.dead = true;
        for (int i = 0; i < 6; ++i) { const num a = (i + 0.5) * kTau / 6, c = std::cos(a), s = std::sin(a); Born({.kind = What::kWord, .way = Way::kGo, .ox = q.x + c * 5, .oy = q.y + s * 4, .dx = c, .dy = s, .v = 22}); }
        Say({Told::kWords, &q});
    }
}
// the large number: every landing is a beat; then it falls apart
void World::Hop(Thing& q) {
    const int n = Floor(std::max(0.0, gb_ - q.gg) / q.p + 1e-6);
    if (n != q.hops) { if (q.hops >= 0 && n > 0) Say({Told::kLand, &q}); q.hops = n; }
    if (n < q.split) return;
    q.dead = true; score++; Say({Told::kSplit, &q});
    for (int s = -1; s < 2; ++s)
        if (q.kind == What::kBig) Born({.kind = What::kMid, .way = Way::kHop, .ox = q.x, .oy = 75, .v = s * 17 + Sign(q.v) * 4, .h = 34, .p = 2, .n = 3, .split = 1});
        else { const num a = -kPi / 2 + s * 0.62; Born({.kind = What::kDot, .way = Way::kGo, .ox = q.x, .oy = 74, .dx = std::cos(a), .dy = std::sin(a), .v = 24, .n = 1}); }
}

// ---- whom it touches ----
void World::Meet() {
    for (int i = 0; i < quiet_n; ++i) { Thing& q = *quiet[i]; if (std::abs(q.x - x) < 11 && std::abs(q.y - y) < 10) { q.dead = true; Take(q); return; } }
    for (int i = 0; i < things_n; ++i) {
        Thing& q = *things[i];
        if (q.dead || b < q.go - 0.02) continue;
        if (q.way == Way::kWindow) {
            if (!q.open) continue;
            // its corner: closed by hand
            if (std::abs(x - (q.x + q.w / 2 - 1)) < 8 && std::abs(y - (q.y - q.h / 2 + 1)) < 8 && !(std::abs(x - q.x) < q.hx && std::abs(y - q.y) < q.hy)) { q.dead = true; Closed(q); continue; }
            if (b < q.go + kGrown) continue;
        }
        if (!Touches(q, x, y, kNear)) {
            if (q.near && !q.counted) { q.counted = true; if (q.way != Way::kWindow && q.way != Way::kStill) Passed(q); }
            q.near = false; continue;
        }
        if (safe > 0) continue;
        if (cat && q.way != Way::kRing && q.way != Way::kWindow && Touches(q, x, y, 3.5)) { cat--; q.dead = true; if (q.way == Way::kStill) asleep_ = q.by; score++; Say({Told::kPaw, &q}); continue; }
        // the first letters teach: they cannot end the round
        if (Touches(q, x, y)) { by_ = &q; was_badge_ = badge; badge = wave + day > 0 ? badge + 1 : 1; freeze = kFreeze; Say({.type = Told::kHit, .q = &q, .n = badge}); return; }
        q.near = true;
    }
}
// a window closed by hand. The first time it asks whether one is sure, in a small one
void World::Closed(const Thing& q) {
    score += q.asks ? 5 : 3; moon = std::min(1.0, moon + 0.08); Say({Told::kClosed, &q}); TellFull();
    if (!q.asks) Born({.kind = What::kWindow, .way = Way::kWindow, .go = std::ceil(b * 2) / 2 + 1.5, .stay = 3, .ox = q.x, .oy = q.y, .w = 26, .h = 21, .hx = 11, .hy = 8.5, .look = 3, .asks = true});
}
void World::Passed(const Thing& q) {
    row_++; row_t_ = 1.6; slow_ = 0.2;
    score += std::min(5, row_); moon = std::min(1.0, moon + 0.035); TellFull();
    Say({.type = Told::kNear, .q = &q, .n = row_});
}
void World::Take(const Thing& q) {
    score += 5; calms_++; moon = std::min(1.0, moon + (q.kind == What::kStar ? 1 : 0.3));
    const bool healed = q.kind == What::kCup && badge > 0;
    if (healed) badge--;
    if (q.kind == What::kCat) cat = 1;
    Say({.type = Told::kTake, .q = &q, .n = calms_ - 1, .healed = healed});
    Clear(q.kind == What::kCup ? How::kCup : q.kind == What::kLeaf ? How::kLeaf : q.kind == What::kCat ? How::kCat : How::kStar, 2);
    TellFull();
}
// everything that is in the air falls asleep, and for some beats nothing new comes
void World::Clear(How how, num beats) {
    const Thing** all = told_ + told_n_;
    for (int i = 0; i < things_n; ++i) { Thing& q = *things[i]; told_[told_n_++] = &q; if (q.dead) continue; q.dead = true; score++; if (q.by) asleep_ = q.by; }
    still = b + beats;
    // What would have come meanwhile stays away, and with a telephone or a large letter all that it sends. The others move up by whole beats: the
    // next one comes when the silence ends, not when its old time has come. A quiet thing is never lost.
    int k = 0; const Thing* next = nullptr;
    for (int i = head_; i < list_n_; ++i) {
        Thing* q = list_[i];
        if (q->by && q->at < still) asleep_ = q->by;
        if (!q->quiet && !(q->at >= still && !(q->by && q->by == asleep_))) { pool_.Free(q); continue; }
        if (!next && !q->quiet) next = q;
        list_[k++] = q;
    }
    head_ = 0; list_n_ = k;
    const int d = std::max(0, Floor((next ? next->at : to_) - still));
    for (int i = 0; i < k; ++i) { Thing& q = *list_[i]; const num at = q.quiet ? std::max(q.at - d, still) : q.at - d; q.go += at - q.at; q.at = at; }
    SortByTime(list_, k); to_ -= d;
    Say({.type = Told::kClear, .how = how, .things = all, .count = things_n});
}
void World::DisturbNot() { early_ = 0; moon = 0; full_ = false; hush_b = b; safe = std::max(safe, 0.3); Say({Told::kHush}); Clear(How::kHush, 4); }
void World::Hit() {
    Thing& q = *by_;
    q.dead = true; if (q.by && q.way == Way::kStill) asleep_ = q.by;
    if (badge >= kHurt) { over = true; vx = vy = 0; Say({Told::kOver, &q}); return; }
    safe = kSafe; row_ = 0;
    const Thing** near = told_ + told_n_; int k = 0;
    for (int i = 0; i < things_n; ++i) {
        Thing& o = *things[i];
        if (o.dead || o.way == Way::kRing || !(Hypot(o.x - x, o.y - y) < 30)) continue;
        near[k++] = &o; o.dead = true; if (o.by && o.way == Way::kStill) asleep_ = o.by;
    }
    told_n_ += k;
    Say({.type = Told::kShake, .q = &q, .things = near, .count = k});
}

}  // namespace games::quiet_
