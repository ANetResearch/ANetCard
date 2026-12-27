# ANet Card Firmware: ESP-IDF 6.1 project for the HiYaKa ESP32-C6 board.
cmake_minimum_required(VERSION 3.16)
set(PROJECT_VER "0.6.2")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(anet_card)

# The program slot of the ESP32-C6 is nearly full: parts that wait for the network, a file or a person are compiled for size. Graphics, sound, the display and anetlite with its cryptography stay as they were; ESP-IDF compiles mbedtls for size by itself (CONFIG_MBEDTLS_COMPILER_OPTIMIZATION_SIZE).
if(IDF_TARGET STREQUAL "esp32c6")
    idf_build_get_property(BUILD_COMPONENTS BUILD_COMPONENTS)
    foreach(name lwip wpa_supplicant fatfs http_parser esp_http_server esp_http_client esp_netif nvs_flash espcoredump esp-tls app_update console vfs pn532 sdmmc esp_driver_uart esp_driver_i2c)
        if(name IN_LIST BUILD_COMPONENTS)
            idf_component_get_property(lib ${name} COMPONENT_LIB)
            get_target_property(kind ${lib} TYPE)
            if(NOT kind STREQUAL "INTERFACE_LIBRARY")
                target_compile_options(${lib} PRIVATE -Os)
            endif()
        endif()
    endforeach()
endif()
