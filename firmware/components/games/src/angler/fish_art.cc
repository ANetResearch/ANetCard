// How the animals of "Tidings" are drawn: outline, fins, pattern, eye, and at last a thin line round all of it.
#include <cstdlib>

#include "fish.h"

namespace games::tide {
const uint32_t kHue[kHues] = {
    0x1c1b1f, 0x35323c, 0x4d5163, 0x6c7488, 0x97a0ae, 0xbcc4cc, 0xdfe2e2, 0xfbf9f6, 0xf3e6cd, 0xd9c39a, 0xdcbd70, 0xdda54c, 0xb98238, 0xad6239, 0x97473a, 0xc48464, 0xecb68e, 0xd98a78, 0xc96a5a, 0xd59aa0, 0xecc8c4,
    0x8d3751, 0x5e2740, 0x5a3f60, 0x8b7192, 0xbca6c4, 0x3d3550, 0x2b3a5a, 0x41648e, 0x7ca0c0, 0xbcd4de, 0x2f676e, 0x5f9c9a, 0xa6cbb9, 0x2f4a42, 0x55663e, 0x7b7842, 0x7c9559, 0xb5bd74, 0x4a3630, 0x6b4c3a, 0x8f6b50, 0xb8946c, 0xffe2a0, 0x9be0d0};

namespace {
constexpr int SW = kSmallW, SH = kSmallH;                    // the small picture
constexpr fl kKnot[9] = {0, 0.05f, 0.12f, 0.25f, 0.4f, 0.55f, 0.7f, 0.85f, 1};
// up, low: the outline above and below the axis at the knots, a digit of base 36 is 1.5 % of the body. The fins: kind, from, to (% of the body), height
// (% of the body). tail: kind, length, half height. pec: 0 none 1 small 2 long 3 wing 4 fan; where, length. eye: where, height (% of the upper side), size (1/1000).
struct Form {
    const char *up, *low; uint8_t dorsal, d0, d1, dh, anal, a0, a1, ah, tail, tl, th, pec, pq, pl, pel, ex, ev, er, wave;
};
constexpr Form kForms[] = {
    /* perch    */ {"247bcb853", "135898643", dSpiny, 28, 84, 13, dSoft, 62, 82, 9, tFork, 22, 15, 1, 29, 15, 1, 12, 35, 30, 3},
    /* bass     */ {"136899864", "246899754", dTwo, 34, 86, 12, dSoft, 64, 82, 9, tFork, 22, 15, 1, 29, 14, 1, 11, 45, 24, 3},
    /* tuna     */ {"147aba731", "1469a9631", dTwo, 32, 62, 12, dHigh, 60, 68, 12, tMoon, 16, 22, 2, 30, 20, 1, 9, 25, 20, 3},
    /* mackerel */ {"135787531", "134677531", dTwo, 34, 70, 9, dSoft, 62, 70, 6, tFork, 18, 14, 1, 24, 9, 1, 9, 30, 22, 4},
    /* herring  */ {"135777532", "1469a9642", dSingle, 44, 58, 10, dSoft, 74, 88, 4, tFork, 22, 15, 1, 25, 10, 1, 9, 30, 27, 4},
    /* minnow   */ {"136887643", "136887643", dSingle, 50, 63, 11, dSoft, 66, 78, 8, tFork, 24, 14, 1, 26, 12, 1, 12, 30, 36, 4},
    /* salmon   */ {"136899754", "135898644", dSingle, 42, 58, 10, dSoft, 70, 82, 8, tSquare, 17, 13, 1, 24, 12, 1, 10, 35, 18, 3},
    /* pike     */ {"124677753", "123566643", dRear, 72, 88, 11, dSoft, 73, 87, 10, tFork, 18, 14, 1, 28, 9, 1, 15, 50, 19, 3},
    /* barracuda*/ {"123566543", "134566543", dTwo, 44, 80, 9, dRear, 70, 80, 8, tFork, 18, 15, 1, 32, 9, 1, 15, 45, 22, 3},
    /* bream    */ {"27djljfa5", "147cedb85", dSpiny, 28, 88, 12, dSoft, 62, 84, 8, tFork, 24, 19, 2, 28, 26, 1, 14, 42, 34, 2},
    /* disc     */ {"15blqrne6", "148iopme6", dLong, 26, 95, 13, dLong, 45, 95, 12, tSquare, 17, 13, 1, 30, 16, 1, 14, 20, 38, 2},
    /* moon     */ {"4bhnponh7", "4aipsqkc6", dHigh, 34, 86, 16, dLong, 58, 88, 8, tMoon, 15, 20, 1, 32, 18, 1, 15, 25, 36, 2},
    /* carp     */ {"148dgfc85", "146acb985", dSingle, 36, 76, 14, dSoft, 74, 86, 9, tFork, 22, 17, 1, 26, 14, 1, 13, 35, 24, 3},
    /* catfish  */ {"247998754", "3689a9754", dSingle, 30, 42, 14, dLong, 58, 84, 9, tFork, 18, 14, 1, 24, 13, 1, 10, 40, 17, 4},
    /* eel      */ {"123333221", "123333221", dLong, 26, 100, 3, dLong, 44, 100, 3, tPoint, 4, 2, 1, 13, 4, 0, 5, 30, 10, 9},
    /* moray    */ {"246666543", "356666543", dLong, 12, 100, 6, dLong, 50, 100, 4, tPoint, 5, 4, 0, 0, 0, 0, 7, 45, 13, 8},
    /* goby     */ {"478876544", "466665544", dTwo, 28, 84, 13, dSoft, 58, 82, 8, tRound, 20, 12, 4, 30, 17, 0, 11, 80, 34, 3},
    /* wrasse   */ {"147abba87", "1469aa987", dLong, 26, 86, 10, dLong, 56, 84, 9, tRound, 19, 13, 1, 28, 14, 1, 13, 45, 25, 3},
    /* parrot   */ {"48bddcb97", "48bccba97", dLong, 26, 88, 9, dLong, 56, 86, 8, tMoon, 20, 17, 1, 28, 16, 1, 13, 42, 24, 3},
    /* grouper  */ {"258cedb86", "369bccca7", dSpiny, 28, 86, 13, dSoft, 62, 82, 11, tRound, 20, 14, 4, 30, 17, 1, 13, 50, 24, 2},
    /* scorpion */ {"37bdca854", "48aba8644", dSpikes, 22, 86, 18, dSoft, 62, 80, 11, tRound, 20, 13, 4, 32, 26, 1, 14, 55, 36, 2},
    /* puffer   */ {"37bfhgc74", "26bhkje74", dRear, 74, 86, 11, dRear, 74, 85, 9, tRound, 17, 10, 4, 30, 13, 0, 16, 45, 40, 2},
    /* box      */ {"49eggge74", "38bddda53", dRear, 72, 84, 11, dRear, 72, 83, 9, tFan, 24, 11, 4, 32, 12, 0, 17, 45, 42, 2},
    /* shark    */ {"135898632", "235776432", dFin, 38, 52, 15, dRear, 78, 86, 5, tShark, 24, 24, 3, 30, 22, 1, 9, 35, 15, 4},
    /* hammer   */ {"235898632", "235776432", dFin, 34, 46, 21, dRear, 76, 85, 6, tShark, 26, 26, 3, 28, 17, 1, 3, 40, 16, 4},
    /* whalesh. */ {"679bcb742", "579ba9642", dFin, 50, 62, 12, dRear, 78, 85, 5, tShark, 22, 26, 3, 27, 22, 1, 6, 10, 11, 3},
    /* thresher */ {"136898632", "136886432", dFin, 40, 53, 14, dRear, 80, 86, 4, tShark, 82, 34, 3, 28, 22, 1, 8, 35, 22, 3},
    /* marlin   */ {"147997531", "135898531", dSail, 22, 74, 14, dHigh, 62, 74, 9, tMoon, 16, 24, 2, 28, 18, 1, 8, 25, 18, 3},
    /* mola     */ {"4biprrqpo", "4biprrqpo", dFin, 72, 92, 40, dFin, 72, 92, 40, tNone, 9, 34, 1, 32, 12, 0, 12, 22, 22, 1},
    /* flat     */ {"17cikjf94", "17cikjf94", dLong, 6, 94, 9, dLong, 20, 94, 9, tRound, 17, 11, 1, 30, 12, 0, 11, 30, 26, 2},
    /* angler   */ {"8dghfca75", "6eijhda75", dRear, 70, 84, 13, dRear, 72, 84, 10, tFan, 24, 13, 4, 46, 12, 0, 22, 62, 17, 2},
    /* hatchet  */ {"479a98643", "4ahnnc643", dSingle, 40, 52, 12, dLong, 62, 84, 6, tFork, 24, 15, 2, 32, 16, 0, 15, 35, 66, 2},
    /* gulper   */ {"599753211", "4ce853211", dLong, 26, 100, 2, dLong, 36, 100, 2, tWhip, 40, 2, 0, 0, 0, 0, 5, 72, 9, 6},
    /* sturgeon */ {"124787643", "123555432", dRear, 76, 86, 9, dRear, 80, 88, 7, tShark, 20, 18, 3, 24, 12, 1, 14, 45, 13, 3},
    /* coelac.  */ {"26adedbaa", "37acddbaa", dTwo, 34, 84, 15, dSoft, 68, 80, 11, tLobes, 26, 16, 4, 28, 20, 1, 13, 50, 25, 2},
    /* needle   */ {"111355432", "111355432", dRear, 74, 92, 9, dRear, 74, 92, 9, tFork, 12, 11, 1, 35, 8, 1, 25, 45, 19, 5},
    /* arapaima */ {"136899863", "135899863", dRear, 66, 92, 9, dRear, 68, 92, 9, tRound, 10, 7, 1, 20, 11, 1, 9, 50, 15, 4},
    /* knife    */ {"148976421", "147998642", dNone, 0, 0, 0, dLong, 16, 94, 9, tPoint, 9, 2, 1, 17, 9, 0, 8, 40, 14, 5},
    /* flying   */ {"135676542", "135787642", dRear, 72, 86, 8, dRear, 74, 86, 6, tFork, 24, 20, 3, 26, 52, 1, 9, 35, 38, 3},
    /* cod      */ {"2479a8642", "247997532", dThree, 28, 90, 11, dTwo, 52, 88, 8, tSquare, 15, 12, 1, 27, 13, 1, 12, 45, 26, 3},
    /* lump     */ {"4aehhf954", "38beed844", dRear, 66, 82, 11, dRear, 66, 82, 10, tRound, 18, 11, 4, 32, 14, 0, 15, 42, 27, 2},
    /* trigger  */ {"15agjhc74", "15agigc64", dRear, 56, 86, 16, dRear, 60, 86, 15, tMoon, 20, 17, 1, 34, 10, 0, 24, 52, 25, 2},
    /* surgeon  */ {"27chjjg94", "26bgiif84", dLong, 18, 92, 11, dLong, 40, 92, 10, tMoon, 22, 21, 1, 28, 18, 1, 16, 55, 28, 2},
    /* oar      */ {"223222221", "223222211", dCrest, 2, 100, 4, dNone, 0, 0, 0, tPoint, 3, 1, 1, 7, 4, 1, 4, 20, 9, 8},
    /* mahi     */ {"4bddcb742", "257998632", dLong, 8, 94, 11, dLong, 54, 92, 7, tMoon, 20, 21, 1, 24, 13, 1, 9, 22, 20, 3},
    /* piranha  */ {"27bhkje84", "39djljd74", dSingle, 46, 62, 12, dLong, 62, 88, 10, tFork, 20, 17, 1, 30, 13, 1, 15, 30, 34, 2},
    /* idol     */ {"14akrrmc5", "148ioojb5", dStream, 30, 88, 28, dLong, 58, 90, 14, tFork, 16, 14, 1, 30, 14, 1, 17, 35, 36, 2},
    /* archer   */ {"135899842", "148bddb63", dRear, 56, 80, 15, dLong, 56, 84, 10, tSquare, 18, 13, 1, 30, 15, 1, 13, 40, 40, 3},
    /* blob     */ {"6cgfda864", "7dffca854", dLong, 38, 88, 5, dLong, 58, 88, 4, tRound, 17, 8, 4, 32, 18, 0, 14, 58, 26, 2},
    /* rat      */ {"37cddb854", "37bcba742", dFin, 26, 38, 21, dNone, 0, 0, 0, tWhip, 46, 2, 3, 30, 28, 1, 14, 48, 38, 4},
    /* jack     */ {"37cfgeb61", "247bedb61", dHigh, 40, 84, 14, dHigh, 54, 84, 13, tMoon, 20, 23, 2, 29, 24, 1, 12, 40, 28, 2},
    /* gurnard  */ {"26abb9753", "136776543", dTwo, 28, 82, 14, dLong, 52, 82, 7, tSquare, 17, 12, 4, 30, 33, 1, 17, 70, 26, 3},
    /* dragon   */ {"244444321", "255554321", dRear, 82, 94, 7, dRear, 82, 94, 7, tFork, 10, 8, 1, 17, 6, 1, 5, 55, 14, 6},
    /* hair     */ {"135666431", "135676431", dLong, 10, 88, 5, dNone, 0, 0, 0, tPoint, 12, 1, 1, 15, 6, 0, 8, 45, 16, 6},
    /* tripod   */ {"135666543", "135666543", dSingle, 42, 56, 13, dSoft, 68, 78, 8, tFork, 20, 13, 2, 24, 26, 0, 9, 45, 12, 1},
    /* frog     */ {"7cgkljf95", "6bfikjd75", dLong, 40, 90, 13, dSoft, 72, 88, 9, tFan, 22, 13, 4, 50, 15, 1, 17, 66, 22, 1},
    /* fancy    */ {"38dhjhe95", "37cgjhd85", dSail, 34, 76, 19, dSoft, 74, 90, 12, tVeil, 46, 26, 1, 28, 14, 1, 14, 38, 44, 3},
};
static_assert(sizeof kForms / sizeof *kForms == fRay);

int Digit(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }
uint32_t Hash(int a, int b) { uint32_t h = static_cast<uint32_t>(a) * 374761393u + static_cast<uint32_t>(b) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }
inline fl Fr(fl v) { return v - std::floor(v); }
// the outline between its knots, bent softly
struct Curve {
    fl y[9], m[9]; int k = 0;
    explicit Curve(const char* s) {
        for (int i = 0; i < 9; ++i) y[i] = Digit(s[i]) * 0.015f;
        for (int i = 0; i < 9; ++i) { const int a = std::max(0, i - 1), b = std::min(8, i + 1); m[i] = (y[b] - y[a]) / (kKnot[b] - kKnot[a]); }
    }
    fl At(fl q) {      // asked from left to right
        if (q < kKnot[k]) k = 0;
        while (k < 7 && q > kKnot[k + 1]) ++k;
        const fl h = kKnot[k + 1] - kKnot[k], t = Sat((q - kKnot[k]) / h), t2 = t * t, t3 = t2 * t;
        return std::max(0.004f, (2 * t3 - 3 * t2 + 1) * y[k] + (t3 - 2 * t2 + t) * h * m[k] + (3 * t2 - 2 * t3) * y[k + 1] + (t3 - t2) * h * m[k + 1]);
    }
};
// one sine for a whole page of fish
fl Sine(fl a) { return std::sin(a); }

struct Brush {
    Pen& s; int x0, y0, x1, y1;      // what has been drawn
    explicit Brush(Pen& pen) : s(pen), x0(SW), y0(SH), x1(-1), y1(-1) {}
    void Dot(int x, int y, uint32_t c) {
        if (static_cast<unsigned>(x) >= SW || static_cast<unsigned>(y) >= SH) return;
        s.data[y * SW + x] = c | kInk; x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
    }
    bool Is(int x, int y) const { return static_cast<unsigned>(x) < SW && static_cast<unsigned>(y) < SH && s.data[y * SW + x]; }
    void Rect(int x, int y, int w, int h, uint32_t c) { for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) Dot(x + i, y + j, c); }
    void Line(fl ax, fl ay, fl bx, fl by, uint32_t c, int w = 1) {
        const int n = std::max(1, R(std::max(std::fabs(bx - ax), std::fabs(by - ay))));
        for (int i = 0; i <= n; ++i) { const fl t = static_cast<fl>(i) / n; const int x = R(Lerp(ax, bx, t)), y = R(Lerp(ay, by, t)); if (w == 1) Dot(x, y, c); else Rect(x - w / 2, y - w / 2, w, w, c); }
    }
    void Disc(fl x, fl y, fl r, uint32_t c) { for (int j = -static_cast<int>(r); j <= r; ++j) { const int q = static_cast<int>(std::sqrt(std::max(0.0f, r * r - j * j)) + 0.35f); for (int i = -q; i <= q; ++i) Dot(R(x) + i, R(y) + j, c); } }
};
#if TIDE_POCKET
Pen& Small() { static Pen s(SW, SH, nullptr); s.data = reinterpret_cast<uint32_t*>(pocket_room.small); return s; }
#else
Pen& Small() { static Pen s(SW, SH); return s; }
#endif

// how high a fin stands at t (0 in front, 1 behind), 0..1.4; i: the column, for the rays
fl FinAt(int kind, fl t, int i, bool fine) {
    const bool ray = fine && i % 3 == 0;
    switch (kind) {
        case dSpiny: return t < 0.55f ? (0.78f + (t < 0.12f ? t * 1.8f : 0.22f) - std::max(0.0f, t - 0.2f) * 1.15f) * (ray ? 1 : 0.76f) : 0.52f + 0.4f * Sine((t - 0.55f) / 0.45f * 2.6f + 0.3f);
        case dSingle: return t < 0.18f ? t / 0.18f : 1 - (t - 0.18f) * 0.75f;
        case dLong: return std::min(1.0f, std::min(t * 6 + 0.25f, (1 - t) * 7 + 0.15f)) * (0.85f + 0.15f * (ray ? 1 : 0));
        case dTwo: return t < 0.42f ? (t < 0.08f ? t / 0.08f : 1 - (t - 0.08f) * 2.1f) * (ray ? 1 : 0.85f) : t < 0.5f ? 0 : t < 0.6f ? (t - 0.5f) * 8 : 0.8f - (t - 0.6f) * 1.4f;
        case dFin: return t < 0.55f ? std::pow(t / 0.55f, 0.8f) : 1 - (t - 0.55f) * 1.9f;
        case dSail: return t < 0.1f ? t * 10 : t < 0.7f ? 1 - (t - 0.1f) * 0.75f + (ray ? 0.06f : 0) : 0.5f - (t - 0.7f) * 1.3f;
        case dRear: return t < 0.3f ? t / 0.3f : 1 - (t - 0.3f) * 0.7f;
        case dHigh: return t < 0.12f ? t / 0.12f : t < 0.4f ? 1 - (t - 0.12f) * 2.6f : 0.27f - (t - 0.4f) * 0.25f;
        case dSpikes: return t < 0.62f ? (0.9f - std::fabs(t - 0.25f)) * (i % 3 == 0 ? 1.1f : i % 3 == 1 ? 0.6f : 0.42f) : 0.4f + 0.42f * Sine((t - 0.62f) / 0.38f * 2.8f);
        case dThree: { const fl u = Fr(t * 3.02f); return t > 0.99f ? 0 : u > 0.86f ? 0 : (u < 0.2f ? u * 5 : 1 - (u - 0.2f) * 1.1f) * (t < 0.34f ? 1 : 0.78f); }
        case dCrest: return t < 0.06f ? 3.4f - t * 30 : 0.7f + (i % 2 ? 0.2f : 0);
        case dStream: return t < 0.14f ? t * 7 : std::max(0.12f, 0.95f - (t - 0.14f) * 2.4f);
        case dMane: return (i % 4 == 0 ? 1.35f : i % 4 == 1 ? 0.45f : 0.3f) * (0.6f + 0.55f * Sine(t * 3));
        case dSoft: return t < 0.25f ? t * 4 : 1 - (t - 0.25f) * 0.7f;
        default: return 0;
    }
}
// Does the pattern hit this place? q: along the body, v: 0 the back .. 1 the belly, i and y: pixels
bool Hit(int pat, int n, fl q, fl v, int i, int y, fl B, fl ex) {
    switch (pat) {
        case pBars: return q > ex + 0.05f && Fr((q - ex) * n + 0.12f * (v - 0.5f)) < 0.45f;
        case pThin: return q > ex + 0.05f && Fr((q - ex) * n) < 0.22f;
        case pStripes: return Fr(v * n + 0.25f) < 0.45f && q > 0.1f;
        case pSpots: case pFreckles: case pRings: {
            if (pat == pFreckles && v > 0.55f) return false;
            const fl c = std::max(2.6f, B / n); const int cy = static_cast<int>(std::floor(y / c)); const fl fx = i / c + (cy & 1) * 0.5f; const int cx = static_cast<int>(std::floor(fx)); const uint32_t h = Hash(cx + 40, cy + 60);
            if ((h & 7) == 0) return false;
            const fl dx = Fr(fx) - 0.35f - (h >> 4 & 3) * 0.1f, dy = Fr(y / c) - 0.35f - (h >> 7 & 3) * 0.1f, d = dx * dx + dy * dy, r = pat == pFreckles ? 0.075f : 0.1f;
            return pat == pRings ? d < 0.15f && d > 0.045f : d < r;
        }
        case pNet: { const int c = std::max(3, R(B / n)); return (i + y + 200) % c == 0 || (i - y + 200) % c == 0; }
        case pMask: return std::fabs(q - ex - (v - 0.5f) * 0.03f) < 0.036f;
        case pSaddle: return v < 0.42f - 0.1f * std::fabs(Fr(q * n) - 0.3f) * 2 && Fr(q * n) < 0.58f && q > 0.12f;
        case pTailSpot: { const fl a = (q - 0.93f) * 1.0f, b = (v - 0.42f) * 0.16f; return a * a + b * b < 0.0022f; }
        case pEyeSpot: { const fl a = q - 0.74f, b = (v - 0.24f) * 0.34f; return a * a + b * b < 0.0036f; }
        case pLine: return std::fabs(v - 0.42f + 0.1f * (1 - q)) < 0.055f && q > 0.2f;
        case pBand: return std::fabs(v - 0.47f) < 0.02f * n && q > ex - 0.02f;
        case pRear: return q > n * 0.01f + (v - 0.5f) * 0.06f;
        case pHead: return q < n * 0.01f + (0.5f - v) * 0.08f;
        case pMarble: return Sine(q * n + Sine(v * 7 + q * 9) * 1.9f) + Sine(v * 9 - q * n * 0.7f) > 0.55f;
        case pWaves: return v < 0.42f && q > 0.16f && Fr(q * n + 0.22f * Sine(v * 26)) < 0.42f;
        case pScales: return q > 0.2f && (y & 1) == 0 && (i + (y & 2)) % 4 == 0;
        case pOblique: return q > ex + 0.06f && Fr(q * n + v * 0.9f) < 0.42f;
        case pBelly: return v > n * 0.01f;
        default: return false;
    }
}

int Outline(const Brush& b, Pen& s, bool plate) {      // a clear pixel beside a drawn one becomes the darker neighbour
    const int x0 = std::max(1, b.x0 - 1), x1 = std::min(SW - 2, b.x1 + 1), y0 = std::max(1, b.y0 - 1), y1 = std::min(SH - 2, b.y1 + 1);
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        uint32_t* p = s.data + y * SW + x; if (*p) continue;
        uint32_t v = p[-1] & kInk && p[-1] >> 24 == 0xff ? p[-1] : p[1] >> 24 == 0xff ? p[1] : p[-SW] >> 24 == 0xff ? p[-SW] : p[SW] >> 24 == 0xff ? p[SW] : 0;
        if (v) *p = 0xFE000000u | (plate ? Tint(v & 0xffffff, 0x2a1f28, 0.74f) : Tint(v & 0xffffff, 0x14121a, 0.68f));      // FE: does not grow another line
    }
    return 0;
}

