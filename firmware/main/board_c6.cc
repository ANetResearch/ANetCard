// The HiYaKa ESP32-C6 board: ladder keys on the ADC, motor and backlight on the expander.
#include "config.h"
#if CONFIG_ANETCARD_BOARD_C6
#include "hw.h"
#include "hw_internal.h"

#include <array>

#include <esp_sleep.h>

#include "hi_yaka_adc.h"
#include "hi_yaka_pca9557.h"

namespace hw::internal {
namespace {

HiYaKaAdc adc;
bool adc_ready = false;

// D-pad resistor ladder on ADC1_CH4, thresholds validated by HiYaKa mGBA v0.2.0.
constexpr std::array<int, 6> kAdcUpperMv = {41, 133, 255, 402, 599, 1100};
constexpr std::array<uint32_t, 6> kAdcKeys = {kKeyUp, kKeyLeft, kKeyDown, kKeyRight, kKeyActA, kKeyActB};
// Pins that float in deep sleep and would wake something: the LED data
// lines (a WS2812 latches noise) and the amplifier enable.
constexpr gpio_num_t kHeldInSleep[] = {YAKA_STATUS_RGB_GPIO, YAKA_LED_ARRAY_GPIO, YAKA_AUDIO_PA_ENABLE_GPIO};

}  // namespace

void PinsSafe() {
    // The amplifier enable is active high; keep it off until audio is stable.
    gpio_set_level(YAKA_AUDIO_PA_ENABLE_GPIO, 0);
    gpio_set_direction(YAKA_AUDIO_PA_ENABLE_GPIO, GPIO_MODE_OUTPUT);
}

esp_err_t PortsInit(i2c_master_bus_handle_t) {
    adc_ready = adc.Initialize() == ESP_OK;
    return ESP_OK;
}

esp_err_t KeysInit() {
    gpio_config_t config{};
    config.pin_bit_mask = (1ULL << YAKA_KEY_A_GPIO) | (1ULL << YAKA_KEY_B_GPIO);
    config.mode = GPIO_MODE_INPUT;
    config.pull_up_en = GPIO_PULLUP_ENABLE;
    const esp_err_t result = gpio_config(&config);
    if (result != ESP_OK) return result;
    // The side keys are direct GPIOs and wake the chip from light sleep at once;
    // the ladder keys are seen at the next scan.
    gpio_wakeup_enable(YAKA_KEY_A_GPIO, GPIO_INTR_LOW_LEVEL);
    gpio_wakeup_enable(YAKA_KEY_B_GPIO, GPIO_INTR_LOW_LEVEL);
    return esp_sleep_enable_gpio_wakeup();
}

uint32_t KeysRead(int* ladder_mv) {
    uint32_t keys = (gpio_get_level(YAKA_KEY_A_GPIO) == 0 ? static_cast<uint32_t>(kKeyPwrA) : 0u) |
                    (gpio_get_level(YAKA_KEY_B_GPIO) == 0 ? static_cast<uint32_t>(kKeyPwrB) : 0u);
    if (adc_ready && adc.ReadMillivolts(YAKA_DPAD_ADC_CHANNEL, ladder_mv) == ESP_OK && *ladder_mv >= 0) {
        for (size_t i = 0; i < kAdcUpperMv.size(); ++i) {
            if (*ladder_mv <= kAdcUpperMv[i]) {
                keys |= kAdcKeys[i];
                break;
            }
        }
    }
    return keys;
}

void Amplifier(bool on) { gpio_set_level(YAKA_AUDIO_PA_ENABLE_GPIO, on); }
esp_err_t Backlight(bool on) { return Expander() ? Expander()->SetOutputBit(YAKA_PCA9557_LCD_BL_BIT, on) : ESP_ERR_INVALID_STATE; }
esp_err_t Motor(bool on) { return Expander() ? Expander()->SetOutputBit(YAKA_PCA9557_MOTOR_BIT, on) : ESP_ERR_INVALID_STATE; }
esp_err_t BatteryPinMillivolts(int* mv) {
    return adc_ready ? adc.ReadMillivolts(YAKA_BATTERY_ADC_CHANNEL, mv) : ESP_ERR_INVALID_STATE;
}

void HoldForSleep() {
    for (gpio_num_t pin : kHeldInSleep) {
        gpio_reset_pin(pin);
        gpio_set_direction(pin, GPIO_MODE_OUTPUT);
        gpio_set_level(pin, 0);
        gpio_hold_en(pin);
    }
}
void ReleaseHolds() {
    for (gpio_num_t pin : kHeldInSleep) gpio_hold_dis(pin);
}

}  // namespace hw::internal

namespace hw {
int WheelTake() { return 0; }
bool WheelPressed() { return false; }
}  // namespace hw
#endif
