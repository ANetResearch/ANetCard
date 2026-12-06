#include "crypto.h"

#include <cstring>

namespace anetlite {

// ---- SHA-256 (FIPS 180-4) --------------------------------------------------

static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static inline uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void sha256_init_state(Sha256State* s) {
    static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, iv, sizeof iv);
}

void sha256_compress(Sha256State* s, const uint8_t block[64]) {
    uint32_t w[16];
    for (int i = 0; i < 16; ++i) w[i] = get_be32(block + 4 * i);
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3];
    uint32_t e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t wi;
        if (i < 16) {
            wi = w[i];
        } else {
            uint32_t w15 = w[(i + 1) & 15], w2 = w[(i + 14) & 15];
            uint32_t s0 = ror(w15, 7) ^ ror(w15, 18) ^ (w15 >> 3);
            uint32_t s1 = ror(w2, 17) ^ ror(w2, 19) ^ (w2 >> 10);
            wi = w[i & 15] = w[i & 15] + s0 + w[(i + 9) & 15] + s1;
        }
        uint32_t t1 = h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + wi;
        uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

#ifdef ANETLITE_SHA256_PSA

Sha256::~Sha256() {
    if (active_) psa_hash_abort(&op_);
}
void Sha256::reset() {
    if (active_) psa_hash_abort(&op_);
    op_ = psa_hash_operation_init();
    active_ = psa_hash_setup(&op_, PSA_ALG_SHA_256) == PSA_SUCCESS;
}
void Sha256::update(const void* data, size_t n) {
    if (active_ && n) psa_hash_update(&op_, static_cast<const uint8_t*>(data), n);
}
void Sha256::final(uint8_t out[32]) {
    size_t len = 0;
    if (!active_ || psa_hash_finish(&op_, out, 32, &len) != PSA_SUCCESS || len != 32) memset(out, 0, 32);
    active_ = false;
    reset();
}

#else

Sha256::~Sha256() { wipe(buf_, sizeof buf_); }
void Sha256::reset() {
    sha256_init_state(&st_);
    used_ = 0;
    total_ = 0;
}
void Sha256::update(const void* data, size_t n) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    total_ += n;
    if (used_) {
        size_t take = 64 - used_;
        if (take > n) take = n;
        memcpy(buf_ + used_, p, take);
        used_ += take; p += take; n -= take;
        if (used_ == 64) { sha256_compress(&st_, buf_); used_ = 0; }
    }
    while (n >= 64) { sha256_compress(&st_, p); p += 64; n -= 64; }
    if (n) { memcpy(buf_, p, n); used_ = n; }
}
void Sha256::final(uint8_t out[32]) {
    uint64_t bits = total_ * 8;
    uint8_t pad = 0x80;
    update(&pad, 1);
    uint8_t zero = 0;
    while (used_ != 56) update(&zero, 1);
    uint8_t len[8];
    put_be64(len, bits);
    update(len, 8);
    for (int i = 0; i < 8; ++i) put_be32(out + 4 * i, st_.h[i]);
    reset();
}

#endif

void Sha256::update_str(const char* s) { update(s, strlen(s)); }

void sha256(const void* data, size_t n, uint8_t out[32]) {
    Sha256 h;
    h.update(data, n);
    h.final(out);
}

HmacSha256::HmacSha256(const uint8_t* key, size_t key_len) {
    uint8_t k[64];
    memset(k, 0, sizeof k);
    if (key_len > 64) sha256(key, key_len, k);
    else memcpy(k, key, key_len);
    uint8_t ik[64];
    for (int i = 0; i < 64; ++i) { ik[i] = k[i] ^ 0x36; okey_[i] = k[i] ^ 0x5c; }
    inner_.update(ik, 64);
    wipe(k, sizeof k);
    wipe(ik, sizeof ik);
}
void HmacSha256::final(uint8_t out[32]) {
    uint8_t ih[32];
    inner_.final(ih);
    Sha256 o;
    o.update(okey_, 64);
    o.update(ih, 32);
    o.final(out);
    wipe(ih, sizeof ih);
}

void hmac_sha256(const uint8_t* key, size_t key_len, const void* msg, size_t n, uint8_t out[32]) {
    HmacSha256 m(key, key_len);
    m.update(msg, n);
    m.final(out);
}

void hkdf_extract(const uint8_t* salt, size_t salt_len, const uint8_t* ikm, size_t ikm_len, uint8_t prk[32]) {
    static const uint8_t zero[32] = {0};
    if (!salt || salt_len == 0) { salt = zero; salt_len = 32; }
    hmac_sha256(salt, salt_len, ikm, ikm_len, prk);
}

