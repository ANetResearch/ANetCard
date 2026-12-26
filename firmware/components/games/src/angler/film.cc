#include "film.h"

namespace games::tide {
namespace { uint32_t Hash(int a, int b) { uint32_t h = static_cast<uint32_t>(a) * 374761393u + static_cast<uint32_t>(b) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); } }
// ---- the reel ----
void Reel::Rays(fl cx, fl cy, fl from, uint32_t c, int many) const {
    const int k = static_cast<int>(t * 20); for (int i = 0; i < many; ++i) { const uint32_t h = Hash(i + 7, k); const fl a = (i + (h & 255) / 255.0f) * 6.2832f / many, r0 = from + (h >> 8 & 31), s = std::sin(a), q = std::cos(a); const int w = 1 + (h >> 14 & 1); for (fl r = r0; r < 130; r += 1) { const int x = R(cx + q * r), y = R(cy + s * r); if (x < 0 || y < 0 || x >= p.w || y >= p.h) { if (r > 90) break; continue; } p.Rect(x, y, r > r0 + 26 ? w + 1 : w, 1, c); } }
}
void Reel::Tremble(fl k) const {
    if (k < 0.3f) return; const int dx = R(std::sin(t * 71) * k), dy = R(std::sin(t * 57 + 1) * k * 0.8f); if (!dx && !dy) return; Pen& s = Scratch(1); std::memcpy(s.data, p.data, static_cast<size_t>(p.w) * p.h * 4);
    for (int y = 0; y < p.h; ++y) for (int x = 0; x < p.w; ++x) p.data[y * p.w + x] = s.data[std::clamp(y + dy, 0, p.h - 1) * p.w + std::clamp(x + dx, 0, p.w - 1)];
}

void Reel::Title(const char* big, const char* small, fl from) const {
    if (t < from) return; char b[80]; int n = static_cast<int>((t - from) * 16), i = 0; while (big[i] && n > 0 && i < 76) { b[i] = big[i]; ++i; while ((big[i] & 0xc0) == 0x80) b[i] = big[i], ++i; --n; } b[i] = 0;
    Script s; s.ink = kPaper; s.edge = 0x14131c; s.align = Align::kLeft; const int k = LettersWidth(big, 2) <= 148 ? 2 : 1; Letters(p, b, 8, 66, k, s); if (Q(from + 0.9f, from + 1.3f) > 0) tide::Say(p, small, 9, 80, Tint(0x3a3642, kWarm, Ease(from + 0.9f, from + 1.3f)), Align::kLeft, 1, 0x14131c);
}

