#include "hlink.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <esp_pm.h>
#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "hw.h"

namespace hlink {
namespace {

constexpr int64_t kStrongUs = 34000;        // reaches full speed
constexpr int64_t kSoftUs = 20000;          // stops while still spinning up
constexpr int64_t kPreambleUs = 160000;     // preamble spacing
constexpr int64_t kIntervalsUs[4] = {130000, 160000, 190000, 220000};
// Gray order of the four intervals: 00, 01, 11, 10.
constexpr int kGrayToLevel[4] = {0, 1, 3, 2};
constexpr int kLevelToGray[4] = {0, 1, 3, 2};
constexpr int64_t kToleranceUs = 15000;     // half the interval step
constexpr int64_t kBucketUs = 5000;
constexpr int64_t kRefractoryUs = 110000;   // the shortest interval is 130 ms

esp_pm_lock_handle_t awake = nullptr;
bool trace = false;

void Awake(bool on) {
    if (!awake) esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "hlink", &awake);
    if (on) esp_pm_lock_acquire(awake);
    else esp_pm_lock_release(awake);
}

void WaitUntil(int64_t at) {
    while (true) {
        const int64_t left = at - esp_timer_get_time();
        if (left <= 0) return;
        if (left > 3000) vTaskDelay(pdMS_TO_TICKS((left - 2000) / 1000));
        else esp_rom_delay_us(static_cast<uint32_t>(left));
    }
}

// Strength by drive length, not PWM: an ERM takes about 25 ms to reach full
// speed, so a short drive peaks lower in both amplitude and pitch. (Switching
// the motor every few milliseconds through the expander dipped the supply far
// enough to reset the board.)
void Pulse(bool soft) {
    const int64_t start = esp_timer_get_time();
    hw::MotorDrive(true);
    WaitUntil(start + (soft ? kSoftUs : kStrongUs));
    hw::MotorDrive(false);
}

struct Onset {
    int64_t t;
    float peak;
};

// Accelerometer energy in 5 ms buckets; onsets are rising edges against the
// last 30 ms, so a pulse is found even while the previous one still rings.
class Detector {
public:
    bool Begin() {
        if (hw::ImuFastMode(true) != ESP_OK) return false;
        vTaskDelay(pdMS_TO_TICKS(30));
        hw::ImuReadAccel(&px_, &py_, &pz_);
        begin_ = bucket_start_ = esp_timer_get_time();
        wake_ = xTaskGetTickCount();
        return true;
    }
    void End() { hw::ImuFastMode(false); }

    // Samples for one bucket; returns true with *onset when one completed.
    bool Step(Onset* onset) {
        vTaskDelayUntil(&wake_, 1);
        float ax, ay, az;
        if (hw::ImuReadAccel(&ax, &ay, &az) == ESP_OK) {
            acc_ += std::fabs(ax - px_) + std::fabs(ay - py_) + std::fabs(az - pz_);
            px_ = ax, py_ = ay, pz_ = az;
            ++count_;
        }
        const int64_t now = esp_timer_get_time();
        if (now - bucket_start_ < kBucketUs) return false;
        const float e = count_ ? acc_ / count_ : 0.0f;
        last_e_ = e;
        last_count_ = count_;
        const int64_t t = bucket_start_;
        bucket_start_ = now;
        acc_ = 0.0f;
        count_ = 0;
        if (t - begin_ < 60000) return false;   // the sensor settles after the mode change
        if (floor_ < 0.0f) floor_ = e;
        float recent_min = e;
        for (float h : history_) recent_min = std::min(recent_min, h);
        std::memmove(history_, history_ + 1, sizeof(history_) - sizeof(history_[0]));
        history_[5] = e;
        bool found = false;
        // A pending onset completes once its peak window has passed.
        if (open_ && t - open_at_ > 40000) {
            open_ = false;
            *onset = {open_at_, open_peak_};
            found = true;
        }
        if (open_) open_peak_ = std::max(open_peak_, e);
        const float level = std::max(floor_ * 3.0f, floor_ + 0.010f);
        if (!open_ && e > level && e > recent_min * 1.8f && t - last_onset_ > kRefractoryUs) {
            open_ = true;
            open_at_ = t;
            open_peak_ = e;
            last_onset_ = t;
        }
        if (e < level) floor_ = e < floor_ ? e : floor_ * 0.98f + e * 0.02f;
        return found;
    }
    float floor() const { return floor_; }
    float last_energy() const { return last_e_; }
    int last_count() const { return last_count_; }

private:
    float last_e_ = 0.0f;
    int last_count_ = 0;
    float px_ = 0, py_ = 0, pz_ = 0;
    float acc_ = 0.0f;
    int count_ = 0;
    int64_t begin_ = 0, bucket_start_ = 0;
    TickType_t wake_ = 0;
    float floor_ = -1.0f;
    float history_[6] = {};
    bool open_ = false;
    int64_t open_at_ = 0;
    float open_peak_ = 0.0f;
    int64_t last_onset_ = -1000000;
};

int Symbols(int bytes) { return ((bytes + 1) * 8 + 2) / 3; }

int Level(int64_t interval) {
    for (int i = 0; i < 4; ++i) {
        if (std::llabs(interval - kIntervalsUs[i]) <= kToleranceUs) return i;
    }
    return -1;
}

}  // namespace

