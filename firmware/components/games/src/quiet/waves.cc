// What comes, and when: the score of "Quiet", written in beats (waves.js of the page, where each number is explained). A wave is made from a
// seed and a grade k: 0 the first morning, 0.9 the first evening, 1.9 the most.
#include <utility>

#include "rules.h"

namespace games::quiet_ {
namespace {
constexpr int kCols = 9;                                    // places beside each other at the upper edge, 18 apart
constexpr num Col(int k) { return 8 + 18 * k; }
constexpr num Lerp(num a, num b, num k) { return a + (b - a) * k; }
template <class T, size_t N> const T& Pick(Random& r, const T (&a)[N]) { return a[Floor(r() * N)]; }

struct Wave {
    Random r; num k; int day, no; Pool& pool; Thing** list; int& n;
    int side = 1;

    void Put(num at, num go, Thing&& o) { o.at = at; o.go = go; if (n < kList) if (Thing* q = pool.New(o)) list[n++] = q; }
    void Add(num at, Thing&& o, num go0 = 1) { o.ox = o.x; o.oy = o.y; Put(at, at + go0, std::move(o)); }
    Thing Paper(num x) const { return {.kind = What::kLetter, .way = Way::kGo, .x = x, .y = -3, .dy = 1, .v = Lerp(17, 25, k), .s = 3}; }
    void Letter(num at, num x, bool mute = false) { Thing o = Paper(x); o.mute = mute; Add(at, std::move(o)); }
    // one that is meant for whoever plays: it has a red dot
    void Yours(num at, int from = 0, num go0 = 1) {
        Thing o = Paper(80 - from * 83); o.aim = Aim::kX;
        if (from) { o.aim = Aim::kY; o.y = 40; o.dx = from; o.dy = 0; o.v = Lerp(20, 28, k); }
        Add(at, std::move(o), go0);
    }
    // a hole that wanders from row to row: far enough to make one move, near enough to be reached
    int Wander(int from, int least, int most, int last) {
        int to[kCols], m = 0;
        for (int i = 0; i <= last; ++i) { const int d = std::abs(i - from); if (d >= least && d <= most) to[m++] = i; }
        return m ? to[Floor(r() * m)] : from;
    }

