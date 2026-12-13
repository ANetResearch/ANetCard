// Host stand-in for ESP-IDF's esp_err.h, enough for firmware/main/uianim.cc
// and gfx.h.
#pragma once

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_INVALID_VERSION 0x10A
