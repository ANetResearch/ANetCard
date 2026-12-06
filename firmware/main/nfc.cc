#include <atomic>
#include "nfc.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "hw.h"
#include "nfc_pn532.h"
#include "power.h"

namespace nfc {
namespace {

constexpr char kTag[] = "nfc";
std::unique_ptr<HiYaKaPn532> device;
SemaphoreHandle_t owner = nullptr;     // one session at a time
bool asleep = false;
HiYaKaNfcTag last_tag{};

// A session owns the PN532 and the whole I2C bus (see hw::I2cLock). The motor
// is stopped first: its off-timer could not reach the expander meanwhile.
bool Take(uint32_t ms) {
    if (!owner || xSemaphoreTake(owner, pdMS_TO_TICKS(ms)) != pdTRUE) return false;
    hw::MotorDrive(false);
    power::KeepAwake("nfc", true);
    if (!hw::I2cLock(ms)) {
        power::KeepAwake("nfc", false);
        xSemaphoreGive(owner);
        return false;
    }
    hw::I2cNfcSession(true);
    return true;
}
void Give() {
    hw::I2cNfcSession(false);
    hw::I2cUnlock();
    power::KeepAwake("nfc", false);
    xSemaphoreGive(owner);
}

// Wakes the PN532 from PowerDown: the first transaction wakes it, Recover re-arms it.
esp_err_t Wake() {
    if (!device) return ESP_ERR_INVALID_STATE;
    if (!asleep) return ESP_OK;
    esp_err_t result = device->Recover();
    if (result != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(5));
        result = device->Recover();
    }
    if (result == ESP_OK) asleep = false;
    return result;
}

void CopyTag(const HiYaKaNfcTag& in, Tag* out) {
    std::memset(out, 0, sizeof(*out));
    out->uid_length = std::min<uint8_t>(in.uid_length, sizeof(out->uid));
    std::memcpy(out->uid, in.uid.data(), out->uid_length);
    out->sak = in.sak;
    out->atqa = in.atqa;
    std::snprintf(out->type, sizeof(out->type), "%s", HiYaKaPn532::DescribeTag(in).c_str());
}

esp_err_t PollLocked(Tag* tag, uint32_t timeout_ms, const std::atomic_bool& cancel) {
    const int64_t deadline = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    while (!cancel.load()) {
        const int64_t left_ms = (deadline - esp_timer_get_time()) / 1000;
        if (left_ms <= 0) return ESP_ERR_TIMEOUT;
        HiYaKaNfcTag found{};
        const auto r = device->PollIso14443A(&found, static_cast<uint16_t>(std::clamp<int64_t>(left_ms, 20, 250)));
        if (r == HiYaKaNfcPollResult::kFound) {
            last_tag = found;
            if (tag) CopyTag(found, tag);
            return ESP_OK;
        }
        if (r == HiYaKaNfcPollResult::kTransportError || r == HiYaKaNfcPollResult::kInvalidState) return ESP_FAIL;
    }
    return ESP_ERR_INVALID_STATE;
}

esp_err_t ReadLocked(char* out, size_t size, char* kind, size_t kind_size) {
    HiYaKaNdefDetails details;
    const auto status = device->ReadNdef(last_tag, &details);
    if (status != HiYaKaNdefStatus::kOk) {
        if (out && size) out[0] = '\0';
        return status == HiYaKaNdefStatus::kEmpty ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }
    if (out && size) std::snprintf(out, size, "%s", details.content.c_str());
    if (kind && kind_size) std::snprintf(kind, kind_size, "%s", details.content_type.c_str());
    return ESP_OK;
}

}  // namespace

esp_err_t Init() {
    if (device) return ESP_OK;
    owner = xSemaphoreCreateMutex();
    if (!Take(2000)) return ESP_ERR_TIMEOUT;
    device = std::make_unique<HiYaKaPn532>(hw::I2cBus());
    const esp_err_t result = device->Initialize();
    if (result != ESP_OK) {
        device.reset();
        Give();
        return result;
    }
    device->PowerDown();
    asleep = true;
    Give();
    return ESP_OK;
}

bool Ready() { return device && device->ready(); }
uint32_t FirmwareVersion() { return device ? device->firmware_version() : 0; }

esp_err_t Scan(ScanReport* report) {
    if (!device) return ESP_ERR_INVALID_STATE;
    if (!Take(2000)) return ESP_ERR_TIMEOUT;
    esp_err_t result = Wake();
    HiYaKaScanReport r{};
    if (result == ESP_OK) device->Diagnose(&r);
    if (report) {
        report->status_ok = r.status_ok;
        report->error = r.error;
        report->external_field = r.external_field;
        report->rf_on = r.rf_on;
        report->tx_control = r.tx_control;
        report->regs_ok = r.regs_ok;
        std::copy(std::begin(r.found), std::end(r.found), report->found);
    }
    if (device->PowerDown() == ESP_OK) asleep = true;
    Give();
    return result;
}

