// Heap accounting for the host tests: malloc, calloc, realloc and free are
// wrapped at link time (-Wl,--wrap=...), operator new and delete go through
// them, and allocations made while tracking is on are counted (current and
// peak bytes). The fake hub switches tracking off inside its exchange, so
// the figures are the library's own heap use.
#include <malloc.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>

#include "alloc_track.h"

extern "C" {
void* __real_malloc(size_t);
void* __real_calloc(size_t, size_t);
void* __real_realloc(void*, size_t);
void __real_free(void*);
}

namespace alloc_track {

bool on = false;
size_t current = 0, peak = 0, total = 0;
size_t peak_sizes[64];
int peak_n = 0;
long fail_at = 0, reallocs = 0;

namespace {
constexpr size_t kSlots = 1 << 16;
struct Slot { void* p; size_t n; };
Slot slots[kSlots];

size_t slot_of(void* p) { return (reinterpret_cast<uintptr_t>(p) >> 4) & (kSlots - 1); }

void add(void* p, size_t n) {
    if (!p) return;
    size_t i = slot_of(p);
    for (size_t k = 0; k < kSlots; ++k, i = (i + 1) & (kSlots - 1)) {
        if (!slots[i].p) {
            slots[i].p = p;
            slots[i].n = n;
            current += n;
            total += n;
            if (current > peak) {
                peak = current;
                peak_n = 0;
                for (size_t q = 0; q < kSlots && peak_n < 64; ++q)
                    if (slots[q].p && slots[q].n >= 256) peak_sizes[peak_n++] = slots[q].n;
            }
            return;
        }
    }
}

void remove(void* p) {
    if (!p) return;
    size_t i = slot_of(p);
    for (size_t k = 0; k < kSlots; ++k, i = (i + 1) & (kSlots - 1)) {
        if (!slots[i].p) return;
        if (slots[i].p == p) {
            current -= slots[i].n;
            slots[i].p = nullptr;
            // Re-insert the rest of the cluster (open addressing).
            size_t j = (i + 1) & (kSlots - 1);
            while (slots[j].p) {
                Slot s = slots[j];
                slots[j].p = nullptr;
                current -= s.n;
                total -= s.n;
                add(s.p, s.n);
                j = (j + 1) & (kSlots - 1);
            }
            return;
        }
    }
}
}  // namespace

void reset_peak() { peak = current; }

}  // namespace alloc_track

extern "C" {
void* __wrap_malloc(size_t n) {
    void* p = __real_malloc(n);
    if (alloc_track::on) alloc_track::add(p, n);
    return p;
}
void* __wrap_calloc(size_t a, size_t b) {
    void* p = __real_calloc(a, b);
    if (alloc_track::on) alloc_track::add(p, a * b);
    return p;
}
void* __wrap_realloc(void* q, size_t n) {
    if (alloc_track::on && alloc_track::fail_at > 0 && ++alloc_track::reallocs == alloc_track::fail_at) return nullptr;
    alloc_track::remove(q);
    void* p = __real_realloc(q, n);
    if (alloc_track::on) alloc_track::add(p, n);
    return p;
}
void __wrap_free(void* p) {
    alloc_track::remove(p);
    __real_free(p);
}
}

void* operator new(size_t n) {
    void* p = __wrap_malloc(n ? n : 1);
    if (!p) abort();
    return p;
}
void* operator new[](size_t n) { return operator new(n); }
void* operator new(size_t n, const std::nothrow_t&) noexcept { return __wrap_malloc(n ? n : 1); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return __wrap_malloc(n ? n : 1); }
void operator delete(void* p) noexcept { __wrap_free(p); }
void operator delete[](void* p) noexcept { __wrap_free(p); }
void operator delete(void* p, size_t) noexcept { __wrap_free(p); }
void operator delete[](void* p, size_t) noexcept { __wrap_free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { __wrap_free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { __wrap_free(p); }