fl Dome(fl v) { return std::sqrt(std::max(0.0f, 1 - v * v)); }
struct Ink5 { uint32_t back, mid, body, soft, belly, fin, fin2, mark, markd, mark2, mark2d; };

// An eye by its size in whole pixels: the pupil looks to the front (left).
void Eye(Brush& b, int x, int y, fl r, uint32_t round, bool glow) {
    const uint32_t ink = kHue[kInkH]; const int s = std::max(1, R(r * 2 + 0.3f)); if (glow) round = kHue[kLamp];
    if (s == 1) { b.Dot(x, y, ink); return; }
    if (s == 2) { b.Rect(x, y - 1, 2, 2, round); b.Dot(x, y - 1, ink); b.Dot(x, y, ink); return; }
    if (s == 3) { b.Rect(x - 1, y - 1, 3, 3, round); b.Rect(x - 1, y - 1, 2, 2, ink); b.Dot(x - 1, y - 1, kHue[kWhiteH]); return; }
    if (s == 4) { b.Rect(x - 2, y - 1, 4, 2, round); b.Rect(x - 1, y - 2, 2, 4, round); b.Rect(x - 1, y - 1, 2, 2, ink); b.Dot(x - 1, y - 1, kHue[kWhiteH]); return; }
    b.Disc(x, y, r, round); b.Disc(x, y, std::max(1.0f, r - 1.2f), ink); b.Dot(x - 1, y - 1, kHue[kWhiteH]); if (r > 4) b.Dot(x - 2, y - 1, kHue[kWhiteH]);
}

