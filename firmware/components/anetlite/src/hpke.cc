#include "hpke.h"

#include <cstring>

#include "crypto.h"

namespace anetlite {

static const uint8_t kKemSuite[5] = {'K', 'E', 'M', 0x00, 0x20};
static const uint8_t kHpkeSuite[10] = {'H', 'P', 'K', 'E', 0x00, 0x20, 0x00, 0x01, 0x00, 0x03};

void HpkeCtx::clear() {
    wipe(key, sizeof key);
    wipe(nonce, sizeof nonce);
    wipe(exporter, sizeof exporter);
}

// LabeledExtract(salt, label, ikm) = Extract(salt, "HPKE-v1" || suite || label || ikm)
static void labeled_extract(Span suite, Span salt, const char* label, Span ikm, uint8_t prk[32]) {
    static const uint8_t zero[32] = {0};
    const uint8_t* s = salt.n ? salt.p : zero;
    size_t sl = salt.n ? salt.n : 32;
    HmacSha256 m(s, sl);
    m.update("HPKE-v1", 7);
    m.update(suite);
    m.update(label, strlen(label));
    m.update(ikm);
    m.final(prk);
}

// LabeledExpand(prk, label, info, L) = Expand(prk, I2OSP(L, 2) || "HPKE-v1" || suite || label || info, L)
static void labeled_expand(Span suite, const uint8_t prk[32], const char* label, Span info1, Span info2,
                           uint8_t* out, size_t len) {
    // labeled_info is built in pieces through hkdf_expand's three info parts:
    // part 1 = L || "HPKE-v1" || suite || label, parts 2 and 3 = info.
    uint8_t head[2 + 7 + 10 + 24];
    size_t n = 0;
    head[n++] = static_cast<uint8_t>(len >> 8);
    head[n++] = static_cast<uint8_t>(len);
    memcpy(head + n, "HPKE-v1", 7);
    n += 7;
    memcpy(head + n, suite.p, suite.n);
    n += suite.n;
    size_t ll = strlen(label);
    memcpy(head + n, label, ll);
    n += ll;
    hkdf_expand(prk, Span(head, n), info1, info2, out, len);
}

static bool extract_and_expand(const uint8_t dh[32], const uint8_t enc[32], const uint8_t pkR[32], uint8_t shared[32]) {
    Span suite(kKemSuite, sizeof kKemSuite);
    uint8_t prk[32];
    labeled_extract(suite, Span(), "eae_prk", Span(dh, 32), prk);
    labeled_expand(suite, prk, "shared_secret", Span(enc, 32), Span(pkR, 32), shared, 32);
    wipe(prk, sizeof prk);
    return true;
}

static void key_schedule(const uint8_t shared[32], Span info, HpkeCtx* out) {
    Span suite(kHpkeSuite, sizeof kHpkeSuite);
    uint8_t ctx[1 + 32 + 32];
    ctx[0] = 0;  // mode_base
    labeled_extract(suite, Span(), "psk_id_hash", Span(), ctx + 1);
    labeled_extract(suite, Span(), "info_hash", info, ctx + 33);
    uint8_t secret[32];
    labeled_extract(suite, Span(shared, 32), "secret", Span(), secret);
    labeled_expand(suite, secret, "key", Span(ctx, sizeof ctx), Span(), out->key, 32);
    labeled_expand(suite, secret, "base_nonce", Span(ctx, sizeof ctx), Span(), out->nonce, 12);
    labeled_expand(suite, secret, "exp", Span(ctx, sizeof ctx), Span(), out->exporter, 32);
    wipe(secret, sizeof secret);
}

bool hpke_setup_sender(const uint8_t pkR[32], const uint8_t skE[32], Span info, uint8_t enc[32], HpkeCtx* out) {
    uint8_t dh[32], shared[32];
    x25519_public(skE, enc);
    if (!x25519(skE, pkR, dh)) return false;
    extract_and_expand(dh, enc, pkR, shared);
    key_schedule(shared, info, out);
    wipe(dh, sizeof dh);
    wipe(shared, sizeof shared);
    return true;
}

bool hpke_setup_recipient(const uint8_t enc[32], const uint8_t skR[32], Span info, HpkeCtx* out) {
    uint8_t dh[32], shared[32], pkR[32];
    if (!x25519(skR, enc, dh)) return false;
    x25519_public(skR, pkR);
    extract_and_expand(dh, enc, pkR, shared);
    key_schedule(shared, info, out);
    wipe(dh, sizeof dh);
    wipe(shared, sizeof shared);
    return true;
}

void hpke_export(const HpkeCtx& c, Span exporter_context, uint8_t* out, size_t len) {
    labeled_expand(Span(kHpkeSuite, sizeof kHpkeSuite), c.exporter, "sec", exporter_context, Span(), out, len);
}

void hpke_derive_keypair(Span ikm, uint8_t sk[32], uint8_t pk[32]) {
    Span suite(kKemSuite, sizeof kKemSuite);
    uint8_t prk[32];
    labeled_extract(suite, Span(), "dkp_prk", ikm, prk);
    labeled_expand(suite, prk, "sk", Span(), Span(), sk, 32);
    wipe(prk, sizeof prk);
    x25519_public(sk, pk);
}

}  // namespace anetlite
