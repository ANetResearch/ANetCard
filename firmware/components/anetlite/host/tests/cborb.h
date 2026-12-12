// Test-side CBOR builders and the ANet connectivity v2 vectors of the
// specification's Appendix A (PEERCRED-1, PEERCRED-2, GRANT-KEY8-1,
// GRANT-KEY8-2). The builders write whatever they are given, including
// non-canonical maps, so tests can build refused values too; respellings()
// gives every spelling of an item with one head longer than needed.
#pragma once

#include <algorithm>
#include <cstdint>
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

// The heads of one CBOR item in order. The content of byte and text strings
// is not walked: a byte string holding CBOR is re-spelled on its own.
struct Head {
    size_t off, len;  // offset of the initial byte; 1, 2, 3, 5 or 9 bytes
    uint8_t major;
    uint64_t v;
};
inline bool walk(const Bytes& b, size_t* pos, std::vector<Head>* out, int depth = 0) {
    if (*pos >= b.size() || depth > 32) return false;
    Head h{*pos, 1, static_cast<uint8_t>(b[*pos] >> 5), 0};
    const uint8_t ai = b[*pos] & 31;
    if (ai < 24) {
        h.v = ai;
    } else if (ai <= 27) {
        h.len = 1 + (size_t(1) << (ai - 24));
        if (*pos + h.len > b.size()) return false;
        for (size_t i = 1; i < h.len; ++i) h.v = (h.v << 8) | b[*pos + i];
    } else {
        return false;
    }
    out->push_back(h);
    *pos += h.len;
    switch (h.major) {
        case anetlite::kMajBytes:
        case anetlite::kMajText:
            if (h.v > b.size() - *pos) return false;
            *pos += h.v;
            return true;
        case anetlite::kMajArray:
        case anetlite::kMajMap:
            for (uint64_t i = 0; i < (h.major == anetlite::kMajMap ? 2 : 1) * h.v; ++i)
                if (!walk(b, pos, out, depth + 1)) return false;
            return true;
        case anetlite::kMajTag:
            return walk(b, pos, out, depth + 1);
        default:
            return true;
    }
}
inline std::vector<Head> heads(const Bytes& b) {
    std::vector<Head> out;
    size_t pos = 0;
    if (!walk(b, &pos, &out) || pos != b.size()) out.clear();
    return out;
}
// b with head h written in `width` bytes (2, 3, 5 or 9), its value unchanged.
inline Bytes longer(const Bytes& b, const Head& h, size_t width) {
    const uint8_t ai = width == 2 ? 24 : width == 3 ? 25 : width == 5 ? 26 : 27;
    Bytes out(b.begin(), b.begin() + static_cast<long>(h.off));
    out.push_back(static_cast<uint8_t>(h.major << 5 | ai));
    for (size_t i = width - 1; i-- > 0;) out.push_back(static_cast<uint8_t>(h.v >> (8 * i)));
    out.insert(out.end(), b.begin() + static_cast<long>(h.off + h.len), b.end());
    return out;
}
// Every spelling of b with exactly one head longer than needed: each head in
// each longer width (the decoders of ANetCore refuse these since 6d05de6). A
// simple value is lengthened only to two bytes (0xf8 xx); wider heads of
// major 7 are floats, not other spellings.
// Only heads at offsets in [lo, hi) when given.
inline std::vector<Bytes> respellings(const Bytes& b, size_t lo = 0, size_t hi = SIZE_MAX) {
    std::vector<Bytes> out;
    for (const Head& h : heads(b))
        for (size_t w : {size_t(2), size_t(3), size_t(5), size_t(9)})
            if (h.off >= lo && h.off < hi && w > h.len && (h.major != anetlite::kMajSimple || w == 2))
                out.push_back(longer(b, h, w));
    return out;
}
// The value of key k in the top-level map b: [*off, *end), *hl its head length.
inline bool map_value(const Bytes& b, uint64_t k, size_t* off, size_t* end, size_t* hl) {
    std::vector<Head> hs;
    size_t pos = 0;
    if (!walk(b, &pos, &hs, 0) || hs.empty() || hs[0].major != anetlite::kMajMap) return false;
    pos = hs[0].len;
    for (uint64_t i = 0; i < hs[0].v; ++i) {
        std::vector<Head> kh;
        if (!walk(b, &pos, &kh) || kh[0].major != anetlite::kMajUint) return false;
        const size_t start = pos;
        std::vector<Head> vh;
        if (!walk(b, &pos, &vh)) return false;
        if (kh[0].v == k) {
            *off = start;
            *end = pos;
            *hl = vh[0].len;
            return true;
        }
    }
    return false;
}
// b with the byte string under key k replaced by bs(content).
inline Bytes with_bytes(const Bytes& b, uint64_t k, const Bytes& content) {
    size_t off, end, hl;
    if (!map_value(b, k, &off, &end, &hl)) return {};
    Bytes out(b.begin(), b.begin() + static_cast<long>(off));
    out = cat(cat(out, head(anetlite::kMajBytes, content.size())), content);
    out.insert(out.end(), b.begin() + static_cast<long>(end), b.end());
    return out;
}
// The top-level map b with the entry (k, raw) added in key order; raw is
// written as given, whatever it holds. Empty when b is not a map.
inline Bytes map_insert(const Bytes& b, uint64_t k, const Bytes& raw) {
    std::vector<Head> hs;
    size_t pos = 0;
    if (!walk(b, &pos, &hs) || hs[0].major != anetlite::kMajMap) return {};
    Entries e;
    pos = hs[0].len;
    for (uint64_t i = 0; i < hs[0].v; ++i) {
        std::vector<Head> kh, vh;
        if (!walk(b, &pos, &kh)) return {};
        const size_t start = pos;
        if (!walk(b, &pos, &vh)) return {};
        e.emplace_back(kh[0].v, Bytes(b.begin() + static_cast<long>(start), b.begin() + static_cast<long>(pos)));
    }
    size_t at = 0;
    while (at < e.size() && e[at].first < k) ++at;
    e.insert(e.begin() + static_cast<long>(at), {k, raw});
    return map_raw(e);
}

// The content of the byte string under key k of the map b.
inline Bytes bytes_at(const Bytes& b, uint64_t k) {
    size_t off, end, hl;
    if (!map_value(b, k, &off, &end, &hl)) return {};
    return Bytes(b.begin() + static_cast<long>(off + hl), b.begin() + static_cast<long>(end));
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
