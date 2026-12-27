#include "games/cards.h"

#include <cstdio>
#include <cstring>

namespace games {
namespace {
struct Glyph { uint32_t c; uint8_t advance; int8_t x, y; uint8_t w, h; uint16_t row; };
#if TIDE_POCKET
// The letters are a block of the content (gen_font.py): how many, then a row for each, then their rows of pixels.
const Glyph* kGlyphs = nullptr; const uint16_t* kRows = nullptr; int glyphs = 0;
#else
#include "font_data.inc"
#endif
int Glyphs() {
#if TIDE_POCKET
    return glyphs;
#else
    return sizeof kGlyphs / sizeof *kGlyphs;
#endif
}

uint32_t Next(const char*& s) {      // UTF-8
    const auto* p = reinterpret_cast<const uint8_t*>(s); uint32_t c = *p++;
    if (c >= 0xf0) { c = (c & 7) << 18 | (p[0] & 63) << 12 | (p[1] & 63) << 6 | (p[2] & 63); p += 3; }
    else if (c >= 0xe0) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
    else if (c >= 0xc0) { c = (c & 31) << 6 | (p[0] & 63); p += 1; }
    s = reinterpret_cast<const char*>(p); return c;
}
const Glyph* Find(uint32_t c) {
    int a = 0, b = Glyphs() - 1;
    while (a <= b) { const int m = (a + b) / 2; if (kGlyphs[m].c == c) return &kGlyphs[m]; if (kGlyphs[m].c < c) a = m + 1; else b = m - 1; }
    return nullptr;
}
int Advance(uint32_t c) { if (c == ' ') return 4; const Glyph* g = Find(c); return g ? g->advance : 6; }
void Stamp(Pen& p, const char* text, int x, int y, int s, uint32_t ink) {
    while (*text) {
        const uint32_t c = Next(text);
        if (const Glyph* g = c == ' ' ? nullptr : Find(c)) for (int j = 0; j < g->h; ++j) for (int i = 0, b = kRows[g->row + j]; b; ++i, b >>= 1) if (b & 1) p.Rect(x + (g->x + i) * s, y + (g->y + j) * s, s, s, ink);
        x += Advance(c) * s;
    }
}
}  // namespace
#if TIDE_POCKET
bool LettersFrom(const uint8_t* block, uint32_t size) {
    static_assert(sizeof(Glyph) == 12); uint32_t n = 0; if (!block || size < 16) return false; std::memcpy(&n, block, 4); if (n < 1 || 4 + n * sizeof(Glyph) > size) return false;
    kGlyphs = reinterpret_cast<const Glyph*>(block + 4); kRows = reinterpret_cast<const uint16_t*>(kGlyphs + n); glyphs = static_cast<int>(n); return true;
}
#endif

num EaseOut(num t) { return 1 - std::pow(1 - Clamp(t), 3.4); }
int LettersWidth(const char* text, int s) { int w = 0; while (*text) w += Advance(Next(text)); return (w - 1) * s; }
int Letters(Pen& p, const char* text, num x, num y, int s, const Script& o) {
    const int w = LettersWidth(text, s), e = o.e < 0 ? (s > 1 ? 2 : 1) : o.e, a = Round(o.align == Align::kCenter ? x - w / 2.0 : o.align == Align::kRight ? x - w : x), b = Round(y);
    if (e) for (int v = -e; v <= e + 1; v += v == e ? 1 : e) for (int u = -e; u <= e; u += e) if (u || v) Stamp(p, text, a + u, b + v, s, o.edge);
    Stamp(p, text, a, b, s, o.ink);
    return w;
}
int LettersWrap(const char* text, int width, int s, int (*lines)[2], int most) {
    int n = 0; const char* p = text;
    while (*p && n < most) {
        const char *from = p, *cut = nullptr, *q = p; int w = 0;
        while (*q) {
            const char* was = q; const uint32_t c = Next(q);
            if (c == '\n') { cut = was; break; }
            w += Advance(c) * s;
            const bool hangs = c == 0x3002 || c == 0xff0c || c == '.' || c == ',';
            if (w - s > width && !hangs) { if (!cut) cut = was; break; }
            if (c == ' ') cut = was; else if (c > 0x2e7f) cut = q;
            if (!*q) cut = q;
        }
        lines[n][0] = static_cast<int>(from - text); lines[n++][1] = static_cast<int>(cut - text);
        p = cut; while (*p == ' ' || *p == '\n') ++p;
    }
    return n;
}

void DrawName(Pen& p, const char* text, num at, num away) {
    const int dy = Round((1 - EaseOut(at)) * -7 - away * away * 60);
    if (LettersWidth(text, 2) <= 146 || !std::strchr(text, ' ')) { Letters(p, text, 80, 29 + dy, 2); return; }
    char a[48]; std::snprintf(a, sizeof a, "%s", text);
    char* cut = std::strchr(a, ' '); for (char* q = cut; q; q = std::strchr(q + 1, ' ')) if (q - a <= static_cast<int>(std::strlen(text) + 1) / 2 + 1) cut = q;
    *cut = 0; Letters(p, a, 80, 29 + dy, 2); Letters(p, cut + 1, 80, 52 + dy, 2);
}
void DrawTurn(Pen& p, const char* text, num t) { const num q = (t - 940) / 160; Letters(p, text, 80, 13 - Round((1 - EaseOut(t / 160)) * 12 + (t > 940 ? q * q * 14 : 0)), 1); }

// ---- signs for the hands ----
namespace {
constexpr const char* kLetterA[] = {".w.", "w.w", "www", "w.w", "w.w"};
constexpr const char* kLetterB[] = {"ww.", "w.w", "ww.", "w.w", "ww."};
constexpr const char* kBack[] = {"...kk...", "..kwk...", ".kwwkkk.", "kwwwwwwk", "kwwwwwwk", ".kwwkkk.", "..kwk...", "...kk..."};
constexpr const char* kFinger[] = {"...kk.....", "..kwwk....", "..kwwk....", "..kwwkkk..", "..kwwkwwkk", "kkkwwkwwkw", "kwkwwwwwww", "kwwwwwwwww", ".kwwwwwwwk", "..kwwwwwwk", "..kkkkkkk."};
constexpr const char* kCrown[] = {"g...g...g", "gg.ggg.gg", "ggggggggg", "ggggggggg", ".ggggggg."};
constexpr Inks kPlain{{'k', kCardInk}, {'w', kCardWhite}};
void Cross(Pen& p, int x, int y, int lit) {
    p.Rect(x + 3, y - 1, 5, 13, kCardInk); p.Rect(x - 1, y + 3, 13, 5, kCardInk); p.Rect(x + 2, y + 2, 7, 7, kCardInk);
    p.Rect(x + 4, y, 3, 11, kCardGrey); p.Rect(x, y + 4, 11, 3, kCardGrey);
    if (lit == 1) p.Rect(x, y + 4, 4, 3, kCardWhite); else if (lit == 2) p.Rect(x + 7, y + 4, 4, 3, kCardWhite); else if (lit == 3) p.Rect(x + 4, y, 3, 4, kCardWhite); else if (lit == 4) p.Rect(x + 4, y + 7, 3, 4, kCardWhite);
}
// the card itself, held at a slant: a small one of 19 x 11, its display dark
void Slanted(Pen& p, int x, int y, num lean) {
    for (int pass = 0; pass < 2; ++pass) for (int i = pass ? 0 : -1; i < (pass ? 19 : 20); ++i) {
        const int dy = Round((i - 9) * lean * 0.38);
        if (!pass) { p.Rect(x + i, y + dy - 1, 1, 13, kCardInk); continue; }
        p.Rect(x + i, y + dy, 1, 11, kCardWhite);
        if (i > 4 && i < 14) p.Rect(x + i, y + dy + 2, 1, 7, 0x3a363f);
        if (i == 2) p.Rect(x + i, y + dy + 4, 1, 3, kCardGrey);
        if (i == 16) p.Rect(x + i, y + dy + 5, 1, 2, 0x8d3751);
    }
}
}  // namespace
void DrawSign(Pen& p, Mark what, int x, int y, int down) {
    if (what == Mark::kFinger) { p.Draw(kFinger, x, y + (down ? 1 : 0), kPlain); p.Rect(x + 9, y + 5 + (down ? 1 : 0), 1, 3, kCardWhite); if (down) { p.Dot(x, y, kCardWhite); p.Dot(x + 3, y - 1, kCardWhite); p.Dot(x + 4, y - 1, kCardWhite); p.Dot(x + 7, y, kCardWhite); } return; }
    if (what == Mark::kBack) { p.Draw(kBack, x, y + 1, kPlain); return; }
    p.Disc(x + 4, y + 5, 4.4, 0x2b181d); p.Disc(x + 4, y + 4 + down, 3.9, 0x8d3751);
    if (!down) p.Rect(x + 2, y, 5, 1, 0xb4576f);
    p.Draw(what == Mark::kA ? Art(kLetterA) : Art(kLetterB), x + 3, y + 2 + down, Inks{{'w', 0xfbefea}});
}
void DrawHint(Pen& p, Meta::Way way, num t) {
    const int b = Floor(t / 180), y = 72, taps = b % 5 == 3; int x = 11;
    static constexpr int8_t kRound[12] = {2, 2, 0, 4, 4, 0, 1, 1, 0, 3, 3, 0};
    switch (way) {
        case Meta::kTilt: Slanted(p, x, y - 1, std::sin(t / 420)); return;
        case Meta::kVoice: {      // a small mouth, and what comes out of it
            const int o = b % 6; p.Disc(x + 4, y + 5, 5.4, kCardInk); p.Disc(x + 4, y + 5, 4.4, kCardWhite); p.Rect(x + 2, y + 3, 1, 2, kCardInk); p.Rect(x + 6, y + 3, 1, 2, kCardInk);
            p.Rect(x + 3, y + 6, 3, o ? 3 : 1, kCardInk);
            for (int k = 0; k < 3; ++k) if (o > k) for (int s = 0; s < 2; ++s) p.Ring(x + 4 + s, y + 5, 9 + k * 4 - s * 0, s ? kCardWhite : kCardInk, -0.6, 0.6);
            return;
        }
        case Meta::kWheel: {      // the wheel at the edge of the card
            p.Rect(x - 1, y - 1, 9, 13, kCardInk); p.Rect(x, y, 7, 11, kCardGrey); for (int k = 0; k < 4; ++k) p.Rect(x, y + (b + k * 3) % 11, 7, 1, kCardWhite);
            const int up = std::sin(t / 700) > 0; p.Draw(kBack, x + 11, y + 1, kPlain, up); return;
        }
        default: break;
    }
    if (way != Meta::kA) { Cross(p, x, y - 1, way == Meta::kBoth ? (b % 5 < 3 ? 2 : 0) : kRound[b % 12]); x += 15; }
    if (way != Meta::kCross) DrawSign(p, Mark::kA, x, y + 1, taps);
}

// ---- pause and end ----
void DrawFoot(Pen& p, const FootWords& w, num at, int e) {
    if (at <= 0) return;
    const int y = Round((1 - EaseOut(at)) * 14); Script s; s.e = e;
    DrawSign(p, Mark::kA, 143, 73 + y, w.a); s.align = Align::kRight; Letters(p, w.right, 139, 82 + y, 1, s);
    DrawSign(p, Mark::kB, 9, 73 + y, w.b); s.align = Align::kLeft; Letters(p, w.back, 21, 82 + y, 1, s);
}
void DrawPaused(Pen& p, const char* word, const FootWords& w, num t) {
    const int k = Round(256 * (1 - 0.62 * EaseOut(t / 160)));      // the picture steps back
    for (int i = 0, n = p.w * p.h; i < n; ++i) { const uint32_t v = p.data[i]; p.data[i] = kInk | (((v & 0xff00ff) * k >> 8) & 0xff00ff) | (((v & 0xff00) * k >> 8) & 0xff00); }
    Letters(p, word, 80, 37, 2); DrawFoot(p, w);
}
void DrawCount(Pen& p, num b) { for (int i = 0; i < 3; ++i) { const int x = 66 + i * 11; const bool on = b >= i; p.Rect(x - 1, 33, 8, 8, kCardInk); p.Rect(x, 34, 6, 6, on ? kCardWhite : kCardGrey); if (on && b - i < 0.3) p.Rect(x - 1, 33, 8, 8, kCardWhite); } }
void Fill(char* out, int size, const char* unit, int n) {
    const char* at = std::strstr(unit, "{n}");
    if (!at) std::snprintf(out, size, "%d", n); else std::snprintf(out, size, "%.*s%d%s", static_cast<int>(at - unit), unit, n, at + 3);
    const size_t w = std::strlen(out); if (n == 1 && w > 3 && out[w - 1] == 's') out[w - 1] = 0;      // one star, two stars
}
int DrawEnd(Pen& p, const EndCard& c, Sink& out) {
    const num k = Clamp((c.t - 60) / 360); const int now = Round(c.n * EaseOut(k)), beat = c.n ? Floor(k * std::min(6, c.n)) : 0, dy = Round((1 - EaseOut(c.t / 180)) * 6);
    char text[40]; Fill(text, sizeof text, c.unit, c.n); const int s = LettersWidth(text, 3) > 140 ? 2 : 3;
    Fill(text, sizeof text, c.unit, now); Letters(p, text, 80, 39 + dy, s);
    if (k >= 1) {
        const num q = Clamp((c.t - 420) / 160), r = Clamp((c.t - 420) / 420); const int hop = c.fresh ? Round(std::fabs(std::sin(r * kPi * 2)) * 3 * (1 - r)) : 0;
        if (c.best) {
            Script b; b.ink = c.fresh ? 0xf6d28d : 0xd8d2d5; const int w = Letters(p, c.best, 80 + (c.fresh ? 6 : 0), 54 + (q < 0.4 ? 1 : 0), 1, b);
            if (c.fresh) { const int x = (160 - w) / 2 - 6, y = 46 - hop; for (const auto& [u, v] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {0, 2}}) p.Draw(kCrown, x + u, y + v, Inks{{'g', kCardInk}}); p.Draw(kCrown, x, y, Inks{{'g', kCardGold}}); p.Rect(x + 1, y + 4, 7, 1, Mix(kCardGold, kCardInk, 0.3)); }
        }
        DrawFoot(p, c.foot, q);
    }
    if (beat > c.shown) out.Sound("count", beat);
    return std::max(c.shown, beat);
}

}  // namespace games
