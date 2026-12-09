// Near-ultrasonic link between cards (17.6–20.8 kHz, inaudible to most
// adults; docs/nearby.rst). The codecs run at 48 kHz while it plays or
// listens.
//
// Modulation: differential 17-tone FSK, one tone per symbol (four bits:
// tone = previous + 1 + nibble, mod 17), tones 200 Hz apart from 17.6 kHz.
// Two symbols in a row never share a tone; a symbol is 20 ms with 2 ms fades
// (nothing clicks). The receiver listens on one microphone and runs
// fixed-point Goertzel filters (the chip has no FPU) over 5 ms blocks, whose
// 200 Hz resolution puts every tone on a bin of its own.
// Frame: 160 ms of silence; preamble tones 3, 12, 3, 12; length (one byte); the
// bytes; CRC-16. About
// 25 bytes per second; a 4-byte proof takes about 0.55 s.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <esp_err.h>

namespace ultra {

constexpr size_t kMaxBytes = 32;
// Near-ultrasonic (17.6–20.8 kHz), about 25 bytes/s; the frame is
// self-contained (preamble, length, CRC-16).
// Plays one frame of `n` bytes; blocks for its duration.
esp_err_t Send(const uint8_t* data, size_t n);
// The pairing tune (melody.h) with the frame repeated on top of it, about
// 2.5 times a second, until `stop(context)` returns true (checked every
// 20 ms), a key, `max_ms` or the end of the tune. After a stop the tune
// plays on to the next beat and fades out over 0.3 s. `speed` scales the
// tempo (0.75: three quarters).
esp_err_t SendOverMusic(const uint8_t* data, size_t n, uint32_t max_ms, bool (*stop)(void*), void* context, float speed);
// Stops a Send or Receive under way (any key press calls it).
void Stop();
// Listens for one frame for up to `timeout_ms`; returns its length, or -1.
int Receive(uint8_t* out, size_t cap, uint32_t timeout_ms, const std::atomic_bool* cancel = nullptr);

// Console: "ultra play <hz> [ms] [amp]", "ultra listen [ms]",
// "ultra self <hz> [ms] [amp]" (channel measurements at 48 kHz);
// "ultra send <text>", "ultra recv [ms]", "ultra loop <text>", "ultra music [s] <text>";
// "ultra noise <dBFS>|off": white noise added to what the receiver hears.
void Console(const char* args);

}  // namespace ultra
