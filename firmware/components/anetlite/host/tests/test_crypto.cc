// Primitive-level checks against RFC 9180 and the ANetCore v0.16.2 golden
// vectors (HPKE, session key and MAC, directory box, KEL event signatures and
// identifiers, base64url).
#include <string>

#include "../../src/codec.h"
#include "../../src/crypto.h"
#include "../../src/hpke.h"
#include "testutil.h"

using namespace anetlite;

static void test_hpke_rfc9180() {
    auto v = t::load_json(t::core_dir() + "/seal/testdata/rfc9180-a2-1.json");
    auto ikmR = (*v)["ikmR"].bytes();
    uint8_t skR[32], pkR[32];
    hpke_derive_keypair(Span(ikmR.data(), ikmR.size()), skR, pkR);
    CHECK_EQ_HEX(pkR, 32, (*v)["pkRm"].s());
    auto enc = (*v)["enc"].bytes();
    auto info = (*v)["info"].bytes();
    HpkeCtx c;
    CHECK(hpke_setup_recipient(enc.data(), skR, Span(info.data(), info.size()), &c));
    const auto& e0 = (*v)["encryptions"].at(0);
    auto aad = e0["aad"].bytes();
    auto ct = e0["ct"].bytes();
    std::vector<uint8_t> pt(ct.size() - 16);
    CHECK(chachapoly_open(c.key, c.nonce, aad.data(), aad.size(), ct.data(), ct.size(), pt.data()));
    CHECK_EQ_HEX(pt.data(), pt.size(), e0["pt"].s());
    const auto& ex = (*v)["exports"];
    for (size_t i = 0; i < ex.size(); ++i) {
        auto ctxb = ex.at(i)["exporter_context"].bytes();
        size_t L = ex.at(i)["L"].u();
        std::vector<uint8_t> out(L);
        hpke_export(c, Span(ctxb.data(), ctxb.size()), out.data(), L);
        CHECK_EQ_HEX(out.data(), L, ex.at(i)["exported_value"].s());
    }
    // Incremental encryption in odd chunk sizes gives the same ciphertext.
    ChaChaPoly s;
    s.start(c.key, c.nonce, aad.data(), aad.size());
    std::vector<uint8_t> out(pt.size() + 16);
    size_t off = 0;
    size_t steps[] = {1, 7, 3, 64, 100};
    for (size_t k = 0; off < pt.size(); ++k) {
        size_t take = steps[k % 5];
        if (take > pt.size() - off) take = pt.size() - off;
        s.encrypt(pt.data() + off, out.data() + off, take);
        off += take;
    }
    s.tag(out.data() + pt.size());
    CHECK_EQ_HEX(out.data(), out.size(), e0["ct"].s());
}

static void test_session_vector() {
    auto v = t::load_json(t::core_dir() + "/relayauth/testdata/vec-session-1.json");
    const auto& kd = (*v)["key_delivery"];
    auto skR = kd["skR"].bytes();
    auto enc = kd["enc"].bytes();
    auto ct = kd["ct"].bytes();
    auto info = kd["info"].bytes();
    HpkeCtx c;
    CHECK(hpke_setup_recipient(enc.data(), skR.data(), Span(info.data(), info.size()), &c));
    uint8_t k[32];
    CHECK(chachapoly_open(c.key, c.nonce, nullptr, 0, ct.data(), ct.size(), k));
    CHECK_EQ_HEX(k, 32, kd["k_sess"].s());
    const auto& macs = (*v)["mac"];
    for (size_t i = 0; i < macs.size(); ++i) {
        auto key = macs.at(i)["k_sess"].bytes();
        auto input = macs.at(i)["input"].bytes();
        uint8_t m[32];
        hmac_sha256(key.data(), key.size(), input.data(), input.size(), m);
        CHECK_EQ_HEX(m, 32, macs.at(i)["mac"].s());
    }
}

