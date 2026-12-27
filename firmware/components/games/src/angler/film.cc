#include "games/portrait.h"
#include "film.h"
#include "few.h"

#include "tale.h"

namespace games::tide {
namespace { uint32_t Hash(int a, int b) { uint32_t h = static_cast<uint32_t>(a) * 374761393u + static_cast<uint32_t>(b) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); } }
// ---- the reel ----
void Reel::Rays(fl cx, fl cy, fl from, uint32_t c, int many) const {
    const int k = static_cast<int>(t * 20); for (int i = 0; i < many; ++i) { const uint32_t h = Hash(i + 7, k); const fl a = (i + (h & 255) / 255.0f) * 6.2832f / many, r0 = from + (h >> 8 & 31), s = std::sin(a), q = std::cos(a); const int w = 1 + (h >> 14 & 1); for (fl r = r0; r < 130; r += 1) { const int x = R(cx + q * r), y = R(cy + s * r); if (x < 0 || y < 0 || x >= p.w || y >= p.h) { if (r > 90) break; continue; } p.Rect(x, y, r > r0 + 26 ? w + 1 : w, 1, c); } }
}
void Reel::Tremble(fl k) const {
    if (k < 0.3f) return; const int dx = R(std::sin(t * 71) * k), dy = R(std::sin(t * 57 + 1) * k * 0.8f); if (!dx && !dy) return; Pen& s = Scratch(1); std::memcpy(s.data, p.data, static_cast<size_t>(p.w) * p.h * 4);
    if (p.fine) p.fine->Shift(-2 * dx, -2 * dy);
    for (int y = 0; y < p.h; ++y) for (int x = 0; x < p.w; ++x) p.data[y * p.w + x] = s.data[std::clamp(y + dy, 0, p.h - 1) * p.w + std::clamp(x + dx, 0, p.w - 1)];
}

void Reel::Title(const char* big, const char* small, fl from) const {
    if (t < from) return; char b[80]; int n = static_cast<int>((t - from) * 16), i = 0; while (big[i] && n > 0 && i < 76) { b[i] = big[i]; ++i; while ((big[i] & 0xc0) == 0x80) b[i] = big[i], ++i; --n; } b[i] = 0;
    Script s; s.ink = kPaper; s.edge = 0x14131c; s.align = Align::kLeft; const int k = LettersWidth(big, 2) <= 148 ? 2 : 1; Letters(p, b, 8, 66, k, s); if (Q(from + 0.9f, from + 1.3f) > 0) tide::Say(p, small, 9, 80, Tint(0x3a3642, kWarm, Ease(from + 0.9f, from + 1.3f)), Align::kLeft, 1, 0x14131c);
}

// The portrait of a neighbour, coming out of the dark: k 0..1. Until it is all there it is as coarse as the rest of the picture.
void NearFace(Pen& p, int who, int x, int y, fl k) {
    PutFace(p, who, x, y, 46); if (k > 0.97f) return; const int q = static_cast<int>(Sat(k) * 256);
    for (int j = std::max(0, y); j < std::min(p.h, y + 46); ++j) for (int i = std::max(0, x); i < std::min(p.w, x + 64); ++i) { uint32_t& v = p.data[j * p.w + i]; if (IsFace(v)) v = kInk | ((v & 0xff00ff) * q >> 8 & 0xff00ff) | ((v & 0xff00) * q >> 8 & 0xff00); }
}

