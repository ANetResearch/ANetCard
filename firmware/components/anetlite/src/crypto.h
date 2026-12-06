// Cryptographic primitives of anetlite.
//
//   SHA-256          portable implementation with access to the chaining state
//                    (the registration proof of work hashes from a midstate);
//                    with ANETLITE_SHA256_PSA the incremental API runs on PSA
//                    Crypto (mbedTLS) instead.
//   HMAC/HKDF-SHA256 RFC 2104 / RFC 5869 on top of SHA-256.
//   SHA-512, Ed25519 Monocypher (RFC 8032 Ed25519 in monocypher-ed25519.c).
//   X25519           Monocypher (RFC 7748).
//   ChaCha20-Poly1305 RFC 8439 AEAD, incremental in both directions, from the
//                    Monocypher ChaCha20 and Poly1305 primitives.
#pragma once

#include <cstddef>
#include <cstdint>

#include "util.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"

#ifdef ANETLITE_SHA256_PSA
#include <psa/crypto.h>
#endif

namespace anetlite {

// ---- SHA-256 -------------------------------------------------------------

// The raw compression state, used by the proof of work.
struct Sha256State {
    uint32_t h[8];
};
void sha256_init_state(Sha256State* s);
void sha256_compress(Sha256State* s, const uint8_t block[64]);

class Sha256 {
public:
    Sha256() { reset(); }
    ~Sha256();
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;
    void reset();
    void update(const void* data, size_t n);
    void update(Span s) { update(s.p, s.n); }
    void update_str(const char* s);
    void update_byte(uint8_t b) { update(&b, 1); }
    void final(uint8_t out[32]);

private:
#ifdef ANETLITE_SHA256_PSA
    psa_hash_operation_t op_;
    bool active_ = false;
#else
    Sha256State st_;
    uint8_t buf_[64];
    size_t used_ = 0;
    uint64_t total_ = 0;
#endif
};

void sha256(const void* data, size_t n, uint8_t out[32]);

class HmacSha256 {
public:
    HmacSha256(const uint8_t* key, size_t key_len);
    ~HmacSha256() { wipe(okey_, sizeof okey_); }
    void update(const void* d, size_t n) { inner_.update(d, n); }
    void update(Span s) { inner_.update(s); }
    void update_byte(uint8_t b) { inner_.update_byte(b); }
    void final(uint8_t out[32]);

private:
    Sha256 inner_;
    uint8_t okey_[64];
};

void hmac_sha256(const uint8_t* key, size_t key_len, const void* msg, size_t n, uint8_t out[32]);
void hkdf_extract(const uint8_t* salt, size_t salt_len, const uint8_t* ikm, size_t ikm_len, uint8_t prk[32]);
// Expands with info given as up to three concatenated parts (any may be empty).
bool hkdf_expand(const uint8_t prk[32], Span info1, Span info2, Span info3, uint8_t* out, size_t out_len);
inline bool hkdf_expand(const uint8_t prk[32], Span info, uint8_t* out, size_t out_len) {
    return hkdf_expand(prk, info, Span(), Span(), out, out_len);
}

// ---- SHA-512 (Ed25519's hash) ---------------------------------------------

class Sha512 {
public:
    Sha512();
    ~Sha512();
    void update(const void* d, size_t n);
    void final(uint8_t out[64]);

private:
    crypto_sha512_ctx ctx_;
};

// ---- Ed25519 --------------------------------------------------------------

// Key pair from a 32-byte seed. sk is seed || public key (64 bytes).
void ed25519_keypair(const uint8_t seed[32], uint8_t sk[64], uint8_t pk[32]);
void ed25519_public(const uint8_t seed[32], uint8_t pk[32]);
void ed25519_sign(const uint8_t sk[64], const uint8_t* msg, size_t n, uint8_t sig[64]);
bool ed25519_verify(const uint8_t pk[32], const uint8_t* msg, size_t n, const uint8_t sig[64]);

// A message produced on demand: write() feeds the whole message, in order,
// into the given hash. Used to sign and verify preimages without keeping
// them in memory. It may be called more than once and must produce the same
// bytes every time.
class MsgWriter {
public:
    virtual ~MsgWriter() = default;
    virtual void write(Sha512& h) const = 0;
};
void ed25519_sign_stream(const uint8_t sk[64], const MsgWriter& m, uint8_t sig[64]);
bool ed25519_verify_stream(const uint8_t pk[32], const MsgWriter& m, const uint8_t sig[64]);
// Points of small order (the eight torsion points, in their canonical and
// non-canonical encodings): keys a peer may not use.
bool ed25519_small_order(const uint8_t pk[32]);

// ---- X25519 ---------------------------------------------------------------

void x25519_public(const uint8_t sk[32], uint8_t pk[32]);
// Returns false when the shared secret is all zero (a low-order point).
bool x25519(const uint8_t sk[32], const uint8_t pk[32], uint8_t shared[32]);

// ---- ChaCha20-Poly1305 (RFC 8439), incremental ----------------------------

class ChaChaPoly {
public:
    ChaChaPoly() = default;
    ~ChaChaPoly();
    void start(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aad_len);
    // Encrypts (or decrypts) n bytes in place or from in to out. Any chunk
    // size; the keystream position carries over.
    void encrypt(const uint8_t* in, uint8_t* out, size_t n);
    void decrypt(const uint8_t* in, uint8_t* out, size_t n);
    void tag(uint8_t out[16]);              // after the last encrypt
    bool verify(const uint8_t expect[16]);  // after the last decrypt
    uint64_t length() const { return ct_len_; }

private:
    void xor_stream(const uint8_t* in, uint8_t* out, size_t n);
    void finish(uint8_t out[16]);
    uint8_t key_[32];
    uint8_t nonce_[12];
    uint32_t ctr_ = 1;
    uint8_t ks_[64];
    size_t ks_pos_ = 64;
    uint64_t aad_len_ = 0, ct_len_ = 0;
    crypto_poly1305_ctx poly_;
};

bool chachapoly_seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aad_len,
                     const uint8_t* pt, size_t n, uint8_t* out /* n + 16 */);
bool chachapoly_open(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aad_len,
                     const uint8_t* ct, size_t n /* includes tag */, uint8_t* out /* n - 16 */);

}  // namespace anetlite
