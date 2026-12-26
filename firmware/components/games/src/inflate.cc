// Unpacks what zlib has packed (raw deflate, RFC 1951), for texts that lie compressed in the program. One call, one block, no memory of its own but tables.
#include "inflate.h"

#include <cstring>

namespace games {
namespace {
constexpr int kFast = 9;      // codes up to this length are found in one look
struct Code { uint16_t fast[1 << kFast]; uint16_t count[16], symbol[288]; };      // fast: length << 9 | symbol; 0: longer, go bit by bit
struct Bits {
    const uint8_t *p, *end; uint32_t b = 0; int n = 0; bool bad = false;
    void Fill() { while (n <= 24) { b |= static_cast<uint32_t>(p < end ? *p : 0) << n; if (p > end + 8) bad = true; ++p; n += 8; } }
    int Get(int k) { if (!k) return 0; Fill(); const int v = b & ((1u << k) - 1); b >>= k; n -= k; return v; }
};
void Make(Code& c, const uint8_t* len, int n) {
    std::memset(&c, 0, sizeof c); for (int i = 0; i < n; ++i) ++c.count[len[i]]; c.count[0] = 0;
    uint16_t at[16] = {}, next[16] = {}; int code = 0; for (int i = 1; i < 16; ++i) { at[i] = static_cast<uint16_t>(at[i - 1] + (i > 1 ? c.count[i - 1] : 0)); code = (code + (i > 1 ? c.count[i - 1] : 0)) << 1; next[i] = static_cast<uint16_t>(code); }
    for (int i = 0; i < n; ++i) if (const int l = len[i]) { c.symbol[at[l]++] = static_cast<uint16_t>(i); const int v = next[l]++; if (l <= kFast) { int r = 0; for (int k = 0; k < l; ++k) r |= (v >> k & 1) << (l - 1 - k); for (; r < 1 << kFast; r += 1 << l) c.fast[r] = static_cast<uint16_t>(l << 9 | i); } }
}
int Next(Bits& s, const Code& c) {
    s.Fill(); if (const int f = c.fast[s.b & ((1 << kFast) - 1)]) { s.b >>= f >> 9; s.n -= f >> 9; return f & 511; }
    int code = 0, first = 0, at = 0; for (int l = 1; l < 16; ++l) { code |= s.b & 1; s.b >>= 1; --s.n; const int k = c.count[l]; if (code - k < first) return c.symbol[at + code - first]; at += k; first = (first + k) << 1; code <<= 1; }
    s.bad = true; return 256;
}
}  // namespace

int Inflate(const uint8_t* from, int n, uint8_t* to, int most) {
    static constexpr uint16_t lb[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258}, db[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static constexpr uint8_t le[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0}, de[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13}, order[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    static Code lit, dist; Bits s{from, from + n}; int out = 0;
    for (bool last = false; !last && !s.bad;) {
        last = s.Get(1); const int kind = s.Get(2); uint8_t len[320] = {};
        if (kind == 0) { const int skip = s.n & 7; s.b >>= skip; s.n -= skip; int k = s.Get(16); s.Get(16); while (k-- > 0 && out < most) to[out++] = static_cast<uint8_t>(s.Get(8)); continue; }
        if (kind == 1) { for (int i = 0; i < 288; ++i) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; Make(lit, len, 288); for (int i = 0; i < 30; ++i) len[i] = 5; Make(dist, len, 30); }
        else if (kind == 2) {
            const int hl = s.Get(5) + 257, hd = s.Get(5) + 1, hc = s.Get(4) + 4; for (int i = 0; i < hc; ++i) len[order[i]] = static_cast<uint8_t>(s.Get(3)); Make(lit, len, 19); std::memset(len, 0, sizeof len);
            for (int i = 0; i < hl + hd && !s.bad;) { const int v = Next(s, lit); if (v < 16) { len[i++] = static_cast<uint8_t>(v); continue; } const int what = v == 16 && i ? len[i - 1] : 0, k = v == 16 ? 3 + s.Get(2) : v == 17 ? 3 + s.Get(3) : 11 + s.Get(7); for (int j = 0; j < k && i < hl + hd; ++j) len[i++] = static_cast<uint8_t>(what); }
            Make(dist, len + hl, hd); Make(lit, len, hl);
        } else return -1;
        for (;;) {
            const int v = Next(s, lit); if (v < 256) { if (out >= most) return -1; to[out++] = static_cast<uint8_t>(v); continue; } if (v == 256 || s.bad) break; if (v > 285) return -1;
            const int l = lb[v - 257] + s.Get(le[v - 257]), d = Next(s, dist); if (d > 29) return -1; const int back = db[d] + s.Get(de[d]); if (back > out || out + l > most) return -1; for (int i = 0; i < l; ++i, ++out) to[out] = to[out - back];
        }
    }
    return s.bad ? -1 : out;
}
}  // namespace games
