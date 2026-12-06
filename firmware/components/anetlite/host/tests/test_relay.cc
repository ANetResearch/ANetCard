// SESSION-1, REGPOW-1 and DIR-1 through the relay module, plus a host
// measurement of the proof-of-work rate.
#include <chrono>
#include <string>

#include "../../src/relay.h"
#include "testutil.h"

using namespace anetlite;

static void test_session() {
    auto v = t::load_json(t::core_dir() + "/relayauth/testdata/vec-session-1.json");
    const auto& kd = (*v)["key_delivery"];
    auto skR = kd["skR"].bytes(), sid = kd["sid"].bytes(), enc = kd["enc"].bytes(), ct = kd["ct"].bytes();
    std::string hub = kd["hub_aid"].s();
    uint8_t k[32];
    CHECK(session_open_key(skR.data(), hub.c_str(), sid.data(), enc.data(), Span(ct.data(), ct.size()), k));
    CHECK_EQ_HEX(k, 32, kd["k_sess"].s());
    const auto& kr = (*v)["key_delivery_refused"];
    for (size_t i = 0; i < kr.size(); ++i) {
        auto s2 = kr.at(i)["sid"].bytes(), e2 = kr.at(i)["enc"].bytes(), c2 = kr.at(i)["ct"].bytes();
        std::string h2 = kr.at(i)["hub_aid"].s();
        auto sk2 = kr.at(i).has("skR") ? kr.at(i)["skR"].bytes() : skR;
        bool ok = s2.size() == 16 && e2.size() == 32 &&
                  session_open_key(sk2.data(), h2.c_str(), s2.data(), e2.data(), Span(c2.data(), c2.size()), k);
        CHECK(!ok);
    }
    const auto& macs = (*v)["mac"];
    for (size_t i = 0; i < macs.size(); ++i) {
        const auto& m = macs.at(i);
        auto key = m["k_sess"].bytes(), s = m["sid"].bytes(), body = m["body"].bytes();
        uint8_t bd[32], out[32];
        sha256(body.data(), body.size(), bd);
        std::string method = m["method"].s(), path = m["path_and_query"].s(), home = m["home"].s();
        session_mac(key.data(), s.data(), m["ts"].u(), method.c_str(), path.c_str(), home.c_str(), bd, out);
        CHECK_EQ_HEX(out, 32, m["mac"].s());
    }
}

static void test_regpow() {
    auto v = t::load_json(t::core_dir() + "/regpow/testdata/vec-regpow-1.json");
    std::string hub = (*v)["hub_aid"].s(), aid = (*v)["aid"].s();
    auto seed = (*v)["seed"]["seed"].bytes();
    const auto& sol = (*v)["solutions"];
    for (size_t i = 0; i < sol.size(); ++i) {
        const auto& s = sol.at(i);
        auto nonce = s["nonce"].bytes();
        std::string name = s["name"].s();
        if (name == "pass_22") {
            CHECK(pow_check(hub.c_str(), aid.c_str(), seed.data(), nonce.data(), nonce.size(), 22));
            PowSearch p;
            CHECK(p.init(hub.c_str(), aid.c_str(), seed.data(), 22, 0));
            auto t0 = std::chrono::steady_clock::now();
            bool found = false;
            while (!found) found = p.run(1 << 16);
            double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            CHECK(p.counter() == s["counter"].u());
            printf("regpow host rate: %.2f M compressions/s (%llu attempts in %.3f s, portable C SHA-256)\n",
                   (p.counter() + 1) / sec / 1e6, static_cast<unsigned long long>(p.counter() + 1), sec);
        } else if (name.find("21") != std::string::npos) {
            CHECK(!pow_check(hub.c_str(), aid.c_str(), seed.data(), nonce.data(), nonce.size(), 22));
            CHECK(pow_check(hub.c_str(), aid.c_str(), seed.data(), nonce.data(), nonce.size(), 21));
        }
    }
    const auto& neg = (*v)["negatives"];
    for (size_t i = 0; i < neg.size(); ++i) {
        const auto& n = neg.at(i);
        if (!n.has("seed") || !n.has("nonce")) continue;
        auto s2 = n["seed"].bytes(), nn = n["nonce"].bytes();
        if (s2.size() != 32) continue;
        std::string h2 = n.has("hub_aid") ? n["hub_aid"].s() : hub, a2 = n.has("aid") ? n["aid"].s() : aid;
        CHECK(!pow_check(h2.c_str(), a2.c_str(), s2.data(), nn.data(), nn.size(), 22));
    }
}

static void test_dir() {
    auto v = t::load_json(t::core_dir() + "/dirbox/testdata/vec-dir-1.json");
    const auto& cases = (*v)["cases"];
    for (size_t i = 0; i < cases.size(); ++i) {
        std::string aid = cases.at(i)["aid"].s();
        uint8_t h[32], k[32];
        dir_hash(aid.c_str(), h);
        dir_box_key(aid.c_str(), k);
        CHECK_EQ_HEX(h, 32, cases.at(i)["h"].s());
        CHECK_EQ_HEX(k, 32, cases.at(i)["k"].s());
    }
}

static void test_relay_sign() {
    uint8_t seed[32] = {7}, sk[64], pk[32], d[32], sig[64];
    ed25519_keypair(seed, sk, pk);
    relay_body_digest("POST", "/relay/poll", Span("{}"), d);
    relay_sign(sk, "poll", "bafyA", "bafyH", 1767225600000ull, d, sig);
    std::string pre = "anet-relay/v2/poll/bafyA/bafyH/1767225600000/";
    char b[64];
    b64url_encode(d, 32, b);
    pre += b;
    CHECK(ed25519_verify(pk, reinterpret_cast<const uint8_t*>(pre.data()), pre.size(), sig));
}

void run_relay_tests() {
    test_session();
    test_regpow();
    test_dir();
    test_relay_sign();
}
