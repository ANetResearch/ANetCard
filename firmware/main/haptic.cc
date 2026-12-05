#include "haptic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "hw.h"

namespace haptic {
namespace {

constexpr int kPreamblePulses = 4;
constexpr int64_t kPreamblePeriodUs = 250000;
constexpr int64_t kSlotUs = 300000;
constexpr int kSlots = 12;
constexpr uint32_t kPulseMs = 100;
constexpr int64_t kBucketUs = 10000;
// Slot decision window relative to the slot start (motor latency is shared
// with the preamble, so it cancels out).
constexpr int64_t kWindowStartUs = 10000;
constexpr int64_t kWindowEndUs = 130000;

void PushScope(Monitor* monitor, float value) {
    if (!monitor) return;
    const int index = monitor->write_index;
    monitor->scope[index] = value;
    monitor->write_index = (index + 1) % kScopeLength;
}

}  // namespace

uint8_t CheckBits(uint8_t data) {
    // CRC-4/ITU, polynomial x^4 + x + 1, MSB first.
    uint8_t crc = 0;
    for (int bit = 7; bit >= 0; --bit) {
        const uint8_t in = (data >> bit) & 1u;
        const uint8_t top = (crc >> 3) & 1u;
        crc = static_cast<uint8_t>((crc << 1) & 0x0F);
        if (top ^ in) crc ^= 0x03;
    }
    return crc;
}

esp_err_t Send(uint8_t data, Monitor* monitor, bool (*cancel)()) {
    const uint16_t frame = static_cast<uint16_t>((data << 4) | CheckBits(data));
    if (monitor) {
        monitor->progress = 0;
        monitor->phase = 1;
    }
    const int64_t start = esp_timer_get_time();
    auto wait_until = [&](int64_t at) -> bool {
        while (true) {
            if (cancel && cancel()) return false;
            const int64_t left = at - esp_timer_get_time();
            if (left <= 0) return true;
            vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(std::min<int64_t>(left / 1000, 20))));
        }
    };
    for (int i = 0; i < kPreamblePulses; ++i) {
        if (!wait_until(start + i * kPreamblePeriodUs)) return ESP_ERR_INVALID_STATE;
        hw::MotorPulse(kPulseMs);
    }
    if (monitor) monitor->phase = 2;
    const int64_t slots_start = start + kPreamblePulses * kPreamblePeriodUs;
    for (int k = 0; k < kSlots; ++k) {
        if (!wait_until(slots_start + k * kSlotUs)) return ESP_ERR_INVALID_STATE;
        if ((frame >> (kSlots - 1 - k)) & 1u) hw::MotorPulse(kPulseMs);
        if (monitor) monitor->progress = k + 1;
    }
    wait_until(slots_start + kSlots * kSlotUs);
    if (monitor) monitor->phase = 3;
    std::printf("HC haptic_send byte=0x%02X frame=0x%03X\n", data, frame);
    return ESP_OK;
}

constexpr int64_t kSettleUs = 60000;

