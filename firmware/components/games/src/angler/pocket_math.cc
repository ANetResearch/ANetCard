#include "edition.h"
#if TIDE_POCKET
#include <cstdint>
#include <cstring>

namespace {
constexpr int kBits = 8, kSize = 1 << kBits;
struct Table { int16_t v[kSize + 1]; };
constexpr Table Make() {
    Table t{}; for (int i = 0; i <= kSize; ++i) {
        double x = (i % kSize) * 6.283185307179586 / kSize; if (x > 3.141592653589793) x -= 6.283185307179586; double s = x, q = x; for (int k = 1; k < 14; ++k) q *= -x * x / ((2 * k) * (2 * k + 1)), s += q;
        t.v[i] = static_cast<int16_t>(s * 32767 + (s < 0 ? -0.5 : 0.5));
    } return t;
}
constexpr Table kSine = Make();
// atan(i / 256), 32768 for one: the integral of 1 / (1 + x x), summed in small steps
struct Rise { uint16_t v[kSize + 1]; };
constexpr Rise MakeRise() { Rise t{}; double s = 0; constexpr int fine = 16; for (int i = 0; i <= kSize; ++i) { t.v[i] = static_cast<uint16_t>(s * 32768 + 0.5); for (int k = 0; k < fine; ++k) { const double x = (i + (k + 0.5) / fine) / kSize; s += 1 / (1 + x * x) / (kSize * fine); } } return t; }
constexpr Rise kRise = MakeRise();
// The angle as a part of a turn, 2^32 for a whole one: the bits of the number times 2^40 / 2 pi, shifted. So an angle of many thousand turns (the clock of a long game) is as good as a small one.
inline uint32_t Turn(float x) {
    uint32_t b; std::memcpy(&b, &x, 4); const int e = static_cast<int>(b >> 23 & 255), shift = 158 - e; if (shift > 62 || e > 158) return 0;
    const uint64_t p = static_cast<uint64_t>((b & 0x7fffff) | 0x800000) * 174992710548ull; const uint32_t v = static_cast<uint32_t>(p >> shift); return b >> 31 ? 0 - v : v;
}
inline float At(uint32_t turn) {
    const uint32_t i = turn >> (32 - kBits); const int32_t f = static_cast<int32_t>(turn >> (32 - kBits - 15) & 32767), a = kSine.v[i], v = a * 32768 + (kSine.v[i + 1] - a) * f;      // 32767 * 32768 for one
    if (!v) return 0; float r = static_cast<float>(v); uint32_t b; std::memcpy(&b, &r, 4); b -= 30u << 23; std::memcpy(&r, &b, 4); return r;
}
}  // namespace
extern "C" {
float tide_sinf(float x) { return At(Turn(x)); }
float tide_atan2f(float y, float x) {
    const float a = x < 0 ? -x : x, b = y < 0 ? -y : y; if (!(a > 0) && !(b > 0)) return 0;
    const bool steep = b > a; const int32_t q = static_cast<int32_t>((steep ? a / b : b / a) * 65536), i = q >> 8 > kSize - 1 ? kSize - 1 : q >> 8, f = q - i * 256; int32_t r = kRise.v[i] * 256 + (kRise.v[i + 1] - kRise.v[i]) * f;      // 2^23 for one
    if (steep) r = 13176795 - r; if (x < 0) r = 26353589 - r; return static_cast<float>(y < 0 ? -r : r) * (1.0f / 8388608);
}
float tide_cosf(float x) { return At(Turn(x) + 0x40000000u); }
}
#endif
