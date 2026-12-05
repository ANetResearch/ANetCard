#include "power.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <driver/gpio.h>
#include <driver/uart.h>
#include <esp_log.h>
#include <esp_pm.h>
#include <esp_sleep.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "sdkconfig.h"
#include "ui.h"

namespace power {
namespace {

constexpr char kTag[] = "power";
constexpr uint32_t kScanAwakeUs = 5000;
constexpr uint32_t kScanAsleepUs = 30000;
constexpr uint32_t kMotionPeriodUs = 100000;
constexpr float kMotionThresholdG = 0.12f;
constexpr int64_t kMotionSettleUs = 1500000;     // ignore the put-down after the screen turns off
constexpr int kPocketWakes = 3;                  // unconfirmed pick-ups in a row
constexpr int64_t kPocketWindowUs = 120000000;
constexpr int64_t kPocketPauseUs = 180000000;
constexpr uint32_t kCaptureHoldMs = 800;
constexpr int64_t kConsoleAwakeUs = 15000000;

Callbacks callbacks{};
esp_pm_lock_handle_t cpu_lock = nullptr;
esp_pm_lock_handle_t awake_lock = nullptr;
esp_pm_lock_handle_t console_lock = nullptr;
esp_timer_handle_t motion_timer = nullptr;
esp_timer_handle_t console_timer = nullptr;
std::atomic<bool> console_held{false};

bool on = true;
bool backlight_pending = false;
bool diagnostics = false;
std::atomic<int> wake_request{-1};
std::atomic<bool> sleep_request{false};
int64_t last_activity = 0;
int64_t off_since = 0;
uint32_t keep_mask = 0;
const char* keep_owners[8] = {};

// Keys pressed while off are swallowed until their release.
uint32_t swallow = 0;
bool capture_fired = false;

// Motion wake.
float base_x = 0, base_y = 0, base_z = 0;
bool base_valid = false;
int over_count = 0;
bool motion_unconfirmed = false;
int unconfirmed_wakes = 0;
int64_t first_unconfirmed = 0;
int64_t pocket_until = 0;

// Statistics.
int64_t state_since = 0;
int64_t on_us = 0;
int64_t off_us = 0;
uint32_t wakes[6] = {};
uint32_t pocket_pauses = 0;

// Set by the light-sleep exit hook when UART input woke the chip; the bytes
// that woke it are lost, so the console lock is taken here and the host's
// next line arrives with the chip awake.
std::atomic<bool> uart_woke{false};

esp_err_t OnLightSleepExit(int64_t, void*) {
    if (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_UART)) uart_woke.store(true);
    return ESP_OK;
}

void MotionTick(void*) {
    if (uart_woke.exchange(false)) ConsoleActivity();
    const int64_t now = esp_timer_get_time();
    if (on || now - off_since < kMotionSettleUs || now < pocket_until) {
        base_valid = false;
        return;
    }
    float x, y, z;
    if (hw::ImuReadAccel(&x, &y, &z) != ESP_OK) return;
    if (!base_valid) {
        base_x = x, base_y = y, base_z = z;
        base_valid = true;
        over_count = 0;
        return;
    }
    const float dx = x - base_x, dy = y - base_y, dz = z - base_z;
    const float delta = std::sqrt(dx * dx + dy * dy + dz * dz);
    // Slow baseline: a card lying still, or tilted for a long time, re-arms.
    base_x += 0.08f * dx, base_y += 0.08f * dy, base_z += 0.08f * dz;
    over_count = delta > kMotionThresholdG ? over_count + 1 : 0;
    if (over_count >= 2 || delta > 2.5f * kMotionThresholdG) {
        over_count = 0;
        RequestWake(Reason::kMotion);
    }
}

void SetScreen(bool screen_on, Reason reason) {
    const int64_t now = esp_timer_get_time();
    if (on) on_us += now - state_since;
    else off_us += now - state_since;
    state_since = now;
    if (screen_on) {
        esp_pm_lock_acquire(cpu_lock);
        esp_pm_lock_acquire(awake_lock);
        hw::InputSetPollPeriod(kScanAwakeUs);
        hw::ImuLowPowerMode(false);
        hw::DisplaySleep(false);
        on = true;
        backlight_pending = true;
        last_activity = now;
        ++wakes[static_cast<int>(reason)];
        if (callbacks.on_wake) callbacks.on_wake(reason);
        ui::RequestFullRedraw();
        std::printf("HC power wake reason=%s off_ms=%lld\n", ReasonName(reason), (now - off_since) / 1000);
    } else {
        if (callbacks.on_sleep) callbacks.on_sleep();
        hw::DisplaySleep(true);
        hw::ImuLowPowerMode(true);
        hw::InputSetPollPeriod(kScanAsleepUs);
        on = false;
        off_since = now;
        base_valid = false;
        std::printf("HC power sleep\n");
        esp_pm_lock_release(awake_lock);
        esp_pm_lock_release(cpu_lock);
    }
}

bool Tick(int64_t now) {
    const int request = wake_request.exchange(-1);
    if (!on && request >= 0) {
        const auto reason = static_cast<Reason>(request);
        if (reason == Reason::kMotion) {
            motion_unconfirmed = true;
        } else {
            motion_unconfirmed = false;
            unconfirmed_wakes = 0;
        }
        SetScreen(true, reason);
        return true;
    }
    if (!on) return false;
    // PWR B held: silent capture toggle, without waiting for the release.
    static int64_t pwr_b_since = 0;
    if (!diagnostics && (hw::InputKeysDown() & hw::kKeyPwrB) && !(swallow & hw::kKeyPwrB)) {
        if (!pwr_b_since) pwr_b_since = now;
        if (!capture_fired && now - pwr_b_since >= kCaptureHoldMs * 1000LL) {
            capture_fired = true;
            if (callbacks.on_capture_key) callbacks.on_capture_key();
        }
    } else {
        pwr_b_since = 0;
    }
    bool sleep = sleep_request.exchange(false);
    ui::Page* top = ui::TopPage();
    const uint32_t timeout = top ? top->IdleTimeoutMs() : 0;
    if (!sleep && timeout && !keep_mask && ui::Job() != ui::JobState::kRunning &&
        now - last_activity > static_cast<int64_t>(timeout) * 1000) {
        sleep = true;
        if (motion_unconfirmed) {
            // Woken by motion, never touched: probably a pocket or a bag.
            if (unconfirmed_wakes == 0) first_unconfirmed = now;
            if (++unconfirmed_wakes >= kPocketWakes && now - first_unconfirmed < kPocketWindowUs) {
                pocket_until = now + kPocketPauseUs;
                unconfirmed_wakes = 0;
                ++pocket_pauses;
                std::printf("HC power pocket pause_s=%lld\n", kPocketPauseUs / 1000000);
            }
        }
    }
    if (sleep) {
        SetScreen(false, Reason::kBoot);
        return false;
    }
    return true;
}

bool Key(const hw::KeyEvent& event) {
    const int64_t now = esp_timer_get_time();
    if (event.pressed) {
        motion_unconfirmed = false;
        unconfirmed_wakes = 0;
    }
    if (swallow & event.key) {
        if (!event.pressed) {
            swallow &= ~event.key;
            // PWR B pressed in the dark: a hold toggles a silent capture and
            // leaves the screen off; a tap wakes it.
            if (event.key == hw::kKeyPwrB && !on) {
                if (event.held_ms >= kCaptureHoldMs) {
                    if (callbacks.on_capture_key) callbacks.on_capture_key();
                } else {
                    RequestWake(Reason::kKey);
                }
            }
        }
        return true;
    }
    if (!on) {
        if (!event.pressed) return true;
        if (event.key == hw::kKeyPwrB) {
            swallow |= event.key;
            return true;
        }
        if (callbacks.on_key && callbacks.on_key(event, false)) return true;
        swallow |= event.key;
        RequestWake(Reason::kKey);
        return true;
    }
    last_activity = now;
    if (diagnostics) return false;
    if (callbacks.on_key && callbacks.on_key(event, true)) return true;
    if (event.key == hw::kKeyPwrA) {
        if (!event.pressed) RequestSleep();
        return true;
    }
    if (event.key == hw::kKeyPwrB) {
        if (event.pressed) capture_fired = false;
        return true;  // handled by the hold timer in Tick
    }
    return false;
}

void FrameShown() {
    if (backlight_pending) {
        backlight_pending = false;
        hw::DisplayBacklight(true);
    }
}

const ui::PowerHooks hooks = {Tick, Key, FrameShown};

}  // namespace