// a body with fins; nose to the left at x = X, axis at y = Y; B: length of the body
void Body(Brush& b, const Look& k, int X, int Y, fl B, fl t, fl swim, int legend) {
    const Form& f = kForms[k.form]; const fl h = k.h * 0.01f; Curve up(f.up), low(f.low);
    static int8_t top[SW + 2], bot[SW + 2], mid[SW + 2]; const int n = std::min(SW - 2, std::max(4, R(B))); const bool fine = B > 26; const uint32_t more = k.more;
    const uint32_t cb = kHue[k.back], cm = kHue[k.body], cl = kHue[k.belly], cf = kHue[k.fin], ck = kHue[k.mark], ck2 = kHue[k.mark2], dusk = 0x221c2a;
    const Ink5 c{cb, Tint(cb, cm, 0.5f), cm, Tint(cm, cl, 0.5f), cl, cf, Tint(cf, dusk, 0.3f), ck, Tint(ck, dusk, 0.25f), ck2, Tint(ck2, dusk, 0.25f)};
    const fl ex = f.ex * 0.01f, amp = f.wave * 0.008f * B * swim, freq = f.wave > 5 ? 9.0f : 4.6f;
    for (int i = 0; i <= n; ++i) { const fl q = i / static_cast<fl>(n), w = Sine(t * 8 - q * freq) * amp * (0.12f + q * 0.88f); fl u = up.At(q) * h; if (more & mHump && q < 0.24f) u *= 1 + 0.75f * Sine(q / 0.24f * 3.1f); mid[i] = R(w); top[i] = R(w - u * B); bot[i] = R(w + low.At(q) * h * B); }
    // the tail, behind everything
    const int tail = k.tail ? k.tail : f.tail; const fl hs = std::max(0.75f, std::min(1.25f, h)); fl tl = f.tl * 0.01f * B, th = f.th * 0.01f * B * hs; if (k.tail == tFan || k.tail == tLyre) tl *= 1.25f;
    const int tn = std::max(1, R(tl)), root = (bot[n] - top[n]) / 2;
    for (int i = 0; i <= tn && tail != tNone; ++i) {
        const fl q = i / static_cast<fl>(tn); const int yc = mid[n] + R((Sine(t * 8 - freq - q * 0.9f) - Sine(t * 8 - freq)) * amp * 0.9f); fl out, in = 0, lowk = 1;
        switch (tail) {
            case tFork: out = root + (th - root) * q; in = std::max(0.0f, q - 0.35f) * 1.5f * th * 0.72f; break;
            case tMoon: out = root + (th - root) * std::pow(q, 0.75f); in = std::max(0.0f, q - 0.28f) * 1.4f * th * 0.95f; break;
            case tRound: out = root + (th - root) * Sine(std::min(1.0f, q * 1.5f + 0.1f) * 1.571f) * (q > 0.72f ? 1 - (q - 0.72f) * 1.6f : 1); break;
            case tSquare: out = root + (th - root) * q; break;
            case tPoint: out = root * (1 - q); break;
            case tShark: out = th * (0.14f + 0.86f * std::pow(q, 0.9f)); lowk = q < 0.5f ? 0.55f + q * 0.2f : 0; in = q < 0.24f ? 0 : (q - 0.24f) * 1.12f * th; break;
            case tFan: out = root + (th - root) * std::min(1.0f, q * 1.7f); break;
            case tLyre: out = root + (th - root) * std::min(1.0f, q * 1.4f); in = q > 0.45f ? (q - 0.4f) * 1.72f * th : 0; break;
            case tLobes: out = root + (q < 0.75f ? th * 0.35f * Sine(q * 4) : -root * 0.4f); break;
            case tVeil: out = root + (th - root) * std::min(1.0f, q * 1.25f); in = q > 0.5f ? (q - 0.5f) * 0.9f * th : 0; break;
            default: out = root * (1 - q) + 0.4f; break;
        }
        const int o = R(out), n0 = R(in), o2 = tail == tShark ? R(out * lowk) : o;
        for (int y = -o; y <= o2; ++y) { if (n0 > 0 && std::abs(y) < n0) continue; const bool ray = fine && (std::abs(y) + (i >> 2)) % 3 == 0; const bool tip = more & mTips && (q > 0.7f || std::abs(y) > o - 2); b.Dot(X + n + i, Y + yc + y, tip ? c.mark : ray ? c.fin2 : c.fin); }
        if (tail == tLobes && q > 0.3f) { const int m = R(th * 0.16f); for (int y = -m; y <= m; ++y) b.Dot(X + n + i + tn / 3, Y + yc + y, c.fin2); }
    }
    // the fins above and below
    const int dorsal = k.dorsal ? k.dorsal : f.dorsal; const fl fh = B * hs * (more & mHighFin ? 1.65f : more & mSmallFin ? 0.6f : 1);
    auto fin = [&](int kind, int d0, int d1, fl high, bool above) {
        if (kind == dNone || d1 <= d0) return;
        const int a = R(d0 * 0.01f * B), z = R(d1 * 0.01f * B), run = std::max(1, z - a); const fl lean = kind == dFin || kind == dStream ? 0.75f : kind == dHigh ? 0.35f : 0.22f;
        for (int i = a; i <= z; ++i) {
            const int g = R(FinAt(kind, (i - a) / static_cast<fl>(run), i, fine) * high); const int e = std::min(i, n);
            for (int j = 1; j <= g; ++j) { const int y = above ? top[e] - j : bot[e] + j, x = i + R(j * lean); const bool ray = fine && i % 3 == 0; b.Dot(X + x, Y + y, more & mTips && j >= g - 1 - (g > 6) ? c.mark : ray ? c.fin2 : c.fin); if (lean > 0.3f) b.Dot(X + x + 1, Y + y, c.fin2); }
        }
    };
    const int d0 = k.dorsal == dLong ? 22 : k.dorsal == dSail ? 24 : k.dorsal == dMane ? 18 : k.dorsal == dRear ? 68 : k.dorsal == dStream ? 30 : k.dorsal == dSingle && f.dorsal != dSingle ? 40 : f.d0, d1 = k.dorsal == dLong ? 90 : k.dorsal == dSail ? 80 : k.dorsal == dMane ? 84 : k.dorsal == dRear ? 86 : k.dorsal == dStream ? 80 : k.dorsal == dSingle && f.dorsal != dSingle ? 60 : f.d1;
    const fl dh = (k.dorsal == dSail ? 34 : k.dorsal == dMane ? 27 : k.dorsal == dStream ? 32 : k.dorsal && k.dorsal != f.dorsal ? std::max<int>(11, f.dh) : f.dh) * 0.01f;
    fin(dorsal, d0, d1, dh * fh, true); fin(f.anal, f.a0, f.a1, f.ah * 0.01f * fh, false);
    if (more & mTrail) for (int i = 0; i < R(B * 0.4f); ++i) { b.Dot(X + R(B * d0 * 0.01f + B * 0.08f) + i, Y + top[R(n * 0.4f)] - R(dh * fh * 0.9f) + R(i * 0.3f), c.fin); b.Dot(X + R(B * 0.62f) + i, Y + bot[R(n * 0.6f)] + R(dh * fh * 0.7f) - R(i * 0.2f), c.fin); }
    if (more & mAdipose) { const int i = R(0.8f * B); b.Rect(X + i, Y + top[i] - 2, 2 + (B > 50), 2, c.fin); b.Dot(X + i + 1, Y + top[i] - 3, c.fin); }
    if (more & mFinlets) for (int i = R(0.68f * B); i < n; i += 4) { b.Rect(X + i, Y + top[i] - 2, 2, 2, c.mark); b.Rect(X + i, Y + bot[i] + 1, 2, 2, c.mark); }
    if (f.pel) { const int i = R((k.form == fSalmon || k.form == fHerring || k.form == fPike || k.form == fArapaima || k.form == fShark || k.form == fSturgeon ? 0.55f : 0.36f) * B), g = R(0.09f * fh); for (int j = 0; j <= g; ++j) for (int u = j / 2; u <= j / 2 + std::max(0, (g - j) / 2); ++u) b.Dot(X + i + j / 2 + u, Y + bot[std::min(n, i)] + j, c.fin2); }
    // the body
    for (int i = 0; i <= n; ++i) {
        const fl q = i / static_cast<fl>(n); const int a = top[i], z = bot[i]; const fl inv = 1.0f / std::max(1, z - a);
        for (int y = a; y <= z; ++y) {
            const fl v = (y - a) * inv; const bool odd = (i + y) & 1; uint32_t v0 = v < 0.26f ? c.back : v < 0.4f ? (odd ? c.back : c.mid) : v < 0.48f ? c.mid : v < 0.66f ? c.body : v < 0.78f ? (odd ? c.body : c.soft) : c.belly;
            if (B < 14) v0 = v < 0.36f ? c.back : v < 0.74f ? c.body : c.belly;
            if (k.pat && Hit(k.pat, k.n, q, v, i, y - mid[i], B, ex)) v0 = v < 0.4f ? c.markd : c.mark;
            if (k.pat2 && Hit(k.pat2, k.n2, q, v, i, y - mid[i], B, ex)) v0 = v < 0.4f ? c.mark2d : c.mark2;
            b.Dot(X + i, Y + y, v0);
        }
        if (fine && a < z - 5 && q > 0.12f && q < 0.86f && (i & 3)) { const int y = a + 1 + (z - a) / 9; uint32_t& d = b.s.data[std::clamp(Y + y, 0, SH - 1) * SW + std::clamp(X + i, 0, SW - 1)]; if (d) d = Tint(d & 0xffffff, 0xffffff, 0.16f) | kInk; }      // the light on its back
    }
    // what the head carries
    const int exx = R(ex * B), eyy = R(Lerp(static_cast<fl>(mid[exx]), static_cast<fl>(top[exx]), f.ev * 0.01f)); const fl er = f.er * 0.001f * B * (more & mBigEye ? 1.6f : 1);
    if (fine) {      // the gill, and the mouth
        const int g = R((ex + 0.1f) * B); if (g < n && !(more & mGills) && k.form != fMola && k.form != fMoray && k.form != fGulper) { const int a = top[g], z = bot[g]; for (int y = a + (z - a) / 4; y < z - (z - a) / 5; ++y) { const fl v = (y - a) / static_cast<fl>(std::max(1, z - a)) - 0.5f; const int x = X + g - R(v * v * B * 0.12f); b.Dot(x, Y + y, Tint(c.body, dusk, 0.45f)); } }
        if (more & mGills) for (int j = 0; j < 5; ++j) { const int gx = R((ex + 0.1f) * B) + j * 2, a = mid[gx], z = bot[gx]; for (int y = a - (z - a) / 4; y < z - 2; ++y) b.Dot(X + gx, Y + y, Tint(c.body, dusk, 0.5f)); }
    }
    const uint32_t lip = Tint(c.body, dusk, 0.62f); const int my = mid[0] + (more & mGills ? R(0.022f * B) : 0);
    if (k.form == fAngler || k.form == fGulper || k.form == fFrog || (more & mTeeth && k.form != fShark && k.form != fPike)) {      // a mouth that goes up to the eye and further
        const int m = R(B * (k.form == fGulper ? 0.27f : k.form == fAngler ? 0.24f : k.form == fFrog ? 0.13f : 0.15f)), drop = R(B * (k.form == fGulper ? 0.09f : 0.05f));
        for (int i = 0; i <= m; ++i) { const int y = my + R(Sine(i / static_cast<fl>(m) * 1.8f) * drop); const int gap = B > 30 && k.form != fFrog ? 1 + (i < m * 2 / 3) + (B > 60) : 1; for (int j = 0; j < gap; ++j) b.Dot(X + i, Y + y + j, 0x1a1018); if (more & mTeeth && i % 3 == 1 && B > 20) { b.Dot(X + i, Y + y, kHue[kWhiteH]); if (B > 46) b.Dot(X + i, Y + y + 1, kHue[kWhiteH]); if (B > 40) b.Dot(X + i + 1, Y + y + gap, kHue[kWhiteH]); } }
    } else if (more & mBeak) { const int g = std::max(1, R(B * 0.05f)); b.Rect(X - 1, Y + my - g, g + 1, g * 2, kHue[kCream]); b.Rect(X - 1, Y + my, g + 1, 1, lip); }
    else { const int m = std::max(1, R(B * (more & mPout ? 0.075f : k.form == fGrouper || k.form == fBass || k.form == fCod ? 0.095f : 0.06f))); for (int i = 0; i <= m; ++i) b.Dot(X + i, Y + my + (more & mGills ? 2 : 0) + i / 3, lip); if (more & mPout) { b.Rect(X - 2, Y + my - 1, 2, 1, c.mark); b.Rect(X - 2, Y + my + 1, 2, 1, c.mark); } }
    if (more & mTeeth && k.form == fShark && B > 34) for (int i = 1; i < R(B * 0.07f); i += 2) b.Dot(X + i, Y + my + 3, kHue[kWhiteH]);
    if (more & mSword) { const int g = R(B * 0.36f); for (int i = 0; i < g; ++i) { b.Dot(X - i, Y + mid[0] - i / 9, c.back); if (i < g * 0.6f) b.Dot(X - i, Y + mid[0] - i / 9 + 1, c.mid); } }
    if (more & mSaw) { const int g = R(B * 0.3f); for (int i = 0; i < g; ++i) { b.Rect(X - i, Y + mid[0] - 1, 1, 3, c.mid); if (i % 3 == 0) { b.Dot(X - i, Y + mid[0] - 2, kHue[kCream]); b.Dot(X - i, Y + mid[0] + 2, kHue[kCream]); } } }
    if (more & (mSnout | mTube)) { const int g = R(B * (more & mTube ? 0.13f : 0.2f)); const int w = more & mTube ? 1 : 2; for (int i = 0; i < g; ++i) { const bool thin = i > g * 2 / 3; b.Rect(X - i, Y + mid[0] - 1 + thin, 1, thin ? 1 : w, c.back); if (!thin || w > 1) b.Dot(X - i, Y + mid[0] - 1 + w, c.body); } }
    if (more & mPaddle) { const int g = R(B * 0.17f); for (int i = 0; i < g; ++i) b.Rect(X - i, Y + mid[0] - 2 + (i > g - 2), 1, 4 - 2 * (i > g - 2), i & 1 ? c.mid : c.back); }
    if (k.form == fHammer) { const int g = R(B * 0.1f); b.Rect(X - 2, Y + mid[0] - g, 4 + (B > 60), 2 * g, c.back); b.Rect(X - 2, Y + mid[0], 4 + (B > 60), g, c.body); b.Dot(X, Y + mid[0] - g + 1, kHue[kInkH]); b.Dot(X, Y + mid[0] + g - 2, kHue[kInkH]); }
    else if (k.form != fGulper || B > 20) {
        Eye(b, X + exx, Y + eyy, er, k.body == kInkH || k.body == kSoot || k.back == kInkH ? kHue[kSandH] : kHue[kCream], more & mGlow && more & mBigEye);
        if (more & mTwoEyes) Eye(b, X + exx + R(B * 0.05f), Y + eyy - R(B * 0.085f), er, kHue[kCream], false);
    }
    if (more & mBarbels) { const int g = std::max(2, R(B * 0.07f)); for (int i = 0; i < g; ++i) { b.Dot(X + 2 + i / 3, Y + bot[2] + i, c.back); if (B > 40) b.Dot(X + 6 + i / 3, Y + bot[6] + i - 1, c.back); } }
    if (more & mWhiskers) { const int g = R(B * 0.26f); for (int i = 0; i < g; ++i) { const fl q = i / static_cast<fl>(g); b.Dot(X - R(i * 0.55f), Y + mid[0] - R(Sine(q * 2.6f + 0.2f) * B * 0.07f) + R(Sine(t * 2 + q * 3)), c.back); if (i < g * 2 / 3) b.Dot(X + 1 - i / 3, Y + bot[2] + i / 2 + 1, c.back); } }
    if (more & mHorns) for (int i = 0; i < R(B * 0.13f); ++i) { b.Dot(X + R(B * 0.1f) - i, Y + top[R(B * 0.1f)] - i / 2, c.mid); b.Dot(X + n - 2 + i, Y + bot[n * 7 / 10] + i / 4, c.mid); }
    if (more & mLure) {      // the rod on its forehead, and the light at its end
        const int g = R(B * 0.34f), lx = X + R(B * 0.2f), ly = Y + top[R(B * 0.2f)]; const fl sway = Sine(t * 1.7f) * 1.5f; int px = lx, py = ly;
        for (int i = 0; i <= g; ++i) { const fl q = i / static_cast<fl>(g); px = lx - R(q * B * 0.27f); py = ly - R(Sine(q * 2.3f) * B * 0.17f + (1 - q) * 0) + R(sway * q); b.Dot(px, py, c.fin); }
        if (legend != kTrench) { const uint32_t g2 = kHue[k.mark2 ? k.mark2 : static_cast<uint8_t>(kGlow)]; b.Disc(px, py + 1, B > 40 ? 2.2f : 1, g2); b.Dot(px, py + 1, kHue[kWhiteH]); }
    }
    if (more & mSpines) for (int i = R(B * 0.12f); i < n - 2; i += 4) { b.Dot(X + i + 1, Y + top[i] - 1, c.mid); b.Dot(X + i + 2, Y + top[i] - 2, c.mid); b.Dot(X + i + 1, Y + bot[i] + 1, c.soft); b.Dot(X + i + 2, Y + bot[i] + 2, c.soft); if (B > 34 && i % 8 < 4) for (int y = top[i] + 4; y < bot[i] - 3; y += 6) { b.Dot(X + i, Y + y, kHue[kCream]); b.Dot(X + i + 1, Y + y, kHue[kCream]); } }
    if (more & mScutes) for (int i = R(B * 0.2f); i < n; i += std::max(4, R(B * 0.075f))) { b.Rect(X + i, Y + top[i] - 1, 2, 2, c.mark); b.Dot(X + i, Y + top[i] - 2, c.mark); b.Rect(X + i, Y + mid[i] + 1, 2, 1, c.mark); if (B > 50) b.Rect(X + i, Y + bot[i] - 1, 2, 1, c.mark); }
    if (more & mGlow) for (int i = R(B * 0.16f), j = 0; i < n; i += 4, ++j) { const bool on = Fr(t * 0.6f - j * 0.11f) < 0.7f; b.Dot(X + i, Y + bot[i] - 1, kHue[on ? kLamp : kOchre]); if (B > 44 && bot[i] - top[i] > 9) b.Dot(X + i, Y + bot[i] - 4, kHue[on ? kGlow : kTeal]); }
    // the fin at its side
    const int px = R(f.pq * 0.01f * B), pl = R(f.pl * 0.01f * B); const int py = Y + mid[std::min(n, px)] + (bot[std::min(n, px)] - mid[std::min(n, px)]) / 3; const fl flap = Sine(t * 5) * 0.16f * std::min(1.0f, swim + 0.3f);
    if (f.pec == 1 && pl > 1) for (int i = 0; i < pl; ++i) { const int w = R((1 - i / static_cast<fl>(pl)) * pl * 0.22f + 0.4f); for (int j = -w; j <= w; ++j) b.Dot(X + px + i, py + R(i * (0.42f + flap)) + j, j == -w ? c.fin : c.fin2); }
    else if (f.pec == 2) for (int i = 0; i < pl; ++i) { const int w = i < pl / 3 ? 1 : 0; for (int j = 0; j <= w; ++j) b.Dot(X + px + i, py + R(i * (0.24f + flap * 0.5f)) + j, c.fin2); }
    else if (f.pec == 3) for (int i = 0; i < pl; ++i) { const fl q = i / static_cast<fl>(pl); const int w = R((1 - q) * pl * 0.3f), y = bot[std::min(n, px)] - R(B * 0.02f) + R(i * (k.form == fFlying ? -0.42f : 0.8f) + flap * i); for (int j = 0; j <= w; ++j) b.Dot(X + px + R(i * 0.75f) + j, Y + y, more & mTips && q > 0.7f ? c.mark : j ? c.fin2 : c.fin); }
    else if (f.pec == 4) for (int i = 0; i < pl; ++i) { const fl q = i / static_cast<fl>(pl); const int w = R(Sine(std::min(1.0f, q + 0.25f) * 1.6f) * pl * 0.42f); for (int j = -w; j <= w; ++j) { const bool ray = fine && (j + 40) % 3 == 0; b.Dot(X + px + i, py + R(i * (0.36f + flap)) + j, more & mTips && q > 0.72f ? c.mark : ray ? c.fin2 : c.fin); } }
    if (k.form == fTripod) for (int s = 0; s < 2; ++s) for (int i = 0; i < R(B * 0.34f); ++i) b.Dot(X + R(B * (s ? 0.98f : 0.36f)) + (s ? i / 4 : -i / 4), Y + i + 1, c.fin);
    if (k.form == fMola) for (int y = top[n] + 1; y < bot[n]; ++y) { const int w = 1 + R(2.0f * B / 60) + ((y + 80) % 6 < 3); for (int j = 0; j < w; ++j) b.Dot(X + n + j, Y + y, c.fin); }
    if (more & mGills && k.form == fShark && k.pat == pRings) b.Dot(X + 1, Y + my, c.mark);
    // what the old ones have on them
    switch (legend) {
        case kPier: for (int i = 0; i < 5; ++i) { const int hx = X + 1 + i * 3, hy = Y + my + 4 + (i & 1) * 2; b.Dot(hx, hy, kHue[kFog]); b.Dot(hx, hy + 1, kHue[kSilver]); b.Dot(hx, hy + 2, kHue[kSilver]); b.Dot(hx + 1, hy + 3, kHue[kSilver]); b.Dot(hx + 2, hy + 2, kHue[kFog]); } break;
        case kReed: { const int cx = X + R(B * 0.5f), cy = Y + mid[R(B * 0.5f)]; const int w = R(B * 0.17f), g = R(B * 0.11f); b.Rect(cx - w, cy - g, 2 * w, 2 * g, kHue[kPearl]); for (int i = 0; i < w; ++i) { b.Dot(cx - w + i, cy - g + i * g / w, kHue[kFog]); b.Dot(cx + w - 1 - i, cy - g + i * g / w, kHue[kFog]); } b.Rect(cx + w - 5, cy - g + 1, 3, 4, kHue[kBerry]); break; }
        case kFerry: { const int cx = X + R(B * 0.17f), cy = Y + top[R(B * 0.17f)]; b.Rect(cx - 6, cy - 1, 15, 2, kHue[kInkH]); b.Rect(cx - 3, cy - 6, 11, 5, kHue[kNavy]); b.Rect(cx - 3, cy - 2, 11, 1, kHue[kHoney]); break; }
        case kRain: for (int i = R(B * 0.26f), j = 0; i < R(B * 0.84f); i += 6, ++j) { const int y = Y + mid[i] - 2; const bool on = Fr(Sine(static_cast<fl>(j) * 9) * 7 + t * 0.05f) < 0.8f; b.Rect(X + i, y, 4, 3, kHue[on ? kLamp : kPine]); b.Dot(X + i + (j % 3), y + 2, kHue[on ? kUmber : kPine]); } break;
        case kTrench: { const int lx = X - R(B * 0.09f), ly = Y - R(B * 0.44f); b.Rect(lx - 3, ly, 7, 1, kHue[kInkH]); b.Rect(lx - 2, ly + 1, 5, 5, kHue[kLamp]); b.Rect(lx - 1, ly + 2, 3, 2, kHue[kWhiteH]); b.Rect(lx - 2, ly + 6, 5, 1, kHue[kInkH]); b.Rect(lx, ly - 2, 1, 2, kHue[kInkH]); break; }
        case kKelp: { const int cx = X + R(B * 0.33f), cy = Y + bot[R(B * 0.33f)] - 3; b.Dot(cx, cy, kHue[kHoney]); b.Rect(cx - 1, cy + 1, 3, 1, kHue[kHoney]); b.Dot(cx - 1, cy + 2, kHue[kHoney]); b.Dot(cx + 1, cy + 2, kHue[kHoney]); b.Rect(cx - 1, cy + 3, 3, 1, kHue[kHoney]); for (int i = 0; i < 2; ++i) { b.Rect(cx - 1 + i * 2, cy + 4, 1, 5 - i, kHue[i ? kStraw : kHoney]); b.Dot(cx + i * 3 - 1, cy + 7 - i, kHue[kHoney]); } break; }
        case kFarLight: for (int i = R(B * 0.1f), j = 0; i < n; i += 5, ++j) { const fl g = 0.5f + 0.5f * Sine(t * 3 - j * 0.55f); b.Dot(X + i, Y + mid[i], Tint(kHue[kHoney], kHue[kWhiteH], g)); b.Dot(X + i + 1, Y + mid[i], Tint(kHue[kOchre], kHue[kLamp], g)); } break;
        default: break;
    }
}

