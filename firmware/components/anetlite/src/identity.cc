#include "identity.h"

#include <cstring>

#include "cbor.h"
#include "crypto.h"

namespace anetlite {

static const char kKelType[] = "anet.kel/2";
static const char kNextKeyLabel[] = "anet-kel-next/v1";

static void copy_text(char* dst, size_t cap, Span s) {
    size_t n = s.n < cap - 1 ? s.n : cap - 1;
    memcpy(dst, s.p, n);
    dst[n] = 0;
}

// ---- events -------------------------------------------------------------------------

bool encode_event(const EventSpec& e, Buf& out) {
    CborW w(out);
    bool rot = e.type == 'r';
    bool witness = rot && e.witness && e.witness[0];
    size_t n = 8 + (rot ? 2 : 0) + (witness ? 1 : 0);  // icp: 0,2,4,5,6,7,8,11; rot adds 1, 3 (and 9)
    w.map(n);
    w.kv_text(0, Span(kKelType));
    if (rot) w.kv_text(1, Span(e.aid));
    w.kv_uint(2, e.seq);
    if (rot) w.kv_text(3, Span(e.prev));
    w.kv_text(4, Span(rot ? "rot" : "icp"));
    w.uint(5);
    w.array(1);
    w.bytes(e.key, 32);
    w.kv_bytes(6, Span(e.next, 32));
    w.kv_uint(7, 1);
    w.kv_uint(8, e.ts);
    if (witness) {
        w.uint(9);
        w.array(1);
        w.text(e.witness);
    }
    w.kv_uint(11, e.toad);
    return w.ok();
}

bool kel_append_signed(Buf& events, Span event, const uint8_t sig[64], const char* event_id) {
    CborW w(events);
    w.map(3);
    w.uint(1);
    w.raw(event);
    w.kv_bytes(2, Span(sig, 64));
    w.kv_text(3, Span(event_id));
    return w.ok();
}

bool kel_wrap(Span events, int count, Buf& out) {
    CborW w(out);
    w.array(static_cast<size_t>(count));
    w.raw(events);
    return w.ok();
}

struct DecodedEvent {
    Span raw;
    Span type, aid, prev, witness;
    uint64_t seq = 0, ts = 0, kt = 0, toad = 0;
    bool has_toad = false, emergency = false, has_next = false, has_aid = false, has_prev = false;
    int n_witness = 0;
    uint8_t key[32];
    uint8_t next[32];
};

static bool decode_event(Span raw, DecodedEvent* e) {
    CborMap m;
    if (!m.parse(raw)) return false;
    static const uint64_t allowed[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12};
    if (!m.keys_within(allowed, 12)) return false;
    Span t;
    if (!m.get_text(0, &t) || !t.eq(kKelType)) return false;
    e->raw = raw;
    e->has_aid = m.get_text(1, &e->aid);
    if (!m.get_uint(2, &e->seq)) return false;
    e->has_prev = m.get_text(3, &e->prev);
    if (!m.get_text(4, &e->type)) return false;
    const Span* keys = m.get(5);
    if (!keys) return false;
    {
        CborR r(*keys);
        size_t cnt;
        Span k;
        if (!r.array(&cnt) || cnt != 1 || !r.bytes(&k) || k.n != 32 || !r.at_end()) return false;
        memcpy(e->key, k.p, 32);
    }
    Span nd;
    if (m.get_bytes(6, &nd)) {
        if (nd.n != 32) return false;
        memcpy(e->next, nd.p, 32);
        e->has_next = true;
    } else if (m.has(6)) {
        return false;
    }
    if (!m.get_uint(7, &e->kt) || e->kt != 1) return false;
    if (!m.get_uint(8, &e->ts) || e->ts == 0) return false;
    if (const Span* ws = m.get(9)) {
        CborR r(*ws);
        size_t cnt;
        if (!r.array(&cnt) || cnt != 1 || !r.text(&e->witness) || !r.at_end()) return false;
        e->n_witness = 1;
    }
    if (m.has(11)) {
        if (!m.get_uint(11, &e->toad)) return false;
        e->has_toad = true;
    }
    if (m.has(12)) {
        bool b;
        if (!m.get_bool(12, &b) || !b) return false;
        e->emergency = true;
    }
    return true;
}

bool kel_replay(Span kel, KelInfo* info) {
    CborR r(kel);
    size_t cnt;
    if (!r.array(&cnt) || cnt == 0 || cnt > static_cast<size_t>(kMaxKelEvents)) return false;
    info->n = 0;
    info->witness[0] = 0;
    char last_id[kCidTextLen + 1] = {0};
    uint64_t last_ts = 0;
    uint8_t committed[32];
    bool have_commit = false;
    uint64_t toad = 0;
    for (size_t i = 0; i < cnt; ++i) {
        Span se;
        if (!r.item(&se)) return false;
        CborMap m;
        if (!m.parse(se)) return false;
        static const uint64_t sk[] = {1, 2, 3};
        if (!m.keys_within(sk, 3) || m.count() != 3) return false;
        const Span* ev = m.get(1);
        Span sig, id;
        if (!ev || !m.get_bytes(2, &sig) || sig.n != 64 || !m.get_text(3, &id)) return false;
        DecodedEvent e;
        if (!decode_event(*ev, &e)) return false;
        if (ed25519_small_order(e.key)) return false;
        char cid[kCidTextLen + 1];
        cid_of(kCodecDagCbor, ev->p, ev->n, cid);
        if (!id.eq(cid)) return false;
        if (!ed25519_verify(e.key, ev->p, ev->n, sig.p)) return false;
        KeyState& ks = info->st[info->n];
        memset(&ks, 0, sizeof ks);
        ks.seq = e.seq;
        if (i == 0) {
            if (!e.type.eq("icp") || e.seq != 0 || e.has_aid || e.has_prev || !e.has_next || !e.has_toad ||
                (e.toad != kToadHub && e.toad != kToadAgent) || e.n_witness || e.emergency)
                return false;
            toad = e.toad;
            copy_text(info->aid, sizeof info->aid, Span(cid));
        } else {
            if (!e.has_aid || !e.aid.eq(info->aid) || e.seq != i || !e.has_prev || !e.prev.eq(last_id)) return false;
            if (e.ts <= last_ts) return false;
            if (info->st[info->n - 1].deactivated) return false;
            uint8_t d[32];
            sha256(e.key, 32, d);
            if (!have_commit || memcmp(d, committed, 32) != 0) return false;
            KeyState& prev = info->st[info->n - 1];
            prev.active = false;
            prev.superseded_at = e.ts;
            if (e.type.eq("rot")) {
                if (!e.has_next || !e.has_toad || e.toad != toad) return false;
                if (toad == kToadHub && e.n_witness) return false;
                if (toad == kToadAgent) {
                    if (e.n_witness != 1 || !valid_aid(e.witness) || e.witness.eq(info->aid)) return false;
                    copy_text(info->witness, sizeof info->witness, e.witness);
                }
                prev.urgent = e.emergency;
            } else if (e.type.eq("dip")) {
                if (e.has_next || e.n_witness || e.has_toad || e.emergency) return false;
                prev.urgent = true;
                ks.deactivated = true;
            } else {
                return false;
            }
        }
        if (!ks.deactivated) {
            memcpy(ks.key, e.key, 32);
            ks.has_key = true;
            ks.active = true;
        }
        if (e.has_next) {
            memcpy(committed, e.next, 32);
            have_commit = true;
        } else {
            have_commit = false;
        }
        copy_text(last_id, sizeof last_id, id);
        last_ts = e.ts;
        info->n++;
    }
    if (!r.at_end()) return false;
    info->toad = toad;
    copy_text(info->head, sizeof info->head, Span(last_id));
    info->last_ts = last_ts;
    info->has_next = have_commit;
    if (have_commit) memcpy(info->next_digest, committed, 32);
    return true;
}

bool key_usable_at(const KeyState& ks, uint64_t arrival, bool sender_rule) {
    if (ks.deactivated || !ks.has_key) return false;
    if (ks.active) return true;
    if (sender_rule && ks.urgent) return false;
    uint64_t grace = ks.urgent ? 0 : kRotationGraceMs;
    return arrival <= ks.superseded_at || arrival - ks.superseded_at <= grace;
}

bool kel_verify_object(const KelInfo& k, uint64_t seq, uint64_t msg_time, Span msg, const uint8_t sig[64]) {
    if (seq >= static_cast<uint64_t>(k.n)) return false;
    const KeyState& ks = k.st[seq];
    if (ks.deactivated || !ks.has_key) return false;
    if (!ed25519_verify(ks.key, msg.p, msg.n, sig)) return false;
    if (ks.active) return true;
    return msg_time != 0 && msg_time < ks.superseded_at;
}

// ---- recovery derivation ---------------------------------------------------------------

void recovery_seed(const uint8_t rs[32], const char* aid, uint64_t seq, uint8_t seed_out[32]) {
    uint8_t prk[32];
    hkdf_extract(reinterpret_cast<const uint8_t*>(kNextKeyLabel), strlen(kNextKeyLabel), rs, 32, prk);
    uint8_t tail[9];
    tail[0] = 0;
    put_be64(tail + 1, seq);
    hkdf_expand(prk, Span(aid), Span(tail, 9), Span(), seed_out, 32);
    wipe(prk, sizeof prk);
}

void recovery_next_digest(const uint8_t rs[32], const char* aid, uint64_t seq, uint8_t digest[32]) {
    uint8_t seed[32], pk[32];
    recovery_seed(rs, aid, seq, seed);
    ed25519_public(seed, pk);
    sha256(pk, 32, digest);
    wipe(seed, sizeof seed);
}

// ---- witness notices ---------------------------------------------------------------------

static bool notice_parts(Span wire, Span* body_raw, NoticeBody* body, Span* signer, uint64_t* seq, Span* sig) {
    CborMap w;
    if (!w.parse(wire) || w.count() != 2 || !w.get_bytes(1, body_raw)) return false;
    const Span* env = w.get(2);
    if (!env) return false;
    CborMap e;
    if (!e.parse(*env)) return false;
    static const uint64_t ek[] = {1, 2, 3, 4};
    int64_t alg;
    if (!e.keys_within(ek, 4) || !e.get_text(1, signer) || !e.get_uint(2, seq) || !e.get_int(3, &alg) || alg != -8 ||
        !e.get_bytes(4, sig) || sig->n != 64)
        return false;
    CborMap b;
    if (!b.parse(*body_raw) || b.count() != 6) return false;
    Span t, aid, head, wit;
    if (!b.get_text(0, &t) || !t.eq("anet.ksn/1") || !b.get_text(1, &aid) || !b.get_uint(2, &body->seq) ||
        !b.get_text(3, &head) || !b.get_uint(4, &body->observed_at) || !b.get_text(5, &wit))
        return false;
    copy_text(body->aid, sizeof body->aid, aid);
    copy_text(body->head, sizeof body->head, head);
    copy_text(body->witness, sizeof body->witness, wit);
    return true;
}

bool notice_decode(Span wire, NoticeBody* body) {
    Span br, signer, sig;
    uint64_t seq;
    return notice_parts(wire, &br, body, &signer, &seq, &sig);
}

void kel_tip(const KelInfo& k, KelTip* t) {
    memcpy(t->aid, k.aid, sizeof t->aid);
    t->n = k.n;
    t->toad = k.toad;
    memcpy(t->witness, k.witness, sizeof t->witness);
    memcpy(t->head, k.head, sizeof t->head);
    t->last_ts = k.last_ts;
}

bool notice_verify(Span wire, const KelTip& subject, const KelInfo& hub, uint64_t arrival, NoticeBody* out) {
    NoticeBody b;
    Span br, signer, sig;
    uint64_t seq;
    if (!notice_parts(wire, &br, &b, &signer, &seq, &sig)) return false;
    if (subject.toad != kToadAgent || subject.witness[0] == 0) return false;
    if (strcmp(b.aid, subject.aid) != 0 || b.seq != static_cast<uint64_t>(subject.n - 1) ||
        strcmp(b.head, subject.head) != 0)
        return false;
    if (strcmp(b.witness, subject.witness) != 0 || !signer.eq(b.witness)) return false;
    if (strcmp(hub.aid, b.witness) != 0 || hub.toad != kToadHub) return false;
    if (!kel_verify_object(hub, seq, b.observed_at, br, sig.p)) return false;
    const KeyState& ws = hub.st[seq];
    if (!ws.active && !key_usable_at(ws, arrival, false)) return false;
    if (b.observed_at > arrival && b.observed_at - arrival > kClockWindowMs) return false;
    if (arrival > b.observed_at && arrival - b.observed_at > kNoticeMaxAgeMs) return false;
    if (out) *out = b;
    return true;
}

}  // namespace anetlite
