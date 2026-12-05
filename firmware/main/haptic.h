// Haptic link: one card's ERM motor sends a byte, another card's accelerometer
// receives it through physical contact (cards stacked or on the same table).
//
// Frame: preamble of 4 pulses every 250 ms, then 12 slots of 300 ms (8 data
// bits MSB first, 4 check bits). A pulse in a slot is a 1. Pulses last 100 ms,
// inside the 120 ms motor limit. Throughput is about 2.6 bit/s.
#pragma once

#include <cstdint>

#include <esp_err.h>

namespace haptic {

constexpr int kScopeLength = 200;  // 10 ms buckets shown on screen

struct Monitor {
    volatile int progress;          // sender: slots sent; receiver: slots decoded
    volatile int phase;             // 0 idle, 1 listening, 2 preamble locked, 3 done
    volatile float threshold;
    volatile int write_index;
    float scope[kScopeLength];      // bucket energy, ring buffer
    volatile int pulses;
};

uint8_t CheckBits(uint8_t data);
esp_err_t Send(uint8_t data, Monitor* monitor, bool (*cancel)());
// Returns ESP_OK with the decoded byte, ESP_ERR_INVALID_CRC on a check failure,
// ESP_ERR_TIMEOUT when no preamble arrived.
esp_err_t Receive(uint8_t* data, Monitor* monitor, uint32_t timeout_ms, bool (*cancel)());

// Message: a length frame (1..kMaxMessage) followed by one frame per byte,
// each with its own preamble and check bits, 1 s apart. About 5.6 s per byte.
constexpr int kMaxMessage = 32;
esp_err_t SendMessage(const uint8_t* data, int length, Monitor* monitor, bool (*cancel)());
// Receives a message; bytes that fail their check are stored as '?' and
// counted in *errors. Returns ESP_OK when every frame arrived.
esp_err_t ReceiveMessage(uint8_t* data, int* length, int* errors, uint32_t timeout_ms, Monitor* monitor,
                         bool (*cancel)());

}  // namespace haptic
