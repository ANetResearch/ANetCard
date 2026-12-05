// Serial console on UART0 for remote operation of the hardware check.
#pragma once

#include <esp_err.h>

namespace console {

esp_err_t Start();

}  // namespace console
