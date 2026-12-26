// LCKFB SZPI ESP32-S3, the development board: what it does not have is on the strip below the picture (devpad.cc).
#include "config.h"
#if CONFIG_ANETCARD_BOARD_SZPI
#include "hw.h"
#include "hw_internal.h"

#include "hi_yaka_pca9557.h"

namespace hw::internal {

void PinsSafe() {
    gpio_set_level(YAKA_LCD_BACKLIGHT_GPIO, 1);      // dark
    gpio_set_direction(YAKA_LCD_BACKLIGHT_GPIO, GPIO_MODE_OUTPUT);
}
esp_err_t PortsInit(i2c_master_bus_handle_t bus) {
    PadInit(bus);      // without the touch controller the board still shows its picture
    return ESP_OK;
}
esp_err_t KeysInit() {
    gpio_config_t config{};
    config.pin_bit_mask = 1ULL << YAKA_KEY_BOOT_GPIO;
    config.mode = GPIO_MODE_INPUT;
    config.pull_up_en = GPIO_PULLUP_ENABLE;
    return gpio_config(&config);
}
uint32_t KeysRead(int*) { return PadKeys() | (gpio_get_level(YAKA_KEY_BOOT_GPIO) == 0 ? static_cast<uint32_t>(kKeyPwrA) : 0u); }
void Amplifier(bool on) {
    if (Expander()) Expander()->SetOutputBit(YAKA_U3_PA_EN, on);
}
esp_err_t Backlight(bool on) { return gpio_set_level(YAKA_LCD_BACKLIGHT_GPIO, !on); }
esp_err_t Motor(bool on) {
    PadMotor(on);
    return ESP_OK;
}
esp_err_t BatteryPinMillivolts(int*) { return ESP_ERR_NOT_SUPPORTED; }
void HoldForSleep() { gpio_hold_en(YAKA_LCD_BACKLIGHT_GPIO); }
void ReleaseHolds() { gpio_hold_dis(YAKA_LCD_BACKLIGHT_GPIO); }

}  // namespace hw::internal

namespace hw {
int WheelTake() { return 0; }
bool WheelPressed() { return false; }
}  // namespace hw
#endif
