// ACCESS-1, GRANT-1, DACK-1 and ENCKEYS-2 (ANetCore v0.16.2).
#include <string>

#include "../../src/access.h"
#include "../../src/cbor.h"
#include "../../src/crypto.h"
#include "../../src/seal.h"
#include "testutil.h"

using namespace anetlite;

static std::vector<uint8_t> seed_of(const std::string& vec, const std::string& role) {
    std::string s = "anet-golden/v016/" + vec + "/" + role;
    std::vector<uint8_t> d(32);
    sha256(s.data(), s.size(), d.data());
    return d;
}

static void test_access() {
    auto v = t::load_json(t::core_dir() + "/seal/testdata/vec-access-1.json");
    // The capability body encodes as the vector's bytes and the issuer's
    // signature reproduces cap.
    CapBody b;
    auto body = (*v)["cap_body_cbor"].bytes();
    CHECK(capbody_decode(Span(body.data(), body.size()), &b));
    Buf enc;
    CHECK(capbody_encode(b, enc));
    CHECK(enc.size() == body.size() && memcmp(enc.data(), body.data(), body.size()) == 0);
    auto mbox = seed_of("ACCESS-1", (*v)["mbox"]["seed_role"].s());
    Buf cap;
    CHECK(cap_issue(mbox.data(), b, cap));
    CHECK_EQ_HEX(cap.data(), cap.size(), (*v)["cap"].s());
    // Access kind 1 with the holder's proof over env_digest.
    auto holder = seed_of("ACCESS-1", (*v)["holder"]["seed_role"].s());
    auto d = (*v)["env_digest"].bytes();
    Buf acc;
    CHECK(access_kind1(cap.span(), holder.data(), d.data(), acc));
    CHECK_EQ_HEX(acc.data(), acc.size(), (*v)["access"].s());
    Buf a0;
    CHECK(access_kind0(a0));
    CHECK(a0.size() == 3 && a0.data()[0] == 0xa1 && a0.data()[1] == 1 && a0.data()[2] == 0);
}

static void test_grants() {
    auto v = t::load_json(t::core_dir() + "/seal/testdata/vec-grant-1.json");
    // Rebuild the first grant from its parts.
    const auto& g0 = (*v)["grants"].at(0);
    const auto& cases = (*v)["cases"];
    int n = 0;
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto& c = cases.at(i);
        auto grant = c["grant"].bytes();
        KeySetInfo ks;
        memset(&ks, 0, sizeof ks);
        std::string ka = c["keys_aid"].s();
        snprintf(ks.aid, sizeof ks.aid, "%s", ka.c_str());
        ks.mbox_epoch = c["mbox_epoch"].u();
        auto mp = c["mbox_pub"].bytes();
        memcpy(ks.mbox_pub, mp.data(), 32);
        std::string from = c["from"].s(), ix = c["ix"].s();
        GrantView gv;
        const char* step = grant_check(Span(grant.data(), grant.size()), from.c_str(), Span(ix.c_str()), c["now"].u(), &ks,
                                       c["now"].u(), &gv);
        std::string got = step ? step : "";
        if (got != c["step"].s())
            fprintf(stderr, "GRANT-1 %s: step '%s', want '%s'\n", c["name"].s().c_str(), got.c_str(), c["step"].s().c_str());
        CHECK(got == c["step"].s());
        ++n;
    }
    CHECK(n == 38);
    (void)g0;
    // A one-shot grant built by this library checks.
    uint8_t mseed[32] = {5}, hseed[32] = {6}, mpk[32], hpk[32];
    ed25519_public(mseed, mpk);
    ed25519_public(hseed, hpk);
    CapBody b;
    const char* owner = "bafyreifhmgdofcos57yx2v5lzwljsqfc4mlrn2gykylcewpskc2f5blb7e";
    snprintf(b.owner, sizeof b.owner, "%s", owner);
    b.epoch = 1;
    memset(b.cap_id, 0x11, 16);
    b.cls = kCapClassStranger;
    b.cap_exp = 1767225600000ull + 7 * kEpochMs;
    memcpy(b.holder, hpk, 32);
    Buf cap, grant;
    CHECK(cap_issue(mseed, b, cap));
    CHECK(grant_build(cap.span(), hseed, "bafyreienly7cqsjs2dgalksclryq2vssykka2p5h2uizvpkj6m3lw2zgnq", "ix_1", grant));
    KeySetInfo ks;
    snprintf(ks.aid, sizeof ks.aid, "%s", owner);
    ks.mbox_epoch = 1;
    memcpy(ks.mbox_pub, mpk, 32);
    GrantView gv;
    CHECK(grant_check(grant.span(), owner, Span("ix_1"), 1767225600000ull, &ks, 1767225600000ull, &gv) == nullptr);
    CHECK(grant_check(grant.span(), owner, Span("ix_2"), 1767225600000ull, &ks, 1767225600000ull, &gv) != nullptr);
}

