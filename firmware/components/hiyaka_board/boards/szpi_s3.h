// LCKFB SZPI ESP32-S3 (立创·实战派): the development board on which the S3 firmware is made before the R30 board is there. It has the same codecs,
// expander and motion sensor. Its display has 240 lines: the card takes the upper 172, and the keys, lamps and motor that the board does not
// have are drawn and touched below (main/devpad.cc). No NFC, no battery, no LEDs, no motor.
// Pins: public board file of 78/xiaozhi-esp32 (main/boards/lckfb/szpi-esp32s3).
#pragma once

// Addresses on the shared I2C bus, the same on every board.
#define YAKA_ES8311_I2C_ADDRESS 0x18
#define YAKA_PCA9557_I2C_ADDRESS 0x19
#define YAKA_PN532_I2C_ADDRESS 0x24
#define YAKA_ES7210_I2C_ADDRESS 0x41
#define YAKA_ES8311_CODEC_ADDRESS (YAKA_ES8311_I2C_ADDRESS << 1)   // 8-bit form for esp_codec_dev
#define YAKA_ES7210_CODEC_ADDRESS (YAKA_ES7210_I2C_ADDRESS << 1)
#define YAKA_I2C_PORT I2C_NUM_0
#define YAKA_LED_ARRAY_COUNT 5
#define YAKA_LCD_VIEW_WIDTH 320
#define YAKA_LCD_VIEW_HEIGHT 172
#define YAKA_LCD_VIEW_GAP_X 0
#define YAKA_UART_TX_GPIO GPIO_NUM_43
#define YAKA_UART_RX_GPIO GPIO_NUM_44
#define YAKA_CPU_MHZ 240
#define YAKA_CHIP_NAME "ESP32-S3"

#define YAKA_QMI8658A_I2C_ADDRESS 0x6A
#define YAKA_FT6336_I2C_ADDRESS 0x38
#define YAKA_I2C_SDA_GPIO GPIO_NUM_1
#define YAKA_I2C_SCL_GPIO GPIO_NUM_2
#define YAKA_I2C_INTERNAL_PULLUP 1
#define YAKA_I2C_FREQUENCY_HZ 400000

// Expander: IO0 LCD chip select (low), IO1 amplifier (high), IO2 camera off (high)
#define YAKA_U3_LCD_CS_N 0
#define YAKA_U3_PA_EN 1
#define YAKA_U3_CAMERA_OFF 2
#define YAKA_U3_SAFE_OUTPUT 0x05
#define YAKA_U3_CONFIGURATION 0xF8

#define YAKA_LCD_SPI_HOST SPI3_HOST
#define YAKA_LCD_SPI_MODE 2
#define YAKA_LCD_SPI_HZ (80 * 1000 * 1000)
#define YAKA_LCD_CS_GPIO GPIO_NUM_NC
#define YAKA_LCD_MOSI_GPIO GPIO_NUM_40
#define YAKA_LCD_SCLK_GPIO GPIO_NUM_41
#define YAKA_LCD_DC_GPIO GPIO_NUM_39
#define YAKA_LCD_BACKLIGHT_GPIO GPIO_NUM_42   // low: on
#define YAKA_LCD_VIEW_GAP_Y 0
#define YAKA_LCD_MIRROR_X true
#define YAKA_LCD_MIRROR_Y false
#define YAKA_DEVPAD_LINES 68

#define YAKA_KEY_BOOT_GPIO GPIO_NUM_0         // works as A: hold it to talk
#define YAKA_WAKE_KEYS (1ULL << YAKA_KEY_BOOT_GPIO)

#define YAKA_AUDIO_MCLK_GPIO GPIO_NUM_38
#define YAKA_AUDIO_DOUT_GPIO GPIO_NUM_45
#define YAKA_AUDIO_BCLK_GPIO GPIO_NUM_14
#define YAKA_AUDIO_WS_GPIO GPIO_NUM_13
#define YAKA_AUDIO_DIN_GPIO GPIO_NUM_12

#define YAKA_TF_SDMMC 1                       // one data line
#define YAKA_TF_CLK_GPIO GPIO_NUM_47
#define YAKA_TF_CMD_GPIO GPIO_NUM_48
#define YAKA_TF_D0_GPIO GPIO_NUM_21

#define YAKA_PCA9557_SAFE_OUTPUT YAKA_U3_SAFE_OUTPUT
#define YAKA_PCA9557_SAFE_CONFIGURATION YAKA_U3_CONFIGURATION
