// Test-side CBOR builders and the ANet connectivity v2 vectors of the
// specification's Appendix A (PEERCRED-1, PEERCRED-2, GRANT-KEY8-1,
// GRANT-KEY8-2). The builders write whatever they are given, including
// non-canonical maps, so tests can build refused values too.
#pragma once

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "../../src/cbor.h"
#include "testutil.h"

namespace cb {

using Bytes = std::vector<uint8_t>;
using Entries = std::vector<std::pair<uint64_t, Bytes>>;

inline Bytes head(uint8_t major, uint64_t v) {
    uint8_t h[9];
    size_t n = anetlite::cbor_head(major, v, h);
    return Bytes(h, h + n);
}
inline Bytes cat(Bytes a, const Bytes& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}
inline Bytes u(uint64_t v) { return head(anetlite::kMajUint, v); }
inline Bytes bs(const Bytes& v) { return cat(head(anetlite::kMajBytes, v.size()), v); }
inline Bytes tx(const std::string& s) { return cat(head(anetlite::kMajText, s.size()), Bytes(s.begin(), s.end())); }
inline Bytes arr(const std::vector<Bytes>& items) {
    Bytes out = head(anetlite::kMajArray, items.size());
    for (const Bytes& i : items) out = cat(out, i);
    return out;
}
// A map with the entries in the order given.
inline Bytes map_raw(const Entries& e) {
    Bytes out = head(anetlite::kMajMap, e.size());
    for (const auto& kv : e) out = cat(cat(out, u(kv.first)), kv.second);
    return out;
}
// A map with the entries in canonical (ascending key) order.
inline Bytes map_of(Entries e) {
    std::stable_sort(e.begin(), e.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    return map_raw(e);
}
// e with key k set to v (replaced, or added in key order).
inline Entries with(Entries e, uint64_t k, Bytes v) {
    for (auto& kv : e)
        if (kv.first == k) {
            kv.second = std::move(v);
            return e;
        }
    e.emplace_back(k, std::move(v));
    std::stable_sort(e.begin(), e.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    return e;
}
inline Entries without(Entries e, uint64_t k) {
    e.erase(std::remove_if(e.begin(), e.end(), [&](const auto& kv) { return kv.first == k; }), e.end());
    return e;
}

// Appendix A.
const uint64_t kTs = 1767225600000ull;
const uint64_t kDayMs = 86400000ull;
const char kAgentAid[] = "bafyreihnnooeomsi5widaw5oc2xiisivmuipzalyxxb7mybqwu4uj7ipay";
const char kHubAid[] = "bafyreicg3paeuo2nt4n575adgnovtr2y7aizti7643fxhk6zbmiaaa7q7y";
const char kHub2Aid[] = "bafyreid2jrb5uddzp3kn4drg3xhthqrfuy3wirbvjlhnpdj5rq4jzm4x7y";
const char kEndpointLabel[] = "anet-golden/v017/PEERCRED-1/endpoint";
const char kEndpoint[] = "44dd4ea0fe88f707122d8cd57eb8e9b4a349c08b15af42b7a1334e502efad504";
const char kPeerCred1[] =
    "a5010102582044dd4ea0fe88f707122d8cd57eb8e9b4a349c08b15af42b7a1334e502efad50403782568747470733a2f2f"
    "6875622e6167656e746e6574776f726b2e6f72672e636e3a383434332f04825220010db8000000000000000000000007a2a9"
    "46cb007107a2a9051b0000019b9ae72c00";
const char kPeerCred2[] =
    "a4010102582044dd4ea0fe88f707122d8cd57eb8e9b4a349c08b15af42b7a1334e502efad50403782668747470733a2f2f"
    "687562322e6167656e746e6574776f726b2e6f72672e636e3a383434332f051b0000019b9ae72c00";
const char kGrantKey8One[] =
    "81783b6261667972656964326a7262357564647a70336b6e34647267337868746871726675793377697262766a6c686e70646a"
    "357271346a7a6d34783779";
const char kGrantKey8Empty[] = "80";

// PEERCRED-1 as entries: relay, [2001:db8::7]:41641 and 203.0.113.7:41641, exp.
inline Entries peercred1(uint64_t exp = kTs + 7 * kDayMs) {
    return {{1, u(1)},
            {2, bs(t::unhex(kEndpoint))},
            {3, tx("https://hub.agentnetwork.org.cn:8443/")},
            {4, arr({bs(t::unhex("20010db8000000000000000000000007a2a9")), bs(t::unhex("cb007107a2a9"))})},
            {5, u(exp)}};
}

}  // namespace cb
