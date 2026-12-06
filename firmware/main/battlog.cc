#include "battlog.h"

#include <algorithm>
#include <cstdio>
#include <ctime>

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#include "hw.h"
#include "power.h"

namespace battlog {
namespace {

constexpr char kNamespace[] = "battlog";
// NVS is small (24 KB, shared with pairing keys and settings), so samples are
// grouped: one blob per day of up to 24 samples, eight days in a ring.
constexpr int kDays = 8;
constexpr int kPerDay = 24;

// One sample. `t` is Unix time when the clock is set, else minutes since boot
// with the top bit set.
struct Entry {
    uint32_t t;
    uint16_t mv;
    uint16_t on_s;    // screen-on seconds since the previous sample
    uint16_t wakes;   // screen wakes since the previous sample
    uint8_t flags;    // bit 0: clock valid; bit 1: screen on when sampled
    uint8_t reserved;
};
static_assert(sizeof(Entry) == 12);

void DayKey(uint16_t day, char* key, size_t size) { std::snprintf(key, size, "d%u", static_cast<unsigned>(day % kDays)); }

void Store(const Entry& e) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    uint16_t day = 0, days = 0;   // current day number, days held (<= kDays)
    nvs_get_u16(h, "day", &day);
    nvs_get_u16(h, "days", &days);
    Entry entries[kPerDay];
    char key[8];
    DayKey(day, key, sizeof(key));
    size_t size = sizeof(entries);
    if (days == 0 || nvs_get_blob(h, key, entries, &size) != ESP_OK) size = 0;
    int n = static_cast<int>(size / sizeof(Entry));
    if (n >= kPerDay) {
        ++day;
        DayKey(day, key, sizeof(key));
        n = 0;
    }
    if (n == 0 && days < kDays) ++days;
    if (days == 0) days = 1;
    entries[n++] = e;
    nvs_set_blob(h, key, entries, n * sizeof(Entry));
    nvs_set_u16(h, "day", day);
    nvs_set_u16(h, "days", days);
    nvs_commit(h);
    nvs_close(h);
}

int64_t next_sample = 60 * 1000000LL;   // first sample a minute after boot
int64_t last_on = 0;
uint32_t last_wakes = 0;

void Sample() {
    Entry e{};
    int adc = 0, mv = 0;
    if (hw::BatteryRead(&adc, &mv) != ESP_OK) mv = 0;
    const bool clock = hw::TimeValid();
    e.t = clock ? static_cast<uint32_t>(time(nullptr))
                : (0x80000000u | static_cast<uint32_t>(esp_timer_get_time() / 60000000));
    e.mv = static_cast<uint16_t>(mv);
    const int64_t on = power::OnMicros();
    const uint32_t wakes = power::WakeCount();
    e.on_s = static_cast<uint16_t>(std::min<int64_t>((on - last_on) / 1000000, 65535));
    e.wakes = static_cast<uint16_t>(std::min<uint32_t>(wakes - last_wakes, 65535));
    e.flags = (clock ? 1 : 0) | (power::ScreenOn() ? 2 : 0);
    last_on = on;
    last_wakes = wakes;
    Store(e);
    std::printf("HC battlog sample mv=%d pct=%d on_s=%u wakes=%u\n", mv, hw::BatteryPercentEstimate(mv),
                static_cast<unsigned>(e.on_s), static_cast<unsigned>(e.wakes));
}

}  // namespace

void Start() {
    last_on = power::OnMicros();
    last_wakes = power::WakeCount();
}

// Called from the UI loop (at least every 500 ms, screen on or off): one
// sample per hour costs no task stack of its own.
void Poll() {
    const int64_t now = esp_timer_get_time();
    if (now < next_sample) return;
    next_sample = now + 3600 * 1000000LL;
    Sample();
}

void Print() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) {
        std::printf("HC battlog count=0\n");
        return;
    }
    uint16_t day = 0, days = 0;
    nvs_get_u16(h, "day", &day);
    nvs_get_u16(h, "days", &days);
    int total = 0;
    for (int d = days - 1; d >= 0; --d) {
        char key[8];
        DayKey(static_cast<uint16_t>(day - d), key, sizeof(key));
        Entry entries[kPerDay];
        size_t size = sizeof(entries);
        if (nvs_get_blob(h, key, entries, &size) != ESP_OK) continue;
        for (size_t i = 0; i < size / sizeof(Entry); ++i, ++total) {
            const Entry& e = entries[i];
            char when[24];
            if (e.flags & 1) {
                const time_t t = e.t;
                struct tm tm;
                localtime_r(&t, &tm);
                std::strftime(when, sizeof(when), "%m-%d %H:%M", &tm);
            } else {
                std::snprintf(when, sizeof(when), "boot+%lum", static_cast<unsigned long>(e.t & 0x7fffffffu));
            }
            std::printf("HC battlog %s mv=%u pct=%d on_s=%u wakes=%u\n", when, static_cast<unsigned>(e.mv),
                        hw::BatteryPercentEstimate(e.mv), static_cast<unsigned>(e.on_s), static_cast<unsigned>(e.wakes));
        }
    }
    std::printf("HC battlog count=%d\n", total);
    nvs_close(h);
}

void Clear() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_erase_all(h);   // also removes the per-sample keys of the first layout
    nvs_commit(h);
    nvs_close(h);
    std::printf("HC battlog cleared\n");
}

}  // namespace battlog
