#include "visit.h"

namespace games::palace_ {
namespace {
constexpr int kRest = 5, kCatch = 21, kLift = 95, kAnswer = 660, kDir[4] = {-1, 1, -8, 8};
constexpr int kReserve = 96;      // rooms: more than ten minutes without a mistake. Only then more memory is asked for, when a door opens
// where a point of the display lies on the floor: the nearest tile
int TileAt(num x, num y) { return static_cast<int>(Clamp(std::floor((x / 2 - 8) / 18), 0, 7)) + 8 * static_cast<int>(Clamp(std::floor((y / 2 - 32) / 12), 0, 3)); }
}  // namespace

Visit::Visit(uint32_t seed_, int best) : seed(seed_), r_(seed_ ^ 0x3c6ef35fu), best_(best) {
    rooms.reserve(kReserve);
    for (int i = 0; i < 42; ++i) kinds_[i] = i % kNames;
    Shuffle(kinds_ + 1, 13); Shuffle(kinds_ + 14, 14); Shuffle(kinds_ + 28, 14);
    for (int i = 0; i < 49; ++i) types_[i] = i % 7;
    Shuffle(types_ + 3, 3); for (int i = 7; i < 49; i += 7) Shuffle(types_ + i, 6);
    Open();
}

void Visit::Step(const Hands& k) {
    outs = 0; ++t; ++s;
    Read(k);
    if (t < 2 && k.a) s = 22;      // the next try: the key that began it is still down
    switch (state) {
        case State::kGate:
            if (s == 8) Sound("flame");
            if (s == 33) Sound("door");
            if (s > 46 || (s > 4 && Some())) Enter();
            break;
        case State::kEnter:
            if (s == 8 || s == 20) Sound("step", s >> 2);
            if (s >= kScroll) { Fresh(); const int i = room().s; known[i] = true; stamp[i] = t; old = -1; To(State::kLook); }
            break;
        case State::kLook: Look(); break;
        case State::kDark: Dark(); break;
        case State::kOops: Oops(); break;
        case State::kFound: Found(); break;
        case State::kAsk: Ask(); break;
        case State::kTold: if (s > (right ? 74 : 86) || (s > 30 && Some())) Enter(); break;
        default: break;
    }
    Shine();
}

// ---- keys and point: what is new in this step
void Visit::Read(const Hands& k) {
    const bool down[4] = {k.left, k.right, k.up, k.down};
    for (int n = 0; n < 4; ++n) {
        if (down[n] && !was_[n]) { const int at = std::min(queued_, 1); queue_[at] = held_ = kDir[n]; queued_ = at + 1; held_for_ = 0; goal = -1; }
        if (!down[n] && was_[n] && held_ == kDir[n]) { held_ = 0; for (int m = 0; m < 4; ++m) if (down[m]) { held_ = kDir[m]; held_for_ = 0; } }
        was_[n] = down[n];
    }
    if (held_) ++held_for_;
    press_ = k.a && !was_a_; was_a_ = k.a;
    point = k.point; x_ = k.x; y_ = k.y;
    const bool on = k.point && k.point_down; const int h = k.point ? TileAt(k.x, k.y) : -1;
    tap_ = on && !touch_; touch_ = on;
    if (tap_ || !on) lead_ = tap_;
    if (h != hover) { hover = h; traced = false; }
}

// ---- from room to room
// the next room; it is made when the door opens
void Visit::Open() {
    const int n = static_cast<int>(rooms.size()); const Room* room = room_n < 0 ? nullptr : &rooms[room_n];
    int type = types_[n % 49], side = room ? room->side : 0, echo = -1;
    // later the way leads back into a room one knows, and its lamp only flickers
    if (n > 8 && (n % 7 == 2 || n % 7 == 5)) {
        const auto fits = [&](const Room& q) { return !q.echo && q.side != side && q.n < n - 3 && q.type != kAttic && q.type != kKitchen; };
        int c = 0; for (const Room& q : rooms) c += fits(q);
        if (c) { int k = Any(c); for (const Room& q : rooms) if (fits(q) && k-- == 0) { echo = q.n; type = q.type; break; } }
    }
    int8_t cell[2] = {0, 0}; bool placed = true; move = 0;
    if (room) {
        placed = Place(r_, rooms, type, *room, cell); const int up = placed ? cell[1] - room->cell[1] : 0;
        move = !placed ? (r_() < 0.5 ? 'u' : 'd') : n < 2 ? 'h' : up < 0 ? 'd' : up || echo >= 0 ? 'u' : 'h';
    } else cell[0] = 1 + Any(2);
    if (move && move != 'h') side ^= 1;
    const int row = move == 'h' ? room->e >> 3 : 1 + Any(2);
    if (echo >= 0) { next = rooms[echo]; next.n = n; next.echo = true; next.light = 22; next.wax = Round(next.wax * 1.15); }
    else next = MakeRoom(r_, type, n, side, row, kinds_[n % 42]);
    if (n == 1) { cell[0] = room->cell[0] + 1; cell[1] = 0; placed = true; }
    if (!placed) { const Room& q = rooms[Any(n)]; cell[0] = q.cell[0]; cell[1] = q.cell[1]; }
    next.twice = !placed; next.cell[0] = cell[0]; next.cell[1] = cell[1]; next.known = false;
}
void Visit::Enter() {
    old = state == State::kTold || state == State::kGate ? -1 : room_n; To(State::kEnter);
    room_n = static_cast<int>(rooms.size()); rooms.push_back(next);
    const Room& q = room(); const int d = q.side ? -1 : 1;
    for (int i = 0; i < 32; ++i) { known[i] = bloom[i] = false; stamp[i] = -9999; }
    me.i = me.from = q.s; me.face = me.dir = d; me.bump = me.land = 0;
    // the cat sleeps beside the thing, where she can be seen
    has_cat = q.first >= 0; cat = {};
    if (has_cat) { cat.i = q.first; for (int i : Around(q.first)) if (Free(q.map[i]) && q.At(i + 8) != '#' && i != q.s && i != q.t && !(q.cat_way.n > 1 && i == q.cat_way[1])) { cat.i = i; break; } }
    wax = full = q.wax; notes_ = 0; exit_.n = 0; how = How::kNone; Fresh();
}

// ---- the walk
void Visit::Dark() {
    ++since;
    if (room().type == kAttic && since % (4 * kBeat) == 8) Sound("thunder", since >> 7 & 1);
    // A, or a press on it: the candle is lifted. Paid once, and never with the last of it
    if (press_ || (tap_ && hover == me.i)) { if (wax <= kLift) me.land = 0; else if (me.still < kStill) { wax -= kLift; me.still = kStill - 1; } goal = -1; }
    const int b = me.still > kStill ? 3 : 1; wax -= b;
    if (wax > 0 && wax < 3 * kBeat && wax % kBeat < b) Sound("tick", wax / kBeat);
    if (wax <= 0) { if (me.hop) wax = 1; else { Lose(How::kWax); return; } }
    if (has_cat) Prowl();
    Walk(true);
    if (state == State::kDark && !me.hop && me.i == thing()) Take();
}
// the cat gets up, takes the thing and carries it off
void Visit::Prowl() {
    Cat& c = cat; const Room& q = room(); const auto go = [&](int i) { c.from = c.i; c.i = i; c.hop = 1; };
    if (c.hop && ++c.hop > 14) c.hop = 0;
    if (c.at < 0) {
        if (how != How::kNone) { c.at = 0; c.i = q.t; c.eyes = true; return; }      // after a fall she sits where she has put it
        if (s == 24) { c.eyes = true; Sound("cat"); }
        if (s == 48 && c.i != q.first) go(q.first);
        if (s == 70) { c.at = 1; c.has = true; c.since = 0; }
    } else if (c.has) {
        if (++c.since % 24 == 1 && c.at < q.cat_way.n) { const int i = q.cat_way[c.at++]; go(i); }
        if (c.at >= q.cat_way.n && !c.hop) { c.has = false; c.at = 0; }
    }
}
void Visit::Walk(bool dark) {
    if (me.bump) --me.bump;
    if (me.hop) { if (++me.hop > kHop) { me.hop = me.land = 0; Landed(dark); } return; }
    ++me.land;
    if (lead_) { const int g = hover; if (g != goal && g != me.i && (tap_ || me.land > 2)) { goal = g; queued_ = 0; } }
    const int d = Want(dark);
    if (d) { me.still = 0; traced = false; Hop(d, dark); }
    else if (++me.still == kStill && dark) for (int i : Around(me.i)) known[i] = true;
}
int Visit::Want(bool dark) {
    if (queued_) return Shift();
    if (held_ && held_for_ > kCatch && me.land >= kRest) return held_;
    if (goal >= 0) {
        if (goal == me.i) { goal = -1; return 0; }
        if (me.land < 3) return 0;
        const Path p = Route(goal, dark); if (p.n > 1) return p[1] - me.i;
        goal = -1;
    }
    if (dark || s < 37 || me.land < 2) return 0;
    // found: it goes to the door by itself
    int k = exit_.Find(me.i); if (k < 0) { exit_ = Way(room().map, me.i, room().e); return 0; }
    return ++k < exit_.n ? exit_[k] - me.i : room().side ? -1 : 1;
}
// What one knows is walked round, all the rest is taken for floor; first along the longer side
Path Visit::Route(int to, bool dark) const {
    const int dx = (to & 7) - (me.i & 7), dy = (to >> 3) - (me.i >> 3);
    const int was = me.hop || (me.land < 40 && me.still < 40 && goal == to) ? me.dir : std::abs(dx) >= std::abs(dy) ? (dx > 0) - (dx < 0) : 8 * ((dy > 0) - (dy < 0));
    return Way(room().map, me.i, to, [&](char c, int i) { return Free(c) || (dark && (!known[i] || i == to)); }, was);
}
void Visit::Hop(int d, bool dark) {
    const Room& q = room(); const int to = me.i + d; const bool inside = Around(me.i).Has(to); const char c = q.At(to);
    if (d * d < 2) me.face = d;
    me.dir = d;
    if (!dark && me.i == q.e && d == (q.side ? -1 : 1)) { Leave(); return; }
    // nobody steps into a hole one knows
    if (!inside || c == '#' || (c == 'o' && (!dark || known[to]))) { me.bump = 8; me.land = 0; goal = -1; if (inside) known[to] = true; Sound("land"); return; }
    me.from = me.i; me.i = to; me.hop = 1; ++steps_;
    if (!dark) Sound("step", steps_);
}
void Visit::Landed(bool dark) {
    const Room& q = room(); const int i = me.i; const bool first = stamp[i] < 0;
    if (dark) {
        known[i] = true; if (q.map[i] == 'o') { Lose(How::kFall); return; }
        if (first || i == thing()) Sound("note", Tune(q.type, notes_++)); else Sound("step", steps_);
        if ((q.flowers >> i & 1) && !bloom[i]) { bloom[i] = true; for (int z = 0; z < 32; ++z) if (std::abs((z & 7) - (i & 7)) < 2 && std::abs((z >> 3) - (i >> 3)) < 2) known[z] = true; }
    }
    stamp[i] = t;
}

// a wrong step, or the candle has burnt down
void Visit::Lose(How h) {
    how = h; --lights; me.still = 0;
    const int T = room().type; Sound(h == How::kWax ? "puff" : T == kKitchen ? "clang" : T == kGreenhouse ? "splash" : "dip");
    Fresh(); To(State::kOops);
}
// found: the light comes back, the door opens
void Visit::Take() {
    Sound("take", score++); rooms[room_n].known = true; cat.has = false;
    exit_ = Way(room().map, me.i, room().e); Fresh(); To(State::kFound); Open();
}
void Visit::Leave() {
    const int n = static_cast<int>(rooms.size()); if (n % 4 != 3) { Enter(); return; }
    // "where was the key?"
    const auto fits = [](const Room& q) { return !q.echo && !q.asked && !q.twice; }; const int from = n < 8 ? 0 : n - 9;
    int late = 0, pick = 0; for (int i = from; i < n - 1; ++i) late += fits(rooms[i]);
    if (late) { int k = Any(late); for (int i = from; i < n - 1; ++i) if (fits(rooms[i]) && k-- == 0) { pick = i; break; } }
    rooms[pick].asked = true; asked = rooms[pick].kind; at = n - 1; right = false; Fresh(); To(State::kAsk);
}
// the room under a point of the plan (160 x 86), a little beside it counts too
int Visit::CellAt(num x, num y) const {
    int k = -1; num low = 14;
    for (const Room& q : rooms) { const num d = std::max(std::abs(x - Plan::x - (q.cell[0] + 0.5) * Plan::w), std::abs(y - Plan::y + (q.cell[1] + 0.5) * Plan::h) * 1.2); if (!q.twice && d < low) { low = d; k = q.n; } }
    return k;
}
void Visit::Answer() {
    right = at >= 0 && rooms[at].kind == asked; won = right && lights < 3;
    if (won) ++lights;
    if (right) { Sound("flame", 1); Sound("take", score++); } else Sound("lamp-off");
    To(State::kTold);
}

// ---- the room shows itself
void Visit::Look() {
    const Room& q = room(); const int left = q.light - s, T = q.type; since = s;
    if (s == 1) Sound(T == kAttic ? "thunder" : "lamp-on", 1);
    if (s == 10) Sound("think");
    if (T != kAttic && !q.echo && left > 0 && left <= 3 * kBeat && left % kBeat == 0) Sound("tick", left / kBeat);
    if (q.pace && s % q.pace == 1 && s < q.path.n * q.pace) Sound("note", Tune(T, s / q.pace));
    // a press is answered with a nod; one on the thing itself is kept until it may go
    me.land = press_ || tap_ ? 0 : me.land + 1; if (tap_ && hover == thing()) goal = hover;
    const bool early = s > (q.n ? 26 : 60) && (queued_ > 0 || tap_ || goal >= 0);
    if (left > 0 && !early) return;
    if (early) full = wax += Round(left * 0.5);
    cut = early || T == kHall || q.echo; Sound("lamp-off"); To(State::kDark); me.still = 0; Dark();
}
// a wrong step: a candle goes out, the room is seen once more, and one stands where one was sure
void Visit::Oops() {
    const bool fell = how == How::kFall, ready = s > (fell ? 64 : 48);
    if (s == 26 && fell) Sound("puff");
    if (lights <= 0) { if (s > 58) { over = true; To(State::kEnded); Sound(score > best_ ? "best" : "over"); } return; }
    if (s == 36) Sound("lamp-on");
    if (s == 50 && fell) { std::swap(me.i, me.from); Sound("jump"); }
    if (s == 62 && fell) Sound("land", 1);
    if (s < 92 && !(ready && (queued_ || tap_))) { if (!ready) Fresh(); return; }
    me.hop = me.still = 0; me.land = 99; wax = full = Round(room().wax * 0.9); cut = true; Sound("lamp-off"); To(State::kDark);
}
void Visit::Found() {
    if (s == 18) Sound("door");
    if (s > 19) { if (press_) s = std::max(s, 37); Walk(false); }
}
void Visit::Ask() {
    if (s == 24) Sound("think", 1);
    if (s < 24) { Fresh(); return; }
    const auto go = [&](int k) { if (k >= 0 && k != at) { at = k; Sound("count", k); } };
    if (point && (tap_ || hover != saw_)) { const int k = CellAt(x_ / 2, y_ / 2); go(k); saw_ = hover; if (tap_ && k >= 0) { Answer(); return; } }
    if (queued_) {
        const int d = Shift(), cx = rooms[at].cell[0], cy = rooms[at].cell[1]; const bool h = d * d < 2; int k = -1; num low = 99;
        for (const Room& q : rooms) { const int x = q.cell[0] - cx, y = cy - q.cell[1], on = h ? x * d : y * d / 8; const num f = on + std::abs(h ? y : x) * 1.7; if (!q.twice && on > 0 && f < low) { low = f; k = q.n; } }
        go(k);
    }
    if (s > kAnswer) at = -1;
    if (press_ || at < 0) Answer();
}

// ---- the lights of the card: the three candles in the middle, all five when something is found
void Visit::Shine() {
    const num lit = state == State::kLook ? 1 : 0.55; const int g = state == State::kFound || (state == State::kTold && right) ? s : 99;
    for (int i = 0; i < 6; ++i) {
        num l = over || !i || i > lights ? 0 : lit * (i < lights ? 0.3 : state == State::kDark ? 0.12 + 0.5 * wax / full : 0.55);
        if (g < 40 && i < 5) l = std::max(l, 1 - std::abs(g / 5.0 - 1 - std::abs(i - 2)) * 0.45);
        lamps[i] = l;
    }
}

}  // namespace games::palace_
