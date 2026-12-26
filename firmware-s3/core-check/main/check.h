#pragma once
#include <cstdint>
// One line for every check: "S3 <name> PASS|FAIL|SKIP <figures>". Names of networks, addresses and passwords are never printed.
enum Result { kFail, kPass, kSkip };
void report(const char *name, Result r, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void wifi_checks();        // radio.cc
void ble_checks();
void together_check();     // both cores, PSRAM and Wi-Fi at the same time
bool have_network();       // the board knows a network
float chip_temperature();  // main.cc
uint32_t psram_pass(uint32_t *p, size_t words, uint32_t seed);      // errors
