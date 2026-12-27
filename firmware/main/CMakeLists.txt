# The fonts with packed Chinese glyphs: 0.33 MB less.
set(fonts "${CMAKE_CURRENT_BINARY_DIR}/fonts_packed.c")
if(IDF_TARGET STREQUAL "esp32c6")
    set(board_requires esp_driver_parlio games)
else()
    set(board_requires esp_driver_pcnt esp_driver_sdmmc esp_psram games mgba)
endif()
idf_component_register(
    SRCS "anet_card_main.cc" "app.cc" "bootanim.cc" "ui.cc" "gfx.cc" "console.cc" "haptic.cc" "stress.cc"
         "card.cc" "power.cc" "island.cc" "uianim.cc" "tasks.cc" "voice.cc" "fx.cc" "readfont.cc" "pair.cc" "hlink.cc" "anet.cc" "macpair.cc" "json.cc" "mm.cc" "battlog.cc"
         "board.cc" "board_c6.cc" "board_r30.cc" "board_szpi.cc" "devpad.cc" "display.cc" "display_spi.cc" "leds.cc" "audio.cc" "imu.cc" "nfc.cc" "storage.cc" "net.cc" "nfc_pn532.cc" "store.cc" "social.cc" "turn.cc" "anode.cc" "cardsync.cc" "ota.cc"
         "qr.cc" "portal.cc" "rec.cc" "setup_page.cc" "pager.cc" "rec_page.cc" "alarm.cc" "avatar.cc" "avatar_page.cc" "celebrate.cc" "diag.cc" "i18n.cc" "standby.cc" "nearby.cc" "passing.cc" "mind.cc" "mind_core.cc" "mind_tf.cc" "mind_home.cc" "mind_move.cc" "safe_block.cc" "safe_store.cc" "mind_keep.cc" "ctx.cc" "ctx_core.cc" "ctx_page.cc" "blelink.cc" "wake.cc" "nothrow_new.cc" "memmode.cc" "ultra.cc" "pairlab.cc" "melody.cc" "morph.cc" "look.cc" "arcade_page.cc" "pocket_page.cc" "pocket_content.cc" "emu_page.cc"
         "${fonts}" "assets/icons.c"
    INCLUDE_DIRS "."
    LDFRAGMENTS "linker.lf"
    PRIV_INCLUDE_DIRS "../components/anetlite/third_party/monocypher"
    PRIV_REQUIRES bt esp_driver_gptimer hiyaka_board esp_codec_dev pn532 wear_levelling anetlite esp_mm
                  esp_wifi esp_netif esp_event nvs_flash esp_http_client mbedtls
                  esp_driver_uart esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_rmt
                  esp_driver_spi esp_driver_sdspi sdmmc fatfs
                  esp_timer esp_app_format spi_flash esp_adc esp_lcd esp_hw_support esp_system
                  freertos log heap esp_rom espcoredump esp_driver_tsens esp_partition esp_pm
                  ${board_requires} lwip app_update esp_http_server
    EMBED_FILES "assets/boot_320x172.runs" "assets/splash_320x172.runs"
                "www/index.html.gz" "www/qr.js.gz")
add_custom_command(OUTPUT "${fonts}"
    COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/pack_fonts.py" "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts.c" "${fonts}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts.c" "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/pack_fonts.py" VERBATIM)
set_source_files_properties("${fonts}" PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/assets")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-format-truncation)
if(NOT IDF_TARGET STREQUAL "esp32c6")
    target_compile_options(${COMPONENT_LIB} PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/s3_compat.h)
endif()
if("$ENV{ANETCARD_TEST_BUILD}" STREQUAL "1")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ANET_TEST_BUILD ANET_TEST_STORE)
elseif("$ENV{ANETCARD_TEST_BUILD}" STREQUAL "show")     # the store and the keys of the bench, but only a hand can consent
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ANET_TEST_STORE)
endif()
# Pages and answers in words: nothing in them is done often enough to gain from being fast.
set_source_files_properties("ctx_page.cc" "ctx_core.cc" "ctx.cc" "mind_move.cc" "mind.cc" PROPERTIES COMPILE_OPTIONS "-Os")
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=ff_diskio_register_wl_partition" "-Wl,-u,__wrap_ff_diskio_register_wl_partition")      # safe_store.cc
if(IDF_TARGET STREQUAL "esp32c6")      # pocket_page.cc: the game is closed before anybody writes where its content lies
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_partition_write" "-Wl,--wrap=esp_partition_erase_range")
endif()
