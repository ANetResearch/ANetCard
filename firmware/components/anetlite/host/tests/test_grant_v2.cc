// Grant keys 7 and 8 and the grant-only message anet.peercred/1 (ANet
// connectivity v2, specification sections 4.2.1, 4.2.2 and 7.5; firmware
// 0.6.2): the Appendix A vectors PEERCRED-1, PEERCRED-2, GRANT-KEY8-1 and
// GRANT-KEY8-2; the GRANTV2-1 envelopes sealed by ANetCore (host/oracle);
// every acceptance and refusal rule of the grant decoder; no allocation.
#include <string>

#include "../../src/access.h"
#include "../../src/cbor.h"
#include "../../src/crypto.h"
#include "../../src/seal.h"
#include "alloc_track.h"
#include "cborb.h"
#include "testutil.h"

using namespace anetlite;
using cb::Bytes;
using cb::Entries;

namespace {

Span sp(const Bytes& b) { return Span(b.data(), b.size()); }
Span sp(const std::string& s) { return Span(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

// The issuer of the grants below: kAgentAid with mailbox epoch 1.
struct Issuer {
    uint8_t mseed[32], mpub[32], hseed[32], hpub[32];
    KeySetInfo ks;
    Issuer() {
        sha256("anetlite/v062/grant-v2/mbox", 27, mseed);
        sha256("anetlite/v062/grant-v2/holder", 29, hseed);
        ed25519_public(mseed, mpub);
        ed25519_public(hseed, hpub);
        memset(&ks, 0, sizeof ks);
        snprintf(ks.aid, sizeof ks.aid, "%s", cb::kAgentAid);
        ks.mbox_epoch = 1;
        memcpy(ks.mbox_pub, mpub, 32);
    }
    // A grant {1 cap, 2 holder seed, 3 home[, 4 ix], extra...}; extra may
    // hold any key, in canonical order unless raw is set.
    Bytes grant(uint64_t cls, uint64_t cap_exp, const char* ix, const Entries& extra, bool raw = false) const {
        CapBody b;
        snprintf(b.owner, sizeof b.owner, "%s", cb::kAgentAid);
        b.epoch = 1;
        memset(b.cap_id, 0x22, 16);
        b.cls = cls;
        b.cap_exp = cap_exp;
        memcpy(b.holder, hpub, 32);
        Buf cap;
        cap_issue(mseed, b, cap);
        Entries e = {{1, Bytes(cap.data(), cap.data() + cap.size())}, {2, cb::bs(Bytes(hseed, hseed + 32))},
                     {3, cb::tx(cb::kHubAid)}};
        if (ix) e.emplace_back(4, cb::tx(ix));
        for (const auto& kv : extra) e.push_back(kv);
        return raw ? cb::map_raw(e) : cb::map_of(e);
    }
};

const Issuer& issuer() {
    static Issuer i;
    return i;
}

// grant_check as the node calls it, at the message time cb::kTs; the
// message's ix equals the grant's. Returns the step ("" when kept) and
// checks that the check allocates nothing.
std::string check(const Bytes& grant, const char* ix = nullptr, uint64_t ts = cb::kTs, GrantView* out = nullptr) {
    GrantView local;
    GrantView* g = out ? out : &local;
    alloc_track::on = true;
    const size_t before = alloc_track::total;
    const char* r = grant_check(sp(grant), cb::kAgentAid, Span(ix ? ix : ""), ts, &issuer().ks, cb::kTs, g);
    const bool allocated = alloc_track::total != before;
    alloc_track::on = false;
    CHECK(!allocated);
    return r ? r : "";
}

const uint64_t kWeek = cb::kTs + 7 * cb::kDayMs;  // cap_exp of the grants, and PEERCRED-1's exp

void expect(const char* name, const std::string& got, const char* want) {
    if (got != want) fprintf(stderr, "grant v2 %s: step '%s', want '%s'\n", name, got.c_str(), want);
    CHECK(got == want);
}

}  // namespace

static void test_appendix_vectors() {
    // The endpoint key of PEERCRED-1 is the key with label
    // anet-golden/v017/PEERCRED-1/endpoint.
    uint8_t seed[32], pub[32];
    sha256(cb::kEndpointLabel, strlen(cb::kEndpointLabel), seed);
    ed25519_public(seed, pub);
    CHECK_EQ_HEX(pub, 32, cb::kEndpoint);

    // PEERCRED-1 (116 bytes) and PEERCRED-2 (89 bytes) decode, and encode
    // again from their parts byte for byte.
    Bytes pc1 = t::unhex(cb::kPeerCred1), pc2 = t::unhex(cb::kPeerCred2);
    CHECK(pc1.size() == 116 && pc2.size() == 89);
    PeerCredView v;
    CHECK(peercred_decode(sp(pc1), &v));
    CHECK(v.v == 1 && v.id && memcmp(v.id, pub, 32) == 0 && v.has_relay && v.relay.eq("https://hub.agentnetwork.org.cn:8443/") &&
          v.n_direct == 2 && !v.has_pin && v.exp == kWeek);
    CHECK(cb::map_of(cb::peercred1()) == pc1);
    CHECK(peercred_decode(sp(pc2), &v));
    CHECK(v.has_relay && v.relay.eq("https://hub2.agentnetwork.org.cn:8443/") && v.n_direct == 0 && v.exp == kWeek);
    CHECK(cb::map_of(cb::without(cb::with(cb::peercred1(), 3, cb::tx("https://hub2.agentnetwork.org.cn:8443/")), 4)) == pc2);

    // GRANT-KEY8-1 ([hub2 AID], 62 bytes) and GRANT-KEY8-2 (the empty array).
    Bytes k81 = t::unhex(cb::kGrantKey8One), k82 = t::unhex(cb::kGrantKey8Empty);
    CHECK(k81.size() == 62 && k81 == cb::arr({cb::tx(cb::kHub2Aid)}));
    CHECK(k82.size() == 1 && k82 == cb::arr({}));

    // The largest PeerCred the rules allow (96-byte relay URL, four IPv6
    // entries, pin) is 260 bytes, under the 262-byte bound.
    std::string host = std::string(63, 'a') + "." + std::string(17, 'b');
    std::string url = "https://" + host + ":65535/";
    CHECK(url.size() == kPeerCredRelayMaxBytes);
    std::vector<Bytes> d;
    for (uint8_t i = 1; i <= 4; ++i) d.push_back(cb::bs(t::unhex("20010db80000000000000000000000" + t::hex(&i, 1) + "a2a9")));
    Bytes big = cb::map_of(cb::with(cb::with(cb::with(cb::peercred1(), 3, cb::tx(url)), 4, cb::arr(d)), 6, cb::bs(Bytes(32, 0x5a))));
    CHECK(big.size() == 260);
    CHECK(peercred_decode(sp(big), &v) && v.n_direct == 4 && v.has_pin);
    expect("largest PeerCred", check(issuer().grant(kCapClassContact, kWeek, nullptr, {{7, big}, {8, k82}})), "");
}

static void test_relay_urls() {
    struct Case {
        const char* url;
        bool pinned;
        bool want;
    };
    static const Case cases[] = {
        {"https://hub.agentnetwork.org.cn:8443/", false, true},
        {"https://hub2.agentnetwork.org.cn/", false, true},
        {"https://Hub.Example.COM:443/", false, false},  // lowercase DNS names only (registry 0.4.0)
        {"https://HUB.agentnetwork.org.cn/", false, false},
        {"https://localhost:1/", false, true},
        {"https://a-b.c/", false, true},
        {"https://x/", false, true},
        {"https://hub.agentnetwork.org.cn:8443/", true, true},  // a pin with a host name: the rule is the relay's, not the decoder's
        {"https://203.0.113.7:8443/", true, true},
        {"https://[2001:db8::7]:8443/", true, true},
        {"https://[::1]/", true, true},
        {"https://[::]/", true, true},
        {"https://[1:2:3:4:5:6:7:8]/", true, true},
        {"https://[1:2:3:4:5:6:7:0]/", true, true},
        {"https://[fe80::a:b]/", true, true},
        {"https://[1:0:0:2::3]/", true, true},
        {"https://[1::2:3:0:0:4]/", true, true},      // equal zero runs: the first is "::"
        {"https://[2001:db8::7]/", true, true},
        // IPv6 literals in another than their canonical form (RFC 5952), and
        // IPv4-mapped ones, are refused.
        {"https://[1:2:3:4:5:6:7::]/", true, false},  // one zero group is written 0
        {"https://[FE80::A:b]/", true, false},
        {"https://[2001:0db8::7]/", true, false},
        {"https://[2001:db8:0:0:0:0:0:7]/", true, false},
        {"https://[1:0:0:2:0:0:0:3]/", true, false},  // the longest zero run is "::"
        {"https://[1:0:0:2:3::4]/", true, false},     // the first of equal runs is "::"
        {"https://[::ffff:192.0.2.1]:7842/", true, false},
        {"https://[::ffff:c000:201]/", true, false},
        {"https://[::ffff:0:0]/", true, false},
        {"https://[::1.2.3.4]/", true, false},
        {"https://203.0.113.7:8443/", false, false},  // an IP literal only with key 6
        {"https://[2001:db8::7]:8443/", false, false},
        {"http://hub.agentnetwork.org.cn/", false, false},
        {"HTTPS://hub.agentnetwork.org.cn/", false, false},
        {"https://hub.agentnetwork.org.cn", false, false},
        {"https://hub.agentnetwork.org.cn/x", false, false},
        {"https://hub.agentnetwork.org.cn/x/", false, false},
        {"https://hub.agentnetwork.org.cn/?q", false, false},
        {"https://hub.agentnetwork.org.cn?q/", false, false},
        {"https://hub.agentnetwork.org.cn#f/", false, false},
        {"https://user@hub.agentnetwork.org.cn/", false, false},
        {"https://user:pw@hub.agentnetwork.org.cn/", false, false},
        {"https://hub:0/", false, false},
        {"https://hub:65536/", false, false},
        {"https://hub:08443/", false, false},
        {"https://hub:/", false, false},
        {"https://hub:84a3/", false, false},
        {"https://hub:8443:1/", false, false},
        {"https:///", false, false},
        {"https://-hub/", false, false},
        {"https://hub-/", false, false},
        {"https://h_b/", false, false},
        {"https://hub..cn/", false, false},
        {"https://hub.cn./", false, false},
        {"https://.hub.cn/", false, false},
        {"https://hub cn/", false, false},
        {"https://1.2.3/", true, false},      // numeric, and not an IPv4 literal
        {"https://1.2.3.256/", true, false},
        {"https://01.2.3.4/", true, false},
        {"https://0x7f.0.0.1/", true, false},
        {"https://2001:db8::7/", true, false},  // IPv6 without brackets
        {"https://[2001:db8::7/", true, false},
        {"https://[2001:db8::7]x/", true, false},
        {"https://[2001:db8::7]:/", true, false},
        {"https://[]/", true, false},
        {"https://[1::2::3]/", true, false},
        {"https://[1:2:3:4:5:6:7:8:9]/", true, false},
        {"https://[1:2:3:4:5:6:7]/", true, false},
        {"https://[12345::1]/", true, false},
        {"https://[:1]/", true, false},
        {"https://[1:]/", true, false},
        {"https://[:::]/", true, false},
        {"https://[fe80::1%25eth0]/", true, false},
        {"https://[::1.2.3]/", true, false},
        {"https://[1.2.3.4]/", true, false},
    };
    int failed = 0;
    for (const Case& c : cases) {
        bool got = peercred_relay_ok(Span(c.url), c.pinned);
        if (got != c.want) {
            fprintf(stderr, "relay URL %s (pinned %d): %d, want %d\n", c.url, c.pinned, got, c.want);
            ++failed;
        }
    }
    CHECK(failed == 0);
    std::string label64 = "https://" + std::string(64, 'a') + ".cn/";
    CHECK(!peercred_relay_ok(sp(label64), false));
    std::string label63 = "https://" + std::string(63, 'a') + ".cn/";
    CHECK(peercred_relay_ok(sp(label63), false));
    std::string u96 = "https://" + std::string(63, 'a') + "." + std::string(17, 'b') + ":65535/";
    std::string u97 = "https://" + std::string(63, 'a') + "." + std::string(18, 'b') + ":65535/";
    CHECK(u96.size() == 96 && peercred_relay_ok(sp(u96), false));
    CHECK(u97.size() == 97 && !peercred_relay_ok(sp(u97), false));
}

static void test_grant_keys() {
    const Issuer& is = issuer();
    const uint64_t contact = kCapClassContact, stranger = kCapClassStranger;
    const Bytes pc1 = t::unhex(cb::kPeerCred1), pc2 = t::unhex(cb::kPeerCred2);
    const Bytes k81 = t::unhex(cb::kGrantKey8One), k82 = t::unhex(cb::kGrantKey8Empty);
    const Bytes two = cb::arr({cb::tx(cb::kHub2Aid), cb::tx(cb::kAgentAid)});

    // Kept: what a wire-4 node writes (keys 7 and 8, key 8 empty or with an
    // entry), each key alone, and with the keys of before.
    GrantView gv;
    expect("PEERCRED-1 and GRANT-KEY8-1", check(is.grant(contact, kWeek, nullptr, {{7, pc1}, {8, k81}}), nullptr, cb::kTs, &gv), "");
    CHECK(gv.has_peer && gv.has_mbox && gv.n_mbox == 1 && !gv.has_ix);
    expect("PEERCRED-1 and GRANT-KEY8-2", check(is.grant(contact, kWeek, nullptr, {{7, pc1}, {8, k82}}), nullptr, cb::kTs, &gv), "");
    CHECK(gv.has_peer && gv.has_mbox && gv.n_mbox == 0);
    expect("PEERCRED-2 alone", check(is.grant(contact, kWeek, nullptr, {{7, pc2}}), nullptr, cb::kTs, &gv), "");
    CHECK(gv.has_peer && !gv.has_mbox);
    expect("GRANT-KEY8-1 alone", check(is.grant(contact, kWeek, nullptr, {{8, k81}})), "");
    expect("GRANT-KEY8-2 alone", check(is.grant(contact, kWeek, nullptr, {{8, k82}}), nullptr, cb::kTs, &gv), "");
    CHECK(!gv.has_peer && gv.has_mbox && gv.n_mbox == 0);
    expect("key 8 with two entries", check(is.grant(contact, kWeek, nullptr, {{8, two}}), nullptr, cb::kTs, &gv), "");
    CHECK(gv.n_mbox == 2);
    expect("keys 5 to 8", check(is.grant(contact, kWeek, nullptr, {{5, cb::tx("192.0.2.10:4710")}, {6, Bytes{0xf5}}, {7, pc1}, {8, k81}})), "");
    expect("key 5 as before", check(is.grant(contact, kWeek, nullptr, {{5, cb::tx("[2001:db8::1]:4710")}})), "");
    expect("key 8 empty in a stranger grant", check(is.grant(stranger, kWeek, nullptr, {{8, k82}})), "");
    expect("key 8 empty in a one-shot grant", check(is.grant(stranger, kWeek, "ix_1", {{8, k82}}), "ix_1"), "");
    expect("key 8 entries in a one-shot contact grant", check(is.grant(contact, kWeek, "ix_1", {{8, k81}}), "ix_1"), "");
    expect("PeerCred direct only", check(is.grant(contact, kWeek, nullptr, {{7, cb::map_of(cb::without(cb::peercred1(), 3))}})), "");
    expect("PeerCred exp equal to cap_exp", check(is.grant(contact, kWeek, nullptr, {{7, cb::map_of(cb::peercred1(kWeek))}})), "");
    {
        const uint64_t cap_exp = cb::kTs + 20 * cb::kDayMs, at = cb::kTs + 14 * cb::kDayMs;
        expect("PeerCred exp 14 days after the message", check(is.grant(contact, cap_exp, nullptr, {{7, cb::map_of(cb::peercred1(at))}})), "");
        expect("PeerCred exp past 14 days after the message",
               check(is.grant(contact, cap_exp, nullptr, {{7, cb::map_of(cb::peercred1(at + 1))}})), "peer");
        // Measured from the message time, not from the arrival.
        expect("PeerCred exp past 14 days after an older message",
               check(is.grant(contact, cap_exp, nullptr, {{7, cb::map_of(cb::peercred1(at))}}), nullptr, cb::kTs - 1), "peer");
    }
    expect("PeerCred exp in the past", check(is.grant(contact, kWeek, nullptr, {{7, cb::map_of(cb::peercred1(cb::kTs - 1))}})), "");
    expect("PeerCred IPv4 relay with pin",
           check(is.grant(contact, kWeek, nullptr,
                          {{7, cb::map_of(cb::with(cb::with(cb::peercred1(), 3, cb::tx("https://203.0.113.7:8443/")), 6, cb::bs(Bytes(32, 1))))}})),
           "");

    // Placement: key 7 only in a contact peer capability, within its time
    // bounds; key 8 entries only in a contact capability.
    expect("key 7 in a stranger grant", check(is.grant(stranger, kWeek, nullptr, {{7, pc1}, {8, k82}})), "peer");
    expect("key 7 in a one-shot grant", check(is.grant(contact, kWeek, "ix_1", {{7, pc1}, {8, k82}}), "ix_1"), "peer");
    expect("PeerCred exp after cap_exp", check(is.grant(contact, kWeek - 1, nullptr, {{7, pc1}})), "peer");
    expect("key 8 entries in a stranger grant", check(is.grant(stranger, kWeek, nullptr, {{8, k81}})), "mbox");
    expect("key 8 entries in a stranger one-shot grant", check(is.grant(stranger, kWeek, "ix_1", {{8, k81}}), "ix_1"), "mbox");
    // The earlier steps still come first.
    expect("class 3 with key 7", check(is.grant(3, kWeek, nullptr, {{7, pc1}})), "class");
    expect("key 5 in a stranger grant with key 7", check(is.grant(stranger, kWeek, nullptr, {{5, cb::tx("192.0.2.10:4710")}, {7, pc1}})), "p2p");

    // Grant keys: 1 to 8 only.
    expect("key 9", check(is.grant(contact, kWeek, nullptr, {{8, k82}, {9, cb::u(0)}})), "decode");
    expect("key 0", check(is.grant(contact, kWeek, nullptr, {{0, cb::u(0)}})), "decode");
    expect("key 64", check(is.grant(contact, kWeek, nullptr, {{64, cb::u(0)}})), "decode");
    expect("keys 7 and 8 out of order", check(is.grant(contact, kWeek, nullptr, {{8, k82}, {7, pc1}}, true)), "decode");
    expect("key 7 twice", check(is.grant(contact, kWeek, nullptr, {{7, pc1}, {7, pc1}}, true)), "decode");

    // Key 7: a PeerCred, decoded strictly.
    struct PcCase {
        const char* name;
        Bytes pc;
    };
    const Entries p = cb::peercred1();
    const Bytes id = t::unhex(cb::kEndpoint);
    Bytes small_order(32, 0);
    small_order[0] = 1;  // the neutral element
    const std::string relay = "https://hub.agentnetwork.org.cn:8443/";
    std::vector<PcCase> bad = {
        {"a byte string", cb::bs(pc1)},
        {"an array", cb::arr({cb::u(1)})},
        {"an empty map", cb::map_raw({})},
        {"v missing", cb::map_of(cb::without(p, 1))},
        {"id missing", cb::map_of(cb::without(p, 2))},
        {"exp missing", cb::map_of(cb::without(p, 5))},
        {"neither relay nor direct", cb::map_of(cb::without(cb::without(p, 3), 4))},
        {"key 0", cb::map_of(cb::with(p, 0, cb::u(0)))},
        {"key 7", cb::map_of(cb::with(p, 7, cb::u(0)))},
        {"keys out of order", cb::map_raw({{1, cb::u(1)}, {2, cb::bs(id)}, {4, p[3].second}, {3, p[2].second}, {5, p[4].second}})},
        {"a key twice", cb::map_raw({{1, cb::u(1)}, {1, cb::u(1)}, {2, cb::bs(id)}, {3, p[2].second}, {5, p[4].second}})},
        {"v 2", cb::map_of(cb::with(p, 1, cb::u(2)))},
        {"v 0", cb::map_of(cb::with(p, 1, cb::u(0)))},
        {"v as text", cb::map_of(cb::with(p, 1, cb::tx("1")))},
        {"v not shortest", cb::map_of(cb::with(p, 1, Bytes{0x18, 0x01}))},
        {"id of 31 bytes", cb::map_of(cb::with(p, 2, cb::bs(Bytes(id.begin(), id.end() - 1))))},
        {"id of 33 bytes", cb::map_of(cb::with(p, 2, cb::bs(cb::cat(id, Bytes{0}))))},
        {"id of small order", cb::map_of(cb::with(p, 2, cb::bs(small_order)))},
        {"id as text", cb::map_of(cb::with(p, 2, cb::tx(std::string(32, 'a'))))},
        {"relay as bytes", cb::map_of(cb::with(p, 3, cb::bs(Bytes(relay.begin(), relay.end()))))},
        {"relay not UTF-8", cb::map_of(cb::with(p, 3, cb::tx("https://hub\xff.cn/")))},
        {"relay of 97 bytes", cb::map_of(cb::with(p, 3, cb::tx("https://" + std::string(63, 'a') + "." + std::string(18, 'b') + ":65535/")))},
        {"relay with user info", cb::map_of(cb::with(p, 3, cb::tx("https://u@hub.agentnetwork.org.cn/")))},
        {"relay with a query", cb::map_of(cb::with(p, 3, cb::tx("https://hub.agentnetwork.org.cn/?a=1")))},
        {"relay over http", cb::map_of(cb::with(p, 3, cb::tx("http://hub.agentnetwork.org.cn/")))},
        {"relay IP literal without pin", cb::map_of(cb::with(p, 3, cb::tx("https://203.0.113.7:8443/")))},
        {"relay empty", cb::map_of(cb::with(p, 3, cb::tx("")))},
        {"direct empty", cb::map_of(cb::with(p, 4, cb::arr({})))},
        {"direct with five entries",
         cb::map_of(cb::with(p, 4, cb::arr({cb::bs(t::unhex("cb007101a2a9")), cb::bs(t::unhex("cb007102a2a9")), cb::bs(t::unhex("cb007103a2a9")),
                                             cb::bs(t::unhex("cb007104a2a9")), cb::bs(t::unhex("cb007105a2a9"))})))},
        {"direct entry of 5 bytes", cb::map_of(cb::with(p, 4, cb::arr({cb::bs(t::unhex("cb007107a2"))})))},
        {"direct entry of 7 bytes", cb::map_of(cb::with(p, 4, cb::arr({cb::bs(t::unhex("cb007107a2a900"))})))},
        {"direct entry of 17 bytes", cb::map_of(cb::with(p, 4, cb::arr({cb::bs(t::unhex("20010db8000000000000000000000007a2"))})))},
        {"direct entry of 19 bytes", cb::map_of(cb::with(p, 4, cb::arr({cb::bs(t::unhex("20010db8000000000000000000000007a2a900"))})))},
        {"direct IPv4 port 0", cb::map_of(cb::with(p, 4, cb::arr({cb::bs(t::unhex("cb0071070000"))})))},
        {"direct IPv6 port 0", cb::map_of(cb::with(p, 4, cb::arr({cb::bs(t::unhex("20010db80000000000000000000000070000"))})))},
        {"direct IPv4-mapped IPv6", cb::map_of(cb::with(p, 4, cb::arr({cb::bs(t::unhex("00000000000000000000ffffcb007107a2a9"))})))},
        {"direct entries repeated", cb::map_of(cb::with(p, 4, cb::arr({cb::bs(t::unhex("cb007107a2a9")), cb::bs(t::unhex("cb007107a2a9"))})))},
        {"direct entry as text", cb::map_of(cb::with(p, 4, cb::arr({cb::tx("203.0.113.7:41641")})))},
        {"direct as bytes", cb::map_of(cb::with(p, 4, cb::bs(t::unhex("cb007107a2a9"))))},
        {"exp as text", cb::map_of(cb::with(p, 5, cb::tx("1767830400000")))},
        {"exp negative", cb::map_of(cb::with(p, 5, Bytes{0x20}))},
        {"exp not shortest", cb::map_of(cb::with(p, 5, Bytes{0x1b, 0, 0, 0, 0, 0, 0, 0, 5}))},
        {"exp as a float", cb::map_of(cb::with(p, 5, Bytes{0xfa, 0x4f, 0, 0, 0}))},
        {"exp tagged", cb::map_of(cb::with(p, 5, cb::cat(Bytes{0xc1}, cb::u(kWeek))))},
        {"pin without relay", cb::map_of(cb::with(cb::without(p, 3), 6, cb::bs(Bytes(32, 1))))},
        {"pin of 31 bytes", cb::map_of(cb::with(p, 6, cb::bs(Bytes(31, 1))))},
        {"pin as text", cb::map_of(cb::with(p, 6, cb::tx(std::string(32, 'a'))))},
        {"indefinite-length map", cb::cat(cb::cat(Bytes{0xbf}, Bytes(pc1.begin() + 1, pc1.end())), Bytes{0xff})},
    };
    {
        // Trailing bytes after the map (a caller that hands more than one item).
        PeerCredView v;
        CHECK(!peercred_decode(sp(cb::cat(pc1, Bytes{0x00})), &v));
    }
    for (const PcCase& c : bad) {
        PeerCredView v;
        if (peercred_decode(sp(c.pc), &v)) fprintf(stderr, "PeerCred %s: decoded\n", c.name);
        CHECK(!peercred_decode(sp(c.pc), &v));
        expect(c.name, check(is.grant(contact, kWeek, nullptr, {{7, c.pc}, {8, k82}})), "decode");
    }

    // Key 8: an array of at most two distinct AIDs other than key 3.
    struct MbCase {
        const char* name;
        Bytes mb;
    };
    std::vector<MbCase> bad8 = {
        {"three entries", cb::arr({cb::tx(cb::kHub2Aid), cb::tx(cb::kAgentAid), cb::tx("bafyreifhmgdofcos57yx2v5lzwljsqfc4mlrn2gykylcewpskc2f5blb7e")})},
        {"an entry as bytes", cb::arr({cb::bs(Bytes(cb::kHub2Aid, cb::kHub2Aid + 59))})},
        {"an entry that is not an AID", cb::arr({cb::tx("hub2.agentnetwork.org.cn")})},
        {"an entry in upper case", cb::arr({cb::tx("BAFYREID2JRB5UDDZP3KN4DRG3XHTHQRFUY3WIRBVJLHNPDJ5RQ4JZM4X7Y")})},
        {"an empty entry", cb::arr({cb::tx("")})},
        {"an entry repeated", cb::arr({cb::tx(cb::kHub2Aid), cb::tx(cb::kHub2Aid)})},
        {"an entry equal to key 3", cb::arr({cb::tx(cb::kHubAid)})},
        {"a map", cb::map_raw({{1, cb::tx(cb::kHub2Aid)}})},
        {"text", cb::tx(cb::kHub2Aid)},
        {"null", Bytes{0xf6}},
        {"nested array", cb::arr({cb::arr({})})},
    };
    for (const MbCase& c : bad8) expect(c.name, check(is.grant(contact, kWeek, nullptr, {{7, pc1}, {8, c.mb}})), "decode");
}

// GRANTV2-1: grant-only messages sealed by ANetCore v0.16.2 (host/oracle)
// open here with an empty body, the same signature preimage and ack key, and
// their grants (keys 7 and 8) are kept; ANetCore v0.16.2 itself, like a
// card before 0.6.2, refuses the grants.
namespace {

struct OneKey : OpenerKeys {
    Bytes sk, kid;
    bool epoch_key(const uint8_t k[16], uint8_t out[32]) override {
        if (kid.size() != 16 || memcmp(k, kid.data(), 16) != 0) return false;
        memcpy(out, sk.data(), 32);
        return true;
    }
    bool ix_key(const uint8_t*, uint8_t*, char*, size_t, char*, size_t) override { return false; }
};

struct BodyCheck : OpenerClient {
    std::string type;
    uint64_t len = 1;
    size_t bytes = 0;
    int begun = 0, ended = 0;
    bool body_begin(Span t, uint64_t n) override {
        type.assign(reinterpret_cast<const char*>(t.p), t.n);
        len = n;
        ++begun;
        return true;
    }
    bool body_bytes(const uint8_t*, size_t n) override {
        bytes += n;
        return true;
    }
    bool body_end() override {
        ++ended;
        return true;
    }
};

}  // namespace

static void test_grantv2_1() {
    auto v = t::load_json(t::testdata_dir() + "/grant-v2-1.json");
    OneKey keys;
    keys.sk = (*v)["recipient"]["sk"].bytes();
    keys.kid = (*v)["recipient"]["kid"].bytes();
    uint8_t kid[16];
    enc_kid((*v)["recipient"]["pub"].bytes().data(), kid);
    CHECK(memcmp(kid, keys.kid.data(), 16) == 0);
    std::string self = (*v)["recipient"]["aid"].s(), from = (*v)["sender"]["aid"].s();
    auto sender = (*v)["sender"]["pub"].bytes();
    KeySetInfo ks;
    memset(&ks, 0, sizeof ks);
    snprintf(ks.aid, sizeof ks.aid, "%s", from.c_str());
    ks.mbox_epoch = (*v)["mbox"]["epoch"].u();
    auto mpub = (*v)["mbox"]["pub"].bytes();
    memcpy(ks.mbox_pub, mpub.data(), 32);
    const uint64_t ts = (*v)["ts"].u();
    const auto& cases = (*v)["cases"];
    CHECK(cases.size() == 2);
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto& c = cases.at(i);
        auto env = c["envelope"].bytes();
        for (size_t pattern = 0; pattern < 3; ++pattern) {
            BodyCheck body;
            Opener o(self.c_str(), keys, body, 12 * 1024);
            bool ok = true;
            for (size_t off = 0, k = pattern; ok && off < env.size(); ++k) {
                size_t take = pattern == 0 ? env.size() : 1 + (k * 7919) % 61;
                if (take > env.size() - off) take = env.size() - off;
                ok = o.feed(env.data() + off, take);
                off += take;
            }
            ok = ok && o.finish();
            if (!ok) fprintf(stderr, "GRANTV2-1 %s: %s\n", c["name"].s().c_str(), o.reason());
            CHECK(ok);
            if (!ok) continue;
            const InnerView& in = o.inner();
            CHECK(body.type == "anet.peercred/1" && body.begun == 1 && body.ended == 1 && body.len == 0 && body.bytes == 0);
            CHECK(in.type.eq("anet.peercred/1") && in.body_len == 0 && in.ix.n == 0 && in.ts == ts);
            CHECK_EQ_HEX(o.ack_key(), 32, c["ack_key"].s());
            auto pre = c["sig_preimage"].bytes();
            uint8_t want[64], got[64];
            Sha512 h1;
            h1.update(pre.data(), pre.size());
            h1.final(want);
            Sha512 h2;
            o.preimage().write(h2);
            h2.final(got);
            CHECK(memcmp(want, got, 64) == 0);
            CHECK(ed25519_verify_stream(sender.data(), o.preimage(), in.sig.p));
            CHECK_EQ_HEX(in.grant.p, in.grant.n, c["grant"].s());
            GrantView gv;
            const char* step = grant_check(in.grant, from.c_str(), in.ix, in.ts, &ks, ts, &gv);
            if (step) fprintf(stderr, "GRANTV2-1 %s: grant step %s\n", c["name"].s().c_str(), step);
            CHECK(step == nullptr && gv.has_peer && gv.has_mbox && gv.n_mbox == (i == 0 ? 1u : 0u) && !gv.has_ix);
        }
        CHECK(c["v016_grant"].s().find("grant has key 7") != std::string::npos);
    }
}

// The ANetCore goldens of connectivity v2 (branch wp/v4-core, 03f4f79;
// tests/testdata/anetcore-v017): the card decodes and judges every case as
// ANetCore does.
static void test_anetcore_goldens() {
    const std::string dir = t::testdata_dir() + "/anetcore-v017/";
    {
        auto v = t::load_json(dir + "vec-peercred-1.json");
        CHECK((*v)["endpoint"].s() == cb::kEndpoint);
        const auto& valid = (*v)["valid"];
        CHECK(valid.size() == 2);
        for (size_t i = 0; i < valid.size(); ++i) {
            const auto& c = valid.at(i);
            auto raw = c["hex"].bytes();
            PeerCredView pc;
            bool ok = peercred_decode(sp(raw), &pc);
            if (!ok) fprintf(stderr, "PEERCRED-1 valid %s: refused\n", c["name"].s().c_str());
            CHECK(ok && pc.relay.eq(c["relay"].s().c_str()) && pc.n_direct == c["direct"].size() && pc.exp == c["exp"].u());
            for (const Bytes& r : cb::respellings(raw)) CHECK(!peercred_decode(sp(r), &pc));
        }
        CHECK(valid.at(0)["hex"].s() == cb::kPeerCred1);
        const auto& invalid = (*v)["invalid"];
        CHECK(invalid.size() == 29);
        bool upper = false;
        for (size_t i = 0; i < invalid.size(); ++i) {
            const auto& c = invalid.at(i);
            auto raw = c["hex"].bytes();
            PeerCredView pc;
            bool ok = peercred_decode(sp(raw), &pc);
            if (ok) fprintf(stderr, "PEERCRED-1 invalid %s: decoded\n", c["name"].s().c_str());
            CHECK(!ok);
            if (c["name"].s() == "relay in upper case") upper = true;
        }
        CHECK(upper);
    }
    {
        auto v = t::load_json(dir + "vec-peercred-2.json");
        auto raw = (*v)["hex"].bytes();
        PeerCredView pc;
        CHECK((*v)["hex"].s() == cb::kPeerCred2);
        CHECK(peercred_decode(sp(raw), &pc) && pc.relay.eq((*v)["relay"].s().c_str()) && pc.exp == (*v)["exp"].u());
    }
    {
        auto v1 = t::load_json(dir + "vec-grant-key8-1.json");
        auto v2 = t::load_json(dir + "vec-grant-key8-2.json");
        CHECK((*v1)["hex"].s() == cb::kGrantKey8One && (*v1)["aids"].size() == 1 && (*v1)["aids"].at(0).s() == cb::kHub2Aid);
        CHECK((*v2)["hex"].s() == cb::kGrantKey8Empty && (*v2)["aids"].size() == 0);
    }
    {
        auto v = t::load_json(dir + "vec-grant-2.json");
        KeySetInfo ks;
        memset(&ks, 0, sizeof ks);
        std::string issuer = (*v)["issuer"].s(), ix = (*v)["ix"].s();
        snprintf(ks.aid, sizeof ks.aid, "%s", issuer.c_str());
        ks.mbox_epoch = (*v)["mbox"]["epoch"].u();
        auto mpub = (*v)["mbox"]["pub"].bytes();
        memcpy(ks.mbox_pub, mpub.data(), 32);
        uint8_t seed[32], pub[32];
        std::string label = (*v)["mbox"]["seed_label"].s();
        sha256(label.data(), label.size(), seed);
        ed25519_public(seed, pub);
        CHECK(memcmp(pub, mpub.data(), 32) == 0);
        const auto& grants = (*v)["grants"];
        for (size_t i = 0; i < grants.size(); ++i) {
            auto g = grants.at(i)["grant"].bytes();
            GrantView gv;
            const char* step = grant_check(sp(g), issuer.c_str(), sp(ix), (*v)["ts"].u(), &ks, (*v)["now"].u(), &gv);
            if (step) fprintf(stderr, "GRANT-2 grant %s: step %s\n", grants.at(i)["name"].s().c_str(), step);
            CHECK(step == nullptr);
            // Each spelling with one head longer than needed is refused.
            size_t wrong = 0;
            for (const Bytes& r : cb::respellings(g)) {
                const char* s = grant_check(sp(r), issuer.c_str(), sp(ix), (*v)["ts"].u(), &ks, (*v)["now"].u(), &gv);
                if (!s || strcmp(s, "decode") != 0) ++wrong;
            }
            if (wrong) fprintf(stderr, "GRANT-2 grant %s: %zu longer spellings not refused\n", grants.at(i)["name"].s().c_str(), wrong);
            CHECK(wrong == 0);
        }
        const auto& cases = (*v)["cases"];
        CHECK(cases.size() == 31);
        for (size_t i = 0; i < cases.size(); ++i) {
            const auto& c = cases.at(i);
            auto g = c["grant"].bytes();
            GrantView gv;
            const char* step = grant_check(sp(g), issuer.c_str(), sp(ix), c["ts"].u(), &ks, c["now"].u(), &gv);
            expect(("GRANT-2 " + c["name"].s()).c_str(), step ? step : "", c["step"].s().c_str());
        }
    }
}

// peercred_decode without allocating.
static bool peercred_ok(const Bytes& raw) {
    PeerCredView v;
    alloc_track::on = true;
    const size_t before = alloc_track::total;
    const bool ok = peercred_decode(sp(raw), &v);
    const bool allocated = alloc_track::total != before;
    alloc_track::on = false;
    CHECK(!allocated);
    return ok;
}

// Every spelling of g with one head longer than needed is refused at the
// decode step; returns how many there were.
static size_t refuse_respellings(const char* name, const Bytes& g, const char* ix) {
    const std::vector<Bytes> rs = cb::respellings(g);
    size_t wrong = 0;
    for (const Bytes& r : rs) {
        const std::string step = check(r, ix);
        if (step != "decode") {
            if (!wrong) fprintf(stderr, "grant %s re-spelled as %s: step '%s'\n", name, t::hex(r.data(), r.size()).c_str(), step.c_str());
            ++wrong;
        }
    }
    CHECK(!rs.empty() && wrong == 0);
    return rs.size();
}

static void test_noncanonical_heads() {
    // Since ANetCore 6d05de6 its strict decoders refuse a value written with
    // a longer head than needed (a second spelling of the same field). The
    // card's reader refuses every such head, at any depth: each head of a
    // grant, of its PeerCred (key 7) and of key 8, in each longer width, is
    // refused at the decode step, before any signature check, and the check
    // allocates nothing.
    const Issuer& is = issuer();
    const Bytes pc1 = t::unhex(cb::kPeerCred1), pc2 = t::unhex(cb::kPeerCred2);
    const Bytes k81 = t::unhex(cb::kGrantKey8One), k82 = t::unhex(cb::kGrantKey8Empty);
    const Bytes g1 = is.grant(kCapClassContact, kWeek, nullptr,
                              {{5, cb::tx("192.0.2.10:4710")}, {6, Bytes{0xf5}}, {7, pc1}, {8, k81}});
    const Bytes g2 = is.grant(kCapClassStranger, kWeek, "ix_1", {{8, k82}});
    expect("keys 1 to 3 and 5 to 8", check(g1), "");
    expect("one-shot with key 8 empty", check(g2, "ix_1"), "");
    size_t n = refuse_respellings("keys 1 to 3 and 5 to 8", g1, nullptr);
    n += refuse_respellings("one-shot with key 8 empty", g2, "ix_1");

    // PeerCred on its own (PEERCRED-1 and PEERCRED-2).
    for (const Bytes* pc : {&pc1, &pc2}) {
        CHECK(peercred_ok(*pc));
        for (const Bytes& r : cb::respellings(*pc)) {
            ++n;
            CHECK(!peercred_ok(r));
        }
    }

    // The Cap's body is a byte string: each spelling of it is signed again by
    // the issuer, so the signature holds, and the body decoder refuses it.
    CapBody b;
    snprintf(b.owner, sizeof b.owner, "%s", cb::kAgentAid);
    b.epoch = 1;
    memset(b.cap_id, 0x22, 16);
    b.cls = kCapClassContact;
    b.cap_exp = kWeek;
    memcpy(b.holder, is.hpub, 32);
    Buf body;
    CHECK(capbody_encode(b, body));
    auto grant_of = [&](const Bytes& cap_body) {
        uint8_t sk[64], pk[32], sig[64];
        ed25519_keypair(is.mseed, sk, pk);
        ed25519_sign(sk, cap_body.data(), cap_body.size(), sig);
        const Bytes cap = cb::map_of({{1, cb::bs(cap_body)}, {2, cb::bs(Bytes(sig, sig + 64))}});
        return cb::map_of({{1, cap}, {2, cb::bs(Bytes(is.hseed, is.hseed + 32))}, {3, cb::tx(cb::kHubAid)}, {8, k81}});
    };
    const Bytes cb0(body.data(), body.data() + body.size());
    expect("Cap signed again", check(grant_of(cb0)), "");
    const std::vector<Bytes> brs = cb::respellings(cb0);
    size_t wrong = 0;
    for (const Bytes& r : brs) {
        if (check(grant_of(r)) != "body") ++wrong;
    }
    CHECK(brs.size() > 10 && wrong == 0);
    n += brs.size();
    printf("non-shortest heads: %zu spellings of grants, Cap bodies and PeerCreds checked\n", n);
}

void run_grant_v2_tests() {
    test_appendix_vectors();
    test_relay_urls();
    test_grant_keys();
    test_grantv2_1();
    test_anetcore_goldens();
    test_noncanonical_heads();
}
