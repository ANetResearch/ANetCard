// The Noise protocol framework (revision 34, noiseprotocol.org) as far as the card needs it: the patterns XXpsk3 and IK with X25519, ChaCha20-Poly1305
// and SHA-256. XXpsk3 makes two devices known to each other with the help of a secret both have; IK opens a channel between devices that know each other.
// Checked against the published vectors of cacophony: host/tests/test_noise.cc.
#pragma once

#include <cstddef>
#include <cstdint>

namespace anetlite {

enum class NoisePattern : uint8_t { kXXpsk3, kIK };
constexpr size_t kNoiseTag = 16;

class NoiseHandshake {
public:
    ~NoiseHandshake();
    // s: own static secret key. rs: the static public key of the other side (IK, initiator only). psk: 32 bytes (XXpsk3 only). e: 32 fresh random bytes.
    void Start(NoisePattern pattern, bool initiator, const uint8_t* prologue, size_t prologue_n, const uint8_t s[32], const uint8_t* rs, const uint8_t* psk, const uint8_t e[32]);
    // The next message; both return its length or that of the payload, -1 when something is wrong (the handshake is over then).
    int Write(const uint8_t* payload, size_t n, uint8_t* out, size_t size);
    int Read(const uint8_t* in, size_t n, uint8_t* payload, size_t size);
    bool Done() const { return step_ == count_ && step_ > 0; }
    const uint8_t* Remote() const { return rs_; }       // the static key of the other side, known after it was read
    const uint8_t* Hash() const { return h_; }          // binds to this very handshake
    void Split(uint8_t send[32], uint8_t receive[32]) const;

private:
    void MixHash(const uint8_t* p, size_t n);
    void MixKey(const uint8_t* p, size_t n);
    bool Dh(char token);
    bool Seal(const uint8_t* in, size_t n, uint8_t* out);
    bool Open(const uint8_t* in, size_t n, uint8_t* out);
    const char* Tokens(int step) const;
    NoisePattern pattern_{};
    bool initiator_ = false, keyed_ = false, bad_ = false;
    int step_ = 0, count_ = 0;
    uint64_t n_ = 0;
    uint8_t ck_[32], h_[32], k_[32], s_[32], sp_[32], e_[32], ep_[32], rs_[32], re_[32], psk_[32];
};

// A message of the open channel; `count` must never be used twice with one key. out has n + 16 or n - 16 bytes.
bool noise_seal(const uint8_t key[32], uint64_t count, const uint8_t* ad, size_t ad_n, const uint8_t* in, size_t n, uint8_t* out);
bool noise_open(const uint8_t key[32], uint64_t count, const uint8_t* ad, size_t ad_n, const uint8_t* in, size_t n, uint8_t* out);
void noise_public(const uint8_t secret[32], uint8_t out[32]);
void noise_hash(const char* label, const char* text, uint8_t out[32]);   // SHA-256 of both
void noise_digest(const uint8_t* p, size_t n, uint8_t out[32]);

}  // namespace anetlite