static void test_dack() {
    auto v = t::load_json(t::core_dir() + "/seal/testdata/vec-dack-1.json");
    const auto& keys = (*v)["keys"];
    std::vector<std::vector<uint8_t>> ak;
    for (size_t i = 0; i < keys.size(); ++i) {
        ak.push_back(keys.at(i)["ack_key"].bytes());
        uint8_t h[16], t1[16], t2[16];
        dack_handle(ak.back().data(), h);
        dack_token(ak.back().data(), 1, t1);
        dack_token(ak.back().data(), 2, t2);
        CHECK_EQ_HEX(h, 16, keys.at(i)["handle"].s());
        CHECK_EQ_HEX(t1, 16, keys.at(i)["tok1"].s());
        CHECK_EQ_HEX(t2, 16, keys.at(i)["tok2"].s());
    }
    const auto& dk = (*v)["dacks"];
    for (size_t i = 0; i < dk.size(); ++i) {
        const auto& d = dk.at(i);
        auto nonce = d["nonce"].bytes();
        uint8_t out[kDackLen];
        std::string reason = d["reason"].s();
        CHECK(dack_make(ak[d["key"].u()].data(), static_cast<uint8_t>(d["outcome"].u()), reason.c_str(),
                        static_cast<uint32_t>(d["retry_after"].u()), nonce.data(), out));
        CHECK_EQ_HEX(out, kDackLen, d["dack"].s());
    }
    const auto& vf = (*v)["verify"];
    for (size_t i = 0; i < vf.size(); ++i) {
        const auto& c = vf.at(i);
        auto dack = c["dack"].bytes();
        const auto& kl = c["keys"];
        int idx = -1;
        uint8_t outcome = 0;
        DackNote note;
        for (size_t j = 0; j < kl.size(); ++j) {
            DackNote nj;
            uint8_t o = dack_verify(ak[kl.at(j).u()].data(), dack.data(), dack.size(), &nj);
            if (o && idx < 0) {
                idx = static_cast<int>(j);
                outcome = o;
                note = nj;
            }
        }
        bool ok = idx >= 0;
        bool want_ok = c["ok"].b;
        if (ok != want_ok) fprintf(stderr, "DACK-1 %s: ok %d\n", c["name"].s().c_str(), ok);
        CHECK(ok == want_ok);
        if (ok && want_ok) {
            CHECK(outcome == c["outcome"].u());
            CHECK(static_cast<size_t>(idx) == c["index"].u());
            if (note.ok != c["note_ok"].b) fprintf(stderr, "DACK-1 %s: note_ok %d\n", c["name"].s().c_str(), note.ok);
            CHECK(note.ok == c["note_ok"].b);
            if (note.ok) {
                CHECK(std::string(note.reason) == c["reason"].s());
                CHECK(note.retry_after == c["retry_after"].u());
            }
        }
    }
    const auto& mr = (*v)["make_refuses"];
    uint8_t nonce[12] = {0}, out[kDackLen];
    for (size_t i = 0; i < mr.size(); ++i) {
        std::string r = mr.at(i)["reason"].s();
        CHECK(!dack_make(ak[0].data(), static_cast<uint8_t>(mr.at(i)["outcome"].u()), r.c_str(),
                         static_cast<uint32_t>(mr.at(i)["retry_after"].u()), nonce, out));
    }
    const auto& rb = (*v)["retry_bucket"];
    for (size_t i = 0; i < rb.size(); ++i) {
        const auto& c = rb.at(i);
        CHECK(retry_bucket(static_cast<uint32_t>(c["seconds"].u()), c["day_window"].b, c["now_ms"].u()) == c["want"].u());
    }
}

// A one-event KEL for a plain identity key, so keyset_verify has a key state.
static void kel_for(const uint8_t pub[32], const char* aid, KelInfo* k) {
    memset(k, 0, sizeof *k);
    snprintf(k->aid, sizeof k->aid, "%s", aid);
    k->n = 1;
    k->st[0].has_key = true;
    k->st[0].active = true;
    memcpy(k->st[0].key, pub, 32);
}

