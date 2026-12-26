#include "small/walk.h"

namespace games::small_ {
namespace {

constexpr int kHalf = 6, kFoot = 3, kReach = 8;
constexpr num kPace = 46, kSpeedUp = 330, kSlow = 480, kInAir = 250;
constexpr num kJump = 127, kRise = 330, kFall = 480, kCut = 50, kFallMax = 190;
constexpr int kKnees = 2;
constexpr num kGrace = 0.09, kEarly = 0.12;      // a jump still counts just after the edge, and just before the landing
constexpr num kWet = 0.86, kShakeFree = 0.46, kStartle = 66, kUnder = 0.42, kSit = 3.2;      // wet: a small hop for the fright, then it shakes itself
constexpr int kBack = 60, kOn = 150;             // how far a copy knows the way

// The pieces between two places: they stand in order, so they are one stretch of the list.
std::span<const Piece> Part(std::span<const Piece> s, num x0, num x1) {
    auto in = [&](const Piece& q) { return q.x < x1 && q.x + q.w > x0; };
    size_t a = 0;
    while (a < s.size() && !in(s[a])) ++a;
    size_t b = a;
    while (b < s.size() && in(s[b])) ++b;
    return s.subspan(a, b - a);
}

}  // namespace

Walk::Walk(const Day& d) : day(&d), boxes(d.boxes), boards(d.boards), puddles(d.puddles), gaps(d.gaps) {}

uint32_t Walk::Near() const {
    const num x0 = x - kBack, x1 = x + kOn;
    uint32_t m = 0;
    for (int i = 0; i < day->things.n; ++i) if (!Taken(i) && day->things[i].x < x1 && day->things[i].x > x0) m |= 1u << i;
    return m;
}
Walk Walk::Ahead(uint32_t things) const {
    Walk w = *this;
    const num x0 = x - kBack, x1 = x + kOn;
    w.boxes = Part(boxes, x0, x1); w.boards = Part(boards, x0, x1); w.puddles = Part(puddles, x0, x1); w.gaps = Part(gaps, x0, x1);
    w.gone = ~things; w.found = 0; w.out.n = 0;
    return w;
}

// What is under the feet between two heights (feet at `from`, one step later at `to`); -99: nothing
num Walk::Floor(num at, num from, num to) const {
    int best = -99;
    const num a = at + kFoot + 1, b = at - kFoot - 1, top = from + 0.01;
    for (auto& s : {boxes, boards}) for (auto& q : s) if (a > q.x && b < q.x + q.w && top >= q.h && to <= q.h && q.h > best) best = q.h;
    if (best < 0 && from >= -0.01 && to <= 0 && !GapAt(at)) best = 0;
    return best;
}

void Walk::Step(const Keys& keys) {
    out.n = 0;
    if (over) return;
    t += kStep; mode_t += kStep; land += kStep;
    // the day is over: it sits on its chair for a while
    if (mode == Mode::kSit) { vx = vh = 0; if (mode_t > kSit) { over = true; Say(Event::kOver); } return; }
    const bool a = keys.a, pressed = a && !was_a;
    was_a = a;
    early = pressed ? kEarly : std::max(0.0, early - kStep);
    const bool free = mode == Mode::kWalk || (mode == Mode::kWet && mode_t > kShakeFree);
    int dir = free ? keys.right - keys.left : 0;
    if (mode == Mode::kHome) dir = x < day->home - 11 ? 1 : 0;
    if (mode == Mode::kWet && (mode_t > kWet || dir || (free && early != 0))) mode = Mode::kWalk;

    // under: the water of a gap keeps it for a moment, then it hops out at the far side
    if (mode == Mode::kUnder) {
        vx = vh = 0;
        if (mode_t > kUnder) { mode = Mode::kHop; mode_t = 0; x = gap->x + gap->w - 5; h = -9; vh = 128; vx = 30; face = 1; ground = false; Say(Event::kHop); }
        return;
    }
    if (mode == Mode::kHop) dir = 1;

    // along the ground
    const num want = dir * kPace * (mode == Mode::kHome ? 0.8 : 1), rate = (ground ? (dir ? kSpeedUp : kSlow) : kInAir * (dir ? 1 : 0.4)) * kStep;
    if (mode != Mode::kWet) vx += std::max(-rate, std::min(rate, want - vx)); else vx *= 0.8;
    if (dir) face = dir;
    num nx = x + vx * kStep;
    nx = std::max(12.0, std::min(day->length - 12.0, nx));
    // crates stand in the way, unless the feet are nearly over them
    for (auto& b : boxes) {
        if (h >= b.h - 0.01) continue;
        if (!(nx + kHalf > b.x && nx - kHalf < b.x + b.w)) continue;
        if (h > b.h - 4 && !ground && vh <= 40) { h = b.h; vh = 0; continue; }          // the toes catch the edge
        const bool left = x < b.x + b.w / 2.0;
        nx = left ? std::min<num>(nx, b.x - kHalf) : std::max<num>(nx, b.x + b.w + kHalf);
        if ((left && vx > 0) || (!left && vx < 0)) vx = 0;
    }
    if (gap && h < -0.5 && mode != Mode::kHop) nx = std::max<num>(gap->x + 5, std::min<num>(gap->x + gap->w - 5, nx));
    const num moved = nx - x;
    x = nx;

    // up and down
    if (ground) {
        grace = kGrace;
        if (Floor(x, h, h) < -1) ground = false;
    } else grace = std::max(0.0, grace - kStep);
    if (mode == Mode::kHome && ground && h == 0 && x >= day->home - 12 && !knees && mode_t > 0.2) knees = kKnees;
    if (free && early != 0 && grace != 0 && !knees && mode == Mode::kWalk) { knees = kKnees; early = 0; }
    if (knees && --knees == 0) {
        vh = mode == Mode::kHome ? 92 : kJump; ground = false; grace = 0; rising = mode != Mode::kHome;
        Say(Event::kJump);
    }
    if (!ground) {
        if (rising && (!a || vh <= 0)) { if (!a && vh > kCut) vh = kCut; rising = false; }
        vh = std::max(-kFallMax, vh - (vh > 0 ? kRise : kFall) * kStep);
        const num to = h + vh * kStep;
        const bool chair = mode == Mode::kHome && vh <= 0 && h >= 9 && to <= 9;
        const num top = vh > 0 ? -99 : chair ? 9 : Floor(x, h, to);
        if (top > -1) {
            fell = -vh; h = top; vh = 0; ground = true; land = 0;
            Say(Event::kLand, fell);
            if (mode == Mode::kHop) { mode = Mode::kWet; mode_t = 0; }
            if (mode == Mode::kHome) { mode = Mode::kSit; mode_t = 0; x = day->home; vx = 0; face = 1; Say(Event::kHome); }
        } else h = to;
        if (const Piece* g = h < 0 && mode == Mode::kWalk ? GapAt(x) : nullptr) gap = g;
        if (gap && h < -13 && mode == Mode::kWalk) { mode = Mode::kUnder; mode_t = 0; splashes++; Say(Event::kDip); }
    }
    if (mode == Mode::kSit) return;

    // puddles
    const Piece* p = ground && h == 0 ? PuddleAt(x) : nullptr;
    if (p && wet != p && mode == Mode::kWalk) {
        wet = p; mode = Mode::kWet; mode_t = 0; splashes++; knees = 0; early = 0; vh = kStartle; ground = rising = false;
        Say(Event::kSplash, 0, nullptr, p);
    }
    if (!p && ground) wet = nullptr;

    // the feet: a step for every 7 px
    if (ground && std::abs(vx) > 6 && mode != Mode::kWet) {
        const int n = games::Floor(stride / 7);
        stride += std::abs(moved);
        if (games::Floor(stride / 7) != n) { steps++; Say(Event::kStep); }
        still = 0;
    } else if (ground) { still += kStep; if (std::abs(vx) < 6) stride = 0; }

    // small things
    for (int i = 0; i < day->things.n; ++i) {
        const Item& q = day->things[i];
        if (Taken(i) || std::abs(q.x - x) >= kReach + 5) continue;
        if (std::abs(q.h - h - 12) < 15) { gone |= 1u << i; found++; Say(Event::kTake, 0, &q); }
    }
    // from place to place
    if (x >= day->places[place].to && place < kPlaces - 1) { place++; Say(Event::kPlace); }
    if (mode == Mode::kWalk && ground && h == 0 && x > day->home - 40) { mode = Mode::kHome; mode_t = 0; was_a = true; }
}

}  // namespace games::small_
