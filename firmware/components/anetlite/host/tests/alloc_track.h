#pragma once

#include <cstddef>

namespace alloc_track {
extern bool on;
extern size_t current, peak, total;
void reset_peak();
extern size_t peak_sizes[64];
extern int peak_n;

// Turns tracking off for its lifetime (the fake hub's own allocations).
struct Pause {
    bool was;
    Pause() : was(on) { on = false; }
    ~Pause() { on = was; }
};
}  // namespace alloc_track