    // the morning after: two alarm clocks hop over the roof
    num Alarm() {
        for (int i = 0; i < 2; ++i) { const int s = i ? -side : side; Add(i * 3, {.kind = What::kClock, .way = Way::kHop, .x = 80.0 - s * 88, .y = 73, .v = 24.0 * s, .h = 34, .split = 9}); }
        return 9;
    }
    // letters: a few single ones, a flight of stairs, and the same back
    num Post() {
        auto m = [&](int c) { return Col(side > 0 ? c : kCols - 1 - c); };
        int c = 4; num b = 0;
        if (k < 0.1) {      // the first wave of all: four letters play the four notes of the card; then up the stairs, and down again
            for (int i : {0, 3, 6, 7}) Letter(b++, 8 + 16 * i);
            for (int i = 0; i < 4; ++i) { Letter(5 + i, m(2 * i)); Letter(10 + i, m(8 - 2 * i)); }
            Yours(9);
            return 15;
        }
        for (int i = 0; i < 2; ++i, ++b) { c = Wander(c, 2, 3, kCols - 1); Letter(b, Col(c)); }
        for (int i = 0; i < 7; ++i) Letter(b + i * 0.5, m(i));
        b += 4; Yours(b - 1);
        for (int i = 0; i < 7; ++i) Letter(b + i * 0.5, m(8 - i));
        b += 4; Yours(b);
        // from both sides to the middle, and from the middle to both sides
        for (int i = 0; i < 4; ++i) { Letter(b + i * 0.5, Col(i)); Letter(b + i * 0.5, Col(8 - i), true); }
        if (k > 0.9) { b += 3.5; for (int i = 0; i < 4; ++i) { Letter(b + i * 0.5, Col(3 - i)); Letter(b + i * 0.5, Col(5 + i), true); } Yours(b + 1.5); }
        return b + 3;
    }
    // bells: a curtain, a hole in it, and all of it swings
    num Bells() {
        const num v = Lerp(17, 24, k), s = Lerp(5, 10, k); const int every = k < 0.3 ? 4 : 3, rows = k < 0.3 ? 3 : k < 0.9 ? 4 : 5, wide = k < 0.2 ? 3 : 2;
        int c = Floor(r() * (kCols - wide + 1));
        for (int i = 0; i < rows; ++i) {
            for (int j = 0; j < kCols; ++j) if (j < c || j >= c + wide) Add(i * every, {.kind = What::kBell, .way = Way::kGo, .x = Col(j), .y = -4, .dy = 1, .v = v, .s = s, .f = i % 2 ? 0.5 : 0, .p = 4, .mute = j != c - 1 && j != c + wide});
            c = Wander(c, 3, 5, kCols - wide);
        }
        if (k > 0.75) for (int i = 0; i < rows - 1; ++i) Yours(i * every + 1.5);
        return rows * every;
    }
    // numbers on conveyor belts: each belt runs the other way, its holes run with it
    num Belts() {
        const int rows = k < 0.4 ? 4 : k < 0.9 ? 5 : 6; const num every = k < 0.9 ? 2.5 : 2, v = Lerp(13, 18, k), speed = Lerp(12, 22, k);
        int dir = side, m = 0;
        for (int i = 0; i < rows; ++i, dir = -dir) {
            const int hole = Floor(r() * 12);
            for (int j = 0; j < 12; ++j) {
                const int q = (j - hole + 12) % 12;
                if (q % 6 < 2) continue;
                Add(i * every, {.kind = What::kDot, .way = Way::kBelt, .x = j * 15.0 - 10, .y = -4, .v = v, .w = speed * dir, .len = 180, .n = m++ % 9 + 1, .tray = q % 6 == 3, .mute = q != 2 && q != 8});
            }
        }
        return rows * every + 2;
    }
    // the telephone: it rings twice, waits, rings twice; the sound has two holes, and they wander
    num Phone() {
        static constexpr int kAt[] = {30, 80, 130};
        const num x = Pick(r, kAt), v = Lerp(21, 24, k), half = Lerp(0.44, 0.4, k), go0 = day > 1 ? 2 : day ? 1.5 : 1; const int bars = k < 0.5 ? 3 : 4, by = no * 100 + 1;
        Add(0, {.kind = What::kPhone, .way = Way::kStill, .stay = bars * 4.0 + 1, .x = x, .y = 74, .by = by});
        // a hole that comes near the roof goes on down to it: no crumbs of sound below it
        auto hole = [&](num (&h)[2], num c) { const num lo = c - half < -2.94 ? -4 : c - half, hi = c + half > -0.2 ? 0.9 : c + half; h[0] = (lo + hi) / 2; h[1] = (hi - lo) / 2; };
        // the middle between the holes, seen from the telephone; -pi / 2 is upwards. From a telephone at the side the way is to the other side
        const num mid = -kPi / 2 + (x < 50 ? 0.42 : x > 110 ? -0.42 : 0);
        num a = (r() - 0.5) * 0.6; int s = side;
        for (int i = 0; i < bars; ++i, s = -s) {
            for (int j = 0; j < 2; ++j) {
                Thing o{.kind = What::kRing, .way = Way::kRing, .x = x, .y = 71, .v = v, .r0 = 11, .n = j, .by = by}; const num m = mid + a + s * (j ? 0.08 : -0.08);
                hole(o.holes[0], m - 0.66); hole(o.holes[1], m + 0.66);
                Add(2 + i * 4 + j - go0, std::move(o), go0);
            }
            a = std::max(-0.4, std::min(0.4, a + s * Lerp(0.4, 0.6, r())));
        }
        // and one letter in each of its pauses, when the sound has gone by; on later days it is quicker and shows itself earlier
        const int early = day > 1 ? 3 : 2;
        for (int i = 0; i < bars - 1; ++i) Yours(7 + i * 4 - early, 0, early);
        return bars * 4 + 1.5;
    }
    // windows that open in the way; each can be closed at its corner
    num Windows() {
        static constexpr struct { int w, h; } kSizes[] = {{46, 30}, {58, 26}, {38, 34}};
        const int m = k < 0.5 ? 4 : 5, every = 3;
        for (int i = 0; i < m; ++i) { const auto& z = Pick(r, kSizes); Add(i * every, {.kind = What::kWindow, .way = Way::kWindow, .aim = Aim::kXY, .stay = day > 2 ? 3 : 3.5, .w = num(z.w), .h = num(z.h), .look = i % 3}, day > 2 ? 3 : 2.5); }
        for (int i = 0; i < std::min(7.0, 2 + k * 4); ++i) Yours(2.5 + i * 2, i % 2 ? side : -side, day > 2 ? 2 : 1.5);      // letters from the side, between them
        return m * every + 3;
    }
    // the leaves of a calendar sail down, all to the same side, all to the other: one goes with them
    num Days() {
        const num v = Lerp(16, 21, k), every = k < 1.2 ? 2 : 1.5, gap = Lerp(52, 40, std::min(1.0, k * 0.8)), s = Lerp(6, 14, std::min(1.0, k * 0.8)); const int rows = k < 0.5 ? 6 : 8, first = 1 + Floor(r() * 12);
        for (int i = 0; i < rows; ++i) for (int j = -1; j < 6; ++j) {
            const num x = 80 + (j - 2 + (i % 2) * 0.5) * gap;
            if (x > -14 && x < 174) Add(i * every, {.kind = What::kDay, .way = Way::kGo, .x = x, .y = -4, .dy = 1, .v = v, .s = s, .p = 4, .n = first + i, .mute = j > 0});
        }
        return rows * every + 2;
    }
    // somebody is writing: balloons that come after the face; led to each other, they talk to each other
    num Talk() {
        const num v = std::min(21.0, Lerp(14, 20, k)); const int a = Floor(r() * 2);
        auto one = [&](num at, int i, num more = 0) { Add(at, {.kind = What::kTalk, .way = Way::kChase, .stay = 7, .x = i & 1 ? 169.0 : -9, .y = i & 2 ? 64.0 : 18, .v = v + more}); };
        one(0, a); one(1, 1 - a); one(5, a + 2, 1); one(6, 3 - a, 1);
        if (k > 0.7) { one(10, a, 2); one(11, 1 - a, 2); }
        const int last = k > 0.7 ? 17 : 13;
        for (int i = 0; i < 3 + k * 2 && 3 + i * 3 < last; ++i) Yours(3 + i * 3);
        return last;
    }
    // "reply all": a large letter opens in the middle and gives out letters in a spiral
    num All() {
        const int arms = k < 0.6 ? 2 : 3, m = k < 0.5 ? 18 : 22, by = no * 100 + 1; const num v = Lerp(18, 24, k), go0 = day > 2 ? 1.5 : 1, spin = side * Lerp(0.42, 0.33, k), a0 = r() * 6.28;
        Add(0, {.kind = What::kBox, .way = Way::kStill, .stay = 1 + m * 0.5, .x = 80, .y = 40, .by = by}, 2);
        for (int i = 0; i < m; ++i) for (int j = 0; j < arms; ++j) {
            const num a = a0 + i * spin * (k > 0.9 && i > m / 2 ? -1 : 1) + j * 2 * kPi / arms, c = std::cos(a), s = std::sin(a);
            Thing o = Paper(80 + c * 9); o.y = 40 + s * 6; o.dx = c; o.dy = s; o.v = v; o.by = by; o.mute = j > 0;
            Add(2 + i * 0.5, std::move(o), go0);
        }
        return m * 0.5 + 4.5;
    }
    // a large number hops from beat to beat and falls apart: nine, three times three, nine times one
    num Hops() {
        const num v = Lerp(20, 27, k); const int m = k < 0.4 ? 3 : 4, every = k < 1 ? 4 : 3;
        for (int i = 0; i < m; ++i) { const int s = (i % 2 ? -1 : 1) * side; Add(i * every, {.kind = What::kBig, .way = Way::kHop, .x = 80.0 - s * 90, .y = 71, .v = v * s, .h = 46, .n = 9, .split = 2 + i % 2}, day > 2 ? 1.5 : 1); }
        for (int i = 0; i < m; ++i) Yours(2.5 + i * every);
        return m * every + 5;
    }
    // the night: a few late ones, far apart, slow
    num Late() {
        int y = 2;
        for (int i = 0; i < 7; ++i) {
            const int s = i % 2 ? 1 : -1; y = Wander(y, 1, 3, 4);
            Add(i * 2.5, {.kind = What::kLate, .way = Way::kGo, .aim = i % 3 == 2 ? Aim::kY : Aim::kNone, .x = 80.0 - s * 84, .y = 11.0 + y * 14, .dx = num(s), .v = Lerp(14, 20, k), .s = 6, .f = r(), .p = 8});
        }
        return 20;
    }
};

// The first day: one of each group. The first ones teach, the last are the evening; two stay away. From the second day on the alarm clocks begin,
// then comes what was not there the day before, and others by lot.
constexpr Name kFirst[kDay][2] = {{Name::kPost}, {Name::kBells, Name::kDays}, {Name::kWindows}, {Name::kPhone, Name::kBelts}, {Name::kTalk}, {Name::kDays, Name::kBells}, {Name::kAll, Name::kHops}};
constexpr Name kEach[] = {Name::kPost, Name::kBells, Name::kDays, Name::kWindows, Name::kPhone, Name::kBelts, Name::kTalk, Name::kAll, Name::kHops};
bool Has(const Name* a, int n, Name x) { return std::find(a, a + n, x) != a + n; }
void Shuffle(Random& r, Name* a, int n) {      // draws one after the other, the rest keeps its order
    for (int i = 0; i < n; ++i) { const int j = i + Floor(r() * (n - i)); std::rotate(a + i, a + j, a + j + 1); }
}
}  // namespace

void Order(Random& r, Name (&plan)[kDay], bool first) {
    if (first) {
        for (int i = 0; i < kDay; ++i) {
            Name left[2]; int n = 0;
            for (Name x : kFirst[i]) if (x != Name::kNone && !Has(plan, i, x)) left[n++] = x;
            plan[i] = left[Floor(r() * n)];
        }
        return;
    }
    Name all[std::size(kEach)]; int n = 0;
    for (Name x : kEach) if (!Has(plan, kDay, x)) all[n++] = x;
    const int fresh = n;
    for (Name x : kEach) if (Has(plan, kDay, x)) all[n++] = x;
    Shuffle(r, all + fresh, n - fresh); Shuffle(r, all, kDay - 1);
    plan[0] = Name::kAlarm; std::copy(all, all + kDay - 1, plan + 1);
}

void SortByTime(Thing** a, int n) {      // what was before at the same time stays before
    for (int i = 1; i < n; ++i) { Thing* q = a[i]; int j = i; for (; j > 0 && a[j - 1]->at > q->at; --j) a[j] = a[j - 1]; a[j] = q; }
}

num MakeWave(Name name, uint32_t seed, int no, num k, int day, Pool& pool, Thing** list, int& n) {
    using Make = num (Wave::*)();
    static constexpr Make kMake[] = {nullptr, &Wave::Alarm, &Wave::Post, &Wave::Bells, &Wave::Belts, &Wave::Phone, &Wave::Windows, &Wave::Days, &Wave::Talk, &Wave::All, &Wave::Hops, &Wave::Late};
    Wave w{Random(seed ^ (no + 1) * 0x9e3779b1u), k, day, no, pool, list, n};
    w.side = w.r() < 0.5 ? 1 : -1;
    const num length = (w.*kMake[static_cast<int>(name)])();
    // one quiet thing in the thick of it; at night it is a star. On later days only every second wave has one, then every fourth
    static constexpr What kCalm[] = {What::kCup, What::kLeaf, What::kCat};
    const What kind = name == Name::kLate ? What::kStar : kCalm[(no + day) % 3];
    const int from = w.r() < 0.5 ? -1 : 1; const num x = 80 + from * (30 + w.r() * 26), at = Round(length * 0.42);
    if (!day || kind == What::kStar || (day < 3 ? no % 2 : no % 4 == 1)) w.Put(at, at, {.kind = kind, .x = x, .y = -6, .ox = x, .oy = -6, .dy = 1, .v = 8.5, .s = 9, .quiet = true});
    SortByTime(list, n);
    return length;
}

}  // namespace games::quiet_