esp_err_t Poll(Tag* tag, uint32_t timeout_ms, const std::atomic_bool& cancel) {
    if (!Take(1000)) return ESP_ERR_INVALID_STATE;
    esp_err_t result = Wake();
    if (result == ESP_OK) result = PollLocked(tag, timeout_ms, cancel);
    Give();
    return result;
}

esp_err_t ReadText(const Tag&, char* out, size_t size, char* kind, size_t kind_size) {
    if (!Take(1000)) return ESP_ERR_INVALID_STATE;
    const esp_err_t result = device ? ReadLocked(out, size, kind, kind_size) : ESP_ERR_INVALID_STATE;
    Give();
    return result;
}

esp_err_t WriteText(const Tag&, const char* text) {
    if (!Take(1000)) return ESP_ERR_INVALID_STATE;
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (device) {
        const auto status = device->WriteNdefText(last_tag, text);
        result = status == HiYaKaNdefStatus::kOk         ? ESP_OK
                 : status == HiYaKaNdefStatus::kTooLarge ? ESP_ERR_INVALID_SIZE
                 : status == HiYaKaNdefStatus::kReadOnly ? ESP_ERR_NOT_SUPPORTED
                                                         : ESP_FAIL;
    }
    Give();
    return result;
}

namespace {
Ndef FromDriver(HiYaKaNdefStatus s) {
    switch (s) {
        case HiYaKaNdefStatus::kOk: return Ndef::kOk;
        case HiYaKaNdefStatus::kEmpty: return Ndef::kEmpty;
        case HiYaKaNdefStatus::kUnformatted: return Ndef::kUnformatted;
        case HiYaKaNdefStatus::kUnsupported: return Ndef::kUnsupported;
        case HiYaKaNdefStatus::kReadOnly: return Ndef::kReadOnly;
        case HiYaKaNdefStatus::kOccupied: return Ndef::kOccupied;
        case HiYaKaNdefStatus::kTooLarge: return Ndef::kTooLarge;
        case HiYaKaNdefStatus::kIoError: return Ndef::kIoError;
        case HiYaKaNdefStatus::kInitializationIncomplete: return Ndef::kIncomplete;
    }
    return Ndef::kIoError;
}
}  // namespace

Ndef ReadNdef(const Tag&, NdefInfo* info) {
    if (!Take(1000)) return Ndef::kBusy;
    HiYaKaNdefDetails details;
    const Ndef result = device ? FromDriver(device->ReadNdef(last_tag, &details)) : Ndef::kBusy;
    if (info) {
        const std::string type = details.card_type.empty() && device ? HiYaKaPn532::DescribeTag(last_tag) : details.card_type;
        std::snprintf(info->card_type, sizeof(info->card_type), "%s", type.c_str());
        std::snprintf(info->content_type, sizeof(info->content_type), "%s", details.content_type.c_str());
        std::snprintf(info->content, sizeof(info->content), "%s", details.content.c_str());
        info->records = details.record_count;
    }
    Give();
    return result;
}

Ndef WriteNdef(const Tag&, const char* text) {
    if (!Take(1000)) return Ndef::kBusy;
    const Ndef result = device ? FromDriver(device->WriteNdefText(last_tag, text)) : Ndef::kBusy;
    Give();
    return result;
}

bool IsFactoryBlankClassic(const Tag&) {
    if (!Take(1000)) return false;
    const bool blank = device && device->IsFactoryBlankClassic(last_tag);
    Give();
    return blank;
}

Ndef InitializeClassic(const Tag& tag, const char* text) {
    if (!Take(1000)) return Ndef::kBusy;
    Ndef result = Ndef::kBusy;
    // Only the card the user confirmed: same UID, SAK and ATQA as when it was found blank.
    if (device && last_tag.uid_length == tag.uid_length && last_tag.sak == tag.sak && last_tag.atqa == tag.atqa &&
        std::equal(tag.uid, tag.uid + tag.uid_length, last_tag.uid.begin())) {
        result = FromDriver(device->InitializeClassicNdefText(last_tag, text));
    }
    Give();
    return result;
}

// Target mode (tag emulation) is off by default: on this board a failed
// activation can leave the PN532 holding SCL low until all power is removed
// (seen twice on 8FB4, once with the bus guard in place). Diagnostics only.
std::atomic<bool> target_allowed{false};
void AllowTargetMode(bool allowed) { target_allowed = allowed; }
bool TargetModeAllowed() { return target_allowed.load(); }

