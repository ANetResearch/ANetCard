#include "view.h"

#include <cstring>
#include <string_view>

#include "plan.h"
#include "walls.h"

namespace games::palace_ {
namespace {

constexpr uint32_t kMoon = 0x59658c;
// light: 0 night, 2 moon, 4 half, 6 full, 8 bright; odd: the chequer between its neighbours. kSeen: it shows what is there, known or not
constexpr uint8_t kPair[] = {0, 0, 1, 0, 2, 2, 3, 3, 4, 0, 1, 1, 2, 2, 3, 3, 4, 4};
constexpr int kSeen = 16;
constexpr Ring kSoft[] = {{0.4, 6}, {0.6, 5}, {0.8, 4}, {1, 3}}, kFace[] = {{0.18, 5}, {0.5, 4}, {1, 3}}, kEmber[] = {{0.5, 4}, {1, 3}};
// a colour in one of the five tones of a room
uint32_t Tone(uint32_t c, int k, const Inks& C) {
    const uint32_t n = C['N']; if (k == 3 || c == n) return c;
    return k > 3 ? Mix(c, 0xffeccb, 0.35) : k > 1 ? Mix(Mix(c, C['M'], 0.3), n, 0.4) : k ? Mix(Mix(c, kMoon, 0.4), n, 0.65) : Mix(c, n, 0.85);
}
// where the feet stand on a tile
constexpr int Tx(int i) { return Px(i) + 9; }
constexpr int Ty(int i) { return Py(i) + 10; }
// the tile of a place, -1 beside the floor
constexpr int TileOf(int x, int y) { return x < kX0 || y < kY0 || x >= kX0 + 8 * kTileW || y >= kY0 + 4 * kTileH ? -1 : (y - kY0) / kTileH * 8 + (x - kX0) / kTileW; }
Eyes Blink(bool shut) { return shut ? Eyes::kShut : Eyes::kOpen; }

}  // namespace

View::View(Visit& v) : v_(v), r_(v.seed ^ 0x51ed270bu) {}

void View::Update() {
    ++t; if (shake_) --shake_;
    for (Bit& b : bits_) if (b.life > 0) { b.x += b.u; b.y += b.w; b.w += b.g; if (b.y > b.floor) b.life = 0; b.life -= 1; }
    if (--blink_ < -8) blink_ = 90 + r_() * 190;
    const Me& me = v_.me; const int x = Tx(me.i), y = Ty(me.i); const State st = v_.state;
    // n bits round a circle: f(angle, -0.5..0.5, 0..1)
    const auto spray = [&](int n, uint32_t c, auto f) { for (int i = 0; i < n; ++i) { const num a = i * kPi * 2 / n, u = r_() - 0.5, j = r_(); Bit b = f(a, u, j); b.c = c; Keep(b); } };
    const auto cos = [](num a) { return std::cos(a); }; const auto sin = [](num a) { return std::sin(a); };
    if ((st == State::kDark || st == State::kFound) && me.land == 1 && !me.bump) for (int d : {-1, 1}) spray(1, kPaint['F'], [&](num, num, num) { return Bit{x + d * 5.0, y - 1.0, d * 0.3, -0.1, 0.01, 11}; });
    for (int e = 0; e < v_.outs; ++e) {
        const std::string_view name = v_.out[e].name;
        if (name == "take" && st == State::kFound) spray(14, 0, [&](num a, num i, num j) { return Bit{x + cos(a) * 7, y - 16 + sin(a) * 6, cos(a) * (0.7 + i / 2), sin(a) * (0.7 + i / 2), 0, 22 + j * 14}; });
        if (name == "splash") spray(14, kPaint['x'], [&](num a, num i, num j) { return Bit{x + i * 8, y - 3.0, sin(a) * 0.8, -0.8 - j, 0.06, 60, y - 1}; });
        if (name == "clang") { shake_ = 10; spray(8, kWhite, [&](num a, num, num) { return Bit{x + cos(a) * 7, y - 16 + sin(a) * 6, cos(a) * 0.7, sin(a) * 0.7, 0, 14}; }); }
        if (name == "dip") spray(7, kPaint['F'], [&](num, num i, num j) { return Bit{x + i * 12, y - 2.0, i * 0.6, -0.3 - j * 0.3, 0.01, 26}; });
        if (name == "puff") { if (v_.how == How::kFall) shake_ = 6; spray(5, kPaint['C'], [&](num a, num i, num j) { return Bit{73.0 + v_.lights * 8, 5 - a, i * 0.2, -0.2 - j * 0.1, 0, 34 + a * 4}; }); }
        if (name == "thunder" && v_.out[e].n) shake_ = 5;
    }
}

// ---- the picture
Pen& View::Draw() {
    const State st = v_.state; const int s = v_.s; const bool enter = st == State::kEnter, ask = st == State::kAsk, ended = st == State::kEnded, blink = blink_ < 0; const Me& me = v_.me;
    p.x = p.y = 0;
    // outside, before the palace
    if (st == State::kGate || st == State::kTold || (ask && s > 11) || (ended && s > 13) || (enter && s < 10 && v_.old < 0)) {
        if (ended) DrawFar(p, v_, t, blink); else DrawPalace(p, v_, t, blink);
        Dissolve(enter ? s / 9.0 : ask ? 2 - s / 12.0 : ended ? 2 - s / 15.0 : 0);
        return pen_;
    }
    if (enter) {
        const bool from = v_.old >= 0, right = v_.room().side; const num k = from ? 1 - Ease(static_cast<num>(s) / kScroll) : 0;
        const int h = v_.move == 'h' ? (right ? -VW : VW) : 0, d = v_.move == 'u' ? -VH : v_.move == 'd' ? VH : 0, x = Round(h * k), y = Round(d * k);
        if (from) { if (stage_[b_].room != v_.old) std::swap(a_, b_); p.x = x - h; p.y = y - d; Show(b_, v_.old); }
        // in at one side: at once where the rooms lie side by side, else when the picture has nearly come to rest
        const num f = h ? Clamp((s - 4.0) / (kScroll - 6)) : Clamp((s - kScroll / 2.0) / (kScroll / 2.0 - 2)), z = std::sin(kPi * Mod(f * 2, 1)) * 5; const int i = v_.room().s;
        p.x = x; p.y = y; hx = Round(Tx(i) + (right ? 34 : -34) * (1 - f)); hy = Ty(i);
        Show(a_, v_.room_n);
        if (h || f) { Face o; o.face = me.face; o.pose = z > 3 ? Pose::kJump : Pose::kFall; p.Face(hx, hy - z, o); }
        if (!from) Dissolve(1 - (s - 10) / 14.0);
        return pen_;
    }
    const num f = static_cast<num>(me.hop) / kHop, g = me.hop ? f : 1;
    hx = Round(Tx(me.from) + (Tx(me.i) - Tx(me.from)) * g); hy = Round(Ty(me.from) + (Ty(me.i) - Ty(me.from)) * g); hz = me.hop > 1 ? 28 * f * (1 - f) : 0;
    Show(a_, v_.room_n); Figures();
    for (const Bit& b : bits_) if (b.life > 0) p.Rect(Round(b.x), Round(b.y), b.c || b.life < 14 ? 1 : 2, 1, b.c ? b.c : Cut(b.life) & 4 ? kWhite : kLamp);
    if (st == State::kLook) Wish();
    // how many small things have been found, at the upper right
    if (st == State::kFound && s > 8) { int w = 0; for (int n = v_.score; n; n /= 10) ++w; Number(pen_, v_.score, VW - 11 - w * 5, s < 16 ? 6 : 7, kPaint['k'], kPaint['f']); }
    Dissolve(ask ? s / 11.0 : ended ? s / 13.0 : 0);
    return pen_;
}
void View::Show(int stage, int room) {
    S = &stage_[stage]; q = &v_.rooms[room]; C = &kTone[q->type]; now = stage == a_ ? v_.state : State::kNone; wide = now == State::kNone || now == State::kAsk || (now == State::kFound && v_.s > 18);
    if (S->room != room) { S->room = room; Paint(*S, *q); }
    Light(); Put(); Dots(); Alive(v_.since, now == State::kLook); Doors(); Chain();
}
// a new one: it is painted, its colours are counted, and their five tones are made
void View::Paint(Stage& s, const Room& room) {
    PaintRoom(page_, room, mirror_); s.inks = 0;
    uint8_t first[64]; std::memset(first, 255, sizeof first);      // where to begin to look for a colour
    for (int i = 0; i < N; ++i) {
        const uint32_t c = page_.data[i]; if (i && c == page_.data[i - 1]) { s.ink[i] = s.ink[i - 1]; continue; }
        uint8_t& h = first[(c ^ c >> 7 ^ c >> 15) & 63]; int k = h < s.inks ? h : 0;
        if (k >= s.inks || s.tone[3][k] != c) for (k = 0; k < s.inks && s.tone[3][k] != c;) ++k;
        if (k == s.inks) { if (k == kInksMax) --k; else { ++s.inks; for (int j = 0; j < 5; ++j) s.tone[j][k] = kInk | Tone(c & 0xffffff, j, *C); } }
        s.ink[i] = h = static_cast<uint8_t>(k);
    }
    const uint32_t n = (*C)['N'], m = (*C)['M'], haze[5] = {n, Mix(n, kMoon, 0.2), Mix(n, m, 0.3), Mix(n, m, 0.6), Mix(n, m, 0.85)};
    for (int k = 0; k < 5; ++k) s.haze[k] = kInk | haze[k];
}

// ---- how much light falls where
// Rings: share of the radius (of its square), light, from the middle outwards; the first that holds a pixel counts. The rows are filled from
// edge to edge; an edge moves by few pixels from row to row
void View::Glow(num cx, num cy, num rx, num ry, const Ring* rings, int n, int flag) {
    const int xa = std::max(0, Floor(cx - rx)), xb = Floor(std::min(VW - 1.0, cx + rx)), ya = std::max(0, Floor(cy - ry)), yb = Floor(std::min(VH - 1.0, cy + ry)); if (xa > xb) return;
    for (int x = xa; x <= xb; ++x) { const num d = (x - cx) / rx; dx_[x] = d * d; }
    const int mid = std::clamp(Round(cx), xa, xb); int l[4], r[4]; for (int k = 0; k < n; ++k) { l[k] = mid; r[k] = mid - 1; }
    for (int y = ya; y <= yb; ++y) {
        const num d = (y - cy) / ry, dy = d * d; int from = mid, to = mid - 1; uint8_t* row = lv + y * VW;
        const auto fill = [&](int a, int b, int c) { for (int x = a; x < b; ++x) row[x] = static_cast<uint8_t>(std::max(row[x] & 15, c) | (row[x] & 16) | flag); };
        for (int k = 0; k < n; ++k) {
            const num share = rings[k].share; const auto in = [&](int x) { return !(dx_[x] + dy > share); };
            while (r[k] >= mid && !in(r[k])) --r[k];
            while (r[k] < xb && in(r[k] + 1)) ++r[k];
            while (l[k] < mid && !in(l[k])) ++l[k];
            while (l[k] > xa && in(l[k] - 1)) --l[k];
            if (r[k] < mid && l[k] == mid) continue;      // it does not reach this row
            if (l[k] < from) { fill(l[k], from, rings[k].light); from = l[k]; }
            if (r[k] > to) { fill(to + 1, r[k] + 1, rings[k].light); to = r[k]; }
        }
    }
}
void View::Lit(int i, int l, int soft, int flag) {
    const int x0 = Px(i), y0 = Py(i);
    for (int y = y0 - soft; y < y0 + kTileH + soft; ++y) for (int x = x0 - soft; x < x0 + kTileW + soft; ++x) {
        const int k = TileOf(x, y); if (k < 0) continue;
        uint8_t& a = lv[y * VW + x]; a = static_cast<uint8_t>(std::max(a & 15, k == i ? l : 3) | (a & 16) | (k == i ? flag : 0));
    }
}
void View::All(int l) { std::memset(lv, l | kSeen, N); }
void View::Storm(int s) { if (const int f = Flash(s)) All(f * 2 + 2); }
// a straight edge of light, slanting: full on the right side of it, or on the left
void View::Edge(num at, bool right, int l) {
    static constexpr int kFrom[4] = {-4, 0, 3, 6}; const int light[4] = {3 | kSeen, (l - 2) | kSeen, (l - 1) | kSeen, l | kSeen};
    for (int y = 0; y < VH; ++y) {
        const num o = (y - 32) * 0.55; uint8_t* row = lv + y * VW; int a[5]; a[4] = VW;
        for (int k = 0; k < 4; ++k) {      // the first pixel that is further than this
            const auto in = [&](int x) { return x - at - o > kFrom[k]; }; int x = static_cast<int>(Clamp(std::floor(at + o) + kFrom[k], 0, VW));
            while (x > 0 && in(x - 1)) --x;
            while (x < VW && !in(x)) ++x;
            a[k] = x;
        }
        for (int k = 0; k < 4; ++k) for (int x = a[k]; x < a[k + 1]; ++x) { uint8_t& c = row[right ? x : VW - 1 - x]; c = static_cast<uint8_t>(std::max<int>(c, light[k])); }
    }
}
// the reading lamp goes along the way, tile by tile; the lamp in the cellar swings
View::Spot View::Reading() const {
    const Path& w = q->path; const num k = Clamp(static_cast<num>(v_.since) / q->pace - 0.35, 0, w.n - 1); const int i = Floor(k), a = w[i], b = i + 1 < w.n ? w[i + 1] : a; const num u = Clamp((k - i) * 2.2 - 0.6), f = u * u * (3 - 2 * u);
    return {Round(Tx(a) + (Tx(b) - Tx(a)) * f), Round(Ty(a) + (Ty(b) - Ty(a)) * f)};
}
num View::Hang() const { return now == State::kLook ? Swing(*q, v_.s) : 80 + std::sin(static_cast<num>(t) / kBeat * kPi / 2) * 16; }
// the room shows itself, each kind in its own way: s steps, and what is left
void View::ShowItself(int s, int left) {
    switch (q->type) {
        case kHall: All(s < 4 || (left < kBeat && left % 16 > 12) ? 4 : 6); break;
        case kLibrary: { const Spot a = Reading(); Glow(a.x, a.y - 5, 30, 20, kSoft, 4, kSeen); break; }
        case kKitchen: if (s > 4) Edge(Shut(*q, s), !q->side, s < 8 ? 4 : 6); break;
        case kGreenhouse: if (s > 8) Edge(Cloud(*q, s), true, s < 12 ? 4 : 6); break;
        case kAttic: Storm(s); break;
        case kCellar: { const num w = s < 8 || left < 6 ? 0.6 : 1; if (s > 4) Glow(Swing(*q, s), 50, 50 * w, 60 * w, kSoft, 4, kSeen); break; }
        default: for (int i = 0; i < q->path.n && i * q->pace <= s; ++i) Lit(q->path[i], left < 10 ? 4 : 6, 0, kSeen);
    }
}
void View::Light() {
    const Me& me = v_.me; const int s = v_.s, T = q->type; const bool dark = now == State::kDark, look = now == State::kLook, found = now == State::kFound, oops = now == State::kOops; const num w = (s - 3) * 7;
    std::memset(lv, 0, N);
    if (wide && (!found || w > 175)) All(6);
    else {
        // what is never quite dark: glass, the open sky, a round window, the fire in the stove, the lamp in the cellar, the three candles
        if (T == kGreenhouse) std::memset(lv, 2, 26 * VW);
        if (T == kObservatory) std::memset(lv, 4, 31 * VW);
        if (T == kAttic) { static constexpr Ring k[] = {{0.6, 2}, {1, 1}}; Glow(56, 13, 12, 12, k, 2); }
        if (T == kKitchen) Glow(q->side ? 50 : 109, 26, 17, 11, kEmber, 2);
        if (T == kCellar && !look) Glow(Hang(), 50, 20, 26, kEmber, 2, kSeen);
        if (v_.lights && now != State::kEnter) Glow(80, 8, 14 + v_.lights * 5, 12, kFace, 3);
        if (look) { if (!q->echo) ShowItself(s, q->light - s); else if (Flicker(s)) All(6); if (s > q->light - 3) return; }
        if (dark && T == kAttic) Storm(v_.since);
        // the tiles one has remembered, the newest the warmest
        if (dark || found || oops) for (int i = 0; i < 32; ++i) { if (v_.known[i]) Lit(i, v_.stamp[i] > v_.t - 26 ? 5 : 4); if (v_.bloom[i]) Glow(Tx(i), Ty(i) - 5, 34, 23, kSoft, 4); }
        if (dark && s < 18 && v_.cut) { const num r = 170 * (1 - Ease(s / 18.0)); Glow(hx, hy - 6, r, r * 0.8, kSoft, 4, kSeen); }
        if (oops) {
            if (v_.how == How::kFall && s < 60) Lit(s < 50 ? me.i : me.from, 6, 2);
            if (v_.lights && s > 36 && s >> 1 != 21) All(s < 40 ? 5 : s > 87 ? 4 : 6);
            if (s < 34) return;
        }
        if (found) {
            const num z = std::max(9.0, w); const Ring k[] = {{std::max(0.0, 1 - 26 / z), 6}, {std::max(0.0, 1 - 14 / z), 7}, {0.9, 8}, {1, 7}};
            Glow(Tx(me.i), Ty(me.i) - 6, z, z * 0.9, k, 4, kSeen);
        } else {
            if (dark || look) Lit(me.hop && me.hop <= kHop / 2 ? me.from : me.i, 6, 2);
            // the glow round the face: smaller as the candle burns down, larger for one who stands still and looks
            size_ += ((dark ? (me.still > kStill ? 1.5 : 0.6 + 0.4 * std::min(1.0, 1.6 * v_.wax / v_.full)) : 1) - size_) * 0.15;
            const num k = size_ * (dark && v_.wax < 3 * kBeat && (t >> 2) % 3 == 0 ? 0.9 : 1); Glow(hx, hy - 10, 27 * k, 24 * k, kFace, 3);
        }
    }
    // through the open door light falls on the floor
    if (wide) { static constexpr Ring k[] = {{0.35, 8}, {1, 7}}; Glow(q->side ? 6 : 153, Py(q->e) + 5, 28, 15, k, 2, kSeen); }
}
// the light at a place, as a tone; a colour in the light of that place
int View::At(int x, int y) const { const int l = lv[std::clamp(y, 0, VH - 1) * VW + std::clamp(x, 0, VW - 1)] & 15; return kPair[l & 1 ? l + 9 : l]; }
uint32_t View::InkAt(uint32_t c, int x, int y) const { return Tone(c, At(x, y), *C); }
// the picture out of the five tones, or a part of it once more
void View::Put(int x0, int y0, int x1, int y1) {
    const uint32_t sky = q->type == kObservatory ? S->haze[0] : 1;
    x0 = std::max(x0, -p.x); x1 = std::min(x1, VW - p.x); y1 = std::min(y1, VH - p.y);
    for (int y = std::max(y0, -p.y); y < y1; ++y) {
        const uint8_t *l = lv + y * VW, *ink = S->ink + y * VW; uint32_t* o = pen_.data; const int move = (y + p.y) * VW + p.x;
        for (int x = x0; x < x1; ++x) {
            const int k = kPair[(l[x] & 15) + ((x + y) & 1) * 9], i = TileOf(x, y); const uint32_t c = S->tone[k][ink[x]];
            o[move + x] = i >= 0 && ((l[x] < 16 && !v_.known[i]) || (k < 3 && c == sky)) ? S->haze[k] : c;
        }
    }
}
// faint marks where the tiles meet, so that one can count; in the observatory the small stars go on for ever
void View::Dots() {
    if (now == State::kNone || now == State::kFound) return;
    const uint32_t c = Mix((*C)['N'], (*C)['M'], 0.55);
    for (int i = 0; i < 45; ++i) { const int x = std::min(kX0 + i % 9 * kTileW, 151), y = std::min(kY0 + i / 9 * kTileH, 79); if (!(lv[y * VW + x] & 15)) p.Dot(x, y, c); }
    if (q->type == kObservatory) for (int i = 0; i < 128; ++i) { const int a = i * 73 % 211, z = i & 31, x = Px(z) + a % 18, y = Py(z) + a * 7 % 12; if (!v_.known[z] && lv[y * VW + x] < 16) p.Dot(x, y, i & 96 ? kPaint['j'] : (t + i * 9) % 190 < 14 ? kWhite : kPaint['Z']); }
}

// ---- what moves in a room by itself: s the steps since its light went on, look: it shows itself now
void View::Alive(int s, bool look) {
    switch (q->type) {
        case kHall: {      // the clock; and the eyes of the portrait follow one through the dark
            if (now == State::kDark && t % 170 > 7) for (int x : {51, 58}) p.Rect(x + (hx > 74 ? 2 : hx < 38 ? -2 : 0), hy > 60 ? 11 : 10, 2, 3, kPaint['x']);
            const int k = Round(std::sin(static_cast<num>(t) / kBeat * kPi) * 3); const uint32_t c = InkAt(kLamp, 35, 20); p.Line(35, 17, 35 + k, 23, c); p.Rect(34 + k, 23, 3, 2, c);
            break;
        }
        case kLibrary: {
            const Spot a = look ? Reading() : Spot{q->side ? 20 : 140, 0}; const int x = a.x;
            for (int k = 9; k < a.y - 14; ++k) for (int u = -((k + 2) / 3); u <= k / 3; ++u) if ((x + u + k) & 1 && x + u > 8 && x + u < 152 && lv[k * VW + x + u] < 16) p.Dot(x + u, k, kPaint['e']);
            p.Rect(x - 1, 3, 2, 3, InkAt(kPaint['c'], x, 4)); p.Rect(x - 4, 6, 9, 2, look ? kPaint['m'] : InkAt(kPaint['m'], x, 6)); p.Rect(x - 5, 8, 11, 1, look ? kFlame : Mix(kLamp, (*C)['N'], 0.45));
            break;
        }
        case kKitchen: {      // the fire, where nothing stands before it; the light of the refrigerator
            const uint32_t *full = S->tone[3], o = kInk | kPaint['o'], r = kInk | kPaint['p'];
            for (int y = 25; y < 28; ++y) for (int x = y == 25 ? 40 : 0; x < VW; ++x) { const uint32_t c = full[S->ink[y * VW + x + (y < 26 && t % 37 < 19)]]; if (c == o || c == r) p.Dot(x, y, c); }
            if (look && s > 4 && s < q->light - 2) Boxes(p, "w4dfh x4lf16o460c3k a6g35 cbi53 mcq64", kPaint, 131, 0, q->side ? VW : 0);
            break;
        }
        case kAttic: {
            const bool f = (now == State::kDark || look) && Flash(s) > 1; static constexpr uint8_t kBolt[4][2] = {{60, 6}, {57, 11}, {60, 13}, {57, 19}};
            for (int i = 0; i < 9; ++i) { const int y = (t * 2 + i * 29) % 26, x = 51 + i * 7 % 15 - (y >> 2); if ((x - 58) * (x - 58) + (y - 7) * (y - 7) < 44) p.Rect(x, y + 6, 1, 2, kPaint[f ? 'G' : 'C']); }
            if (f) for (int i = 0; i < 3; ++i) p.Line(kBolt[i][0], kBolt[i][1], kBolt[i + 1][0], kBolt[i + 1][1], kWhite);
            break;
        }
        case kCellar: {
            const int x = Round(Hang()); const num u = (x - 80) / 62.0; const int y = 14 - Round(u * u * 3); const bool on = look && s > 4;
            p.Line(80 + (x - 80) * 0.2, 0, x, y - 4, kPaint['k']); p.Rect(x - 3, y - 4, 7, 2, kPaint['t']); p.Disc(x, y, 2.4, on ? kWhite : Mix(kPaint['o'], (*C)['N'], 0.45)); if (on) p.Ring(x, y, 3.4, kLamp);
            break;
        }
        case kObservatory: {      // as above, so below: the stars over the wall show the way
            const Path& w = q->path; const auto X = [](int i) { return 16 + (i & 7) * 6; }; const auto Y = [](int i) { return 7 + (i >> 3) * 4; }; const int on = t / 14 % (w.n + 9);
            for (int i = 1; i < w.n; ++i) p.Line(X(w[i - 1]), Y(w[i - 1]), X(w[i]), Y(w[i]), kPaint['Z']);
            for (int i = 0; i < w.n; ++i) p.Rect(X(w[i]) - 1, Y(w[i]) - 1, 2, 2, i == on ? kWhite : i == w.n - 1 ? kLamp : kPaint['r']);
            break;
        }
        default: break;
    }
}
// the doors: closed until the thing is found; then light comes in from the next room
void View::Leaf(bool right, int i, bool on) {
    const int x = right ? 152 : 0, y = Py(i) - 13, u = right ? 150 : 9; const auto c = [&](uint32_t z) { return InkAt(z, u, y + 13); };
    if (on) { p.Rect(x, y, 8, 24, kLamp); p.Rect(right ? x : 7, y, 1, 24, kWhite); }
    else { p.Rect(x + 2, y, 4, 24, c(kPaint['a'])); p.Rect(right ? 154 : 5, y, 1, 24, c(kPaint['b'])); p.Rect(right ? 155 : 4, y + 12, 1, 2, c(kLamp)); }
}
void View::Doors() {
    if (now != State::kEnter || v_.s > kScroll - 7) Leaf(q->side, q->s, false);
    Leaf(!q->side, q->e, wide);
}
// the ring with the three candles: how many tries are left, and how far the present one has burnt down
void View::Chain() {
    const int n = v_.lights; const uint32_t c = kPaint[n ? 'u' : 'k'], g = kPaint[n ? 'c' : 't']; const bool dark = now == State::kDark, low = dark && v_.wax < 3 * kBeat && (t >> 2) % 3 == 0, high = now == State::kNone || now == State::kLook || now == State::kFound;
    p.Rect(79, 0, 2, 4, c); p.Line(79, 4, 71, 11, c); p.Line(80, 4, 88, 11, c); Boxes(p, "g01m1001111l011", Inks{{'g', g}}, 69, 11);
    for (int i = 0; i < 3; ++i) {
        const bool last = i == n - 1; const int x = 72 + i * 8, h = i >= n ? 1 : last && (dark || now == State::kOops) ? 1 + Ceil(4 * Clamp(static_cast<num>(v_.wax) / v_.full)) : 5, y = 12 - h, f = (t + i * 11) / 6 % 4;
        p.Rect(x, y, 2, h, i < n ? kPaint['f'] : Mix(kPaint['f'], (*C)['N'], 0.7));
        if (i >= n || (last && low)) continue;
        p.Dot(x + (f & 1), y - 1, kPaint['o']); p.Rect(x, y - 3, 2, 2, kLamp); p.Dot(x + (f > 1), y - 4, kFlame);
        if (high) { p.Dot(x + (f < 2), y - 5, kLamp); p.Rect(x, y - 4, 2, 1, kFlame); }
    }
}

// ---- the smiley, the thing, the cat
void View::Figures() {
    const State st = v_.state; const Me& me = v_.me; const Cat& c = v_.cat; const bool cat = v_.has_cat, found = st == State::kFound || st == State::kAsk; const int s = v_.s, T = q->type, i = v_.thing();
    const auto light = [&](int z) { return lv[(Ty(z) - 4) * VW + Tx(z)]; };
    // where the cat is: she carries the thing
    int cx = 0, cy = 0, up = 0;
    if (cat) { const num f = c.hop ? c.hop / 14.0 : 1; cx = Round(Tx(c.from) + (Tx(c.i) - Tx(c.from)) * f); cy = Round(Ty(c.from) + (Ty(c.i) - Ty(c.from)) * f); up = Round(std::sin(kPi * c.hop / 14) * 3); }
    const bool held = cat && c.has; const int x = held ? cx : Tx(i), y = held ? cy : Ty(i); const bool seen = At(Tx(i), Ty(i) - 4) > 1 && (v_.known[i] || light(i) > 15);
    const auto item = [&] {
        if (found) { if (s < 40 && st != State::kAsk) ThingOf(p, q->kind, hx, hy - 31 - Round(hz + 4 * Ease(s / 9.0)) + std::max(0, s - 32) * 2); return; }
        if (seen) {      // just behind the head it looks out over it; or it lies on the cat
            p.Rect(x - 4, y - 1, 9, 1, Mix((*C)['L'], 0, 0.35));
            ThingOf(p, q->kind, x, y - 7 - up - Round(std::sin(static_cast<num>(t) / kBeat * kPi) * 0.8) - (i == me.i - 8 || (cat && c.at < 0 && c.i == i) ? 6 : 0)); return;
        }
        // a glint now and then where it is dark
        const int g = (t + 11) % (q->n < 7 ? 96 : 192), a = x - 2; const uint32_t k = kPaint['x']; if (g > 11 || st != State::kDark) return;
        if (g > 2 && g < 10) Boxes(p, "k13131331", Inks{{'k', k}}, a - 2, y - 8);
        p.Dot(a, y - 6, g < 3 || g > 9 ? k : kWhite);
    };
    // what stands in the row before them covers their feet
    const auto behind = [&](int i) { for (int z = i + 7; z < i + 10; ++z) if (q->At(z) == '#' && std::abs((z & 7) - (i & 7)) < 2) Put(Px(z), Py(z) - 9, Px(z) + kTileW, Py(z)); };
    const auto beast = [&] { if (cat && st != State::kAsk) { DrawCat(cx, cy - up); behind(c.i); } };
    const auto self = [&] { if (st == State::kOops) Falls(); else Walks(); if (!me.hop) behind(me.i); };
    // flowers: those in front of it stand before it, all others behind
    const auto flora = [&](int i, int to) {
        for (; i < to; ++i) if (const bool on = v_.bloom[i]; i != me.i && (on || ((q->flowers >> i & 1) && light(i) > 15)))
            p.Draw(kFlower, Tx(i) - 3, Ty(i) - 9, Inks{{'w', kPaint[on ? 'f' : 'q']}, {'l', on ? kFlame : kPaint['O']}, {'y', on ? kWhite : kPaint['o']}, {'g', kPaint['m']}});
    };
    const int row = (me.i | 7) + 1; flora(0, row);
    // what lies further back is painted first
    const auto both = [&] { if (cat && c.i < i - 3) { beast(); item(); } else { item(); beast(); } };
    if (!found && i >> 3 > me.i >> 3) { self(); both(); } else if (found) { beast(); self(); item(); } else { both(); self(); }
    if (st == State::kOops && T == kKitchen && v_.how == How::kFall && s > 5 && s < 50) Boxes(p, "d10hc h10h111194315 c0bj2 ei772", kPaint, hx - 9 + (s < 26 ? Round(std::sin(s * 1.5) * 1.4) : 0), hy - 26);      // a pot on the head
    flora(row, 32);
    // where a press would lead
    if ((st == State::kDark || (st == State::kLook && s > 26)) && v_.point && v_.hover != me.i) {
        const int to = v_.goal < 0 ? v_.hover : v_.goal;
        if (!me.hop) { if (!v_.traced) { v_.trace = v_.Route(to, true); v_.traced = true; } for (int k = 1; k < v_.trace.n - 1; ++k) p.Rect(Tx(v_.trace[k]) - 1, Ty(v_.trace[k]) - 5, 2, 1, kPaint['C']); }
        Boxes(p, "l11311113e131g1131a311813ea31g813", kPaint, Px(to), Py(to));
    }
}
void View::DrawCat(int x, int y) {
    const Cat& c = v_.cat; const int l = At(x, y - 3); const bool left = c.hop ? c.from % 8 > c.i % 8 : Tx(c.i) > hx, sleeps = !c.eyes && c.at < 0, sits = !sleeps && !c.hop; const Art& a = sleeps ? kSleep : c.hop ? kWalk : kSit;
    const uint32_t k = Tone(0x1c1b1f, l, *C), m = Tone(kPaint['H'], l, *C);
    if (l || !sleeps) p.Draw(a, x - (a.w >> 1) + (sits && c.at >= 0 ? (left ? -6 : 6) : 0), y - a.h + 1, Inks{{'k', k}, {'m', m}, {'y', sleeps || t % 97 < 6 ? k : kLamp}}, !left);
    if (sleeps && l > 2 && t % 64 < 40) { const int u = t % 64 / 14; Boxes(p, "m002111110221", Inks{{'m', m}}, x + 3 + u * 2, y - 10 - u * 3); }
}
void View::Walks() {
    const State st = v_.state; const Me& me = v_.me; const int s = v_.s, h = me.hop; const bool up = me.dir == -8, down = me.dir == 8; int x = hx;
    Face o; o.face = me.face; o.front = (up || down) && st != State::kLook; o.eyes = Blink(blink_ < 0); o.look[1] = up ? -1 : down ? 1 : 0; o.tail = h ? -me.face : 0;
    if (h) { o.pose = h < 2 ? Pose::kStand : h < kHop * 0.55 ? Pose::kJump : Pose::kFall; o.squash = h < 2 ? 2 : h < 4 ? -1 : 0; }
    else if (me.bump) { if (me.dir * me.dir < 2) x += Round(me.dir * 2 * std::sin(me.bump / 8.0 * kPi)); o.eyes = Eyes::kTight; o.mouth = Mouth::kFlat; }
    else if (me.land < 5) o.squash = me.land < 3 ? 2 : 1;
    if (st == State::kFound) { o.mouth = Mouth::kOpen; if (s < 30 && !h) { o.front = true; o.look[0] = 0; o.look[1] = -1; } }
    else if (st == State::kLook) { o.look[0] = 1; o.look[1] = s % 80 < 40 ? 0 : -1; }
    else if (!h && me.still > 30) { o.mouth = Mouth::kFlat; o.front = true; o.look[0] = me.still % 90 < 45 ? 1 : -1; o.look[1] = 0; }
    if (At(x, hy + 1) > 1) p.Rect(x - 6, hy - 1, 13, 1, Mix((*C)['L'], 0, 0.45));
    p.Face(x, hy - Round(hz), o);
}
// a moment in the air, as in a cartoon; then down, behind the edge; and out again
void View::Falls() {
    const Me& me = v_.me; const int s = v_.s; const bool sky = q->type == kObservatory;
    Face o; o.face = me.face; o.front = true; o.eyes = Blink(blink_ < 0);
    if (v_.how == How::kWax) { o.mouth = s < 40 ? Mouth::kO : Mouth::kSmile; p.Face(hx, hy, o); return; }
    o.eyes = Eyes::kTight;
    if (s < 50) {
        o.mouth = Mouth::kO;
        if (q->type == kKitchen) { o.squash = s < 4 ? 2 : 0; p.Face(hx, hy - (s < 4 ? 2 : 0), o); return; }
        const int deep = s < 9 ? 0 : Round((s - 9) * (s - 9) * 0.16);
        // only what is above the edge of the hole is seen
        if (deep < 29) { o.front = s < 9; o.pose = Pose::kFall; o.eyes = s < 9 ? Eyes::kOpen : Eyes::kTight; o.look[1] = s < 5 ? 0 : 1; p.Face(hx, hy - 1 + deep, o); Put(0, Py(me.i) + kTileH - 1); Dots(); }
        // from the sky one comes down again where one stood
        else if (sky) { const num u = 1 - Clamp((s - 30) / 18.0); p.Face(Tx(me.from), Ty(me.from) - Round(u * u * 60), o); }
        return;
    }
    const num f = sky ? 1 : Clamp((s - 50) / 12.0); hx = Round(Tx(me.from) + (Tx(me.i) - Tx(me.from)) * f); hy = Round(Ty(me.from) + (Ty(me.i) - Ty(me.from)) * f);
    o.pose = f < 1 ? Pose::kJump : Pose::kStand; o.squash = f < 1 || s > 65 ? 0 : 2; o.eyes = s < 78 ? Eyes::kTight : Eyes::kOpen; o.mouth = s < 78 ? Mouth::kFlat : Mouth::kSmile;
    p.Face(hx + (f < 1 || s < 66 || s > 77 ? 0 : Round(std::sin(s * 1.1))), hy - Round(std::sin(kPi * f) * 14), o);
}
// what is looked for in this room
void View::Wish() {
    const int s = v_.s, end = q->echo ? 60 : q->n ? 52 : 90, x = std::clamp(hx + (q->side ? -34 : 10), 10, 126);
    if (s > 5 && Thought(p, x, 9, 24, 17, hx + (q->side ? -8 : 8), std::max(30, hy - 24), std::min((s - 6) / 8.0, (end - s) / 5.0))) ThingOf(p, q->kind, x + 12, 17);
}
// to the dark and out of it: 0 the picture, 1 night; pixels go in the order of a small table
void View::Dissolve(num k) {
    if (!(k > 0)) return;
    static constexpr uint8_t kBayer[] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    const num most = std::min(1.0, k) * 16;
    for (int j = 0; j < 16; ++j) if (kBayer[j] < most) for (int y = j >> 2; y < VH; y += 4) for (int x = j & 3; x < VW; x += 4) pen_.data[y * VW + x] = kInk | 0x0f0d13;
}

}  // namespace games::palace_
