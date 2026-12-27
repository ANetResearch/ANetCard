// The internal volume "store", with safe_block.h between the file system and the flash. ESP-IDF erases a block and then writes it, with nothing in between.
#include <cstdlib>
#include <cstring>

#include <diskio_impl.h>
#include <diskio_wl.h>
#include <esp_log.h>
#include <esp_partition.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <wear_levelling.h>

#include "safe_block.h"
#include "store.h"

namespace {

// Room that no pack uses, at the end of a partition: tools/gen_assets.py and docs/ota.rst name it too.
#if CONFIG_IDF_TARGET_ESP32C6
constexpr esp_partition_subtype_t kWhere = static_cast<esp_partition_subtype_t>(0x42);      // fonts: 0xCC5E8 of 0x100000 bytes are used
constexpr uint32_t kFrom = 0xE0000, kBlocks = 32;
#else
constexpr esp_partition_subtype_t kWhere = static_cast<esp_partition_subtype_t>(0x40);      // bootanim: 0x74DD4 of 0x90000
constexpr uint32_t kFrom = 0x80000, kBlocks = 16;
#endif

class Chip : public SafeBlock::Flash {
public:
    const esp_partition_t* spare = nullptr;
    wl_handle_t wl = WL_INVALID_HANDLE;
    bool SpareRead(uint32_t at, void* to, uint32_t n) override { return esp_partition_read(spare, kFrom + at, to, n) == ESP_OK; }
    bool SpareWrite(uint32_t at, const void* from, uint32_t n) override { return esp_partition_write(spare, kFrom + at, from, n) == ESP_OK; }
    bool SpareErase(uint32_t b) override { return esp_partition_erase_range(spare, kFrom + b * SafeBlock::kBlock, SafeBlock::kBlock) == ESP_OK; }
    bool Read(uint32_t b, uint32_t at, void* to, uint32_t n) override { return wl_read(wl, b * SafeBlock::kBlock + at, to, n) == ESP_OK; }
    bool Rewrite(uint32_t b, const void* from) override {
        return wl_erase_range(wl, b * SafeBlock::kBlock, SafeBlock::kBlock) == ESP_OK && wl_write(wl, b * SafeBlock::kBlock, from, SafeBlock::kBlock) == ESP_OK;
    }
    bool Copy(uint32_t b, uint32_t at) override {
        void* p = std::malloc(SafeBlock::kBlock);
        const bool ok = p && SpareRead(at, p, SafeBlock::kBlock) && Rewrite(b, p);
        std::free(p);
        return ok;
    }
};

// Behind the choice of the slot in both blocks of "otadata": see SafeBlock::Marks.
class OtaMarks : public SafeBlock::Marks {
public:
    const esp_partition_t* p = nullptr;
    bool Read(int side, uint32_t at, void* to, uint32_t n) override { return esp_partition_read(p, side * SafeBlock::kBlock + kAt + at, to, n) == ESP_OK; }
    bool Write(int side, uint32_t at, const void* from, uint32_t n) override { return esp_partition_write(p, side * SafeBlock::kBlock + kAt + at, from, n) == ESP_OK; }
private:
    static constexpr uint32_t kAt = SafeBlock::kBlock - kRoom;
};
uint32_t Generation() {
    OtaMarks m;
    m.p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
    return m.p && m.p->size >= 2 * SafeBlock::kBlock ? SafeBlock::Generation(&m, esp_random()) : esp_random();
}

Chip chip;
SafeBlock safe;
store::SafeFigures figures{};

DSTATUS Fine(BYTE) { return 0; }
DRESULT Read(BYTE, BYTE* to, DWORD sector, UINT count) { return wl_read(chip.wl, sector * SafeBlock::kBlock, to, count * SafeBlock::kBlock) == ESP_OK ? RES_OK : RES_ERROR; }
DRESULT Write(BYTE, const BYTE* from, DWORD sector, UINT count) {
    const int64_t t = esp_timer_get_time();
    bool ok = true;
    // One cluster is one block, so files are always written one by one. Several at once come only from making a new volume.
    if (count == 1) ok = safe.Write(sector, from);
    else for (UINT i = 0; ok && i < count; ++i) ok = chip.Rewrite(sector + i, from + i * SafeBlock::kBlock);
    if (count == 1) { ++figures.safe; figures.safe_us += esp_timer_get_time() - t; } else figures.plain += count;
    return ok ? RES_OK : RES_ERROR;
}
DRESULT Control(BYTE, BYTE what, void* p) {
    switch (what) {
        case CTRL_SYNC: return RES_OK;
        case GET_SECTOR_COUNT: *static_cast<DWORD*>(p) = wl_size(chip.wl) / SafeBlock::kBlock; return RES_OK;
        case GET_SECTOR_SIZE: *static_cast<WORD*>(p) = SafeBlock::kBlock; return RES_OK;
        default: return RES_ERROR;
    }
}

}  // namespace

store::SafeFigures store::Safe() { return figures; }

extern "C" esp_err_t __real_ff_diskio_register_wl_partition(BYTE drive, wl_handle_t handle);
extern "C" esp_err_t __wrap_ff_diskio_register_wl_partition(BYTE drive, wl_handle_t handle) {
    static int state = 0;      // 0 not looked at since the start, 1 at work, -1 not to be had: then as ESP-IDF does it
    const esp_err_t r = __real_ff_diskio_register_wl_partition(drive, handle);
    if (r != ESP_OK || state < 0 || wl_sector_size(handle) != SafeBlock::kBlock) return r;
    chip.wl = handle;
    if (state == 0) {
        chip.spare = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, kWhere, nullptr);
        const auto s = chip.spare && chip.spare->size >= kFrom + kBlocks * SafeBlock::kBlock ? safe.Begin(&chip, kBlocks, wl_size(handle) / SafeBlock::kBlock, Generation()) : SafeBlock::Start::kFailed;
        state = s == SafeBlock::Start::kFailed ? -1 : 1;
        figures.repaired = s == SafeBlock::Start::kRepaired;
        figures.on = state > 0;
        if (state < 0) ESP_LOGE("store", "no spare blocks: writing is not safe against a loss of power");
        if (s == SafeBlock::Start::kKept) ESP_LOGW("store", "another program may have run: a block stays as it is");
        if (figures.repaired) ESP_LOGW("store", "a block that was cut off has been restored");
        if (state < 0) return r;
    }
    static const ff_diskio_impl_t impl = {.init = Fine, .status = Fine, .read = Read, .write = Write, .ioctl = Control};
    ff_diskio_register(drive, &impl);
    return ESP_OK;
}
