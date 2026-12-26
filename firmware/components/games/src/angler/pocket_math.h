// Read before every source of the pocket edition (-include): sine, cosine and the angle of a direction are reckoned to the last bit by the C library, which without a floating
// point unit takes 3,000 instructions each, and half the time of a picture. From here on they mean tables, a few hundred instructions, right to a ten-thousandth (pocket_math.cc).
#pragma once
#ifdef __cplusplus
#ifdef __linux__      // the headers of a computer promise that they throw nothing
#define TIDE_CALM noexcept
#else
#define TIDE_CALM
#endif
extern "C" {
float sinf(float) TIDE_CALM __asm__("tide_sinf");
float cosf(float) TIDE_CALM __asm__("tide_cosf");
float atan2f(float, float) TIDE_CALM __asm__("tide_atan2f");
}
#endif