void DrawStudy(Pen& p, const Earth& e, fl t, bool points) {
    p.Rect(0, 0, 160, 62, 0x4a3a40); for (int x = 0; x < 160; x += 16) p.Rect(x, 0, 1, 62, 0x43343a); for (int r = 74; r > 8; r -= 11) for (int y = -r; y <= r; ++y) if (y + 20 >= 0 && y + 20 < 62) { const int w = R(std::sqrt(static_cast<fl>(r * r - y * y))); for (int x = 118 - w; x <= 118 + w; ++x) if (x >= 0 && x < 160 && (r % 2 == 0 || (x + y) & 1)) { uint32_t& c = p.data[(y + 20) * 160 + x]; c = Tint(c & 0xffffff, 0xd99a5c, 0.075f) | kInk; } }
    // the window, the chart on the wall, the lamp
    p.Rect(8, 8, 32, 26, 0x2f2530); p.Rect(10, 10, 28, 22, 0x232a48); for (int i = 0; i < 9; ++i) p.Dot(11 + (i * 37) % 26, 11 + (i * 17) % 13, i % 3 ? 0x6a76a0 : 0xf3e6cd); p.Rect(10, 25, 28, 7, 0x1a2038); p.Rect(23, 10, 2, 22, 0x2f2530); p.Rect(6, 34, 36, 2, 0x6b4c3a); Cat(p, 32, 34, t, 1, 0x1c1b1f, true);
    Sheet(p, 52, 7, 34, 23); for (int i = 0; i < 3; ++i) p.Rect(55 + i * 10, 11 + i * 3 % 7, 7, 5 + i % 2 * 3, i == 1 ? 0xb9c79a : 0xcdbf9c); p.Line(58, 24, 70, 18, kBerryC); p.Line(70, 18, 80, 24, kBerryC); p.Dot(80, 24, kBerryC);
    p.Rect(118, 0, 1, 9, 0x2a2630); for (int i = 0; i < 6; ++i) p.Rect(114 - i, 9 + i, 9 + 2 * i, 1, i < 5 ? 0x8d3751 : 0xb0566a); p.Rect(113, 15, 11, 2, kWarm);
    // the one who chooses, behind the desk
    p.Rect(38, 38, 24, 26, 0x5a3f38); p.Rect(39, 36, 22, 3, 0x6b4c3a); p.Rect(41, 41, 18, 1, 0x4e352f); Face f; f.face = 1; f.pose = Pose::kStand; f.bob = std::sin(t * 1.7f) > 0.6f; Cole(p, 50, 65, f);
    p.Rect(0, 62, 160, 24, 0x7a5644); p.Rect(0, 62, 160, 2, 0xa9795a); for (int i = 0; i < 5; ++i) p.Rect(i * 37 % 150, 68 + i * 4, 26, 1, 0x6b4a3a); p.Rect(0, 82, 160, 4, 0x54382f);
    // on it: letters, a mug, the earth on its stand
    Sheet(p, 8, 67, 22, 12); p.Rect(11, 70, 12, 1, kFaint); p.Rect(11, 73, 15, 1, kFaint); p.Rect(136, 62, 9, 10, 0xe2d6c2); p.Rect(145, 64, 2, 1, 0xe2d6c2); p.Rect(146, 65, 1, 3, 0xe2d6c2); p.Rect(145, 68, 2, 1, 0xe2d6c2); p.Rect(137, 63, 7, 1, 0x4a3630); for (int i = 0; i < 6; ++i) p.Dot(140 + R(std::sin(t * 2 + i * 0.8f) * 1.5f), 60 - i * 2, Tint(0x5d4a4c, 0xe2d6c2, 0.5f - i * 0.07f));
    Hoop(p, 96, 44, 22, 0xb98238, -1.9f, 1.75f); p.Rect(92, 65, 9, 3, 0xb98238); p.Rect(87, 68, 19, 3, 0x6b4c3a); p.Rect(87, 68, 19, 1, 0x8f6b50); DrawEarth(p, 96, 44, 18, e);
    if (points) { p.Line(60, 56, 72, 50, kSignal, 3); p.Line(60, 56, 72, 50, 0x100f12, 1); p.Rect(73, 48, 5, 2, kSignal); }
}

