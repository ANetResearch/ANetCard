#include "text.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "fish.h"

#if TIDE_POCKET && ESP_PLATFORM
extern const uint8_t kPocketPak[] asm("_binary_tidepock_pak_start");      // content/tidepock.pak, a part of the program (CMakeLists.txt)
extern const uint8_t kPocketEnd[] asm("_binary_tidepock_pak_end");
#endif

namespace games::tide {
namespace { Pack pack; const char* texts = nullptr; }
#if TIDE_POCKET
// Few of the texts are there: their numbers in order, and behind them where each begins.
namespace { const uint16_t *number = nullptr, *begins = nullptr; int count = 0; }
FishTable kFish;
bool OpenContent() {
    if (number) return true;
#if ESP_PLATFORM
    if (!pack.Take(kPocketPak, static_cast<uint32_t>(kPocketEnd - kPocketPak))) return false;
#else
    if (!pack.Open("tidepock")) return false;
#endif
    const Pack::Block id = pack.Get("id"), at = pack.Get("where"), text = pack.Get("text"), fish = pack.Get("fish"), of = pack.Get("of"); uint32_t key = 0; if (id.size != 4) return false; std::memcpy(&key, id.data, 4);
    if (key != kContentKey || at.size % 4 || !text || of.size != kMostFish * 2u || !fish || fish.size % sizeof(Species)) return false;
    texts = reinterpret_cast<const char*>(text.data); count = static_cast<int>(at.size / 4); kFish = {reinterpret_cast<const Species*>(fish.data), reinterpret_cast<const uint16_t*>(of.data)};
    number = reinterpret_cast<const uint16_t*>(at.data); begins = number + count; return true;
}
bool HasContent() { return number; }
const char* Text(int id) { if (!number) return ""; const uint16_t* q = std::lower_bound(number, number + count, id); return q < number + count && *q == id ? texts + begins[q - number] : ""; }
#else
namespace { const uint32_t* where = nullptr; }
const Species* kFish = nullptr;
bool OpenContent() {
    if (where) return true; if (!pack.Open("tidings")) return false; const Pack::Block id = pack.Get("id"), at = pack.Get("where"), text = pack.Get("text"), fish = pack.Get("fish"); uint32_t key = 0; if (id.size != 4) return false; std::memcpy(&key, id.data, 4);
    if (key != kContentKey || at.size != kTexts * 4u || !text || fish.size != kFishCount * sizeof(Species)) return false;
    texts = reinterpret_cast<const char*>(text.data); auto* all = static_cast<Species*>(std::calloc(kMostFish, sizeof(Species))); if (!all) return false; std::memcpy(all, fish.data, fish.size); kFish = all;      // a table of its own, in the large memory: the unknown ones are added to it (MakeUnknown)
     where = reinterpret_cast<const uint32_t*>(at.data); return true;
}
bool HasContent() { return where; }
const char* Text(int id) { return where && id >= 0 && id < kTexts ? texts + where[id] : ""; }
#endif
Pack::Block Content(const char* name) { return pack.Get(name); }
}  // namespace games::tide