esp_err_t Emulate(const char* text, uint32_t timeout_ms, const std::atomic_bool& cancel) {
    if (!target_allowed.load()) return ESP_ERR_NOT_SUPPORTED;
    // While the PN532 waits as a tag the bus is its alone, which also stops
    // the display (its control lines are on the I2C expander). The tag is
    // presented in windows of a few seconds; between them the reader is idle
    // again (EmulateNdefText restores it), the bus is released and the screen
    // catches up.
    constexpr uint32_t kWindowMs = 3000;
    const int64_t deadline = esp_timer_get_time() + static_cast<int64_t>(std::min<uint32_t>(timeout_ms, 60000)) * 1000;
    esp_err_t result = ESP_ERR_TIMEOUT;
    while (!cancel.load()) {
        const int64_t left_ms = (deadline - esp_timer_get_time()) / 1000;
        if (left_ms < 500) break;
        if (!Take(1000)) return ESP_ERR_INVALID_STATE;
        result = Wake();
        if (result == ESP_OK) {
            const auto window = static_cast<uint16_t>(std::min<int64_t>(left_ms, kWindowMs));
            const auto r = device->EmulateNdefText(text, cancel, window);
            result = r == HiYaKaNfcEmulationResult::kRead        ? ESP_OK
                     : r == HiYaKaNfcEmulationResult::kTimeout   ? ESP_ERR_TIMEOUT
                     : r == HiYaKaNfcEmulationResult::kCancelled ? ESP_ERR_INVALID_STATE
                                                                 : ESP_FAIL;
        }
        Give();
        if (result != ESP_ERR_TIMEOUT) break;    // read, cancelled or failed
        vTaskDelay(pdMS_TO_TICKS(150));          // the display redraws meanwhile
    }
    if (result == ESP_ERR_TIMEOUT && cancel.load()) result = ESP_ERR_INVALID_STATE;
    return result;
}

void Sleep() {
    if (!Take(1000)) return;
    if (device && !asleep && device->PowerDown() == ESP_OK) asleep = true;
    Give();
}

esp_err_t Exchange(const char* mine, char* peer, size_t peer_size, uint32_t timeout_ms,
                   const std::atomic_bool& cancel, ExchangeResult* out) {
    if (!target_allowed.load()) return ESP_ERR_NOT_SUPPORTED;
    ExchangeResult result{};
    if (peer && peer_size) peer[0] = '\0';
    if (!device) return ESP_ERR_INVALID_STATE;
    if (std::strlen(mine) > HiYaKaPn532::kMaxEmulatedText) return ESP_ERR_INVALID_SIZE;
    if (!Take(1000)) return ESP_ERR_INVALID_STATE;
    const int64_t start = esp_timer_get_time();
    const int64_t deadline = start + static_cast<int64_t>(timeout_ms) * 1000;
    int64_t grace_until = 0;   // after reading the peer: keep presenting ours a little longer
    esp_err_t status = Wake();
    unsigned slots = 0;
    while (status == ESP_OK && !cancel.load() && esp_timer_get_time() < deadline) {
        if (result.peer_read && (result.mine_read || esp_timer_get_time() > grace_until)) break;
        ++slots;
        // Once the peer is read only present ours; before that, alternate at random.
        const bool present = result.peer_read || (esp_random() & 1);
        if (present && !result.mine_read) {
            const uint32_t window = result.peer_read ? 1500 : 250 + esp_random() % 500;
            const auto r = device->EmulateNdefText(mine, cancel, static_cast<uint16_t>(window));
            if (r == HiYaKaNfcEmulationResult::kRead) result.mine_read = true;
            else if (r == HiYaKaNfcEmulationResult::kIoError) status = ESP_FAIL;
        } else if (!result.peer_read) {
            HiYaKaNfcTag found{};
            const auto r = device->PollIso14443A(&found, static_cast<uint16_t>(150 + esp_random() % 250));
            if (r == HiYaKaNfcPollResult::kFound) {
                HiYaKaNdefDetails details;
                if (device->ReadNdef(found, &details) == HiYaKaNdefStatus::kOk &&
                    details.content.rfind("anet-card:", 0) == 0) {
                    if (peer && peer_size) std::snprintf(peer, peer_size, "%s", details.content.c_str());
                    result.peer_read = true;
                    grace_until = esp_timer_get_time() + 4000000;
                }
                device->SetRfOff();
            } else if (r == HiYaKaNfcPollResult::kTransportError) {
                status = ESP_FAIL;
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    result.elapsed_ms = static_cast<uint32_t>((esp_timer_get_time() - start) / 1000);
    if (device->PowerDown() == ESP_OK) asleep = true;
    Give();
    std::printf("HC nfc exchange peer_read=%d mine_read=%d slots=%u elapsed_ms=%lu status=%s\n", result.peer_read,
                result.mine_read, slots, static_cast<unsigned long>(result.elapsed_ms), esp_err_to_name(status));
    if (out) *out = result;
    if (status != ESP_OK) return status;
    if (cancel.load() && !result.peer_read) return ESP_ERR_INVALID_STATE;
    return result.peer_read ? ESP_OK : ESP_ERR_TIMEOUT;
}

}  // namespace nfc