bool hkdf_expand(const uint8_t prk[32], Span i1, Span i2, Span i3, uint8_t* out, size_t out_len) {
    if (out_len > 255 * 32) return false;
    uint8_t t[32];
    size_t tlen = 0;
    uint8_t ctr = 1;
    while (out_len) {
        HmacSha256 m(prk, 32);
        m.update(t, tlen);
        m.update(i1);
        m.update(i2);
        m.update(i3);
        m.update_byte(ctr++);
        m.final(t);
        tlen = 32;
        size_t take = out_len < 32 ? out_len : 32;
        memcpy(out, t, take);
        out += take;
        out_len -= take;
    }
    wipe(t, sizeof t);
    return true;
}

// ---- SHA-512 / Ed25519 ------------------------------------------------------

Sha512::Sha512() { crypto_sha512_init(&ctx_); }
Sha512::~Sha512() { wipe(&ctx_, sizeof ctx_); }
void Sha512::update(const void* d, size_t n) { crypto_sha512_update(&ctx_, static_cast<const uint8_t*>(d), n); }
void Sha512::final(uint8_t out[64]) { crypto_sha512_final(&ctx_, out); }

void ed25519_keypair(const uint8_t seed[32], uint8_t sk[64], uint8_t pk[32]) {
    uint8_t s[32];
    memcpy(s, seed, 32);
    crypto_ed25519_key_pair(sk, pk, s);  // wipes s
}

void ed25519_public(const uint8_t seed[32], uint8_t pk[32]) {
    uint8_t sk[64];
    ed25519_keypair(seed, sk, pk);
    wipe(sk, sizeof sk);
}

void ed25519_sign(const uint8_t sk[64], const uint8_t* msg, size_t n, uint8_t sig[64]) {
    crypto_ed25519_sign(sig, sk, msg, n);
}

bool ed25519_verify(const uint8_t pk[32], const uint8_t* msg, size_t n, const uint8_t sig[64]) {
    return crypto_ed25519_check(sig, pk, msg, n) == 0;
}

void ed25519_sign_stream(const uint8_t sk[64], const MsgWriter& m, uint8_t sig[64]) {
    uint8_t a[64], r[32], h[32], R[32], hash[64];
    crypto_sha512(a, sk, 32);
    crypto_eddsa_trim_scalar(a, a);
    {
        Sha512 hs;
        hs.update(a + 32, 32);
        m.write(hs);
        hs.final(hash);
        crypto_eddsa_reduce(r, hash);
    }
    crypto_eddsa_scalarbase(R, r);
    {
        Sha512 hs;
        hs.update(R, 32);
        hs.update(sk + 32, 32);
        m.write(hs);
        hs.final(hash);
        crypto_eddsa_reduce(h, hash);
    }
    memcpy(sig, R, 32);
    crypto_eddsa_mul_add(sig + 32, h, a, r);
    wipe(a, sizeof a);
    wipe(r, sizeof r);
}

bool ed25519_verify_stream(const uint8_t pk[32], const MsgWriter& m, const uint8_t sig[64]) {
    uint8_t hash[64], h[32];
    Sha512 hs;
    hs.update(sig, 32);
    hs.update(pk, 32);
    m.write(hs);
    hs.final(hash);
    crypto_eddsa_reduce(h, hash);
    return crypto_eddsa_check_equation(sig, pk, h) == 0;
}

