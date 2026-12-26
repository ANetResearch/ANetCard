// Shared state between ANet Card hardware drivers. Not part of the public API.
#pragma once

#include <cstdint>

#include <driver/i2c_master.h>
#include <esp_err.h>

class HiYaKaPca9557;

namespace hw::internal {

// The PCA9557 expander at 0x19: LCD lines, backlight and motor as far as the board has them there.
HiYaKaPca9557* Expander();

// ---- what differs from board to board: board_c6.cc, board_r30.cc, board_szpi.cc ----
// First thing in BoardInit, before the bus: the amplifier and what must not float.
void PinsSafe();
// The expander is ready: other parts on the bus.
esp_err_t PortsInit(i2c_master_bus_handle_t bus);
esp_err_t KeysInit();
// The keys that are down (hw::Key bits). Called every 5 ms from the timer task. ladder_mv: the resistor ladder, -1 without one.
uint32_t KeysRead(int* ladder_mv);
void Amplifier(bool on);
esp_err_t Backlight(bool on);
esp_err_t Motor(bool on);
esp_err_t BatteryPinMillivolts(int* mv);      // ESP_ERR_NOT_SUPPORTED without a battery
void HoldForSleep();                          // deep sleep: floating pins held at their idle level
void ReleaseHolds();

#if CONFIG_ANETCARD_BOARD_SZPI
// The strip below the picture (devpad.cc): keys to touch, lamps, a sign for the motor.
esp_err_t PadInit(i2c_master_bus_handle_t bus);
uint32_t PadKeys();
void PadLamps(const uint8_t* rgb, int first, int count);      // 0 the status lamp, 1..5 the chain
void PadMotor(bool on);
// Any window of the panel, the strip included (big-endian RGB565).
esp_err_t PanelWrite(int x, int y, int w, int h, const void* pixels_be);
#endif

}  // namespace hw::internal
