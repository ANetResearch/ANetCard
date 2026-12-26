#pragma once
#include <cstdint>

namespace games {
// Unpacks a raw deflate stream; returns the number of bytes, -1 when it is damaged or longer than `most`. Not for two tasks at once.
int Inflate(const uint8_t* from, int n, uint8_t* to, int most);
}  // namespace games
