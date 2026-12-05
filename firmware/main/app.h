// ANet Card Hardware Check application.
#pragma once

#include <esp_err.h>

#include "ui.h"

namespace app {

// Shows the boot page, then runs the diagnostic flow over the module grid.
// Never returns.
// boot_animation_shown: the framebuffer holds the final frame of the boot animation.
void Run(bool boot_animation_shown);
// Device id, screen corner radius, IMU calibration and crash summary; prints
// the "HC boot" line. Run() calls it; the product firmware calls it alone.
void Prepare();
// The hardware check's module grid and boot-animation picker, for hosting
// inside the product UI.
ui::Page* HardwareCheck();
ui::Page* BootAnimations();
// "run" routes of the hardware check (UI task).
void HandleCommand(const char* line);
// Prints every check result as "HC ..." lines on the console.
void PrintReport();
// Four hex digits from the factory MAC, used to tell cards apart.
const char* DeviceId();
// Core dump stored in flash by the last crash, if any.
void PrintCrash();
esp_err_t EraseCrash();

}  // namespace app
