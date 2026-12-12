// Host stand-in for ESP-IDF's esp_log.h: warnings go to stderr.
#pragma once

#include <cstdio>

#define ESP_LOGW(tag, format, ...) std::fprintf(stderr, "W %s: " format "\n", tag, ##__VA_ARGS__)