// ---- the hero, very near ----
void DrawNear(Pen& p, fl X, fl Y, fl s, const Near& f) {      // the smiley of parts.h, 19 x 16, enlarged: a black sheet with round corners, a red line, two eyes, a mouth
    const fl w = s, h = s * 0.84f, u = s / 19; const int x0 = R(X - w / 2), y0 = R(Y - h / 2), W = R(w), H = R(h), t = std::max(1, R(u)); const uint32_t line = Tint(0x030306, kSignal, f.line), fill = Tint(0x030306, 0x100f12, f.body);
    for (int j = 0; j < H; ++j) { const fl k = std::min(j, H - 1 - j) / u; const int in = R((k < 1 ? 3 : k < 3 ? 1 : 0) * u); const int y = y0 + j; if (y < 0 || y >= p.h) continue; const fl low = f.below * Sat((j - H * 0.45f) / (H * 0.55f)); const uint32_t c = Tint(fill, 0x3c5674, low * 0.7f), l = Tint(line, 0xffb49a, low * 0.5f); const bool edge = j < t || j >= H - t;
        p.Rect(x0 + in, y, W - 2 * in, 1, edge ? l : c); p.Rect(x0 + in, y, t, 1, l); p.Rect(x0 + W - in - t, y, t, 1, l); if (k < 3) { const int out = R((k < 1 ? 1 : 0) * u); p.Rect(x0 + in, y, t + out + R(u * (k < 1 ? 2 : 1)), 1, l); p.Rect(x0 + W - in - t - out - R(u * (k < 1 ? 2 : 1)), y, t + out + R(u * (k < 1 ? 2 : 1)), 1, l); } }
    const int ew = std::max(1, R(2.2f * u)), eh = std::max(1, R(4.6f * u * f.eyes)); const uint32_t white = Tint(0x030306, 0xffffff, std::max(f.body, 0.92f));
    if (f.eyes > 0.02f) for (int q : {-1, 1}) { const int ex = R(X + q * 3.9f * u + f.look * u) - ew / 2, ey = R(Y - 1.4f * u) - eh / 2; for (int i = 0; i < ew; ++i) { const int cut = R(f.frown * (q < 0 ? i : ew - 1 - i) * 0.9f + (f.frown > 0 ? f.frown * u * 0.4f : 0)); p.Rect(ex + i, ey + cut, 1, std::max(1, eh - cut), white); } }
    if (f.smile != 0 && f.body > 0.3f) { const int m = R(3.4f * u); for (int i = -m; i <= m; ++i) { const fl q = i / static_cast<fl>(m); p.Rect(R(X + i + f.look * u), R(Y + (4.2f - f.lift) * u - f.smile * q * q * 1.7f * u), 1, t, white); } }
}
void DrawArm(Pen& p, fl x0, fl y0, fl x1, fl y1, fl w, fl k) {      // out of the dark: a sleeve, a fist, and one finger that means it
    const fl dx = x1 - x0, dy = y1 - y0, n = std::sqrt(dx * dx + dy * dy) + 0.01f, ux = dx / n, uy = dy / n, side = ux < 0 ? 1 : -1, vx = uy * side, vy = -ux * side; const uint32_t line = Tint(0x030306, kSignal, k), fill = 0x100f12, fold = Tint(0x030306, kSignal, k * 0.45f);      // u: along the arm; v: towards the palm, which is below
    auto bar = [&](fl a, fl b, fl off, fl r, uint32_t c) { for (fl i = a; i <= b; i += 0.8f) Blob(p, x1 - ux * i + vx * off, y1 - uy * i + vy * off, r, c); };      // measured back from the tip
    const fl f = w * 0.27f, palm = w * 1.75f, e = std::max(1.0f, w * 0.09f);
    for (int pass = 0; pass < 2; ++pass) {
        const fl g = pass ? 0 : e; const uint32_t c = pass ? fill : line;
        bar(palm + w * 1.15f, n, w * 0.12f, w * 0.56f + g, c); bar(palm + w * 0.95f, palm + w * 1.25f, w * 0.12f, w * 0.68f + g, c);      // the sleeve and its cuff
        bar(palm + w * 0.1f, palm + w * 0.75f, w * 0.22f, w * 0.5f + g, c); bar(f, palm + w * 0.4f, 0, f + g, c);                       // the back of the hand, the finger
    }
    for (int i = 0; i < 3; ++i) { const fl a = palm + w * (0.02f + i * 0.34f), o = w * 0.62f; Blob(p, x1 - ux * a + vx * o, y1 - uy * a + vy * o, w * 0.24f + e, line); Blob(p, x1 - ux * a + vx * o, y1 - uy * a + vy * o, w * 0.24f, fill); }      // three fingers folded
    bar(palm - w * 0.05f, palm + w * 0.55f, w * 0.26f, w * 0.16f + e * 0.7f, fold); bar(palm - w * 0.05f, palm + w * 0.6f, w * 0.26f, w * 0.16f, fill);      // the thumb lies over them
    bar(w * 0.75f, w * 0.78f, -f * 0.3f, e * 0.6f, fold);                                                                                                  // one knuckle
}
void DrawStudy(Pen& p, const Earth& e, fl t, bool points) {
    p.Rect(0, 0, 160, 62, 0x4a3a40); for (int x = 0; x < 160; x += 16) p.Rect(x, 0, 1, 62, 0x43343a); for (int r = 74; r > 8; r -= 11) for (int y = -r; y <= r; ++y) if (y + 20 >= 0 && y + 20 < 62) { const int w = R(std::sqrt(static_cast<fl>(r * r - y * y))); for (int x = 118 - w; x <= 118 + w; ++x) if (x >= 0 && x < 160 && (r % 2 == 0 || (x + y) & 1)) { uint32_t& c = p.data[(y + 20) * 160 + x]; c = Tint(c & 0xffffff, 0xd99a5c, 0.075f) | kInk; } }
    // the window, the chart on the wall, the lamp
    p.Rect(8, 8, 32, 26, 0x2f2530); p.Rect(10, 10, 28, 22, 0x232a48); for (int i = 0; i < 9; ++i) p.Dot(11 + (i * 37) % 26, 11 + (i * 17) % 13, i % 3 ? 0x6a76a0 : 0xf3e6cd); p.Rect(10, 25, 28, 7, 0x1a2038); p.Rect(23, 10, 2, 22, 0x2f2530); p.Rect(6, 34, 36, 2, 0x6b4c3a); Cat(p, 32, 34, t, 1, 0x1c1b1f, true);
    Sheet(p, 52, 7, 34, 23); for (int i = 0; i < 3; ++i) p.Rect(55 + i * 10, 11 + i * 3 % 7, 7, 5 + i % 2 * 3, i == 1 ? 0xb9c79a : 0xcdbf9c); p.Line(58, 24, 70, 18, kBerryC); p.Line(70, 18, 80, 24, kBerryC); p.Dot(80, 24, kBerryC);
    p.Rect(118, 0, 1, 9, 0x2a2630); for (int i = 0; i < 6; ++i) p.Rect(114 - i, 9 + i, 9 + 2 * i, 1, i < 5 ? 0x8d3751 : 0xb0566a); p.Rect(113, 15, 11, 2, kWarm);
    // the one who chooses, behind the desk
    p.Rect(38, 38, 24, 26, 0x5a3f38); p.Rect(39, 36, 22, 3, 0x6b4c3a); p.Rect(41, 41, 18, 1, 0x4e352f); Face f; f.face = 1; f.pose = Pose::kStand; f.bob = std::sin(t * 1.7f) > 0.6f; Smiley(p, 50, 65, f);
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
        if (t > 3.65f) {      // first only the eyes; then, lit from below by the earth, all that belongs to them; at the very last it smiles
            const fl open = r.In(4.14f, 4.22f) ? 0.12f : r.Land(3.65f, 3.95f); Near f; f.body = r.Ease(4.45f, 5.5f); f.line = f.body; f.eyes = (0.74f - 0.2f * near) * open; f.frown = 0.62f; f.smile = 1.3f * r.Ease(5.45f, 6.0f); f.lift = 1.7f; f.below = 0.55f + 0.45f * near; DrawNear(p, 80, 32 - 4 * near, 66 + 5 * r.Q(3.65f, 4.6f) + 62 * near, f);
        }
        e.light = 0.12f + 0.4f * r.Ease(0.8f, 3) + 0.4f * near; e.rim = 0.35f + 0.65f * up; const fl press = t > 3.22f ? 2.4f * std::exp(-(t - 3.22f) * 5) : 0; DrawEarth(p, 80, 125 + press - 3 * near, 74, e);
        if (t > 2.3f) { const fl q = r.Land(2.3f, 3.22f); DrawArm(p, 196, 2, Lerp(172, 108, q), Lerp(12, 59, q) + press - 2 * near, 15, 0.9f); if (t > 3.22f && t < 3.7f) for (int i = 0; i < 2; ++i) { const fl a = (t - 3.22f) * 60 - i * 7; if (a > 0) Hoop(p, 106, 60, a, Tint(0x7ca0c0, 0x030306, (t - 3.22f) * 2), 3.4f, 6.1f); } }
        if (near > 0.4f) r.Rays(80, 32, 80 - 22 * near, 0xf3e6cd, 22); r.Tremble(0.8f * r.Q(3.8f, 4.6f) + 3.0f * near); r.Bars(0.8f);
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
        const int bob = R(std::sin(t * 5) * 1.4f), x = R(Lerp(58, 92, r.Ease(0, land))); Boat(p, w.s.boat, x, 60 + bob, t, a, a.dark > 0.3f); Face f; f.pose = Pose::kStand; f.eyes = std::fmod(t, 1.3f) < 0.1f ? Eyes::kShut : Eyes::kOpen; Smiley(p, x + 22, 60 + bob - 9, f); for (int i = 0; i < 7; ++i) p.Rect(x + 34 + i * 2 + (static_cast<int>(t * 14 + i) & 1), 60 - 3 + i + bob / 2, 4, 1, a.foam);
        r.Bars(1);
    } else {
        const int m = w.s.minute < 480 ? 600 : w.s.minute; const Air a = AirAt(m, w.SkyNow(), r.n); const int cam = R(Lerp(64, 24, r.Ease(land, 6.2f))), surf = 58; Heaven(p, a, surf, t, w.Moon(), m, cam); Backdrop(p, a, r.n, cam, surf, t); p.Rect(0, surf, 160, 28, a.sea); Skin(p, a, r.n, cam, surf, t); for (int y = 60; y < 86; ++y) for (int x = 0; x < 160; ++x) p.data[y * 160 + x] = Tint(p.data[y * 160 + x] & 0xffffff, 0x14131c, 0.35f) | kInk;
        r.Title(WaterName(r.n, g.zh), SeasonName(w.SeasonNow(), g.zh), land + 0.35f); r.Flash(land, 0.2f, kPaper);
    }
}
}  // namespace
const FilmRow kFilms[fmFilms] = {{8.6f, 5.4f, Where}, {6.2f, 2.5f, Voyage}};

