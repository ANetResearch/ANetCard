# HiYaKa first-article board support, imported from ChatChatTech/yaka (mGBA branch).
# See NOTICE.md for the source commit and the list of imported files.
if(IDF_TARGET STREQUAL "esp32c6")
    set(lcd_srcs "hi_yaka_expander_lcd_io.cc")
    set(lcd_requires esp_driver_parlio)
endif()
idf_component_register(
    SRCS "hi_yaka_pca9557.cc" "hi_yaka_adc.cc" ${lcd_srcs}
    INCLUDE_DIRS "."
    REQUIRES esp_driver_i2c esp_driver_gpio esp_lcd esp_adc
    PRIV_REQUIRES ${lcd_requires} heap freertos log)

# The first-article board drives the ST7789 through PARLIO with a synthesized
# two-output SCLK/MOSI encoding at 40 MHz, as validated by HiYaKa mGBA v0.2.0.
# ANet Card additions: ping-pong encode buffers (3200-byte chunks) so encoding
# overlaps DMA, and a 400 kHz PCA9557 link for faster CS/DC switching.
target_compile_definitions(${COMPONENT_LIB} PUBLIC
    HI_YAKA_LCD_SYNTH_CLOCK=1
    HI_YAKA_LCD_STREAM_DIAGNOSTIC=1
    HI_YAKA_LCD_STATIC_DMA_SCRATCH=1
    HI_YAKA_LCD_SERIAL_CHUNK_BYTES=1600
    HI_YAKA_LCD_PINGPONG=1
    YAKA_PCA9557_I2C_FREQUENCY_HZ=400000)