void SetTrace(bool on) { trace = on; }

uint8_t Crc8(const uint8_t* data, int bytes) {
    uint8_t crc = 0;
    for (int i = 0; i < bytes; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
    }
    return crc;
}

esp_err_t Send(const uint8_t* data, int bytes) {
    if (bytes < 1 || bytes > kMaxBytes) return ESP_ERR_INVALID_SIZE;
    uint8_t frame[kMaxBytes + 1];
    std::memcpy(frame, data, bytes);
    frame[bytes] = Crc8(data, bytes);
    const int bits = (bytes + 1) * 8;
    const int symbols = Symbols(bytes);
    Awake(true);
    const int64_t t0 = esp_timer_get_time();
    int64_t at = t0 + 20000;
    // Preamble: strong x3, soft, strong.
    const bool preamble_soft[5] = {false, false, false, true, false};
    for (bool soft : preamble_soft) {
        WaitUntil(at);
        Pulse(soft);
        at += kPreambleUs;
    }
    at -= kPreambleUs;   // the delimiter's onset
    for (int s = 0; s < symbols; ++s) {
        int v = 0;
        for (int k = 0; k < 3; ++k) {
            const int bit = s * 3 + k;
            v = (v << 1) | (bit < bits ? (frame[bit / 8] >> (7 - bit % 8)) & 1 : 0);
        }
        const bool soft = v & 4;
        if (trace) std::printf("HC hlink tx n=%d gap_ms=%lld soft=%d\n", s, kIntervalsUs[kGrayToLevel[v & 3]] / 1000, soft);
        at += kIntervalsUs[kGrayToLevel[v & 3]];
        WaitUntil(at);
        Pulse(soft);
    }
    Awake(false);
    std::printf("HC hlink send bytes=%d symbols=%d ms=%lld\n", bytes, symbols, (esp_timer_get_time() - t0) / 1000);
    return ESP_OK;
}

