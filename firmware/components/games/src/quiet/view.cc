#include "view.h"

namespace games::quiet_ {
namespace {
constexpr Colors With(Colors c, std::initializer_list<std::pair<int, uint32_t>> l) { for (auto& p : l) c[p.first] = p.second; return c; }
constexpr Colors kWarm = With(kPlain, {{1, 0xfff1d8}, {2, 0xb87a45}}), kPale = With(kPlain, {{3, kPaper}});      // paper that wants nothing any more; the mouse with its key up
constexpr num kMoonX = 13, kMoonY = 12, kMoonR = 6.4;
// quiet things: the drawings of "Small things" in the light of honey
constexpr Inks kQuietInks{{'W', kPaper}, {'k', kBlack}, {'b', 0xe2a862}, {'r', 0xecb36a}, {'f', kPlain[6]}}, kLeafInks{{'W', kPaper}, {'b', 0xb87a45}, {'r', 0xe9b066}};
constexpr const char* kStarRows[] = {".....WWW.....", "....WrrrW....", "....WrrrW....", ".WWWWrrrWWWW.", "WrrrrrrrrrrrW", "WrrrrrrrrrrrW", ".WrrrrrrrrrW.", "..WrrrrrrrW..", "..WrrrrrrrW..", ".WrrrrrrrrrW.", ".WrrrbWbrrrW.", ".WrbWW.WWbrW.", "..WW.....WW.."};
constexpr char kAsks[] = ".###.#...#....#..##...#.........#..";      // a small window: are you sure?
// The night draws what has been collected last: two letters for each star, x and y from the middle of the sky (N is 0), a gap where the pencil is lifted.
const char* Outline(What k) { return k == What::kCup ? "[SgTjI^EY[<[7E^E  D<  P:" : k == What::kLeaf ? "i;R=@KBYTYbKi;8a" : k == What::kCat ? "7:AE[Ee:fSN_6S7:  DO  XO" : "AB  [B  2P:ZF`V`bZjP"; }

num Clamp1(num v) { return Within(v, 0, 1); }
num Soft(num k) { return k * k * (3 - 2 * k); }
num Part(num v) { return Mod(v, 1); }                       // v % 1

// from behind to before: rings; what looks out from behind the large letter; windows, telephone and large letter; (what is quiet;) all that moves
int Layer(const Thing& q, num b) { return q.way == Way::kRing ? 0 : q.by && q.way == Way::kGo && b < q.go ? 1 : q.way == Way::kWindow || q.way == Way::kStill ? 2 : 3; }

// Round(at + dir * r) for the many points of a circle: with the small numbers that the chip calculates itself; false when that is too near to call.
constexpr float kDoubt = 2e-3f;
inline bool Settle(float v, int& to) { const float f = v + 0.5f, n = std::floor(f); to = static_cast<int>(n); return f - n > kDoubt && f - n < 1 - kDoubt; }
inline bool Settle(num v, int& to) { to = Round(v); return true; }

// The sound of the telephone: strips of paper with a line of berry all around, and two gaps between them. Only upwards: below is the roof.
template <class T> struct Sounding {
    Pen& p; T x, y, r, g0, g1, h0, h1; uint32_t c, d;
    bool Point(int i, int n) const {
        const T a = T(kPi) * i / n - T(kPi), e = r * std::min(std::abs(a - g0) - g1, std::abs(a - h0) - h1);      // e: how far to the next gap
        if constexpr (std::is_same_v<T, float>) if (std::abs(e) < kDoubt || std::abs(e - 1) < kDoubt) return false;
        if (!(e > 0)) return true;
        const T u = std::cos(a), v = std::sin(a); int at[4][2];
        for (int k = 0; k < 4; ++k) { const bool one = Settle(x + u * (r + (k - 2)), at[k][0]), two = Settle(y + v * (r + (k - 2)), at[k][1]); if (!one || !two) return false; }
        for (int k = 0; k < 4; ++k) p.Dot(at[k][0], at[k][1], e < 1 || k == 0 || k == 3 ? d : c);
        return true;
    }
};
void Ring(Pen& p, const Thing& q, const Colors& c) {
    if (q.r < 5) return;
    const auto& h = q.holes;
    auto as = [&]<class T>(T) { return Sounding<T>{p, T(q.x), T(q.y), T(q.r), T(h[0][0]), T(h[0][1]), T(h[1][0]), T(h[1][1]), c[1], c[2]}; };
    const auto quick = as(0.0f); const auto exact = as(0.0);
    for (int i = 0, n = Ceil(q.r * 6.4); i <= n; ++i) if (!quick.Point(i, n)) exact.Point(i, n);
}
template <class T> bool OnCircle(T x, T y, T r, int i, int n, int& u, int& v) {
    const T a = i * T(kTau) / n; const bool one = Settle(x + std::cos(a) * r, u), two = Settle(y + std::sin(a) * r, v);
    return one && two;
}
}  // namespace

View::View(World& w) : w_(w), r_(w.seed ^ 0x3c6ef35fu), moon_(w.moon) {}

// n sparks from (x, y) into all directions, or from the direction a on, one each d
void View::Rays(int n, num x, num y, num r, num v, num life, char c, num a, num d) {
    if (!d) d = kTau / n;
    for (int i = 0; i < n; ++i, a += d) { const num k = std::cos(a), z = std::sin(a); Spark(x + k * r, y + z * r, k * v, z * v, life, c); }
}
void View::Leaves(const Thing& q, How how, num vx, num vy, num life, num wait, num s) {
    if (ghosts_.n >= 96) return;
    Ghost& g = ghosts_.a[ghosts_.n++];
    static_cast<Thing&>(g) = q; g.how = how; g.vx = vx; g.vy = vy; g.t = 0; g.wait = wait; g.life = life; if (s >= 0) g.s = s;
}

void View::Update(num dt) {
    const World& w = w_;
    t_ += dt;
    for (int i = 0; i < from_n_; ++i) if (Star& s = from_[i]; s.q->id == s.id) { s.x = s.q->x; s.y = s.q->y; }
    for (int i = 0; i < w.out_n; ++i) Happens(w.out[i]);
    for (Bit& b : bits_) { b.t += dt; b.vy += b.g * dt; b.x += b.vx * dt; b.y += b.vy * dt; }
    bits_.Keep();
    for (Circle& c : circles_) c.t += dt;
    circles_.Keep();
    for (Ghost& g : ghosts_) Sleeps(g, dt);
    ghosts_.Keep();
    for (Sip& q : sips_) if ((q.t += dt) >= q.life) beam_ = 0;
    sips_.Keep();
    if (has_cat_) Strolls(dt);
    for (num* q : {&no_, &beam_, &pop_, &joy_, &phew_, &wince_, &cat_t_, &wind_, &runs_, &night_}) *q += dt;
    shake_ = std::max(0.0, shake_ - dt); paw_ = std::max(0.0, paw_ - dt);
    if ((blink_ -= dt) < -0.12) blink_ = 1.6 + r_() * 3;
    // the shape of the face follows its way
    vx_ += (w.vx - vx_) * 0.35; vy_ += (w.vy - vy_) * 0.35; if (std::abs(vx_) + std::abs(vy_) > 0.3) woken_ = true;
    tail_ += (Within(-vx_ * 2.2, -2, 2) - tail_) * 0.25;
    // 0 at rest, 1 wide, 2 high; it takes five steps to change its mind
    const num v = std::abs(vx_), u = std::abs(vy_), k = form_ ? 0.55 : 0.85; const int form = v > k && v > u * 1.3 ? 1 : u > k && u > v * 1.3 ? 2 : 0;
    if (form == form_) form_t_ = 0; else if (++form_t_ > 4) { form_ = form; form_t_ = 0; }
    // the light goes on, never back: after the night comes the morning
    const num light = w.LightNow();
    if (light_ > 1 || light < light_ - 0.5) { light_ += dt * 0.28; if (light_ >= 2) light_ -= 2; } else light_ += Within(light - light_, -dt * 0.1, dt * 0.12);
    moon_ += Within(w.moon - moon_, -dt * 3, dt * 0.7);
    waits_ = w.moon >= 1 && moon_ > 0.99 ? waits_ + dt : 0;
    iris_ = w.b < w.hush_b + 4 && w.hush_b >= 0 ? std::min(1.0, iris_ + dt * 2.4) : std::max(0.0, iris_ - dt * 1.5);
    asleep_ += ((w.Night() ? 0.55 : 0) - asleep_) * dt * 0.4;
    side_ += ((80 - w.x) * 0.05 - side_) * 0.06;
    if (ends_ >= 0) ends_ += dt;
    Lights(dt);
}

void View::Happens(const Event& e) {
    World& w = w_; const Thing* q = e.q;
    switch (e.type) {
        case Told::kNear: phew_ = pop_ = 0; Rays(3, w.x, w.y, 8, 46, 0.16, 'w', std::atan2(q->y - w.y, q->x - w.x) - 0.5, 0.5); SipFrom(w.x, w.y, 1); break;
        case Told::kTake:
            has_ = q->kind; joy_ = 0; pop_ = 0; SipFrom(q->x, q->y, 5); circles_.Add({w.x, w.y, 0, 0.7, 260});
            if (e.healed) Leaves({.kind = What::kDot, .x = w.x + 7, .y = w.y - 6, .n = w.badge + 1}, How::kStruck, 34, -90);      // the red number falls off
            if (q->kind == What::kCat) cat_t_ = 0; else if (q->kind == What::kLeaf) { wind_ = 0; gust_ = q->x < 80 ? 1 : -1; }
            break;
        case Told::kClear:
            ToSleep(e.things, e.count, e.how); from_n_ = e.count; from_face_ = !e.count;
            for (int i = 0; i < e.count; ++i) { const Thing* o = e.things[i]; from_[i] = {o, o->id, o->x, o->y}; }
            break;
        case Told::kHush: runs_ = joy_ = night_ = 0; break;
        case Told::kFull: flash_ = 1; Rays(8, kMoonX, kMoonY, 9, 16, 0.4, 'h'); break;
        case Told::kHit: shake_ = 0.18; wince_ = 0; flash_ = 0.6; break;
        case Told::kShake: Burst(*q); for (int i = 0; i < e.count; ++i) Burst(*e.things[i]); break;
        case Told::kClosed: pop_ = 0; Leaves(*q, How::kClosed, 0, 0, 0.22); Rays(6, q->x + q->w / 2, q->y - q->h / 2, 0, 40, 0.22); break;
        case Told::kShut: Leaves(*q, How::kShut, 0, 0, 0.22); break;
        case Told::kFriends: { pop_ = 0; const num x = (q->x + e.o->x) / 2, y = (q->y + e.o->y) / 2; Leaves({.x = x, .y = y}, How::kFriends, 0, 0, 4); circles_.Add({x, y, 0, 0.35, 60}); break; }
        case Told::kPaw:
            cat_t_ = 5; paw_x_ = q->x < w.x ? -1 : 1; paw_ = 0.16; Leaves(*q, How::kStruck, paw_x_ * 90, -60);
            if (!w.cat && !has_cat_) { has_cat_ = true; cat_ = {w.x, w.y - 6, w.x < 80 ? -1 : 1, -60, 0, 9}; }
            break;
        case Told::kLand: for (int i = 0; i < 4; ++i) Spark(q->x + (i - 1.5) * 4, kRoof - 1, (i - 1.5) * 16, -6 - r_() * 8, 0.25, 'd', 30, i % 2 + 1); break;
        case Told::kWords: case Told::kSplit: Rays(6, q->x, q->y, 6, 40, 0.16); break;
        case Told::kCome: woken_ = true; break;
        case Told::kNotYet: no_ = 0; break;
        case Told::kWave: if (!has_cat_ && !w.cat && w.wave % 3 == 1 && w.day + w.wave > 1) { const bool l = w.wave % 2; has_cat_ = true; cat_ = {l ? -14.0 : kViewW + 14, kRoof, l ? 1 : -1, 0, 0, 0}; } break;
        case Told::kOver: ends_ = 0; from_y_ = w.y; from_x_ = w.x; Burst(*q); ToSleep(w.things, w.things_n, How::kFall); w.things_n = w.quiet_n = 0; has_cat_ = false; break;
        default: break;
    }
}
// n small lights leave (x, y) for the moon
void View::SipFrom(num x, num y, int n) { for (int i = 0; i < n; ++i) sips_.Add({x, y, -i * 0.06, 0.5, (r_() - 0.5) * 30}); }
// the cat goes along the roof, sits down for a moment, looks up, goes on
void View::Strolls(num dt) {
    Cat& c = cat_; c.t += dt;
    if (c.y < kRoof || c.vy < 0) { c.vy += 420 * dt; c.y = std::min<num>(kRoof, c.y + c.vy * dt); if (c.y == kRoof) c.vy = 0; c.x += c.v * 26 * dt; return; }
    if (!c.sits && std::abs(c.x - 62) < 1) { c.sits = 1; c.t = 0; }
    if (c.sits == 1 && c.t < 3.2) return;
    if (c.sits == 1) c.sits = 2;
    c.x += c.v * 17 * dt;
    if (c.x < -16 || c.x > kViewW + 16) has_cat_ = false;
}
void View::ToSleep(const Thing* const* things, int n, How how) {
    for (int i = 0; i < n; ++i) {
        const Thing& q = *things[i]; const num d = Hypot(q.x - w_.x, q.y - w_.y);
        Leaves(q, how, 0, 0, how == How::kLeaf ? 1.4 : 1.1, how == How::kFall ? 0 : d / (how == How::kHush ? 330 : 240), r_() * 6.28);
    }
}
void View::Sleeps(Ghost& g, num dt) {
    g.t += dt;
    const num t = g.t - g.wait; if (t < 0) return;
    if (g.how == How::kLeaf) { g.vx += gust_ * 420 * dt; g.vy += std::sin(t * 9 + g.s) * 160 * dt; }
    else if (g.how == How::kStruck || g.how == How::kFall) g.vy += 320 * dt;
    else if (g.how == How::kFriends) g.vy = t > 1.2 ? g.vy - 26 * dt : 0;
    else g.vy += (14 - g.vy) * dt * 3;
    g.x += g.vx * dt; g.y += g.vy * dt;
}

// ---- the lights under the display: they fill with the moon ----
void View::Lights(num dt) {
    const bool full = moon_ > 0.99;
    flash_ = std::max(0.0, flash_ - dt * 2.2);
    const num beat = full ? 0.5 + 0.35 * std::max(0.0, std::cos(kTau * w_.b)) : 0;
    for (int i = 0; i < 5; ++i) {
        num x = full ? beat : 0.45 * Clamp1(moon_ * 5 - i);
        if (runs_ < 1.4) x = std::max(x, 1 - std::abs(runs_ * 9 - std::abs(i - 2) * 1.6) * 0.5);
        if (phew_ < 0.25) x = std::max(x, i == 2 ? 0.8 - phew_ * 3 : 0);
        if (ends_ >= 0) x *= Clamp1(1 - ends_);             // and in the end they go out
        lamps[i] = Clamp1(x + (wince_ < 0.4 ? 0.8 - wince_ * 2 : 0));
    }
    lamps[5] = Clamp1(flash_);
}

// ---- the picture ----
Pen& View::Draw() {
    Pen& p = pen_; const World& w = w_; const int side = Round(side_);
    std::memcpy(p.data, day_.Draw(light_, t_, side, Round(asleep_ * 20) / 20.0).data, kViewW * kViewH * 4);
    tones_ = &day_.tones;
    if (iris_ > 0) Spread(side);
    const Tones& L = *tones_;
    const uint32_t edge = Mix(L.mid, 0xffffff, 0.65);
    for (int i = 1; i < 11; ++i) { faded_[i] = Mix(kPlain[i], L.mid, 0.55); rim_[i] = edge; }
    // the moon
    const bool full = waits_ > 0; const num pulse = full ? std::max(0.0, std::cos(kTau * w.b)) : 0;
    Moon(p, kMoonX + (no_ < 0.24 ? Cut(no_ * 34) % 2 * 2 - 1 : 0), kMoonY, kMoonR + (beam_ < 0.1 ? 0.5 : 0), moon_, Mix(L.back, L.top, 0.25), full ? 0xfff6e2 : Mix(L.shine, 0xffffff, 0.55), full ? Mix(L.top, kHoney, 0.28 + 0.3 * pulse) : Mix(L.back, L.top, 0.55));
    // the beat runs along the edge of the roof as lamps, four to a bar; when it is quiet they are out
    if (w.b > w.still && !w.Night() && !w.over) { const uint32_t c = Part(w.b) < 0.5 ? kHoney : Mix(L.ground, kHoney, 0.4); for (int i = Cut(w.b) & 3; i < 12; i += 4) p.Rect(5 + i * 13, kRoof + 2, 2, 2, c); }
    Count();                                                // the number and the sign for A stand behind all that comes: they never hide anything
    if (waits_ > 0.5 && ends_ < 0) Key(kMoonX, kMoonY + 16);
    if (has_cat_) Walks();
    for (const Circle& c : circles_) DrawCircle(c);
    for (int k = 0; k < 4; ++k) {
        if (k == 3) for (int i = 0; i < w.quiet_n; ++i) Quietly(*w.quiet[i]);
        for (int i = 0; i < w.things_n; ++i) if (Layer(*w.things[i], w.b) == k) DrawThing(*w.things[i], kPlain);
    }
    for (const Ghost& g : ghosts_) DrawGhost(g);
    Stars();
    if (wind_ < 0.9) Blow();
    if (ends_ >= 0) Heap(); else Face();
    for (const Bit& b : bits_) p.Rect(Round(b.x), Round(b.y), b.s, b.s, b.c == 'w' ? (b.t > b.life * 0.6 ? Mix(L.mid, 0xffffff, 0.6) : 0xffffff) : b.c == 'h' ? kHoney : Mix(L.shine, L.back, 0.4 * b.t / b.life));
    for (const Sip& q : sips_) {
        if (q.t <= 0) continue;
        const num k = q.t / q.life, e = Soft(k), z = std::sin(k * kPi);
        p.Rect(Round(q.x + (kMoonX - q.x) * e + z * q.s * 0.4), Round(q.y + (kMoonY - q.y) * e - z * 9), 2, 2, k > 0.85 ? 0xffffff : kHoney);
    }
    if (shake_ > 0) Jolt();
    return p;
}
// the night spreads from the face as a circle, and goes back into it
void View::Spread(int side) {
    Pen& p = pen_; const num k = Soft(iris_), R = k * 176;
    const uint32_t* from = dark_.Draw(1, t_, side, 0.75).data;
    if (iris_ >= 1) { std::memcpy(p.data, from, kViewW * kViewH * 4); tones_ = &dark_.tones; return; }
    const int x = Round(w_.x), y = Round(w_.y);
    for (int j = 0; j < kViewH; ++j) {
        const num q = R * R - (j - y) * (j - y); if (q <= 0) continue;
        const int h = Floor(std::sqrt(q)), a = std::max(0, x - h), b = std::min(kViewW, x + h + 1);
        std::memcpy(p.data + j * kViewW + a, from + j * kViewW + a, (b - a) * 4);
        p.Dot(x - h, j, kHoney); p.Dot(x + h, j, kHoney);
    }
    if (k > 0.4) tones_ = &dark_.tones;
}
// What was in the air has become stars. They wander to their places, a thread runs from one to the next, and there it is, what was collected last.
void View::Stars() {
    const num R = Soft(iris_) * 176, t = night_;
    if (t < 0.25 || !R || (!from_n_ && !from_face_)) return;
    const char* s = Outline(has_); const uint32_t c = Mix(tones_->mid, kHoney, 0.75); const num f = Soft(Clamp1((t - 0.25) / 0.6));
    auto dot = [&](num x, num y, int a, int b, uint32_t k) { if (Hypot(x - w_.x, y - w_.y) < R) pen_.Rect(Round(x) - a, Round(y) - b, 2 * a + 1, 2 * b + 1, k); };
    bool on = false; num u = 0, v = 0;
    for (int i = 0, k = 0; s[i]; i += 2) {
        if (s[i] == ' ') { on = false; continue; }
        const int m = from_face_ ? 0 : k++ * 5 % from_n_; const num ax = from_face_ ? w_.x : from_[m].x, ay = from_face_ ? w_.y : from_[m].y;
        const num x = ax + (s[i] + 2 - ax) * f, y = ay + (s[i + 1] - 42 - ay) * f;
        if (on) { const num d = Hypot(x - u, y - v), n = d * Clamp1((t - 0.8 - i * 0.03) * 9); for (int j = 4; j < n - 3; j += 2) dot(u + (x - u) * j / d, v + (y - v) * j / d, 0, 0, c); }
        dot(x, y, 2, 0, c); dot(x, y, 0, 2, c); dot(x, y, 1, 1, 0xffffff);
        on = true; u = x; v = y;
    }
}
void View::DrawCircle(const Circle& c) {
    const num R = c.t * c.v;
    for (int i = 0, n = Ceil(R * 2.4); i < n; ++i) {
        if ((i & 3) == 3) continue;
        int x, y; if (!OnCircle<float>(c.x, c.y, R, i, n, x, y)) OnCircle<num>(c.x, c.y, R, i, n, x, y);
        pen_.Dot(x, y, c.t < c.life * 0.6 || i & 1 ? kHoney : kPaper);
    }
}

void View::Quietly(const Thing& q) {
    Pen& p = pen_; const Tones& L = *tones_; const int x = Round(q.x), y = Round(q.y); const num g = 10.4 + (std::sin(t_ * 2.4) > 0.3 ? 1 : 0);
    p.Disc(x, y, g + 2, Mix(L.mid, kHoney, 0.24)); p.Disc(x, y, g, Mix(L.mid, kHoney, 0.5));
    if (q.kind == What::kCup) {
        p.Draw(kThings[kCup], x - 7, y - 4, kQuietInks);
        for (int i = 0; i < 2; ++i) for (int k = 0; k < 4; ++k) p.Dot(x - 4 + i * 4 + Round(std::sin(t_ * 4 + k * 0.9 + i) * 0.9), y - 6 - k, Mix(L.mid, 0xffffff, 0.8 - k * 0.18));
    } else if (q.kind == What::kLeaf) p.Draw(kThings[kLeaf], x - 6, y - 6, kLeafInks, std::sin(t_ * 1.6) > 0);
    else if (q.kind == What::kStar) {
        for (int i = 1; i < 7; ++i) if ((i + Cut(t_ * 12)) % 3) p.Dot(x + Round(std::sin(t_ * 2 + i * 0.7)), y - 9 - i * 2, Mix(L.mid, kHoney, 0.95 - i * 0.12));
        p.Draw(kStarRows, x - 6, y - 6, kLeafInks);
    } else { Umbrella(x, y - 8); Stamp(p, pic::sit, x - 5, y - 4, kPlain); }
}
void View::Umbrella(int x, int y) {
    static constexpr int kHalf[] = {2, 5, 7, 8, 9, 9};
    Pen& p = pen_; p.Rect(x, y - 1, 1, 6, kPaper);
    for (int j = 0; j < 6; ++j) { const int q = kHalf[j]; p.Rect(x - q - 1, y - 7 + j, 2 * q + 3, 1, kPaper); p.Rect(x - q, y - 7 + j, 2 * q + 1, 1, j < 5 ? 0xe9b066 : 0xb87a45); }
    p.Rect(x, y - 9, 1, 2, kPaper);
}

// what comes. q: from the rules, or one of the sleepers
void View::DrawThing(const Thing& q, const Colors& c, num a, bool still) {
    Pen& p = pen_; const num x = q.x, y = q.y;
    auto leans = [&] { return still ? 1 : 1 + Round(std::sin(kTau * (w_.b * 0.5 + q.f)) * 0.8); };
    switch (q.kind) {
        case What::kLetter:
            Put(p, pic::letter[leans()], x, y, c, false, a);
            if (q.aim != Aim::kNone && !still) { const int u = Round(x + 5), v = Round(y - 4); p.Rect(u - 1, v - 2, 3, 5, c[1]); p.Rect(u - 2, v - 1, 5, 3, c[1]); p.Rect(u - 1, v - 1, 3, 3, c[3]); }
            break;
        case What::kBell: Put(p, pic::bell[leans()], x, y, c, false, a); break;
        case What::kDay: Put(p, pic::day[leans()], x, y, c, false, a); if (a > 0.7) Figures(p, (q.n - 1) % 31 + 1, Round(x), Round(y) - 2, c[2]); break;
        case What::kLate: Put(p, pic::letter[1], x, y, c, false, a); break;
        case What::kDot: if (q.tray && a > 0.6) Tray(q, c); Badge(p, std::max(1, (q.n ? q.n : 1) % 100), Round(x), Round(y), q.n > 9 ? 4.4 : 3.4, c); break;
        case What::kBig: case What::kMid: Numeral(q, c, still); break;
        case What::kClock: {
            const int s = Cut(t_ * 26) % 2;
            Stamp(p, pic::clock, x - 7 + (still ? 0 : s), Round(y) - 7, c);
            if (!still) for (int d : {-1, 1}) p.Line(x + d * 9, y - 7 - s, x + d * 11, y - 9 - s, c[2]);
            break;
        }
        case What::kWord: Put(p, pic::word, x, y, c, false, a); break;
        case What::kTalk: Talk(q, c, a, still); break;
        case What::kPhone: Phone(q, c, still); break;
        case What::kBox: Box(q, c, still); break;
        case What::kWindow: Window(q, c); break;
        case What::kRing: Ring(p, q, c); break;
        default: break;
    }
}
// the belt under the numbers: as long as the four that stand on it, its marks run
void View::Tray(const Thing& q, const Colors& c) {
    const int n = 54, x0 = Round(q.x) - 19, y = Round(q.y) + 5, o = (Round(q.x) % 4 + 4) % 4;
    for (int i = 0; i < n; ++i) { const int x = x0 + i; pen_.Dot(x, y, c[2]); if (i && i < n - 1) pen_.Dot(x, y + 1, c[(x - o) & 2 ? 1 : 2]); }
}
void View::Numeral(const Thing& q, const Colors& c, bool still) {
    const int x = Round(q.x), w = Round(6 + 10 * (1 - 4 * q.f * (1 - q.f)));
    if (!still) pen_.Rect(x - (w >> 1), kRoof + 1, w, 1, Mix(tones_->ground, 0, 0.4));      // its shadow on the roof: wide when it is near
    Badge(pen_, q.n, x, Round(q.y), q.kind == What::kBig ? 8.4 : 5.4, c);
}
void View::Talk(const Thing& q, const Colors& c, num a, bool still) {
    const num b = w_.b; const bool puffs = !still && b > q.go + q.stay; const int x = Round(q.x) + (puffs ? Cut(b * 16) % 2 * 2 - 1 : 0), y = Round(q.y);
    Put(pen_, pic::talk, x, y, c, w_.x < q.x, a);
    if (a < 0.7) return;
    if (q.met) { Smiles(x, y, c[2]); return; }              // it has seen another one
    // three points that hop one after the other: somebody is writing
    for (int k = 0; k < 3; ++k) { const int h = !still && std::sin(kTau * (b - k * 0.18)) > 0.6; pen_.Rect(x - 5 + k * 4, y - 2 - h, 2, 2, puffs ? c[3] : c[2]); }
}
void View::Phone(const Thing& q, const Colors& c, bool still) {
    const num b = w_.b - q.go, k = Part(b); const int x = Round(q.x), up = b < 0 ? Round(18 * (1 - Soft(Clamp1((w_.b - q.at) / (q.go - q.at))))) : 0; const bool rings = !still && b >= -0.02 && Mod(b, 4) < 1.9;
    const int hop = rings ? (k < 0.12 ? 3 : k < 0.3 ? 2 : k < 0.42 ? 1 : 0) : 0, sway = rings && k < 0.7 ? Cut(k * 16) % 2 : 0;
    Stamp(pen_, pic::phone, x - 9, kRoof - 10 + up, c); Stamp(pen_, pic::hand, x - 9 + sway, kRoof - 15 - hop + up, c);
}
void View::Box(const Thing& q, const Colors& c, bool still) {
    const num k = Clamp1((w_.b - q.at) / (q.go - q.at)); const int x = Round(q.x), y = Round(q.y), beat = !still && std::cos(kTau * w_.b * 2) > 0.7;
    if (k < 1 && !still) Dashes(x - 10, y - 7, 20, 15, c[2]);
    if (k > 0.75 || still) Stamp(pen_, pic::box, x - 10, y - 7 - beat, c, false, still ? 1 : Clamp1((k - 0.75) * 5));
}
void View::Dashes(int x, int y, int w, int h, uint32_t c) {
    const int o = Cut(t_ * 9) % 6, n = 2 * (w + h) - 4;
    for (int i = 0; i < n; ++i) {
        if ((i + o) % 6 >= 3) continue;
        if (i < w) pen_.Dot(x + i, y, c); else if (i < w + h - 1) pen_.Dot(x + w - 1, y + i - w + 1, c); else if (i < 2 * w + h - 2) pen_.Dot(x + 2 * w + h - 3 - i, y + h - 1, c); else pen_.Dot(x, y + n - i, c);
    }
}
void View::Window(const Thing& q, const Colors& c) {
    const num b = w_.b; const int x0 = Round(q.x - q.w / 2), y0 = Round(q.y - q.h / 2), w = Cut(q.w), h = Cut(q.h);
    if (!q.open) {
        // its place is marked, quicker towards the end
        const num k = (b - q.at) / (q.go - q.at);
        Dashes(x0, y0, w, h, k > 0.5 && Cut(b * 8) % 2 ? c[1] : c[2]); Cross(x0 + w - 1, y0 + 1, c, false); return;
    }
    const num age = Clamp1((b - q.go) * 6); const int w1 = Round(q.w * (0.4 + 0.6 * age)), h1 = Round(q.h * (0.4 + 0.6 * age));
    Sheet(Round(q.x - w1 / 2.0), Round(q.y - h1 / 2.0), w1, h1, c, age < 1 ? -1 : q.look);
    if (age >= 1) Cross(x0 + w - 1, y0 + 1, c, b > q.go + q.stay - 1 ? Cut(b * 6) % 2 : true);
}
// a window of a computer, as everybody has closed a thousand of them
void View::Sheet(int x, int y, int w, int h, const Colors& c, int look) {
    Pen& p = pen_;
    p.Rect(x + 1, y, w - 2, h, c[2]); p.Rect(x, y + 1, w, h - 2, c[2]);
    if (w < 12 || h < 12) { const int k = h > 7 ? 3 : 0; p.Rect(x + 1, y + 1 + k, w - 2, h - 2 - k, c[1]); return; }
    p.Rect(x + 1, y + 6, w - 2, h - 7, c[1]); p.Rect(x + 3, y + 2, 2, 2, c[9]); p.Rect(x + 6, y + 2, 2, 2, c[9]);
    const int l = w - 14;
    switch (look) {
        case -1: break;                                     // on its way: nothing in it yet
        case 0: p.Rect(x + 7, y + 10, l, 2, c[4]); p.Rect(x + 7, y + 14, Round(l * 0.7), 2, c[4]); if (h > 27) p.Rect(x + (w >> 1) - 8, y + h - 9, 16, 5, c[2]); break;
        case 1: p.Disc(x + 11, y + 14, 4, c[4]); p.Rect(x + 19, y + 11, w - 26, 2, c[4]); p.Rect(x + 19, y + 15, w - 32, 2, c[4]); if (h > 27) { p.Rect(x + 7, y + h - 8, 11, 4, c[2]); p.Box(x + 21, y + h - 8, 11, 4, c[2]); } break;
        case 3: Dots(p, kAsks, 5, x + (w >> 1) - 2, y + 8, c[3]); break;
        default: p.Box(x + 7, y + 11, l, 6, c[2]); p.Rect(x + 9, y + 13, Round((l - 4) * 0.99 * Clamp1(Mod(t_ * 0.6, 1.4))), 2, c[3]); p.Rect(x + 7, y + 20, Round(l * 0.5), 2, c[4]);
    }
}
void View::Cross(int x, int y, const Colors& c, bool on) {
    const int r = Part(w_.b) < 0.24 ? 4 : 3; const uint32_t k = on ? c[1] : c[2];
    pen_.Disc(x, y, r + 1, k); pen_.Disc(x, y, r, on ? c[3] : c[1]);
    for (int i = -1; i < 2; ++i) { pen_.Dot(x + i, y + i, k); pen_.Dot(x + i, y - i, k); }
}
// what sleeps: it grows pale, sinks, and at night it becomes a star
void View::DrawGhost(const Ghost& g) {
    const num t = g.t - g.wait;
    if (g.how == How::kClosed || g.how == How::kShut) {
        const num k = 1 - Clamp1(g.t / g.life); const int w = Round(g.w * (g.how == How::kClosed ? k : 0.3 + 0.7 * k)), h = std::max(1, Round(g.h * k * k));
        if (w > 1) Sheet(Round(g.x - w / 2.0), Round(g.y - h / 2.0), w, h, kPlain, -1);
        return;
    }
    if (g.how == How::kFriends) { Friends(g); return; }
    if (t < 0) { DrawThing(g, kPlain, 1, true); return; }
    if (g.way == Way::kRing || g.how == How::kHush) { if (t < (g.r > 1 ? 0.25 : 0.55) && g.way != Way::kWindow) DrawThing(g, faded_, 1 - t / 0.55, true); return; }
    const num k = 1 - Clamp1(t / (g.life - g.wait)); if (g.x < -20 || g.x > kViewW + 20 || g.y > kViewH + 14) return;
    if (g.way == Way::kWindow) { const int w = Round(g.w * k), h = Round(g.h * k); if (g.open && w > 3 && h > 3) Sheet(Round(g.x - w / 2.0), Round(g.y - h / 2.0), w, h, faded_, -1); return; }
    const bool falls = g.how == How::kStruck || g.how == How::kFall;
    DrawThing(g, falls ? kPlain : faded_, falls ? 1 : std::min(1.0, k * 1.5), true);
}
void View::Smiles(int x, int y, uint32_t c) { pen_.Rect(x - 4, y - 3, 2, 2, c); pen_.Rect(x + 2, y - 3, 2, 2, c); pen_.Rect(x - 2, y, 4, 1, c); }
// two who have found each other want nothing any more: one speaks, the other listens, and up they go
void View::Friends(const Ghost& g) {
    const int x = Round(g.x), y = Round(g.y), who = Cut(g.t * 2.2) % 2;
    for (int s = 0; s < 2; ++s) {
        const int u = x + (s ? 9 : -9), v = y + (s ? 2 : -2) + (who == s ? -1 : 0);
        Put(pen_, pic::talk, u, v, kWarm, s);
        if (who == s) { pen_.Rect(u - 5, v - 3, 9, 1, kWarm[2]); pen_.Rect(u - 5, v - 1, 6, 1, kWarm[2]); } else Smiles(u, v, kWarm[2]);
    }
}
void View::Blow() {
    const uint32_t c = Mix(tones_->mid, 0xffffff, 0.6); const num t = wind_;
    for (int i = 0; i < 9; ++i) { const int l = 14 + i % 3 * 9, x = Round((gust_ > 0 ? -40 : 200) + gust_ * (t * 340 - i * 17 % 60)), y = 8 + i * 8 + Round(std::sin(t * 6 + i) * 2); pen_.Rect(x - (gust_ > 0 ? l : 0), y, l, 1, c); }
}

void View::Walks() {
    const Cat& c = cat_;
    if (c.sits == 1) Stamp(pen_, pic::sit, Round(c.x) - 5, kRoof - 11, kPlain, w_.x < c.x); else Black(pic::walk[c.y < kRoof ? 1 : Cut(c.t * 6) % 2], Round(c.x) - 7, Round(c.y) - 8, c.v < 0);
}
// the cat is black: it has an edge of light, so that one sees it at night
void View::Black(const Sprite& s, int x, int y, bool flip) { for (int i = -1; i < 2; ++i) Stamp(pen_, s, x + i, y - 1 + (i & 1), rim_, flip); Stamp(pen_, s, x, y, kPlain, flip); }

// ---- the face ----
void View::Face() {
    static constexpr int kWide[] = {13, 15, 11}, kHigh[] = {11, 10, 13};
    Pen& p = pen_; const World& w = w_; const int x = Round(w.x); const num v = std::abs(vx_), u = std::abs(vy_), k = w.b - std::floor(w.b); const bool rests = v + u < 0.25;
    if (w.safe > 0.3 && w.freeze == 0 && wince_ > 0.35 && w.n % 6 > 3) return;      // a moment of grace: it flickers, but one never loses it
    int w1 = kWide[form_], h1 = kHigh[form_];
    if (wince_ < 0.12) { w1 = 15; h1 = 9; } else if (rests && k < 0.16 && !w.Night() && !iris_) { w1 = 15; h1 = 10; } else if (joy_ < 0.18) { w1 = 13; h1 = 13; }
    const int y = Round(w.y) - (rests && std::sin(t_ * 1.9) > 0.55 ? 1 : 0);      // it breathes
    // it looks where it goes, or at what comes closest
    int lx = v > 0.35 ? Cut(Sign(vx_)) : 0, ly = u > 0.5 ? Cut(Sign(vy_)) : 0, fear = 0;
    num near = 26; const Thing* nq = nullptr;
    for (int i = 0; i < w.things_n; ++i) { const Thing& q = *w.things[i]; if (q.way == Way::kRing || q.dead) continue; const num dx = q.x - w.x, dy = (q.y - w.y) * 1.2, d = std::sqrt(dx * dx + dy * dy); if (d < near) { near = d; nq = &q; } }
    if (nq) { fear = 1; if (!lx && !ly) { lx = nq->x > w.x + 6 ? 1 : nq->x < w.x - 6 ? -1 : 0; ly = nq->y < w.y - 7 ? -1 : nq->y > w.y + 7 ? 1 : 0; } }
    for (int i = 0; i < w.quiet_n; ++i) if (const Thing& q = *w.quiet[i]; Hypot(q.x - w.x, q.y - w.y) < 40) { fear = -1; lx = q.x > w.x + 5 ? 1 : q.x < w.x - 5 ? -1 : 0; ly = q.y < w.y - 6 ? -1 : q.y > w.y + 6 ? 1 : 0; }
    const bool night = iris_ > 0.5 || (w.Night() && !fear) || !woken_;
    const Look eyes = wince_ < 0.4 ? Look::kTight : joy_ < 0.7 ? Look::kShut : night ? (fear > 0 ? Look::kHalf : Look::kShut) : blink_ < 0 ? Look::kShut : phew_ < 0.25 ? Look::kWide : Look::kOpen;
    const Lips mouth = wince_ < 0.4 ? Lips::kWave : joy_ < 0.7 || fear < 0 ? Lips::kOpen : phew_ < 0.25 ? Lips::kO : night ? Lips::kSmile : (fear > 0 && near < 16) || w.badge > 1 ? Lips::kFlat : Lips::kSmile;
    Little(p, x, y, w1, h1, lx, h1 < 11 && ly > 0 ? 0 : ly, eyes, mouth, tail_, phew_ < 0.08 ? kPaper : kRed);      // a near miss: its edge flashes
    if (w.badge) Badge(p, w.badge, x + 7, y - 6 - (wince_ < 0.3 ? 1 : 0), 3.4, kPlain);
    if (w.cat || cat_t_ < 0.3) { const int top = y - (h1 >> 1); Black(pic::loaf, x - 6, top - 6 - (cat_t_ < 0.12 ? 3 : 0), tail_ > 0.6); p.Rect(x - 7, top - 4 - (Round(std::sin(t_ * 3)) > 0 ? 1 : 0), 1, 3, kBlack); }
    if (paw_ > 0) p.Line(x + paw_x_ * 3, y - 9, x + paw_x_ * 9, y - 7, kBlack, 2);
}
// The end: it could not say no to all of them. They fall on it, and with each of them its red number grows, until there are too many to count.
// The shelf writes over it, so all of this keeps clear of the points in the middle, the line below them and the two words at the bottom. But the
// words make a fine wall for a cat: it comes along on them, hops down, strikes the number off, and lies down. Then it is quiet.
void View::Heap() {
    static constexpr int kCounts[] = {3, 8, 17, 46, 99};
    Pen& p = pen_; const num t = ends_, k = Clamp1(t / 0.35), rate = (t - kFalls) * 9; const int x = Round(from_x_ + (77 - from_x_) * k), y = Round(from_y_ + (74 - from_y_) * k * k), n = Cut(Within(std::floor(rate), 0, 5)), hop = n && t < 1 && Part(rate) < 0.4;
    const num off = t - kStrikes; const bool calm = off > 0.55, near = t > 1.6; const Colors& c = calm ? faded_ : kPlain;
    for (int i = 0; i < 3; ++i) Lies(i, t - kFalls - i / 9.0, c);
    const Look eyes = t < 0.35 ? Look::kTight : calm || (near && Mod(t, 1.7) < 0.12) ? Look::kShut : (near || t > 1.35) && !(off > 0) ? Look::kOpen : Look::kWide;
    Little(p, x, y + hop, hop ? 15 : 13, hop ? 9 : off > 0 && !calm ? 13 : 11, calm ? 0 : off > 0 ? -1 : near ? 1 : 0, 0, eyes, t < 0.35 ? Lips::kWave : calm ? Lips::kSmile : off > 0 ? Lips::kO : Lips::kFlat, 0);
    for (int i = 3; i < 5; ++i) Lies(i, t - kFalls - i / 9.0, c);
    // the number: struck off, it falls out of the picture
    const num o = std::max(0.0, off); const int v = Round(y - 16 - o * 48 + o * o * 190) - hop;
    if (n < 5) Badge(p, kCounts[n], x + 7, y - 6 - (n >> 1) - hop, n < 2 ? 3.4 : 4.4 + n * 0.2, kPlain); else if (v < kViewH) Many(Round(x + 3 - o * 42), v);
    // the cat
    const num walk = (t - 0.9) / 1.05, h = Clamp1((t - 1.95) / 0.22);
    if (walk < 0) return;
    if (walk < 1) Black(pic::walk[Cut(t * 11) % 2], Round(168 - 57 * walk) - 7, 65, true);
    else if (h < 1) Black(pic::walk[1], Round(104 - 12 * h), Round(65 + 8 * h - 28 * h * (1 - h)), true);
    else if (t < kLies) Stamp(p, pic::sit, 97, 70, kPlain, true); else Black(pic::loaf, 96, 75, true);
    if (off > -0.06 && off < 0.12) p.Line(98, 74, 94, 69, kBlack, 2);
    const num z = Part(off * 0.5); if (calm && z < 0.7) Dots(p, "####..#..#..####", 4, x + 7 + z * 9, y - 7 - z * 12, light_ > 0.7 ? kPaper : kBlack);      // it sleeps
}
// 99+
void View::Many(int x, int y) {
    Pen& p = pen_;
    for (int d = 0; d < 2; ++d) for (int i = 0; i < 3; ++i) p.Rect(x + 2 - i + d, y + i + d, 19 + 2 * i - 2 * d, 11 - 2 * i - 2 * d, d ? kRed : kPaper);
    Large(p, 9, x + 3, y + 2, kPaper); Large(p, 9, x + 9, y + 2, kPaper); p.Rect(x + 15, y + 5, 5, 1, kPaper); p.Rect(x + 17, y + 3, 1, 5, kPaper);
}
void View::Lies(int i, num t, const Colors& c) {
    static constexpr struct { const Sprite* s; int x, y; } kHeap[] = {{&pic::bell[0], 61, 70}, {&pic::letter[2], 60, 78}, {&pic::letter[0], 91, 78}, {&pic::letter[1], 70, 83}, {&pic::letter[2], 84, 83}};
    if (!(t > -0.2)) return;
    const num k = Clamp1((t + 0.2) / 0.2); Put(pen_, *kHeap[i].s, kHeap[i].x, kHeap[i].y - Round((1 - k * k) * 80), c);
}

// ---- signs ----
void View::Key(int x, int y) {
    Pen& p = pen_; const int d = w_.b - std::floor(w_.b) < 0.35;
    if (w_.hand == World::Hand::kMouse) { Put(p, pic::mouse, x, y + 1, d ? kPlain : kPale); return; }
    if (w_.hand == World::Hand::kFinger) { const int r = d ? 4 : 6; p.Ring(x, y, r + 1, kBlack); p.Ring(x, y, r, kPaper); p.Disc(x, y, 2, kPaper); return; }
    p.Disc(x, y + 1, 5, Mix(kBerry, 0, 0.45)); p.Disc(x, y - 1 + d, 5, kBerry); Dots(p, ".#.#.#####.##.#", 3, x - 1, y - 3 + d, 0xf6d9cf);
}
void View::Count() {
    if (shown_ != w_.score) { shown_ = w_.score; num_.Clear(); num_w_ = Number(num_, shown_, 1, 1, kBlack, kPaper) + 2; }
    if (!w_.score || w_.over) return;
    const int x = kViewW - 10 - num_w_, y = pop_ < 0.13 ? 5 : 6;
    for (int j = 0; j < 9; ++j) for (int i = 0; i < num_w_; ++i) if (const uint32_t c = num_.data[j * num_.w + i]) pen_.data[(y + j) * kViewW + x + i] = c;
}
void View::Jolt() { const int o = Round(std::sin(shake_ * 90) * 1.4); std::memmove(pen_.data + std::max(0, o), pen_.data + std::max(0, -o), (kViewW * kViewH - std::abs(o)) * 4); }

}  // namespace games::quiet_
