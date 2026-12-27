#include "text.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "fish.h"
#include "games/cards.h"
#include "games/portrait.h"

#if TIDE_POCKET && ESP_PLATFORM
extern const uint8_t kPocketPak[] asm("_binary_tidepock_pak_start");      // content/tidepock.pak, a part of the program (CMakeLists.txt)
extern const uint8_t kPocketEnd[] asm("_binary_tidepock_pak_end");
#endif

namespace games::tide {
namespace { Pack pack; const char* texts = nullptr; }
#if TIDE_POCKET
namespace {
// The small content: few of the texts are there: their numbers in order, and behind them where each begins.
const uint16_t *number = nullptr, *begins = nullptr; int count = 0;
// The whole one: where each text begins in its piece, and the first number of every piece. Where the parts lie: the free ends of two partitions, behind what they are there for (the third is the smallest, behind the reading face; what follows it there, from 0xE0000 on, belongs to the store of the card). The same table as PARTS in tools/gen_tidings.py.
constexpr Pack::Place kParts[] = {{"uianim", 0x41, 0x5C000, 0x64000}, {"bootanim", 0x40, 0x78000, 0x48000}, {"fonts", 0x42, 0xD0000, 0x10000}}; constexpr int kPartN = 3, kPieces = 12;
Pack part[kPartN]; const uint16_t *off = nullptr, *begin = nullptr; const char* piece[kPieces] = {}; int pieces = 0; bool complete = false; uint32_t version = 0;
bool Key(const Pack& p) { const Pack::Block id = p.Get("id"); uint32_t key = 0; if (id.size != 4) return false; std::memcpy(&key, id.data, 4); return key == kContentKey; }
// All parts have to be there, whole, for this program, and given out together. Otherwise nothing of it is used.
bool OpenWhole() {
    static constexpr const char* file[] = {"tidepock.0", "tidepock.1", "tidepock.2"}; uint32_t v[3]; version = 0;
    for (int i = 0; i < kPartN; ++i) { if (!part[i].OpenAt(kParts[i], file[i]) || !Key(part[i])) return false; const Pack::Block b = part[i].Get("ver"); if (b.size != sizeof v) return false; std::memcpy(v, b.data, sizeof v); if (static_cast<int>(v[1]) != i || v[2] != kPartN || (i && v[0] != version)) return false; version = v[0]; }
    complete = true; const Pack::Block at = Content("where"), from = Content("begin"), fish = Content("fish"), font = Content("font"); pieces = static_cast<int>(from.size / 2); bool good = at.size == kTexts * 2u && pieces > 0 && pieces <= kPieces && fish.size == kFishCount * sizeof(Species) && LettersFrom(font.data, font.size);
    char name[8] = "text0"; for (int i = 0; good && i < pieces; ++i) { if (i > 9) name[4] = '1', name[5] = static_cast<char>('0' + i - 10); else name[4] = static_cast<char>('0' + i); const Pack::Block b = Content(name); good = static_cast<bool>(b); piece[i] = reinterpret_cast<const char*>(b.data); }
    const Pack::Block face = Content("faces"); if (!good || !FacesFrom(face.data, face.size)) return complete = false; off = reinterpret_cast<const uint16_t*>(at.data); begin = reinterpret_cast<const uint16_t*>(from.data); kFish = {reinterpret_cast<const Species*>(fish.data), nullptr, nullptr}; return true;
}
}  // namespace
FishTable kFish;
bool Complete() { return complete; }
uint32_t ContentVersion() { return complete ? version : 0; }
const Pack::Place* PartOf(int i) { return i >= 0 && i < kPartN ? kParts + i : nullptr; }
uint32_t ProgramKey() { return kContentKey; }
bool OpenContent() {
    if (complete || number) return true; if (!std::getenv("GAMES_SMALL") && OpenWhole()) return true;
    for (int i = kPartN - 1; i >= 0; --i) part[i].Close();
#if ESP_PLATFORM
    if (!pack.Take(kPocketPak, static_cast<uint32_t>(kPocketEnd - kPocketPak))) return false;
#else
    if (!pack.Open("tidepock")) return false;
#endif
    const Pack::Block at = pack.Get("number"), text = pack.Get("text"), fish = pack.Get("fish"), of = pack.Get("of"), font = pack.Get("font");
    if (!Key(pack) || at.size % 4 || !text || of.size != kMostFish * 2u || !fish || fish.size % sizeof(Species) || !LettersFrom(font.data, font.size)) return false;
    texts = reinterpret_cast<const char*>(text.data); count = static_cast<int>(at.size / 4); kFish = {reinterpret_cast<const Species*>(fish.data), reinterpret_cast<const uint16_t*>(of.data), nullptr};
    number = reinterpret_cast<const uint16_t*>(at.data); begins = number + count; return true;
}
unsigned turn = 0;
int ContentPage() { return part[0].Page(); }
unsigned ContentTurn() { return turn; }
void CloseContent() {
    ++turn; FacesFrom(nullptr, 0); for (int i = kPartN - 1; i >= 0; --i) part[i].Close();
    if (!complete && number) pack.Close();
    complete = false; version = 0; pieces = 0; number = begins = off = begin = nullptr; texts = nullptr; count = 0; kFish.row = nullptr; kFish.of = nullptr;
}
bool HasContent() { return complete || number; }
const char* Text(int id) {
    if (complete) { if (id < 0 || id >= kTexts) return ""; int k = pieces - 1; while (k && id < begin[k]) --k; return piece[k] + off[id]; }
    if (!number) return ""; const uint16_t* q = std::lower_bound(number, number + count, id); return q < number + count && *q == id ? texts + begins[q - number] : "";
}
Pack::Block Content(const char* name) { if (!complete) return pack.Get(name); for (const Pack& p : part) if (const Pack::Block b = p.Get(name)) return b; return {}; }
#else
namespace { const uint32_t* where = nullptr; }
const Species* kFish = nullptr;
bool OpenContent() {
    if (where) return true; if (!pack.Open("tidings")) return false; const Pack::Block id = pack.Get("id"), at = pack.Get("where"), text = pack.Get("text"), fish = pack.Get("fish"); uint32_t key = 0; if (id.size != 4) return false; std::memcpy(&key, id.data, 4);
    if (key != kContentKey || at.size != kTexts * 4u || !text || fish.size != kFishCount * sizeof(Species)) return false;
    texts = reinterpret_cast<const char*>(text.data); auto* all = static_cast<Species*>(std::calloc(kMostFish, sizeof(Species))); if (!all) return false; std::memcpy(all, fish.data, fish.size); kFish = all;      // a table of its own, in the large memory: the unknown ones are added to it (MakeUnknown)
    const Pack::Block face = pack.Get("faces"); FacesFrom(face.data, face.size); where = reinterpret_cast<const uint32_t*>(at.data); return true;
}
bool HasContent() { return where; }
const char* Text(int id) { return where && id >= 0 && id < kTexts ? texts + where[id] : ""; }
Pack::Block Content(const char* name) { return pack.Get(name); }
#endif
}  // namespace games::tide
