// Paper, letters, small signs and people of "Tidings".
#include <cstdio>

#include "app.h"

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
        if (sky != kSnowy) { if (night) { p.Disc(cx, cy, 3.4, light); const int s = moon - 4; if (s) for (int j = -3; j <= 3; ++j) for (int i = -4; i <= 4; ++i) { const int u = i - (s > 0 ? -1 : 1) * (4 - std::abs(s)) * -2; if (i * i + j * j <= 13 && (u * u + j * j <= 13) == (std::abs(s) > 0) && std::abs(s) > 0) p.Dot(cx + i, cy + j, 0x3d3550); } } else { p.Disc(cx, cy, 2.4, light); for (int i = 0; i < 8; i += 2) { const int dx[] = {0, 0, 4, 0, 0, 0, -4, 0}, dy[] = {-4, 0, 0, 0, 4, 0, 0, 0}; p.Dot(cx + dx[i], cy + dy[i], light); } } }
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
void Dim(Pen& p, int k) { for (int i = 0, n = p.w * p.h; i < n; ++i) { const uint32_t v = p.data[i]; p.data[i] = kInk | (((v & 0xff00ff) * k >> 8) & 0xff00ff) | (((v & 0xff00) * k >> 8) & 0xff00); } }
void LittleMark(Pen& p, int x, int y) {
    static constexpr const char* a[] = {"..rrrrrrr..", ".rkkkkkkkr.", "rkkrkkkrkkr", "rkkkkkkkkkr", "rkkwkkkwkkr", "rkkwkkkwkkr", "rkkkkkkkkkr", "rkkkwwwkkkr", ".rkkkkkkkr.", "..rrkkrrr..", "...rkr....."}; p.Draw(Art(a), x, y, Inks{{'r', kSignal}, {'k', 0x100f12}, {'w', 0xffffff}});
}

// ---- people ----
void Cat(Pen& p, int x, int y, fl t, int face, uint32_t c, bool sleeps) {      // y: where it sits
    auto d = [&](int u, int v, int w, int h, uint32_t k) { p.Rect(face > 0 ? x + u : x - u - w + 1, y + v, w, h, k); };
    const uint32_t eye = c == 0x1c1b1f ? 0xf6df8a : 0x1c1b1f, hi = Tint(c, 0xffffff, 0.14f);
    if (sleeps) { d(-5, -4, 10, 4, c); d(-4, -5, 8, 1, c); d(3, -5, 4, 4, c); d(3, -6, 1, 1, c); d(6, -6, 1, 1, c); d(-6, -1, 9, 1, hi); d(4, -3, 2, 1, hi); return; }
    const int up = std::sin(t * 1.7f) > 0.2f; d(-3, -5, 7, 5, c); d(-2, -6, 5, 1, c); d(1, -10, 6, 5, c); d(1, -11, 1, 1, c); d(6, -11, 1, 1, c); d(-4, -7 - up, 1, 7, c); d(-5, -7 - up, 1, 2, c); d(2, -1, 2, 1, hi); if (std::fmod(t, 4.1f) > 0.15f) { d(3, -8, 1, 1, eye); d(5, -8, 1, 1, eye); }
}
void Somebody(Pen& p, int who, int x, int y, fl t, int face, int frame, bool glad) {
    if (who == kInkCat) { Cat(p, x, y, t, face); return; }
    Face f; f.face = face; f.line = kPeople[who].line; f.frame = frame; f.eyes = std::fmod(t + who * 1.3f, 3.7f) < 0.13f ? Eyes::kShut : Eyes::kOpen; f.mouth = glad ? Mouth::kOpen : who == kFen ? Mouth::kFlat : Mouth::kSmile; if (who == kPip) f.squash = 2;
    Smiley(p, x, y, f); const int top = y - 22 + (who == kPip ? 3 : 0) + (frame >= 0 && (frame & 2) == 0 ? 1 : 0), ex = x + face * 2;
    if (who == kBo) { p.Rect(x - 9, top - 1, 19, 2, 0x4a5a60); p.Rect(x - 7, top - 4, 15, 3, 0x5f757a); p.Rect(x - 5, top - 5, 11, 1, 0x5f757a); p.Rect(face > 0 ? x + 8 : x - 11, top, 4, 1, 0x3a464c); }
    if (who == kFen) for (int e : {-3, 3}) p.Box(ex + e - 2 - (e < 0 ? 1 : 0), top + 5, 6, 5, 0xe2c893);
    if (who == kSeven) { p.Rect(x, top - 5, 1, 5, 0x97a0ae); p.Rect(x - 1, top - 7, 3, 3, std::fmod(t, 1.6f) < 0.8f ? 0x9be0d0 : 0x41648e); }
    if (who == kPip) { p.Rect(x - 1, top - 2, 1, 2, 0xc48464); p.Rect(x + 1, top - 3, 1, 3, 0xc48464); p.Rect(x + 3, top - 2, 1, 2, 0xc48464); }
    if (who == kKeeper) { p.Rect(x - 5, top - 1, 11, 1, 0x6b4c3a); p.Rect(x - 3, top - 7, 7, 6, kWarm); p.Rect(x - 1, top - 6, 3, 4, 0xfffbe8); p.Rect(x - 4, top - 8, 9, 1, 0x6b4c3a); p.Rect(x, top - 10, 1, 2, 0x6b4c3a); }
}
void Guest(Pen& p, int kind, int x, int y, fl t, int face, int frame, bool glad, bool sit) {
    static constexpr uint32_t k[] = {0x8b7192, 0x6f8a86, 0xb8946c, 0x7ca0c0, 0xc48464, 0x97a0ae, 0x7c9559, 0xd59aa0}; Face f; f.face = face; f.frame = frame; f.line = k[kind & 7]; f.mouth = glad ? Mouth::kOpen : kind & 8 ? Mouth::kFlat : Mouth::kSmile; f.eyes = std::fmod(t + kind, 3.9f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.squash = kind & 16 ? 4 : 0; if (sit) f.pose = Pose::kSit;
    Smiley(p, x, y, f); const int top = y - 22 + (kind & 16 ? 6 : 0);
    if ((kind >> 5 & 3) == 1) { p.Rect(x - 6, top - 3, 13, 3, k[(kind + 3) & 7]); p.Rect(x - 8, top, 17, 1, k[(kind + 3) & 7]); } else if ((kind >> 5 & 3) == 2) { p.Rect(x - 9, y - 9, 19, 2, k[(kind + 2) & 7]); p.Rect(x - face * 6, y - 8, 3, 5, k[(kind + 2) & 7]); } else if ((kind >> 5 & 3) == 3) { p.Disc(x + 6, top + 1, 1.4, 0xf3e6cd); p.Dot(x + 6, top + 1, 0xdda54c); }
}
}  // namespace games::tide
