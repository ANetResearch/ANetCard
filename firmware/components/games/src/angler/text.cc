#include "text.h"

#include <cstring>

#include "fish.h"

namespace games::tide {
namespace { Pack pack; const uint32_t* where = nullptr; const char* texts = nullptr; }
const Species* kFish = nullptr;
bool OpenContent() {
    if (where) return true; if (!pack.Open("tidings")) return false; const Pack::Block id = pack.Get("id"), at = pack.Get("where"), text = pack.Get("text"), fish = pack.Get("fish"); uint32_t key = 0; if (id.size != 4) return false; std::memcpy(&key, id.data, 4);
    if (key != kContentKey || at.size != kTexts * 4u || !text || fish.size != kFishCount * sizeof(Species)) return false;
    texts = reinterpret_cast<const char*>(text.data); kFish = reinterpret_cast<const Species*>(fish.data); where = reinterpret_cast<const uint32_t*>(at.data); return true;
}
bool HasContent() { return where; }
const char* Text(int id) { return where && id >= 0 && id < kTexts ? texts + where[id] : ""; }
Pack::Block Content(const char* name) { return pack.Get(name); }
}  // namespace games::tide
