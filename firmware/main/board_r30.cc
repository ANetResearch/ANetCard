// YaKa v4.0, revision R30 (ESP32-S3R8). Pins and rules: ANetCardPCB, docs/reference/pinout.rst and docs/topics/r30.rst.
#include "config.h"
#if CONFIG_ANETCARD_BOARD_R30
#include "hw.h"
#include "hw_internal.h"

#include <atomic>

#include <driver/pulse_cnt.h>
#include <esp_check.h>
#include <esp_log.h>
#include <esp_sleep.h>

#include "hi_yaka_adc.h"
#include "hi_yaka_pca9557.h"

namespace hw::internal {
namespace {

constexpr char kTag[] = "r30";
HiYaKaAdc adc;
bool adc_ready = false;
i2c_master_dev_handle_t keys_port = nullptr;      // U16
uint8_t port_before = 0xFF;                       // keys are low when pressed
pcnt_unit_handle_t wheel = nullptr;

constexpr gpio_num_t kHeldInSleep[] = {YAKA_STATUS_RGB_GPIO, YAKA_LED_ARRAY_GPIO, YAKA_AUDIO_PA_ENABLE_GPIO};

}  // namespace

void PinsSafe() {
    // With the main switch OFF the card lives only as long as this pin is high; with it ON the pin stays low, so that OFF cuts the supply at once.
    // Which of the two it is shows the key that is down at the start: OFF and a held A or B starts the card to record.
    gpio_set_direction(YAKA_KEY_A_GPIO, GPIO_MODE_INPUT);
    gpio_set_direction(YAKA_KEY_B_GPIO, GPIO_MODE_INPUT);
    const bool held = gpio_get_level(YAKA_KEY_A_GPIO) == 0 || gpio_get_level(YAKA_KEY_B_GPIO) == 0;
    gpio_set_level(YAKA_PWR_HOLD_GPIO, held);
    gpio_set_direction(YAKA_PWR_HOLD_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(YAKA_AUDIO_PA_ENABLE_GPIO, 0);
    gpio_set_direction(YAKA_AUDIO_PA_ENABLE_GPIO, GPIO_MODE_OUTPUT);
    // GPIO19 and GPIO20 belong to the USB of the chip after every start, and after deep sleep again. INT2 of the motion sensor has no pull-up.
    gpio_config_t in{};
    in.pin_bit_mask = (1ULL << YAKA_WHEEL_PRESS_GPIO) | (1ULL << YAKA_IMU_INT_GPIO);
    in.mode = GPIO_MODE_INPUT;
    in.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&in);
}

esp_err_t PortsInit(i2c_master_bus_handle_t bus) {
    i2c_device_config_t config{};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = YAKA_U16_I2C_ADDRESS;
    config.scl_speed_hz = YAKA_I2C_FREQUENCY_HZ;
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &config, &keys_port), kTag, "U16");
    const uint8_t inputs[2] = {0x03, 0xFF}, plain[2] = {0x02, 0x00};      // all inputs, none inverted
    if (I2cLock(100)) {
        i2c_master_transmit(keys_port, inputs, 2, 20);
        i2c_master_transmit(keys_port, plain, 2, 20);
        I2cUnlock();
    }
    adc_ready = adc.Initialize() == ESP_OK;
    return ESP_OK;
}

