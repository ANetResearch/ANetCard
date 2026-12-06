idf_component_register(
    SRCS "anet_card_main.cc" "app.cc" "bootanim.cc" "ui.cc" "gfx.cc" "console.cc" "haptic.cc" "stress.cc"
         "card.cc" "power.cc" "island.cc" "uianim.cc" "tasks.cc" "voice.cc" "fx.cc" "readfont.cc" "pair.cc" "hlink.cc" "anet.cc" "macpair.cc" "json.cc" "mm.cc" "battlog.cc"
         "board.cc" "display.cc" "leds.cc" "audio.cc" "imu.cc" "nfc.cc" "storage.cc" "net.cc" "nfc_pn532.cc" "store.cc" "social.cc" "turn.cc" "anode.cc" "cardsync.cc" "ota.cc"
         "assets/fonts.c" "assets/icons.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES hiyaka_board esp_codec_dev pn532 wear_levelling anetlite
                  esp_wifi esp_netif esp_event nvs_flash esp_http_client mbedtls
                  esp_driver_uart esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_rmt
                  esp_driver_spi esp_driver_sdspi sdmmc fatfs
                  esp_timer esp_app_format spi_flash esp_adc esp_lcd esp_hw_support esp_system
                  freertos log heap esp_rom espcoredump esp_driver_tsens esp_partition esp_pm
                  esp_driver_parlio lwip app_update
    EMBED_FILES "assets/boot_320x172.rgb565" "assets/splash_320x172.rgb565")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-format-truncation)