// ---- those that are no fish by build ----
void Ray(Brush& b, const Look& k, int X, int Y, fl n, fl t) {      // from above and a little from the side: a kite, and a whip
    const bool manta = k.form == fManta; const fl L = n * (manta ? 0.62f : 0.5f), W = L * (manta ? 0.72f : 0.52f) * k.h * 0.01f, beat = Sine(t * 3) * 0.16f; const uint32_t back = kHue[k.back], body = kHue[k.body], edge = kHue[k.fin], mark = kHue[k.mark];
    for (int i = 0; i <= R(L); ++i) {
        const fl q = i / L; const fl w = manta ? (q < 0.42f ? 0.2f + 0.8f * std::pow(q / 0.42f, 1.5f) : std::max(0.1f, 1 - std::pow((q - 0.42f) / 0.5f, 0.6f))) : k.tail == tPoint ? (q < 0.45f ? 0.12f + q * 1.95f : 1 - std::pow((q - 0.45f) / 0.56f, 1.3f)) : std::sqrt(std::max(0.0f, 1 - (q * 2 - 1) * (q * 2 - 1) * 0.98f));
        const int u = R(W * w * (1 - beat * (manta ? 1.6f : 0.6f))), d = R(W * w * (0.55f + beat));
        for (int y = -u; y <= d; ++y) {
            const fl v = y < 0 ? -y / (W + 0.01f) : y / (W * 0.6f + 0.01f); uint32_t c = v > 0.8f || y == -u ? edge : v < 0.24f ? Tint(back, body, 0.3f) : (i + y) & 1 && v > 0.5f ? body : back;
            if (k.pat && Hit(k.pat, k.n, q, (y + W) / (2 * W), i, y, L, 0.1f)) c = mark;
            b.Dot(X + i, Y + y, c);
        }
    }
    const int tl = R(n - L); for (int i = 0; i < tl; ++i) { const fl q = i / static_cast<fl>(tl); const int y = R(Sine(t * 2.4f - q * 3) * q * 3); b.Rect(X + R(L) + i, Y + y, 1, q < 0.4f ? 2 : 1, i % 5 == 4 && k.mark2 ? kHue[k.mark2] : back); if (i == tl / 3) { b.Dot(X + R(L) + i, Y + y - 1, edge); b.Dot(X + R(L) + i + 1, Y + y - 2, edge); } }
    const int e = R(L * 0.2f), s = R(std::max(1.0f, W * 0.13f)); for (int y : {-s - 1, s}) { b.Rect(X + e, Y + y, n > 60 ? 3 : 2, n > 60 ? 2 : 1, kHue[kInkH]); b.Dot(X + e, Y + y - 1, kHue[kCream]); }
    if (manta) for (int y : {-R(W * 0.2f), R(W * 0.12f)}) b.Rect(X - R(L * 0.12f), Y + y, R(L * 0.14f), 2, edge);
}
// h: how round the belly; pat: what is on it; fin dCrest: a crown, dSpikes: thorns; tail tFan: leaves all over, tVeil: large fins behind (the ghost pipefish); mTips: knobs like those of the coral.
void Horse(Brush& b, const Look& k, int X, int Y, fl n, fl t) {      // upright: n is its height
    const bool weed = k.tail == tFan, ghost = k.tail == tVeil; const fl H = n, fat = k.h * 0.01f; const uint32_t c = kHue[k.body], d = kHue[k.back], l = kHue[k.belly], m = kHue[k.mark], f = kHue[k.fin]; const int top = Y - R(H * 0.48f), step = k.dorsal == dSpikes ? 3 : 5;
    for (int i = 0; i <= R(H * 0.94f); ++i) {
        const fl q = i / (H * 0.94f), sway = Sine(t * 1.5f + q * 3) * 0.6f; fl cx, w;
        if (ghost) cx = H * 0.02f, w = H * (q < 0.24f ? 0.05f : q < 0.62f ? 0.035f + 0.045f * fat * Sine((q - 0.24f) * 8) : 0.028f); else if (q < 0.2f) cx = -H * 0.02f, w = H * 0.07f; else if (q < 0.7f) { const fl s = (q - 0.2f) * 2; cx = H * (-0.02f - 0.09f * fat * Sine(s * 3.1f)), w = H * (0.045f + 0.08f * fat * Sine(s * 2.9f + 0.1f)); } else { const fl s = (q - 0.7f) / 0.3f; cx = H * 0.1f * Sine(s * 3.6f) + H * 0.01f, w = H * 0.04f * (1 - s * 0.75f); }
        const int a = R(cx - w + sway), z = R(cx + w + sway); for (int x = a; x <= z; ++x) { uint32_t u = x == a && q > 0.2f ? l : x == z ? d : i % 4 == 3 ? Tint(c, d, 0.5f) : c; if (k.pat && Hit(k.pat, k.n, q, (x - a) / (z - a + 0.01f), i, x + 40, H, 0)) u = m; b.Dot(X + x, top + i, u); }
        if (i % 4 == 1) b.Dot(X + z + 1, top + i, d); if (k.dorsal == dSpikes && i % step == 1) { b.Dot(X + z + 2, top + i - 1, f); b.Dot(X + a - 1, top + i, f); b.Dot(X + z + 1, top + i, f); } if (k.more & mTips && i % 5 == 2 && q > 0.12f && q < 0.8f) b.Rect(X + z, top + i, 2, 2, f), b.Rect(X + a - 1, top + i, 2, 2, f);
        if (weed && i % (k.dorsal == dSpikes ? 5 : 8) == 3) for (int j = 0; j < R(H * (k.dorsal == dSpikes ? 0.21f : 0.13f)); ++j) { const int o = R(Sine(t * 2 + i) * 1), g = 1 + (j > 2) + (k.dorsal == dSpikes && j > 5); b.Rect(X + z + j, top + i - j / 2 + o, 1, g, j > 5 ? m : f); if (i > H * 0.3f) b.Rect(X + a - j, top + i + j / 2 - o, 1, k.dorsal == dSpikes ? g : 1, j > 5 ? m : f); }
        if (ghost && (std::fabs(q - 0.55f) < 0.12f || q > 0.84f)) { const int e = R(H * (q > 0.84f ? (q - 0.84f) * 0.9f + 0.04f : 0.17f * (1 - std::fabs(q - 0.55f) * 6))); for (int j = 1; j < e; ++j) { b.Dot(X + z + j, top + i + j / 3, (i + j) % 4 ? f : m); if (q > 0.84f) b.Dot(X + a - j, top + i + j / 3, (i + j) % 4 ? f : m); } } if (ghost && i % 6 == 0) b.Dot(X + z + 1, top + i, f), b.Dot(X + z + 2, top + i - 1, m), b.Dot(X + a - 1, top + i, f);
    }
    const int sn = R(H * (k.more & mTips ? 0.08f : ghost ? 0.2f : 0.17f)); b.Rect(X - R(H * 0.09f) - sn, top + R(H * 0.1f), sn + 1, H > 30 ? 2 : 1, c); b.Rect(X - R(H * 0.09f) - sn, top + R(H * 0.1f) - 1, 1, H > 30 ? 4 : 2, d);
    if (k.dorsal == dCrest) { for (int j = 0; j < 5; ++j) b.Rect(X - 2 + j, top - 2 - (j == 2 ? 2 : j & 1), 1, 3 + (j == 2), j & 1 ? d : f); } else for (int j = 0; j < 3; ++j) b.Rect(X - 1 + j * 2, top - 1 - (j == 1), 1, 2, d);
    Eye(b, X - R(H * 0.035f), top + R(H * 0.075f), H * 0.032f, kHue[kCream], false);
    if (!ghost) for (int j = 0; j < R(H * 0.13f); ++j) b.Rect(X + R(H * 0.06f), top + R(H * 0.38f) + j, 2 + R(1 + Sine(t * 12 + j)), 1, f);
}
void Squid(Brush& b, const Look& k, int X, int Y, fl n, fl t) {      // arms in front (left), the mantle behind
    const bool wide = k.form == fCuttle; const fl arms = n * (wide ? 0.26f : 0.36f), L = n - arms, W = L * (wide ? 0.27f : 0.17f) * k.h * 0.01f; const uint32_t c = kHue[k.body], d = kHue[k.back], l = kHue[k.belly], m = kHue[k.mark], f = kHue[k.fin]; const int H = X + R(arms);
    for (int a = 0; a < 6; ++a) for (int i = 0; i < R(arms * (a == 2 || a == 3 ? 1.0f : 0.72f)); ++i) { const fl q = i / arms; const int y = R((a - 2.5f) * W * 0.3f * (1 + q * 0.3f) + Sine(t * 3 + a * 1.3f - q * 4) * q * W * 0.4f); b.Dot(H - i, Y + y, a & 1 ? d : c); if (n > 40 && (a == 2 || a == 3) && q > 0.8f) b.Dot(H - i, Y + y + 1, c); }
    for (int i = 0; i <= R(L); ++i) {
        const fl q = i / L; const fl w = q < 0.2f ? W * (0.72f + 0.1f * Sine(q * 15)) : W * (wide ? std::sqrt(std::max(0.0f, 1 - std::pow((q - 0.45f) / 0.56f, 4.0f))) : std::pow(std::max(0.0f, 1 - (q - 0.2f) / 0.8f), 0.55f) * 1.05f); const int g = R(w);
        const fl fin = wide ? (q > 0.24f ? W * 0.22f * (1 + 0.5f * Sine(q * 22 - t * 6)) : 0) : q > 0.62f ? W * 1.25f * Sine((q - 0.62f) / 0.38f * 3.1f) : 0; const int e = R(fin);
        for (int j = 1; j <= e; ++j) { b.Dot(H + i, Y - g - j, f); b.Dot(H + i, Y + g + j, f); }
        for (int y = -g; y <= g; ++y) { const fl v = (y + g) / (2.0f * g + 0.01f); uint32_t u = v < 0.35f ? d : v < 0.75f ? c : l; if (k.pat && Hit(k.pat, k.n, q, v, i, y, L, 0.1f)) u = m; b.Dot(H + i, Y + y, u); }
    }
    Eye(b, H + R(L * 0.09f), Y - R(W * 0.1f), std::max(0.9f, W * 0.3f), kHue[kCream], false);
}
void Octo(Brush& b, const Look& k, int X, int Y, fl n, fl t) {
    const bool ears = k.tail == tFan; const fl r = n * (ears ? 0.27f : 0.2f); const int cx = X + R(n * 0.5f), cy = Y - R(n * (ears ? 0.1f : 0.16f)); const uint32_t c = kHue[k.body], d = kHue[k.back], l = kHue[k.belly], m = kHue[k.mark];
    for (int a = 0; a < 8; ++a) { const fl s = (a - 3.5f) / 3.5f, len = n * (ears ? 0.2f : 0.36f); fl x = cx + s * r * 0.8f, y = cy + r * 0.75f; for (int i = 0; i < R(len); ++i) { const fl q = i / len; b.Rect(R(x), R(y), q < 0.55f && n > 24 ? 2 : 1, q < 0.55f && n > 24 ? 2 : 1, a & 1 ? d : i % 3 == 1 ? l : c); x += s * 0.95f + Sine(t * 2 + a + q * 5) * 0.55f * q; y += std::max(0.12f, 0.9f - std::fabs(s) * 0.8f * q * 1.4f); } }
    for (int j = -R(r * 1.15f); j <= R(r * 0.9f); ++j) { const fl v = j / (r * 1.15f); const int w = R(r * std::sqrt(std::max(0.0f, 1 - v * v * (v < 0 ? 1 : 0.6f)))); for (int i = -w; i <= w; ++i) { uint32_t u = i + j * 0.6f < -r * 0.55f ? Tint(c, 0xffffff, 0.2f) : i > w * 0.6f ? d : c; if (k.pat && Hit(k.pat, k.n, (i + r) / (2 * r), 0.3f, i + 50, j + 50, 2 * r, 0)) u = m; b.Dot(cx + i, cy + j, u); } }
    if (ears) for (int s : {-1, 1}) for (int j = 0; j < R(r * 0.55f); ++j) b.Rect(cx + s * R(r * 0.95f) + (s < 0 ? -R(r * 0.5f) : 0), cy - R(r * 0.5f) + j + R(Sine(t * 4) * r * 0.15f), R(r * 0.5f), 1, j & 1 ? c : d);
    for (int s : {-1, 1}) { const int e = R(r * 0.42f); Eye(b, cx + s * e, cy + R(r * 0.3f), std::max(0.9f, r * 0.22f), kHue[kCream], false); }
}
void Nautilus(Brush& b, const Look& k, int X, int Y, fl n, fl t) {
    const fl r = n * 0.36f; const int cx = X + R(n * 0.6f), cy = Y - R(n * 0.03f);
    for (int a = 0; a < 7; ++a) for (int i = 0; i < R(n * 0.27f); ++i) b.Dot(cx - R(r * 0.72f) - i, cy + R((a - 2) * r * 0.17f + Sine(t * 3 + a - i * 0.3f) * i * 0.12f), kHue[a & 1 ? k.fin : k.belly]);
    for (int j = -R(r); j <= R(r); ++j) { const int w = R(std::sqrt(std::max(0.0f, r * r - j * j))); for (int i = -w; i <= w; ++i) { const fl an = std::atan2(static_cast<fl>(j), static_cast<fl>(i)), d = std::sqrt(static_cast<fl>(i * i + j * j)) / r; uint32_t c = kHue[k.body]; if (k.tail == tFan) { if (Fr(an * 2.6f - d * 0.8f) < 0.3f && d > 0.2f) c = kHue[k.back]; if (d > 0.92f && (i + j) & 1) c = kHue[k.mark]; } else if (an < 1.0f && an > -3.1f && Fr(an * (k.h > 104 ? 1.5f : 2.1f) + d * 1.3f) < 0.46f && d > 0.25f) c = kHue[k.mark]; if (d < 0.2f) c = kHue[k.back]; if (i < -r * 0.45f && j > -r * 0.2f) c = kHue[k.belly]; b.Dot(cx + i, cy + j, c); } }
    Eye(b, cx - R(r * 0.72f), cy + R(r * 0.2f), std::max(0.9f, r * 0.17f), kHue[kWhiteH], false);
}
void Crab(Brush& b, const Look& k, int X, int Y, fl n, fl t) {
    const bool isopod = k.form == fIsopod; const uint32_t c = kHue[k.body], d = kHue[k.back], l = kHue[k.belly], m = kHue[k.mark];
    if (isopod) {
        const fl L = n * 0.86f, H = n * 0.26f; for (int i = 0; i <= R(L); ++i) { const fl q = i / L; const int u = R(H * std::sqrt(std::max(0.0f, 1 - (q * 1.8f - 0.9f) * (q * 1.8f - 0.9f)))); const int sg = std::max(3, R(L / 9)); for (int y = -u; y <= R(H * 0.35f); ++y) b.Dot(X + R(n * 0.1f) + i, Y + y, i % sg == 0 ? d : y < -u * 0.6f ? l : y > 0 ? d : c); if (i % sg == sg / 2 && q > 0.12f && q < 0.85f) for (int j = 0; j < R(H * 0.6f); ++j) b.Dot(X + R(n * 0.1f) + i - j / 2 + R(Sine(t * 5 + i)), Y + R(H * 0.35f) + j, d); }
        for (int i = 0; i < R(n * 0.16f); ++i) { b.Dot(X + R(n * 0.1f) - i, Y - i / 2, d); b.Dot(X + R(n * 0.1f) - i, Y + i / 3 + 1, d); }
        b.Rect(X + R(n * 0.17f), Y - 2, n > 40 ? 3 : 2, 2, kHue[kInkH]); return;
    }
    const int cx = X + R(n * 0.5f); const fl w = n * 0.25f, h = n * 0.16f;
    for (int s : {-1, 1}) {
        for (int g = 0; g < 4; ++g) { const fl a = 0.1f + g * 0.33f, len = n * (0.27f - g * 0.02f) * (k.h * 0.01f), step = Sine(t * 6 + g * 1.7f + s) * 0.8f; const fl kx = cx + s * (w * 0.8f + len * 0.5f), ky = Y - n * 0.09f + g * n * 0.055f; b.Line(cx + s * w * 0.8f, Y + (g - 1) * h * 0.3f, kx, ky + step - n * 0.02f, d, n > 46 ? 2 : 1); b.Line(kx, ky + step - n * 0.02f, cx + s * (w * 0.8f + len), ky + n * (0.1f + a * 0.06f), c, 1); }
        const fl ax = cx + s * w * 1.25f, ay = Y - n * 0.17f + Sine(t * 2 + s) * 0.8f; b.Line(cx + s * w * 0.8f, Y - h * 0.4f, ax, ay, c, n > 30 ? 2 : 1); const int cl = std::max(2, R(n * 0.075f)); b.Disc(ax - s * cl * 0.3f, ay - cl, cl, c); b.Rect(R(ax - s * cl * 0.3f) - (s > 0 ? cl : 0), R(ay) - 2 * cl, cl, cl, 0); for (int j = 0; j < cl; ++j) for (int i = 0; i < cl; ++i) { const int xx = R(ax - s * cl * 0.3f) - (s > 0 ? cl : 1 - 1) + i, yy = R(ay) - 2 * cl + j; if (static_cast<unsigned>(xx) < SW && static_cast<unsigned>(yy) < SH) b.s.data[yy * SW + xx] = 0; }
    }
    for (int j = -R(h); j <= R(h); ++j) { const fl v = j / h; const int g = R(w * std::pow(std::max(0.0f, 1 - v * v), v < 0 ? 0.35f : 0.6f)); for (int i = -g; i <= g; ++i) { uint32_t u = v < -0.45f ? Tint(c, 0xffffff, 0.16f) : v > 0.45f ? l : c; if (k.pat && Hit(k.pat, k.n, (i + w) / (2 * w), 0.3f, i + 50, j + 50, 2 * w, 0)) u = m; b.Dot(cx + i, Y + j, u); } }
    for (int s : {-1, 1}) { b.Rect(cx + s * R(w * 0.32f), Y - R(h) - 2, 1, 2, d); b.Rect(cx + s * R(w * 0.32f) - (n > 40), Y - R(h) - 3 - (n > 40), n > 40 ? 2 : 1, n > 40 ? 2 : 1, kHue[kInkH]); }
    b.Rect(cx - R(w * 0.2f), Y + R(h * 0.2f), R(w * 0.4f) + 1, 1, d);
}
void Lobster(Brush& b, const Look& k, int X, int Y, fl n, fl t) {
    const uint32_t c = kHue[k.body], d = kHue[k.back], l = kHue[k.belly], m = kHue[k.mark]; const int H = X + R(n * 0.34f); const fl h = n * 0.085f * k.h * 0.01f, claw = k.more & mSmallFin ? 0.55f : k.more & mHorns ? 1.35f : 1;
    for (int s = 0; s < 2; ++s) { b.Line(H + 2, Y - h * 0.3f, X + n * 0.02f, Y - n * (0.2f + 0.12f * s) + Sine(t * 2 + s) * 2, m); }
    for (int g = 0; g < 4; ++g) b.Line(H + n * (0.08f + g * 0.055f), Y + h * 0.6f, H + n * (0.02f + g * 0.06f) + Sine(t * 6 + g) * 1, Y + n * 0.17f, d);
    for (int i = 0; i <= R(n * 0.66f); ++i) { const fl q = i / (n * 0.66f); const fl w = q < 0.4f ? h * (0.7f + q) : h * (1.12f - (q - 0.4f) * 0.7f); const int drop = q > 0.55f ? R((q - 0.55f) * (q - 0.55f) * n * 0.55f) : 0; if (q > 0.88f) { for (int y = -R(h * 0.4f); y <= R(h * 1.7f); ++y) b.Dot(H + i, Y + drop + y, (y + i) % 3 ? d : c); continue; } for (int y = -R(w); y <= R(w); ++y) b.Dot(H + i, Y + drop + y, q > 0.42f && i % std::max(3, R(n * 0.05f)) == 0 ? d : k.pat && Hit(k.pat, k.n, q, (y + w) / (2 * w + 0.01f), i, y, n * 0.66f, 0.04f) ? m : y < -w * 0.35f ? Tint(c, 0xffffff, 0.12f) : y > w * 0.5f ? l : c); }
    for (int s = 0; s < 2; ++s) { const fl ax = X + n * (0.16f + s * 0.05f), ay = Y + (s ? h * 1.1f : -h * 0.6f) + Sine(t * 2.3f + s * 2); b.Line(H, Y, ax + n * 0.05f, ay, d, 2); for (int i = 0; i < R(n * 0.17f * (claw > 1 ? 1.15f : 1)); ++i) { const int w = R(Sine(i / (n * 0.17f) * (claw > 1 ? 2.3f : 2.7f) + 0.3f) * n * 0.042f * claw); for (int y = -w; y <= w; ++y) if (!(i > n * 0.08f && y == 0)) b.Dot(R(ax) + R(n * 0.05f) - i, R(ay) + y, s ? c : Tint(c, d, 0.35f)); } }
    b.Rect(H + 1, Y - R(h) - 1, 2, 2, kHue[kInkH]);
}
// tail: what hangs below: tFan thick frilled arms, tWhip a few long threads, tSquare four bundles under a square bell, tNone a short fringe, tLobes both, tVeil a beard. fin dCrest: a yolk on top. h: how wide.
void Jelly(Brush& b, const Look& k, int X, int Y, fl n, fl t) {      // n: from the bell to the last thread
    const fl pulse = Sine(t * 2.6f), r = n * 0.26f * k.h * 0.01f * (1 + pulse * 0.08f), h = n * (k.tail == tSquare ? 0.32f : 0.24f) * (1 - pulse * 0.08f); const int cx = X + R(n * 0.5f), cy = Y - R(n * 0.22f); const uint32_t c = kHue[k.body], d = kHue[k.back], l = kHue[k.belly], m = kHue[k.mark];
    auto thread = [&](fl x, fl len, uint32_t a, uint32_t z, int w, fl swing) { for (int i = 0; i < R(len); ++i) { const int q = cx + R(x + Sine(t * 1.8f + x * 0.4f - i * 0.16f) * i * swing); if (w > 1) b.Rect(q - w / 2 + (i % 4 == 0 ? -1 : 0), cy + i, w + (i % 4 == 0 ? 2 : i % 4 == 2 ? 1 : 0), 1, i % 3 ? a : z); else if (i % 7 != 6) b.Dot(q, cy + i, i % 5 ? a : z); } };
    switch (k.tail) {
        case tFan: for (int a = 0; a < 5; ++a) thread((a - 2) * r * 0.36f, n * (0.4f + 0.1f * (a & 1)), a & 1 ? l : k.fin ? kHue[k.fin] : c, m, std::max(2, R(n * 0.05f)), 0.03f); break;
        case tWhip: for (int a = 0; a < 4; ++a) thread((a - 1.5f) * r * 0.6f, n * (0.66f - 0.05f * (a & 1)), m, l, 1, 0.1f); for (int a = 0; a < 3; ++a) thread((a - 1) * r * 0.24f, n * 0.34f, l, c, 2, 0.05f); break;
        case tSquare: for (int s : {-1, 1}) for (int a = 0; a < 4; ++a) thread(s * (r * 0.92f - a * 1.6f), n * (0.42f + 0.07f * a), a & 1 ? m : l, d, 1, 0.05f); break;
        case tNone: for (int i = -R(r); i <= R(r); i += 2) b.Rect(cx + i, cy, 1, 2 + (i & 2) + R(n * 0.06f), l); for (int a = 0; a < 4; ++a) thread((a - 1.5f) * r * 0.24f, n * 0.24f, m, c, 2, 0.04f); break;
        case tVeil: for (int a = 0; a < 16; ++a) thread((a - 7.5f) * r * 0.12f, n * (0.44f + 0.2f * Sine(a * 1.7f)), a % 3 == 0 ? m : a % 3 == 1 ? d : c, l, 1, 0.05f); break;
        case tLobes: for (int a = 0; a < 7; ++a) thread((a - 3) * r * 0.3f, n * 0.2f, a & 1 ? m : l, d, 2, 0.02f); for (int s : {-1, 1}) thread(s * r * 0.7f, n * 0.5f, m, l, 1, 0.08f); break;
        default: for (int a = 0; a < 9; ++a) thread((a - 4) / 4.0f * r * 0.85f, n * (0.42f + 0.18f * Sine(a * 2.3f)), a % 3 == 1 ? m : a & 1 ? l : d, c, 1, 0.07f); break;
    }
    for (int j = -R(h); j <= 1; ++j) { const fl v = -j / h; const int w = R(r * (k.tail == tSquare ? (v > 0.8f ? 0.75f : 0.95f) : std::sqrt(std::max(0.0f, 1 - v * v)))); for (int i = -w; i <= w; ++i) { uint32_t u = j == 1 && (i & 1) ? d : i < -w * 0.4f && v > 0.2f ? l : i > w * 0.65f ? d : c; const fl q = w ? (i / static_cast<fl>(w) + 1) * 0.5f : 0.5f;
        if (k.pat == pStripes) { if (Fr(q * k.n + 0.5f) < 0.3f && v < 0.86f) u = m; } else if (k.pat == pRings) { const fl e = std::fabs(q - 0.5f); if (v > 0.35f && v < 0.8f && Fr(e * k.n) < 0.45f && e < 0.36f) u = m; } else if (k.pat == pBand) { if (v < 0.24f) u = m; } else if (k.pat && Hit(k.pat, k.n, q, v * 0.5f, i + 50, j + 50, 2 * r, 0)) u = m; b.Dot(cx + i, cy + j, u); } }
    if (k.dorsal == dCrest) for (int j = -R(h * 0.35f); j <= 0; ++j) { const int w = R(r * 0.52f * Dome(j / (h * 0.36f))); for (int i = -w; i <= w; ++i) b.Dot(cx + i, cy - R(h * 0.72f) + j, i < 0 && j < -h * 0.12f ? kHue[k.fin] : m); }
}
#include "beasts.inc"
}  // namespace

