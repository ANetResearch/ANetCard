// YaKa v4.0, revision R30 (ESP32-S3R8). Pins: ANetCardPCB, docs/reference/pinout.rst.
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

#define YAKA_QMI8658A_I2C_ADDRESS 0x6B
#define YAKA_I2C_SDA_GPIO GPIO_NUM_8
#define YAKA_I2C_SCL_GPIO GPIO_NUM_9
#define YAKA_I2C_FREQUENCY_HZ 400000

// U3 (0x19). Outputs: IO0 backlight (open drain, on after reset), IO1 LCD reset (active low), IO2 motor, IO3 COB light, IO6 headphone amplifier.
// Inputs: IO4 USB present (low), IO5 headphones (high), IO7 TF card (low).
#define YAKA_U3_BACKLIGHT 0
#define YAKA_U3_LCD_RESET_N 1
#define YAKA_U3_MOTOR 2
#define YAKA_U3_COB 3
#define YAKA_U3_VBUS_N 4
#define YAKA_U3_HP_DET 5
#define YAKA_U3_HP_EN 6
#define YAKA_U3_TF_CD_N 7
#define YAKA_U3_SAFE_OUTPUT 0x00
#define YAKA_U3_CONFIGURATION 0xB0
// U16 (0x1A), inputs only: IO0 up, IO1 left, IO2 down, IO3 right, IO4 START, IO5 SELECT (all low when pressed), IO6 charging, IO7 full.
#define YAKA_U16_I2C_ADDRESS 0x1A

#define YAKA_LCD_SPI_HOST SPI2_HOST
#define YAKA_LCD_SPI_MODE 0
#define YAKA_LCD_SPI_HZ (80 * 1000 * 1000)
#define YAKA_LCD_CS_GPIO GPIO_NUM_10
#define YAKA_LCD_MOSI_GPIO GPIO_NUM_11
#define YAKA_LCD_SCLK_GPIO GPIO_NUM_12
#define YAKA_LCD_DC_GPIO GPIO_NUM_17
#define YAKA_LCD_VIEW_GAP_Y 34
#define YAKA_LCD_MIRROR_X false
#define YAKA_LCD_MIRROR_Y true

#define YAKA_PWR_HOLD_GPIO GPIO_NUM_2       // high: the supply stays on with the main switch OFF
#define YAKA_NFC_IRQ_GPIO GPIO_NUM_3        // low: the PN532 has something
#define YAKA_KEY_A_GPIO GPIO_NUM_4
#define YAKA_KEY_B_GPIO GPIO_NUM_5
#define YAKA_WHEEL_PRESS_GPIO GPIO_NUM_19   // belongs to the USB of the chip after every start
#define YAKA_IMU_INT_GPIO GPIO_NUM_20       // so does this one
#define YAKA_WHEEL_A_GPIO GPIO_NUM_48
#define YAKA_WHEEL_B_GPIO GPIO_NUM_47
#define YAKA_WAKE_KEYS ((1ULL << YAKA_KEY_A_GPIO) | (1ULL << YAKA_KEY_B_GPIO) | (1ULL << YAKA_WHEEL_PRESS_GPIO))
#define YAKA_BATTERY_ADC_CHANNEL ADC_CHANNEL_0   // GPIO1, 2/3 of the cell voltage

#define YAKA_HAS_LEDS 1
#define YAKA_STATUS_RGB_GPIO GPIO_NUM_7
#define YAKA_LED_ARRAY_GPIO GPIO_NUM_41

#define YAKA_AUDIO_MCLK_GPIO GPIO_NUM_38
#define YAKA_AUDIO_DOUT_GPIO GPIO_NUM_16
#define YAKA_AUDIO_BCLK_GPIO GPIO_NUM_14
#define YAKA_AUDIO_WS_GPIO GPIO_NUM_13
#define YAKA_AUDIO_DIN_GPIO GPIO_NUM_15
#define YAKA_AUDIO_PA_ENABLE_GPIO GPIO_NUM_6

#define YAKA_TF_SPI_HOST SPI3_HOST
#define YAKA_TF_CS_GPIO GPIO_NUM_42
#define YAKA_TF_MOSI_GPIO GPIO_NUM_18
#define YAKA_TF_SCLK_GPIO GPIO_NUM_21
#define YAKA_TF_MISO_GPIO GPIO_NUM_39

#define YAKA_PCA9557_SAFE_OUTPUT YAKA_U3_SAFE_OUTPUT
#define YAKA_PCA9557_SAFE_CONFIGURATION YAKA_U3_CONFIGURATION
#define YAKA_HAS_BATTERY 1
#define YAKA_HAS_NFC 1
