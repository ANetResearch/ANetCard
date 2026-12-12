// Host stand-in for ESP-IDF's esp_heap_caps.h.
#pragma once

#include <cstddef>
#include <cstdlib>

#define MALLOC_CAP_INTERNAL (1 << 11)

inline void* heap_caps_malloc(size_t size, unsigned) { return std::malloc(size); }
inline void heap_caps_free(void* p) { std::free(p); }
