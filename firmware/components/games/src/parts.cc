#include "games/parts.h"

namespace games {

Tones Light(num p) {
    //                      when  top       middle    low       far       back      warm: how much the lamps give
    static constexpr struct { num at; uint32_t c[5]; num warm; } kDay[] = {
        {0.00, {0x3d3550, 0x85678a, 0xeab09a, 0x75607c, 0x4d4157}, 1.0}, {0.09, {0x8f8299, 0xdcb5ad, 0xf8dcc0, 0xab919b, 0x6d5d70}, 0.7},
        {0.20, {0xbab6bf, 0xe8d9ce, 0xfaecdb, 0xc4b4b2, 0x8a7d85}, 0.0}, {0.42, {0xcfcfd1, 0xe9e5e1, 0xfbf8f3, 0xcfc8c5, 0x9b918f}, 0.0},
        {0.56, {0xc5bab7, 0xecd8c4, 0xf9e4c8, 0xc5b1a6, 0x8d7d78}, 0.0}, {0.625, {0x77737a, 0x96919a, 0xb9b2b2, 0x8b868d, 0x5d5961}, 0.5},
        {0.74, {0x645f6b, 0x8d818c, 0xc4a7a2, 0x7c727d, 0x514a56}, 0.6}, {0.83, {0x4a3954, 0xa3536a, 0xeb9d80, 0x7a4860, 0x41304a}, 0.9},
        {0.92, {0x271f33, 0x5b3350, 0xa9506a, 0x472f48, 0x2d2336}, 1.0}, {1.00, {0x17151d, 0x2b2234, 0x503349, 0x30263a, 0x241d2c}, 1.0}};
    constexpr int n = sizeof kDay / sizeof *kDay;
    int i = 0;
    while (i < n - 2 && p > kDay[i + 1].at) i++;
    const auto &a = kDay[i], &b = kDay[i + 1];
    const num t = std::min(1.0, std::max(0.0, (p - a.at) / (b.at - a.at)));
    uint32_t c[5];
    for (int k = 0; k < 5; ++k) c[k] = Mix(a.c[k], b.c[k], t);
    Tones o;
    o.top = c[0]; o.mid = c[1]; o.low = c[2]; o.far = c[3]; o.back = c[4];
    o.warm = a.warm + (b.warm - a.warm) * t;
    o.ground = Mix(0x262129, o.back, 0.22);
    o.back2 = Mix(o.back, o.low, 0.22); o.back3 = Mix(o.back, 0x17151d, 0.3); o.near = Mix(o.back, 0x1c1920, 0.62); o.near2 = Mix(o.back, 0x1c1920, 0.25);
    o.edge = Mix(o.low, 0xffffff, 0.35); o.ground2 = Mix(o.ground, 0x000000, 0.25); o.ground3 = Mix(o.ground, o.low, 0.2);
    o.lamp = Mix(Mix(o.back, o.low, 0.5), 0xffe2b0, 0.35 + 0.65 * o.warm); o.shine = Mix(o.low, 0xffffff, 0.6);
    return o;
}

namespace {
constexpr const char* kLoafRows[] = {"...WWWWWWWW...", ".WWccccccccWW.", ".WcWccWccWccW.", "WccWccWccWcccW", "WcWccWccWccccW", "WccccccccccccW", "WdccccccccccdW", ".WddddddddddW.", "..WWWWWWWWWW.."};
constexpr const char* kTicketRows[] = {"..WWWWWWWWWW..", ".WbbbbbbbWbbW.", "WbbWWWWbbbbbbW", ".WbbbbbbbWbbW.", ".WbWWbWbbbbbW.", "WbbbbbbbbWbbbW", ".WbbbbbbbbbbW.", "..WWWWWWWWWW.."};
constexpr const char* kBellRows[] = {"...WWWWW......", ".WWsssssWW....", ".WslssssskW...", "WslsssssskkW..", "WslsssssskkWW.", "WssssssssskkWW", "WkkkkkkkkkkkkkW", ".WWWkkkWWWWkkkW", "...WkkkW..WWWW.", "...WWWWW......."};
constexpr const char* kPawRows[] = {"...WW...WW...", "..WkkW.WkkW..", ".WWkkWWWkkWW.", "WkkWWkkkWWkkW", "WkkWkkkkkWkkW", ".WWkkkkkkkWW.", "..WkkkkkkkW..", "..WkkkWkkkW..", "...WWW.WWW..."};
constexpr const char* kCupRows[] = {".WWWWWWWWWW...", "WkkkkkkkkkkWW.", "WbbbbbbbbbbbbW", "WbWbbbbbbbWWbW", "WbWbbbbbbbWWbW", "WbbbbbbbbbbbbW", ".WbbbbbbbbWWW.", "..WbbbbbbW....", "..WWWWWWWW...."};
constexpr const char* kCandleRows[] = {".....W.....", "....WfW....", "...WfrfW...", "...WfrfW...", "....WkW....", "..WWlllWW..", "..WlllggW..", "..WlllggW..", ".WWlllggWW.", "WsssssssssW", ".WsssssssW.", "..WWWWWWW.."};
constexpr const char* kLeafRows[] = {".......WWWWWW", ".....WWrrrrbW", "...WWrrrrrbrW", "..WrrbrrrbrrW", "..WrrbrrbrrrW", ".WrrrrbbrrrW.", ".WrrrrbbbbrW.", ".WrrrbrrrrW..", ".WWrbrrrWW...", ".WWbWWWW.....", "WbbW.........", ".WW.........."};
constexpr const char* kFigures[] = {".##.#..##..##..##..#.##.", "..#..##...#...#...#..###", ".##.#..#...#..#..#..####", "###....#.##....##..#.##.", "...#..##.#.#####...#...#", "#####...###....##..#.##.", ".##.#...###.#..##..#.##.", "####...#..#..#...#...#..", ".##.#..#.##.#..##..#.##.", ".##.#..##..#.###...#.##."};
}  // namespace

const Art kThings[kKinds] = {kLoafRows, kTicketRows, kBellRows, kPawRows, kCupRows, kCandleRows, kLeafRows};
const char* const kKindNames[kKinds] = {"loaf", "ticket", "bell", "paw", "cup", "candle", "leaf"};

void Thing(Pen& p, int kind, num x, num y, num fade, uint32_t ground) {
    const Art& a = kThings[kind];
    p.Draw(a, x - (a.w >> 1), y - (a.h >> 1), fade ? kThingInks.Faded(ground, fade) : kThingInks);
}
int Number(Pen& p, int n, int x, int y, uint32_t ink, uint32_t edge) {
    const std::string s = std::to_string(n);
    for (int pass = 0; pass < 2; ++pass) for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') continue;
        const char* f = kFigures[s[i] - '0'];
        for (int j = 0; j < 24; ++j) if (f[j] == '#') { const int u = x + static_cast<int>(i) * 5 + (j & 3), v = y + (j >> 2); if (pass) p.Dot(u, v, ink); else p.Rect(u - 1, v - 1, 3, 3, edge); }
    }
    return static_cast<int>(s.size()) * 5 - 1;
}

