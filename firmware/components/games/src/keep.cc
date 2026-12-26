#include "games/keep.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace games {
namespace {
constexpr uint32_t kMark = 0x5045454b;         // "KEEP"
struct Head { uint32_t mark, number, crc; uint16_t version, spare; uint32_t size; };
static_assert(sizeof(Head) == kKeepHead);
}  // namespace

uint32_t Crc32(const void* data, int n, uint32_t crc) {
    static constexpr uint32_t k[16] = {0, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    crc = ~crc; const auto* p = static_cast<const uint8_t*>(data);
    for (int i = 0; i < n; ++i) { crc ^= p[i]; crc = crc >> 4 ^ k[crc & 15]; crc = crc >> 4 ^ k[crc & 15]; }
    return ~crc;
}

int Keep::Read(Sink& out, void* data, int most, uint16_t* version) {
    int best = 0; bool shut = false; number_ = 0; const int room = most + kKeepHead + 1; uint32_t newer = 0; auto* b = static_cast<uint8_t*>(desk_ ? desk_ : std::malloc(room)); if (!b) return 0;
    for (int k = 0; k < 2; ++k) {
        char name[16]; std::snprintf(name, sizeof name, "%.10s.%c", name_, '0' + k);
        const int n = out.Load(name, b, room); shut |= n < 0; Head h; if (n < kKeepHead) continue;
        std::memcpy(&h, b, sizeof h); const uint32_t crc = h.crc; h.crc = 0; std::memcpy(b, &h, sizeof h);
        if (n == room && h.mark == kMark && h.size > static_cast<uint32_t>(most)) { newer = std::max(newer, h.number); continue; }      // the file really is longer than any we know: not a damaged length
        if (h.mark != kMark || h.size != static_cast<uint32_t>(n - kKeepHead) || Crc32(b, n) != crc || h.number <= number_) continue;
        number_ = h.number; best = n - kKeepHead; std::memcpy(data, b + kKeepHead, best); if (version) *version = h.version;
    }
    if (!desk_) std::free(b);
    return shut ? -1 : newer > number_ ? kNewer : best;
}
bool Keep::Write(Sink& out, const void* data, int n, uint16_t version) {
    auto* b = static_cast<uint8_t*>(desk_ ? desk_ : std::malloc(n + kKeepHead)); if (!b) return false;
    Head h{kMark, number_ + 1, 0, version, 0, static_cast<uint32_t>(n)}; std::memcpy(b, &h, sizeof h); std::memcpy(b + kKeepHead, data, n);
    h.crc = Crc32(b, n + kKeepHead); std::memcpy(b, &h, sizeof h);
    char name[16]; std::snprintf(name, sizeof name, "%.10s.%c", name_, h.number & 1 ? '1' : '0');
    const bool ok = out.Save(name, b, n + kKeepHead); if (ok) number_ = h.number;
    if (!desk_) std::free(b);
    return ok;
}

namespace {
// The file is compressed by runs alone: the colour before (three bytes back) again and again, which is what pixels of two by two are made of.
struct Zip {
    void (*put)(void*, const uint8_t*, int); void* to; uint8_t out[512]; int n = 0; int total = 0; uint32_t crc = 0, bits = 0; int held = 0; uint32_t a = 1, b = 0;
    void Flush() { if (n) { crc = Crc32(out, n, crc); put(to, out, n); total += n; n = 0; } }
    void Byte(uint8_t v) { out[n++] = v; if (n == sizeof out) Flush(); }
    void Word(uint32_t v) { for (int s = 24; s >= 0; s -= 8) Byte(static_cast<uint8_t>(v >> s)); }
    void Bits(uint32_t v, int c) { bits |= v << held; held += c; while (held >= 8) { Byte(static_cast<uint8_t>(bits)); bits >>= 8; held -= 8; } }
    void Code(uint32_t v, int c) { uint32_t r = 0; for (int i = 0; i < c; ++i) r |= (v >> i & 1) << (c - 1 - i); Bits(r, c); }      // Huffman codes stand the other way round
    void Letter(int s) { if (s < 144) Code(0x30 + s, 8); else if (s < 256) Code(0x190 + s - 144, 9); else if (s < 280) Code(s - 256, 7); else Code(0xc0 + s - 280, 8); }
    void Run(int len) {      // 3..258 bytes, from three bytes back
        static constexpr uint16_t base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static constexpr uint8_t extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        int k = 28; while (base[k] > len) --k; if (k == 27 && len == 258) k = 28;
        Letter(257 + k); if (extra[k]) Bits(len - base[k], extra[k]); Code(2, 5);
    }
};
}  // namespace
int WritePng(const Pen& p, void (*put)(void*, const uint8_t*, int), void* to) {
    const int W = p.w * 2, H = p.h * 2, row = 1 + W * 3; auto* line = static_cast<uint8_t*>(std::malloc(row * 2)); if (!line) return 0;
    auto* z = static_cast<Zip*>(std::calloc(1, sizeof(Zip))); if (!z) { std::free(line); return 0; }
    z->put = put; z->to = to; z->a = 1;
    // the data goes out as one chunk; its length stands in front of it, so it is made twice: first only counted
    int length = 0;
    static constexpr uint8_t kSign[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) {
            for (uint8_t v : kSign) z->Byte(v);
            z->Word(13); z->Flush(); z->crc = 0; for (char c : {'I', 'H', 'D', 'R'}) z->Byte(c); z->Word(W); z->Word(H); for (uint8_t v : {8, 2, 0, 0, 0}) z->Byte(v); z->Flush(); z->Word(z->crc);
            z->Word(length); z->Flush();
        } else z->put = [](void*, const uint8_t*, int) {};
        z->crc = 0; z->total = 0; z->a = 1; z->b = 0; z->bits = 0; z->held = 0;
        for (char c : {'I', 'D', 'A', 'T'}) z->Byte(c);
        z->Byte(0x78); z->Byte(1); z->Bits(1, 1); z->Bits(1, 2);
        for (int y = 0; y < p.h; ++y) {
            line[0] = 0; for (int x = 0; x < p.w; ++x) for (int k = 0; k < 2; ++k) { const uint32_t c = p.data[y * p.w + x]; uint8_t* d = line + 1 + (x * 2 + k) * 3; d[0] = c >> 16; d[1] = c >> 8; d[2] = c; }
            line[row] = 2; std::memset(line + row + 1, 0, row - 1);      // the second row: as the one above
            for (int i = 0; i < row * 2; ++i) { z->a += line[i]; if (z->a >= 65521) z->a -= 65521; z->b += z->a; if (z->b >= 65521) z->b -= 65521; }
            for (int i = 0; i < row * 2;) { int m = 0; if (i >= 3) while (i + m < row * 2 && m < 258 && line[i + m] == line[i + m - 3]) ++m; if (m >= 3) z->Run(m), i += m; else z->Letter(line[i++]); }
        }
        z->Letter(256); if (z->held) z->Bits(0, 8 - z->held); z->Word(z->b << 16 | z->a); z->Flush();
        if (!pass) length = z->total - 4, z->n = 0, z->put = put, z->total = 0;
    }
    const uint32_t crc = z->crc; z->Word(crc); z->Word(0); z->Flush(); z->crc = 0; for (char c : {'I', 'E', 'N', 'D'}) z->Byte(c); z->Flush(); z->Word(z->crc); z->Flush();
    const int total = length + 57; std::free(z); std::free(line); return total;
}

}  // namespace games