// ---- the films ----
namespace {
// Where to? Darkness; the earth; a finger; two eyes; a face; the world trembles. Somebody is choosing where to go fishing.
void Where(Reel& r) {
    App& g = r.g; Pen& p = r.p; const fl t = r.t, light = 6.35f; Earth e; e.lon = 110 + 26 * std::min(t, 3.3f) + (t > light + 0.9f ? (t - light - 0.9f) * 40 : 0); e.lat = 12; e.sun = e.lon - 40; e.tilt = 14;
    r.Hear(0.25f, "old"); r.Say(3.22f, "stamp", 0, fThud); r.Say(3.75f, "drop", 0, fTick); r.Hear(4.6f, "creak"); r.Hear(light, "lamp-on"); r.Beat(light, fTick); r.Hear(light + 1.0f, "creak-rod"); r.Hear(light + 1.35f, "chat", 2);
    if (t < light) {
        r.Black(); const fl near = r.Rush(4.6f, light), up = r.Ease(0.2f, 2.2f); r.Drone(0.10f * up + 0.2f * r.Q(3.3f, 4.6f) * (std::fmod(t, 0.5f) < 0.3f) + 0.75f * near);
        if (t > 3.65f) {      // first only the eyes; then the light runs along the lines from node to node; then the face, lit from below by the earth; at the very last it smiles
            const fl open = r.In(4.14f, 4.22f) ? 0.12f : r.Land(3.65f, 3.95f); Near f; f.body = r.Ease(4.45f, 5.5f); f.net = r.Q(4.3f, 5.45f); f.line = r.Ease(5.05f, 5.6f); f.eyes = (0.74f - 0.2f * near) * open; f.frown = 0.62f; f.smile = 1.3f * r.Ease(5.45f, 6.0f); f.below = 0.85f; DrawNear(p, 80, 38 - 7 * near, 66 + 5 * r.Q(3.65f, 4.6f) + 62 * near, f);
        }
        e.light = 0.12f + 0.4f * r.Ease(0.8f, 3) + 0.4f * near; e.rim = 0.35f + 0.65f * up; const fl press = t > 3.22f ? 2.4f * std::exp(-(t - 3.22f) * 5) : 0; DrawEarth(p, 80, 131 + press + 9 * near, 74, e);
        if (t > 2.3f) { const fl q = r.Land(2.3f, 3.22f); DrawArm(p, 196, 2, Lerp(172, 108, q), Lerp(16, 65, q) + press + 8 * near, 15, 0.9f, LineOf(74 + 40 * near)); if (t > 3.22f && t < 3.7f) for (int i = 0; i < 2; ++i) { const fl a = (t - 3.22f) * 60 - i * 7; if (a > 0) Hoop(p, 106, 66, a, Tint(0x7ca0c0, 0x030306, (t - 3.22f) * 2), 3.4f, 6.1f); } }
        if (near > 0.4f) r.Rays(80, 32, 80 - 22 * near, 0xf3e6cd, 22); r.Tremble(0.8f * r.Q(3.8f, 4.6f) + 3.0f * near); r.Bars(0.6f);
    } else {
        DrawStudy(p, e, t, t < light + 0.9f); r.Flash(light, 0.16f, 0xfff3d6); r.Bars(1 - r.Ease(light + 0.2f, light + 0.6f)); if (t > light + 0.55f) { const char* s = g.T("Now, where shall we fish?", "下次去哪里钓鱼呢？"); const int w = LettersWidth(s) + 10; Sheet(p, 6, 17, w, 16); p.Rect(49, 33, 4, 1, kPaper); p.Rect(50, 34, 2, 1, kPaper); tide::Say(p, s, 11, 29, kPaperInk); }
    }
}
// Under way: the days go by like fence posts, and then there is a shore. n: the water one has come to; how many days, the film reckons itself.
void Voyage(Reel& r) {
    App& g = r.g; Pen& p = r.p; const fl t = r.t, land = 2.5f; const World& w = g.w; r.Hear(0.05f, "horn"); for (int i = 0; i < 4; ++i) r.Hear(0.4f + i * 0.5f, i & 1 ? "drip" : "splash"); r.Hear(land + 0.05f, "gull", 1); r.Beat(land + 0.1f, fNew); r.Drone(t < land ? 0.12f : 0);
    if (t < land) {
        const int m = static_cast<int>(std::fmod(300 + t * 1500, 1440.0f)); const Air a = AirAt(m, static_cast<int>(t * 1.3f) & 1 ? kCloud : kClear, kBlueWater); Heaven(p, a, 50, t * 9, static_cast<int>(t * 3), m); p.Rect(0, 50, 160, 36, a.sea);
        for (int i = 0; i < 34; ++i) { const fl v = 26 + i * 4; const int y = 52 + i, x = R(std::fmod(i * 61 - t * v + 800, 184.0f)) - 12; p.Rect(x, y, 5 + i / 5, 1, Tint(a.sea, a.foam, 0.3f + i * 0.012f)); }
        const int bob = R(std::sin(t * 5) * 1.4f), x = R(Lerp(58, 92, r.Ease(0, land))); Boat(p, w.s.boat, x, 60 + bob, t, a, a.dark > 0.3f); Face f; f.pose = Pose::kStand; f.eyes = std::fmod(t, 1.3f) < 0.1f ? Eyes::kShut : Eyes::kOpen; Cole(p, x + 22, 60 + bob - 9, f); for (int i = 0; i < 7; ++i) p.Rect(x + 34 + i * 2 + (static_cast<int>(t * 14 + i) & 1), 60 - 3 + i + bob / 2, 4, 1, a.foam);
        r.Bars(1);
    } else {
        const int m = w.s.minute < 480 ? 600 : w.s.minute; const Air a = AirAt(m, w.SkyNow(), r.n); const int cam = R(Lerp(64, 24, r.Ease(land, 6.2f))), surf = 58; Heaven(p, a, surf, t, w.Moon(), m, cam); Backdrop(p, a, r.n, cam, surf, t); p.Rect(0, surf, 160, 28, a.sea); Skin(p, a, r.n, cam, surf, t); for (int y = 60; y < 86; ++y) for (int x = 0; x < 160; ++x) p.data[y * 160 + x] = Tint(p.data[y * 160 + x] & 0xffffff, 0x14131c, 0.35f) | kInk;
        r.Title(WaterName(r.n, g.zh), SeasonName(w.SeasonNow(), g.zh), land + 0.35f); r.Flash(land, 0.2f, kPaper);
    }
}
}  // namespace
const FilmRow kFilms[fmOwn] = {{8.6f, 5.4f, Where}, {6.2f, 2.5f, Voyage}};

void DrawLarge(Pen& p, int find, fl x, fl y, int times, fl dark, uint32_t veil) {      // each doubling cuts the corners (the rule known as Scale2x), so the steps stay one pixel wide
    constexpr int W = 136, H = 104; static Pen small(20, 16); static Few one(20, 16); static std::unique_ptr<uint8_t[]> a(new uint8_t[W * H]), b(new uint8_t[W * H]); static int have = -1, size = 0, w = 0, h = 0; const Art& art = kFinds[find].art;
    if (have != find || size != times) { have = find; size = times; small.Clear(); w = std::min(20, art.w + 2); h = std::min(16, art.h + 2); DrawFind(small, find, w / 2, h / 2, 0, 0, false); one.Take(small); for (int v = 0; v < h; ++v) std::memcpy(a.get() + v * W, one.at.get() + v * 20, w);
        for (int k = times; k > 1 && w * 2 <= W && h * 2 <= H; k /= 2) { auto at = [&](int u, int v) { return u < 0 || v < 0 || u >= w || v >= h ? uint8_t{0} : a[v * W + u]; };
            for (int v = 0; v < h; ++v) for (int u = 0; u < w; ++u) { const uint8_t c = at(u, v), n = at(u, v - 1), l = at(u - 1, v), r = at(u + 1, v), d = at(u, v + 1); uint8_t* o = b.get() + v * 2 * W + u * 2; const bool on = n != d && l != r; o[0] = on && l == n ? l : c; o[1] = on && n == r ? r : c; o[W] = on && l == d ? l : c; o[W + 1] = on && d == r ? r : c; }
            a.swap(b); w *= 2; h *= 2; } }
    const int X = R(x) - w / 2, Y = R(y) - h / 2; for (int v = 0; v < h; ++v) for (int u = 0; u < w; ++u) if (const int i = a[v * W + u]) { const uint32_t c = one.Shade(i); p.Dot(X + u, Y + v, dark > 0 ? Tint(c & 0xffffff, veil, dark) : c & 0xffffff); }
}

