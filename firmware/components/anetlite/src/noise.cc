#include "anetlite/noise.h"

#include <cstring>

#include "crypto.h"

namespace anetlite {
namespace {

void Nonce(uint64_t n, uint8_t out[12]) {
    std::memset(out, 0, 4);
    for (int i = 0; i < 8; ++i) out[4 + i] = static_cast<uint8_t>(n >> (8 * i));
}

// HKDF of the framework: two or three outputs of 32 bytes.
void Hkdf(const uint8_t ck[32], const uint8_t* in, size_t n, uint8_t* a, uint8_t* b, uint8_t* c) {
    uint8_t temp[32], block[33] = {}, out[32];
    hmac_sha256(ck, 32, n ? in : block, n, temp);
    block[0] = 1;
    hmac_sha256(temp, 32, block, 1, out);
    uint8_t* const to[3] = {a, b, c};
    for (int i = 0; i < 3 && to[i]; ++i) {
        if (i) {
            std::memcpy(block, out, 32);
            block[32] = static_cast<uint8_t>(i + 1);
            hmac_sha256(temp, 32, block, 33, out);
        }
        std::memcpy(to[i], out, 32);
    }
    crypto_wipe(temp, 32); crypto_wipe(block, 33); crypto_wipe(out, 32);
}

}  // namespace

NoiseHandshake::~NoiseHandshake() { crypto_wipe(this, sizeof(*this)); }

void NoiseHandshake::MixHash(const uint8_t* p, size_t n) {
    Sha256 s;
    s.update(h_, 32);
    if (n) s.update(p, n);
    s.final(h_);
}

void NoiseHandshake::MixKey(const uint8_t* p, size_t n) {
    uint8_t ck[32];
    Hkdf(ck_, p, n, ck, k_, nullptr);
    std::memcpy(ck_, ck, 32);
    keyed_ = true;
    n_ = 0;
}

void NoiseHandshake::Start(NoisePattern pattern, bool initiator, const uint8_t* prologue, size_t prologue_n, const uint8_t s[32], const uint8_t* rs, const uint8_t* psk, const uint8_t e[32]) {
    pattern_ = pattern;
    initiator_ = initiator;
    keyed_ = bad_ = false;
    step_ = 0;
    count_ = pattern == NoisePattern::kXXpsk3 ? 3 : 2;
    const char* name = pattern == NoisePattern::kXXpsk3 ? "Noise_XXpsk3_25519_ChaChaPoly_SHA256" : "Noise_IK_25519_ChaChaPoly_SHA256";
    const size_t n = std::strlen(name);
    std::memset(h_, 0, 32);
    if (n <= 32) std::memcpy(h_, name, n); else sha256(name, n, h_);
    std::memcpy(ck_, h_, 32);
    MixHash(prologue, prologue_n);
    std::memcpy(s_, s, 32);
    x25519_public(s_, sp_);
    std::memcpy(e_, e, 32);
    x25519_public(e_, ep_);
    std::memset(rs_, 0, 32);
    std::memset(re_, 0, 32);
    if (rs) std::memcpy(rs_, rs, 32);
    if (psk) std::memcpy(psk_, psk, 32); else std::memset(psk_, 0, 32);
    if (pattern == NoisePattern::kIK) MixHash(initiator ? rs_ : sp_, 32);      // "<- s" is known beforehand
}

// Tokens as letters: e, s, and for the shared secrets E(ee) A(es) B(se) S(ss), P(psk).
const char* NoiseHandshake::Tokens(int step) const {
    static const char* const kXX[3] = {"e", "eEsA", "sBP"};
    static const char* const kIk[2] = {"eAsS", "eEB"};
    return pattern_ == NoisePattern::kXXpsk3 ? kXX[step] : kIk[step];
}

bool NoiseHandshake::Dh(char token) {
    uint8_t shared[32];
    bool ok;
    switch (token) {
        case 'E': ok = x25519(e_, re_, shared); break;
        case 'A': ok = initiator_ ? x25519(e_, rs_, shared) : x25519(s_, re_, shared); break;
        case 'B': ok = initiator_ ? x25519(s_, re_, shared) : x25519(e_, rs_, shared); break;
        default: ok = x25519(s_, rs_, shared); break;
    }
    if (ok) MixKey(shared, 32);
    crypto_wipe(shared, 32);
    return ok;
}

// Without a key yet the bytes go in clear, as the framework has it.
bool NoiseHandshake::Seal(const uint8_t* in, size_t n, uint8_t* out) {
    if (!keyed_) { if (n) std::memcpy(out, in, n); MixHash(out, n); return true; }
    uint8_t nonce[12];
    Nonce(n_++, nonce);
    const bool ok = chachapoly_seal(k_, nonce, h_, 32, in, n, out);
    MixHash(out, n + kNoiseTag);
    return ok;
}

bool NoiseHandshake::Open(const uint8_t* in, size_t n, uint8_t* out) {
    if (!keyed_) { if (n) std::memcpy(out, in, n); MixHash(in, n); return true; }
    if (n < kNoiseTag) return false;
    uint8_t nonce[12];
    Nonce(n_++, nonce);
    if (!chachapoly_open(k_, nonce, h_, 32, in, n, out)) return false;
    MixHash(in, n);
    return true;
}

int NoiseHandshake::Write(const uint8_t* payload, size_t n, uint8_t* out, size_t size) {
    if (bad_ || step_ >= count_ || (step_ % 2 == 0) != initiator_ || size < 32 + 48 + n + kNoiseTag) { bad_ = true; return -1; }
    const bool psk = pattern_ == NoisePattern::kXXpsk3;
    size_t at = 0;
    for (const char* t = Tokens(step_); *t && !bad_; ++t) {
        if (*t == 'e') { std::memcpy(out + at, ep_, 32); at += 32; MixHash(ep_, 32); if (psk) MixKey(ep_, 32); }
        else if (*t == 's') { const size_t k = keyed_ ? 48 : 32; bad_ = !Seal(sp_, 32, out + at); at += k; }
        else if (*t == 'P') { uint8_t ck[32], mix[32]; Hkdf(ck_, psk_, 32, ck, mix, k_); std::memcpy(ck_, ck, 32); MixHash(mix, 32); keyed_ = true; n_ = 0; }
        else bad_ = !Dh(*t);
    }
    const size_t more = n + (keyed_ ? kNoiseTag : 0);
    if (bad_ || !Seal(payload, n, out + at)) { bad_ = true; return -1; }
    ++step_;
    return static_cast<int>(at + more);
}

int NoiseHandshake::Read(const uint8_t* in, size_t n, uint8_t* payload, size_t size) {
    if (bad_ || step_ >= count_ || (step_ % 2 == 0) == initiator_) { bad_ = true; return -1; }
    const bool psk = pattern_ == NoisePattern::kXXpsk3;
    size_t at = 0;
    for (const char* t = Tokens(step_); *t && !bad_; ++t) {
        if (*t == 'e') {
            if (n - at < 32) { bad_ = true; break; }
            std::memcpy(re_, in + at, 32); at += 32; MixHash(re_, 32); if (psk) MixKey(re_, 32);
        } else if (*t == 's') {
            const size_t k = keyed_ ? 48 : 32;
            if (n - at < k) { bad_ = true; break; }
            bad_ = !Open(in + at, k, rs_);
            at += k;
        } else if (*t == 'P') { uint8_t ck[32], mix[32]; Hkdf(ck_, psk_, 32, ck, mix, k_); std::memcpy(ck_, ck, 32); MixHash(mix, 32); keyed_ = true; n_ = 0; }
        else bad_ = !Dh(*t);
    }
    const size_t tag = keyed_ ? kNoiseTag : 0;
    if (bad_ || n - at < tag || n - at - tag > size || !Open(in + at, n - at, payload)) { bad_ = true; return -1; }
    ++step_;
    return static_cast<int>(n - at - tag);
}

void NoiseHandshake::Split(uint8_t send[32], uint8_t receive[32]) const {
    uint8_t a[32], b[32];
    Hkdf(ck_, nullptr, 0, a, b, nullptr);
    std::memcpy(send, initiator_ ? a : b, 32);
    std::memcpy(receive, initiator_ ? b : a, 32);
    crypto_wipe(a, 32); crypto_wipe(b, 32);
}

bool noise_seal(const uint8_t key[32], uint64_t count, const uint8_t* ad, size_t ad_n, const uint8_t* in, size_t n, uint8_t* out) {
    uint8_t nonce[12];
    Nonce(count, nonce);
    return chachapoly_seal(key, nonce, ad, ad_n, in, n, out);
}
bool noise_open(const uint8_t key[32], uint64_t count, const uint8_t* ad, size_t ad_n, const uint8_t* in, size_t n, uint8_t* out) {
    if (n < kNoiseTag) return false;
    uint8_t nonce[12];
    Nonce(count, nonce);
    return chachapoly_open(key, nonce, ad, ad_n, in, n, out);
}
void noise_public(const uint8_t secret[32], uint8_t out[32]) { x25519_public(secret, out); }
void noise_hash(const char* label, const char* text, uint8_t out[32]) {
    Sha256 s;
    s.update_str(label);
    s.update_str(text);
    s.final(out);
}
void noise_digest(const uint8_t* p, size_t n, uint8_t out[32]) { sha256(p, n, out); }

}  // namespace anetlite
