#include "memmode.h"

#include <atomic>
#include <cstdio>

#include <esp_heap_caps.h>
#include <nvs.h>

#include "hw.h"
#include "mm.h"
#include "store.h"
#include "voice.h"

namespace memmode {
namespace {

constexpr char kNamespace[] = "memmode";

// Release delays after the last use, in seconds: {responsive, lean}.
constexpr uint32_t kVoiceTasksS[2] = {120, 15};
constexpr uint32_t kAudioS[2] = {30, 5};
constexpr uint32_t kStoreS[2] = {45, 15};
constexpr uint32_t kConnectionS[2] = {20, 8};

std::atomic<Setting> setting{Setting::kAuto};
int applied = -1;   // 1 responsive, 0 lean

void Apply() {
    const int responsive = Responsive() ? 1 : 0;
    if (responsive == applied) return;
    applied = responsive;
    const int i = responsive ? 0 : 1;
    voice::SetTaskIdleMs(kVoiceTasksS[i] * 1000);
    hw::AudioSetReleaseDelayMs(kAudioS[i] * 1000);
    store::SetIdleMs(kStoreS[i] * 1000);
    mm::SetIdleDropMs(kConnectionS[i] * 1000);
    std::printf("HC memmode apply setting=%s mode=%s tf=%d\n", SettingName(setting.load()),
                responsive ? "responsive" : "lean", static_cast<int>(hw::StorageCardState()));
}

}  // namespace

void Init() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
        uint8_t v = 0;
        if (nvs_get_u8(h, "setting", &v) == ESP_OK && v <= static_cast<uint8_t>(Setting::kLean)) {
            setting = static_cast<Setting>(v);
        }
        nvs_close(h);
    }
    // One mount tells whether a card is in the slot; later mounts (journal,
    // recordings, answers) keep the state current.
    if (setting.load() == Setting::kAuto && hw::StorageCardState() == hw::CardState::kUnknown &&
        hw::StorageMount() == ESP_OK) {
        hw::StorageUnmount();
    }
    Apply();
}

Setting Get() { return setting.load(); }

void Set(Setting s) {
    setting = s;
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "setting", static_cast<uint8_t>(s));
        nvs_commit(h);
        nvs_close(h);
    }
    Apply();
}

bool Responsive() {
    switch (setting.load()) {
        case Setting::kResponsive: return true;
        case Setting::kLean: return false;
        case Setting::kAuto: break;
    }
    return hw::StorageCardState() == hw::CardState::kPresent;
}

void Poll() { Apply(); }

const char* SettingName(Setting s) {
    switch (s) {
        case Setting::kAuto: return "auto";
        case Setting::kResponsive: return "responsive";
        case Setting::kLean: return "lean";
    }
    return "?";
}

void Print() {
    std::printf("HC memmode setting=%s mode=%s tf=%d heap_free=%u heap_largest=%u\n", SettingName(setting.load()),
                Responsive() ? "responsive" : "lean", static_cast<int>(hw::StorageCardState()),
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

}  // namespace memmode
