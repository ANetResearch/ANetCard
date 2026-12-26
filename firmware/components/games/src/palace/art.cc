#include "art.h"

namespace games::palace_ {
namespace {
#define ROWS(name, ...) constexpr const char* name[] = {__VA_ARGS__}
ROWS(kKeyRows, ".WWWWW.........", "WffffcWWWWWWWW.", "WfWWWfcccccccfW", "WfW.WffffffffcW", "WfWWWfcWWcWcWfW", "WcffffcW.WcWfcW", ".WWWWWW..WWWWW.");
ROWS(kLetterRows, "WWWWWWWWWWWWW", "WlccccccccclW", "WclcccccccclW", "WcclccccclccW", "WccclcbclcccW", "WcccclbbccccW", "WcccccccccccW", "WdddddddddddW", "WWWWWWWWWWWWW");
ROWS(kGlassesRows, ".WW.......WW..", "WkkW.....WkkW.", "WkWWWWWWWWWkWW", "WkkkkkWkkkkkW.", "WkllgkkkllgkW.", "WkglgkWkglgkW.", "WWkkkWWWkkkWW.", "..WWW...WWW...");
ROWS(kShellRows, "....WWWWW....", "..WWfcfcfWW..", ".WfcffcffcfW.", ".WfcfcfcfcfW.", "WfcfcfcfcfcfW", "WfcfcfcfcfcfW", ".WfcfcfcfcfW.", "..WWdfcfdWW..", "....WdddW....", "....WWWWW....");
ROWS(kWatchRows, "....WWWW....", "...WfWWfW...", "...WWccWW...", "..WWccccWW..", ".WcllkllcdW.", "WcllgkgllcdW", "WcllgkkkgcdW", "WcllgggglcdW", ".WcllllllcW.", "..WdccccdW..", "...WWWWWW...");
ROWS(kPhotoRows, "WWWWWWWWWWWW", "WllllllllllW", "WlssssssfslW", "WlsskkssfslW", "WlskkkkssslW", "WlskWkWksslW", "WlrrkkrrrslW", "WllllllllllW", "WllllllllllW", "WWWWWWWWWWWW");
ROWS(kStarRows, ".....WW.....", "....WffW....", "....WffW....", "WWWWWffWWWWW", "WfffffffffcW", ".WffffffffW.", "..WffffffW..", "..WffffcfW..", ".WffcWWfcfW.", ".WcWW..WWcW.", "..W......W..");
ROWS(kSleepRows, "...........mmmm...", "..k..k...mmkkkkmm.", "..kkkkmmmkkkkkkkkm", ".kkkkkkkkkkkkkkkkk", ".kmmkmmkkkkkkkkkkk", ".kkkkkkkkkkkkkkkkk", "..kkkkkkkkkkkkkkkk", "kkkkkkkkkkkkkkkkk.", ".mkkkkkkkkkkkkk...");
ROWS(kSitRows, "k...k......", "kk.kk......", "kkkkkm.....", "ykkyk......", "ykkyk......", "kkkkkm.....", ".kkkkkm....", ".kkkkkkm...", ".kkkkkkkm..", ".kkkkkkkk..", ".kkkkkkkk.k", ".k.kkkkkk.k", ".k.kkkkkkkk", ".kk.kkkkkk.");
ROWS(kWalkRows, "k...k..........k.", "kk.kk.........kk.", "kkkkk.........k..", "ykkyk........kk..", "ykkykmmmmmmmkk...", ".kkkkkkkkkkkkk...", "...kkkkkkkkkkk...", "...kkkkkkkkkkk...", "...kk.kk..kk.kk..", "..kk...k..k...k..", "..k....kk.kk..kk.");
ROWS(kFlowerRows, ".ww.ww.", "wllwllw", ".wlylw.", "wllwllw", ".ww.ww.", "...g...", "..gg...");
ROWS(kSkyRows, ".....l.....", ".....w.....", "....lwl....", "..llwwwll..", "lwwwwwwwwwl", "..llwwwll..", "....lwl....", ".....w.....", ".....l.....");
#undef ROWS
// key loaf bell letter leaf cup glasses paw shell candle ticket watch photo star: those of this file, and of parts.h
constexpr Art kOwn[] = {kKeyRows, {}, {}, kLetterRows, {}, {}, kGlassesRows, {}, kShellRows, {}, {}, kWatchRows, kPhotoRows, kStarRows};
constexpr uint8_t kOld[] = {0, kLoaf, kBell, 0, kLeaf, kCup, 0, kPaw, 0, kCandle, kTicket, 0, 0, 0};
}  // namespace

const Art kSleep = kSleepRows, kSit = kSitRows, kWalk = kWalkRows, kFlower = kFlowerRows, kSky = kSkyRows;

void Boxes(Hand& p, const char* s, const Inks& ink, int x, int y, int flip, num warm) {
    while (*s) {
        const uint32_t raw = ink[*s++], c = warm > 0 ? Mix(raw, kLamp, warm) : raw;
        for (; s[0] && s[0] != ' '; s += 4) {
            for (int i = 1; i < 4; ++i) if (!s[i] || s[i] == ' ') { s += i; goto next; }      // the rest of a box that is not whole draws nothing
            const int a = x + Sign62(s[0]), w = Sign62(s[2]); p.Rect(flip ? flip - a - w : a, y + Sign62(s[1]), w, Sign62(s[3]), c);
        }
    next:
        if (*s) ++s;
    }
}
void ThingOf(Hand& p, int kind, int x, int y) {
    const Art& a = kOwn[kind];
    if (a.rows) p.Draw(a, x - (a.w >> 1), y - (a.h >> 1), kThingInks); else Thing(p.pen, kOld[kind], x + p.x, y + p.y);
}
bool Thought(Hand& p, int x, int y, int w, int h, int hx, int hy, num k) {
    const uint32_t e = kThingInks['k'], a = kThingInks['W']; const int u = (hx + x + w / 2) >> 1, v = (hy + y + h) >> 1;
    if (k > 0.2) { p.Disc(hx, hy, 1.4, e); p.Dot(hx, hy, a); }
    if (k > 0.45) { p.Disc(u, v, 2.4, e); p.Disc(u, v, 1.4, a); }
    if (k > 0.7) for (int o = 0; o < 2; ++o) for (int i = 3, j = 0; j < 6; i = i == 3 ? 1 : 0, j += 2) p.Rect(x + i + o, y + j + o, w - 2 * i - 2 * o, h - 2 * j - 2 * o, o ? a : e);
    return k > 0.7;
}

}  // namespace games::palace_
