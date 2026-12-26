// What bites and is no fish. Each may stand in a tank afterwards. New ones go to the end (at most kMostFinds in world.h).
#include <cstdlib>

#include "fish.h"
#include "text.h"
#include "piece.h"

namespace games::tide {
namespace {
const Inks kInksF{{'k', 0x1c1b1f}, {'w', 0xfbf9f6}, {'c', 0xf3e6cd}, {'s', 0xbcc4cc}, {'g', 0x97a0ae}, {'d', 0x6c7488}, {'D', 0x4d5163}, {'b', 0x8d3751}, {'p', 0x5e2740}, {'o', 0xb98238}, {'h', 0xdda54c}, {'y', 0xffe2a0}, {'r', 0xad6239}, {'u', 0x6b4c3a}, {'n', 0x4a3630}, {'t', 0x2f676e}, {'l', 0x5f9c9a}, {'m', 0x55663e}, {'f', 0x7c9559}, {'v', 0x2b3a5a}, {'e', 0x41648e}, {'i', 0xbcd4de}, {'q', 0xecb68e}, {'z', 0xb8946c}};
// The pictures stand in the packed file: two bytes, how high and how wide, and the rows, each with a zero behind it. The table of the rows is made once.
const char** rows = nullptr;
Art Picture(int i) {
    static Art arts[nFind / 4]; if (!rows) { const Pack::Block b = Content("finds"); if (!b) return {}; int n = 0; const char* at = reinterpret_cast<const char*>(b.data); for (int k = 0; k < nFind / 4; ++k) n += at[0], at += 2 + at[0] * (at[1] + 1); rows = static_cast<const char**>(std::malloc(n * sizeof *rows)); if (!rows) return {}; n = 0; at = reinterpret_cast<const char*>(b.data);
        for (int k = 0; k < nFind / 4; ++k) { const int h = at[0], w = at[1]; at += 2; for (int y = 0; y < h; ++y, at += w + 1) rows[n + y] = at; arts[k] = Art(rows + n, h); n += h; } }
    return arts[i];
}
}  // namespace
void ForgetFinds() { std::free(rows); rows = nullptr; }
const Finds kFinds;
Find Finds::operator[](int i) const { const int k = xFind + i * 4; return {Text(k), Text(k + 1), Picture(i), Text(k + 2), Text(k + 3)}; }
const int kFindCount = nFind / 4;

void DrawFind(Pen& p, int i, int x, int y, uint32_t veil, fl dark, bool edge) {
    if (i >= kPieceFind) { DrawPiece(p, i - kPieceFind, x, y); return; } const Art& a = kFinds[i].art; const int x0 = x - a.w / 2, y0 = y - a.h / 2; const Inks inks = dark > 0 ? kInksF.Faded(veil, dark) : kInksF; const uint32_t line = Tint(0x1c1b1f, veil, dark);
    if (edge) for (int v = 0; v < a.h; ++v) for (int u = 0; u < a.w; ++u) if (kInksF.Has(a.rows[v][u])) for (const auto& [dx, dy] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) { const int q = u + dx, z = v + dy; if (q < 0 || z < 0 || q >= a.w || z >= a.h || !kInksF.Has(a.rows[z][q])) p.Dot(x0 + q, y0 + z, line); }
    for (int v = 0; v < a.h; ++v) for (int u = 0; u < a.w; ++u) if (const uint32_t c = inks.Raw(a.rows[v][u])) p.Dot(x0 + u, y0 + v, c & 0xffffff);
}
}  // namespace games::tide
