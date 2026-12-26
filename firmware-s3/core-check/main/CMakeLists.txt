idf_component_register(SRCS "main.cc" "radio.cc"
    PRIV_REQUIRES app_update bt efuse esp_driver_tsens esp_event esp_http_client esp_netif esp_partition esp_psram esp_timer esp_wifi lwip mbedtls nvs_flash spi_flash)
