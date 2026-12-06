// Text encodings and content identifiers: base64url without padding (hub
// wire 3, CORE-E5), base32 lower case (multibase 'b'), and ANet CIDs.
#pragma once

#include <cstddef>
#include <cstdint>

#include "util.h"

namespace anetlite {

size_t b64url_len(size_t n);
// Writes b64url_len(n) characters and a NUL terminator.
void b64url_encode(const uint8_t* p, size_t n, char* out);
bool b64url_append(Buf& out, const uint8_t* p, size_t n);
// Strict decode: alphabet only, no padding, no stray bits. Returns false on
// any deviation. out must hold n*3/4 bytes.
bool b64url_decode(const char* s, size_t n, uint8_t* out, size_t* out_len);
bool b64url_decode_buf(Span s, Buf& out);

// Incremental base64url decoder for streamed JSON strings.
class B64Stream {
public:
    // Feeds characters; decoded bytes are written to out (capacity >= n).
    // Returns false on a character outside the alphabet.
    bool feed(const char* s, size_t n, uint8_t* out, size_t* out_len);
    // Checks the tail (no 1-character remainder, no stray bits).
    bool finish(uint8_t* out, size_t* out_len);
    void reset() { acc_ = 0; bits_ = 0; count_ = 0; }

private:
    uint32_t acc_ = 0;
    int bits_ = 0;
    size_t count_ = 0;
};

// CIDv1, sha2-256 multihash. AIDs are dag-cbor CIDs of an inception preimage.
constexpr size_t kCidTextLen = 59;  // "b" + 58 base32 characters
constexpr uint8_t kCodecDagCbor = 0x71;
constexpr uint8_t kCodecRaw = 0x55;
// Writes the text CID of a SHA-256 digest; out must hold kCidTextLen + 1.
void cid_from_digest(uint8_t codec, const uint8_t digest[32], char* out);
void cid_of(uint8_t codec, const uint8_t* data, size_t n, char* out);
// Parses a text CID (dag-cbor or raw) into its digest. Canonical spelling only.
bool cid_parse(const char* s, size_t n, uint8_t* codec, uint8_t digest[32]);
bool valid_aid(const char* s, size_t n);
inline bool valid_aid(Span s) { return valid_aid(reinterpret_cast<const char*>(s.p), s.n); }

}  // namespace anetlite
