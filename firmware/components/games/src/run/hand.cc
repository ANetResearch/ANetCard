#include "hand.h"

namespace games::run_ {
namespace {
constexpr int kView = 112;      // so far it sees, from the front of the smiley to the edge of the picture
constexpr int kFar = 44, kNeed = 4, kEarly = 2;
}  // namespace

const Grade kFirst{16.5, 1.6, 3.4, 7.5, 0.28, 0.04, 0.45, 1, 0.1}, kPractised{14.4, 1.4, 2, 6.5, 0.18, 0.012, 0.8, 2, 0.4}, kGood{12.6, 1, 1.4, 5.5, 0.12, 0.004, 0.95, 9, 0.8};

Ways::Ways(Course& c) : c_(c) { for (Spot& s : spots_) { s.next = free_; free_ = &s; } }
// the place at step n, feet at height h
Spot* Ways::At(int n, num h) {
    const int key = n * 512 + Round((h + 24) * 8); Spot*& list = list_[n & 255];
    for (Spot* p = list; p; p = p->next) if (p->key == key) return p;
    Spot* p = free_; if (!p) return &spots_[0];                // never so many: some 150 are in use at a time
    free_ = p->next;
    *p = {h, n, key, -1, {}, {}, list, nullptr, false, false};
    return list = p;
}
// from a place: hold 0 runs on, else A is held for so many steps
Spot::Leads Ways::Go(Spot* p, int hold) {
    c_.Ahead(p->n + 170);
    b = {}; b.h = p->h; b.was = false;
    Seek(c_, b, p->n);
    for (int i = 0; i < 160; ++i) {
        const int n = p->n + 1 + i;
        if (c_.flights.size()) { const Flight& f = c_.flights[0]; if (n >= f.n0 && n < f.n1) return {At(Ceil(f.n1) + 14, 0), n}; }      // the paper plane takes over
        if (Move(c_, b, n, i < hold)) return {nullptr, n};
        if (b.ground && (!hold || i > 1)) return {At(n, b.h), n};
    }
    return {nullptr, p->n + 160};
}
void Ways::Forget(int n) {
    if (n < old_ + 60) return;
    old_ = n;
    for (Spot*& list : list_) for (Spot** p = &list; *p;) { Spot* q = *p; if (q->n < n) { *p = q->next; q->next = free_; free_ = q; } else p = &q->next; }
}

Hand::Hand(Race& w, uint32_t seed, const Grade& g) : w_(w), r_(seed ^ 0x3c6ef372), g_(g), ways_(w.c) { Miss(); }
// about normal, sigma 1
num Hand::Bell() { num s = r_(); for (int i = 0; i < 5; ++i) s += r_(); return (s - 3) * 1.414; }
// how the next press will miss
void Hand::Miss() {
    const bool slip = r_() < g_.slip;
    off_ = Bell() * g_.off;
    if (slip) { const int side = r_() < 0.5 ? -1 : 1; off_ += side * (6 + r_() * 7); }
    long_ = 1 + Bell() * g_.longs; swap_ = slip && r_() < 0.4;
    late_ = g_.react + Bell() * g_.spread;
}

Hands Hand::Step() {
    k_.down = false;
    if (w_.over) { k_.a = false; return k_; }
    if (w_.mode == Race::kFlight) { plan_.on = false; Glide(); return k_; }
    Plan& p = plan_;
    if (p.on && p.at <= 0) {
        if (p.hold-- > 0) { k_.a = true; if (!p.hold && p.more && Longer()) { p.hold = 5; --p.more; } return k_; }
        p.on = false; wait_ = 2; Miss();
    }
    k_.a = false;
    if (p.on) --p.at;
    // it thinks while it runs, and a little before it comes down
    if (--wait_ <= 0 && (!p.on || p.at > 7)) { wait_ = 3; Think(); }
    return k_;
}

// in the air, about to let go: would one come down in the wrong place now, and not when A is held a little longer?
bool Hand::Ends(int hold) {
    Course& c = w_.c; Body& b = ways_.b; b = w_.b; const num seen = Seen();
    for (int i = 1; i < 60; ++i) { if (Move(c, b, w_.n + i, i <= hold)) return c.X(w_.n + i) < seen; if (b.ground && i > 1) return false; }
    return false;
}
// to where it has seen the way; of what is marked as wide, the beginning is enough
num Hand::Seen() {
    Course& c = w_.c; num s = c.X(std::max(0, Round(w_.n - late_))) + kView;
    for (int i = 0; i < c.items.size(); ++i) { const Item& q = c.items[i]; if (q.wide && q.x < s) s = std::max(s, q.x + q.w + 9); }
    for (int i = 0; i < c.floors.size() - 1; ++i) { const Stretch& f = c.floors[i]; if (f.wide && f.x1 < s) s = std::max(s, c.floors[i + 1].x0 + 9); }
    return s;
}

// on the paper plane: up when the next thing is higher
void Hand::Glide() {
    if (--wait_ > 0) return;
    wait_ = 4 + r_() * 5;
    auto& T = w_.c.gifts; const Gift* q = nullptr;
    for (int i = 0; i < T.size() && !q; ++i) if (!T[i].taken && T[i].x > w_.x + 4 && T[i].x < w_.x + kView) q = &T[i];
    k_.a = q ? q->h - 12 > w_.b.h + w_.b.v * 0.16 + Bell() * 3 : w_.b.h < 22;
}

// Is one safe here, so far as one can see? deep: so many jumps ahead are thought through. The page asks the next step from within the one
// before; here the way is gone to its end, and then looked at from the end back.
bool Hand::Safe(Spot* p, num seen, int deep) {
    Spot* last = nullptr; bool good;
    for (;;) {
        if (w_.c.X(p->n) > seen) { good = true; break; }
        if (p->seen == stamp_) { good = p->ok; break; }
        p->seen = stamp_; p->ok = false; p->back = last; last = p;
        Spot* on = ways_.Run(p);
        if (!on) { good = w_.c.X(p->run.end) > seen; break; }
        p = on;
    }
    for (; last; last = last->back) good = last->ok = good || Ok(last, seen, deep);
    return good;
}
// does a jump from here, or from a little further on, save one?
bool Hand::Ok(Spot* p, num seen, int deep) {
    if (!deep) { int i = 0; for (Spot* q = p; q && i < 7; ++i) q = ways_.Run(q); return i > 6; }
    for (int i = 0; i < 4; ++i) {
        int n = p->land ? kEarly : 0;
        for (Spot* q = p; q && n < kNeed && Fine(q, i, seen, deep); q = ways_.Run(q)) ++n;
        if (n >= kNeed) return true;
    }
    return false;
}

void Hand::Think() {
    Course& c = w_.c; const int n = w_.n; const num seen = Seen();
    stamp_ = n; ways_.Forget(n);
    // where one stands, or where one will come down
    Spot* p = nullptr; int before = 0;
    if (w_.b.ground) p = ways_.At(n, w_.b.h);
    else {
        Body& b = ways_.b; b = w_.b; b.i0 = b.f0 = 0;
        Seek(c, b, n);
        for (int i = 1; i < 14 && !p; ++i) { if (Move(c, b, n + i, false)) return; if (b.ground) { p = ways_.At(n + i, b.h); before = i; } }
        if (!p) return;
    }
    Gift* gift = nullptr;
    for (int i = 0; i < c.gifts.size() && !gift; ++i) { Gift& t = c.gifts[i]; if (!t.taken && t.h > 30 && t.x > w_.x + 6 && t.x < seen && !t.given) gift = &t; }
    // the moments ahead, and which of them end well with which length of a jump
    Spot* chain[kFar + 1]; int len = 0; bool open = false;
    for (Spot* q = p; len <= kFar && q;) { if (c.X(q->n) > seen) { open = true; break; } chain[len++] = q; Spot* e = ways_.Run(q); if (!e) { open = c.X(q->run.end) > seen; break; } q = e; }
    if (len > kFar) open = true;
    // what it has made up its mind to do, it does, unless something new speaks against it
    if (plan_.on && plan_.aimed) for (int i = 0; i < len; ++i) if (chain[i]->n == plan_.aim) { if (open == plan_.open && Fine(chain[i], plan_.i, seen, g_.deep)) return; break; }
    // a jump that comes down again before what is in the way is no answer to it
    const int last = open ? 0 : chain[len - 1]->n;
    auto good = [&](Spot* q, int i) { if (!Fine(q, i, seen, g_.deep)) return false; const Spot* to = ways_.Leap(q, i).to; return !(to && to->n <= last); };
    struct { num s; Spot* q; int m, i; bool got; } best{0, nullptr, 0, 0, false};
    for (int i = 0; i < 4; ++i) for (int d = 0; d < len;) {
        if (!good(chain[d], i)) { ++d; continue; }
        int e = d, a = -1, z = -1;
        while (e < len && good(chain[e], i)) { if (gift && Gets(chain[e], i, *gift)) { if (a < 0) a = e; z = e; } ++e; }
        const bool got = z - a > 1; const int from = got ? a : d ? d : -std::min(before, 6), to = got ? z : e - 1, m = Round((from + to) / 2.0);
        const num s = std::min(to - from, 12) - std::abs(kHolds[i] - g_.like) * 0.3 + (got ? 6 : 0);
        if (!best.q || s > best.s) best = {s, chain[std::max(0, m)], std::min(0, m), i, got};
        d = e;
    }
    if (open) {
        // nothing in the way: only something in the air makes it jump
        if (!gift || !best.q || !best.got) { plan_.on = false; return; }
        if (gift->want < 0) gift->want = r_() < g_.greed;
        if (!gift->want) { gift->given = true; return; }
    }
    if (!best.q) { if (len < 8) plan_ = {true, false, false, before, 13, 0, 0, 0}; return; }      // no way out: it jumps all the same
    num hold = kHolds[best.i] * long_;
    if (swap_) hold = hold > 8 ? 4 : 13;
    plan_ = {true, true, open, std::max(0, Round(best.q->n - n - 1 + best.m + off_)), std::max(3, Round(hold - best.m)), best.q->n, best.i, r_() < g_.feel ? 2 : 0};
}
// does a jump from here find the thing?
bool Hand::Gets(const Spot* p, int i, const Gift& t) {
    Course& c = w_.c; const Heights& a = c.Arc(c.Tempo(p->n + 1), kHolds[i]);
    for (int k = 1; k < a.n; ++k) { const num d = c.X(p->n + k) - t.x; if (d > 12) return false; if (d > -12 && std::abs(t.h - p->h - a.h[k] - 12) < 13) return true; }
    return false;
}

}  // namespace games::run_
