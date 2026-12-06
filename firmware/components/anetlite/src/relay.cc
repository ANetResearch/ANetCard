#include "relay.h"

#include <cstring>

#include "hpke.h"

namespace anetlite {

void relay_body_digest(const char* method, const char* path, Span body, uint8_t out[32]) {
    Sha256 h;
    h.update_str(method);
    h.update_byte(0);
    h.update_str(path);
    h.update_byte(0);
    h.update(body.p, body.n);
    h.final(out);
}

static void escaped(Buf& b, const char* s) {
    for (; *s; ++s) {
        if (*s == '%') b.append(Span("%25"));
        else if (*s == '/') b.append(Span("%2F"));
        else b.push(static_cast<uint8_t>(*s));
    }
}

void relay_sign(const uint8_t sk64[64], const char* action, const char* aid, const char* hub, uint64_t ts,
                const uint8_t body_digest[32], uint8_t sig[64]) {
    Buf pre(256);
    pre.append(Span("anet-relay/v2/"));
    escaped(pre, action);
    pre.push('/');
    escaped(pre, aid);
    pre.push('/');
    escaped(pre, hub);
    pre.push('/');
    char dec[24];
    u64_to_dec(ts, dec);
    pre.append(Span(dec));
    pre.push('/');
    b64url_append(pre, body_digest, 32);
    ed25519_sign(sk64, pre.data(), pre.size(), sig);
}

bool session_open_key(const uint8_t esk[32], const char* hub, const uint8_t sid[16], const uint8_t enc[32], Span ct,
                      uint8_t k_sess[32]) {
    if (ct.n != 48) return false;
    Buf info(128);
    info.append(Span("anet-sess-key/v1"));
    info.push(0);
    info.append(Span(hub));
    info.push(0);
    info.append(sid, 16);
    if (!info.ok()) return false;
    HpkeCtx c;
    if (!hpke_setup_recipient(enc, esk, info.span(), &c)) return false;
    bool ok = chachapoly_open(c.key, c.nonce, nullptr, 0, ct.p, ct.n, k_sess);
    c.clear();
    return ok;
}

void session_mac(const uint8_t k_sess[32], const uint8_t sid[16], uint64_t ts, const char* method, const char* path,
                 const char* home, const uint8_t body_sha256[32], uint8_t mac[32]) {
    HmacSha256 m(k_sess, 32);
    m.update(Span("anet-sess-mac/v1"));
    m.update_byte(0);
    m.update(sid, 16);
    m.update_byte(0);
    char dec[24];
    u64_to_dec(ts, dec);
    m.update(Span(dec));
    m.update_byte(0);
    m.update(Span(method));
    m.update_byte(0);
    m.update(Span(path));
    m.update_byte(0);
    m.update(Span(home ? home : ""));
    m.update_byte(0);
    m.update(body_sha256, 32);
    m.final(mac);
}

// ---- regpow ------------------------------------------------------------------------------

static int zero_bits(const uint8_t h[32]) {
    int n = 0;
    for (int i = 0; i < 32; ++i) {
        if (h[i] == 0) { n += 8; continue; }
        n += __builtin_clz(static_cast<unsigned>(h[i])) - 24;
        break;
    }
    return n;
}

bool pow_check(const char* hub, const char* aid, const uint8_t seed[32], const uint8_t* nonce, size_t n, int bits) {
    if (n == 0 || n > 32 || bits < 1 || bits > 256) return false;
    Sha256 h;
    h.update_str("anet-regpow/v1");
    h.update_byte(0);
    h.update_str(hub);
    h.update_byte(0);
    h.update_str(aid);
    h.update_byte(0);
    h.update(seed, 32);
    h.update(nonce, n);
    uint8_t d[32];
    h.final(d);
    return zero_bits(d) >= bits;
}

bool PowSearch::init(const char* hub, const char* aid, const uint8_t seed[32], int bits, uint64_t start) {
    Buf pre(200);
    pre.append(Span("anet-regpow/v1"));
    pre.push(0);
    pre.append(Span(hub));
    pre.push(0);
    pre.append(Span(aid));
    pre.push(0);
    pre.append(seed, 32);
    if (!pre.ok()) return false;
    sha256_init_state(&mid_);
    size_t full = pre.size() / 64;
    for (size_t i = 0; i < full; ++i) sha256_compress(&mid_, pre.data() + 64 * i);
    tail_len_ = pre.size() - 64 * full;
    // Tail, 8 nonce bytes, 0x80, zeros, 64-bit bit length.
    size_t msg = tail_len_ + 8;
    blocks_ = msg + 9 <= 64 ? 1 : 2;
    memset(tail_, 0, sizeof tail_);
    memcpy(tail_, pre.data() + 64 * full, tail_len_);
    tail_[msg] = 0x80;
    uint64_t bitlen = (pre.size() + 8) * 8;
    put_be64(tail_ + 64 * blocks_ - 8, bitlen);
    bits_ = bits;
    ctr_ = start;
    found_ = false;
    return true;
}

bool PowSearch::run(uint64_t n) {
    if (found_) return true;
    uint8_t blk[128];
    memcpy(blk, tail_, sizeof blk);
    for (uint64_t i = 0; i < n; ++i, ++ctr_) {
        put_be64(blk + tail_len_, ctr_);
        Sha256State s = mid_;
        sha256_compress(&s, blk);
        if (blocks_ == 2) sha256_compress(&s, blk + 64);
        // 22 bits: the first word must have its top bits clear.
        uint32_t w0 = s.h[0];
        if (bits_ <= 32) {
            if (bits_ > 0 && (w0 >> (32 - bits_)) != 0) continue;
        } else {
            uint8_t d[32];
            for (int k = 0; k < 8; ++k) put_be32(d + 4 * k, s.h[k]);
            if (zero_bits(d) < bits_) continue;
        }
        found_ = true;
        return true;
    }
    return false;
}

// ---- dirbox ---------------------------------------------------------------------------------

void dir_hash(const char* aid, uint8_t h[32]) {
    Sha256 s;
    s.update_str("anet-dir-hash/v1");
    s.update_byte(0);
    s.update_str(aid);
    s.final(h);
}

void dir_box_key(const char* aid, uint8_t k[32]) {
    uint8_t prk[32];
    hkdf_extract(nullptr, 0, reinterpret_cast<const uint8_t*>(aid), strlen(aid), prk);
    hkdf_expand(prk, Span("anet-dir-box/v1"), k, 32);
    wipe(prk, sizeof prk);
}

}  // namespace anetlite
