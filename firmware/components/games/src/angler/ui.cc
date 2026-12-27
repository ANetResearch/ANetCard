// Paper, letters, small signs and people of "Tidings".
#include <cstdio>

#include "app.h"
#include "games/portrait.h"

#include <cstdlib>
#include "games/fine.h"

namespace games::tide {
int Say(Pen& p, const char* text, int x, int y, uint32_t ink, Align align, int edge, uint32_t line) { Script s; s.ink = ink; s.edge = line; s.e = edge; s.align = align; return Letters(p, text, x, y, 1, s); }
int SayWrap(Pen& p, const char* text, int x, int y, int width, int most, uint32_t ink, int from, int high) {
    int lines[24][2]; const int n = LettersWrap(text, width, 1, lines, 24); char b[200];
    for (int i = from; i < n && i < from + most; ++i) { const int l = std::min<int>(sizeof b - 1, lines[i][1] - lines[i][0]); std::memcpy(b, text + lines[i][0], l); b[l] = 0; Say(p, b, x, y + (i - from) * high, ink); }
    return n;
}
namespace {
constexpr const char* kTinyOf = "0123456789:./x%-+?";
constexpr const char* kTinyArt[] = {".##.#..##..##..##..#.##.", "..#..##...#...#...#..###", ".##.#..#...#..#..#..####", "###....#.##....##..#.##.", "...#..##.#.#####...#...#", "#####...###....##..#.##.", ".##.#...###.#..##..#.##.", "####...#..#..#...#...#..", ".##.#..#.##.#..##..#.##.", ".##.#..##..#.###...#.##.",
    ".....#.......#..........", ".................#......", "...#...#..#..#..#...#...", "........#.#..#..#.#.....", "#..#...#..#..#..#...#..#", "........###.............", ".....#..###..#..........", ".##.#..#..#..#.......#.."};
constexpr int kTinyW[] = {5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 3, 3, 5, 4, 5, 4, 4, 5};
}  // namespace
int TinyWidth(const char* t) { int w = 0; for (; *t; ++t) { const char* f = std::strchr(kTinyOf, *t); w += f ? kTinyW[f - kTinyOf] : 3; } return w - 1; }
int Tiny(Pen& p, const char* t, int x, int y, uint32_t ink, int64_t edge) {
    for (int pass = edge >= 0 ? 0 : 1; pass < 2; ++pass) { int u = x; for (const char* c = t; *c; ++c) { const char* f = std::strchr(kTinyOf, *c); if (!f) { u += 3; continue; } const int k = static_cast<int>(f - kTinyOf); const int dx = k == 10 || k == 11 ? -1 : 0; for (int j = 0; j < 24; ++j) if (kTinyArt[k][j] == '#') { const int a = u + (j & 3) + dx, b = y + (j >> 2); if (pass) p.Dot(a, b, ink); else p.Rect(a - 1, b - 1, 3, 3, static_cast<uint32_t>(edge)); } u += kTinyW[k]; } }
    return TinyWidth(t);
}
void Panel(Pen& p, int x, int y, int w, int h) { p.Rect(x + 1, y, w - 2, h, kGlass); p.Rect(x, y + 1, w, h - 2, kGlass); p.Rect(x + 1, y, w - 2, 1, kGlass2); p.Rect(x + 1, y + h - 1, w - 2, 1, kGlass2); p.Rect(x, y + 1, 1, h - 2, kGlass2); p.Rect(x + w - 1, y + 1, 1, h - 2, kGlass2); }
void Sheet(Pen& p, int x, int y, int w, int h, bool holes) {
    p.Rect(x + 1, y + 2, w, h, 0x0e0c12); p.Rect(x, y, w, h, kPaper); p.Rect(x, y + h - 1, w, 1, kPaper2); p.Rect(x + w - 1, y, 1, h, kPaper2);
    if (holes) for (int i = 1; i < w; i += 4) { p.Rect(x + i, y, 2, 1, 0x0e0c12); p.Rect(x + i, y + h - 1, 2, 1, 0x0e0c12); }
    if (holes) for (int i = 1; i < h; i += 4) { p.Rect(x, y + i, 1, 2, 0x0e0c12); p.Rect(x + w - 1, y + i, 1, 2, 0x0e0c12); }
}
void StampSign(Pen& p, int x, int y) { p.Rect(x, y, 7, 7, kPaper); for (int i = 1; i < 7; i += 2) { p.Dot(x + i, y, 0xb9ab98); p.Dot(x + i, y + 6, 0xb9ab98); p.Dot(x, y + i, 0xb9ab98); p.Dot(x + 6, y + i, 0xb9ab98); } p.Rect(x + 2, y + 2, 3, 3, kBerryC); p.Dot(x + 3, y + 3, 0xd59aa0); }
int Money(Pen& p, uint32_t n, int right, int y, uint32_t ink, int64_t edge) { char b[12]; std::snprintf(b, sizeof b, "%u", static_cast<unsigned>(n)); const int w = TinyWidth(b), x = right - w; Tiny(p, b, x, y, ink, edge); StampSign(p, x - 10, y - 1); return x - 10; }
void Heart(Pen& p, int x, int y, uint32_t c) { p.Rect(x, y, 2, 2, c); p.Rect(x + 3, y, 2, 2, c); p.Rect(x, y + 1, 5, 2, c); p.Rect(x + 1, y + 3, 3, 1, c); p.Dot(x + 2, y + 4, c); }
void SkySign(Pen& p, int sky, int moon, bool night, int x, int y) {
    const uint32_t light = kWarm, cloud = 0xbcb4bc, dark = 0x8b7f8c;
    if (sky == kClear || sky == kCloud || sky == kSnowy) {
        const int cx = x + (sky == kClear ? 5 : 4), cy = y + (sky == kClear ? 4 : 3);
        if (sky != kSnowy) { if (night) { for (int j = -3; j <= 3; ++j) { const fl w = std::sqrt(12.0f - j * j), k = std::cos(moon * 0.785f) * w; for (int i = -3; i <= 3; ++i) if (std::fabs(static_cast<fl>(i)) <= w) p.Dot(cx + i, cy + j, (moon <= 4 ? i > k - 0.01f : i < -k + 0.01f) ? light : 0x4a4258); } } else { Blob(p, cx, cy, 2.4, light); for (int i = 0; i < 8; i += 2) { const int dx[] = {0, 0, 4, 0, 0, 0, -4, 0}, dy[] = {-4, 0, 0, 0, 4, 0, 0, 0}; p.Dot(cx + dx[i], cy + dy[i], light); } } }
        if (sky == kClear) return;
    }
    if (sky == kFoggy) { for (int j = 0; j < 4; ++j) p.Rect(x + (j & 1), y + 1 + j * 2, 9, 1, j & 1 ? dark : cloud); return; }
    const uint32_t c = sky == kStormy ? dark : cloud; p.Rect(x + 2, y + 3, 8, 3, c); p.Rect(x + 4, y + 2, 4, 1, c); p.Rect(x + 1, y + 4, 10, 2, c);
    if (sky == kRainy || sky == kStormy) for (int i = 0; i < 3; ++i) { p.Dot(x + 3 + i * 3, y + 7, 0x9fb6c8); p.Dot(x + 2 + i * 3, y + 8, 0x9fb6c8); }
    if (sky == kStormy) { p.Dot(x + 6, y + 6, kWarm); p.Dot(x + 5, y + 7, kWarm); p.Dot(x + 6, y + 8, kWarm); }
    if (sky == kSnowy) for (int i = 0; i < 3; ++i) p.Dot(x + 2 + i * 3, y + 7 + (i & 1), 0xfbf9f6);
}
void BaitSign(Pen& p, int bait, int x, int y, bool on) {
    static constexpr const char* a[kBaits][9] = {{".........", "...rr....", "..r..r...", ".r..rr...", ".r.r.....", "..rr.....", "....r....", "...r.....", "........."}, {".........", "..ccc....", ".cccccc..", ".ccqccc..", "..cccqc..", "..cqccc..", "...ccc...", ".........", "........."}, {"......q..", ".....q...", "..qqqq...", ".qrqrqq..", ".qqqqqq..", ".q..qqr..", "...qqq...", "..qr.....", "........."},
        {"......k..", ".....kk..", "...wss...", "..wsssd..", "..sssd...", ".sssd....", "..dd.....", ".b.......", "........."}, {".........", "..w...w..", "..ww.ww..", "...uuu...", "..uuuuu..", ".o.uuu.o.", "....u....", "...k.....", "........."}, {"...ii....", "..iiii...", "..iiii...", "..ikki...", "..iiii...", "..i.i.i..", ".i..i..i.", ".....i...", "........."}};
    Inks k{{'r', 0xc48464}, {'c', 0xf3e6cd}, {'q', 0xecb68e}, {'k', 0x1c1b1f}, {'w', 0xfbf9f6}, {'s', 0xbcc4cc}, {'d', 0x6c7488}, {'b', 0x8d3751}, {'u', 0x6b4c3a}, {'o', 0xdda54c}, {'i', 0x9be0d0}}; if (!on) k = k.Faded(0x3a363f, 0.7); p.Draw(Art(a[bait]), x, y, k);
}
void Tag(Pen& p, Mark what, const char* text, int x, int y, bool down, bool right, uint32_t ink, int edge) { if (right) { DrawSign(p, what, x, y, down); Say(p, text, x - 4, y + 9, ink, Align::kRight, edge); } else { DrawSign(p, what, x, y, down); Say(p, text, x + 12, y + 9, ink, Align::kLeft, edge); } }
void Postmark(Pen& p, int x, int y, int r, uint32_t c, int turn) {
    for (int i = 0; i < r * 7; ++i) { const fl a = i * 6.2832f / (r * 7); if (i % 11 == turn % 11) continue; p.Dot(x + R(std::cos(a) * r), y + R(std::sin(a) * r), c); if (r > 7) p.Dot(x + R(std::cos(a) * (r - 3)), y + R(std::sin(a) * (r - 3)), c); }
}
void Medal(Pen& p, int rank, int x, int y) { static constexpr uint32_t k[4][2] = {{0x5a5560, 0x46424c}, {0xad7a4e, 0x7c5232}, {0xc6ccd2, 0x8b929c}, {0xf0c462, 0xb98238}}; p.Rect(x + 2, y, 3, 7, k[rank][0]); p.Rect(x + 1, y + 1, 5, 5, k[rank][0]); p.Rect(x, y + 2, 7, 3, k[rank][0]); p.Rect(x + 2, y + 6, 3, 1, k[rank][1]); p.Rect(x + 5, y + 4, 1, 2, k[rank][1]); p.Dot(x + 6, y + 4, k[rank][1]); if (rank) { p.Rect(x + 3, y + 2, 1, 3, kPaper); p.Rect(x + 2, y + 3, 3, 1, kPaper); } }
void Blob(Pen& p, fl x, fl y, fl r, uint32_t c) { const int X = R(x), Y = R(y), n = static_cast<int>(r); for (int j = -n; j <= n; ++j) { const int q = static_cast<int>(std::sqrt(std::max(0.0f, r * r - j * j)) + 0.35f); p.Rect(X - q, Y + j, 2 * q + 1, 1, c); } }
void Hoop(Pen& p, fl x, fl y, fl r, uint32_t c, fl a, fl b) { const int n = std::max(1, static_cast<int>(r * 7) + 1); const fl s = std::sin((b - a) / n), k = std::cos((b - a) / n); fl u = std::cos(a) * r, v = std::sin(a) * r; for (int i = 0; i <= n; ++i) { p.Dot(R(x + u), R(y + v), c); const fl w = u * k - v * s; v = u * s + v * k; u = w; } }
#if TIDE_POCKET
// The sheet of the pocket: rows of the picture, kept with 16 bits.
void KeepRows(const Pen& p, int from, int to) { const uint32_t* s = p.data + from * 160; uint16_t* d = pocket_room.sheet + from * 160; for (int i = (to - from) * 160; i > 0; --i) { const uint32_t v = *s++; *d++ = static_cast<uint16_t>((v >> 8 & 0xf800) | (v >> 5 & 0x07e0) | (v >> 3 & 0x001f)); } }
void TakeRows(Pen& p, int from, int to) { const uint16_t* s = pocket_room.sheet + from * 160; uint32_t* d = p.data + from * 160; for (int i = (to - from) * 160; i > 0; --i) { const uint32_t v = *s++; *d++ = kInk | (v & 0xf800) << 8 | (v & 0x07e0) << 5 | (v & 0x001f) << 3; } }
Pen& Scratch(int) { static Pen none(1, 1, nullptr); std::abort(); return none; }      // 55 KB each: nothing in the pocket may ask for them
#else
void KeepRows(const Pen&, int, int) {}
void TakeRows(Pen&, int, int) {}
Pen& Scratch(int which) { static Pen a(kViewW, kViewH), b(kViewW, kViewH); return which ? b : a; }
#endif
void Dim(Pen& p, int k) { for (int i = 0, n = p.w * p.h; i < n; ++i) { const uint32_t v = p.data[i]; p.data[i] = (IsFine(v) ? kFineTag : kInk) | (((v & 0xff00ff) * k >> 8) & 0xff00ff) | (((v & 0xff00) * k >> 8) & 0xff00); } if (p.fine) p.fine->Wash(0, 1 - k / 256.0f); }
void LittleMark(Pen& p, int x, int y) {
    static constexpr const char* a[] = {"..rrrrrrr..", ".rkkkkkkkr.", "rkkrkkkrkkr", "rkkkkkkkkkr", "rkkwkkkwkkr", "rkkwkkkwkkr", "rkkkkkkkkkr", "rkkkwwwkkkr", ".rkkkkkkkr.", "..rrkkrrr..", "...rkr....."}; p.Draw(Art(a), x, y, Inks{{'r', kSignal}, {'k', 0x100f12}, {'w', 0xffffff}});
}

// ---- people ----
void Cat(Pen& p, int x, int y, fl t, int face, uint32_t c, bool sleeps) {      // y: where it sits
    const uint32_t eye = c == 0x1c1b1f ? 0xf6df8a : 0x1c1b1f, hi = Tint(c, 0xffffff, 0.14f), rim = Tint(c, 0xd9c4cc, 0.42f); const int up = std::sin(t * 1.7f) > 0.2f;
    static constexpr int8_t lying[][4] = {{-5, -4, 10, 4}, {-4, -5, 8, 1}, {3, -5, 4, 4}, {3, -6, 1, 1}, {6, -6, 1, 1}}, sitting[][4] = {{-3, -5, 7, 5}, {-2, -6, 5, 1}, {1, -10, 6, 5}, {1, -11, 1, 1}, {6, -11, 1, 1}};
    auto d = [&](int u, int v, int w, int h, uint32_t k) { p.Rect(face > 0 ? x + u : x - u - w + 1, y + v, w, h, k); };
    for (int pass = 0; pass < 2; ++pass) {      // a black cat is seen by the light on its back
        const int e = 1 - pass; const uint32_t k = pass ? c : rim; for (int i = 0; i < 5; ++i) { const int8_t* r = sleeps ? lying[i] : sitting[i]; d(r[0] - e, r[1], r[2] + 2 * e, r[3], k); if (e) d(r[0], r[1] - 1, r[2], 1, k); }
        if (!sleeps) { d(-4 - e, -7 - up, 1 + e, 7, k); d(-5 - e, -7 - up - e, 1 + e, 2 + e, k); }
    }
    if (sleeps) { d(-6, -1, 9, 1, hi); d(4, -3, 2, 1, hi); return; }
    d(2, -1, 2, 1, hi); if (std::fmod(t, 4.1f) > 0.15f) { d(3, -8, 1, 1, eye); d(5, -8, 1, 1, eye); }
}
// The four of the harbour, in the measure of Cole: 16 pixels high, Dou 12. They look to the right.
struct Dye { char k = 0; uint32_t c = 0; };
struct Figure { const char *head[7], *coat[5], *stand[4], *wide[4], *close[4]; Dye ink[10]; };
constexpr Figure kFigures[] = {
    {{"..hhhh...", ".hhHhhh..", "hhhhHhhh.", "hhhsshs..", "hhsssess.", "hhhssrsd.", ".hh.dss.."}, {"..kkkkk..", ".kkkkkKk.", ".kkkkkKk.", ".kkkkkKk.", "..kkkkK.."}, {"..kkkkk..", "..tt.tt..", "..tt.tt..", "..bb.bb.."}, {"..kkkkk..", "..tt..tt.", ".tt...tt.", ".bb....bb"}, {"..kkkkk..", "...ttt...", "...ttt...", "...bbb..."},
        {{'h', 0x2b2632}, {'H', 0x6a6472}, {'s', 0xc98f70}, {'d', 0x95604c}, {'r', 0xb0665a}, {'e', 0x17151d}, {'k', 0x3a3846}, {'K', 0x5e5c70}, {'t', 0x474250}, {'b', 0x8d3751}}},
    {{"..kkkkk..", ".kkKkKkk.", ".kkkkkkk.", ".wwssss..", ".wssses..", ".wwswwsd.", "..wwwww.."}, {"..kyyyy..", ".yyyyyYy.", ".yyyyyYy.", ".ydyyyYy.", "..yyyyY.."}, {"..yyyyy..", "..tt.tt..", "..tt.tt..", "..bb.bb.."}, {"..yyyyy..", "..tt..tt.", ".tt...tt.", ".bb....bb"}, {"..yyyyy..", "...ttt...", "...ttt...", "...bbb..."},
        {{'k', 0x2f3b4c}, {'K', 0x4b5d74}, {'w', 0xcfc9c0}, {'s', 0xb98264}, {'d', 0x8c5f34}, {'e', 0x17151d}, {'y', 0xc48a2c}, {'Y', 0xe6b04a}, {'t', 0x4a4440}, {'b', 0x26242c}}},
    {{"..hhhhh..", ".hhhHhhh.", ".hhhhhhh.", ".hyyssss.", ".hyYsses.", "..yysssd.", "...dss..."}, {"..nnnnn..", ".nonnNon.", ".nooooon.", ".nooOoon.", "..ooOoo.."}, {"..ooooo..", "..oo.oo..", "..oo.oo..", "..bb.bb.."}, {"..ooooo..", "..oo..oo.", ".oo...oo.", ".bb....bb"}, {"..ooooo..", "...ooo...", "...ooo...", "...bbb..."},
        {{'h', 0x262229}, {'H', 0x4a4450}, {'s', 0x8c5a44}, {'d', 0x64402f}, {'e', 0x0f0d13}, {'y', 0xd9a13c}, {'Y', 0xf3cf74}, {'n', 0x2f4258}, {'o', 0xd0662c}, {'b', 0x2b2430}}},
    {{".........", "..hhhhh..", ".hhhhhhh.", ".hhhhsss.", ".dsssses.", "..ssssss.", "..dssss.."}, {".........", ".........", "..gggGg..", ".gggggGg.", "..ggggG.."}, {".........", "..uuuuu..", "..ss.ss..", "..bb.bb.."}, {".........", "..uuuuu..", ".ss...ss.", ".bb...bb."}, {".........", "..uuuuu..", "...sss...", "...bbb..."},
        {{'h', 0x262229}, {'s', 0xd8a274}, {'d', 0xa56e4c}, {'e', 0x17151d}, {'g', 0x8d949c}, {'G', 0xb9c0c4}, {'u', 0x35588a}, {'b', 0x7a4a36}, {'y', 0xd9a53c}, {'Y', 0xb07f28}}}};
int FigureOf(int who) { return who == kXiaohong ? 0 : who == kJules ? 1 : who == kHenrietta ? 2 : who == kDou ? 3 : -1; }
int HeadOf(int who) { return FigureOf(who) >= 0 ? 19 : 7; }
int FaceOf(int who) { static constexpr int8_t k[] = {fcXiaohong, fcJules, fcHenrietta, fcDou}; const int f = FigureOf(who); return f < 0 ? static_cast<int>(kNoFace) : k[f]; }
void Somebody(Pen& p, int who, int x, int y, fl t, int face, int frame, bool glad) {
    const bool shut = std::fmod(t + who * 1.3f, 3.7f) < 0.13f;
    if (const int f = FigureOf(who); f >= 0) {
        const Figure& q = kFigures[f]; Inks inks; for (const Dye& i : q.ink) if (i.k) inks.Set(i.k, i.c); const uint32_t skin = who == kDou ? 0xd8a274 : who == kHenrietta ? 0x8c5a44 : who == kJules ? 0xb98264 : 0xc98f70;
        const bool flip = face < 0; const int step = frame >= 0 ? frame & 3 : -1, up = step == 1 || step == 3, l = x - 4, top = y - 16 - up + (who == kDou ? 1 : 0); if (who == kDou) p.Rect(face > 0 ? x - 6 : x + 4, y - 8 - up, 3, 5, 0xd9a53c), p.Rect(face > 0 ? x - 6 : x + 4, y - 6 - up, 3, 1, 0xb07f28);      // his bag goes everywhere with him
        p.Draw(Art(step < 0 ? q.stand : step == 0 ? q.wide : step == 2 ? q.close : q.stand), l, y - 4, inks, flip); p.Draw(Art(q.coat), l, top + 7 - (who == kDou), inks, flip); p.Draw(Art(q.head), l, top, inks, flip);
        const int ex = face > 0 ? l + 6 + (f == 0 || f == 1 ? 0 : 1) : l + 2 - (f == 0 || f == 1 ? 0 : 1), ey = top + 4; if (shut) p.Dot(ex, ey, skin); if (glad) p.Rect(face > 0 ? ex : ex - 1, ey + 2, 2, 1, 0x5a2f34); p.Rect(x + (face > 0 ? 2 : -3), y - 6 - up + (who == kDou), 2, 1, skin); return;
    }
    Face f; f.face = face; f.line = kPeople[who].line; f.frame = frame; f.eyes = shut ? Eyes::kShut : Eyes::kOpen; f.mouth = glad ? Mouth::kOpen : Mouth::kSmile;
    Smiley(p, x, y, f); const int top = y - 22 + (frame >= 0 && (frame & 2) == 0 ? 1 : 0);
    if (who == kSeven) { p.Rect(x, top - 5, 1, 5, 0x97a0ae); p.Rect(x - 1, top - 7, 3, 3, std::fmod(t, 1.6f) < 0.8f ? 0x9be0d0 : 0x41648e); }
    if (who == kKeeper) { p.Rect(x - 5, top - 1, 11, 1, 0x6b4c3a); p.Rect(x - 3, top - 7, 7, 6, kWarm); p.Rect(x - 1, top - 6, 3, 4, 0xfffbe8); p.Rect(x - 4, top - 8, 9, 1, 0x6b4c3a); p.Rect(x, top - 10, 1, 2, 0x6b4c3a); }
}
void Cole(Pen& p, int x, int y, const Face& f, bool rod) {
    static constexpr const char* head[] = {"..HhHHh..", ".HHHHHHh.", "yHHHHHHHh", ".HHsHHshH", ".sHsssEs.", ".HsdsMms.", "..ddsss.."}, *coat[] = {"..jjjJJ..", ".jjjjjJJ.", ".jjjjjjJ.", "..jjjjJ.."}, *stand[] = {"..ttttt..", "..tt.tt..", "..tt.tt..", "..bb.bb.."}, *wide[] = {"..ttttt..", "..tt..tt.", ".tt...tt.", ".bb....bb"}, *close[] = {"..ttttt..", "...ttt...", "...ttt...", "...bbb..."}, *sit[] = {"..ttttttt", ".......tt", ".......bb"};
    const bool shut = f.eyes == Eyes::kShut || f.eyes == Eyes::kTight, open = f.mouth == Mouth::kOpen || f.mouth == Mouth::kO, flip = f.face < 0, sits = f.pose == Pose::kSit; const uint32_t skin = 0xd09a74, dark = 0x9c654c;
    const Inks inks{{'h', 0x4b587c}, {'H', 0x262b42}, {'s', skin}, {'d', dark}, {'E', shut ? dark : 0x17151d}, {'m', open ? 0x5a2f34 : skin}, {'M', open ? 0x5a2f34 : dark}, {'y', 0xf0b84a}, {'j', 0x35486a}, {'J', 0x5a7499}, {'t', 0x5a463e}, {'b', 0x2b2430}};
    const int step = f.frame >= 0 ? f.frame & 3 : -1, lean = R(f.lean) * f.face, down = (sits ? 3 : 0) + (f.squash > 0 ? 1 : 0) - (step == 1 || step == 3) - R(f.bob), l = x - 4, top = y - 15 + down;
    if (sits) p.Draw(Art(sit), l + (flip ? -1 : 1), y - 1 - (f.leg > 0), inks, flip); else p.Draw(Art(step < 0 ? stand : step == 0 ? wide : step == 2 ? close : stand), l, y - 4, inks, flip);
    if (!sits && down > 0) p.Rect(l + 2, top + 11, 5, 1, 0x35486a); p.Draw(Art(coat), l + lean / 2, top + 7, inks, flip); p.Draw(Art(head), l + lean, top, inks, flip); const int hx = x + (f.face > 0 ? 3 : -4) + lean, hy = top + 9;
    if (rod) p.Line(x + lean, top + 8, hx, hy, 0x5a7499), p.Rect(hx, hy, 2, 2, skin); else if (f.pose == Pose::kWave) p.Line(x + 3 * f.face, top + 8, x + 6 * f.face, top + 3 - R(f.leg), 0x5a7499), p.Rect(x + 6 * f.face, top + 1 - R(f.leg), 2, 2, skin); else p.Rect(x + (f.face > 0 ? 2 : -3), top + 10, 2, 1, skin);
}
void Portrait(Pen& p, int who, bool right, int rows, fl in) {
    if (!HasFace(who)) { if (who == fcCole) Cole(p, 40, 43, Face{}); return; }
    const int x = right ? 160 - 66 + R((1 - EaseOut(in)) * 70) : 2 - R((1 - EaseOut(in)) * 70); p.Rect(right ? x - 1 : x + 64, 0, 1, rows, kCardInk); p.Rect(right ? x + 64 : 0, 0, 2, rows, kCardInk); PutFace(p, who, x, 0, rows);
}
void Visit::Begin(App& g, int who) { who_ = g.visited[who] == g.w.s.day || g.automatic || !HasFace(who) ? -1 : who; g.visited[who] = g.w.s.day; t_ = 0; }
bool Visit::Step(App& g, const Keys& k) { if (who_ < 0) return false; t_ += kDt; if (t_ > 2.2f || (t_ > 0.25f && (k.a || k.b || k.left || k.right || k.up || k.down || k.wheel))) { who_ = -1; g.Sound("page"); } return true; }
bool Visit::Draw(Pen& p, App& g) const {
    if (who_ < 0) return false; static constexpr const char* en[] = {"Cole", "Bartleby", "Yong"}, *zh[] = {"Cole", "巴特比", "阿勇"}; const World& w = g.w; const int water = w.Now(); const Air a = AirAt(w.s.minute, w.SkyNow(), water); Heaven(p, a, 38, g.t, w.Moon(), w.s.minute); Backdrop(p, a, water, 0, 38, g.t); p.Rect(0, 38, 160, 48, a.sea); Skin(p, a, water, 0, 38, g.t); Portrait(p, who_, true, 46, t_ / 0.25f); Sheet(p, 2, 46, 156, 40); Say(p, g.zh ? zh[who_] : en[who_], 12, 70, kPaperInk); if (t_ > 0.5f) DrawSign(p, Mark::kA, 144, 68 + (static_cast<int>(g.t * 2) & 1), 0); return true;
}
void Guest(Pen& p, int kind, int x, int y, fl t, int face, int frame, bool glad, bool sit) {
    static constexpr uint32_t k[] = {0x8b7192, 0x6f8a86, 0xb8946c, 0x7ca0c0, 0xc48464, 0x97a0ae, 0x7c9559, 0xd59aa0}; Face f; f.face = face; f.frame = frame; f.line = k[kind & 7]; f.mouth = glad ? Mouth::kOpen : kind & 8 ? Mouth::kFlat : Mouth::kSmile; f.eyes = std::fmod(t + kind, 3.9f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.squash = kind & 16 ? 4 : 0; if (sit) f.pose = Pose::kSit;
    Smiley(p, x, y, f); const int top = y - 22 + (kind & 16 ? 6 : 0);
    if ((kind >> 5 & 3) == 1) { p.Rect(x - 6, top - 3, 13, 3, k[(kind + 3) & 7]); p.Rect(x - 8, top, 17, 1, k[(kind + 3) & 7]); } else if ((kind >> 5 & 3) == 2) { p.Rect(x - 9, y - 9, 19, 2, k[(kind + 2) & 7]); p.Rect(x - face * 6, y - 8, 3, 5, k[(kind + 2) & 7]); } else if ((kind >> 5 & 3) == 3) { Blob(p, x + 6, top + 1, 1.4, 0xf3e6cd); p.Dot(x + 6, top + 1, 0xdda54c); }
}
}  // namespace games::tide