bool ed25519_small_order(const uint8_t pk[32]) {
    static const uint8_t y[7][32] = {
        {0x01},
        {0xec, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
         0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
        {0x00},
        {0x26, 0xe8, 0x95, 0x8f, 0xc2, 0xb2, 0x27, 0xb0, 0x45, 0xc3, 0xf4, 0x89, 0xf2, 0xef, 0x98, 0xf0,
         0xd5, 0xdf, 0xac, 0x05, 0xd3, 0xc6, 0x33, 0x39, 0xb1, 0x38, 0x02, 0x88, 0x6d, 0x53, 0xfc, 0x05},
        {0xc7, 0x17, 0x6a, 0x70, 0x3d, 0x4d, 0xd8, 0x4f, 0xba, 0x3c, 0x0b, 0x76, 0x0d, 0x10, 0x67, 0x0f,
         0x2a, 0x20, 0x53, 0xfa, 0x2c, 0x39, 0xcc, 0xc6, 0x4e, 0xc7, 0xfd, 0x77, 0x92, 0xac, 0x03, 0x7a},
        {0xed, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
         0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
        {0xee, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
         0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
    };
    for (const auto& c : y) {
        uint8_t diff = (pk[31] & 0x7f) ^ c[31];
        for (int j = 0; j < 31; ++j) diff |= pk[j] ^ c[j];
        if (diff == 0) return true;
    }
    return false;
}

// ---- X25519 -----------------------------------------------------------------

void x25519_public(const uint8_t sk[32], uint8_t pk[32]) { crypto_x25519_public_key(pk, sk); }

bool x25519(const uint8_t sk[32], const uint8_t pk[32], uint8_t shared[32]) {
    crypto_x25519(shared, sk, pk);
    uint8_t z = 0;
    for (int i = 0; i < 32; ++i) z |= shared[i];
    return z != 0;
}

// ---- ChaCha20-Poly1305 ------------------------------------------------------

ChaChaPoly::~ChaChaPoly() {
    wipe(key_, sizeof key_);
    wipe(ks_, sizeof ks_);
    wipe(&poly_, sizeof poly_);
}

void ChaChaPoly::start(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aad_len) {
    memcpy(key_, key, 32);
    memcpy(nonce_, nonce, 12);
    uint8_t block0[64];
    crypto_chacha20_ietf(block0, nullptr, 64, key_, nonce_, 0);
    crypto_poly1305_init(&poly_, block0);
    wipe(block0, sizeof block0);
    ctr_ = 1;
    ks_pos_ = 64;
    aad_len_ = aad_len;
    ct_len_ = 0;
    if (aad_len) {
        crypto_poly1305_update(&poly_, aad, aad_len);
        static const uint8_t zero[16] = {0};
        if (aad_len % 16) crypto_poly1305_update(&poly_, zero, 16 - aad_len % 16);
    }
}

void ChaChaPoly::xor_stream(const uint8_t* in, uint8_t* out, size_t n) {
    while (n) {
        if (ks_pos_ == 64) {
            if (n >= 64 && in != out) {
                // Whole blocks straight through.
                size_t blocks = n / 64;
                ctr_ = crypto_chacha20_ietf(out, in, blocks * 64, key_, nonce_, ctr_);
                in += blocks * 64; out += blocks * 64; n -= blocks * 64;
                continue;
            }
            crypto_chacha20_ietf(ks_, nullptr, 64, key_, nonce_, ctr_);
            ++ctr_;
            ks_pos_ = 0;
        }
        size_t take = 64 - ks_pos_;
        if (take > n) take = n;
        for (size_t i = 0; i < take; ++i) out[i] = in[i] ^ ks_[ks_pos_ + i];
        ks_pos_ += take; in += take; out += take; n -= take;
    }
}

void ChaChaPoly::encrypt(const uint8_t* in, uint8_t* out, size_t n) {
    xor_stream(in, out, n);
    crypto_poly1305_update(&poly_, out, n);
    ct_len_ += n;
}

void ChaChaPoly::decrypt(const uint8_t* in, uint8_t* out, size_t n) {
    crypto_poly1305_update(&poly_, in, n);
    ct_len_ += n;
    xor_stream(in, out, n);
}

void ChaChaPoly::finish(uint8_t out[16]) {
    static const uint8_t zero[16] = {0};
    if (ct_len_ % 16) crypto_poly1305_update(&poly_, zero, 16 - ct_len_ % 16);
    uint8_t lens[16];
    put_le64(lens, aad_len_);
    put_le64(lens + 8, ct_len_);
    crypto_poly1305_update(&poly_, lens, 16);
    crypto_poly1305_final(&poly_, out);
}

void ChaChaPoly::tag(uint8_t out[16]) { finish(out); }

bool ChaChaPoly::verify(const uint8_t expect[16]) {
    uint8_t t[16];
    finish(t);
    return ct_equal(t, expect, 16);
}

bool chachapoly_seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aad_len,
                     const uint8_t* pt, size_t n, uint8_t* out) {
    ChaChaPoly c;
    c.start(key, nonce, aad, aad_len);
    c.encrypt(pt, out, n);
    c.tag(out + n);
    return true;
}

bool chachapoly_open(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aad_len,
                     const uint8_t* ct, size_t n, uint8_t* out) {
    if (n < 16) return false;
    ChaChaPoly c;
    c.start(key, nonce, aad, aad_len);
    c.decrypt(ct, out, n - 16);
    if (!c.verify(ct + n - 16)) {
        wipe(out, n - 16);
        return false;
    }
    return true;
}

}  // namespace anetlite
