#ifndef _HI_YAKA_CONFIG_H_
#define _HI_YAKA_CONFIG_H_

#include <driver/gpio.h>
#include <driver/i2c_types.h>
#include <esp_adc/adc_oneshot.h>
#include <sdkconfig.h>

// The pins of the board this image is built for (Kconfig: ANETCARD_BOARD; tools/build.sh: ANETCARD_BOARD=c6|szpi|r30).
#if CONFIG_ANETCARD_BOARD_R30
#include "boards/yaka_r30.h"
#elif CONFIG_ANETCARD_BOARD_SZPI
#include "boards/szpi_s3.h"
#else
#include "boards/hiyaka_c6.h"
#endif

#endif  // _HI_YAKA_CONFIG_H_
