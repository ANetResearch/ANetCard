// Public works: what money is for when the boat and the tackle are paid. Ten things for the harbour at home, one after the other, ordered in the workshop;
// each of them is to be seen on the quay from then on. The last one lets the ferry of 7.40 sail again.
#pragma once
#include "world.h"

namespace games::tide {
enum Work : uint8_t { woLamps, woBench, woFlowers, woTree, woFlags, woClock, woGulls, woGlass, woBoot, woFerry, kWorkCount };
extern const Wares kWorks;                                              // names, prices and sentences
// One of them with its foot at x, y. back, k: how much of the colour of the air lies on it; minute: for the clock.
void DrawWork(Pen& p, int work, int x, int y, fl t, int minute, bool dark, uint32_t back, fl k);
void DrawWorksBehind(Pen& p, const World& w, int cam, int ground, fl t, bool dark, uint32_t back, fl k);      // on the quay, behind those who walk there
void DrawFerry(Pen& p, const World& w, int cam, int horizon, fl t, bool dark, uint32_t back, fl k);            // on the horizon, between half past seven and half past eight
}  // namespace games::tide
