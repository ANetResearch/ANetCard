#include "readfont.h"

#include <cstdio>
#include <cstring>

#include <esp_partition.h>

namespace readfont {
namespace {

constexpr esp_partition_subtype_t kSubtype = static_cast<esp_partition_subtype_t>(0x42);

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

}  // namespace

void Init() {
    if (loaded) return;
    font = kFontUi;
    const esp_partition_t* partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, kSubtype, "fonts");
    if (!partition) {
        std::printf("HC readfont missing partition\n");
        return;
    }
    const void* data = nullptr;
    esp_partition_mmap_handle_t mapping = 0;
    if (esp_partition_mmap(partition, 0, partition->size, ESP_PARTITION_MMAP_DATA, &data, &mapping) != ESP_OK) {
        std::printf("HC readfont map failed\n");
        return;
    }
    const auto* base = static_cast<const uint8_t*>(data);
    const auto* h = static_cast<const Header*>(data);
    if (std::memcmp(h->magic, "AFNT", 4) != 0 || h->version != 1 || h->total > partition->size ||
        h->cjk_bitmap > h->total || h->cjk_glyphs + h->cjk_count * sizeof(anet_cjk_glyph_t) > h->total) {
        std::printf("HC readfont invalid pack\n");
        esp_partition_munmap(mapping);
        return;
    }
    cjk.count = static_cast<uint16_t>(h->cjk_count);
    cjk.ascent = h->cjk_ascent;
    cjk.glyphs = reinterpret_cast<const anet_cjk_glyph_t*>(base + h->cjk_glyphs);
    cjk.bitmap = base + h->cjk_bitmap;
    font.height = h->height;
    font.ascent = h->ascent;
    font.glyphs = reinterpret_cast<const anet_glyph_t*>(base + h->ascii_glyphs);
    font.bitmap = base + h->ascii_bitmap;
    font.cjk = &cjk;
    loaded = true;
    std::printf("HC readfont loaded glyphs=%u height=%u bytes=%lu\n", cjk.count, font.height,
                static_cast<unsigned long>(h->total));
}

const anet_font_t& Get() { return font.glyphs ? font : kFontUi; }
bool Loaded() { return loaded; }

}  // namespace readfont
