// Standby levels; see standby.h.
#include "standby.h"

#include <atomic>
#include <cstdio>
#include <ctime>

#include "config.h"
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_attr.h>
#include <esp_sleep.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#include "alarm.h"
#include "anode.h"
#include "cardsync.h"
#include "diag.h"
#include "hero.h"
#include "hw.h"
#include "nearby.h"
#include "i18n.h"
#include "ota.h"
#include "portal.h"
#include "power.h"
#include "voice.h"

namespace standby {
namespace {

constexpr int64_t kEnterAfterUs = 60 * 1000000LL;    // screen off this long first
constexpr int64_t kDarkGraceUs = 5 * 1000000LL;      // a timed wake sleeps again this soon after its work
constexpr int64_t kCheckLimitUs = 90 * 1000000LL;    // the longest a message check stays up
constexpr uint32_t kCheckPeriodS = 30 * 60;
constexpr uint32_t kAlarmLeadS = 90;      // woken this early for an alarm (start, clock, then the minute)
constexpr uint32_t kAlarmGuardS = 150;    // an alarm this close keeps the card up in light sleep
constexpr uint64_t kWakeKeys = YAKA_WAKE_KEYS;   // the keys on low-power pins
constexpr char kNamespace[] = "standby";

// What the last deep sleep planned to wake for (a Boot value).
RTC_DATA_ATTR uint8_t planned;
RTC_DATA_ATTR uint32_t sleeps;
// Console "standby test <s>": the next sleep's check period (tests), once.
RTC_DATA_ATTR uint32_t test_period_s;

Level level = Level::kStandard;
Boot boot = Boot::kPowerOn;
std::atomic<bool> dark{false};
int64_t off_since = 0;
int64_t work_done_at = 0;
int cycles_at_boot = -1;

const char* BootName(Boot b) {
    switch (b) {
        case Boot::kPowerOn: return "power_on";
        case Boot::kKey: return "key";
        case Boot::kAlarm: return "alarm";
        case Boot::kCheck: return "check";
    }
    return "?";
}

// Nothing the card is doing would be cut short by deep sleep.
bool Idle() {
    const voice::Status v = voice::Get();
    return v.mode == voice::Mode::kIdle && !v.busy && !v.replying && !ota::Active() && !portal::Busy() &&
           !anode::Busy() && !anode::Waiting() && !cardsync::Busy() && !alarms::Ringing() && !nearby::Busy();
}

// A message check has fetched what there is (or cannot).
bool CheckFinished(int64_t now) {
    if (now > kCheckLimitUs) return true;
    if (!hw::NetHasCredentials()) return true;
    const anode::Status a = anode::Get();
    if (!a.registered) return true;
    if (cycles_at_boot < 0) cycles_at_boot = a.cycles;
    return a.cycles > cycles_at_boot && !anode::Busy();
}

void Enter(uint32_t due, uint32_t now_s) {
    uint64_t sleep_s = 0;
    Boot why = Boot::kKey;
    if (due) {
        const uint32_t at = due > kAlarmLeadS ? due - kAlarmLeadS : due;
        sleep_s = at > now_s ? at - now_s : 1;
        why = Boot::kAlarm;
    }
    const uint32_t period = test_period_s ? test_period_s : kCheckPeriodS;
    test_period_s = 0;
    if (level == Level::kLong && (!sleep_s || sleep_s > period)) {
        sleep_s = period;
        why = Boot::kCheck;
    }
    planned = static_cast<uint8_t>(why);
    ++sleeps;
    std::printf("HC standby sleep level=%d wake_in_s=%llu for=%s sleeps=%lu\n", static_cast<int>(level),
                static_cast<unsigned long long>(sleep_s), sleep_s ? BootName(why) : "key_only",
                static_cast<unsigned long>(sleeps));
    diag::Flush();
    std::fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(50));   // the line above leaves the UART
    esp_wifi_stop();
    hw::PrepareDeepSleep();
    // Automatic light sleep leaves the timer armed as a wake source; a deep
    // sleep for the key only must disarm it, or the card wakes at once.
    if (sleep_s) esp_sleep_enable_timer_wakeup(sleep_s * 1000000ULL);
    else esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
    esp_sleep_enable_ext1_wakeup_io(kWakeKeys, ESP_EXT1_WAKEUP_ANY_LOW);
    for (int i = 0; i < 22; ++i) {
        if (!(kWakeKeys >> i & 1)) continue;
        rtc_gpio_pullup_en(static_cast<gpio_num_t>(i));
        rtc_gpio_pulldown_dis(static_cast<gpio_num_t>(i));
    }
    esp_deep_sleep_start();
}

}  // namespace

