#pragma once

#include <cstddef>

namespace alloc_track {
extern bool on;
extern size_t current, peak, total;
void reset_peak();
// Failure injection: while fail_at > 0, the tracked realloc call numbered
// fail_at (counting from the last arm()) returns null.
extern long fail_at, reallocs;
inline void arm(long n) { fail_at = n; reallocs = 0; }
extern size_t peak_sizes[64];
extern int peak_n;

// Turns tracking off for its lifetime (the fake hub's own allocations).
struct Pause {
    bool was;
    Pause() : was(on) { on = false; }
    ~Pause() { on = was; }
};
}  // namespace alloc_track
