// What bites and is no fish. Each may stand in a tank afterwards. New ones go to the end (at most kMostFinds in world.h).
#include "fish.h"
#include "text.h"
#include "piece.h"

namespace games::tide {
namespace {
const Inks kInksF{{'k', 0x1c1b1f}, {'w', 0xfbf9f6}, {'c', 0xf3e6cd}, {'s', 0xbcc4cc}, {'g', 0x97a0ae}, {'d', 0x6c7488}, {'D', 0x4d5163}, {'b', 0x8d3751}, {'p', 0x5e2740}, {'o', 0xb98238}, {'h', 0xdda54c}, {'y', 0xffe2a0}, {'r', 0xad6239}, {'u', 0x6b4c3a}, {'n', 0x4a3630}, {'t', 0x2f676e}, {'l', 0x5f9c9a}, {'m', 0x55663e}, {'f', 0x7c9559}, {'v', 0x2b3a5a}, {'e', 0x41648e}, {'i', 0xbcd4de}, {'q', 0xecb68e}, {'z', 0xb8946c}};
constexpr const char* kBoot[] = {"uuuuuu....", "uznnnu....", "uuunuu....", "uzunuu....", "uuunuu....", "uzunuuuu..", "uuuuunuuu.", "uuuuuunuuu", "kkkkkkkkkk", "kkk.kkkkk."};
constexpr const char* kBottle[] = {"...llllllll.....", "..liiiiiiiil....", ".liccccccccilll.", ".licuuuuuucilloo", ".liccccccccilloo", ".licuuuucccilll.", "..liiiiiiiil....", "...llllllll....."};
constexpr const char* kUmbrella[] = {"......k......", "....bbbbb....", "..bbbpbpbbb..", ".bbbpbbbpbbb.", "bbbbpbbbpbbbb", "b.bb.bkb.bb.b", "......k......", "......k......", "......k......", "......k......", "....k.k......", ".....k......."};
constexpr const char* kTeapot[] = {"......bb......", "....cccccc....", "...cwcccccc...", ".ccwccccccccc.", "c.cwcebceccc.c", "c.cccbecbccccc", "c.cccccccccc..", ".cccccccccc...", "...zzzzzz....."};
constexpr const char* kKey[] = {"..hhh.........", ".hy..h........", "hy....hhhhhhhh", "h.....hooooooo", ".h...h....o.oo", "..hhh.....o..o"};
constexpr const char* kGlove[] = {"..e.e.......", ".eeeee.e....", ".eeeeeee....", ".eeeeeee.ee.", ".eeeeeeeeee.", ".eeeeeeeee..", "..eeeeeee...", "..vvvvvv....", "..iiiiii....", "..vvvvvv...."};
constexpr const char* kAlarm[] = {".hh.....hh.", "hhhkkkkkhhh", ".hkwwwwwkh.", ".kwwwkwwwk.", ".kwwwkwwwk.", ".kwwwkkkwk.", ".kwwwwwwwk.", ".kwwwwwwwk.", "..kwwwwwk..", "...kkkkk...", "..k.....k.."};
constexpr const char* kSign[] = {"kkkkkkkkkkkkk", "kccccccccccck", "kcccdddccbcck", "kbcddddddccck", "kcbcdddccdcck", "kccbcccccccck", "kkkkkkkkkkkkk", "......u......", "......u......", "......u......", "......u......", ".....uuu....."};
constexpr const char* kFloat[] = {"....k....", "....k....", "...bbb...", "..bbbbb..", ".bbqbbbb.", ".bbbbbbb.", ".wwwwwww.", ".wwwwwww.", "..wwwww..", "...www...", "....k...."};
constexpr const char* kRecord[] = {"....kkkkk....", "..kkDkkkkkk..", ".kkDkkkkkkkk.", ".kDkkbbbkkkk.", "kkkkbbbbbkkkk", "kkkkbbwbbkkkk", "kkkkbbbbbkkkk", ".kkkkbbbkkDk.", ".kkkkkkkkDkk.", "..kkkkkkDkk..", "....kkkkk...."};
constexpr const char* kGlobe[] = {"...iiiii...", "..iwvvvvi..", ".iwvvwvvvi.", ".ivvvvvwvi.", ".ivwvrvvvi.", ".ivvrrrvwi.", ".iwwcccwwi.", "..iwwwwwi..", "..uuuuuuu..", ".uuzzzzzuu.", ".nnnnnnnnn."};
constexpr const char* kDoor[] = {"..nnnnnn..", ".nttttttn.", "ntlllllltn", "ntltttlttn", "ntltttlttn", "ntllllllhn", "ntltttltyn", "ntltttlttn", "ntltttlttn", "ntlllllltn", "nttttttttn"};
constexpr const char* kGlasses[] = {"k...........k", ".kkkkk.kkkkk.", "kiiiiikiiiiik", "kiwiiikiwiiik", "kiiiiikiiiiik", ".kkkkk.kkkkk."};
constexpr const char* kToyBoat[] = {"......w......", "......ww.....", "......www....", "....w.wwww...", "...ww.wwwww..", "..www.wwwwww.", "......u......", "bbbbbbbbbbbbb", ".bqqqqqqqqqb.", "..bbbbbbbbb.."};
constexpr const char* kPhone[] = {"..kkkkkkkkk..", ".kDkkkkkkkDk.", ".kkk..k..kkk.", ".kk.kkkkk.kk.", "...kkwwwkk...", "..kkwkwkwkk..", "..kkwwkwwkk..", ".kkkwkwkwkkk.", ".kkkkwwwkkkk.", ".kkkkkkkkkkk."};
constexpr const char* kLampPost[] = {"...k...", "..kkk..", ".kyyyk.", ".kywyk.", ".kyyyk.", "..kkk..", "...k...", "...k...", "...k...", "...k...", "..kkk..", ".kkkkk."};
constexpr const char* kTicket[] = {"cccccccccccccc", "cbbbcccccccccc", "cbbbcuuuuuuccc", "cbbbcccccccc.c", "cbbbcuuuucccc.", "cbbbcccccccc.c", "cbbbcuuuuuuccc", "cccccccccccccc"};
constexpr const char* kChess[] = {"...ww....", "..wwwww..", ".wwkwwww.", "wwwwwwww.", "ww.wwwww.", "...wwwww.", "..wwwww..", "..wwwww..", ".wwwwwww.", ".ggggggg.", "ggggggggg"};
constexpr const char* kBone[] = {"..............w.", "w...w.w.w.w..www", ".w..w.w.w.w.wwkw", "..wwwwwwwwwwwwww", ".w..w.w.w.w.wwww", "w...w.w.w.w..ww.", "................"};
constexpr const char* kWeed[] = {"...f......f..", "..ff..m..ff..", "..f..mm..f...", ".ff..m..ff.m.", ".f...mm.f.mm.", ".ff...m.ffm..", "..ff.mm..fm..", "...f.m..ffm..", "..ff.mm.f.mm.", "..f...mff.m..", "..ff..mf.mm..", "...ffmmffm..."};
constexpr const char* kHat[] = {"....rrrrr....", "...rrrrrrr...", "...rrzrrrr...", "...rrrrrrr...", "...kkkkkkk...", ".rrrrrrrrrrr.", "rrrrrrrrrrrrr", "..uuuuuuuuu.."};
constexpr const char* kCompass[] = {"....hhh....", "..hhoooh...", ".hoccccch..", ".occbccco..", "hoccbcccoh.", "hoccwcccoh.", "hocccvccoh.", ".occcvcco..", ".hocccccoh.", "..hhooohh..", "....hhh...."};
constexpr const char* kRightBoot[] = {"....uuuuuu", "....unnnzu", "....uunuuu", "....uunuzu", "....uunuuu", "..uuuunuzu", ".uuunuuuuu", "uuunuuuuuu", "kkkkkkkkkk", ".kkkkk.kkk"};
}  // namespace
namespace { constexpr const Art kArts[] = {Art(kBoot), Art(kBottle), Art(kUmbrella), Art(kTeapot), Art(kKey), Art(kGlove), Art(kAlarm), Art(kSign), Art(kFloat), Art(kRecord), Art(kGlobe), Art(kDoor), Art(kGlasses), Art(kToyBoat), Art(kPhone), Art(kLampPost), Art(kTicket), Art(kChess), Art(kBone), Art(kWeed), Art(kHat), Art(kCompass), Art(kRightBoot)}; }
const Finds kFinds;
Find Finds::operator[](int i) const { const int k = xFind + i * 4; return {Text(k), Text(k + 1), kArts[i], Text(k + 2), Text(k + 3)}; }
const int kFindCount = nFind / 4;

void DrawFind(Pen& p, int i, int x, int y, uint32_t veil, fl dark, bool edge) {
    if (i >= kPieceFind) { DrawPiece(p, i - kPieceFind, x, y); return; } const Art& a = kFinds[i].art; const int x0 = x - a.w / 2, y0 = y - a.h / 2; const Inks inks = dark > 0 ? kInksF.Faded(veil, dark) : kInksF; const uint32_t line = Tint(0x1c1b1f, veil, dark);
    if (edge) for (int v = 0; v < a.h; ++v) for (int u = 0; u < a.w; ++u) if (kInksF.Has(a.rows[v][u])) for (const auto& [dx, dy] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) { const int q = u + dx, z = v + dy; if (q < 0 || z < 0 || q >= a.w || z >= a.h || !kInksF.Has(a.rows[z][q])) p.Dot(x0 + q, y0 + z, line); }
    for (int v = 0; v < a.h; ++v) for (int u = 0; u < a.w; ++u) if (const uint32_t c = inks.Raw(a.rows[v][u])) p.Dot(x0 + u, y0 + v, c & 0xffffff);
}
}  // namespace games::tide