const char* ReasonName(Reason reason) {
    switch (reason) {
        case Reason::kBoot: return "boot";
        case Reason::kKey: return "key";
        case Reason::kMotion: return "motion";
        case Reason::kNotify: return "notify";
        case Reason::kConsole: return "console";
        case Reason::kTalk: return "talk";
    }
    return "?";
}

void Init(const Callbacks& cb) {
    callbacks = cb;
    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "screen_cpu", &cpu_lock);
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "screen", &awake_lock);
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "console", &console_lock);
    esp_pm_lock_acquire(cpu_lock);
    esp_pm_lock_acquire(awake_lock);
    esp_pm_config_t config{};
    config.max_freq_mhz = 160;
    config.min_freq_mhz = 40;
    config.light_sleep_enable = true;
    const esp_err_t pm = esp_pm_configure(&config);
    // UART RX wakes the chip; the bytes that wake it are lost, so the host
    // sends a newline first (tools/mac/yaka_console.py does).
    const auto port = static_cast<uart_port_t>(CONFIG_ESP_CONSOLE_UART_NUM);
    uart_set_wakeup_threshold(port, 3);
    esp_sleep_enable_uart_wakeup(port);
    // Keep the console pins and the power keys connected in light sleep
    // (CONFIG_PM_SLP_DISABLE_GPIO parks every other pin).
    gpio_sleep_sel_dis(GPIO_NUM_16);   // U0TXD
    gpio_sleep_sel_dis(GPIO_NUM_17);   // U0RXD
    gpio_sleep_sel_dis(GPIO_NUM_22);   // PWR A
    gpio_sleep_sel_dis(GPIO_NUM_5);    // PWR B
    esp_pm_sleep_cbs_register_config_t sleep_cbs{};
    sleep_cbs.exit_cb = OnLightSleepExit;
    esp_pm_light_sleep_register_cbs(&sleep_cbs);
    esp_timer_create_args_t args{};
    args.callback = MotionTick;
    args.dispatch_method = ESP_TIMER_TASK;
    args.name = "motion";
    args.skip_unhandled_events = true;
    esp_timer_create(&args, &motion_timer);
    esp_timer_start_periodic(motion_timer, kMotionPeriodUs);
    esp_timer_create_args_t console_args{};
    console_args.callback = [](void*) {
        if (console_held.exchange(false)) esp_pm_lock_release(console_lock);
    };
    console_args.name = "console_awake";
    esp_timer_create(&console_args, &console_timer);
    hw::InputSetHook(ui::Wake);
    state_since = last_activity = esp_timer_get_time();
    ui::SetPowerHooks(&hooks);
    std::printf("HC power init pm=%s\n", esp_err_to_name(pm));
}

