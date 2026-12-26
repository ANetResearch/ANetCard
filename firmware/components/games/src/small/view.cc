#include "small/view.h"

namespace games::small_ {
namespace {

// a small bird, looking to the right: it sits, picks, and flies up when somebody comes
constexpr const char* kBirdSit[] = {"..kk...", ".kkkkb.", "kkkk...", ".kkk...", "..k.k.."};
constexpr const char* kBirdPick[] = {".......", ".kk....", "kkkkk..", ".kkkkb.", "..k.k.."};
constexpr const char* kBirdUp[] = {"k...k..", ".k.kk..", ".kkkkkb", "..kkk..", "......."};
constexpr const char* kBirdDown[] = {".......", "..kkk..", ".kkkkkb", ".k.kk..", "k...k.."};
constexpr uint32_t kBeak = 0xd9a066;

num Pattern(int n) { const num s = std::sin(n * 127.1 + 311.7) * 43758.5453; return s - std::floor(s); }
constexpr int RingAt(int r) { return 7 * r * (r - 1) / 2 + r - 1; }      // where the points of a ring begin

}  // namespace

View::View(const Walk& walk) : cam(std::max(0.0, walk.x - 62)), w_(walk), r_(walk.day->seed ^ 0x2f6e2b1u), shown_(walk.found) {
    for (int i = 0; i < 96; ++i) at_[i] = Pattern(i);
    for (int u = 0; u < kHills; ++u) {
        hill_[u] = Round(5 * std::sin(u * 0.041) + 3 * std::sin(u * 0.083 + 1));
        slope_[u] = Round(4 * std::sin(u * 0.063 + 2) + 2 * std::sin(u * 0.13));
    }
    for (int r = 1; r <= kRound; ++r) for (int i = 0, n = r * 7; i <= n; ++i) {
        const num t = 6.3 * i / n; auto& q = ring_[RingAt(r) + i];
        q[0] = Round(std::cos(t) * r); q[1] = Round(std::sin(t) * r);
    }
}
num View::At(int n) const { return n >= 0 && n < 96 ? at_[n] : Pattern(n); }
void View::Ring(int x, int y, int r, uint32_t c) {
    if (x + r < 0 || x - r >= VW) return;
    for (int i = RingAt(r), e = i + r * 7; i <= e; ++i) p_.Dot(x + ring_[i][0], y + ring_[i][1], c);
}

void View::Dust(int n, num x, num h, num v) {
    for (int i = 0; i < n; ++i) {
        Bit b{};
        b.x = x + (r_() - 0.5) * 8; b.y = GY - 1 - h; b.vx = (r_() - 0.5) * 34 * v; b.vy = -r_() * 16 * v; b.g = 20;
        b.life = 0.22 + r_() * 0.2; b.s = r_() < 0.5 ? 2 : 1; b.c = kDust;
        bits_.Add(b);
    }
}
void View::Drops(int n, num x, num v) {
    for (int i = 0; i < n; ++i) {
        const num a = -kPi * (0.12 + 0.76 * (i + r_() * 0.6) / n);
        Bit b{};
        b.x = x; b.y = GY - 1; b.vx = std::cos(a) * (28 + r_() * 26) * v; b.vy = std::sin(a) * (60 + r_() * 45) * v; b.g = 260;
        b.life = 0.7; b.s = r_() < 0.4 ? 2 : 1; b.c = kDrop;
        bits_.Add(b);
    }
}

void View::Update(num dt) {
    const Walk& w = w_;
    t_ += dt;
    for (auto& e : w.out) {
        const bool sea = w.gap && w.gap->place == kHarbour;
        switch (e.type) {
        case Event::kJump: Dust(4, e.x - w.face * 3, e.h, 0.8); break;
        case Event::kLand: if (e.speed > 70) Dust(std::min(7, Cut(2 + e.speed / 30)), e.x, e.h); break;
        case Event::kSplash: Drops(12, e.x); ripples_.Add({e.puddle, 0}); break;
        case Event::kDip: if (sea) Drops(16, e.x, 1.15); else Dust(10, e.x, -8, 1.7); break;
        case Event::kHop: if (sea) Drops(7, e.x, 0.8); else Dust(4, e.x, 0); break;
        case Event::kTake: {
            const Item& q = *e.thing;
            flying_.Add({q.kind, q.x - cam, static_cast<num>(GY - q.h), 0}); joy_ = 0;
            for (int i = 0; i < 6; ++i) { const num a = i * kPi / 3 + 0.4, c = std::cos(a), s = std::sin(a); bits_.Add({q.x + c * 7, GY - q.h + s * 7, c * 34, s * 34, 0, 0, 0.2, 1, kSpark}); }
            break;
        }
        default: break;
        }
    }
    for (auto& b : bits_) { b.t += dt; b.vy += b.g * dt; b.x += b.vx * dt; b.y += b.vy * dt; if (b.c == kDrop && b.y > GY) b.t = 9; }
    bits_.Keep([](const Bit& b) { return b.t < b.life; });
    for (auto& q : ripples_) q.t += dt;
    ripples_.Keep([](const Ripple& q) { return q.t < 0.9; });
    for (auto& f : flying_) { f.t += dt; if (f.t >= 0.5) { shown_++; pop_ = 0; } }
    flying_.Keep([](const Flight& f) { return f.t < 0.5; });
    pop_ += dt; joy_ += dt;
    if ((blink_ -= dt) < -0.13) blink_ = 1.6 + r_() * 3.4;
    // the camera looks ahead, without haste
    const num goal = std::max(0.0, std::min<num>(w.day->length - VW, w.x - 66 + w.face * 9 + w.vx * 0.16));
    cam += (goal - cam) * std::min(1.0, dt * 3.2);
    tail_ += (-w.vx * 0.022 - w.face * 0.2 - tail_) * std::min(1.0, dt * 9);
    lean_ += ((std::abs(w.vx) > 30 ? 1 : 0) - lean_) * std::min(1.0, dt * 8);
    // the train of the station leaves when the smiley comes near
    if (!train_ && w.x > w.day->places[kStation].from + 130) train_ = true;
    if (train_) { train_v_ = std::min(95.0, train_v_ + dt * 34); train_x_ += train_v_ * dt; }
    for (auto& q : birds_) {
        if (!q.flies && std::abs(q.x - w.x) < 30) { q.flies = true; q.vx = q.x > w.x - 6 ? 46 : -46; q.vy = -30; }
        if (q.flies && q.h < 90) { q.x += q.vx * dt; q.h -= q.vy * dt; q.vy -= 34 * dt; }
    }
    if (w.x > w.day->home - 90) lamps_ = std::min(1.4, lamps_ + dt * 0.75);
    const num door = (w.day->places[kHarbour].from - VW) * kBackPace + VW - cam * kBackPace;      // the wall of the workshop ends here; outside it rains
    const bool wet = Rain() > 0.2 && w.x - cam > door - 3 && w.mode != Mode::kUnder && w.mode != Mode::kWet;
    brolly_ += ((wet ? 1 : 0) - brolly_) * std::min(1.0, dt * 11);
}

Pen& View::Draw() {
    Pen& p = p_; const Walk& w = w_; const Day& d = *w.day; const num day = w.Progress();
    cam_ = Round(cam); l_ = Light(day);
    Sky(day);
    Far();
    for (int i = 0; i < kPlaces; ++i) {
        const int o0 = Behind(d.places[i].from), o1 = i < 4 ? Behind(d.places[i + 1].from) : 9999, first = i == 0 ? Round(-cam_ * kBackPace) : o0;
        if (first >= VW || o1 <= 0) continue;
        switch (i) {
        case kKitchen: Kitchen(first, o1); break;
        case kStation: Station(first, o1); break;
        case kWorkshop: Workshop(first, o1); break;
        case kHarbour: Harbour(first, o1); break;
        default: Cafe(first);
        }
    }
    Ground();
    Props();
    for (auto& b : d.boards) Board(b, b.x - cam_);
    for (auto& b : d.boxes) if (b.x - cam_ < VW + 4 && b.x + b.w - cam_ > -4) Crate(b, b.x - cam_);
    for (int i = 0; i < d.things.n; ++i) {
        const Item& q = d.things[i]; const int x = q.x - cam_;
        if (w.Taken(i) || x < -10 || x > VW + 10) continue;
        Thing(p, q.kind, x, GY - q.h + Round(std::sin(t_ * 2.4 + q.x) * 1.2));
        const num g = Mod(t_ * 0.45 + At(i), 1);                    // now and then a light runs over it
        if (g < 0.06) p.Dot(x - 4 + Floor(g * 130), GY - q.h - 5, 0xffffff);
    }
    FlyBirds();
    Friend();
    if (brolly_ > 0.06) Umbrella(Round(w.x - cam_), GY - Round(w.h) + (w.land < 0.09 && w.fell > 70 ? 2 : 0), brolly_, w.face);
    Figure();
    Front(Rain());
    Counter();
    return p;
}

// ---- sky ----
void View::Sky(num day) {
    Pen& p = p_; const Tones& L = l_;
    for (int i = 0; i < 9; ++i) {
        const num t = i / 8.0; const uint32_t c = t < 0.55 ? Mix(L.top, L.mid, t / 0.55) : Mix(L.mid, L.low, (t - 0.55) / 0.45);
        p.Rect(0, i * 8, VW, 8, c);
        if (i) for (int x = 0; x < VW; x += 2) p.Dot(x, i * 8 - 1, c);
    }
    // the sun goes over the day; behind the rain it is a pale spot; then the moon
    const num s = (day + 0.02) / 0.9;
    if (s < 1.02) {
        const int x = Round(20 + s * 122), y = Round(57 - std::sin(std::min(1.0, s) * kPi) * 43); const num wet = std::max(0.0, 1 - std::abs(day - 0.69) / 0.08);
        const uint32_t c = Mix(Mix(L.shine, 0xffffff, 0.35), L.mid, wet * 0.75);
        if (wet == 0) p.Disc(x, y, 10.5, Mix(L.low, c, 0.3));
        p.Disc(x, y, 7.5, c);
    }
    if (day > 0.84) {
        const num k = std::min(1.0, (day - 0.84) / 0.1); const int y = Round(44 - k * 31);
        p.Disc(kMoon, y, 6, Mix(L.mid, 0xfbf3e6, k)); p.Disc(kMoon - 3, y - 1, 5, Mix(L.top, L.mid, y / 60.0));
        for (int i = 0; i < 16; ++i) { const num on = k * 1.6 - At(i + 3) - Mod(At(i) + t_ * 0.35, 1) * 0.25; if (on > 0) p.Dot(4 + At(i + 40) * 152, 3 + At(i + 80) * 34, Mix(L.top, 0xffffff, std::min(0.85, on))); }
    }
}

// hills, roofs, the sea with its lighthouse: always the same tone, a little darker than the sky
void View::Far() {
    Pen& p = p_; const Tones& L = l_; const Day& d = *w_.day;
    const int off = Round(cam_ * kFarPace), last = Round((d.home - kRest) * kFarPace);
    // from where to where one looks out on the sea
    const int sea0 = Round((d.places[kHarbour].from - VW) * kFarPace) + 40, sea1 = Round((d.places[kCafe].from - VW) * kFarPace) + 120;
    auto sea = [&](int u) { return (u > sea0 && u < sea1) || (u > last + 26 && u < 9999); };
    const uint32_t c = L.far, c2 = Mix(L.far, L.low, 0.35);
    for (int x = 0; x < VW; ++x) {
        const int u = x + off;
        if (sea(u)) { p.Rect(x, GY - 16, 1, 20, c2); continue; }
        const int i = std::min(u, kHills - 1);      // no day is longer
        p.Rect(x, GY - 13 - hill_[i], 1, 30, c2);
        p.Rect(x, GY - 7 - slope_[i], 1, 20, c);
    }
    // roofs beyond the hills
    for (int i = 0; i < 34; ++i) {
        const int u = 6 + i * 24 + Round(At(i) * 9), x = u - off;
        if (x < -20 || x > VW || sea(u) || sea(u + 14)) continue;
        const int w = 9 + Round(At(i + 9) * 7), h = 9 + Round(At(i + 5) * 8), y = GY - 9 - h;
        p.Rect(x, y, w, h + 9, c);
        for (int k = 0; 2 * k <= w; ++k) p.Rect(x + k - 1, y - 1 - Floor(k * 0.7), w + 2 - 2 * k, 1, c);
        if (At(i + 2) < 0.5) p.Rect(x + w - 4, y - 7, 2, 5, c);
        p.Rect(x + 2, y + 3, 2, 2, L.warm > At(i + 30) * 0.9 + 0.08 ? L.lamp : c2);
        if (w > 11) p.Rect(x + w - 5, y + 3, 2, 2, L.warm > At(i + 31) * 0.9 + 0.08 ? L.lamp : c2);
    }
    // the lighthouse
    for (int u : {sea0 + 74, last + 140}) {
        const int lx = u - off;
        if (lx < -40 || lx > VW + 40) continue;
        p.Rect(lx - 11, GY - 18, 26, 3, c); p.Rect(lx - 6, GY - 20, 14, 3, c);
        for (int j = 0; j < 22; ++j) { const int k = j > 10 ? 3 : 2; p.Rect(lx - k + 1, GY - 41 + j, 2 * k, 1, (j >> 2) % 3 == 1 ? c2 : c); }
        const num turn = Mod(t_ * 0.24, 1); const bool on = turn < 0.24;
        p.Rect(lx - 1, GY - 45, 4, 4, on ? 0xfff4dc : L.lamp); p.Rect(lx - 2, GY - 46, 6, 1, c);
        if (on) { const int s = turn < 0.12 ? -1 : 1; const uint32_t sky = Mix(L.mid, L.top, 0.2); for (int k = 4; k < 34; ++k) p.Rect(lx + 1 + s * k, GY - 43 - (k >> 3), 1, 1 + 2 * (k >> 3), Mix(sky, 0xfff4dc, 0.3 * (1 - k / 36.0))); }
        for (int i = 0; i < 9; ++i) p.Rect(lx - 40 + i * 9 + Round(std::sin(t_ + i) * 2), GY - 14 + (i * 5) % 7, 4, 1, c);
    }
}

// ---- the ground ----
void View::Ground() {
    Pen& p = p_; const Tones& L = l_; const Day& d = *w_.day; const int cam = cam_;
    p.Rect(0, GY, VW, VH - GY, L.ground);
    const uint32_t joint = Mix(L.ground3, L.ground, 0.5);
    for (int i = 0; i < kPlaces; ++i) {
        const int x0 = std::max(0, d.places[i].from - cam), x1 = std::min(VW, (i < 4 ? d.places[i + 1].from : 1000000) - cam);
        for (int x = x0; x < x1; ++x) {
            const int u = x + cam;
            switch (i) {
            case kKitchen: { const int k = u % 58; if (k == 0) p.Rect(x, GY + 4, 1, 12, L.ground2); if (k > 25 && k < 33) p.Dot(x, GY + 8, L.ground3); p.Dot(x, GY + 3, L.ground2); break; }
            case kStation: if (u % 10 < 6) p.Dot(x, GY + 3, L.ground3); if (u % 24 == 0) p.Rect(x, GY + 6, 1, 10, L.ground2); p.Dot(x, GY + 6, L.ground2); break;
            case kWorkshop: if (u % 31 == 0) p.Rect(x, GY + 2, 1, 14, L.ground2); if ((u * 7) % 31 < 9) p.Dot(x, GY + 5 + (u / 31 * 5) % 9, L.ground2); break;
            case kHarbour: if (u % 19 == 0) p.Rect(x, GY + 2, 1, 6, L.ground2); if ((u + 9) % 19 == 0) p.Rect(x, GY + 9, 1, 7, L.ground2); p.Dot(x, GY + 8, L.ground2); if ((u * 5 + u / 19) % 23 < 2) p.Dot(x, GY + 4, L.ground3); break;
            default: { const int j = u % 8, k = (u + 4) % 8; if (j == 0) p.Dot(x, GY + 3, L.ground2); if (j > 1 && j < 6) p.Dot(x, GY + 2, L.ground3); if (k == 0) p.Rect(x, GY + 6, 1, 2, L.ground2); if (k > 2 && k < 6) p.Dot(x, GY + 5, joint); }
            }
        }
    }
    p.Rect(0, GY, VW, 1, L.edge); p.Rect(0, GY + 1, VW, 1, Mix(L.edge, L.ground, 0.55));
    for (auto& g : d.gaps) {
        const int x = g.x - cam;
        if (x > VW || x + g.w < 0) continue;
        const bool wet = g.place == kHarbour;
        p.Rect(x, GY, g.w, 16, wet ? Mix(L.back, L.far, 0.4) : L.ground2);
        if (wet) {
            for (int j = 0; j < 3; ++j) { const int s = j * 3 + Round(std::sin(t_ * 1.7 + j) * 1.5) + 70; for (int i = 0; i < g.w; i += 7) p.Rect(x + (i + s) % (g.w - 3), GY + 6 + j * 3, 4, 1, L.low); }
            p.Rect(x, GY, g.w, 4, Mix(L.back, L.far, 0.75));
        } else {
            p.Rect(x, GY, g.w, 2, L.far); p.Rect(x, GY + 11, g.w, 1, L.ground3); p.Rect(x, GY + 14, g.w, 2, Mix(L.ground2, L.low, 0.12));
            for (int i = 2; i < g.w; i += 6) p.Rect(x + i, GY + 12, 3, 2, L.ground);
        }
        p.Rect(x - 1, GY, 1, 16, L.ground3); p.Rect(x + g.w, GY, 1, 16, L.ground3);
    }
    for (auto& q : d.puddles) {
        const int x = q.x - cam;
        if (x > VW || x + q.w < 0) continue;
        const bool milk = q.place == kKitchen;
        const uint32_t a = milk ? 0xffffff : Mix(L.edge, 0xffffff, 0.45), b = milk ? 0xe6ddd8 : Mix(L.mid, L.edge, 0.5), c = Mix(b, L.ground, 0.4);
        p.Rect(x, GY, q.w, 1, L.ground2); p.Rect(x - 1, GY + 1, q.w + 2, 3, b); p.Rect(x + 1, GY + 4, q.w - 2, 1, c); p.Rect(x + 4, GY + 5, q.w - 8, 1, Mix(c, L.ground, 0.55));
        p.Rect(x, GY + 1, q.w, 1, a);
        p.Rect(x + 2 + Round((std::sin(t_ * 1.3 + q.x) + 1) * (q.w - 10) / 2), GY + 3, 5, 1, a);
    }
    for (auto& q : ripples_) { const num k = q.t / 0.9, x = q.p->x + q.p->w / 2.0 - cam, r = 4 + k * 14; p.Rect(x - r, GY + 1, 4, 1, L.shine); p.Rect(x + r - 4, GY + 1, 4, 1, L.shine); }
}

// what stands at the wayside: behind the smiley, in the way of nobody
void View::Props() {
    Pen& p = p_; const Tones& L = l_; const Day& day = *w_.day; const uint32_t c = L.near2, d = L.near;
    // f(x on the picture, x of the day), at the first place from k on where a px before and b px behind are free
    auto put = [&](int place, num k, int a, int b, auto f) {
        const Stretch& q = day.places[place]; const int x = Round(q.from + (q.to - q.from) * k);
        if (x - cam_ >= VW + 40 || x + 8 * 13 - cam_ <= -40) return;
        for (int i = 0; i < 9; ++i) {
            const int u = x + i * 13;
            auto clear = [&](auto& list) { for (const Piece& s : list) if (s.x < u + b && s.x + s.w > u - a) return false; return true; };
            if (!(clear(day.boxes) && clear(day.gaps) && clear(day.boards) && clear(day.puddles))) continue;
            const int s = u - cam_;
            if (s > -40 && s < VW + 40) f(s, u);
            return;
        }
    };
    // kitchen: a kettle that steams, a bottle of milk, a rolling pin in a jar
    put(kKitchen, 0.12, 4, 24, [&](int x, int) {
        for (int j = 0; j < 14; ++j) { const int k = Round(8 - std::abs(j - 9) * 0.45); p.Rect(x + 9 - k, GY - 14 + j, 2 * k, 1, d); }
        p.Rect(x + 6, GY - 16, 6, 2, d); p.Rect(x + 8, GY - 18, 2, 2, d); p.Line(x + 16, GY - 8, x + 21, GY - 13, d, 2); p.Ring(x + 9, GY - 15, 6, d, 3.3, 6.1); p.Rect(x + 4, GY - 10, 1, 6, L.back2);
        for (int k = 0; k < 7; ++k) { const num s = Mod(t_ * 0.5 + k / 7.0, 1); if (s < 0.9) p.Rect(x + 21 + Round(std::sin(t_ * 2 + k) * 2 * s + s * 3), GY - 15 - Round(s * 22), s > 0.5 ? 2 : 1, 1, Mix(L.back2, L.shine, 0.6 * (1 - s))); }
    });
    put(kKitchen, 0.42, 3, 12, [&](int x, int) { p.Rect(x, GY - 15, 8, 15, L.back2); p.Rect(x + 2, GY - 20, 4, 5, L.back2); p.Rect(x + 1, GY - 21, 6, 2, d); p.Rect(x + 1, GY - 13, 1, 10, L.shine); p.Rect(x, GY - 9, 8, 9, Mix(L.shine, L.back2, 0.25)); });
    put(kKitchen, 0.72, 3, 16, [&](int x, int) { p.Rect(x, GY - 11, 12, 11, d); p.Rect(x + 1, GY - 12, 10, 1, c); p.Rect(x + 3, GY - 23, 2, 12, c); p.Rect(x + 7, GY - 21, 2, 10, d); p.Disc(x + 8, GY - 23, 2, d); p.Rect(x + 2, GY - 25, 4, 3, c); p.Rect(x + 2, GY - 8, 1, 6, c); });
    // station: a bench, a lamp
    put(kStation, 0.16, 2, 32, [&](int x, int u) { p.Rect(x, GY - 9, 30, 2, d); p.Rect(x, GY - 17, 30, 2, d); p.Rect(x, GY - 13, 30, 2, d); p.Rect(x + 3, GY - 17, 2, 17, d); p.Rect(x + 25, GY - 17, 2, 17, d); SitBird(0, u + 21, 17, d); });
    put(kStation, 0.62, 3, 8, [&](int x, int) { p.Rect(x + 2, GY - 44, 2, 44, d); p.Rect(x, GY - 3, 6, 3, d); p.Rect(x - 2, GY - 49, 10, 2, d); p.Rect(x, GY - 47, 6, 5, L.lamp); p.Rect(x - 1, GY - 42, 8, 1, d); });
    // workshop: the blue bicycle, a drum
    put(kWorkshop, 0.3, 2, 40, [&](int x, int) {
        const uint32_t u = 0x5d7f9e; const int y = GY - 9;
        for (int k : {9, 30}) { Ring(x + k, y, 8, d); Ring(x + k, y, 7, d); p.Disc(x + k, y, 1, d); p.Line(x + k - 6, y - 3, x + k + 6, y + 3, c); p.Line(x + k, y - 7, x + k, y + 7, c); }
        p.Line(x + 9, y, x + 18, y, u); p.Line(x + 9, y, x + 15, y - 11, u); p.Line(x + 15, y - 11, x + 27, y - 11, u); p.Line(x + 15, y - 10, x + 27, y - 10, u); p.Line(x + 18, y, x + 27, y - 11, u);
        p.Line(x + 19, y, x + 28, y - 11, u); p.Line(x + 15, y - 11, x + 18, y, u); p.Line(x + 30, y, x + 26, y - 15, u); p.Rect(x + 12, y - 14, 7, 2, d); p.Rect(x + 25, y - 17, 6, 2, d); p.Disc(x + 18, y, 2, d);
    });
    put(kWorkshop, 0.7, 3, 14, [&](int x, int) { p.Rect(x, GY - 17, 13, 17, d); p.Rect(x, GY - 14, 13, 1, c); p.Rect(x, GY - 5, 13, 1, c); p.Rect(x + 1, GY - 18, 11, 1, c); });
    // harbour: bollards, pots
    for (num k : {0.1, 0.55, 0.9}) put(kHarbour, k, 2, 9, [&](int x, int u) { p.Rect(x + 1, GY - 7, 5, 7, d); p.Rect(x, GY - 10, 7, 3, d); p.Rect(x + 1, GY - 9, 3, 1, c); if (k > 0.5) SitBird(k, u + 3, 10, Mix(L.shine, L.back, 0.12)); });
    put(kHarbour, 0.34, 2, 22, [&](int x, int) {
        static constexpr int at[3][2] = {{0, 0}, {11, 0}, {5, 8}};
        for (auto& [a, b] : at) { p.Rect(x + a, GY - 8 - b, 10, 8, c); p.Box(x + a, GY - 8 - b, 10, 8, d); p.Line(x + a, GY - 8 - b, x + a + 9, GY - 1 - b, d); p.Line(x + a + 9, GY - 8 - b, x + a, GY - 1 - b, d); }
    });
    // cafe: a tree in a tub, a board with the cakes of the day
    put(kCafe, 0.08, 3, 18, [&](int x, int) { p.Rect(x + 2, GY - 9, 11, 9, d); p.Rect(x + 1, GY - 10, 13, 2, d); p.Rect(x + 7, GY - 20, 1, 10, d); p.Disc(x + 7, GY - 27, 8, d); p.Disc(x + 4, GY - 24, 5, d); p.Disc(x + 4, GY - 31, 3, c); p.Disc(x + 10, GY - 28, 2, c); });
    put(kCafe, 0.36, 3, 14, [&](int x, int) { p.Rect(x, GY - 17, 11, 15, d); p.Box(x, GY - 17, 11, 15, c); p.Line(x, GY - 2, x - 2, GY - 1, d); p.Line(x + 10, GY - 2, x + 12, GY - 1, d); for (int j : {3, 6, 9}) p.Rect(x + 2, GY - 17 + j, 4 + j % 4, 1, L.back2); });
}

// name: which one; x, h: where it sits when nobody has come yet
void View::SitBird(num name, int x, int h, uint32_t c) {
    const Bird* q = nullptr;
    for (auto& b : birds_) if (b.name == name) q = &b;
    if (!q) { birds_.Add({name, static_cast<num>(x), static_cast<num>(h), 0, 0, c, false}); q = birds_.end() - 1; }
    if (q->flies) return;                     // on its way: drawn above everything (FlyBirds)
    const num t = t_ + name * 7;
    p_.Draw(Mod(t, 2.9) < 0.5 && Cut(t * 7) % 2 ? kBirdPick : kBirdSit, Round(q->x - cam_) - 3, GY - q->h - 5, {{'k', c}, {'b', kBeak}}, Mod(t, 7) > 3.6);
}
void View::FlyBirds() {
    for (auto& q : birds_) if (q.flies && q.h < 90) p_.Draw(Cut(t_ * 9) % 2 ? kBirdUp : kBirdDown, Round(q.x - cam_) - 3, Round(GY - q.h - 5), {{'k', q.c}, {'b', kBeak}}, q.vx < 0);
}

// crates: each place has its own, all of 16 x 13; two on top of each other make a step
void View::Crate(const Piece& b, int x) {
    Pen& p = p_; const Tones& L = l_;
    const uint32_t c = L.near, l = Mix(L.near, L.low, 0.28), m = Mix(L.near, L.low, 0.14);
    for (int k = 0; k * 13 < b.h; ++k) {
        const int y = GY - b.h + k * 13;
        p.Rect(x, y, 16, 13, c);
        switch (b.place) {
        case kKitchen: p.Rect(x + 2, y + 4, 12, 6, m); p.Rect(x + 5, y + 6, 6, 2, l); p.Rect(x, y + 2, 16, 1, l); break;                       // a tin
        case kStation:                                                                                                                       // a suitcase
            p.Rect(x + 3, y + 2, 1, 11, l); p.Rect(x + 12, y + 2, 1, 11, l); p.Rect(x + 6, y + 5, 4, 2, m); p.Rect(x, y + 2, 16, 1, m);
            if (k == 0) { p.Rect(x + 6, y - 2, 4, 1, c); p.Dot(x + 5, y - 1, c); p.Dot(x + 10, y - 1, c); }
            break;
        case kWorkshop: p.Box(x + 1, y + 2, 14, 10, l); p.Line(x + 2, y + 3, x + 13, y + 10, m); p.Line(x + 13, y + 3, x + 2, y + 10, m); break;      // a crate
        case kHarbour: for (int j : {3, 6, 9}) p.Rect(x + 1, y + j, 14, 2, m); p.Rect(x + 3, y + 2, 1, 10, l); p.Rect(x + 12, y + 2, 1, 10, l); break;      // slats
        default:                                                                                                                             // a box of plants
            p.Rect(x, y + 4, 16, 1, l); for (int j : {2, 7, 12}) p.Rect(x + j, y + 5, 1, 8, m);
            if (k == 0) for (int j : {1, 4, 7, 10, 13}) { p.Dot(x + j, y - 1, c); p.Dot(x + j + 1, y - 2, c); }
        }
        p.Rect(x, y, 16, 1, k == 0 ? L.edge : l);
    }
}
// a board to stand on, and what holds it
void View::Board(const Piece& b, int x) {
    if (x > VW || x + b.w < 0) return;
    Pen& p = p_; const Tones& L = l_; const int y = GY - b.h; const uint32_t m = Mix(L.near, L.back, 0.45);
    if (b.place == kHarbour) { const num mid = x + b.w / 2.0; p.Line(x + 4, y, mid, y - 26, m); p.Line(x + b.w - 5, y, mid, y - 26, m); p.Rect(mid, 0, 1, y - 26, m); }
    else for (int u : {5, b.w - 8}) { p.Rect(x + u, y + 3, 2, b.h - 3, m); p.Line(x + u, y + 14, x + u + (u < 9 ? 7 : -6), y + 3, m); }
    p.Rect(x, y, b.w, 3, L.near); p.Rect(x, y, b.w, 1, L.edge); p.Rect(x, y + 3, b.w, 1, Mix(L.back, 0, 0.3));
}

// ---- the smiley and its friend ----
// the terrace at the end of the day: a rail, a table for two, a string of lamps that go on when the smiley comes
void View::Friend() {
    Pen& p = p_; const Tones& L = l_; const Walk& w = w_; const int x = w.day->home - cam_;
    if (x > VW + 60) return;
    const num lit = std::min(1.0, lamps_);
    const uint32_t d = Mix(L.near, L.lamp, 0.16 * lit), top = Mix(L.near, L.lamp, 0.2 + 0.5 * lit), rail = Mix(L.near2, L.lamp, 0.06 * lit);
    // the rail of the quay
    p.Rect(x - 24, GY - 15, 150, 1, rail); p.Rect(x - 24, GY - 8, 150, 1, rail); for (int u = -24; u < 126; u += 15) p.Rect(x + u, GY - 17, 2, 17, rail);
    // two posts and the string between them
    const int a = x - 21, b = x + 94;
    for (int q : {a, b}) { p.Rect(q, 13, 2, GY - 13, L.near); p.Rect(q - 1, GY - 3, 4, 3, L.near); }
    auto hang = [](num u) { return Round(15 + 34 * (u - u * u)); };
    for (int u = 0; u < b - a; ++u) p.Dot(a + 1 + u, hang(static_cast<num>(u) / (b - a)), L.near);
    for (int i = 0; i < 11; ++i) {
        const num u = (i + 0.5) / 11; const int q = Round(a + 1 + u * (b - a)), y = hang(u) + 1; const bool on = lamps_ * 1.05 > u;
        if (on) { const uint32_t h = Mix(Mix(L.top, L.mid, y / 50.0), 0xffe2b0, 0.32); p.Rect(q - 2, y, 6, 2, h); p.Rect(q - 1, y - 1, 4, 4, h); }
        p.Rect(q, y, 2, 2, on ? 0xffefcf : rail);
    }
    auto chair = [&](int u, int back) { p.Rect(u - 7, GY - 9, 14, 2, d); p.Rect(u - 7, GY - 9, 14, 1, top); p.Rect(u - 6, GY - 7, 1, 7, d); p.Rect(u + 5, GY - 7, 1, 7, d); p.Rect(u + back, GY - 23, 2, 23, d); p.Rect(u + back, GY - 23, 2, 1, top); };
    chair(x, -8); chair(x + 58, 6);
    // the table: a cup, a candle, the loaf
    const int m = x + 29;
    if (lit > 0.3) { const uint32_t g = Mix(L.far, L.low, 0.3); p.Disc(m, GY - 24, 9, Mix(g, 0xffb870, 0.1 * lit)); p.Disc(m, GY - 24, 6, Mix(g, 0xffb870, 0.26 * lit)); }
    p.Rect(m - 17, GY - 14, 35, 2, d); p.Rect(m - 17, GY - 14, 35, 1, top); p.Rect(m, GY - 12, 2, 10, d); p.Rect(m - 6, GY - 2, 14, 2, d);
    Thing(p, kCup, m - 11, GY - 19); Thing(p, kLoaf, m + 11, GY - 19); Thing(p, kCandle, m, GY - 20);
    const bool waits = w.x > w.day->home - 110 && w.mode != Mode::kSit;
    const int hop = waits ? std::max(0, Round(std::sin(t_ * 7) * 1.4)) : 0;
    Face o;
    o.face = -1; o.pose = Pose::kSit; o.line = 0xc9c3c7; o.leg = Round(std::sin(t_ * 3)); o.eyes = Mod(t_, 3.4) < 0.13 ? Eyes::kShut : Eyes::kOpen; o.mouth = waits ? Mouth::kOpen : Mouth::kSmile;
    Smiley(p, x + 58, GY - 9 - hop + 5, o);
}

void View::Figure() {
    const Walk& w = w_; const num s = w.still;
    num x = w.x - cam_; int y = GY - Round(w.h);
    const Mouth glad = joy_ < 0.5 ? Mouth::kOpen : Mouth::kSmile;
    Face o;
    o.face = w.face; o.tail = std::max(-1.0, std::min(1.0, tail_)); o.eyes = blink_ < 0 ? Eyes::kShut : Eyes::kOpen;
    if (w.mode == Mode::kUnder) { o.eyes = Eyes::kTight; o.mouth = Mouth::kO; o.pose = Pose::kFall; }
    else if (w.mode == Mode::kWet) {
        if (w.ground) x += Round(std::sin(w.mode_t * 34) * 1.5);
        o.eyes = Eyes::kTight; o.mouth = w.ground ? Mouth::kFlat : Mouth::kO; o.pose = w.ground ? Pose::kStand : Pose::kJump; o.squash = w.ground && w.land < 0.06 ? 1 : 0;
    } else if (w.mode == Mode::kSit) { y += 5; o.face = 1; o.pose = Pose::kSit; o.leg = Round(std::sin(t_ * 3.4)); o.mouth = Mouth::kOpen; }
    else if (!w.ground) {
        const bool up = w.vh > 25;
        o.pose = up ? Pose::kJump : Pose::kFall; o.squash = w.vh > 60 ? -1 : 0; o.mouth = joy_ >= 0.5 && w.vh < -90 ? Mouth::kO : glad; o.look[1] = up ? -1 : 1;
    } else if (w.knees) o.squash = 2;
    else if (w.land < 0.11 && w.fell > 70) { o.squash = w.land < 0.055 ? 3 : 1; o.mouth = glad; }
    else if (std::abs(w.vx) > 6) { o.frame = Floor(w.stride / 14 * 8) & 7; o.lean = lean_ > 0.6 ? w.face : 0; o.mouth = glad; }
    // standing: it looks about, taps with a foot, and at last waves to whoever looks on
    else if (s > 5 && Mod(s, 7) > 5) { o.front = true; o.pose = Pose::kWave; o.leg = Cut(s * 5) % 2 ? 3 : 0; o.mouth = Mouth::kOpen; }
    else {
        const num q = Mod(s, 4);
        o.look[0] = s <= 1.6 ? 0 : q < 0.8 ? 1 : q < 1.6 ? -1 : 0;
        o.leg = s > 2.4 && q > 2.4 && std::sin(s * 12) > 0 ? 1 : 0;
    }
    Smiley(p_, x, y, o);
}

// ---- in front ----
num View::Rain() const {
    const Stretch& q = w_.day->places[kHarbour]; const num x = w_.x;
    return std::max(0.0, std::min(1.0, std::min((x - q.from + 70) / 90, (q.to - 60 - x) / 110)));
}
// the umbrella: it goes up when the rain begins
void View::Umbrella(int x, int y, num k, int dir) {
    Pen& p = p_; constexpr uint32_t c = 0x8d3751, l = 0xb4576f, i = 0x1c1b1f; const int w = Round(3 + 7 * k), h = Round(9 - 3 * k);
    x += dir * 2;
    p.Rect(x, y - 24, 1, 6, 0xe9e4df);
    for (int j = 0; j < h; ++j) {
        const num s = static_cast<num>(h - 1 - j) / h; const int q = Round(w * std::sqrt(1 - s * s)), yy = y - 24 - h + j;
        p.Rect(x - q - 1, yy, 2 * q + 3, 1, i); p.Rect(x - q, yy, 2 * q + 1, 1, c);
        if (k > 0.5 && q > 3) p.Rect(x - Round(q * 0.35), yy, Round(q * 0.7) + 1, 1, l);
    }
    p.Rect(x, y - 26 - h, 1, 2, i);
}
void View::Front(num rain) {
    Pen& p = p_; const Tones& L = l_; const Walk& w = w_;
    if (rain > 0) {
        // it rains outside: from the wall of the workshop to the first house
        const int x0 = Behind(w.day->places[kHarbour].from) + 1, x1 = Behind(w.day->places[kCafe].from) - 1, n = Round(rain * 54);
        const uint32_t c = Mix(L.low, 0xffffff, 0.4), c2 = Mix(L.mid, L.low, 0.6); const num sx = w.x - cam_, sy = GY - w.h;
        for (int i = 0; i < n; ++i) {
            const num v = 165 + At(i) * 60; const int y = Floor(Mod(At(i + 7) * 100 + t_ * v, 100)) - 12;
            const int x = Floor(Mod(Mod(At(i + 13) * 220 - y * 0.5 - cam * (0.9 + At(i) * 0.3), 180) + 180, 180)) - 10;
            if (x < x0 || x > x1 || (std::abs(x - sx) < 13 && y > sy - 34 && y < sy)) continue;         // it stays dry under its umbrella
            if (y < GY - 2) for (int k = 0, len = i & 1 ? 6 : 4; k < len; ++k) { if (y + k < GY) p.Dot(x - (k >> 1), y + k, i & 1 ? c : c2); }
            else if (y < GY + 5) { p.Dot(x - 2, GY - 2, c); p.Dot(x + 1, GY - 2, c); p.Dot(x, GY - 1, c); }
        }
    }
    for (auto& b : bits_) p.Rect(Round(b.x - cam_), Round(b.y), b.s, b.s, b.c == kDrop ? L.shine : b.c == kSpark ? 0xffffff : Mix(L.shine, L.back, 0.25 + 0.5 * (b.t / b.life)));
}
// the counter at the upper right; what has been found flies there
void View::Counter() {
    for (auto& f : flying_) { const num k = std::min(1.0, f.t / 0.5), e = k * k * (3 - 2 * k); Thing(p_, f.kind, Round(f.x + (VW - 17 - f.x) * e), Round(f.y - std::sin(k * kPi) * 12 + (10 - f.y) * e)); }
    if (shown_) Number(p_, shown_, VW - 12 - ((shown_ > 9 ? 2 : 1) * 5 - 1), 7 - (pop_ < 0.16 ? 1 : 0), 0x1c1b1f, 0xfbf9f6);
}

}  // namespace games::small_
