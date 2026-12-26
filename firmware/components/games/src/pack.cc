#include "pack.h"

#include <cstring>

#include "games/keep.h"

#if ESP_PLATFORM
#include <esp_partition.h>
#else
#include <cstdio>
#include <cstdlib>
#include <string>
#ifndef GAMES_HOME      // the folder of this component; host/build.sh says it
#define GAMES_HOME "."
#endif
#endif

namespace games {
namespace {
struct PackHead { char magic[4]; uint32_t blocks, size, sum; };
struct Row { char name[16]; uint32_t at, size; };
}  // namespace
bool Pack::Good(const uint8_t* d, uint32_t room) {
    PackHead h; if (room < sizeof h) return false; std::memcpy(&h, d, sizeof h); if (std::memcmp(h.magic, "PACK", 4) || h.size > room || h.size < sizeof h || h.blocks > 64 || sizeof h + h.blocks * sizeof(Row) > h.size || Crc32(d + sizeof h, static_cast<int>(h.size - sizeof h)) != h.sum) return false;
    for (uint32_t i = 0; i < h.blocks; ++i) { Row e; std::memcpy(&e, d + sizeof h + i * sizeof e, sizeof e); if (e.at % 8 || e.at > h.size || e.size > h.size - e.at) return false; }
    all_ = d; size_ = h.size; return true;
}
Pack::Block Pack::Get(const char* name) const {
    if (!all_) return {}; PackHead h; std::memcpy(&h, all_, sizeof h); for (uint32_t i = 0; i < h.blocks; ++i) { Row e; std::memcpy(&e, all_ + sizeof h + i * sizeof e, sizeof e); if (!std::strncmp(e.name, name, sizeof e.name)) return {all_ + e.at, e.size}; }
    return {};
}
#if GAMES_PACK_GIVEN      // a page: whoever loads it has put the file into the memory
extern "C" { extern const uint8_t* games_pack; extern uint32_t games_pack_size; }
bool Pack::Open(const char*) { return all_ || Good(games_pack, games_pack_size); }
#elif ESP_PLATFORM
bool Pack::Open(const char* name) {
    if (all_) return true; constexpr auto kKind = static_cast<esp_partition_subtype_t>(0x44); const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, kKind, name); if (!p) return false;
    PackHead h; if (esp_partition_read(p, 0, &h, sizeof h) != ESP_OK || std::memcmp(h.magic, "PACK", 4) || h.size > p->size || h.size < sizeof h) return false;      // no need to map an empty one
    const void* d = nullptr; esp_partition_mmap_handle_t hold = 0; if (esp_partition_mmap(p, 0, h.size, ESP_PARTITION_MMAP_DATA, &d, &hold) != ESP_OK) return false;
    if (Good(static_cast<const uint8_t*>(d), h.size)) return true; esp_partition_munmap(hold); return false;
}
#else
bool Pack::Open(const char* name) {
    if (all_) return true; const char* where = std::getenv("GAMES_CONTENT"); std::string path = where ? where : GAMES_HOME "/content"; path = path + "/" + name + ".pak";
    FILE* f = std::fopen(path.c_str(), "rb"); if (!f) return false; std::fseek(f, 0, SEEK_END); const long n = std::ftell(f); std::rewind(f); static uint64_t* keep = nullptr; std::free(keep); keep = static_cast<uint64_t*>(std::malloc(static_cast<size_t>(n) + 8)); const bool all = std::fread(keep, 1, static_cast<size_t>(n), f) == static_cast<size_t>(n); std::fclose(f);
    return all && Good(reinterpret_cast<const uint8_t*>(keep), static_cast<uint32_t>(n));
}
#endif
}  // namespace games