esp_err_t Receive(uint8_t* data, Monitor* monitor, uint32_t timeout_ms, bool (*cancel)()) {
    esp_err_t result = hw::ImuFastMode(true);
    if (result != ESP_OK) return result;
    if (monitor) {
        std::memset(monitor->scope, 0, sizeof(monitor->scope));
        monitor->write_index = 0;
        monitor->progress = 0;
        monitor->phase = 1;
        monitor->pulses = 0;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    float px = 0, py = 0, pz = 0;
    hw::ImuReadAccel(&px, &py, &pz);

    const int64_t begin = esp_timer_get_time();
    int64_t bucket_start = begin;
    float accumulator = 0.0f;
    int count = 0;
    float floor = -1.0f;
    float peak = 0.0f;
    float recent_peak = 0.0f;
    int64_t onset_log[16] = {};
    int onset_logged = 0;
    bool on = false;
    int64_t onsets[kPreamblePulses] = {};
    int onset_count = 0;
    bool locked = false;
    int64_t anchor = 0;
    int slot_on[kSlots] = {};
    int slot_total[kSlots] = {};
    TickType_t wake = xTaskGetTickCount();
    result = ESP_ERR_TIMEOUT;

    while (true) {
        if (cancel && cancel()) {
            result = ESP_ERR_INVALID_STATE;
            break;
        }
        vTaskDelayUntil(&wake, 1);  // ~1 kHz with a 1 kHz tick
        float ax, ay, az;
        if (hw::ImuReadAccel(&ax, &ay, &az) != ESP_OK) continue;
        // First difference: emphasises the motor (~150-250 Hz) over hand motion.
        accumulator += std::fabs(ax - px) + std::fabs(ay - py) + std::fabs(az - pz);
        px = ax;
        py = ay;
        pz = az;
        ++count;
        const int64_t now = esp_timer_get_time();
        if (now - bucket_start < kBucketUs) continue;

        const float energy = count ? accumulator / count : 0.0f;
        const int64_t bucket_time = bucket_start;
        bucket_start = now;
        accumulator = 0.0f;
        count = 0;
        // The accelerometer has just been re-enabled (ImuFastMode): its first
        // samples step from zero to 1 g. That step would set the peak-relative
        // threshold far above real pulses for over a second, so the first
        // buckets are ignored.
        if (bucket_time - begin < kSettleUs) continue;
        PushScope(monitor, energy);
        peak = std::max(peak, energy);
        if (floor < 0.0f) floor = energy;
        // Thresholds follow both the noise floor and the recent pulse peak:
        // an ERM rings on after its drive stops, and a release threshold near
        // the floor would merge consecutive pulses.
        recent_peak = std::max(energy, recent_peak * 0.99f);
        const float threshold_on = std::max({floor * 3.0f, floor + 0.012f, recent_peak * 0.45f});
        const float threshold_off = std::max({floor * 2.0f, floor + 0.006f, recent_peak * 0.25f});
        if (monitor) monitor->threshold = threshold_on;

        bool rising = false;
        if (!on && energy > threshold_on) {
            on = true;
            rising = true;
        } else if (on && energy < threshold_off) {
            on = false;
        }
        // The floor falls at once on a quieter bucket and rises slowly: a
        // receiver armed during a pulse recovers within one bucket.
        if (!on) floor = energy < floor ? energy : floor * 0.97f + energy * 0.03f;

        if (rising && onset_logged < 16) onset_log[onset_logged++] = bucket_time - begin;
        if (!locked) {
            if (rising) {
                if (monitor) monitor->pulses = monitor->pulses + 1;
                if (onset_count == kPreamblePulses) {
                    std::memmove(onsets, onsets + 1, sizeof(onsets[0]) * (kPreamblePulses - 1));
                    onset_count--;
                }
                onsets[onset_count++] = bucket_time;
                if (onset_count == kPreamblePulses) {
                    bool spaced = true;
                    for (int i = 1; i < kPreamblePulses; ++i) {
                        const int64_t gap = onsets[i] - onsets[i - 1];
                        spaced = spaced && gap > 190000 && gap < 310000;
                    }
                    if (spaced) {
                        locked = true;
                        anchor = onsets[kPreamblePulses - 1];
                        if (monitor) monitor->phase = 2;
                    }
                }
            }
            if (now - begin > static_cast<int64_t>(timeout_ms) * 1000) break;
            continue;
        }

        const int64_t first_slot = anchor + kPreamblePeriodUs;
        int completed = 0;
        for (int k = 0; k < kSlots; ++k) {
            const int64_t slot = first_slot + k * kSlotUs;
            if (bucket_time >= slot + kWindowStartUs && bucket_time < slot + kWindowEndUs) {
                slot_total[k]++;
                if (on) slot_on[k]++;
            }
            if (bucket_time >= slot + kWindowEndUs) completed = k + 1;
        }
        if (monitor) monitor->progress = completed;
        if (completed == kSlots) {
            uint16_t frame = 0;
            for (int k = 0; k < kSlots; ++k) {
                const bool bit = slot_total[k] > 0 && slot_on[k] * 10 >= slot_total[k] * 4;
                frame = static_cast<uint16_t>((frame << 1) | (bit ? 1u : 0u));
            }
            const uint8_t value = static_cast<uint8_t>(frame >> 4);
            const bool valid = (frame & 0x0F) == CheckBits(value);
            char ratios[kSlots * 4 + 1] = "";
            for (int k = 0; k < kSlots; ++k) {
                const int percent = slot_total[k] ? slot_on[k] * 100 / slot_total[k] : 0;
                std::snprintf(ratios + std::strlen(ratios), sizeof(ratios) - std::strlen(ratios), "%d%s", percent,
                              k + 1 < kSlots ? "," : "");
            }
            std::printf("HC haptic_receive frame=0x%03X byte=0x%02X valid=%d floor=%.4f peak=%.4f slots=%s\n", frame,
                        value, valid, floor, peak, ratios);
            *data = value;
            result = valid ? ESP_OK : ESP_ERR_INVALID_CRC;
            if (monitor) monitor->phase = 3;
            break;
        }
    }
    char onsets_text[16 * 7 + 1] = "";
    for (int i = 0; i < onset_logged; ++i) {
        std::snprintf(onsets_text + std::strlen(onsets_text), sizeof(onsets_text) - std::strlen(onsets_text), "%s%lld",
                      i ? "," : "", onset_log[i] / 1000);
    }
    std::printf("HC haptic_receive result=%s floor=%.4f peak=%.4f onsets_ms=%s\n", esp_err_to_name(result), floor, peak,
                onsets_text);
    hw::ImuFastMode(false);
    return result;
}

esp_err_t SendMessage(const uint8_t* data, int length, Monitor* monitor, bool (*cancel)()) {
    if (length < 1 || length > kMaxMessage) return ESP_ERR_INVALID_SIZE;
    const int64_t start = esp_timer_get_time();
    esp_err_t result = Send(static_cast<uint8_t>(length), monitor, cancel);
    for (int i = 0; i < length && result == ESP_OK; ++i) {
        vTaskDelay(pdMS_TO_TICKS(1000));  // the receiver decodes, then re-arms on a quiet floor
        result = Send(data[i], monitor, cancel);
        std::printf("HC haptic_msg_send index=%d byte=0x%02X result=%s\n", i, data[i], esp_err_to_name(result));
    }
    std::printf("HC haptic_msg_send length=%d elapsed_ms=%d result=%s\n", length,
                static_cast<int>((esp_timer_get_time() - start) / 1000), esp_err_to_name(result));
    return result;
}

esp_err_t ReceiveMessage(uint8_t* data, int* length, int* errors, uint32_t timeout_ms, Monitor* monitor,
                         bool (*cancel)()) {
    *length = 0;
    *errors = 0;
    uint8_t n = 0;
    const int64_t start = esp_timer_get_time();
    esp_err_t result = Receive(&n, monitor, timeout_ms, cancel);
    if (result != ESP_OK) return result;
    if (n < 1 || n > kMaxMessage) return ESP_ERR_INVALID_SIZE;
    for (int i = 0; i < n; ++i) {
        uint8_t byte = '?';
        result = Receive(&byte, monitor, 8000, cancel);
        if (result == ESP_ERR_INVALID_CRC) {
            byte = '?';
            ++*errors;
        } else if (result != ESP_OK) {
            ++*errors;
            break;
        }
        data[(*length)++] = byte;
        std::printf("HC haptic_msg_recv index=%d byte=0x%02X result=%s\n", i, byte, esp_err_to_name(result));
    }
    std::printf("HC haptic_msg_recv length=%d/%d errors=%d elapsed_ms=%d\n", *length, n, *errors,
                static_cast<int>((esp_timer_get_time() - start) / 1000));
    return *length == n && *errors == 0 ? ESP_OK : ESP_ERR_INVALID_CRC;
}

}  // namespace haptic
