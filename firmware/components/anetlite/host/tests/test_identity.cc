// KEL replay, recovery derivation and witness notices against the ANetCore
// v0.16.2 golden vectors KEL-2A, KEL-2B, RECOVERY-1 and KSN-1.
#include <map>
#include <string>

#include "../../src/cbor.h"
#include "../../src/crypto.h"
#include "../../src/identity.h"
#include "testutil.h"

using namespace anetlite;

static void test_kel_replay() {
    for (const char* f : {"/identity/testdata/vec-kel-2a.json", "/identity/testdata/vec-kel-2b.json"}) {
        auto v = t::load_json(t::core_dir() + f);
        auto kel = (*v)["kel"].bytes();
        KelInfo k;
        CHECK(kel_replay(Span(kel.data(), kel.size()), &k));
        CHECK(std::string(k.aid) == (*v)["aid"].s());
        const auto& states = (*v)["states"];
        CHECK(static_cast<size_t>(k.n) == states.size());
        for (size_t i = 0; i < states.size() && i < static_cast<size_t>(k.n); ++i) {
            const auto& s = states.at(i);
            std::string status = s["status"].s();
            CHECK(k.st[i].active == (status == "active"));
            CHECK(k.st[i].deactivated == (status == "deactivated"));
            if (s.has("superseded_at")) CHECK(k.st[i].superseded_at == s["superseded_at"].u());
            if (s.has("retired_urgently")) CHECK(k.st[i].urgent == s["retired_urgently"].b);
        }
        // A flipped signature bit does not replay.
        if (kel.size() > 100) {
            kel[kel.size() - 70] ^= 1;
            KelInfo bad;
            CHECK(!kel_replay(Span(kel.data(), kel.size()), &bad));
        }
    }
}

static void test_recovery() {
    auto v = t::load_json(t::core_dir() + "/identity/testdata/vec-recovery-1.json");
    auto rs = (*v)["rs"].bytes();
    std::string aid = (*v)["aid"].s();
    const auto& nk = (*v)["next_keys"];
    for (size_t i = 0; i < nk.size(); ++i) {
        uint8_t seed[32], d[32], pk[32];
        uint64_t seq = nk.at(i)["seq"].u();
        recovery_seed(rs.data(), aid.c_str(), seq, seed);
        CHECK_EQ_HEX(seed, 32, nk.at(i)["seed"].s());
        ed25519_public(seed, pk);
        CHECK_EQ_HEX(pk, 32, nk.at(i)["pub"].s());
        recovery_next_digest(rs.data(), aid.c_str(), seq, d);
        CHECK_EQ_HEX(d, 32, nk.at(i)["next_digest"].s());
    }
}

static void test_notices() {
    auto v = t::load_json(t::core_dir() + "/identity/testdata/vec-ksn-1.json");
    std::map<std::string, std::vector<uint8_t>> kels;
    const auto& ks = (*v)["kels"];
    for (size_t i = 0; i < ks.size(); ++i) kels[ks.at(i)["name"].s()] = ks.at(i)["kel"].bytes();
    const auto& cases = (*v)["cases"];
    int ok_cases = 0, bad_cases = 0;
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto& c = cases.at(i);
        bool want = c["reason"].s().empty();
        auto notice = c["notice"].bytes();
        auto& subj = kels[c["subject"].s()];
        KelInfo sk;
        bool got = kel_replay(Span(subj.data(), subj.size()), &sk);
        if (got) {
            // The hub KEL source: the KEL held for the notice's witness.
            NoticeBody b;
            got = notice_decode(Span(notice.data(), notice.size()), &b);
            if (got) {
                const auto& hk = c["hub_kels"];
                std::vector<uint8_t> hub;
                for (size_t j = 0; j < hk.size(); ++j)
                    if (hk.at(j)["aid"].s() == b.witness) hub = kels[hk.at(j)["kel"].s()];
                KelInfo hki;
                got = !hub.empty() && kel_replay(Span(hub.data(), hub.size()), &hki) &&
                      notice_verify(Span(notice.data(), notice.size()), sk, hki, c["arrival"].u(), nullptr);
            }
        }
        if (got != want) fprintf(stderr, "KSN-1 case mismatch: %s\n", c["name"].s().c_str());
        CHECK(got == want);
        (want ? ok_cases : bad_cases)++;
    }
    CHECK(ok_cases == 6);
    CHECK(bad_cases > 20);
}

// encode_event reproduces the icp and rot preimages of KEL-2B.
static void test_encode_events() {
    auto v = t::load_json(t::core_dir() + "/identity/testdata/vec-kel-2b.json");
    const auto& evs = (*v)["events"];
    int n = 0;
    for (size_t i = 0; i < evs.size(); ++i) {
        std::string ty = evs.at(i)["t"].s();
        if (ty != "icp" && ty != "rot") continue;
        auto pre = evs.at(i)["preimage"].bytes();
        CborMap m;
        CHECK(m.parse(Span(pre.data(), pre.size())));
        EventSpec e;
        memset(&e, 0, sizeof e);
        e.type = ty == "icp" ? 'i' : 'r';
        Span aid, prev, key, next, wit;
        std::string sa, sp, sw;
        m.get_uint(2, &e.seq);
        if (m.get_text(1, &aid)) sa.assign(reinterpret_cast<const char*>(aid.p), aid.n);
        if (m.get_text(3, &prev)) sp.assign(reinterpret_cast<const char*>(prev.p), prev.n);
        e.aid = sa.c_str();
        e.prev = sp.c_str();
        CborR kr(*m.get(5));
        size_t one;
        kr.array(&one);
        kr.bytes(&key);
        memcpy(e.key, key.p, 32);
        m.get_bytes(6, &next);
        memcpy(e.next, next.p, 32);
        m.get_uint(8, &e.ts);
        if (const Span* w = m.get(9)) {
            CborR wr(*w);
            wr.array(&one);
            wr.text(&wit);
            sw.assign(reinterpret_cast<const char*>(wit.p), wit.n);
        }
        e.witness = sw.c_str();
        m.get_uint(11, &e.toad);
        if (m.has(12)) continue;  // emergency rotations are not built here
        Buf out;
        CHECK(encode_event(e, out));
        CHECK(out.size() == pre.size() && memcmp(out.data(), pre.data(), pre.size()) == 0);
        ++n;
    }
    CHECK(n >= 2);
}

void run_identity_tests() {
    test_encode_events();
    test_kel_replay();
    test_recovery();
    test_notices();
}
