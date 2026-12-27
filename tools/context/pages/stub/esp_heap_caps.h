#pragma once
#include <cstdlib>
enum { MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_8BIT = 2, MALLOC_CAP_DMA = 4, MALLOC_CAP_SPIRAM = 8 };
inline void* heap_caps_malloc(size_t n, int) { return std::malloc(n); }
inline void* heap_caps_calloc(size_t n, size_t s, int) { return std::calloc(n, s); }
inline void heap_caps_free(void* p) { std::free(p); }
