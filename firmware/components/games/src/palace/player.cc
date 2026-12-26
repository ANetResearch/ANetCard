#include "player.h"

#include <cstring>

namespace games::palace_ {
namespace {
// span: straight pieces kept in mind; err: how often one of them is wrong; care: waits instead of guessing; pace: steps between two hops
constexpr struct { num span = 4.6, err = 0.05, care = 0.7; int pace = 16, react = 14; num recall = 0.86, early = 0.1; } G;
}  // namespace

// what stays of a look at the room: the way from here to the thing, in pieces
void Walker::Learn(num less) {
    const Room& q = v_.room(); const Me& me = v_.me; goal_ = v_.thing();
    const Path w = Way(q.map, me.i, goal_); if (!w.n) return;
    mind_[me.i] = 1;
    // a straight piece takes a third of a second to be taken in; a room one knows comes back as well as one remembers
    const num span = (q.echo ? G.span * G.recall : std::min(G.span, v_.since / 18.0)) - less + Bell() * 1.3;
    for (int i = 1, k = 0; i < w.n; ++k) {
        const int d = w[i] - w[i - 1], a = i; while (i < w.n && w[i] - w[i - 1] == d) ++i;
        bool lit = true; for (int z = a; z < i; ++z) lit = lit && seen_[w[z]];
        if (!lit) continue;
        if (r_() >= 1 / (1 + std::exp((k + 1 - span) / 0.75)) && !(i == w.n && r_() < 0.5)) continue;
        int off = 0; if (r_() < G.err * (1 + k * 0.4)) off = (r_() < 0.5 ? 1 : -1) * (d * d < 2 ? 8 : 1);
        for (int j = a; j < i; ++j) {
            const int at = w[j], z = at + off; if (z >= 0 && z < 32 && (off * off > 1 || z >> 3 == at >> 3)) mind_[z] = 1;
            for (int n : Around(at)) if (!Free(q.map[n]) && r_() < 0.8 && n + off >= 0 && n + off < 32 && !w.Has(n + off)) mind_[n + off] = -1;
        }
    }
}
// the next step as this head sees it: over tiles it believes in, over unknown ones only where it must
int Walker::Next() {
    const int me = v_.me.i; if (goal_ < 0 || goal_ == me) return 0;
    const auto over = [&](int i) { return mind_[i] > 0 ? 1 : 2.6; };
    num cost[32]; uint8_t q[256], first = 0, end = 0;      // a ring: a tile can wait in it more than once
    for (int i = 0; i < 32; ++i) { cost[i] = 1e9; if (v_.known[i]) mind_[i] = Free(v_.room().map[i]) ? 1 : -1; }      // what is lit is certain
    cost[goal_] = 0; q[end++] = goal_;
    while (first != end) { const int a = q[first++]; for (int n : Around(a)) if (mind_[n] >= 0 && cost[a] + over(a) < cost[n] - 0.01) { cost[n] = cost[a] + over(a); q[end++] = n; } }
    int best = me; num low = 1e8;
    for (int n : Around(me)) if (mind_[n] >= 0) { const num c = cost[n] + over(n) + (n - me == dir_ ? -0.2 : 0) + (n == from_ ? 0.6 : 0); if (c < low) { low = c; best = n; } }
    return best - me;
}
void Walker::Changed(State st) {
    switch (st) {
        case State::kLook:
            std::memset(mind_, 0, sizeof mind_); std::memset(seen_, 0, sizeof seen_); from_ = -1; dir_ = 0; stood_ = false;
            go_ = r_() < G.early && v_.room().type != kAttic && !v_.room().pace ? v_.room().light * (0.5 + r_() * 0.3) : 0;
            break;
        case State::kDark: if (learned_ != v_.room_n || fell_) Learn(v_.room().type == kAttic ? 1 : 0); learned_ = v_.room_n; fell_ = false; wait_ = G.react + Bell() * 4; break;
        case State::kOops: fell_ = true; std::memset(mind_, 0, sizeof mind_); break;
        case State::kAsk: wait_ = 70 + r_() * 40; pick_ = -1; break;
        default: break;
    }
}
void Walker::Walk() {
    const Me& me = v_.me; if (me.hop) return;
    if (v_.room().type == kAttic && Flash(v_.since) > 1) { std::memset(seen_, 1, sizeof seen_); if (!stood_) Learn(0.6); stood_ = true; wait_ = 16; return; }
    stood_ = false;
    if (v_.has_cat && v_.cat.eyes) goal_ = v_.thing();      // it follows the eyes
    int d = Next(); if (!d) { wait_ = 14; return; }
    const bool sure = mind_[me.i + d] > 0;
    if (!sure && me.still < kStill + 8 && r_() < G.care && v_.wax > 150) { wait_ = kStill + 14 - me.still + r_() * 14; care_ = true; return; }
    if (r_() < 0.006 + 0.012 * (4.6 / G.span - 0.6) && !care_) { const auto& o = Around(me.i); d = o[Any(o.n)] - me.i; }      // a slip of the thumb
    care_ = false; Turn(d);
    num w = G.pace + Bell() * 2.5; w += d != dir_ ? 5 + r_() * 9 : 0; w += sure ? 0 : 16;
    wait_ = std::max(11.0, w); dir_ = d; from_ = me.i;
}
// "where was the key?"
void Walker::Choose() {
    const auto& q = v_.rooms; const int n = static_cast<int>(q.size());
    if (pick_ < 0) { int at = 0; while (at < n && q[at].kind != v_.asked) ++at; pick_ = r_() < G.recall - 0.03 * (n - at) ? at : Any(n); }
    if (pick_ == v_.at) { Tap(&Hands::a); wait_ = 40; return; }
    if (++tries_ > 14) { pick_ = v_.at; tries_ = 0; return; }
    const int x = q[pick_].cell[0] - q[v_.at].cell[0], y = q[pick_].cell[1] - q[v_.at].cell[1];
    Turn(x && (r_() < 0.7 || !y) ? (x > 0 ? 1 : -1) : y > 0 ? -8 : 8); wait_ = 16 + r_() * 12;
}
Hands Walker::Step() {
    const State st = v_.state;
    if (press_ && --press_ == 0) keys_.*held_ = false;
    if (st != was_) { was_ = st; Changed(st); }
    if (st == State::kLook || (st == State::kOops && v_.s > 37)) for (int i = 0; i < 32; ++i) if (st == State::kOops || Shows(v_.room(), i, v_.s)) seen_[i] = true;
    if (press_ || --wait_ > 0) return keys_;
    if (st == State::kLook && go_ && v_.s > go_) { Learn(); if (const int d = Next()) Turn(d); wait_ = G.pace; go_ = 0; }
    if (st == State::kDark) Walk();
    if (st == State::kAsk) Choose();
    return keys_;
}

}  // namespace games::palace_
