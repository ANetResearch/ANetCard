// Hub request authentication (relayauth v2), first-contact sessions, the
// registration proof of work (regpow) and directory boxes (dirbox).
#pragma once

#include <cstddef>
#include <cstdint>

#include "codec.h"
#include "crypto.h"
#include "util.h"

namespace anetlite {

// ---- relayauth v2 --------------------------------------------------------------------

// The Ed25519 signature over
// "anet-relay/v2/<action>/<aid>/<hub>/<ts>/" + b64url(SHA-256(method 0 path 0 body)).
// body_digest is SHA-256(method || 0 || path || 0 || body), which the caller
// computes (a large body is hashed as it is produced).
void relay_body_digest(const char* method, const char* path, Span body, uint8_t out[32]);
void relay_sign(const uint8_t sk64[64], const char* action, const char* aid, const char* hub, uint64_t ts,
                const uint8_t body_digest[32], uint8_t sig[64]);

// ---- sessions -----------------------------------------------------------------------

// Opens the session key the hub sealed to epk: HPKE base mode with info
// "anet-sess-key/v1" 0 hub 0 sid.
bool session_open_key(const uint8_t esk[32], const char* hub, const uint8_t sid[16], const uint8_t enc[32], Span ct,
                      uint8_t k_sess[32]);
// The session MAC over a send.
void session_mac(const uint8_t k_sess[32], const uint8_t sid[16], uint64_t ts, const char* method, const char* path,
                 const char* home, const uint8_t body_sha256[32], uint8_t mac[32]);

// ---- regpow -------------------------------------------------------------------------

constexpr int kPowBits = 22;

bool pow_check(const char* hub, const char* aid, const uint8_t seed[32], const uint8_t* nonce, size_t n, int bits);

// Incremental search with an 8-byte big-endian counter nonce (as anet's
// daemon does). One SHA-256 compression per attempt (the 167-byte prefix is
// absorbed once).
class PowSearch {
public:
    bool init(const char* hub, const char* aid, const uint8_t seed[32], int bits, uint64_t start = 0);
    // Tries up to n counters. Returns true once a nonce is found.
    bool run(uint64_t n);
    bool found() const { return found_; }
    uint64_t counter() const { return ctr_; }
    void nonce(uint8_t out[8]) const { put_be64(out, ctr_); }

private:
    Sha256State mid_;
    uint8_t tail_[128];
    size_t tail_len_ = 0;   // bytes of the prefix after the absorbed blocks
    size_t blocks_ = 1;     // final blocks per attempt (1 or 2)
    int bits_ = kPowBits;
    uint64_t ctr_ = 0;
    bool found_ = false;
};

// ---- dirbox -------------------------------------------------------------------------

// h = SHA-256("anet-dir-hash/v1" 0 aid); K = HKDF(aid, nil, "anet-dir-box/v1").
void dir_hash(const char* aid, uint8_t h[32]);
void dir_box_key(const char* aid, uint8_t k[32]);

}  // namespace anetlite
