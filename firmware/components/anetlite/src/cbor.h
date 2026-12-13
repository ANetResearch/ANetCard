// CoreDet-CBOR (RFC 8949 section 4.2 plus the ANet restrictions: no tags,
// no floats, definite lengths, shortest heads, map keys in bytewise order of
// their encodings). ANet objects are maps with unsigned integer keys, so the
// key order is ascending numeric order.
#pragma once

#include <cstddef>
#include <cstdint>

#include "util.h"

namespace anetlite {

enum : uint8_t {
    kMajUint = 0,
    kMajNint = 1,
    kMajBytes = 2,
    kMajText = 3,
    kMajArray = 4,
    kMajMap = 5,
    kMajTag = 6,
    kMajSimple = 7,
};

size_t cbor_head_len(uint64_t v);
// Writes a head into out (at most 9 bytes); returns its length.
size_t cbor_head(uint8_t major, uint64_t v, uint8_t* out);

class CborW {
public:
    explicit CborW(Buf& b) : b_(b) {}
    void head(uint8_t major, uint64_t v);
    void uint(uint64_t v) { head(kMajUint, v); }
    void integer(int64_t v);
    void bytes(Span s) { head(kMajBytes, s.n); b_.append(s); }
    void bytes(const uint8_t* p, size_t n) { bytes(Span(p, n)); }
    void text(Span s) { head(kMajText, s.n); b_.append(s); }
    void text(const char* s) { text(Span(s)); }
    void map(size_t n) { head(kMajMap, n); }
    void array(size_t n) { head(kMajArray, n); }
    void boolean(bool v) { b_.push(v ? 0xf5 : 0xf4); }
    void null() { b_.push(0xf6); }
    void raw(Span s) { b_.append(s); }
    // Map entry helpers (key, value).
    void kv_uint(uint64_t k, uint64_t v) { uint(k); uint(v); }
    void kv_text(uint64_t k, Span v) { uint(k); text(v); }
    void kv_bytes(uint64_t k, Span v) { uint(k); bytes(v); }
    bool ok() const { return b_.ok(); }
    Buf& buf() { return b_; }

private:
    Buf& b_;
};

// In-memory reader. Every read checks the CoreDet head rules; a failure sets
// the sticky error flag and returns false.
class CborR {
public:
    CborR() = default;
    explicit CborR(Span s) : p_(s.p), n_(s.n) {}
    bool head(uint8_t* major, uint64_t* arg);
    bool peek(uint8_t* major) const;
    bool uint(uint64_t* v);
    bool integer(int64_t* v);
    bool bytes(Span* v);
    bool text(Span* v);
    bool map(size_t* n);
    bool array(size_t* n);
    bool boolean(bool* v);
    bool null();
    bool skip();
    // The raw encoding of the next item.
    bool item(Span* raw);
    bool at_end() const { return pos_ == n_; }
    size_t pos() const { return pos_; }
    bool fail() { err_ = true; return false; }
    bool error() const { return err_; }
    // Allows the internal hole tag (skeleton buffers only).
    void allow_holes(bool v) { holes_ = v; }

private:
    bool need(size_t k) { if (n_ - pos_ < k) { err_ = true; return false; } return true; }
    const uint8_t* p_ = nullptr;
    size_t n_ = 0, pos_ = 0;
    bool err_ = false;
    bool holes_ = false;
    int depth_ = 0;
};

// A map with unsigned integer keys read into (key, raw value) pairs; keys must
// be strictly ascending (canonical order, no duplicates).
struct MapEntry {
    uint64_t key;
    Span raw;
};
class CborMap {
public:
    static constexpr int kMax = 24;
    bool parse(Span m, bool allow_holes = false);
    const Span* get(uint64_t key) const;
    bool has(uint64_t key) const { return get(key) != nullptr; }
    // Typed getters: false when absent or of another type.
    bool get_uint(uint64_t key, uint64_t* v) const;
    bool get_int(uint64_t key, int64_t* v) const;
    bool get_text(uint64_t key, Span* v) const;
    bool get_bytes(uint64_t key, Span* v) const;
    bool get_bool(uint64_t key, bool* v) const;
    // Every key is in [0, limit) or listed; returns false otherwise.
    bool keys_within(const uint64_t* allowed, int n) const;
    int count() const { return n_; }
    const MapEntry& at(int i) const { return e_[i]; }

private:
    MapEntry e_[kMax];
    int n_ = 0;
};

bool utf8_valid(const uint8_t* p, size_t n);
inline bool utf8_valid(Span s) { return utf8_valid(s.p, s.n); }

// Whether v is exactly one item that ANetCore's decoder (coredet over
// fxamacker/cbor 2.9: tags forbidden, repeated map keys refused, defaults
// otherwise) takes as a generic value: the rule for the values ANetCore keeps
// as received, inner key 14 (the grant, CORE-K4) and inner keys 64 and above.
// Heads of any length; definite lengths only; no tag; no reserved initial
// byte; simple values other than a two-byte one below 32; floats, NaN and
// infinities; text in valid UTF-8; at most max_depth nested containers and
// 131072 entries per container; map keys that are not arrays, maps or
// negative integers below -2^63, and no two keys equal as decoded values
// (an unsigned integer, a negative integer, a text, a byte string, a float
// compared as a double where NaN equals nothing and -0 equals 0, a boolean,
// null and undefined as one value, a simple value). The work is linear in
// the size of v, apart from sorting the keys of a map of more than 16 keys:
// each key's offset is recorded as it is read, and a map's keys are compared
// when the map is complete. The offsets of the keys of the maps still open
// live in 512 bytes of stack (256 keys), beyond that in a heap buffer that
// doubles as keys arrive and stops at the keys the rest of v can hold, at
// most v.n bytes (a failure counts in alloc_failures and refuses the
// value). steps, when given, receives the heads read.
bool cbor_generic_ok(Span v, int max_depth, size_t* steps = nullptr);

// The internal tag marking a hole in a skeleton buffer (a string streamed
// elsewhere); never valid on the wire, since CoreDet forbids tags.
constexpr uint64_t kHoleTag = 0x414e4c;  // 'ANL'

}  // namespace anetlite
