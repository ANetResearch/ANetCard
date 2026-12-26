#include "text.h"

#include <cstdlib>

#include "../inflate.h"
#if ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

namespace games::tide {
namespace {
#include "pack.inc"
constexpr int kSlots = 4;      // so many blocks stay open: a page rarely needs more than two
struct Slot { uint8_t* data = nullptr; int block = -1; uint32_t used = 0; };
Slot slots[kSlots]; uint32_t clock_ = 0; int read_ = 0;
uint8_t* Room(int n) {
#if ESP_PLATFORM
    return static_cast<uint8_t*>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM));
#else
    return static_cast<uint8_t*>(std::malloc(n));
#endif
}
const uint8_t* Open(int b) {
    Slot* old = slots; for (Slot& s : slots) { if (s.block == b) { s.used = ++clock_; return s.data; } if (s.used < old->used) old = &s; }
    if (!old->data && !(old->data = Room(kBlockMost))) return nullptr;
    old->block = -1; const int n = Inflate(kPack + kBlocks[b].at, static_cast<int>(kBlocks[b + 1].at - kBlocks[b].at), old->data, kBlockMost); if (n < 2) return nullptr;
    old->block = b; old->used = ++clock_; ++read_; return old->data;
}
}  // namespace
int TextsRead() { return read_; }
const char* Text(int id) {      // a block: how many, where each begins, and the texts themselves with a zero after each
    if (id < 0 || id >= kTexts) return ""; int a = 0, z = kBlockCount - 1; while (a < z) { const int m = (a + z + 1) / 2; if (kBlocks[m].first <= id) a = m; else z = m - 1; }
    const uint8_t* d = Open(a); if (!d) return ""; const int i = (id - kBlocks[a].first) * 2; return reinterpret_cast<const char*>(d + (d[i] | d[i + 1] << 8));
}
}  // namespace games::tide