static void test_dirbox_vector() {
    auto v = t::load_json(t::core_dir() + "/dirbox/testdata/vec-dir-1.json");
    const auto& cases = (*v)["cases"];
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto& c = cases.at(i);
        std::string aid = c["aid"].s();
        // h = SHA-256("anet-dir-hash/v1" || 0x00 || aid)
        Sha256 h;
        h.update_str("anet-dir-hash/v1");
        h.update_byte(0);
        h.update_str(aid.c_str());
        uint8_t hd[32];
        h.final(hd);
        CHECK_EQ_HEX(hd, 32, c["h"].s());
        // K = HKDF(ikm = aid, salt = nil, info = "anet-dir-box/v1")
        uint8_t prk[32], key[32];
        hkdf_extract(nullptr, 0, reinterpret_cast<const uint8_t*>(aid.data()), aid.size(), prk);
        hkdf_expand(prk, Span("anet-dir-box/v1"), key, 32);
        CHECK_EQ_HEX(key, 32, c["k"].s());
        auto box = c["box"].bytes();
        std::vector<uint8_t> pt(box.size() - 12 - 16);
        CHECK(chachapoly_open(key, box.data(), hd, 32, box.data() + 12, box.size() - 12, pt.data()));
        CHECK_EQ_HEX(pt.data(), pt.size(), c["plaintext"].s());
    }
}

static void test_kel_events() {
    for (const char* f : {"/identity/testdata/vec-kel-2a.json", "/identity/testdata/vec-kel-2b.json"}) {
        auto v = t::load_json(t::core_dir() + f);
        const auto& keys = (*v)["keys"];
        const auto& evs = (*v)["events"];
        for (size_t i = 0; i < evs.size(); ++i) {
            const auto& e = evs.at(i);
            auto pre = e["preimage"].bytes();
            char cid[kCidTextLen + 1];
            cid_of(kCodecDagCbor, pre.data(), pre.size(), cid);
            CHECK(std::string(cid) == e["event_id"].s());
            std::vector<uint8_t> pub;
            for (size_t k = 0; k < keys.size(); ++k)
                if (keys.at(k)["name"].s() == e["signer"].s()) pub = keys.at(k)["pub"].bytes();
            CHECK(pub.size() == 32);
            auto sig = e["sig"].bytes();
            if (pub.size() == 32 && sig.size() == 64) CHECK(ed25519_verify(pub.data(), pre.data(), pre.size(), sig.data()));
            // Seeds are SHA-256 of the label; the public key follows.
            for (size_t k = 0; k < keys.size(); ++k) {
                if (keys.at(k)["name"].s() != e["signer"].s()) continue;
                uint8_t seed[32], pk[32];
                std::string label = keys.at(k)["label"].s();
                sha256(label.data(), label.size(), seed);
                ed25519_public(seed, pk);
                CHECK_EQ_HEX(pk, 32, keys.at(k)["pub"].s());
            }
        }
        std::string aid = (*v)["aid"].s();
        CHECK(valid_aid(aid.c_str(), aid.size()));
    }
}

static void test_b64() {
    const uint8_t d[] = {0xfb, 0xff, 0x00, 0x10};
    for (size_t n = 0; n <= 4; ++n) {
        char s[16];
        b64url_encode(d, n, s);
        uint8_t back[8];
        size_t bl = 0;
        CHECK(b64url_decode(s, strlen(s), back, &bl));
        CHECK(bl == n && memcmp(back, d, n) == 0);
    }
    uint8_t out[8];
    size_t ol;
    CHECK(!b64url_decode("AB", 2, out, &ol));   // stray bits
    CHECK(!b64url_decode("A", 1, out, &ol));    // 1-character remainder
    CHECK(!b64url_decode("AA==", 4, out, &ol)); // padding
    CHECK(b64url_decode("AA", 2, out, &ol) && ol == 1);
}

void run_crypto_tests() {
    test_b64();
    test_hpke_rfc9180();
    test_session_vector();
    test_dirbox_vector();
    test_kel_events();
}