namespace {
class Film final : public Page {
public:
    explicit Film(App& a) : Page(a) {}
    void Enter() override { id_ = std::min<int>(g.film.id, fmFilms - 1); cues_ = Cues{}; t_ = last_ = g.w.s.seen_film[id_] >= 3 ? kFilms[id_].brief : 0; if (g.w.s.seen_film[id_] < 255) ++g.w.s.seen_film[id_]; g.Dirty(); g.Tune(-1); }
    void Step(const Keys& k) override {
        g.busy = true; t_ += kDt; for (int i = 0; i < cues_.heard; ++i) g.Sound(cues_.hear[i].s, cues_.hear[i].k); cues_.heard = 0; if (cues_.beat >= 0) g.Feel(static_cast<Beat>(cues_.beat)), cues_.beat = -1; if (!g.Going()) g.Hum(cues_.drone);
        if ((t_ >= kFilms[id_].length || ((k.a || k.b || k.select || k.left || k.right || k.up || k.down) && g.Since() > 0.3f)) && !g.Going()) g.Go(g.film.then, g.film.arg);
    }
    void Draw(Pen& p) override { cues_.drone = 0; Reel r(g, p, cues_, t_, t_ - last_, g.film.about); last_ = t_; kFilms[id_].draw(r); }
    Keys Play() override { Keys k; k.a = t_ > 0.6f && !g.watch; return k; }

private:
    int id_ = 0; fl t_ = 0, last_ = 0; Cues cues_;
};
}  // namespace
Page* NewFilm(App& a) { return new Film(a); }
}  // namespace games::tide
