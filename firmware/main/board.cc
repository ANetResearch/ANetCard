// Board bring-up, I2C, motor, battery and key input.
#include "hw.h"
#include "hw_internal.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_sleep.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "config.h"
#include "hi_yaka_adc.h"
#include "hi_yaka_pca9557.h"

namespace hw {
namespace {

constexpr char kTag[] = "board";
constexpr uint32_t kMotorPulseLimitMs = 120;

i2c_master_bus_handle_t bus = nullptr;
HiYaKaPca9557* expander = nullptr;
HiYaKaAdc adc;
bool adc_ready = false;
esp_timer_handle_t motor_timer = nullptr;

// D-pad resistor ladder on ADC1_CH4, thresholds validated by HiYaKa mGBA v0.2.0.
constexpr std::array<int, 6> kAdcUpperMv = {41, 133, 255, 402, 599, 1100};
constexpr std::array<uint32_t, 6> kAdcKeys = {kKeyUp, kKeyLeft, kKeyDown, kKeyRight, kKeyActA, kKeyActB};

QueueHandle_t key_queue = nullptr;
esp_timer_handle_t key_timer = nullptr;
std::atomic<uint32_t> keys_down{0};
std::atomic<int> dpad_mv{-1};
uint32_t candidate = 0;
unsigned stable_samples = 0;
uint32_t stable = 0;
std::array<int64_t, 8> pressed_at{};
InputHook input_hook = nullptr;
uint32_t poll_period_us = 5000;
std::atomic<bool> swap_keys{false};

// Product layout: PWR A and PWR B take the roles of A and B and the reverse.
uint32_t Swap(uint32_t keys) {
    constexpr uint32_t kPairs = kKeyPwrA | kKeyPwrB | kKeyActA | kKeyActB;
    uint32_t out = keys & ~kPairs;
    if (keys & kKeyPwrA) out |= kKeyActA;
    if (keys & kKeyActA) out |= kKeyPwrA;
    if (keys & kKeyPwrB) out |= kKeyActB;
    if (keys & kKeyActB) out |= kKeyPwrB;
    return out;
}

void PostEvent(uint32_t key, bool pressed, uint32_t held_ms, bool injected = false) {
    if (key_queue == nullptr) return;
    KeyEvent event{key, pressed, held_ms, injected};
    xQueueSend(key_queue, &event, 0);
    if (input_hook) input_hook();
}

void PollKeys(void*) {
    int millivolts = -1;
    uint32_t keys = (gpio_get_level(YAKA_KEY_A_GPIO) == 0 ? static_cast<uint32_t>(kKeyPwrA) : 0u) |
                    (gpio_get_level(YAKA_KEY_B_GPIO) == 0 ? static_cast<uint32_t>(kKeyPwrB) : 0u);
    if (adc_ready && adc.ReadMillivolts(YAKA_DPAD_ADC_CHANNEL, &millivolts) == ESP_OK && millivolts >= 0) {
        for (size_t i = 0; i < kAdcUpperMv.size(); ++i) {
            if (millivolts <= kAdcUpperMv[i]) {
                keys |= kAdcKeys[i];
                break;
            }
        }
    }
    dpad_mv.store(millivolts, std::memory_order_relaxed);
    if (swap_keys.load(std::memory_order_relaxed)) keys = Swap(keys);
    if (keys != candidate) {
        candidate = keys;
        stable_samples = 1;
        return;
    }
    if (stable_samples < 3) ++stable_samples;
    if (stable_samples != 3 || keys == stable) return;
    const uint32_t changed = keys ^ stable;
    const int64_t now = esp_timer_get_time();
    for (int bit = 0; bit < 8; ++bit) {
        const uint32_t key = 1u << bit;
        if (!(changed & key)) continue;
        if (keys & key) {
            pressed_at[bit] = now;
            PostEvent(key, true, 0);
        } else {
            PostEvent(key, false, static_cast<uint32_t>((now - pressed_at[bit]) / 1000));
        }
    }
    stable = keys;
    keys_down.store(keys, std::memory_order_relaxed);
}

}  // namespace

HiYaKaPca9557* internal::Expander() { return expander; }

// ------------------------------------------------------------ bus lock ----
// The PN532 holds SCL low if another device is addressed while it waits as an
// emulated tag, and only a power cycle releases it (the board has no PN532
// reset). NFC sessions therefore take the bus for their whole length; every
// other driver takes the same lock around each transaction.
SemaphoreHandle_t i2c_lock = nullptr;
std::atomic<bool> nfc_holds_bus{false};

bool I2cLock(uint32_t timeout_ms) {
    if (!i2c_lock) return true;
    return xSemaphoreTakeRecursive(i2c_lock, timeout_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}
void I2cUnlock() {
    if (i2c_lock) xSemaphoreGiveRecursive(i2c_lock);
}
void I2cNfcSession(bool active) { nfc_holds_bus = active; }

std::atomic<int> i2c_errors_in_row{0};
std::atomic<uint32_t> i2c_recoveries{0};
std::atomic<int64_t> i2c_recovered_at{0};

void I2cResult(esp_err_t result) {
    if (result == ESP_OK) {
        i2c_errors_in_row = 0;
        return;
    }
    if (result != ESP_ERR_TIMEOUT && result != ESP_ERR_INVALID_STATE && result != ESP_FAIL) return;
    const int errors = ++i2c_errors_in_row;
    const int64_t now = esp_timer_get_time();
    if (errors < 3 || now - i2c_recovered_at.load() < 1000000 || !bus) return;
    // Nine clocks and a stop release a device that holds SDA in the middle of a byte.
    if (!I2cLock(50)) return;
    const int sda = gpio_get_level(static_cast<gpio_num_t>(YAKA_I2C_SDA_GPIO));
    const int scl = gpio_get_level(static_cast<gpio_num_t>(YAKA_I2C_SCL_GPIO));
    const esp_err_t reset = i2c_master_bus_reset(bus);
    I2cUnlock();
    i2c_recovered_at = now;
    i2c_errors_in_row = 0;
    ++i2c_recoveries;
    std::printf("HC i2c recover errors=%d last=%s sda=%d scl=%d reset=%s\n", errors, esp_err_to_name(result), sda, scl,
                esp_err_to_name(reset));
}

uint32_t I2cRecoveries() { return i2c_recoveries.load(); }
bool I2cNfcActive() { return nfc_holds_bus.load(); }

// Pins that float in deep sleep and would wake something: the LED data
// lines (a WS2812 latches noise) and the amplifier enable.
constexpr gpio_num_t kHeldInSleep[] = {YAKA_STATUS_RGB_GPIO, YAKA_LED_ARRAY_GPIO,
                                       static_cast<gpio_num_t>(YAKA_AUDIO_PA_ENABLE_GPIO)};

void PrepareDeepSleep() {
    LedsOff();
    vTaskDelay(pdMS_TO_TICKS(5));
    AudioPower(false);
    ImuSuspend();
    DisplayBacklight(false);
    DisplaySleep(true);
    for (gpio_num_t pin : kHeldInSleep) {
        gpio_reset_pin(pin);
        gpio_set_direction(pin, GPIO_MODE_OUTPUT);
        gpio_set_level(pin, 0);
        gpio_hold_en(pin);
    }
}

void ReleaseDeepSleepHolds() {
    for (gpio_num_t pin : kHeldInSleep) gpio_hold_dis(pin);
}

esp_err_t BoardInit() {
    // The amplifier enable is active high; keep it off until audio is stable.
    gpio_set_level(static_cast<gpio_num_t>(YAKA_AUDIO_PA_ENABLE_GPIO), 0);
    gpio_set_direction(static_cast<gpio_num_t>(YAKA_AUDIO_PA_ENABLE_GPIO), GPIO_MODE_OUTPUT);

    if (!i2c_lock) i2c_lock = xSemaphoreCreateRecursiveMutex();
    // A bus already held low at boot is the PN532 (see the bus lock above).
    gpio_set_direction(YAKA_I2C_SCL_GPIO, GPIO_MODE_INPUT);
    if (gpio_get_level(YAKA_I2C_SCL_GPIO) == 0) {
        std::printf("HC i2c stuck scl=0: the NFC controller holds the bus; remove all power to recover\n");
    }
    i2c_master_bus_config_t config{};
    config.i2c_port = YAKA_I2C_PORT;
    config.sda_io_num = YAKA_I2C_SDA_GPIO;
    config.scl_io_num = YAKA_I2C_SCL_GPIO;
    config.clk_source = I2C_CLK_SRC_DEFAULT;
    config.glitch_ignore_cnt = 7;
    esp_err_t result = i2c_new_master_bus(&config, &bus);
    if (result != ESP_OK) return result;

    expander = new HiYaKaPca9557(bus);
    result = expander->InitializeSafe();
    if (result != ESP_OK) {
        ESP_LOGE(kTag, "PCA9557 safe state failed: %s", esp_err_to_name(result));
        return result;
    }

    esp_timer_create_args_t timer{};
    timer.callback = [](void*) {
        if (expander) expander->SetOutputBit(YAKA_PCA9557_MOTOR_BIT, false);
    };
    timer.dispatch_method = ESP_TIMER_TASK;
    timer.name = "motor_off";
    result = esp_timer_create(&timer, &motor_timer);
    if (result != ESP_OK) return result;

    adc_ready = adc.Initialize() == ESP_OK;
    return ESP_OK;
}

i2c_master_bus_handle_t I2cBus() { return bus; }

bool I2cPresent(uint8_t address) {
    return bus != nullptr && i2c_master_probe(bus, address, 50) == ESP_OK;
}

esp_err_t I2cReadRegister(uint8_t address, uint8_t reg, uint8_t* value) {
    if (bus == nullptr) return ESP_ERR_INVALID_STATE;
    i2c_device_config_t config{};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = address;
    config.scl_speed_hz = YAKA_I2C_FREQUENCY_HZ;
    i2c_master_dev_handle_t device = nullptr;
    esp_err_t result = i2c_master_bus_add_device(bus, &config, &device);
    if (result != ESP_OK) return result;
    if (I2cLock(500)) {
        result = i2c_master_transmit_receive(device, &reg, 1, value, 1, 50);
        I2cUnlock();
    } else {
        result = ESP_ERR_TIMEOUT;
    }
    i2c_master_bus_rm_device(device);
    return result;
}

int ProbeI2cDevices(I2cDevice out[5]) {
    const I2cDevice devices[5] = {
        {"ES8311", YAKA_ES8311_I2C_ADDRESS, false},
        {"PCA9557", YAKA_PCA9557_I2C_ADDRESS, false},
        {"PN532", YAKA_PN532_I2C_ADDRESS, false},
        {"ES7210", YAKA_ES7210_I2C_ADDRESS, false},
        {"QMI8658A", YAKA_QMI8658A_I2C_ADDRESS, false},
    };
    int present = 0;
    for (int i = 0; i < 5; ++i) {
        out[i] = devices[i];
        out[i].present = I2cPresent(devices[i].address);
        // PN532 sleeps between commands and may miss the first probe.
        if (!out[i].present && devices[i].address == YAKA_PN532_I2C_ADDRESS) {
            vTaskDelay(pdMS_TO_TICKS(5));
            out[i].present = I2cPresent(devices[i].address);
        }
        present += out[i].present;
    }
    return present;
}

void InputSetSwap(bool swap) { swap_keys.store(swap, std::memory_order_relaxed); }
bool InputSwapped() { return swap_keys.load(std::memory_order_relaxed); }

esp_err_t MotorDrive(bool on) {
    if (expander == nullptr) return ESP_ERR_INVALID_STATE;
    if (!on && motor_timer) esp_timer_stop(motor_timer);   // a pending pulse end is moot
    return expander->SetOutputBit(YAKA_PCA9557_MOTOR_BIT, on);
}

esp_err_t MotorPulse(uint32_t milliseconds) {
    if (expander == nullptr || motor_timer == nullptr) return ESP_ERR_INVALID_STATE;
    milliseconds = std::min(milliseconds, kMotorPulseLimitMs);
    esp_timer_stop(motor_timer);
    esp_err_t result = expander->SetOutputBit(YAKA_PCA9557_MOTOR_BIT, true);
    if (result != ESP_OK) return result;
    return esp_timer_start_once(motor_timer, milliseconds * 1000u);
}

esp_err_t BatteryRead(int* adc_mv, int* battery_mv) {
    if (!adc_ready) return ESP_ERR_INVALID_STATE;
    int total = 0;
    constexpr int kSamples = 16;
    for (int i = 0; i < kSamples; ++i) {
        int mv = 0;
        esp_err_t result = adc.ReadMillivolts(YAKA_BATTERY_ADC_CHANNEL, &mv);
        if (result != ESP_OK) return result;
        total += mv;
    }
    const int mv = total / kSamples;
    if (adc_mv) *adc_mv = mv;
    // BAT+ -> 1 MOhm / 2 MOhm divider: the pin sees 2/3 of the cell voltage.
    if (battery_mv) *battery_mv = mv * 3 / 2;
    return ESP_OK;
}

int BatteryPercentEstimate(int battery_mv) {
    // Open-circuit Li-ion curve; an estimate only (no charger telemetry on this board).
    static constexpr std::array<std::pair<int, int>, 10> kCurve = {{
        {3400, 0}, {3550, 10}, {3650, 20}, {3700, 30}, {3750, 40},
        {3800, 50}, {3900, 65}, {4000, 80}, {4100, 90}, {4200, 100},
    }};
    if (battery_mv <= kCurve.front().first) return 0;
    if (battery_mv >= kCurve.back().first) return 100;
    for (size_t i = 1; i < kCurve.size(); ++i) {
        if (battery_mv <= kCurve[i].first) {
            const auto [v0, p0] = kCurve[i - 1];
            const auto [v1, p1] = kCurve[i];
            return p0 + (battery_mv - v0) * (p1 - p0) / (v1 - v0);
        }
    }
    return 100;
}

esp_err_t InputInit() {
    key_queue = xQueueCreate(32, sizeof(KeyEvent));
    if (key_queue == nullptr) return ESP_ERR_NO_MEM;
    gpio_config_t config{};
    config.pin_bit_mask = (1ULL << YAKA_KEY_A_GPIO) | (1ULL << YAKA_KEY_B_GPIO);
    config.mode = GPIO_MODE_INPUT;
    config.pull_up_en = GPIO_PULLUP_ENABLE;
    esp_err_t result = gpio_config(&config);
    if (result != ESP_OK) return result;
    esp_timer_create_args_t timer{};
    timer.callback = PollKeys;
    timer.dispatch_method = ESP_TIMER_TASK;
    timer.name = "keys";
    timer.skip_unhandled_events = true;
    result = esp_timer_create(&timer, &key_timer);
    if (result != ESP_OK) return result;
    // The side keys are direct GPIOs and wake the chip from light sleep at once;
    // the ladder keys are seen at the next scan.
    gpio_wakeup_enable(YAKA_KEY_A_GPIO, GPIO_INTR_LOW_LEVEL);
    gpio_wakeup_enable(YAKA_KEY_B_GPIO, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    return esp_timer_start_periodic(key_timer, poll_period_us);
}

void InputSetHook(InputHook hook) { input_hook = hook; }

esp_err_t InputSetPollPeriod(uint32_t period_us) {
    if (key_timer == nullptr) return ESP_ERR_INVALID_STATE;
    if (period_us == poll_period_us) return ESP_OK;
    poll_period_us = period_us;
    esp_timer_stop(key_timer);
    return esp_timer_start_periodic(key_timer, period_us);
}

bool InputNextEvent(KeyEvent* event, uint32_t timeout_ms) {
    if (key_queue == nullptr) return false;
    return xQueueReceive(key_queue, event, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

std::atomic<uint32_t> simulated_down{0};   // console "hold": keys held as if by hand
uint32_t InputKeysDown() { return keys_down.load(std::memory_order_relaxed) | simulated_down.load(); }
int InputDpadMillivolts() { return dpad_mv.load(std::memory_order_relaxed); }

void InputInject(uint32_t key) {
    PostEvent(key, true, 0, true);
    PostEvent(key, false, 80, true);
}

void InputSimulate(uint32_t key) {
    // As if pressed by hand: the gesture layer sees it (InputInject bypasses it).
    PostEvent(key, true, 0, false);
    PostEvent(key, false, 80, false);
}

void InputSimulateEdge(uint32_t key, bool pressed, uint32_t held_ms) {
    if (pressed) simulated_down.fetch_or(key);
    else simulated_down.fetch_and(~key);
    PostEvent(key, pressed, held_ms, false);
}

void InputFlush() {
    if (key_queue) xQueueReset(key_queue);
}

const char* KeyName(uint32_t key) {
    switch (key) {
        case kKeyPwrA: return "PWR_A";
        case kKeyPwrB: return "PWR_B";
        case kKeyActA: return "A";
        case kKeyActB: return "B";
        case kKeyUp: return "UP";
        case kKeyDown: return "DOWN";
        case kKeyLeft: return "LEFT";
        case kKeyRight: return "RIGHT";
        default: return "?";
    }
}

bool UartRxHigh() { return gpio_get_level(GPIO_NUM_17) != 0; }

}  // namespace hw

// Hooks for the vendored drivers (weak no-op defaults live in those components).
extern "C" bool anet_i2c_lock(uint32_t timeout_ms) {
    // While NFC holds the bus other drivers fail fast instead of blocking their task.
    return hw::I2cLock(hw::I2cNfcActive() ? 0 : timeout_ms);
}
extern "C" void anet_i2c_unlock(void) { hw::I2cUnlock(); }
extern "C" void anet_i2c_result(esp_err_t result) { hw::I2cResult(result); }
