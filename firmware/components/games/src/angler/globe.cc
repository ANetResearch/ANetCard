#include "globe.h"

#if TIDE_POCKET
#define ROW_FIXED constexpr
#else
#define ROW_FIXED
#endif
namespace games::tide {
namespace {
constexpr int kEarthW = 192, kEarthH = 96;
const uint8_t* earth = nullptr;      // two bits a place, in the packed file
constexpr fl kDeg = kPiF / 180;
// Good to half a degree, and some ten times as quick as the ones of the library: four thousand of each go into one picture.
inline ROW_FIXED fl Atan2(fl y, fl x) { const fl a = std::fabs(x), b = std::fabs(y), m = std::max(a, b) + 1e-6f, q = std::min(a, b) / m, s = q * q; fl r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * q + q; if (b > a) r = 1.57079637f - r; if (x < 0) r = kPiF - r; return y < 0 ? -r : r; }
inline ROW_FIXED fl Asin(fl v) { return Atan2(v, std::sqrt(std::max(0.0f, 1 - v * v))); }
// The row of the map for a height over the equator (-1 the south pole, 1 the north pole): asked for each pixel, so it is reckoned once.
struct Row_ { uint8_t of[1025]; ROW_FIXED Row_() { for (int i = 0; i <= 1024; ++i) of[i] = static_cast<uint8_t>(std::clamp(static_cast<int>((90 - Asin(i / 512.0f - 1) / kDeg) * (kEarthH / 180.0f)), 0, kEarthH - 1)); } };
#if TIDE_POCKET
struct Root_ { uint16_t of[1025]; constexpr Root_() : of() { int r = 0; for (int i = 0; i <= 1024; ++i) { while ((r + 1) * (r + 1) <= i * 16384) ++r; of[i] = static_cast<uint16_t>(r); } } };      // of what is left of one, 1024 steps
struct Turn_ { uint16_t of[257]; constexpr Turn_() : of() { for (int i = 0; i <= 256; ++i) of[i] = static_cast<uint16_t>(Atan2(static_cast<fl>(i), 256.0f) / kDeg * (kEarthW / 360.0f) * 256 + 0.5f); } };      // the angle, in 256ths of a column of the map
#endif
inline int Land(int y, fl lon) { const int x = static_cast<int>((lon + 540) * (kEarthW / 360.0f)) % kEarthW; const int i = y * kEarthW + x; return earth[i >> 2] >> (i & 3) * 2 & 3; }
}  // namespace

void DrawEarth(Pen& p, fl cx, fl cy, fl r, const Earth& e, int half) {
#if TIDE_POCKET
    static constexpr Row_ row;      // a part of the program: a thousand bytes of memory are much here
#else
    static const Row_ row;
#endif
    static unsigned turn = 0; if (turn != ContentTurn()) turn = ContentTurn(), earth = nullptr;
    if (!earth) { const Pack::Block b = Content("earth"); if (b.size < kEarthW * kEarthH / 4) return; earth = b.data; }
    static constexpr uint32_t day[4] = {0x41648e, 0x7c9559, 0xd9c39a, 0xf1ece2}, dusk[4] = {0x33466e, 0x5b6b4e, 0xa98568, 0xbcb4c6}, night[4] = {0x1c2340, 0x36414b, 0x4a4148, 0x5f6478};
    const fl sl = std::sin(e.lat * kDeg), cl = std::cos(e.lat * kDeg), sx = std::sin((e.sun - e.lon) * kDeg) * std::cos(e.tilt * kDeg), sz0 = std::cos((e.sun - e.lon) * kDeg) * std::cos(e.tilt * kDeg), sy0 = std::sin(e.tilt * kDeg);
    const fl sy = sy0 * cl - sz0 * sl, sz = sz0 * cl + sy0 * sl;      // the sun as one sees it from in front
    const int x0 = std::max(0, R(cx - r)), x1 = std::min(p.w - 1, R(cx + r)), mid = R(cy), y0 = half == 1 ? mid : std::max(0, R(cy - r)), y1 = half == 0 ? mid - 1 : std::min(p.h - 1, R(cy + r)); const fl k = 1 / r;
#if TIDE_POCKET
    // The same in whole numbers, 4096 for one: the card has no floating point unit, and while the globe turns two thousand pixels are painted for each picture.
    static constexpr Root_ root; static constexpr Turn_ turned; const auto q = [](fl v) { return R(v * 4096); }; const int icl = q(cl), isl = q(sl), isx = q(sx), isy = q(sy), isz = q(sz), ik = R(k * 65536), icx = R(cx * 256), icy = R(cy * 256), from = R((e.lon + 540) * (kEarthW / 360.0f) * 256), rim = R(e.rim * 100), full = kEarthW * 256;
    if (e.light >= 1) {
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
            const int u = ((x * 256 - icx) * ik) >> 12, v = ((icy - y * 256) * ik) >> 12, d = (u * u + v * v) >> 12; if (d > 4096) continue; const int z = root.of[(4096 - d) >> 2];
            const int wy = (v * icl + z * isl) >> 12, wz = (z * icl - v * isl) >> 12, au = std::abs(u), az = std::abs(wz), m = std::max(au, az) + 1; int at = turned.of[std::min(au, az) * 256 / m]; if (au > az) at = full / 4 - at; if (wz < 0) at = full / 2 - at; if (u < 0) at = -at;
            const int col = ((from + at) >> 8) % kEarthW, i = row.of[std::clamp((wy >> 3) + 512, 0, 1024)] * kEarthW + col, what = earth[i >> 2] >> (i & 3) * 2 & 3;
            const int s = ((u * isx + v * isy + z * isz) >> 12) + ((x + y) & 1 ? 184 : -184); uint32_t c = s > 655 ? day[what] : s > -410 ? dusk[what] : night[what];
            if (what == 0 && s > 655) { const int g = u + 1720, h = v - 1720; if (g * g + h * h < 838861) c = Tint(c, 0xbcd4de, 0.45f); else if (s < 1843) c = Tint(c, dusk[0], 0.4f); }
            if (d > 3523) c = Tint(c, 0x9fc0d4, (d - 3523) * (2.2f / 4096) * Sat(s * (1 / 4096.0f) + 0.4f)); if (rim > 0 && d > 3686 && v > -1229) c = Tint(c, e.rim_c, e.rim * (d - 3686) * (9 / 4096.0f) * Sat(v * (1.5f / 4096) + 0.4f)); p.data[y * p.w + x] = c | kInk;
        }
        return;
    }
#endif
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        const fl u = (x - cx) * k, v = (cy - y) * k, d = u * u + v * v; if (d > 1) continue; const fl z = std::sqrt(1 - d);
        const fl wy = v * cl + z * sl, wz = z * cl - v * sl; const int what = Land(row.of[static_cast<int>(Sat(wy * 512 + 512.5f, 0, 1024))], e.lon + Atan2(u, wz) * (1 / kDeg));
        const fl s = u * sx + v * sy + z * sz + ((x + y) & 1 ? 0.045f : -0.045f); uint32_t c = s > 0.16f ? day[what] : s > -0.1f ? dusk[what] : night[what];
        if (what == 0 && s > 0.16f) { const fl g = u + 0.42f, h = v - 0.42f; if (g * g + h * h < 0.05f) c = Tint(c, 0xbcd4de, 0.45f); else if (s < 0.45f) c = Tint(c, dusk[0], 0.4f); }
        if (d > 0.86f) c = Tint(c, 0x9fc0d4, (d - 0.86f) * 2.2f * Sat(s + 0.4f)); if (e.light < 1) c = Tint(0x030306, c, e.light * Sat(0.35f + 0.8f * v + 0.3f * z) * 1.2f);
        if (e.rim > 0 && d > 0.9f && v > -0.3f) c = Tint(c, e.rim_c, e.rim * (d - 0.9f) * 9 * Sat(v * 1.5f + 0.4f)); p.data[y * p.w + x] = c | kInk;
    }
}
bool OnEarth(const Earth& e, fl lat, fl lon, fl cx, fl cy, fl r, int* X, int* Y) {
    const fl a = lat * kDeg, o = (lon - e.lon) * kDeg, sl = std::sin(e.lat * kDeg), cl = std::cos(e.lat * kDeg), y = std::sin(a), x = std::cos(a) * std::sin(o), z = std::cos(a) * std::cos(o), v = y * cl - z * sl, w = z * cl + y * sl;
    *X = R(cx + x * r); *Y = R(cy - v * r); return w > 0.08f;
}
fl Between(fl a, fl b, fl c, fl d) { const fl s = std::sin(a * kDeg) * std::sin(c * kDeg) + std::cos(a * kDeg) * std::cos(c * kDeg) * std::cos((b - d) * kDeg); return 6371 * (1.5707963f - Asin(Sat(s, -1, 1))); }
}  // namespace games::tide
