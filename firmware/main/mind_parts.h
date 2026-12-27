// What the two halves of the memory store share: a record as bytes, and a text as a set of hashes. Not for others.
#pragma once

#include <cstdint>

#include "mind_core.h"

namespace mind::parts {

constexpr int kFixed = 20;
constexpr int kMostPlain = kFixed + kMaxSource + kMaxText + kMaxWhy + kMaxTopic;
constexpr int kUnits = 160;
struct Units { uint16_t h[kUnits]; int n; };

inline void Put16(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; }
inline void Put32(uint8_t* p, uint32_t v) { Put16(p, v); Put16(p + 2, v >> 16); }
inline uint32_t Get16(const uint8_t* p) { return p[0] | p[1] << 8; }
inline uint32_t Get32(const uint8_t* p) { return Get16(p) | Get16(p + 2) << 16; }

int Pack(const Memory& m, uint8_t* p);                     // at most kMostPlain bytes
bool Unpack(const uint8_t* p, int n, Memory* m);
void Take(const char* s, Units* u);                        // adds the pieces of a text
int Shared(const Units& a, const Units& b);
int Alike(const Units& a, const Units& b);
uint16_t TopicHash(const char* topic);                     // never 0; small and capital letters are the same
inline int Score(int shared, int units) { return shared * 1000 + 600 * shared / (units + 4); }      // shared pieces count, a short memory that is all about it more than a long one

}  // namespace mind::parts
