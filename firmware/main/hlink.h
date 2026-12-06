// HapticLink v2: card-to-card data through touch. One card's vibration motor
// (an ERM: speed, pitch and strength rise and fall together) sends; the other
// card's accelerometer receives, the cards lying back to back.
//
// Symbols. A short pulse carries three bits:
//   - the interval since the previous pulse's onset: four values, Gray coded
//     (two bits). Timing is the robust dimension: it does not depend on how
//     well the cards couple.
//   - its strength: a 34 ms drive (full speed) or a 20 ms drive that stops
//     while the motor is still spinning up (one bit). Strength depends on
//     coupling, so every frame carries its own references.
// Frame. Preamble: three strong pulses 160 ms apart (lock and timing), one
// soft and one strong reference (strength threshold), then the symbols. The
// receiver decodes each pulse against the previous onset, so a frame needs no
// clock recovery beyond onset detection. CRC-8 over the payload; a frame that
// fails is not answered, and the sender repeats it (silence is the NAK).
//
// Rate: 3 bits per 165 ms on average, about 18 bit/s raw; a pairing token
// (type, card id, nonce, CRC: 45 bits) takes about 3.3 s including the
// preamble. The first link (haptic.h) needed about 4.6 s per byte.
#pragma once

#include <cstdint>

#include <esp_err.h>

namespace hlink {

constexpr int kMaxBytes = 12;

// Sends `bytes` bytes (a CRC-8 is appended).
esp_err_t Send(const uint8_t* data, int bytes);
// Receives one frame of `bytes` payload bytes; ESP_ERR_INVALID_CRC when the
// check fails, ESP_ERR_TIMEOUT when no preamble arrived.
esp_err_t Receive(uint8_t* data, int bytes, uint32_t timeout_ms);
// Characterisation: the sender plays strong and soft pulses at each interval;
// the receiver logs every onset with its time and peak.
esp_err_t Probe();
esp_err_t Scope(uint32_t ms);

uint8_t Crc8(const uint8_t* data, int bytes);
// Logs every symbol sent and received.
void SetTrace(bool on);

}  // namespace hlink