static void test_enckeys() {
    auto v = t::load_json(t::core_dir() + "/seal/testdata/vec-enckeys-2.json");
    std::string aid = (*v)["aid"]["value"].s();
    auto ipub = (*v)["identity"]["public"].bytes();
    KelInfo kel;
    kel_for(ipub.data(), aid.c_str(), &kel);
    auto set = (*v)["set"].bytes();
    auto sig = (*v)["sig"].bytes();
    KeySetInfo info;
    CHECK(keyset_decode(Span(set.data(), set.size()), &info));
    CHECK(info.n_keys == 15);
    // Rebuild the set and its signature from the parts.
    const auto& ks = (*v)["keys"];
    std::vector<EncKeyView> keys(ks.size());
    for (size_t i = 0; i < ks.size(); ++i) {
        auto pub = ks.at(i)["pub"].bytes();
        memcpy(keys[i].pub, pub.data(), 32);
        uint8_t kid[16];
        enc_kid(keys[i].pub, kid);
        CHECK_EQ_HEX(kid, 16, ks.at(i)["kid"].s());
        memcpy(keys[i].kid, kid, 16);
        keys[i].suite = 1;
        keys[i].not_before = ks.at(i)["not_before"].u();
        keys[i].not_after = ks.at(i)["not_after"].u();
    }
    KeySetSpec sp;
    sp.aid = aid.c_str();
    sp.seq = info.seq;
    sp.issued_at = (*v)["issued_at"].u();
    sp.mbox_epoch = (*v)["mbox"]["epoch"].u();
    auto mpub = (*v)["mbox"]["pub"].bytes();
    memcpy(sp.mbox_pub, mpub.data(), 32);
    sp.n = static_cast<int>(keys.size());
    sp.keys = keys.data();
    Buf enc;
    CHECK(keyset_encode(sp, enc));
    CHECK_EQ_HEX(enc.data(), enc.size(), (*v)["set"].s());
    auto iseed = seed_of("ENCKEYS-2", (*v)["identity"]["role"].s());
    uint8_t sk[64], pk[32];
    ed25519_keypair(iseed.data(), sk, pk);
    Buf signed_set;
    CHECK(keyset_sign(enc.span(), 0, sk, signed_set));
    CHECK_EQ_HEX(signed_set.data(), signed_set.size(), (*v)["signed"].s());
    // Verification at the listed times, and the key selected.
    const auto& vf = (*v)["verify"];
    for (size_t i = 0; i < vf.size(); ++i) {
        const auto& c = vf.at(i);
        Span out;
        KeySetInfo inf;
        const char* r = keyset_verify(signed_set.span(), aid.c_str(), kel, c["now"].u(), &out, &inf);
        std::string got = r ? r : "ok";
        if (got != c["result"].s()) fprintf(stderr, "ENCKEYS-2 %s: %s\n", c["name"].s().c_str(), got.c_str());
        CHECK(got == c["result"].s());
        if (!r && c.has("select")) {
            EncKeyView k;
            CHECK(keyset_select(out, c["now"].u(), &k));
            CHECK(memcmp(k.pub, keys[c["select"].u()].pub, 32) == 0);
        }
    }
    auto wrap = [&](const std::vector<uint8_t>& s, const std::vector<uint8_t>& sg) {
        Buf b;
        CborW w(b);
        w.map(3);
        w.kv_bytes(1, Span(s.data(), s.size()));
        w.kv_uint(2, 0);
        w.kv_bytes(3, Span(sg.data(), sg.size()));
        return b;
    };
    uint64_t day0 = (*v)["issued_at"].u();
    const auto& acc = (*v)["accepted"];
    for (size_t i = 0; i < acc.size(); ++i) {
        Buf b = wrap(acc.at(i)["set"].bytes(), acc.at(i)["sig"].bytes());
        Span out;
        KeySetInfo inf;
        const char* r = keyset_verify(b.span(), aid.c_str(), kel, day0, &out, &inf);
        if (r) fprintf(stderr, "ENCKEYS-2 accepted %s: %s\n", acc.at(i)["name"].s().c_str(), r);
        CHECK(r == nullptr);
    }
    const auto& neg = (*v)["negatives"];
    for (size_t i = 0; i < neg.size(); ++i) {
        Buf b = wrap(neg.at(i)["set"].bytes(), neg.at(i)["sig"].bytes());
        Span out;
        KeySetInfo inf;
        const char* r = keyset_verify(b.span(), aid.c_str(), kel, day0, &out, &inf);
        std::string got = r ? r : "ok";
        if (got != neg.at(i)["reason"].s()) fprintf(stderr, "ENCKEYS-2 negative %s: %s\n", neg.at(i)["name"].s().c_str(), got.c_str());
        CHECK(got == neg.at(i)["reason"].s());
    }
    {
        Buf b = wrap((*v)["flipped"]["set"].bytes(), sig);
        Span out;
        KeySetInfo inf;
        const char* r = keyset_verify(b.span(), aid.c_str(), kel, day0, &out, &inf);
        CHECK(r && std::string(r) == "bad-sig");
    }
}

void run_access_tests() {
    test_access();
    test_grants();
    test_dack();
    test_enckeys();
}