bool ScreenOn() { return on; }

void RequestWake(Reason reason) {
    wake_request.store(static_cast<int>(reason));
    ui::Wake();
}

void RequestSleep() {
    sleep_request.store(true);
    ui::Wake();
}

void KeepAwake(const char* owner, bool keep) {
    int slot = -1;
    for (int i = 0; i < 8; ++i) {
        if (keep_owners[i] && std::strcmp(keep_owners[i], owner) == 0) slot = i;
    }
    if (keep && slot < 0) {
        for (int i = 0; i < 8; ++i) {
            if (!keep_owners[i]) {
                keep_owners[i] = owner;
                keep_mask |= 1u << i;
                break;
            }
        }
    } else if (!keep && slot >= 0) {
        keep_owners[slot] = nullptr;
        keep_mask &= ~(1u << slot);
        // The idle timeout counts from the end of what kept the screen on.
        last_activity = esp_timer_get_time();
    }
}

void SetDiagnostics(bool active) { diagnostics = active; }

void Touch() { last_activity = esp_timer_get_time(); }

void ConsoleActivity() {
    if (!console_held.exchange(true)) esp_pm_lock_acquire(console_lock);
    esp_timer_stop(console_timer);
    esp_timer_start_once(console_timer, kConsoleAwakeUs);
}

void PrintStats() {
    // Stack headroom of every task, for sizing.
    const UBaseType_t capacity = uxTaskGetNumberOfTasks() + 4;
    auto* table = static_cast<TaskStatus_t*>(malloc(capacity * sizeof(TaskStatus_t)));
    if (table) {
        const UBaseType_t count = uxTaskGetSystemState(table, capacity, nullptr);
        for (UBaseType_t i = 0; i < count; ++i) {
            std::printf("HC task_stack name=%s free_min=%u\n", table[i].pcTaskName,
                        static_cast<unsigned>(table[i].usStackHighWaterMark));
        }
        free(table);
    }
    const int64_t now = esp_timer_get_time();
    const int64_t on_total = on_us + (on ? now - state_since : 0);
    const int64_t off_total = off_us + (on ? 0 : now - state_since);
    std::printf("HC power state=%s on_s=%lld off_s=%lld off_share=%.1f wakes key=%lu motion=%lu notify=%lu console=%lu "
                "talk=%lu pocket_pauses=%lu\n",
                on ? "on" : "off", on_total / 1000000, off_total / 1000000,
                100.0 * off_total / (on_total + off_total + 1), static_cast<unsigned long>(wakes[1]),
                static_cast<unsigned long>(wakes[2]), static_cast<unsigned long>(wakes[3]),
                static_cast<unsigned long>(wakes[4]), static_cast<unsigned long>(wakes[5]),
                static_cast<unsigned long>(pocket_pauses));
    esp_pm_dump_locks(stdout);
}

}  // namespace power