void Init() {
    const uint32_t causes = esp_sleep_get_wakeup_causes();
    if (causes & BIT(ESP_SLEEP_WAKEUP_TIMER)) {
        boot = planned == static_cast<uint8_t>(Boot::kCheck) ? Boot::kCheck : Boot::kAlarm;
    } else if (causes & (BIT(ESP_SLEEP_WAKEUP_EXT1) | BIT(ESP_SLEEP_WAKEUP_GPIO))) {
        boot = Boot::kKey;
    } else {
        boot = Boot::kPowerOn;
    }
    planned = 0;
    dark = boot == Boot::kAlarm || boot == Boot::kCheck;
    // Pins held through deep sleep return to the drivers; the wake key is a
    // digital input again.
    hw::ReleaseDeepSleepHolds();
    if (boot != Boot::kPowerOn) for (int i = 0; i < 22; ++i) if (kWakeKeys >> i & 1) rtc_gpio_deinit(static_cast<gpio_num_t>(i));
    std::printf("HC standby boot=%s dark=%d sleeps=%lu\n", BootName(boot), dark.load(), static_cast<unsigned long>(sleeps));
}

void Load() {
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "level", &v);
        nvs_close(h);
    }
    level = v <= static_cast<uint8_t>(Level::kUltra) ? static_cast<Level>(v) : Level::kStandard;
    // A message check fetches at once rather than after the usual settling time.
    if (boot == Boot::kCheck) anode::Kick();
}

Boot BootReason() { return boot; }
bool Dark() { return dark.load(); }
Level Get() { return level; }

void Set(Level l) {
    level = l;
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "level", static_cast<uint8_t>(l));
        nvs_commit(h);
        nvs_close(h);
    }
    std::printf("HC standby level=%d\n", static_cast<int>(l));
}

const char* Name(Level l) {
    static constexpr hero::Word kNames[] = {{"Standard", "标准"}, {"Long", "长待机"}, {"Ultra-long", "超长待机"}};
    return hero::Pick(kNames[static_cast<int>(l)]);
}

bool NetworkAllowed() { return !(dark.load() && level == Level::kUltra); }

void Woken() {
    if (dark.exchange(false)) std::printf("HC standby lit\n");
    off_since = 0;
    work_done_at = 0;
}

void Tick(int64_t now) {
    if (power::ScreenOn()) {
        off_since = 0;
        work_done_at = 0;
        return;
    }
    if (!off_since) off_since = now;
    if (level == Level::kStandard) return;
    if (!Idle()) {
        work_done_at = 0;
        return;
    }
    const bool clock = hw::TimeValid();
    const uint32_t now_s = clock ? static_cast<uint32_t>(time(nullptr)) : 0;
    const uint32_t due = clock ? alarms::NextDue(now_s) : 0;
    if (due && due <= now_s + kAlarmGuardS) return;   // stay up for it
    if (dark.load()) {
        if (boot == Boot::kCheck && level == Level::kLong && !CheckFinished(now)) return;
        if (!work_done_at) work_done_at = now;
        if (now - work_done_at < kDarkGraceUs) return;
    } else if (now - off_since < kEnterAfterUs) {
        return;
    }
    Enter(due, now_s);
}

void SleepNow() {
    if (!Idle()) {
        std::printf("HC standby busy\n");
        return;
    }
    const bool clock = hw::TimeValid();
    const uint32_t now_s = clock ? static_cast<uint32_t>(time(nullptr)) : 0;
    Enter(clock ? alarms::NextDue(now_s) : 0, now_s);
}

void TestPeriod(uint32_t seconds) { test_period_s = seconds; }

void PrintStatus() {
    const bool clock = hw::TimeValid();
    const uint32_t now_s = clock ? static_cast<uint32_t>(time(nullptr)) : 0;
    const uint32_t due = clock ? alarms::NextDue(now_s) : 0;
    std::printf("HC standby level=%d boot=%s dark=%d idle=%d screen=%d off_s=%lld next_due_in_s=%ld sleeps=%lu\n",
                static_cast<int>(level), BootName(boot), dark.load(), Idle(), power::ScreenOn(),
                off_since ? (esp_timer_get_time() - off_since) / 1000000 : 0LL, due ? static_cast<long>(due - now_s) : -1L,
                static_cast<unsigned long>(sleeps));
}

}  // namespace standby
