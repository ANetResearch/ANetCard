#include "codec.h"

#include <cstring>

#include "crypto.h"

namespace anetlite {

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

static int b64_val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '-') return 62;
    if (c == '_') return 63;
    return -1;
}

size_t b64url_len(size_t n) { return (n / 3) * 4 + (n % 3 == 0 ? 0 : n % 3 + 1); }

void b64url_encode(const uint8_t* p, size_t n, char* out) {
    size_t o = 0, i = 0;
    for (; i + 3 <= n; i += 3) {
        uint32_t v = (uint32_t(p[i]) << 16) | (uint32_t(p[i + 1]) << 8) | p[i + 2];
        out[o++] = kB64[v >> 18];
        out[o++] = kB64[(v >> 12) & 63];
        out[o++] = kB64[(v >> 6) & 63];
        out[o++] = kB64[v & 63];
    }
    if (n - i == 1) {
        uint32_t v = uint32_t(p[i]) << 16;
        out[o++] = kB64[v >> 18];
        out[o++] = kB64[(v >> 12) & 63];
    } else if (n - i == 2) {
        uint32_t v = (uint32_t(p[i]) << 16) | (uint32_t(p[i + 1]) << 8);
        out[o++] = kB64[v >> 18];
        out[o++] = kB64[(v >> 12) & 63];
        out[o++] = kB64[(v >> 6) & 63];
    }
    out[o] = 0;
}

bool b64url_append(Buf& out, const uint8_t* p, size_t n) {
    size_t len = b64url_len(n);
    size_t at = out.size();
    if (!out.resize(at + len + 1)) return false;
    b64url_encode(p, n, reinterpret_cast<char*>(out.data() + at));
    out.resize(at + len);
    return true;
}

bool B64Stream::feed(const char* s, size_t n, uint8_t* out, size_t* out_len) {
    size_t o = 0;
    for (size_t i = 0; i < n; ++i) {
        int v = b64_val(s[i]);
        if (v < 0) return false;
        acc_ = (acc_ << 6) | uint32_t(v);
        bits_ += 6;
        ++count_;
        if (bits_ >= 8) {
            bits_ -= 8;
            out[o++] = static_cast<uint8_t>(acc_ >> bits_);
            acc_ &= (1u << bits_) - 1;
        }
    }
    *out_len = o;
    return true;
}

bool B64Stream::finish(uint8_t* out, size_t* out_len) {
    (void)out;
    *out_len = 0;
    if (count_ % 4 == 1) return false;
    // Remaining bits must be zero (one spelling per value).
    if (acc_ != 0) return false;
    reset();
    return true;
}

bool b64url_decode(const char* s, size_t n, uint8_t* out, size_t* out_len) {
    B64Stream d;
    size_t a = 0, b = 0;
    if (!d.feed(s, n, out, &a)) return false;
    if (!d.finish(out + a, &b)) return false;
    *out_len = a + b;
    return true;
}

bool b64url_decode_buf(Span s, Buf& out) {
    out.clear();
    if (!out.resize(s.n * 3 / 4 + 3)) return false;
    size_t len = 0;
    if (!b64url_decode(reinterpret_cast<const char*>(s.p), s.n, out.data(), &len)) return false;
    out.resize(len);
    return true;
}

// ---- base32 lower (RFC 4648 alphabet, lower case, no padding) ------------------

static const char kB32[] = "abcdefghijklmnopqrstuvwxyz234567";

static void b32_encode(const uint8_t* p, size_t n, char* out) {
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0;
    for (size_t i = 0; i < n; ++i) {
        acc = (acc << 8) | p[i];
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            out[o++] = kB32[(acc >> bits) & 31];
        }
        acc &= (1u << bits) - 1;
    }
    if (bits) out[o++] = kB32[(acc << (5 - bits)) & 31];
    out[o] = 0;
}

static bool b32_decode(const char* s, size_t n, uint8_t* out, size_t cap, size_t* out_len) {
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0;
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        int v;
        if (c >= 'a' && c <= 'z') v = c - 'a';
        else if (c >= '2' && c <= '7') v = c - '2' + 26;
        else return false;
        acc = (acc << 5) | uint32_t(v);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            if (o >= cap) return false;
            out[o++] = static_cast<uint8_t>(acc >> bits);
            acc &= (1u << bits) - 1;
        }
    }
    if (acc != 0) return false;  // stray bits: not the canonical spelling
    *out_len = o;
    return true;
}

void cid_from_digest(uint8_t codec, const uint8_t digest[32], char* out) {
    uint8_t raw[36] = {0x01, codec, 0x12, 0x20};
    memcpy(raw + 4, digest, 32);
    out[0] = 'b';
    b32_encode(raw, sizeof raw, out + 1);
}

void cid_of(uint8_t codec, const uint8_t* data, size_t n, char* out) {
    uint8_t d[32];
    sha256(data, n, d);
    cid_from_digest(codec, d, out);
}

bool cid_parse(const char* s, size_t n, uint8_t* codec, uint8_t digest[32]) {
    if (n != kCidTextLen || s[0] != 'b') return false;
    uint8_t raw[40];
    size_t len = 0;
    if (!b32_decode(s + 1, n - 1, raw, sizeof raw, &len) || len != 36) return false;
    if (raw[0] != 0x01 || (raw[1] != kCodecDagCbor && raw[1] != kCodecRaw) || raw[2] != 0x12 || raw[3] != 0x20)
        return false;
    *codec = raw[1];
    memcpy(digest, raw + 4, 32);
    return true;
}

bool valid_aid(const char* s, size_t n) {
    uint8_t codec, d[32];
    return cid_parse(s, n, &codec, d) && codec == kCodecDagCbor;
}

}  // namespace anetlite
