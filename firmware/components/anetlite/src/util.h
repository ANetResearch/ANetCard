// Internal helpers of anetlite: an owned byte buffer, a byte view, and small
// encoding helpers. No exceptions, no STL containers: every allocation goes
// through malloc/realloc so that an out-of-memory condition is a value the
// caller can check (Buf::ok()).
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace anetlite {

struct Span {
    const uint8_t* p = nullptr;
    size_t n = 0;
    Span() = default;
    Span(const uint8_t* p_, size_t n_) : p(p_), n(n_) {}
    Span(const char* s) : p(reinterpret_cast<const uint8_t*>(s)), n(s ? strlen(s) : 0) {}
    bool eq(Span o) const { return n == o.n && (n == 0 || memcmp(p, o.p, n) == 0); }
    bool eq(const char* s) const { return eq(Span(s)); }
};

// Owned, growable byte buffer. Move-only. A failed allocation sets the
// sticky oom flag; later appends become no-ops.
//
// Allocations that failed since boot. A message that could not be opened
// while one failed is left for a later poll instead of being refused.
inline std::atomic<uint32_t>& alloc_failures() {
    static std::atomic<uint32_t> n{0};
    return n;
}

class Buf {
public:
    Buf() = default;
    explicit Buf(size_t reserve_bytes) { reserve(reserve_bytes); }
    ~Buf() { release(); }
    Buf(const Buf&) = delete;
    Buf& operator=(const Buf&) = delete;
    Buf(Buf&& o) noexcept : p_(o.p_), n_(o.n_), cap_(o.cap_), oom_(o.oom_) { o.p_ = nullptr; o.n_ = o.cap_ = 0; o.oom_ = false; }
    Buf& operator=(Buf&& o) noexcept {
        if (this != &o) {
            release();
            p_ = o.p_; n_ = o.n_; cap_ = o.cap_; oom_ = o.oom_;
            o.p_ = nullptr; o.n_ = o.cap_ = 0; o.oom_ = false;
        }
        return *this;
    }

    // Grows to exactly want bytes (no slack): for sizes known in advance.
    bool reserve_exact(size_t want) {
        if (oom_) return false;
        if (want <= cap_) return true;
        void* q = realloc(p_, want);
        if (!q) { oom_ = true; alloc_failures().fetch_add(1, std::memory_order_relaxed); return false; }
        p_ = static_cast<uint8_t*>(q);
        cap_ = want;
        return true;
    }
    bool reserve(size_t want) {
        if (oom_) return false;
        if (want <= cap_) return true;
        size_t nc = cap_ ? cap_ : 32;
        while (nc < want) nc = nc + nc / 2 + 16;
        void* q = realloc(p_, nc);
        if (!q) { oom_ = true; alloc_failures().fetch_add(1, std::memory_order_relaxed); return false; }
        p_ = static_cast<uint8_t*>(q);
        cap_ = nc;
        return true;
    }
    bool append(const void* d, size_t len) {
        if (len == 0) return !oom_;
        if (!reserve(n_ + len)) return false;
        memcpy(p_ + n_, d, len);
        n_ += len;
        return true;
    }
    bool append(Span s) { return append(s.p, s.n); }
    bool append_str(const char* s) { return append(s, strlen(s)); }
    bool push(uint8_t b) { return append(&b, 1); }
    bool append_zeros(size_t len) {
        if (!reserve(n_ + len)) return false;
        memset(p_ + n_, 0, len);
        n_ += len;
        return true;
    }
    bool assign(const void* d, size_t len) { n_ = 0; return append(d, len); }
    bool resize(size_t len) {
        if (len > n_) return append_zeros(len - n_);
        n_ = len;
        return !oom_;
    }
    void clear() { n_ = 0; }
    // Wipes the contents (for secrets) and frees the memory.
    void wipe() {
        if (p_) {
            volatile uint8_t* v = p_;
            for (size_t i = 0; i < cap_; ++i) v[i] = 0;
        }
        release();
    }
    void release() {
        free(p_);
        p_ = nullptr;
        n_ = cap_ = 0;
        oom_ = false;
    }
    uint8_t* data() { return p_; }
    const uint8_t* data() const { return p_; }
    size_t size() const { return n_; }
    bool empty() const { return n_ == 0; }
    bool ok() const { return !oom_; }
    Span span() const { return Span(p_, n_); }
    const char* c_str() {  // NUL-terminated view (not counted in size)
        if (!reserve(n_ + 1)) return "";
        p_[n_] = 0;
        return reinterpret_cast<const char*>(p_);
    }

private:
    uint8_t* p_ = nullptr;
    size_t n_ = 0, cap_ = 0;
    bool oom_ = false;
};

inline void wipe(void* p, size_t n) {
    volatile uint8_t* v = static_cast<volatile uint8_t*>(p);
    while (n--) *v++ = 0;
}

inline void put_be64(uint8_t* o, uint64_t v) {
    for (int i = 7; i >= 0; --i) { o[i] = static_cast<uint8_t>(v); v >>= 8; }
}
inline void put_be32(uint8_t* o, uint32_t v) {
    o[0] = static_cast<uint8_t>(v >> 24); o[1] = static_cast<uint8_t>(v >> 16);
    o[2] = static_cast<uint8_t>(v >> 8); o[3] = static_cast<uint8_t>(v);
}
inline uint32_t get_be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
inline void put_le64(uint8_t* o, uint64_t v) {
    for (int i = 0; i < 8; ++i) { o[i] = static_cast<uint8_t>(v); v >>= 8; }
}

// Constant-time comparison.
inline bool ct_equal(const uint8_t* a, const uint8_t* b, size_t n) {
    uint8_t d = 0;
    for (size_t i = 0; i < n; ++i) d |= a[i] ^ b[i];
    return d == 0;
}

// Decimal text of an unsigned integer; returns the length (buffer >= 21).
inline size_t u64_to_dec(uint64_t v, char* out) {
    char tmp[21];
    size_t n = 0;
    do { tmp[n++] = static_cast<char>('0' + v % 10); v /= 10; } while (v);
    for (size_t i = 0; i < n; ++i) out[i] = tmp[n - 1 - i];
    out[n] = 0;
    return n;
}

// Hex encode (lower case); out must hold 2n+1.
inline void hex_encode(const uint8_t* p, size_t n, char* out) {
    static const char* d = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) { out[2 * i] = d[p[i] >> 4]; out[2 * i + 1] = d[p[i] & 15]; }
    out[2 * n] = 0;
}

}  // namespace anetlite
