// What bites and is no fish. Each may stand in a tank afterwards. New ones go to the end (at most kMostFinds in world.h).
#include "fish.h"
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
const Find kFinds[] = {
    {"A boot", "一只靴子", kBoot, "Left foot. The sea keeps the right one.", "左脚的。右脚那只，海留着。"},
    {"A letter in a bottle", "瓶中信", kBottle, "'Is anybody there?' Yes. We wrote back.", "“有人在吗？”有，我们回信了。"},
    {"An umbrella", "一把伞", kUmbrella, "Of no use to a fish. It was very wet.", "对鱼没有用，它湿透了。"},
    {"A teapot", "茶壶", kTeapot, "Still warm. Nobody wants to discuss it.", "还是温的，没人想讨论这件事。"},
    {"A key", "一把钥匙", kKey, "Fits nothing here. We tried everything here.", "这里没有它能开的锁，全试过了。"},
    {"A glove", "一只手套", kGlove, "Waved as it came up.", "上来的时候还招了招手。"},
    {"An alarm clock", "闹钟", kAlarm, "Goes off at 5.30. Fish have complained.", "每天五点半响，鱼已经投诉了。"},
    {"A sign", "一块牌子", kSign, "It says: no fishing. Caught it anyway.", "上面写着：禁止钓鱼。还是被钓上来了。"},
    {"Somebody's float", "别人的浮漂", kFloat, "Somewhere an angler is still waiting.", "某个地方，还有人在等它动。"},
    {"A record", "一张唱片", kRecord, "Side B is mostly whales.", "B 面基本上都是鲸鱼。"},
    {"A snow globe", "雪花球", kGlobe, "A small pier in it. A small card on the pier.", "里面有个小码头，码头上有张小卡片。"},
    {"A very small door", "一扇很小的门", kDoor, "Closed. We knocked. We will try again.", "关着的。敲过了，下次再来。"},
    {"Reading glasses", "老花镜", kGlasses, "Now we know why the squid bumped into us.", "难怪那条鱿鱼会撞上来。"},
    {"A toy boat", "玩具船", kToyBoat, "Better kept than ours.", "保养得比我们的船还好。"},
    {"A telephone", "一部电话", kPhone, "It rang once. Wrong number.", "响过一次，打错了。"},
    {"A street lamp", "一盏路灯", kLampPost, "Works. Somebody down there will miss it.", "还能亮，底下有人会想念它的。"},
    {"A ferry ticket", "渡轮票", kTicket, "For the 7.40. One way.", "七点四十分那班，单程。"},
    {"A chess horse", "一枚棋子马", kChess, "Somewhere, someone is losing slowly.", "某个地方，有人正在慢慢输掉一盘棋。"},
    {"Fish bones", "一副鱼骨头", kBone, "Somebody was here before us, and was hungry.", "有谁先来过，而且饿了。"},
    {"Seaweed", "一把海草", kWeed, "It fought like a salad.", "搏斗起来像一盘凉菜。"},
    {"A hat", "一顶帽子", kHat, "Fits. That is what worries us.", "戴着正好，这才让人担心。"},
    {"A compass", "指南针", kCompass, "Points at you, wherever you stand.", "不管站在哪里，它都指着你。"},
    {"The other boot", "另一只靴子", kRightBoot, "The right one. The sea has thought it over.", "右脚的。海想通了。"},
};
const int kFindCount = sizeof kFinds / sizeof *kFinds;

void DrawFind(Pen& p, int i, int x, int y, uint32_t veil, fl dark, bool edge) {
    if (i >= kPieceFind) { DrawPiece(p, i - kPieceFind, x, y); return; } const Art& a = kFinds[i].art; const int x0 = x - a.w / 2, y0 = y - a.h / 2; const Inks inks = dark > 0 ? kInksF.Faded(veil, dark) : kInksF; const uint32_t line = Tint(0x1c1b1f, veil, dark);
    if (edge) for (int v = 0; v < a.h; ++v) for (int u = 0; u < a.w; ++u) if (kInksF.Has(a.rows[v][u])) for (const auto& [dx, dy] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) { const int q = u + dx, z = v + dy; if (q < 0 || z < 0 || q >= a.w || z >= a.h || !kInksF.Has(a.rows[z][q])) p.Dot(x0 + q, y0 + z, line); }
    for (int v = 0; v < a.h; ++v) for (int u = 0; u < a.w; ++u) if (const uint32_t c = inks.Raw(a.rows[v][u])) p.Dot(x0 + u, y0 + v, c & 0xffffff);
}
}  // namespace games::tide