void Smiley(Pen& p, num ax, num ay, const Face& o) {
    constexpr uint32_t FILL = 0x100f12, WHITE = 0xffffff, LINE = 0x7d7577, LEG = 0xe93024, FAR_LEG = 0xb3261d;
    static constexpr int FOOT[8][2] = {{4, 0}, {2, 0}, {0, 0}, {-2, 0}, {-4, 1}, {-2, 3}, {1, 3}, {3, 1}}, BOB[8] = {1, 1, 0, 0, 1, 1, 0, 0};
    const int face = o.face, x = Round(ax), y = Round(ay); const bool walks = o.frame >= 0; const uint32_t line = o.line; const num squash = o.squash, leg = o.leg;
    const num w = 19 + (squash > 0 ? 2 * Ceil(squash / 2) : squash < 0 ? -2 : 0), h = 16 - squash;
    const num legs = o.pose == Pose::kSit ? 3 : squash > 0 ? std::max(2.0, 6 - squash) : 6;
    const num up = (walks ? BOB[o.frame] : 0) + o.bob;
    const num top = y - legs - h + (walks ? up : o.bob), x0 = x - (Cut(w) >> 1), bottom = top + h - 1;
    const uint32_t far = line == kRed ? FAR_LEG : Mix(line, 0, 0.25), near = line == kRed ? LEG : line;
    auto drawLeg = [&](num hx, num dx, num lift, uint32_t c, bool flat = true) {
        const num fy = y - 2 - lift, hy = bottom, fx = hx + dx * face;
        p.Line(hx, hy, fx, fy, c, 2);
        if (flat) p.Rect(face > 0 ? fx : fx - 2, fy, 4, 2, c); else p.Rect(face > 0 ? fx : fx - 1, fy, 3, 2, c);
    };
    const int a = o.front ? -4 : face > 0 ? -3 : 1, b = o.front ? 3 : face > 0 ? 2 : -4;
    if (o.pose == Pose::kJump) { drawLeg(x + a, -3, 1, far, false); drawLeg(x + b, 0, 0, near, false); }
    else if (o.pose == Pose::kFall) { drawLeg(x + a, -2, 1, far, false); drawLeg(x + b, 3, 2, near, false); }
    else if (o.pose == Pose::kSit) { const num s = leg; p.Rect(x + 3, bottom - 1, 5, 2, far); p.Rect(x + 7, bottom, 2, 4 - (s > 0 ? 1 : 0), far); p.Rect(x + 7, bottom + 3 - (s > 0 ? 1 : 0), 3, 2, far); p.Rect(x + 1, bottom, 5, 2, near); p.Rect(x + 5, bottom, 2, 5 - (s < 0 ? 1 : 0), near); p.Rect(x + 5, bottom + 4 - (s < 0 ? 1 : 0), 3, 2, near); }
    else if (o.pose == Pose::kWave) {
        p.Rect(x - 4, bottom, 2, y - bottom, near); p.Rect(x - 5, y - 2, 4, 2, near);
        const num k = leg; p.Line(x + 5, bottom - 1, x + 11, bottom - 2 - k, near, 2); p.Rect(x + 11 + (k > 1 ? 0 : 1), bottom - 5 - k, 2, 4, near);
    } else if (walks) {
        const int *f = FOOT[o.frame], *g = FOOT[(o.frame + 4) & 7];
        drawLeg(x + a, g[0], g[1], far); drawLeg(x + b, f[0], f[1], near);
    } else { drawLeg(x + a, 0, 0, o.front ? near : far); drawLeg(x + b, 0, leg > 0 ? 1 : 0, near); }
    // the point of the speech bubble, behind
    const num back = o.front ? 1 : -face, tx = x + back * 5, ty = bottom; const int t = Round(o.tail);
    p.Rect(tx - 2, ty, 5, 1, FILL); p.Dot(tx - 3, ty, line); p.Dot(tx + 3, ty, line);
    // the body, row by row: rounded corners, the upper half may lean
    for (int j = 0; j < h; j++) {
        const num k = std::min<num>(j, h - 1 - j), inset = k == 0 ? 3 : k <= 2 ? 1 : 0, s = o.lean && j < h / 2 ? Sign(o.lean) : 0;
        const num l = x0 + inset + s, r = x0 + w - 1 - inset + s, yy = top + j;
        if (k == 0) { p.Rect(l, yy, r - l + 1, 1, line); continue; }
        p.Rect(l, yy, r - l + 1, 1, FILL); p.Dot(l, yy, line); p.Dot(r, yy, line);
        if (k == 1) { p.Dot(l + 1, yy, line); p.Dot(r - 1, yy, line); }
    }
    p.Rect(tx - 1, ty, 3, 1, FILL);
    p.Dot(tx - 2, ty + 1, line); p.Dot(tx + 2, ty + 1, line); p.Rect(tx - 1, ty + 1, 3, 1, FILL);
    p.Dot(tx - 1 + t, ty + 2, line); p.Dot(tx + 1 + t, ty + 2, line); p.Dot(tx + t, ty + 2, FILL); p.Dot(tx + t, ty + 3, line);
    // the constellation on its forehead
    const num s = o.lean ? Sign(o.lean) : 0; auto q = [&](int u, int v, uint32_t c) { p.Dot(x + u * (o.front ? 1 : face) + s, top + v, c); };
    if (h > 12) {
        for (int u : {-5, -4, -3}) q(u, 2, LINE);
        q(-2, 3, LINE); for (int u : {-1, 0, 1}) q(u, 4, LINE);
        q(5, 3, LINE); q(3, 4, LINE); q(4, 4, LINE); q(-6, 2, kRed); q(-2, 2, kRed); q(-2, 4, kRed); q(2, 4, kRed); q(5, 2, kRed);
    }
    const num fx = x + (o.front ? 0 : face * 2) + o.look[0], fy = top + std::max(5, Round(h * 0.42)) + o.look[1];
    for (int e : {-3, 3}) {
        const num ex = fx + e;
        if (o.eyes == Eyes::kShut) p.Rect(ex - (e < 0 ? 1 : 0), fy + 2, 2, 1, WHITE);
        else if (o.eyes == Eyes::kTight) { const int d = e < 0 ? 1 : -1; p.Dot(ex - d, fy, WHITE); p.Dot(ex, fy + 1, WHITE); p.Dot(ex - d, fy + 2, WHITE); }
        else p.Rect(ex - (e < 0 ? 1 : 0), fy, 2, 3, WHITE);
    }
    const num my = fy + 4;
    if (o.mouth == Mouth::kOpen) { p.Rect(fx - 3, my, 7, 1, WHITE); p.Rect(fx - 2, my + 1, 5, 1, WHITE); p.Rect(fx - 1, my + 2, 3, 1, WHITE); }
    else if (o.mouth == Mouth::kFlat) p.Rect(fx - 2, my + 1, 5, 1, WHITE);
    else if (o.mouth == Mouth::kO) { p.Rect(fx - 1, my, 3, 1, WHITE); p.Dot(fx - 1, my + 1, WHITE); p.Dot(fx + 1, my + 1, WHITE); p.Rect(fx - 1, my + 2, 3, 1, WHITE); }
    else { p.Dot(fx - 3, my, WHITE); p.Dot(fx + 3, my, WHITE); p.Rect(fx - 2, my + 1, 5, 1, WHITE); }
}

}  // namespace games
