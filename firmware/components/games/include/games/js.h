// The arithmetic of the page's games, whose rules are the same here as there: a round played with the same seed and the same hands gives the
// same pictures (host/README.md). Use these wherever the page rounds, cuts or compares.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace games {

using num = double;      // what a number is on the page
constexpr num kPi = 3.141592653589793;

inline int Round(num v) { return static_cast<int>(std::floor(v + 0.5)); }                  // Math.round: halves go up, also below zero
inline int Floor(num v) { return static_cast<int>(std::floor(v)); }
inline int Ceil(num v) { return static_cast<int>(std::ceil(v)); }
template <class T> inline int Cut(T v) {      // v | 0
    if constexpr (std::is_integral_v<T>) return static_cast<int>(v);
    else return static_cast<int>(static_cast<int64_t>(v));
}
inline num Sign(num v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }
inline num Clamp(num v, num a = 0, num b = 1) { return std::min(b, std::max(a, v)); }
inline num Mod(num a, num b) { return std::fmod(a, b); }                                   // a % b: the sign of a

// mix(0xRRGGBB, 0xRRGGBB, 0..1)
inline uint32_t Mix(uint32_t a, uint32_t b, num t) {
    auto f = [&](int s) { const int u = a >> s & 255, v = b >> s & 255; return static_cast<uint32_t>(Round(u + (v - u) * t)) & 255; };
    return f(16) << 16 | f(8) << 8 | f(0);
}

}  // namespace games