esp_err_t KeysInit() {
    gpio_config_t config{};
    config.pin_bit_mask = (1ULL << YAKA_KEY_A_GPIO) | (1ULL << YAKA_KEY_B_GPIO);      // pull-ups on the board
    config.mode = GPIO_MODE_INPUT;
    ESP_RETURN_ON_ERROR(gpio_config(&config), kTag, "keys");
    for (gpio_num_t pin : {YAKA_KEY_A_GPIO, YAKA_KEY_B_GPIO, YAKA_WHEEL_PRESS_GPIO}) gpio_wakeup_enable(pin, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    // The wheel: both edges of both phases, contact bounce below 10 us is left out by the counter, the rest cancels itself.
    pcnt_unit_config_t unit{};
    unit.low_limit = -1000;
    unit.high_limit = 1000;
    ESP_RETURN_ON_ERROR(pcnt_new_unit(&unit, &wheel), kTag, "wheel");
    pcnt_glitch_filter_config_t filter{};
    filter.max_glitch_ns = 10000;
    pcnt_unit_set_glitch_filter(wheel, &filter);
    pcnt_chan_config_t a{}, b{};
    a.edge_gpio_num = YAKA_WHEEL_A_GPIO; a.level_gpio_num = YAKA_WHEEL_B_GPIO;
    b.edge_gpio_num = YAKA_WHEEL_B_GPIO; b.level_gpio_num = YAKA_WHEEL_A_GPIO;
    pcnt_channel_handle_t ca = nullptr, cb = nullptr;
    ESP_RETURN_ON_ERROR(pcnt_new_channel(wheel, &a, &ca), kTag, "wheel A");
    ESP_RETURN_ON_ERROR(pcnt_new_channel(wheel, &b, &cb), kTag, "wheel B");
    pcnt_channel_set_edge_action(ca, PCNT_CHANNEL_EDGE_ACTION_DECREASE, PCNT_CHANNEL_EDGE_ACTION_INCREASE);
    pcnt_channel_set_level_action(ca, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    pcnt_channel_set_edge_action(cb, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE);
    pcnt_channel_set_level_action(cb, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    pcnt_unit_enable(wheel);
    pcnt_unit_clear_count(wheel);
    return pcnt_unit_start(wheel);
}

uint32_t KeysRead(int*) {
    uint32_t keys = (gpio_get_level(YAKA_KEY_A_GPIO) == 0 ? static_cast<uint32_t>(kKeyPwrA) : 0u) |
                    (gpio_get_level(YAKA_KEY_B_GPIO) == 0 ? static_cast<uint32_t>(kKeyPwrB) : 0u);
    // The scan never waits: while another part has the bus the keys are as they were.
    if (keys_port && I2cLock(0)) {
        const uint8_t reg = 0;
        uint8_t port = 0xFF;
        const esp_err_t result = i2c_master_transmit_receive(keys_port, &reg, 1, &port, 1, 5);
        I2cUnlock();
        I2cResult(result);
        if (result == ESP_OK) port_before = port;
    }
    constexpr uint32_t kPort[6] = {kKeyUp, kKeyLeft, kKeyDown, kKeyRight, kKeyActA, kKeyActB};      // START confirms, SELECT goes back
    for (int i = 0; i < 6; ++i) if (!(port_before & (1u << i))) keys |= kPort[i];
    return keys;
}

void Amplifier(bool on) { gpio_set_level(YAKA_AUDIO_PA_ENABLE_GPIO, on); }
esp_err_t Backlight(bool on) { return Expander() ? Expander()->SetOutputBit(YAKA_U3_BACKLIGHT, on) : ESP_ERR_INVALID_STATE; }
esp_err_t Motor(bool on) { return Expander() ? Expander()->SetOutputBit(YAKA_U3_MOTOR, on) : ESP_ERR_INVALID_STATE; }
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
    // Low while asleep: the main switch then cuts the supply.
    gpio_set_level(YAKA_PWR_HOLD_GPIO, 0);
    gpio_hold_en(YAKA_PWR_HOLD_GPIO);
}
void ReleaseHolds() {
    for (gpio_num_t pin : kHeldInSleep) gpio_hold_dis(pin);
    gpio_hold_dis(YAKA_PWR_HOLD_GPIO);
}

}  // namespace hw::internal

namespace hw {

int WheelTake() {
    // four counts for one notch; what is left over stays for the next time
    static int before = 0;
    int now = 0;
    if (!internal::wheel || pcnt_unit_get_count(internal::wheel, &now) != ESP_OK) return 0;
    const int notches = (now - before) / 4;
    before += notches * 4;
    if (now > 900 || now < -900) { pcnt_unit_clear_count(internal::wheel); before = before - now; }
    return notches;
}
bool WheelPressed() { return gpio_get_level(YAKA_WHEEL_PRESS_GPIO) == 0; }

}  // namespace hw
#endif
