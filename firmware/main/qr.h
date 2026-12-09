// QR Code encoder (ISO/IEC 18004) for the setup screens: byte mode, versions
// 1–10, error correction M (or L when the text needs it), automatic mask
// choice. Written for this firmware after the structure of Project Nayuki's
// QR Code generator (MIT); verified against a decoder (docs/wifi-setup.rst).
#pragma once

#include <cstdint>

namespace qr {

constexpr int kMaxVersion = 10;
constexpr int kMaxSize = kMaxVersion * 4 + 17;   // 57 modules

struct Code {
    int size = 0;     // modules per side, 0 when encoding failed
    int version = 0;
    int mask = 0;
    uint8_t dark[(kMaxSize * kMaxSize + 7) / 8] = {};
    bool Get(int x, int y) const {
        if (x < 0 || y < 0 || x >= size || y >= size) return false;
        const int i = y * size + x;
        return (dark[i >> 3] >> (i & 7)) & 1;
    }
};

// Encodes `text` (UTF-8 bytes). Returns false when it does not fit version 10.
// forced_mask 0..7 overrides the mask choice (tests).
bool Encode(const char* text, Code* out, int forced_mask = -1);

// Escapes ; , : \ and " for the WIFI: payload.
void EscapeWifi(const char* in, char* out, int size);

}  // namespace qr
