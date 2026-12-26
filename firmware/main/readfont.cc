#include "readfont.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_mmu_map.h>
#include <esp_partition.h>

namespace readfont {
namespace {

constexpr esp_partition_subtype_t kSubtype = static_cast<esp_partition_subtype_t>(0x42);
constexpr esp_partition_subtype_t kPagerSubtype = static_cast<esp_partition_subtype_t>(0x43);

static_assert(sizeof(anet_glyph_t) == 8, "glyph layout must match tools/gen_assets.py");
static_assert(sizeof(anet_cjk_glyph_t) == 12, "CJK glyph layout must match tools/gen_assets.py");

struct Header {
    char magic[4];
    uint32_t version;
    uint8_t height;
    uint8_t ascent;
    uint8_t cjk_ascent;
    uint8_t reserved;
    uint32_t cjk_count;
    uint32_t ascii_glyphs;
    uint32_t ascii_bitmap;
    uint32_t cjk_glyphs;
    uint32_t cjk_bitmap;
    uint32_t total;
};

anet_cjk_font_t cjk{};
anet_font_t font{};
bool loaded = false;
anet_cjk_font_t pager_cjk{};
anet_font_t pager{};
bool pager_loaded = false;

// Maps a font pack partition (tools/gen_assets.py) into `font`.
bool Load(esp_partition_subtype_t subtype, const char* label, anet_font_t& font, anet_cjk_font_t& cjk) {
    const esp_partition_t* partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, subtype, label);
    if (!partition) {
        std::printf("HC readfont missing partition %s\n", label);
        return false;
    }
    // Only the pack is mapped, not the whole partition: the flash address
    // space (shared with the app image, the fonts and the animations) is too
    // small for the pager font otherwise.
    Header head{};
    if (esp_partition_read(partition, 0, &head, sizeof(head)) != ESP_OK || std::memcmp(head.magic, "AFNT", 4) != 0 ||
        head.total < sizeof(Header) || head.total > partition->size) {
        std::printf("HC readfont invalid pack %s\n", label);
        return false;
    }
    const void* data = nullptr;
    esp_partition_mmap_handle_t mapping = 0;
    if (esp_partition_mmap(partition, 0, head.total, ESP_PARTITION_MMAP_DATA, &data, &mapping) != ESP_OK) {
        size_t free_vaddr = 0;
        esp_mmu_map_get_max_consecutive_free_block_size(static_cast<mmu_mem_caps_t>(MMU_MEM_CAP_READ | MMU_MEM_CAP_8BIT),
                                                         MMU_TARGET_FLASH0, &free_vaddr);
        std::printf("HC readfont map failed %s bytes=%lu free_vaddr=%u\n", label, static_cast<unsigned long>(head.total),
                    static_cast<unsigned>(free_vaddr));
        return false;
    }
    const auto* base = static_cast<const uint8_t*>(data);
    const auto* h = static_cast<const Header*>(data);
    // Version 2 stores Latin advances in quarter pixels (gfx.cc); version 1,
    // still on cards that took only an app update, in whole pixels; version 3
    // (ESP32-S3) has packed glyphs, with their model in front.
    if (std::memcmp(h->magic, "AFNT", 4) != 0 || h->version < 1 || h->version > 3 || h->total > partition->size ||
        h->cjk_bitmap > h->total || h->cjk_glyphs + h->cjk_count * sizeof(anet_cjk_glyph_t) > h->total) {
        std::printf("HC readfont invalid pack %s\n", label);
        esp_partition_munmap(mapping);
        return false;
    }
    cjk.count = static_cast<uint16_t>(h->cjk_count);
    cjk.ascent = h->cjk_ascent;
    cjk.glyphs = reinterpret_cast<const anet_cjk_glyph_t*>(base + h->cjk_glyphs);
    cjk.model = h->version == 3 ? reinterpret_cast<const uint16_t*>(base + h->cjk_bitmap) : nullptr;
    cjk.bitmap = base + h->cjk_bitmap + (cjk.model ? 81 * 17 * sizeof(uint16_t) : 0);
    font.height = h->height;
    font.ascent = h->ascent;
    font.glyphs = reinterpret_cast<const anet_glyph_t*>(base + h->ascii_glyphs);
    if (h->version == 1) {
        auto* copy = static_cast<anet_glyph_t*>(heap_caps_malloc(127 * sizeof(anet_glyph_t), MALLOC_CAP_8BIT));
        if (copy) {
            for (int i = 0; i < 127; ++i) {
                copy[i] = font.glyphs[i];
                copy[i].advance = static_cast<uint8_t>(std::min(255, 4 * font.glyphs[i].advance));
            }
            font.glyphs = copy;
        }
    }
    font.bitmap = base + h->ascii_bitmap;
    font.cjk = &cjk;
    std::printf("HC readfont loaded %s glyphs=%u height=%u bytes=%lu\n", label, cjk.count, font.height,
                static_cast<unsigned long>(h->total));
    return true;
}

}  // namespace

void Init() {
    if (loaded) return;
    font = kFontUi;
    loaded = Load(kSubtype, "fonts", font, cjk);
    if (!loaded) font = kFontUi;
    pager_loaded = Load(kPagerSubtype, "pagerfont", pager, pager_cjk);
}

const anet_font_t& Get() { return font.glyphs ? font : kFontUi; }
bool Loaded() { return loaded; }
const anet_font_t& Pager() { return pager_loaded ? pager : Get(); }
bool PagerLoaded() { return pager_loaded; }

}  // namespace readfont
