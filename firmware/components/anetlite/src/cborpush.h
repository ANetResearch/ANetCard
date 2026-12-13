// Push parser for CoreDet-CBOR with integer map keys. Bytes arrive in pieces;
// the parser keeps a "skeleton" (the item heads and the strings it is told to
// buffer, byte for byte as received) and hands strings it is told to stream
// to its handler. A streamed or skipped string leaves a hole marker in the
// skeleton: the internal tag kHoleTag followed by the hole number.
#pragma once

#include <cstddef>
#include <cstdint>

#include "util.h"

namespace anetlite {

struct CborPath {
    uint64_t key;    // in a map: the key of the current value
    uint32_t index;  // in an array: index of the current item
    uint32_t left;   // items left in the container (at most 2^24)
    uint32_t start;  // skeleton offset of the container head
    bool map;        // container kind
    bool at_key;     // the next item of a map is a key
};

enum class StrAction : uint8_t { Buffer, Stream, Skip };

class CborPushHandler {
public:
    virtual ~CborPushHandler() = default;
    // A string head (major 2 or 3, length > 0). path[depth-1] names where it is
    // (depth 0: the top-level item itself).
    virtual StrAction on_string(const CborPath* path, int depth, uint8_t major, uint64_t len) {
        (void)path; (void)depth; (void)major; (void)len;
        return StrAction::Buffer;
    }
    virtual bool on_stream(const CborPath* path, int depth, const uint8_t* p, size_t n) {
        (void)path; (void)depth; (void)p; (void)n;
        return true;
    }
    virtual bool on_stream_end(const CborPath* path, int depth) { (void)path; (void)depth; return true; }
    // Whether the map value about to start at path[depth-1] is taken raw: kept
    // in the skeleton byte for byte as one item, whatever the length of its
    // heads, with definite lengths only, no tag, no reserved or misplaced
    // initial byte, no two-byte simple value below 32 and at most 131072
    // entries per container. No other callback runs inside it; on_item
    // reports it whole, and the handler checks the rest there.
    virtual bool raw_value(const CborPath* path, int depth) {
        (void)path; (void)depth;
        return false;
    }
    // A complete item inside a container (map values only, not keys), with
    // its skeleton slice [start, end).
    virtual bool on_item(const CborPath* path, int depth, size_t start, size_t end) {
        (void)path; (void)depth; (void)start; (void)end;
        return true;
    }
};

class CborPush {
public:
    static constexpr int kMaxDepth = 8;
    static constexpr uint64_t kRawMaxEntries = 131072;  // per container of a raw value
    CborPush(CborPushHandler& h, size_t skeleton_cap) : h_(h), cap_(skeleton_cap) {}
    bool feed(const uint8_t* p, size_t n);
    bool done() const { return done_ && !err_; }
    bool error() const { return err_; }
    const Buf& skeleton() const { return sk_; }
    Buf& skeleton() { return sk_; }
    uint32_t holes() const { return holes_; }
    // Bytes consumed so far (the item's total length when done()).
    uint64_t consumed() const { return consumed_; }

private:
    bool head_complete();
    bool item_complete(size_t start);
    bool raw_feed(const uint8_t* p, size_t n, size_t* used);
    bool raw_head();
    bool put(const uint8_t* p, size_t n);
    bool fail() { err_ = true; return false; }

    CborPushHandler& h_;
    size_t cap_;
    Buf sk_;
    CborPath st_[kMaxDepth];
    int depth_ = 0;
    uint8_t hb_[9];
    size_t hlen_ = 0, hneed_ = 0;
    // String in progress.
    bool in_str_ = false;
    uint64_t str_left_ = 0;
    StrAction act_ = StrAction::Buffer;
    size_t str_start_ = 0;
    uint32_t holes_ = 0;
    // Raw value in progress: items still to start, string bytes left.
    bool raw_ = false;
    uint64_t raw_pending_ = 0, raw_str_ = 0;
    size_t raw_start_ = 0;
    bool done_ = false;
    bool err_ = false;
    uint64_t consumed_ = 0;
};

// Builds the hole marker for hole number i into out (at most 14 bytes).
size_t cbor_hole_marker(uint32_t i, uint8_t* out);

}  // namespace anetlite