// ---- the player of the films that are data ----
namespace {
void Glaze(uint32_t& o, uint32_t c, fl k) { o = Tint(o & 0xffffff, c, k) | (o & 0xff000000u); }      // light over a pixel; what is fine there stays fine
const FilmHead* heads = nullptr; const FilmPart* parts = nullptr; int films = -1;
void Open() { if (films >= 0) return; films = 0; const Pack::Block b = Content("films"); if (b.size < 8) return; uint32_t h[2]; std::memcpy(h, b.data, 8); if (b.size != 8 + h[0] * sizeof(FilmHead) + h[1] * sizeof(FilmPart)) return; heads = reinterpret_cast<const FilmHead*>(b.data + 8); parts = reinterpret_cast<const FilmPart*>(heads + h[0]); films = static_cast<int>(h[0]); }
fl Eased(int e, fl q) { switch (e) { case 1: return q; case 2: return q * q * q; case 3: return 1 - (1 - q) * (1 - q) * (1 - q); case 4: { const fl v = 1 - q; return 1 - v * v * (1 + 2.2f * std::sin(q * 9)); } default: return q * q * (3 - 2 * q); } }      // soft, even, slow then sudden, sudden then slow, beyond and back
class Show_ {
public:
    Show_(Reel& r, const FilmHead& f, int pick) : r_(r), g(r.g), p(r.p), f_(f), pick_(pick) {}
    void Play() { for (int i = 0; i < f_.parts; ++i) { const FilmPart& q = parts[f_.first + i]; const fl a = q.from * 0.01f, b = q.to * 0.01f; if (!Is(q.when)) continue; if (q.op == jSound) { r_.Hear(a, kNames[std::min<int>(q.aux, kNameN - 1)], q.k[0] / 100); continue; } if (q.op == jFeel) { r_.Beat(a, static_cast<Beat>(std::min<int>(q.aux, fBeats - 1))); continue; } if (!r_.In(a, b)) continue; Part(q, a, b); } }
    static constexpr const char* kNames[] = {"old", "stamp", "drop", "creak", "lamp-on", "creak-rod", "chat", "horn", "splash", "drip", "gull", "thunder", "foghorn", "bubbles", "snap", "strain", "whoosh", "fanfare", "coin", "door", "friend", "flee", "paper", "page", "gulp", "nope", "built", "lift", "letter", "tick", "thud", "drag", "notice", "place"};
    static constexpr int kNameN = sizeof kNames / sizeof *kNames;
private:
    bool Is(int w) const { const World& v = g.w; const int m = v.s.minute; switch (w) { case kIfDay: return m > 6 * 60 && m < kNightFall; case kIfNight: return m <= 6 * 60 || m >= kNightFall; case kIfHome: return !v.Abroad(); case kIfAbroad: return v.Abroad(); case kIfWet: return v.SkyNow() == kRainy || v.SkyNow() == kStormy; case kIfOne: case kIfTwo: case kIfThree: return pick_ == w - kIfOne; case kIfBig: return g.got.mm10 >= 1000; case kIfSmall: return g.got.mm10 < 1000; default: return true; } }
    void Part(const FilmPart& q, fl a, fl b) {
        const fl u = Eased(q.ease, Sat((r_.t - a) / std::max(0.01f, b - a))), x = Lerp(q.x[0] * 0.1f, q.x[1] * 0.1f, u), y = Lerp(q.y[0] * 0.1f, q.y[1] * 0.1f, u), s = Lerp(q.s[0] * 0.1f, q.s[1] * 0.1f, u), k = Lerp(q.k[0] * 0.01f, q.k[1] * 0.01f, u), t = r_.t; const char* text = q.text != 0xffff ? Text(xFilm + q.text * 2 + g.zh) : ""; World& w = g.w; const int water = w.Now();
        const uint32_t c = kInks[q.aux % 10];
        switch (q.op) {
            case jBlack: r_.Black(q.aux ? c : 0x030306); break;
            case jScene: { const Air air = AirAt(w.s.minute, w.SkyNow(), water); const int surf = R(y); Heaven(p, air, surf, t, w.Moon(), w.s.minute, R(x)); Backdrop(p, air, water, R(x), surf, t); p.Rect(0, surf, 160, 86 - surf, air.sea); for (int j = surf; j < 86; ++j) p.Rect(0, j, 160, 1, Tint(air.sea, air.deep, Sat((j - surf) / 60.0f))); Skin(p, air, water, R(x), surf, t); if (q.aux == 1) Boat(p, w.s.boat, 26 - R(x), surf + 1, t, air, air.dark > 0.3f); if (q.aux == 2) { p.Rect(0, surf + 4, 160, 82 - surf, Tint(0x7a6a62, air.back, 0.4f)); p.Rect(0, surf + 4, 160, 1, Tint(0x9a8a80, air.back, 0.3f)); } Weather(p, air, t, 1, surf); break; }
            case jRoom: { const uint32_t wall = q.aux == 1 ? 0x3a2f38 : q.aux == 2 ? 0x2b3438 : 0x4a3a40; const int fl_ = R(y); p.Rect(0, 0, 160, fl_, wall); for (int i = 0; i < 160; i += 16) p.Rect(i, 0, 1, fl_, Tint(wall, 0x17151d, 0.18f)); p.Rect(0, fl_, 160, 86 - fl_, 0x6b4c3e); p.Rect(0, fl_, 160, 2, 0x8f6b50); for (int i = 0; i < 6; ++i) p.Rect(i * 37 % 150, fl_ + 5 + i * 3, 24, 1, 0x5a3f34); break; }
            case jNear: { if (const int who = FaceOf(q.who); HasFace(who)) { NearFace(p, who, R(x) - 32, std::clamp(R(y) - 26, 0, 40), k); break; } Near f; f.who = q.who; f.body = k; f.line = k; Mood_(q.aux, &f, u, a); DrawNear(p, x, y, s, f); break; }
            case jActor: { if (q.who == 254) { Face f; f.face = s < 0 ? -1 : 1; const int m = q.aux; f.pose = m == 1 ? Pose::kSit : Pose::kStand; f.mouth = m == 2 ? Mouth::kO : m == 3 ? Mouth::kFlat : m == 4 ? Mouth::kOpen : Mouth::kSmile; f.eyes = m == 5 ? Eyes::kShut : m == 6 ? Eyes::kTight : std::fmod(t, 2.7f) < 0.12f ? Eyes::kShut : Eyes::kOpen; if (m == 7 || q.x[0] != q.x[1]) f.frame = static_cast<int>(t * 9) & 3; f.look[0] = k; Cole(p, R(x), R(y), f); } else if (q.who >= 16 && q.who < 200) Guest(p, q.who - 16 + (q.who & 3) * 32, R(x), R(y), t, s < 0 ? -1 : 1, -1, q.aux == 4); else if (q.who < kWhos) Somebody(p, q.who, R(x), R(y), t, s < 0 ? -1 : 1, q.x[0] != q.x[1] ? static_cast<int>(t * 9) & 3 : -1, q.aux == 4); break; }
            case jArm: DrawArm(p, x + s, y - s * 0.35f, x, y, k * 100, 1, LineOf(66)); break;
            case jFish: { int f = q.text != 0xffff ? q.text : r_.n; if (q.who == 253) f = std::max(0, w.LegendOf(water)); if (!IsAnimal(f)) break; Dress d; d.t = t; d.face = k < 0 ? -1 : 1; d.form = g.got.form; if (q.aux == 1) d.dark = 0.9f, d.veil = 0x0a0a10, d.edge = false; if (q.aux == 2) d.turn = 1; DrawFish(p, f, x, y, R(s), d); break; }
            case jThing: DrawLarge(p, q.who == 253 ? std::clamp(r_.n, 0, kFindCount - 1) : q.aux & 255, x, y, 1 << (q.aux >> 8), 1 - k, 0x050508); break;
            case jBoatOf: { const Air air = AirAt(q.aux ? 23 * 60 : w.s.minute, kClear, kPier); Boat(p, r_.n, R(x), R(y), t, air, k > 0.5f); break; }
            case jRays: r_.Rays(x, y, s, Tint(0x030306, c, k), 34); break;
            case jFlash: r_.Wash(q.aux ? c : 0xffffff, k); break;
            case jTremble: r_.Tremble(s); break; case jBars: r_.Bars(k); break; case jDrone: r_.Drone(q.aux == 1 ? k * (std::fmod(t, 0.9f) < 0.12f || (std::fmod(t, 0.9f) > 0.26f && std::fmod(t, 0.9f) < 0.36f)) : k); break;      // 1: a heart
            case jTitle: r_.Title(text, "", a); break;
            case jSpeech: { char line[160]; Fill(w, text, r_.n, g.zh, line, sizeof line); int l[3][2]; const int room = q.aux == 2 ? std::min(132, 150 - R(x)) : 132, n = std::min(3, LettersWrap(line, room, 1, l, 3)); int wide = 0; for (int i = 0; i < n; ++i) { char o[90]; const int m = std::min<int>(sizeof o - 1, l[i][1] - l[i][0]); std::memcpy(o, line + l[i][0], m); o[m] = 0; wide = std::max(wide, LettersWidth(o)); } const int W = wide + 10, H = n * 12 + 5, X = std::clamp(q.aux == 2 ? R(x) : R(x) - W / 2, 2, 158 - W), Y = std::max(2, R(y) - H); Sheet(p, X, Y, W, H); if (q.aux == 2) p.Rect(X - 1, Y + H / 2 - 2, 1, 5, kPaper), p.Rect(X - 2, Y + H / 2 - 1, 1, 3, kPaper), p.Dot(X - 3, Y + H / 2, kPaper); else if (q.aux != 1) p.Rect(R(x) - 2, Y + H, 5, 1, kPaper), p.Rect(R(x) - 1, Y + H + 1, 3, 1, kPaper), p.Dot(R(x), Y + H + 2, kPaper); SayWrap(p, line, X + 5, Y + 12, room, 3, kPaperInk, 0, 12); break; }
            case jFade: r_.Wash(0x030306, k); break;
            case jIris: { const fl rr = s * s; for (int j = 0; j < 86; ++j) for (int i = 0; i < 160; ++i) { const fl dx = i - x, dy = j - y; if (dx * dx + dy * dy > rr) p.data[j * 160 + i] = 0x030306 | kInk; } break; }
            case jCone: { for (int j = 0; j < R(y); ++j) { const fl v = j / std::max(1.0f, y); const int half = R(3 + v * s); for (int i = R(x) - half; i <= R(x) + half; ++i) if (i >= 0 && i < 160 && ((i + j) & 1 || std::abs(i - R(x)) < half * 2 / 3)) Glaze(p.data[j * 160 + i], c, k * (1 - 0.4f * v)); } for (int j = -5; j <= 5; ++j) { const int half = R((s + 4) * std::sqrt(std::max(0.0f, 1 - j * j / 30.0f))); for (int i = R(x) - half; i <= R(x) + half; ++i) if (i >= 0 && i < 160 && R(y) + j < 86) { uint32_t& o = p.data[(R(y) + j) * 160 + i]; Glaze(o, c, k * 0.9f); } } break; }      // a lamp from above
            case jRings: for (int i = 0; i < 3; ++i) { const fl v = s - i * 9; if (v > 1) Hoop(p, x, y, v, Tint(0x030306, c, k * (1 - i * 0.28f))); } break;
            case jLine: { const fl shiver = k; fl ox = x, oy = y; for (int i = 1; i <= 20; ++i) { const fl v = i / 20.0f, X = Lerp(x, q.s[0] * 0.1f, v), Y = Lerp(y, q.s[1] * 0.1f, v) + std::sin(t * 90 + i * 1.7f) * shiver * std::sin(v * kPiF) * 3; p.Line(ox, oy, X, Y, Tint(0xe8e5e2, kSignal, Sat(k))); ox = X; oy = Y; } break; }
            case jPaperOf: { const int W = R(s), H = R(s * 0.62f), X = R(x) - W / 2, Y = R(y) - H / 2; if (q.aux == 3) { const int sway = R(std::sin(t * 1.3f + q.from)); Blob(p, x + sway, y, s * 0.9f, Tint(0x101a2a, kWarm, 0.22f * k)); p.Rect(X + sway, Y, W, H + 2, Tint(0x030306, 0xffe2a0, k)); p.Rect(X + sway, Y, W, 1, 0xdda54c); p.Rect(X + sway - 1, Y + H + 2, W + 2, 1, 0x6b4c3a); p.Rect(X + sway + W / 3, Y + H + 4, W / 2, 1, Tint(0x101a2a, kWarm, 0.5f * k)); break; } if (q.aux == 2) { p.Rect(X, Y + 4, W, H - 14, 0xc9b79a); p.Rect(X + W / 4, Y + 2, W * 3 / 4, H - 12, 0x5f757a); p.Rect(X + W / 4, Y + 2, W * 3 / 4, 2, 0x7d9296); p.Rect(X - 3, Y - 6, 3, H, 0x8f6b50); p.Rect(X + W, Y, 3, H - 6, 0x8f6b50); p.Rect(X, Y + H - 11, W, 3, 0x6b4c3a); break; } Sheet(p, X, Y, W, H); if (q.aux == 0) { p.Line(X, Y, R(x), Y + H * 0.55f, 0xb5a68c); p.Line(X + W - 1, Y, R(x), Y + H * 0.55f, 0xb5a68c); if (W > 40) { Sheet(p, X + W - W / 4 - 3, Y + 4, W / 4, W / 4, true); p.Rect(X + W - W / 4, Y + 7, W / 4 - 6, W / 4 - 6, 0x8d3751); } } else for (int i = 0; i < H / 5 - 1; ++i) p.Rect(X + 5, Y + 5 + i * 5, W - 10 - (i * 7) % 13, 1, kFaint); break; }
            case jSeal: Postmark(p, R(x), R(y), R(s), Tint(kPaper, kBerryC, k), 1); break;
            case jBucket: Bucket(R(x), R(y), s, k); break;
            case jEyes: DrawEyes(p, x, y, s, k * (std::fmod(t, 3.1f) < 0.11f ? 0.1f : 1), c); break;
            case jSea: { const int surf = R(y); for (int j = surf; j < 86; ++j) p.Rect(0, j, 160, 1, Tint(q.aux ? c : 0x101a2a, 0x030306, Sat((j - surf) / 40.0f * k))); for (int i = 0; i < 160; i += 1) { const int v = R(std::sin(i * 0.16f + t * 1.3f) + std::sin(i * 0.05f - t)); p.Dot(i, surf + v, 0x3f5672); } break; }
            case jDeck: { const int X = R(x), Y = R(y); p.Rect(X, Y, 160 - X, 3, 0x8a6248); p.Rect(X, Y, 160 - X, 1, 0xb98a56); for (int i = X + 4; i < 160; i += 9) p.Rect(i, Y, 1, 3, 0x5a3f34); for (int i = X + 6; i < 160; i += 22) p.Rect(i, Y + 3, 3, 86 - Y, 0x5a4236); break; }
            case jShower: for (int i = 0; i < 34; ++i) { const uint32_t h = Hash(i, 91); const fl v = 22 + (h >> 8 & 31), Y = std::fmod((h & 127) + (t - a) * v, 110.0f) - 12, X = (h >> 13) % 160 + std::sin(t * 2 + i) * 3; if (Y > y) continue; if (q.aux == 1) Sheet(p, R(X), R(Y), 9, 7, true), p.Rect(R(X) + 2, R(Y) + 2, 5, 3, i % 3 ? 0x8d3751 : 0x5f757a); else if (q.aux == 2) p.Rect(R(X), R(Y), 2, 2, kWarm); else p.Rect(R(X), R(Y), 1 + (i & 1), 1 + (i & 1), 0xdfe6ea); } break;      // what falls: 0 snow, 1 stamps, 2 sparks
            case jTower: { const int X = R(x), Y = R(y), H = R(s); if (k > 0.02f) { const fl w = q.aux == 1 ? 0.5f : t * 1.1f; for (int side : {-1, 1}) { const fl ca = std::cos(w) * side, spread = 0.16f; for (int i = 6; i < 170; ++i) { const int px = X + R(i * (ca < 0 ? -1 : 1)), h = R(i * spread * std::fabs(ca)) + 1; if (px < 0 || px >= 160 || std::fabs(ca) < 0.08f) continue; for (int j = -h; j <= h; ++j) if (const int py = Y - H - 4 + j; py >= 0 && py < 86) { uint32_t& o = p.data[py * 160 + px]; Glaze(o, kWarm, k * 0.42f * (1 - i / 175.0f)); } } } }
                for (int j = 0; j < H; ++j) { const int h = 4 + j * 4 / std::max(1, H); p.Rect(X - h, Y - H + j, 2 * h + 1, 1, j / 9 & 1 ? 0x8d3751 : 0xe6dccb); p.Rect(X + h - 2, Y - H + j, 3, 1, j / 9 & 1 ? 0x6e2a40 : 0xb8ab9a); } p.Rect(X - 6, Y - H - 1, 13, 2, 0x3a3546); p.Rect(X - 3, Y - H - 8, 7, 7, Tint(0x3a3546, 0xffe2a0, k)); p.Rect(X - 5, Y - H - 10, 11, 2, 0x3a3546); p.Rect(X - 2, Y - H - 12, 5, 2, 0x3a3546); break; }
            case jTank: { const int X = R(x), Y = R(y), W = R(s), H = R(s * 0.55f); p.Rect(X - W / 2, Y - H, W, H, Tint(0x030306, 0x2f5a6a, k)); p.Rect(X - W / 2, Y - H, W, 2, Tint(0x030306, 0x9fc4c8, k)); p.Rect(X - W / 2, Y - 3, W, 3, Tint(0x030306, 0xa08a68, k)); p.Box(X - W / 2 - 1, Y - H - 1, W + 2, H + 2, Tint(0x030306, 0x6c7488, k)); for (int i = 0; i < 4; ++i) p.Dot(X + W / 3, Y - 6 - static_cast<int>(t * 14 + i * 9) % std::max(1, H - 8), Tint(0x030306, 0xdfeef0, k)); break; }
            case jScale: { const int X = R(x), Y = R(y); const fl tip = std::sin(t * 7) * std::exp(-(t - a) * 1.4f) * 7 + k * 6; p.Rect(X - 1, Y - 30, 3, 30, 0x8a6248); p.Rect(X - 10, Y - 2, 21, 2, 0x5a4236); p.Line(X - 24, Y - 28 + R(tip), X + 24, Y - 28 - R(tip), 0xc9a15c); for (int side : {-1, 1}) { const int px = X + side * 24, py = Y - 28 - R(tip) * side; p.Line(px, py, px - 7, py + 11, 0x9a8a80); p.Line(px, py, px + 7, py + 11, 0x9a8a80); p.Rect(px - 9, py + 11, 19, 2, 0xc9a15c); p.Rect(px - 6, py + 13, 13, 1, 0x8f6b50); } break; }
            case jDrops: for (int i = 0; i < 26; ++i) { const uint32_t h = Hash(i, q.from); const fl d = t - a, vx = static_cast<fl>(h & 127) - 63, vy = -20.0f - (h >> 7 & 63); const fl X = x + vx * d * s * 0.05f, Y = y + vy * d * s * 0.05f + 55 * d * d; if (Y < 86) p.Rect(R(X), R(Y), 1 + (h >> 14 & 1), 1 + (h >> 15 & 1), c); } break;
            default: break;
        }
    }
    void Mood_(int m, Near* f, fl u, fl a) const {      // the faces a face can make, very near
        const fl t = r_.t - a; f->smile = 1; switch (m) {
            case 1: f->frown = 0.62f; f->smile = 0; f->eyes = 0.62f; f->below = 0.8f; break;      // stern, lit from below
            case 2: f->eyes = 1.45f; f->open = 0.5f + 0.5f * Sat(t * 5); f->squash = -0.16f * std::exp(-t * 6) * std::cos(t * 22); break;      // shocked: it starts, and then it holds still
            case 3: f->eyes = 0.14f; f->smile = 0; f->squash = 0.02f * std::sin(t * 2); break;      // shut
            case 4: f->frown = 0.45f; f->smile = 1.1f; f->below = 0.7f; f->eyes = 0.72f; f->tilt = -0.05f; break;      // knows something
            case 5: f->look = std::sin(t * 2.6f) * 1.5f; f->smile = 0; break;                    // reads, or looks for something
            case 6: f->eyes = std::fmod(t, 1.4f) < 0.14f ? 0.12f : 1; f->smile = 0; break;       // blinks
            case 7: f->net = u * 0.98f; f->eyes = Lerp(0.1f, 1.2f, Sat(t * 4)); f->smile = 0; f->line = Sat(u * 1.6f - 0.6f); f->body = std::min(f->body, 0.05f + 0.95f * u); break;      // only eyes; the light runs through the network; then all
            case 8: f->eyes = 0.5f; f->look = 1.1f; f->smile = -0.35f; f->tilt = 0.07f; break;   // has doubts
            case 9: f->net = Sat(t / 1.1f); f->eyes = Lerp(0.14f, 1.3f, Sat((t - 1.05f) * 7)); f->smile = t > 1.1f ? 1 : 0; f->line = 0.25f + 0.75f * Sat((t - 1.0f) * 6); break;      // an idea
            case 10: f->net = u; f->eyes = 0; f->line = 0.0f; f->body = 0.2f; break;             // nothing but the network, in the dark
            default: f->eyes = std::fmod(t + 1, 3.0f) < 0.1f ? 0.12f : 1; break;
        }
    }
    void Bucket(int x, int y, fl s, fl light) const {      // y: its foot
        const int h = R(s), a = R(s * 0.5f), b = R(s * 0.36f); for (int j = 0; j < h; ++j) { const int w = R(Lerp(static_cast<fl>(a), static_cast<fl>(b), static_cast<fl>(j) / h)); const bool ring = j == h / 5 || j == h * 3 / 4; for (int i = -w; i <= w; ++i) { const fl v = static_cast<fl>(i) / w; const uint32_t c = ring ? 0x6c7488 : ((i + 200) % 6 == 0 ? 0x6b4c3a : 0x9c7450); p.Dot(x + i, y - h + j, Tint(0x030306, Tint(c, 0x17151d, 0.12f + 0.4f * Sat(v * 0.8f + 0.2f)), light)); } }
        for (int i = -a; i <= a; ++i) { const int v = R(std::sqrt(std::max(0.0f, 1 - static_cast<fl>(i * i) / (a * a))) * s * 0.11f); p.Rect(x + i, y - h - v, 1, 2 * v + 1, Tint(0x030306, 0x2a1f1e, light)); p.Dot(x + i, y - h - v, Tint(0x030306, 0xb98a56, light)); p.Dot(x + i, y - h + v, Tint(0x030306, 0xb98a56, light)); }
    }
    static constexpr uint32_t kInks[10] = {0xf3e6cd, 0xffe2a0, 0xe93024, 0x8d3751, 0x41586a, 0x9be0d0, 0xffffff, 0xdda54c, 0x5e5478, 0x7ca0c0};
    Reel& r_; App& g; Pen& p; const FilmHead& f_; const int pick_;
};
class Film final : public Page {
public:
    explicit Film(App& a) : Page(a) { Open(); }
    void Enter() override { const int all = fmOwn + films; id_ = std::clamp(g.film.id, 0, all - 1); own_ = id_ < fmOwn ? nullptr : heads + (id_ - fmOwn); length_ = own_ ? own_->length * 0.01f : kFilms[id_].length; cues_ = Cues{}; const int seen = g.w.FilmSeen(id_); t_ = last_ = seen >= 3 ? (own_ ? own_->brief * 0.01f : kFilms[id_].brief) : 0; pick_ = seen < 3 ? seen % 3 : g.Pick(3); g.w.SeeFilm(id_); g.Dirty(); g.Tune(-1); }
    void Step(const Keys& k) override {
        g.busy = true; t_ += kDt; for (int i = 0; i < cues_.heard; ++i) g.Sound(cues_.hear[i].s, cues_.hear[i].k); cues_.heard = 0; if (cues_.beat >= 0) g.Feel(static_cast<Beat>(cues_.beat)), cues_.beat = -1; if (!g.Going()) g.Hum(cues_.drone);
        if ((t_ >= length_ || ((k.a || k.b || k.select || k.left || k.right || k.up || k.down) && g.Since() > 0.3f)) && !g.Going()) g.Go(g.film.then, g.film.arg);
    }
    void Draw(Pen& p) override { cues_.drone = 0; Reel r(g, p, cues_, t_, t_ - last_, g.film.about); last_ = t_; if (own_) Show_(r, *own_, pick_).Play(); else kFilms[id_].draw(r); }
    Keys Play() override { Keys k; k.a = t_ > 0.6f && !g.watch; return k; }

private:
    int id_ = 0, pick_ = 0; const FilmHead* own_ = nullptr; fl t_ = 0, last_ = 0, length_ = 1; Cues cues_;
};
}  // namespace
int FilmCount() { Open(); return fmOwn + films; }
// A film comes in between only when it may: never two within a minute and a half, less and less often the better one knows it.
bool App::Reel(int id, int about, PageId then, int a, fl chance) {
    if (kPocket) return false;      // a film takes the small card four times as long as there is
    const int seen = w.FilmSeen(id); if (seen >= 3) chance *= seen >= 10 ? 0.25f : 0.5f; if ((reel_t_ > 0 && t - reel_t_ < 90) || Rnd() > chance) return false; reel_t_ = t + 0.001f; Show(id, about, then, a); return true;
}
Page* NewFilm(App& a) { return new Film(a); }
}  // namespace games::tide