int PixelsFor(fl cm, int most) { return std::clamp(R(5.2f * std::pow(cm, 0.52f) - 2), 9, most); }
int FishHeight(int s, int n) { return std::max(1, R(n * kFish[s].high * 0.01f)); }
int DrawLook(Pen& p, const Look& k, fl x, fl y, int n, const Dress& d, int legend) {
    Pen& s = Small(); Brush b(s); n = std::clamp(n, 5, 124); const int Y = SH / 2 + (legend == kTrench ? 8 : 0); int X = (SW - n) / 2;
    if (k.form < fRay) {
        const Form& f = kForms[k.form]; const uint32_t m = k.more; const fl nose = m & mSword ? 0.36f : m & mSaw ? 0.3f : m & mSnout ? 0.2f : m & mTube ? 0.13f : m & mPaddle ? 0.17f : m & mWhiskers ? 0.1f : 0; const fl tl = k.tail == tNone ? 0.05f : f.tl * 0.01f * (k.tail == tFan || k.tail == tLyre ? 1.25f : 1);
        const fl B = n / (1 + tl + nose); Body(b, k, X + R(nose * B), Y, B, d.t, d.swim, legend);
    } else switch (k.form) {
        case fRay: case fManta: Ray(b, k, X, Y, n, d.t); break;
        case fSeahorse: Horse(b, k, SW / 2, Y, std::min(n, 92), d.t); break;
        case fSquid: case fCuttle: Squid(b, k, X, Y, n, d.t); break;
        case fOctopus: Octo(b, k, X, Y, std::min(n, 96), d.t); break;
        case fNautilus: Nautilus(b, k, X, Y, std::min(n, 96), d.t); break;
        case fCrab: case fIsopod: Crab(b, k, X, Y, n, d.t); break;
        case fLobster: Lobster(b, k, X, Y, n, d.t); break;
        case fShrimp: Shrimp(b, k, X, Y, n, d.t); break; case fMantis: Mantis(b, k, X, Y, n, d.t); break; case fSpider: Spider(b, k, X, Y, n, d.t); break; case fHermit: Hermit(b, k, X, Y, n, d.t); break;
        case fFiddler: Fiddler(b, k, X, Y, n, d.t); break; case fHorseshoe: Horseshoe(b, k, X, Y, n, d.t); break; case fClam: Clam(b, k, X, Y, n, d.t); break; case fScallop: Scallop(b, k, X, Y, std::min(n, 96), d.t); break;
        case fWhelk: Whelk(b, k, X, Y, n, d.t); break; case fCone: Cone(b, k, X, Y, n, d.t); break; case fLimpet: Limpet(b, k, X, Y, n, d.t); break; case fSlug: Slug(b, k, X, Y, n, d.t); break;
        case fStar: Star(b, k, X, Y, std::min(n, 100), d.t); break; case fUrchin: Urchin(b, k, X, Y, std::min(n, 96), d.t); break; case fCucumber: Cucumber(b, k, X, Y, n, d.t); break; case fTurtle: Turtle(b, k, X, Y, n, d.t); break;
        case fNewt: Newt(b, k, X, Y, n, d.t); break; case fGlass: Glass(b, k, X, Y, std::min(n, 96), d.t); break; case fSitter: Sitter(b, k, X, Y, std::min(n, 96), d.t); break; case fBeetle: Beetle(b, k, X, Y, n, d.t); break;
        default: Jelly(b, k, X, Y - 4, std::min(n, 90), d.t); break;
    }
    if (b.x1 < 0) return 0;
    if (d.edge) Outline(b, s, d.plate), b.x0 = std::max(0, b.x0 - 1), b.x1 = std::min(SW - 1, b.x1 + 1), b.y0 = std::max(0, b.y0 - 1), b.y1 = std::min(SH - 1, b.y1 + 1);
    const int cx = SW / 2, cy = SH / 2, ox = R(x), oy = R(y), k8 = static_cast<int>(Sat(d.dark) * 256); const uint32_t vr = d.veil & 0xff00ff, vg = d.veil & 0xff00;
    for (int v = b.y0; v <= b.y1; ++v) {
        uint32_t* row = s.data + v * SW;
        for (int u = b.x0; u <= b.x1; ++u) {
            uint32_t c = row[u]; if (!c) continue; row[u] = 0;
            int px, py; if (d.turn) { px = ox + (v - cy) * d.face; py = oy + (u - cx) * d.turn; } else { px = d.face > 0 ? ox - (u - cx) : ox + (u - cx); py = oy + (v - cy); }
            if (static_cast<unsigned>(px) >= static_cast<unsigned>(p.w) || static_cast<unsigned>(py) >= static_cast<unsigned>(p.h)) continue;
            if (d.shade) c = d.veil; else if (k8) { const uint32_t rb = c & 0xff00ff, g = c & 0xff00; c = (((rb * (256 - k8) + vr * k8) >> 8) & 0xff00ff) | (((g * (256 - k8) + vg * k8) >> 8) & 0xff00); }
            p.data[py * p.w + px] = c | kInk;
        }
    }
    return b.y1 - b.y0 + 1;
}
Look Dressed(const Look& from, int form) {      // one animal as it alone is
    Look k = from; switch (form) {
        case oPale: k.back = kCream; k.body = kPearl; k.belly = kWhiteH; k.fin = kBlush; k.mark = kPeach; k.mark2 = kCream; break;
        case oGolden: k.back = kOchre; k.body = kHoney; k.belly = kStraw; k.fin = kLamp; k.mark = kRust; k.mark2 = kStraw; break;
        case oDark: k.back = kInkH; k.body = kSoot; k.belly = kSlate; k.fin = kInkH; k.mark = kSlate; k.mark2 = kSteel; break;
        default: break;
    } return k;
}
int DrawFish(Pen& p, int i, fl x, fl y, int n, const Dress& d) {
    const Species& s = kFish[i]; int legend = -1; if (s.rare == kLegend) for (int k = 0; k < kPlaces; ++k) if (s.places == P(k)) legend = k;
    return DrawLook(p, d.form ? Dressed(s.look, d.form) : s.look, x, y, n, d, legend);
}
}  // namespace games::tide