esp_err_t Receive(uint8_t* data, int bytes, uint32_t timeout_ms) {
    if (bytes < 1 || bytes > kMaxBytes) return ESP_ERR_INVALID_SIZE;
    Detector d;
    if (!d.Begin()) return ESP_FAIL;
    Awake(true);
    const int symbols = Symbols(bytes);
    const int64_t start = esp_timer_get_time();
    Onset recent[5] = {};
    int recent_n = 0;
    bool locked = false;
    int64_t last = 0;
    float threshold = 0.0f;
    float soft_ref = 0.0f;
    uint8_t frame[kMaxBytes + 1] = {};
    int got = 0;
    int slips = 0;
    esp_err_t result = ESP_ERR_TIMEOUT;
    while (true) {
        const int64_t now = esp_timer_get_time();
        if (!locked && now - start > static_cast<int64_t>(timeout_ms) * 1000) break;
        if (locked && now - last > 400000) {
            result = ESP_ERR_INVALID_SIZE;   // the frame broke off
            break;
        }
        Onset o;
        if (!d.Step(&o)) continue;
        if (!locked) {
            float strongest = o.peak;
            for (int i = 0; i < recent_n; ++i) strongest = std::max(strongest, recent[i].peak);
            if (o.peak < 0.08f * strongest) continue;
            if (recent_n == 5) {
                std::memmove(recent, recent + 1, sizeof(recent[0]) * 4);
                recent_n = 4;
            }
            recent[recent_n++] = o;
            if (recent_n < 5) continue;
            bool spaced = true;
            for (int i = 1; i < 5; ++i) {
                spaced = spaced && std::llabs(recent[i].t - recent[i - 1].t - kPreambleUs) <= 30000;
            }
            if (!spaced) continue;
            const float strong = (recent[0].peak + recent[1].peak + recent[2].peak + recent[4].peak) / 4.0f;
            const float soft = recent[3].peak;
            threshold = std::sqrt(strong * soft);
            soft_ref = soft;
            locked = true;
            last = recent[4].t;
            std::printf("HC hlink lock strong=%.4f soft=%.4f ratio=%.2f floor=%.4f\n", strong, soft,
                        soft / std::max(strong, 1e-6f), d.floor());
            continue;
        }
        // Ring-down bumps are far weaker than either reference pulse.
        if (o.peak < 0.5f * soft_ref) continue;
        const int64_t interval = o.t - last;
        int level = Level(interval);
        if (level < 0) {
            // Nearest value; counted as a slip.
            ++slips;
            level = 0;
            for (int i = 1; i < 4; ++i) {
                if (std::llabs(interval - kIntervalsUs[i]) < std::llabs(interval - kIntervalsUs[level])) level = i;
            }
        }
        last = o.t;
        const int v = (o.peak < threshold ? 4 : 0) | kLevelToGray[level];
        if (trace) {
            std::printf("HC hlink sym n=%d gap_ms=%lld level=%d peak=%.4f soft=%d\n", got, interval / 1000, level, o.peak,
                        o.peak < threshold);
        }
        for (int k = 0; k < 3; ++k) {
            const int bit = got * 3 + k;
            if (bit < (bytes + 1) * 8 && ((v >> (2 - k)) & 1)) frame[bit / 8] |= static_cast<uint8_t>(0x80 >> (bit % 8));
        }
        if (++got == symbols) {
            const bool ok = Crc8(frame, bytes) == frame[bytes];
            std::memcpy(data, frame, bytes);
            result = ok ? ESP_OK : ESP_ERR_INVALID_CRC;
            break;
        }
    }
    Awake(false);
    d.End();
    std::printf("HC hlink receive result=%s symbols=%d/%d slips=%d ms=%lld\n", esp_err_to_name(result), got, symbols,
                slips, (esp_timer_get_time() - start) / 1000);
    return result;
}

esp_err_t Probe() {
    Awake(true);
    int64_t at = esp_timer_get_time() + 20000;
    auto pulse_at = [&](int64_t gap, bool soft) {
        at += gap;
        WaitUntil(at);
        Pulse(soft);
    };
    for (int i = 0; i < 6; ++i) pulse_at(i ? 160000 : 0, false);
    for (int i = 0; i < 6; ++i) pulse_at(160000, true);
    for (int r = 0; r < 2; ++r) {
        for (int64_t gap : kIntervalsUs) pulse_at(gap, false);
        for (int64_t gap : kIntervalsUs) pulse_at(gap, true);
    }
    Awake(false);
    std::printf("HC hlink probe sent pulses=28\n");
    return ESP_OK;
}

esp_err_t Scope(uint32_t ms) {
    Detector d;
    if (!d.Begin()) return ESP_FAIL;
    Awake(true);
    const int64_t start = esp_timer_get_time();
    int64_t prev = 0;
    int n = 0;
    float window_max = 0.0f;
    int64_t window_at = start;
    while (esp_timer_get_time() - start < static_cast<int64_t>(ms) * 1000) {
        Onset o;
        const bool found = d.Step(&o);
        window_max = std::max(window_max, d.last_energy());
        if (esp_timer_get_time() - window_at > 100000) {
            std::printf("HC hlink energy t_ms=%lld max=%.4f floor=%.4f samples=%d\n", (window_at - start) / 1000,
                        window_max, d.floor(), d.last_count());
            window_at = esp_timer_get_time();
            window_max = 0.0f;
        }
        if (!found) continue;
        std::printf("HC hlink onset n=%d t_ms=%lld gap_ms=%lld peak=%.4f floor=%.4f\n", n++, (o.t - start) / 1000,
                    prev ? (o.t - prev) / 1000 : 0, o.peak, d.floor());
        prev = o.t;
    }
    Awake(false);
    d.End();
    return ESP_OK;
}

}  // namespace hlink
