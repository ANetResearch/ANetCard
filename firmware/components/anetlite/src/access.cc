#include "access.h"

#include <cstring>

#include "cbor.h"
#include "crypto.h"
#include "seal.h"

namespace anetlite {

static const char kCapType[] = "anet.cap/1";
static const char kAccessLabel[] = "anet-access/v2";
static const char kKeySetType[] = "anet.enckeys/2";

static bool copy_aid(char* dst, Span s) {
    if (s.n == 0 || s.n > kCidTextLen || memchr(s.p, 0, s.n)) return false;
    memcpy(dst, s.p, s.n);
    dst[s.n] = 0;
    return true;
}

// ---- capabilities ----------------------------------------------------------------------

bool capbody_encode(const CapBody& b, Buf& out) {
    CborW w(out);
    w.map(7);
    w.kv_text(0, Span(kCapType));
    w.kv_text(1, Span(b.owner));
    w.kv_uint(2, b.epoch);
    w.kv_bytes(3, Span(b.cap_id, 16));
    w.kv_uint(4, b.cls);
    w.kv_uint(5, b.cap_exp);
    w.kv_bytes(6, Span(b.holder, 32));
    return w.ok();
}

// Decodes every field; type and class are judged by the caller (they are
// separate steps of CheckGrant and VerifyAccess).
static bool capbody_fields(Span raw, CapBody* b, Span* type) {
    CborMap m;
    if (!m.parse(raw) || m.count() != 7) return false;
    for (int i = 0; i < 7; ++i)
        if (m.at(i).key != static_cast<uint64_t>(i)) return false;
    Span owner, id, holder;
    if (!m.get_text(0, type) || !m.get_text(1, &owner) || !m.get_uint(2, &b->epoch) || !m.get_bytes(3, &id) ||
        !m.get_uint(4, &b->cls) || !m.get_uint(5, &b->cap_exp) || !m.get_bytes(6, &holder))
        return false;
    if (id.n != 16 || holder.n != 32 || ed25519_small_order(holder.p)) return false;
    if (owner.n > kCidTextLen) return false;
    memcpy(b->owner, owner.p, owner.n);
    b->owner[owner.n] = 0;
    memcpy(b->cap_id, id.p, 16);
    memcpy(b->holder, holder.p, 32);
    return true;
}

bool capbody_decode(Span raw, CapBody* b) {
    Span type;
    return capbody_fields(raw, b, &type) && type.eq(kCapType);
}

bool cap_issue(const uint8_t mbox_seed[32], const CapBody& b, Buf& out) {
    Buf body;
    if (!capbody_encode(b, body)) return false;
    uint8_t sk[64], pk[32], sig[64];
    ed25519_keypair(mbox_seed, sk, pk);
    ed25519_sign(sk, body.data(), body.size(), sig);
    wipe(sk, sizeof sk);
    CborW w(out);
    w.map(2);
    w.kv_bytes(1, body.span());
    w.kv_bytes(2, Span(sig, 64));
    return w.ok();
}

bool cap_decode(Span raw, Span* body, Span* sig) {
    CborMap m;
    if (!m.parse(raw) || m.count() != 2) return false;
    return m.get_bytes(1, body) && m.get_bytes(2, sig) && sig->n == 64;
}

bool access_kind0(Buf& out) {
    CborW w(out);
    w.map(1);
    w.kv_uint(1, 0);
    return w.ok();
}

bool access_kind1(Span cap, const uint8_t holder_seed[32], const uint8_t env_digest[32], Buf& out) {
    Span body, sig;
    CapBody b;
    if (!cap_decode(cap, &body, &sig) || !capbody_decode(body, &b)) return false;
    uint8_t sk[64], pk[32], proof[64];
    ed25519_keypair(holder_seed, sk, pk);
    uint8_t in[15 + 16 + 32];
    memcpy(in, kAccessLabel, 14);
    in[14] = 0;
    memcpy(in + 15, b.cap_id, 16);
    memcpy(in + 31, env_digest, 32);
    ed25519_sign(sk, in, sizeof in, proof);
    wipe(sk, sizeof sk);
    CborW w(out);
    w.map(3);
    w.kv_uint(1, 1);
    w.uint(2);
    w.raw(cap);
    w.kv_bytes(3, Span(proof, 64));
    return w.ok();
}

static bool cap_exp_in_window(uint64_t cap_exp, uint64_t now) {
    uint64_t lo = now > kCapExpGraceMs ? now - kCapExpGraceMs : 0;
    return lo <= cap_exp && cap_exp <= now + kCapExpMaxAheadMs;
}

// ---- grants -----------------------------------------------------------------------------

static bool p2p_addr_ok(Span a) {
    if (a.n == 0 || a.n > 262) return false;
    // host:port, an IPv6 literal in brackets; the port 1..65535.
    size_t colon = a.n;
    for (size_t i = a.n; i > 0; --i)
        if (a.p[i - 1] == ':') { colon = i - 1; break; }
    if (colon == a.n || colon == 0 || colon + 1 == a.n || a.n - colon - 1 > 5) return false;
    uint32_t port = 0;
    for (size_t i = colon + 1; i < a.n; ++i) {
        if (a.p[i] < '0' || a.p[i] > '9') return false;
        port = port * 10 + (a.p[i] - '0');
    }
    if (port == 0 || port > 65535) return false;
    Span host(a.p, colon);
    if (host.p[0] == '[') {
        if (host.n < 3 || host.p[host.n - 1] != ']') return false;
    } else if (memchr(host.p, ':', host.n)) {
        return false;
    }
    return true;
}

// ---- PeerCred (Grant key 7) and standby mailbox hubs (Grant key 8) ------------------------

static bool is_digit(uint8_t c) { return c >= '0' && c <= '9'; }

static bool is_lower_hex(uint8_t c) { return is_digit(c) || (c >= 'a' && c <= 'f'); }

// A dotted-quad IPv4 literal: four decimal octets 0-255 without leading zeros
// (the canonical form).
static bool ipv4_text_ok(Span s) {
    size_t i = 0;
    for (int part = 0; part < 4; ++part) {
        if (part > 0) {
            if (i == s.n || s.p[i] != '.') return false;
            ++i;
        }
        size_t start = i;
        uint32_t v = 0;
        while (i < s.n && is_digit(s.p[i]) && i - start < 3) v = v * 10 + (s.p[i++] - '0');
        size_t len = i - start;
        if (len == 0 || v > 255 || (len > 1 && s.p[start] == '0')) return false;
    }
    return i == s.n;
}

// An IPv6 literal in its canonical text form (RFC 5952, as Go's
// netip.Addr.String writes it), not IPv4-mapped (::ffff:0:0/96), no zone.
// The text is parsed into its eight groups (lowercase hex, 1-4 digits, at
// most one "::"), written back in canonical form and compared byte for byte:
// lowercase, no leading zeros, the longest run of two or more zero groups
// (the first of equal runs) written "::", a single zero group written "0".
static bool ipv6_canonical_ok(Span s) {
    if (s.n < 2 || s.n > 39) return false;
    uint16_t head[8], tail[8];
    size_t nh = 0, nt = 0, i = 0;
    bool gap = false;
    if (s.p[0] == ':') {
        if (s.p[1] != ':') return false;
        gap = true;
        i = 2;
    }
    while (i < s.n) {
        uint32_t v = 0;
        size_t j = i;
        while (j < s.n && j - i < 4 && is_lower_hex(s.p[j])) {
            uint8_t c = s.p[j++];
            v = v * 16 + (is_digit(c) ? c - '0' : c - 'a' + 10);
        }
        if (j == i || nh + nt == 8) return false;
        if (gap) tail[nt++] = static_cast<uint16_t>(v);
        else head[nh++] = static_cast<uint16_t>(v);
        i = j;
        if (i == s.n) break;
        if (s.p[i] != ':') return false;   // a fifth digit, a dotted tail or another byte
        if (++i == s.n) return false;      // a single trailing colon
        if (s.p[i] == ':') {
            if (gap) return false;
            gap = true;
            ++i;
        }
    }
    if (gap ? nh + nt > 7 : nh != 8) return false;
    uint16_t g[8] = {0};
    for (size_t k = 0; k < nh; ++k) g[k] = head[k];
    for (size_t k = 0; k < nt; ++k) g[8 - nt + k] = tail[k];
    if (g[0] == 0 && g[1] == 0 && g[2] == 0 && g[3] == 0 && g[4] == 0 && g[5] == 0xffff) return false;
    // The canonical form.
    int zs = -1, zl = 0;
    for (int k = 0; k < 8; ++k) {
        int e = k;
        while (e < 8 && g[e] == 0) ++e;
        if (e - k >= 2 && e - k > zl) {
            zs = k;
            zl = e - k;
        }
    }
    char out[40];
    size_t n = 0;
    for (int k = 0; k < 8; ++k) {
        if (k == zs) {
            out[n++] = ':';
            out[n++] = ':';
            k += zl;
            if (k >= 8) break;
        } else if (k > 0) {
            out[n++] = ':';
        }
        bool lead = true;
        for (int shift = 12; shift >= 0; shift -= 4) {
            unsigned d = (g[k] >> shift) & 0xf;
            if (lead && d == 0 && shift > 0) continue;
            lead = false;
            out[n++] = "0123456789abcdef"[d];
        }
    }
    return n == s.n && memcmp(out, s.p, n) == 0;
}

// A DNS host name: 1-253 bytes of labels of 1-63 lowercase letters, digits
// and hyphens, no label beginning or ending with a hyphen. A name whose last
// label is all digits is not a host name: it is an IPv4 literal (or an
// ambiguous numeric form, which is refused).
static bool dns_name_ok(Span s) {
    if (s.n == 0 || s.n > 253) return false;
    size_t start = 0;
    bool numeric = false;
    for (size_t i = 0; i <= s.n; ++i) {
        if (i < s.n && s.p[i] != '.') {
            uint8_t c = s.p[i];
            if (!(is_digit(c) || (c >= 'a' && c <= 'z') || c == '-')) return false;
            continue;
        }
        size_t len = i - start;
        if (len == 0 || len > 63 || s.p[start] == '-' || s.p[i - 1] == '-') return false;
        numeric = true;
        for (size_t k = start; k < i; ++k)
            if (!is_digit(s.p[k])) numeric = false;
        start = i + 1;
    }
    return !numeric;
}

bool peercred_relay_ok(Span u, bool pinned) {
    static const char kScheme[] = "https://";
    const size_t sl = sizeof kScheme - 1;
    if (u.n > kPeerCredRelayMaxBytes || u.n < sl + 2 || memcmp(u.p, kScheme, sl) != 0) return false;
    // The authority runs to the path, which is exactly the final "/". It holds
    // only lowercase letters, digits, "-", ".", ":", "[" and "]": no other
    // path, no query, fragment or user info, no upper case.
    if (u.p[u.n - 1] != '/') return false;
    Span auth(u.p + sl, u.n - sl - 1);
    for (size_t i = 0; i < auth.n; ++i) {
        uint8_t c = auth.p[i];
        if (!(is_digit(c) || (c >= 'a' && c <= 'z') || c == '-' || c == '.' || c == ':' || c == '[' || c == ']'))
            return false;
    }
    Span host = auth, port;
    bool has_port = false;
    if (auth.p[0] == '[') {
        const uint8_t* close = static_cast<const uint8_t*>(memchr(auth.p, ']', auth.n));
        if (!close) return false;
        host = Span(auth.p + 1, static_cast<size_t>(close - auth.p) - 1);
        size_t rest = auth.n - static_cast<size_t>(close - auth.p) - 1;
        if (rest) {
            if (close[1] != ':') return false;
            has_port = true;
            port = Span(close + 2, rest - 1);
        }
        if (!ipv6_canonical_ok(host)) return false;
        if (!pinned) return false;  // an IP literal only with key 6
    } else {
        const uint8_t* colon = static_cast<const uint8_t*>(memchr(auth.p, ':', auth.n));
        if (colon) {
            host = Span(auth.p, static_cast<size_t>(colon - auth.p));
            has_port = true;
            port = Span(colon + 1, auth.n - host.n - 1);
        }
        if (ipv4_text_ok(host)) {
            if (!pinned) return false;
        } else if (!dns_name_ok(host)) {
            return false;
        }
    }
    if (has_port) {
        if (port.n == 0 || port.n > 5 || port.p[0] == '0') return false;
        uint32_t v = 0;
        for (size_t i = 0; i < port.n; ++i) {
            if (!is_digit(port.p[i])) return false;
            v = v * 10 + (port.p[i] - '0');
        }
        if (v > 65535) return false;
    }
    return true;
}

// PeerCred key 4: 1-4 distinct entries of 6 bytes (IPv4, port) or 18 bytes
// (IPv6 outside ::ffff:0:0/96, port), port not 0.
static bool peercred_direct(CborR& r, size_t* count) {
    size_t n;
    if (!r.array(&n) || n < 1 || n > kPeerCredDirectMax) return false;
    Span e[kPeerCredDirectMax];
    for (size_t i = 0; i < n; ++i) {
        if (!r.bytes(&e[i]) || (e[i].n != 6 && e[i].n != 18)) return false;
        if (e[i].p[e[i].n - 2] == 0 && e[i].p[e[i].n - 1] == 0) return false;
        if (e[i].n == 18) {
            static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
            if (memcmp(e[i].p, mapped, 12) == 0) return false;
        }
        for (size_t j = 0; j < i; ++j)
            if (e[j].eq(e[i])) return false;
    }
    *count = n;
    return true;
}

bool peercred_decode(Span raw, PeerCredView* v) {
    *v = PeerCredView();
    if (raw.n == 0 || raw.n > kPeerCredMaxBytes) return false;
    CborR r(raw);
    size_t n;
    if (!r.map(&n) || n > 6) return false;
    bool has[7] = {false};
    uint64_t last = 0;
    for (size_t i = 0; i < n; ++i) {
        uint64_t k;
        if (!r.uint(&k) || k < 1 || k > 6 || (i > 0 && k <= last)) return false;
        last = k;
        has[k] = true;
        Span s;
        switch (k) {
            case 1:
                if (!r.uint(&v->v) || v->v != 1) return false;  // 1: the go-iroh profile
                break;
            case 2:
                if (!r.bytes(&s) || s.n != 32 || ed25519_small_order(s.p)) return false;
                v->id = s.p;
                break;
            case 3:
                if (!r.text(&v->relay)) return false;  // judged below, with key 6
                break;
            case 4:
                if (!peercred_direct(r, &v->n_direct)) return false;
                break;
            case 5:
                if (!r.uint(&v->exp)) return false;
                break;
            case 6:
                if (!r.bytes(&s) || s.n != 32) return false;
                break;
        }
    }
    if (!r.at_end() || !has[1] || !has[2] || !has[5] || (!has[3] && !has[4]) || (has[6] && !has[3])) return false;
    if (has[3] && !peercred_relay_ok(v->relay, has[6])) return false;
    v->has_relay = has[3];
    v->has_pin = has[6];
    return true;
}

// Grant key 8: an array of at most kGrantMboxMax distinct AIDs, none of them
// the grant's home (key 3).
static bool grant_mbox(Span raw, Span home, size_t* count) {
    CborR r(raw);
    size_t n;
    if (!r.array(&n) || n > kGrantMboxMax) return false;
    Span e[kGrantMboxMax];
    for (size_t i = 0; i < n; ++i) {
        if (!r.text(&e[i]) || !valid_aid(e[i]) || e[i].eq(home)) return false;
        for (size_t j = 0; j < i; ++j)
            if (e[j].eq(e[i])) return false;
    }
    if (!r.at_end()) return false;
    *count = n;
    return true;
}

// Grant keys 7 and 8, step "decode". A function of its own and not inlined,
// so that its locals are off the stack while grant_check verifies the
// capability's signature (the deepest point of a poll).
__attribute__((noinline)) static bool grant_v2_keys(const CborMap& m, Span home, GrantView* g) {
    const Span* peer = m.get(7);
    const Span* mbox = m.get(8);
    g->has_peer = peer != nullptr;
    g->has_mbox = mbox != nullptr;
    g->peer_exp = 0;
    g->n_mbox = 0;
    if (peer) {
        PeerCredView pc;
        if (!peercred_decode(*peer, &pc)) return false;
        g->peer_exp = pc.exp;
    }
    return !mbox || grant_mbox(*mbox, home, &g->n_mbox);
}

const char* grant_check(Span grant, const char* from, Span ix, uint64_t ts, const KeySetInfo* keys, uint64_t now,
                        GrantView* g) {
    CborMap m;
    if (!m.parse(grant)) return "decode";
    for (int i = 0; i < m.count(); ++i)
        if (m.at(i).key < 1 || m.at(i).key > 8) return "decode";
    const Span* cap = m.get(1);
    Span body, sig, seed, home;
    if (!cap || !cap_decode(*cap, &body, &sig)) return "decode";
    if (!m.get_bytes(2, &seed) || seed.n != 32) return "decode";
    if (!m.get_text(3, &home) || !valid_aid(home) || !copy_aid(g->home, home)) return "decode";
    g->has_ix = false;
    if (m.has(4)) {
        if (!m.get_text(4, &g->ix)) return "decode";
        g->has_ix = true;
    }
    Span p2p;
    bool has_p2p = m.has(5);
    if (has_p2p && (!m.get_text(5, &p2p) || !p2p_addr_ok(p2p))) return "decode";
    bool pay;
    bool has_pay = m.has(6);
    if (has_pay && !m.get_bool(6, &pay)) return "decode";
    if (!grant_v2_keys(m, home, g)) return "decode";
    g->cap = *cap;
    memcpy(g->holder_seed, seed.p, 32);
    Span type;
    if (!capbody_fields(body, &g->body, &type)) return "body";
    if (!type.eq(kCapType)) return "type";
    if (strcmp(g->body.owner, from) != 0) return "owner";
    if (!keys || strcmp(keys->aid, from) != 0) return "keys";
    if (keys->mbox_epoch == 0 || g->body.epoch != keys->mbox_epoch) return "epoch";
    if (ed25519_small_order(keys->mbox_pub) || !ed25519_verify(keys->mbox_pub, body.p, body.n, sig.p)) return "sig";
    uint8_t pk[32];
    ed25519_public(g->holder_seed, pk);
    if (memcmp(pk, g->body.holder, 32) != 0) return "holder";
    if (g->body.cls != kCapClassContact && g->body.cls != kCapClassStranger) return "class";
    if (!cap_exp_in_window(g->body.cap_exp, now)) return "exp";
    if (g->has_ix && !g->ix.eq(ix)) return "ix";
    if (has_p2p && (g->body.cls != kCapClassContact || g->has_ix)) return "p2p";
    if (has_pay && g->has_ix) return "pay";
    if (g->has_peer && (g->body.cls != kCapClassContact || g->has_ix || g->peer_exp > g->body.cap_exp ||
                        (g->peer_exp > ts && g->peer_exp - ts > kPeerCredMaxAheadMs)))
        return "peer";
    if (g->n_mbox && g->body.cls != kCapClassContact) return "mbox";
    return nullptr;
}

bool grant_build(Span cap, const uint8_t holder_seed[32], const char* home, const char* ix, Buf& out) {
    CborW w(out);
    w.map(ix ? 4 : 3);
    w.uint(1);
    w.raw(cap);
    w.kv_bytes(2, Span(holder_seed, 32));
    w.kv_text(3, Span(home));
    if (ix) w.kv_text(4, Span(ix));
    return w.ok();
}

// ---- dack ---------------------------------------------------------------------------------

static void dack_mac(const uint8_t k[32], const char* label, const uint8_t* extra, size_t en, uint8_t out[32]) {
    HmacSha256 h(k, 32);
    h.update(label, strlen(label));
    if (en) h.update(extra, en);
    h.final(out);
}

void dack_handle(const uint8_t ack_key[32], uint8_t handle[16]) {
    uint8_t m[32];
    dack_mac(ack_key, "anet-dack-handle/v1", nullptr, 0, m);
    memcpy(handle, m, 16);
}

void dack_token(const uint8_t ack_key[32], uint8_t outcome, uint8_t tok[16]) {
    uint8_t m[32];
    dack_mac(ack_key, "anet-dack-tok/v1", &outcome, 1, m);
    memcpy(tok, m, 16);
}

bool dack_valid_reason(const char* r, size_t n) {
    if (n == 0 || n > 30 || r[0] < 'a' || r[0] > 'z') return false;
    for (size_t i = 1; i < n; ++i) {
        char c = r[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

bool dack_make(const uint8_t ack_key[32], uint8_t outcome, const char* reason, uint32_t retry, const uint8_t nonce[12],
               uint8_t out[kDackLen]) {
    size_t rl = reason ? strlen(reason) : 0;
    if (outcome != kOutcomeProcessed && outcome != kOutcomeRefused) return false;
    if (rl && !dack_valid_reason(reason, rl)) return false;
    if (outcome == kOutcomeProcessed && (rl || retry)) return false;
    static const uint8_t zero[32] = {0};
    if (ct_equal(ack_key, zero, 32)) return false;
    uint8_t pt[36] = {0};
    pt[0] = 1;
    put_be32(pt + 1, retry > 86400 ? 86400 : retry);
    pt[5] = static_cast<uint8_t>(rl);
    memcpy(pt + 6, reason ? reason : "", rl);
    uint8_t nk[32];
    dack_mac(ack_key, "anet-dack-note/v1", nullptr, 0, nk);
    dack_token(ack_key, outcome, out);
    memcpy(out + 16, nonce, 12);
    chachapoly_seal(nk, nonce, out, 16, pt, sizeof pt, out + 28);
    wipe(nk, sizeof nk);
    return true;
}

uint8_t dack_verify(const uint8_t ack_key[32], const uint8_t* d, size_t n, DackNote* note) {
    note->ok = false;
    note->reason[0] = 0;
    note->retry_after = 0;
    if (n != kDackLen) return 0;
    uint8_t outcome = 0;
    for (uint8_t o = 1; o <= 2; ++o) {
        uint8_t t[16];
        dack_token(ack_key, o, t);
        if (ct_equal(t, d, 16) && !outcome) outcome = o;
    }
    if (!outcome) return 0;
    uint8_t nk[32], pt[36];
    dack_mac(ack_key, "anet-dack-note/v1", nullptr, 0, nk);
    bool ok = chachapoly_open(nk, d + 16, d, 16, d + 28, 52, pt);
    wipe(nk, sizeof nk);
    if (!ok || pt[0] != 1 || pt[5] > 30) return outcome;
    size_t l = pt[5];
    if (l && !dack_valid_reason(reinterpret_cast<const char*>(pt + 6), l)) return outcome;
    for (size_t i = 6 + l; i < 36; ++i)
        if (pt[i]) return outcome;
    memcpy(note->reason, pt + 6, l);
    note->reason[l] = 0;
    uint32_t r = get_be32(pt + 1);
    note->retry_after = r > 86400 ? 86400 : r;
    note->ok = true;
    return outcome;
}

uint32_t retry_bucket(uint32_t seconds, bool day_window, uint64_t now_ms) {
    if (day_window) {
        uint64_t left = kEpochMs - now_ms % kEpochMs;
        uint64_t s = (left + 999) / 1000;
        s = (s + 899) / 900 * 900;
        return static_cast<uint32_t>(s > 86400 ? 86400 : s);
    }
    if (seconds == 0) return 0;
    static const uint32_t tiers[] = {1, 5, 15, 60, 300, 900, 3600};
    for (uint32_t t : tiers)
        if (seconds <= t) return t;
    return 3600;
}

// ---- key sets ---------------------------------------------------------------------------

static bool enckey_decode(Span raw, EncKeyView* k) {
    CborMap m;
    if (!m.parse(raw) || m.count() != 5) return false;
    for (int i = 0; i < 5; ++i)
        if (m.at(i).key != static_cast<uint64_t>(i + 1)) return false;
    Span kid, pub;
    if (!m.get_bytes(1, &kid) || !m.get_uint(2, &k->suite) || !m.get_bytes(3, &pub) || !m.get_uint(4, &k->not_before) ||
        !m.get_uint(5, &k->not_after))
        return false;
    if (kid.n != 16 || k->suite == 0 || k->suite > 0xff) return false;
    if (k->suite == kSuiteX25519 && pub.n != 32) return false;
    if (pub.n == 0) return false;
    // KID(suite, pub)
    Sha256 h;
    h.update_str("anet-enc-kid/v1");
    h.update_byte(static_cast<uint8_t>(k->suite));
    h.update(pub.p, pub.n);
    uint8_t d[32];
    h.final(d);
    if (memcmp(d, kid.p, 16) != 0) return false;
    memcpy(k->kid, kid.p, 16);
    memset(k->pub, 0, 32);
    memcpy(k->pub, pub.p, pub.n < 32 ? pub.n : 32);
    if (k->not_after <= k->not_before || k->not_after - k->not_before > kMaxKeyValidityMs) return false;
    return true;
}

static bool keyset_fields(Span set, KeySetInfo* info, Span* keys) {
    CborMap m;
    if (!m.parse(set) || m.count() != 6) return false;
    for (int i = 0; i < 6; ++i)
        if (m.at(i).key != static_cast<uint64_t>(i)) return false;
    Span t, aid;
    if (!m.get_text(0, &t) || !t.eq(kKeySetType)) return false;
    if (!m.get_text(1, &aid) || !copy_aid(info->aid, aid)) return false;
    if (!m.get_uint(2, &info->seq) || !m.get_uint(4, &info->issued_at)) return false;
    *keys = *m.get(3);
    CborMap mb;
    Span mpub;
    if (!mb.parse(*m.get(5)) || mb.count() != 2 || !mb.get_uint(1, &info->mbox_epoch) || !mb.get_bytes(2, &mpub))
        return false;
    if (info->mbox_epoch == 0 || mpub.n != 32 || ed25519_small_order(mpub.p)) return false;
    memcpy(info->mbox_pub, mpub.p, 32);
    return true;
}

bool keyset_decode(Span set, KeySetInfo* info) {
    Span keys;
    if (!keyset_fields(set, info, &keys)) return false;
    CborR r(keys);
    size_t n;
    if (!r.array(&n) || n == 0 || n > static_cast<size_t>(kMaxKeysPerSet)) return false;
    // Ascending not_before; distinct kids (compared pairwise by hash prefix).
    uint64_t last_nb = 0;
    uint8_t kids[kMaxKeysPerSet][16];
    for (size_t i = 0; i < n; ++i) {
        Span raw;
        EncKeyView k;
        if (!r.item(&raw) || !enckey_decode(raw, &k)) return false;
        if (i > 0 && k.not_before < last_nb) return false;
        last_nb = k.not_before;
        for (size_t j = 0; j < i; ++j)
            if (memcmp(kids[j], k.kid, 16) == 0) return false;
        memcpy(kids[i], k.kid, 16);
    }
    if (!r.at_end()) return false;
    info->n_keys = static_cast<int>(n);
    return true;
}

bool keyset_key(Span set, int i, EncKeyView* k) {
    KeySetInfo info;
    Span keys;
    if (!keyset_fields(set, &info, &keys)) return false;
    CborR r(keys);
    size_t n;
    if (!r.array(&n) || i < 0 || static_cast<size_t>(i) >= n) return false;
    Span raw;
    for (int j = 0; j <= i; ++j)
        if (!r.item(&raw)) return false;
    return enckey_decode(raw, k);
}

static bool valid_at(const EncKeyView& k, uint64_t t) { return k.not_before <= t && t < k.not_after; }

bool keyset_select(Span set, uint64_t now, EncKeyView* out) {
    KeySetInfo info;
    if (!keyset_decode(set, &info)) return false;
    bool found = false;
    for (int pass = 0; pass < 2 && !found; ++pass) {
        uint64_t t = pass == 0 ? now : now + kClockSkewMs;
        for (int i = 0; i < info.n_keys; ++i) {
            EncKeyView k;
            if (!keyset_key(set, i, &k) || k.suite != kSuiteX25519 || !valid_at(k, t)) continue;
            bool better = !found || (pass == 0 ? k.not_before >= out->not_before : k.not_before < out->not_before);
            if (better) {
                *out = k;
                found = true;
            }
        }
    }
    return found;
}

const char* keyset_verify(Span signed_set, const char* aid, const KelInfo& kel, uint64_t now, Span* set_out,
                          KeySetInfo* info) {
    CborMap m;
    Span set, sig;
    uint64_t seq;
    if (!m.parse(signed_set) || m.count() != 3 || !m.get_bytes(1, &set) || !m.get_uint(2, &seq) || !m.get_bytes(3, &sig))
        return "bad-keyset";
    if (!keyset_decode(set, info)) return "bad-keyset";
    if (strcmp(kel.aid, aid) != 0 || strcmp(info->aid, aid) != 0) return "aid-mismatch";
    if (sig.n != 64) return "bad-sig";
    if (seq >= static_cast<uint64_t>(kel.n)) return "bad-key-state";
    if (kel.st[kel.n - 1].deactivated) return "revoked-key";
    if (!kel.st[seq].active) return "bad-key-state";
    if (!kel_verify_object(kel, seq, now, set, sig.p)) return "bad-sig";
    bool any = false;
    for (int i = 0; i < info->n_keys && !any; ++i) {
        EncKeyView k;
        if (keyset_key(set, i, &k) && valid_at(k, now + kClockSkewMs)) any = true;
    }
    if (!any) return "bad-keyset";
    *set_out = set;
    return nullptr;
}

bool keyset_encode(const KeySetSpec& s, Buf& out) {
    CborW w(out);
    w.map(6);
    w.kv_text(0, Span(kKeySetType));
    w.kv_text(1, Span(s.aid));
    w.kv_uint(2, s.seq);
    w.uint(3);
    w.array(static_cast<size_t>(s.n));
    for (int i = 0; i < s.n; ++i) {
        const EncKeyView& k = s.keys[i];
        w.map(5);
        w.kv_bytes(1, Span(k.kid, 16));
        w.kv_uint(2, kSuiteX25519);
        w.kv_bytes(3, Span(k.pub, 32));
        w.kv_uint(4, k.not_before);
        w.kv_uint(5, k.not_after);
    }
    w.kv_uint(4, s.issued_at);
    w.uint(5);
    w.map(2);
    w.kv_uint(1, s.mbox_epoch);
    w.kv_bytes(2, Span(s.mbox_pub, 32));
    return w.ok();
}

bool keyset_sign(Span set, uint64_t key_state_seq, const uint8_t sk64[64], Buf& out) {
    uint8_t sig[64];
    ed25519_sign(sk64, set.p, set.n, sig);
    CborW w(out);
    w.map(3);
    w.kv_bytes(1, set);
    w.kv_uint(2, key_state_seq);
    w.kv_bytes(3, Span(sig, 64));
    return w.ok();
}

}  // namespace anetlite
