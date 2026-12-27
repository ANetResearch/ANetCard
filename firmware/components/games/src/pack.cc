#include "pack.h"

#include <cstring>

#include "games/keep.h"

#if ESP_PLATFORM
#include <cstdio>

#include <esp_partition.h>
#if TIDE_POCKET
#include <esp_attr.h>
#include <esp_idf_version.h>
#include <freertos/FreeRTOS.h>
#include <esp_private/cache_utils.h>
#include <hal/cache_hal.h>
#include <hal/mmu_hal.h>
#include <hal/mmu_ll.h>
#include <soc/ext_mem_defs.h>
#endif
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
#if ESP_PLATFORM && !GAMES_PACK_GIVEN && TIDE_POCKET
// The chip has 256 pages of 64 KB for the flash, 0x42000000 to 0x42ffffff. ESP-IDF hands out the lower half alone (SOC_MMU_LINEAR_ADDR_MASK), and program and typefaces of the card fill it but for 384 KB: the content is
// mapped into the upper half, in the way of esp_mmu_map.c. ESP-IDF does not know of these pages, so they are ours only while the game is open (Close), only pages are taken that nobody uses,
// and whoever writes to those partitions has the game closed first (pocket_page.cc). Tested with ESP-IDF 6.1; with any other version, or where ESP-IDF hands out all pages, its own way is taken: there may be no room, then the game has its small content.
#if ESP_IDF_VERSION_MAJOR == 6 && ESP_IDF_VERSION_MINOR == 1 && SOC_MMU_LINEAR_ADDR_MASK == 0x7FFFFF && SOC_MMU_ENTRY_NUM == 256 && CONFIG_MMU_PAGE_SIZE == 0x10000
namespace {
constexpr uint32_t kPage = CONFIG_MMU_PAGE_SIZE, kFirst = 128, kAll = MMU_LL_END_DROM_ENTRY_ID;      // the last page of all belongs to the bootloader: there it tells the program which partition it was started from
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
constexpr uint32_t At(uint32_t page) { return SOC_DRAM0_CACHE_ADDRESS_LOW + page * kPage; }
// The first of n pages side by side that nobody uses; kAll: there are not so many.
uint32_t FreePages(uint32_t n) {
    uint32_t run = 0; for (uint32_t i = kFirst; i < kAll; ++i) { portENTER_CRITICAL(&lock); const bool used = mmu_ll_check_entry_valid(0, i); portEXIT_CRITICAL(&lock); run = used ? 0 : run + 1; if (run == n) return i + 1 - n; }
    return kAll;
}
void IRAM_ATTR __attribute__((noinline)) MapPages(uint32_t to, uint32_t from, uint32_t size) {      // nothing from the flash is within reach meanwhile
    spi_flash_disable_interrupts_caches_and_other_cpu(); uint32_t done = 0; mmu_hal_map_region(0, MMU_TARGET_FLASH0, to, from, size, &done); cache_hal_invalidate_addr(to, size); spi_flash_enable_interrupts_caches_and_other_cpu();
}
void IRAM_ATTR __attribute__((noinline)) UnmapPages(uint32_t to, uint32_t size) {
    spi_flash_disable_interrupts_caches_and_other_cpu(); mmu_hal_unmap_region(0, to, size); cache_hal_invalidate_addr(to, size); spi_flash_enable_interrupts_caches_and_other_cpu();
}
}  // namespace
bool Pack::OpenAt(const Place& w, const char*) {      // the head is read first: nothing is mapped where there is nothing
    if (all_) return true;
    const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(w.kind), w.partition); PackHead h; if (!p || w.at + w.room > p->size) return false;
    if (esp_partition_read(p, w.at, &h, sizeof h) != ESP_OK || std::memcmp(h.magic, "PACK", 4) || h.size > w.room || h.size < sizeof h) return false;
    const uint32_t from = p->address + w.at, off = from % kPage, n = (off + h.size + kPage - 1) / kPage, page = FreePages(n); if (page == kAll) { std::printf("HC content no free pages\n"); return false; }
    page_ = page; pages_ = n; MapPages(At(page_), from - off, n * kPage); const auto* d = reinterpret_cast<const uint8_t*>(At(page_) + off); if (Good(d, h.size)) return true;
    std::printf("HC content part=%s size=%u sum=%08x is=%08x\n", w.partition, static_cast<unsigned>(h.size), static_cast<unsigned>(h.sum), static_cast<unsigned>(Crc32(d + sizeof h, static_cast<int>(h.size - sizeof h))));      // there is something, and it is no good
    Close(); return false;
}
void Pack::Close() {
    if (pages_) UnmapPages(At(page_), pages_ * kPage);
    all_ = nullptr; size_ = page_ = pages_ = 0;
}
#else
#warning "The pocket edition has not been tested with this version of ESP-IDF: its content goes through esp_partition_mmap"
bool Pack::OpenAt(const Place& w, const char*) {
    if (all_) return true;
    const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(w.kind), w.partition); PackHead h; if (!p || w.at + w.room > p->size) return false;
    if (esp_partition_read(p, w.at, &h, sizeof h) != ESP_OK || std::memcmp(h.magic, "PACK", 4) || h.size > w.room || h.size < sizeof h) return false;
    const void* d = nullptr; esp_partition_mmap_handle_t hold = 0; if (esp_partition_mmap(p, w.at, h.size, ESP_PARTITION_MMAP_DATA, &d, &hold) != ESP_OK) return false;
    pages_ = 1; page_ = static_cast<uint32_t>(hold); if (Good(static_cast<const uint8_t*>(d), h.size)) return true;
    Close(); return false;
}
void Pack::Close() { if (pages_) esp_partition_munmap(page_); all_ = nullptr; size_ = page_ = pages_ = 0; }
#endif
#elif !GAMES_PACK_GIVEN && !ESP_PLATFORM
bool Pack::OpenAt(const Place& w, const char* file) { if (!Open(file)) return false; if (size_ <= w.room) return true; Close(); return false; }
void Pack::Close() { if (own_) std::free(const_cast<uint8_t*>(all_)); all_ = nullptr; size_ = 0; own_ = false; }
#endif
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
    FILE* f = std::fopen(path.c_str(), "rb"); if (!f) return false; std::fseek(f, 0, SEEK_END); const long n = std::ftell(f); std::rewind(f); uint64_t* keep = static_cast<uint64_t*>(std::malloc(static_cast<size_t>(n) + 8)); const bool all = std::fread(keep, 1, static_cast<size_t>(n), f) == static_cast<size_t>(n); std::fclose(f);
    if (all && Good(reinterpret_cast<const uint8_t*>(keep), static_cast<uint32_t>(n))) return own_ = true; std::free(keep); return false;
}
#endif
}  // namespace games
