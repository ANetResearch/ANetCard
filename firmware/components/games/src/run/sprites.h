// What stands, walks and flies in the way (sprites.js), set by hand. A dark edge means: jump. What may be taken has a white one (kThings).
#pragma once
#include "games/pen.h"

namespace games::run_ {

constexpr Inks kArtInks{{'k', 0x1c1b1f}, {'W', 0xfbf9f6}, {'l', 0xe8e5e2}, {'g', 0xc9c3c7}, {'s', 0x8b8885}, {'n', 0x4a4350}, {'c', 0xd9a77c}, {'d', 0xa66f4e}, {'b', 0x8d3751}, {'p', 0xb4576f}, {'u', 0x5d7f9e}, {'f', 0xf6c98a}, {'e', 0x6e4a3c}};
enum Sprite : uint8_t { sParcel, sPresent, sTower, sCat, sCat2, sKitten, sAsleep, sHat, sCap, sBird, sBoat, sHedgehog, sHedgehog2, sSmall, sBush, sLog, sCrate, sBollard, sChimney, sSledge, sFir, sSnowman, sPlane, sGull, sWing, sGull2, sBald, sNone };
extern const Art kArt[sNone];

}  // namespace games::run_
