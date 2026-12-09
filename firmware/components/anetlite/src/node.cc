// anetlite::Node: identity, hub, registration, encryption keys, directory
// lookups and sending. Receiving is in node_rx.cc.
#include <cstdio>
#include <cstdlib>
#include <new>

#include "node_impl.h"

namespace anetlite {

const char kStId[] = "al.id";
const char kStKel[] = "al.kel";
const char kStHub[] = "al.hub";
const char kStKeys[] = "al.keys";
const char kStKids[] = "al.kids";
const char kStNotice[] = "al.ntc";
const char kStAllow[] = "al.allow";
const char kStSeen[] = "al.seen";

static const char kWire[] = "3";
static const char kJson[] = "application/json";

const char* err_name(Err e) {
    switch (e) {
        case Err::Ok: return "ok";
        case Err::Transport: return "transport";
        case Err::Http: return "http";
        case Err::Protocol: return "protocol";
        case Err::Storage: return "storage";
        case Err::NoIdentity: return "no_identity";
        case Err::NotRegistered: return "not_registered";
        case Err::NoHub: return "no_hub";
        case Err::PeerUnknown: return "peer_unknown";
        case Err::PeerKeys: return "peer_keys";
        case Err::TaskUnknown: return "task_unknown";
        case Err::TooLarge: return "too_large";
        case Err::Aborted: return "aborted";
        case Err::NoMemory: return "no_memory";
        case Err::Invalid: return "invalid";
    }
    return "?";
}

static Status mk(Err e, const char* reason = "") {
    Status s;
    s.err = e;
    snprintf(s.reason, sizeof s.reason, "%s", reason);
    return s;
}

static void hex8(const uint8_t* d, char* out) {
    static const char hx[] = "0123456789abcdef";
    for (int i = 0; i < 4; ++i) {
        out[2 * i] = hx[d[i] >> 4];
        out[2 * i + 1] = hx[d[i] & 15];
    }
    out[8] = 0;
}

void peer_key(const char* aid, char out[16]) {
    uint8_t d[32];
    sha256(aid, strlen(aid), d);
    memcpy(out, "al.p.", 5);
    hex8(d, out + 5);
}

void task_key(const char* ix, char out[16]) {
    uint8_t d[32];
    sha256(ix, strlen(ix), d);
    memcpy(out, "al.t.", 5);
    hex8(d, out + 5);
}

static void copy_str(char* dst, size_t cap, Span s) {
    size_t n = s.n < cap - 1 ? s.n : cap - 1;
    if (n) memcpy(dst, s.p, n);
    dst[n] = 0;
}

// ---- HTTP plumbing ------------------------------------------------------------------------

void Req::init(const char* method, const char* p) {
    r = HttpRequest();
    r.method = method;
    snprintf(path, sizeof path, "%s", p);
    r.path = path;
    for (auto& v : vals) v.clear();
    body.clear();
    header("X-ANet-Wire", Span(kWire));
}

void Req::header(const char* name, Span value) {
    if (r.header_count >= 10) return;
    Buf& v = vals[r.header_count];
    v.clear();
    v.append(value);
    v.push(0);
    r.headers[r.header_count].name = name;
    r.headers[r.header_count].value = v.c_str();
    r.header_count++;
}

static bool ieq(const char* a, const char* b) {
    for (; *a && *b; ++a, ++b) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return false;
    }
    return *a == *b;
}

void Collect::header(const char* name, const char* value) {
    if (ieq(name, "Retry-After")) retry_ = static_cast<uint32_t>(strtoul(value, nullptr, 10));
}

bool Collect::body(const uint8_t* p, size_t n) {
    if (body_.size() + n > cap_) return false;
    body_.append(p, n);
    return body_.ok();
}

bool PullSource::read(uint64_t offset, uint8_t* buf, size_t n) {
    if (offset == 0 && pos_ != 0) {
        p_.rewind();
        pos_ = 0;
    }
    if (offset != pos_) return false;
    size_t got = 0;
    while (got < n) {
        size_t k = p_.read(buf + got, n - got);
        if (k == 0) break;
        got += k;
    }
    pos_ += got;
    return got == n;
}

Status Node::Impl::exchange(Req& q, HttpResponse& resp) {
    if (!t.exchange(q.r, resp)) return mk(Err::Transport, "transport");
    return Status();
}

Status Node::Impl::http_error(const Collect& c) {
    Status s = mk(Err::Http);
    s.http = c.code();
    s.retry_after_s = c.retry_after();
    JsonTop j(2048);
    Span reason;
    if (j.parse(c.data()) && j.get("reason", &reason)) copy_str(s.reason, sizeof s.reason, reason);
    else snprintf(s.reason, sizeof s.reason, "http_%d", c.code());
    return s;
}

Status Node::Impl::collect(Req& q, Collect& c) {
    Status s = exchange(q, c);
    if (!s.ok()) return s;
    if (c.code() < 200 || c.code() > 299) return http_error(c);
    s.http = c.code();
    return s;
}

uint64_t Node::Impl::next_ts() {
    uint64_t t0 = now();
    last_ts = t0 > last_ts ? t0 : last_ts + 1;
    return last_ts;
}

void Node::Impl::signing_key(uint64_t seq, uint8_t sk64[64]) {
    uint8_t seed[32], pk[32];
    if (seq == 0) memcpy(seed, k0, 32);
    else if (seq == 1) memcpy(seed, k1, 32);
    else recovery_seed(rs, aid, seq, seed);
    ed25519_keypair(seed, sk64, pk);
    wipe(seed, sizeof seed);
}

Status Node::Impl::signed_post(const char* action, const char* path, Buf& body, Collect& c, uint64_t seq,
                               const uint8_t sk64[64]) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        Req q;
        q.init("POST", path);
        uint64_t ts = next_ts();
        uint8_t d[32], sig[64];
        relay_body_digest("POST", path, body.span(), d);
        relay_sign(sk64, action, aid, hub, ts, d, sig);
        char dec[24], sigb[90];
        q.header("Content-Type", Span(kJson));
        q.header("X-ANet-AID", Span(aid));
        u64_to_dec(ts, dec);
        q.header("X-ANet-TS", Span(dec));
        u64_to_dec(seq, dec);
        q.header("X-ANet-Seq", Span(dec));
        b64url_encode(sig, 64, sigb);
        q.header("X-ANet-Sig", Span(sigb));
        q.r.body = body.data();
        q.r.body_len = body.size();
        c.reset();
        Status s = exchange(q, c);
        if (!s.ok()) return s;
        if (c.code() >= 200 && c.code() <= 299) {
            s.http = c.code();
            return s;
        }
        Status e = http_error(c);
        if (attempt == 0 && e.http == 401 && strcmp(e.reason, "ts_stale") == 0) {
            JsonTop j(1024);
            uint64_t floor = 0;
            if (j.parse(c.data()) && j.get_u64("floor", &floor) && floor > last_ts) last_ts = floor;
            continue;
        }
        return e;
    }
    return mk(Err::Http, "ts_stale");
}

// ---- persistence --------------------------------------------------------------------------

bool Node::Impl::save_blob(const char* key, Span v) { return st.set(key, v.p, v.n); }

bool Node::Impl::load_blob(const char* key, Buf& out, size_t max) {
    out.clear();
    int n = st.get(key, nullptr, 0);
    if (n == Storage::kStorageUnavailable) alloc_failures().fetch_add(1, std::memory_order_relaxed);
    if (n < 0) return false;
    if (static_cast<size_t>(n) > max || !out.resize(static_cast<size_t>(n))) return false;
    if (n == 0) return true;
    const int got = st.get(key, out.data(), out.size());
    if (got == Storage::kStorageUnavailable) alloc_failures().fetch_add(1, std::memory_order_relaxed);
    return got == n;
}

bool Node::Impl::save_id() {
    Buf b(512);
    CborW w(b);
    size_t n = 13 + (have_k0 ? 1 : 0);
    w.map(n);
    w.kv_uint(1, 1);
    if (have_k0) w.kv_bytes(2, Span(k0, 32));
    w.kv_bytes(3, Span(k1, 32));
    w.kv_bytes(4, Span(rs, 32));
    w.kv_uint(5, registered ? 1 : 0);
    w.kv_bytes(6, Span(mbox, 32));
    w.kv_uint(7, mbox_epoch);
    w.kv_bytes(8, Span(chain, 32));
    w.kv_uint(9, chain_base);
    w.kv_bytes(10, Span(secret, 32));
    w.kv_uint(11, keys_seq);
    w.kv_uint(12, key_seq);
    w.kv_uint(13, last_ts);
    w.kv_text(14, Span(aid));
    bool ok = b.ok() && save_blob(kStId, b.span());
    b.wipe();
    return ok;
}

static bool get32(const CborMap& m, uint64_t k, uint8_t out[32]) {
    Span s;
    if (!m.get_bytes(k, &s) || s.n != 32) return false;
    memcpy(out, s.p, 32);
    return true;
}

bool Node::Impl::load_id() {
    Buf b;
    if (!load_blob(kStId, b, 1024)) return false;
    CborMap m;
    uint64_t v, reg;
    Span a;
    bool ok = m.parse(b.span()) && m.get_uint(1, &v) && v == 1 && get32(m, 3, k1) && get32(m, 4, rs) &&
              m.get_uint(5, &reg) && get32(m, 6, mbox) && m.get_uint(7, &mbox_epoch) && get32(m, 8, chain) &&
              m.get_uint(9, &chain_base) && get32(m, 10, secret) && m.get_uint(11, &keys_seq) &&
              m.get_uint(12, &key_seq) && m.get_uint(13, &last_ts) && m.get_text(14, &a) && valid_aid(a);
    if (ok) {
        have_k0 = get32(m, 2, k0);
        registered = reg == 1;
        copy_str(aid, sizeof aid, a);
    }
    b.wipe();
    return ok;
}

bool Node::Impl::load_peer(const char* a, PeerRec* p, bool with_keys) {
    char k[16];
    peer_key(a, k);
    Buf b;
    if (!load_blob(k, b, 8192)) return false;
    CborMap m;
    Span s;
    if (!m.parse(b.span()) || !m.get_text(1, &s) || !s.eq(a)) return false;
    copy_str(p->aid, sizeof p->aid, s);
    p->home[0] = 0;
    if (m.get_text(2, &s)) copy_str(p->home, sizeof p->home, s);
    p->keys.clear();
    p->keys_loaded = with_keys;
    if (with_keys && m.get_bytes(3, &s)) p->keys.append(s);
    m.get_uint(4, &p->keys_seq);
    m.get_uint(5, &p->kel_seq);
    p->kel_head[0] = 0;
    if (m.get_text(6, &s)) copy_str(p->kel_head, sizeof p->kel_head, s);
    p->grant_cap.clear();
    p->grant_exp = 0;
    if (m.get_bytes(7, &s)) {
        p->grant_cap.append(s);
        get32(m, 8, p->grant_seed);
        m.get_uint(9, &p->grant_exp);
        if (m.get_text(10, &s)) copy_str(p->grant_home, sizeof p->grant_home, s);
    }
    return p->keys.ok() && p->grant_cap.ok();
}

bool Node::Impl::save_peer(const PeerRec& p, Span keys_in) {
    // The key set: the one given, else the record's (loaded, or kept from
    // storage when it was not loaded).
    Buf old;
    Span keys_out = keys_in.n ? keys_in : p.keys.span();
    char k[16];
    peer_key(p.aid, k);
    if (!keys_in.n && !p.keys_loaded) {
        CborMap m;
        Span s;
        if (load_blob(k, old, 8192) && m.parse(old.span()) && m.get_bytes(3, &s)) keys_out = s;
    }
    Buf b(keys_out.n + 600);
    CborW w(b);
    bool g = p.grant_cap.size() > 0;
    w.map(6 + (g ? 4 : 0));
    w.kv_text(1, Span(p.aid));
    w.kv_text(2, Span(p.home));
    w.kv_bytes(3, keys_out);
    w.kv_uint(4, p.keys_seq);
    w.kv_uint(5, p.kel_seq);
    w.kv_text(6, Span(p.kel_head));
    if (g) {
        w.kv_bytes(7, p.grant_cap.span());
        w.kv_bytes(8, Span(p.grant_seed, 32));
        w.kv_uint(9, p.grant_exp);
        w.kv_text(10, Span(p.grant_home));
    }
    return b.ok() && save_blob(k, b.span());
}

bool Node::Impl::load_task(const char* ix, TaskRec* t) {
    char k[16];
    task_key(ix, k);
    Buf b;
    if (!load_blob(k, b, 4096)) return false;
    CborMap m;
    Span s;
    uint64_t v;
    if (!m.parse(b.span()) || !m.get_text(1, &s) || !s.eq(ix)) return false;
    copy_str(t->ix, sizeof t->ix, s);
    if (!m.get_text(2, &s)) return false;
    copy_str(t->peer, sizeof t->peer, s);
    m.get_uint(3, &v);
    t->role = static_cast<uint8_t>(v);
    t->cap[0] = t->request_cid[0] = t->nonce[0] = t->grant_home[0] = 0;
    if (m.get_text(4, &s)) copy_str(t->cap, sizeof t->cap, s);
    if (m.get_text(5, &s)) copy_str(t->request_cid, sizeof t->request_cid, s);
    m.get_uint(6, &t->created);
    v = 0;
    m.get_uint(7, &v);
    t->state = static_cast<uint8_t>(v);
    t->grant_cap.clear();
    t->grant_exp = 0;
    if (m.get_bytes(8, &s)) {
        t->grant_cap.append(s);
        get32(m, 9, t->grant_seed);
        m.get_uint(10, &t->grant_exp);
        if (m.get_text(11, &s)) copy_str(t->grant_home, sizeof t->grant_home, s);
    }
    if (m.get_text(12, &s)) copy_str(t->nonce, sizeof t->nonce, s);
    get32(m, 13, t->requester_commit);
    get32(m, 14, t->review_key);
    t->have_sent = false;
    t->sent_via[0] = 0;
    Span rid;
    if (m.get_bytes(15, &rid) && rid.n == 16 && get32(m, 16, t->sent_ack)) {
        memcpy(t->sent_rid, rid.p, 16);
        t->have_sent = true;
        if (m.get_text(17, &s)) copy_str(t->sent_via, sizeof t->sent_via, s);
    }
    return true;
}

bool Node::Impl::save_task(const TaskRec& t) {
    Buf b(1024);
    CborW w(b);
    bool g = t.grant_cap.size() > 0;
    bool prov = t.role == 1;
    bool sent = t.have_sent;
    bool via = sent && t.sent_via[0];
    w.map(7 + (g ? 4 : 0) + (prov ? 3 : 0) + (sent ? 2 : 0) + (via ? 1 : 0));
    w.kv_text(1, Span(t.ix));
    w.kv_text(2, Span(t.peer));
    w.kv_uint(3, t.role);
    w.kv_text(4, Span(t.cap));
    w.kv_text(5, Span(t.request_cid));
    w.kv_uint(6, t.created);
    w.kv_uint(7, t.state);
    if (g) {
        w.kv_bytes(8, t.grant_cap.span());
        w.kv_bytes(9, Span(t.grant_seed, 32));
        w.kv_uint(10, t.grant_exp);
        w.kv_text(11, Span(t.grant_home));
    }
    if (prov) {
        w.kv_text(12, Span(t.nonce));
        w.kv_bytes(13, Span(t.requester_commit, 32));
        w.kv_bytes(14, Span(t.review_key, 32));
    }
    if (sent) {
        w.kv_bytes(15, Span(t.sent_rid, 16));
        w.kv_bytes(16, Span(t.sent_ack, 32));
        if (via) w.kv_text(17, Span(t.sent_via));
    }
    char k[16];
    task_key(t.ix, k);
    return b.ok() && save_blob(k, b.span());
}

bool Node::Impl::save_allow() {
    Buf b(2048);
    CborW w(b);
    w.array(static_cast<size_t>(n_allow));
    for (int i = 0; i < n_allow; ++i) w.text(allow[i]);
    return b.ok() && save_blob(kStAllow, b.span());
}

namespace {
void seen_digest(Span from, Span mid, uint8_t d[32]) {
    Sha256 h;
    h.update(from.p, from.n);
    h.update_byte(0);
    h.update(mid.p, mid.n);
    h.final(d);
}
}  // namespace

bool Node::Impl::seen_check_add(Span from, Span mid) {
    uint8_t d[32];
    seen_digest(from, mid, d);
    for (int i = 0; i < kSeenSlots; ++i)
        if (memcmp(seen[i], d, 8) == 0) return true;
    memcpy(seen[seen_pos], d, 8);
    seen_pos = (seen_pos + 1) % kSeenSlots;
    Buf b(8 * kSeenSlots + 1);
    b.push(static_cast<uint8_t>(seen_pos));
    b.append(&seen[0][0], sizeof seen);
    save_blob(kStSeen, b.span());
    return false;
}

// A message that was not handled after all (left for a later poll) is
// handled when it comes again, not answered as a duplicate.
void Node::Impl::seen_forget(Span from, Span mid) {
    uint8_t d[32];
    seen_digest(from, mid, d);
    bool found = false;
    for (int i = 0; i < kSeenSlots; ++i) {
        if (memcmp(seen[i], d, 8) == 0) {
            memset(seen[i], 0, 8);
            found = true;
        }
    }
    if (!found) return;
    Buf b(8 * kSeenSlots + 1);
    b.push(static_cast<uint8_t>(seen_pos));
    b.append(&seen[0][0], sizeof seen);
    save_blob(kStSeen, b.span());
}

Node::Impl::~Impl() {
    wipe(k0, 32);
    wipe(k1, 32);
    wipe(rs, 32);
    wipe(mbox, 32);
    wipe(chain, 32);
    wipe(secret, 32);
    wipe(k_sess, 32);
}

// ---- Node: construction and state -----------------------------------------------------

Node::Node(Transport& t, Storage& s, Clock& c, Random& r, Handler& h, SinkProvider* sinks, const NodeOptions& o) {
    void* mem = malloc(sizeof(Impl));
    d_ = mem ? new (mem) Impl(t, s, c, r, h, sinks, o) : nullptr;
}

Node::~Node() {
    if (d_) {
        d_->~Impl();
        free(d_);
    }
}

size_t Node::impl_size() { return sizeof(Impl); }

Status Node::begin() {
    if (!d_) return mk(Err::NoMemory);
    Impl& d = *d_;
    d.have_id = d.load_id();
    if (!d.have_id) return mk(Err::NoIdentity);
    {
        KelInfo* k = new (std::nothrow) KelInfo;
        bool ok = k && d.load_blob(kStKel, d.kel, 16384) && kel_replay(d.kel.span(), k) && strcmp(k->aid, d.aid) == 0;
        if (ok) kel_tip(*k, &d.self);
        delete k;
        if (!ok) return mk(Err::Storage, "kel");
    }
    // Hub record: {1 aid, 2 kel, 3 dir_max_bits}.
    Buf b;
    if (d.load_blob(kStHub, b, 16384)) {
        CborMap m;
        Span a, k;
        uint64_t bits = 0;
        if (m.parse(b.span()) && m.get_text(1, &a) && m.get_bytes(2, &k) && m.get_uint(3, &bits)) {
            copy_str(d.hub, sizeof d.hub, a);
            d.hub_kel.clear();
            d.hub_kel.append(k);
            d.dir_max_bits = static_cast<uint32_t>(bits);
            d.have_hub = kel_replay(d.hub_kel.span(), &d.hub_info) && strcmp(d.hub_info.aid, d.hub) == 0;
        }
    }
    d.load_blob(kStKeys, d.keys, 4096);
    if (d.load_blob(kStNotice, d.notice, 2048)) {
        NoticeBody nb;
        if (notice_decode(d.notice.span(), &nb)) d.notice_at = nb.observed_at;
    }
    if (d.load_blob(kStKids, b, 2048)) {
        CborR r(b.span());
        size_t n;
        d.n_kids = 0;
        if (r.array(&n)) {
            for (size_t i = 0; i < n && d.n_kids < kKidSlots; ++i) {
                size_t two;
                uint64_t e;
                Span kid;
                if (!r.array(&two) || two != 2 || !r.uint(&e) || !r.bytes(&kid) || kid.n != 16) break;
                d.kids[d.n_kids].epoch = e;
                memcpy(d.kids[d.n_kids].kid, kid.p, 16);
                d.n_kids++;
            }
        }
    }
    if (d.load_blob(kStAllow, b, 4096)) {
        CborR r(b.span());
        size_t n;
        d.n_allow = 0;
        if (r.array(&n)) {
            for (size_t i = 0; i < n && d.n_allow < kMaxAllow; ++i) {
                Span a;
                if (!r.text(&a) || !valid_aid(a)) break;
                copy_str(d.allow[d.n_allow++], kCidTextLen + 1, a);
            }
        }
    }
    if (d.load_blob(kStSeen, b, 8 * kSeenSlots + 1) && b.size() == 8 * kSeenSlots + 1) {
        d.seen_pos = b.data()[0] % kSeenSlots;
        memcpy(&d.seen[0][0], b.data() + 1, sizeof d.seen);
    }
    return Status();
}

bool Node::has_identity() const { return d_ && d_->have_id; }
bool Node::registered() const { return d_ && d_->registered; }
const char* Node::aid() const { return d_ && d_->have_id ? d_->aid : ""; }
const char* Node::hub_aid() const { return d_ && d_->have_hub ? d_->hub : ""; }

uint64_t Node::notice_age_ms() const {
    if (!d_ || d_->notice.size() == 0) return UINT64_MAX;
    uint64_t n = d_->now();
    return n > d_->notice_at ? n - d_->notice_at : 0;
}

bool Node::allowed(const char* a) const {
    if (!d_) return false;
    for (int i = 0; i < d_->n_allow; ++i)
        if (strcmp(d_->allow[i], a) == 0) return true;
    return false;
}

bool Node::allow(const char* a) {
    if (!d_ || !valid_aid(a, strlen(a))) return false;
    if (allowed(a)) return true;
    if (d_->n_allow == kMaxAllow) return false;
    snprintf(d_->allow[d_->n_allow++], kCidTextLen + 1, "%s", a);
    return d_->save_allow();
}

bool Node::disallow(const char* a) {
    if (!d_) return false;
    for (int i = 0; i < d_->n_allow; ++i) {
        if (strcmp(d_->allow[i], a) == 0) {
            memmove(d_->allow[i], d_->allow[i + 1], (d_->n_allow - i - 1) * sizeof d_->allow[0]);
            d_->n_allow--;
            return d_->save_allow();
        }
    }
    return true;
}

// ---- identity --------------------------------------------------------------------------

Status Node::create_identity() {
    if (!d_) return mk(Err::NoMemory);
    Impl& d = *d_;
    if (d.have_id || d.st.get(kStId, nullptr, 0) >= 0) return mk(Err::Invalid, "identity_exists");
    d.rnd.fill(d.k0, 32);
    d.rnd.fill(d.k1, 32);
    d.rnd.fill(d.rs, 32);
    d.rnd.fill(d.mbox, 32);
    d.rnd.fill(d.chain, 32);
    d.rnd.fill(d.secret, 32);
    uint64_t now = d.now();
    if (now < 1700000000000ull) return mk(Err::Invalid, "clock_not_set");
    uint8_t sk[64], pk0[32], pk1[32];
    ed25519_keypair(d.k0, sk, pk0);
    ed25519_public(d.k1, pk1);
    EventSpec e;
    memset(&e, 0, sizeof e);
    e.type = 'i';
    e.seq = 0;
    memcpy(e.key, pk0, 32);
    sha256(pk1, 32, e.next);
    e.ts = now;
    e.toad = kToadAgent;
    Buf ev;
    if (!encode_event(e, ev)) return mk(Err::NoMemory);
    char id[kCidTextLen + 1];
    cid_of(kCodecDagCbor, ev.data(), ev.size(), id);
    uint8_t sig[64];
    ed25519_sign(sk, ev.data(), ev.size(), sig);
    wipe(sk, sizeof sk);
    Buf events;
    kel_append_signed(events, ev.span(), sig, id);
    d.kel.clear();
    {
        KelInfo* k = new (std::nothrow) KelInfo;
        bool ok = k && kel_wrap(events.span(), 1, d.kel) && kel_replay(d.kel.span(), k);
        if (ok) kel_tip(*k, &d.self);
        delete k;
        if (!ok) return mk(Err::Protocol, "icp");
    }
    snprintf(d.aid, sizeof d.aid, "%s", id);
    d.have_k0 = true;
    d.registered = false;
    d.mbox_epoch = 1;
    d.chain_base = now / kEpochMs;
    d.keys_seq = 0;
    d.key_seq = 0;
    d.last_ts = 0;
    if (!d.save_blob(kStKel, d.kel.span()) || !d.save_id()) return mk(Err::Storage);
    d.have_id = true;
    return Status();
}

// ---- hub ---------------------------------------------------------------------------------

Status Node::sync_hub() {
    if (!d_) return mk(Err::NoMemory);
    Impl& d = *d_;
    Req q;
    q.init("GET", "/hub/identity");
    Collect c(32768);
    Status s = d.collect(q, c);
    if (!s.ok()) return s;
    JsonTop j(32768);
    Span a, k;
    uint64_t bits = 0, wire = 0;
    if (!j.parse(c.data()) || !j.get("aid", &a) || !j.get("kel", &k) || !j.get_u64("dir_max_bits", &bits) ||
        !j.get_u64("wire", &wire) || wire != 3 || !valid_aid(a))
        return mk(Err::Protocol, "hub_identity");
    Buf kel;
    if (!b64url_decode_buf(k, kel)) return mk(Err::Protocol, "hub_kel");
    KelInfo info;
    if (!kel_replay(kel.span(), &info) || !Span(info.aid).eq(a) || info.toad != kToadHub)
        return mk(Err::Protocol, "hub_kel");
    // A hub already known must not go back in its history.
    if (d.have_hub && strcmp(d.hub, info.aid) == 0 && info.n < d.hub_info.n) return mk(Err::Protocol, "hub_kel_rollback");
    copy_str(d.hub, sizeof d.hub, a);
    d.hub_kel.clear();
    d.hub_kel.append(kel.span());
    d.hub_info = info;
    d.dir_max_bits = static_cast<uint32_t>(bits);
    d.have_hub = true;
    Buf rec(kel.size() + 128);
    CborW w(rec);
    w.map(3);
    w.kv_text(1, Span(d.hub));
    w.kv_bytes(2, kel.span());
    w.kv_uint(3, bits);
    if (!rec.ok() || !d.save_blob(kStHub, rec.span())) return mk(Err::Storage);
    return Status();
}

bool Node::Impl::take_notice(Span b64) {
    Buf n;
    if (!b64url_decode_buf(b64, n)) return false;
    NoticeBody nb;
    if (!notice_verify(n.span(), self, hub_info, now(), &nb)) return false;
    notice.clear();
    notice.append(n.span());
    notice_at = nb.observed_at;
    return save_blob(kStNotice, notice.span());
}

// ---- registration ------------------------------------------------------------------------

Status Node::register_check(bool* open) {
    if (!d_ || !d_->have_id) return mk(Err::NoIdentity);
    Impl& d = *d_;
    if (!d.have_hub) return mk(Err::NoHub);
    *open = false;
    if (d.registered) {
        *open = true;
        return Status();
    }
    if (!d.have_k0) return mk(Err::Invalid, "no_inception_key");
    // The icp alone, signed by its own key (the tip of the submitted KEL).
    Buf body(1024);
    JsonW j(body);
    j.obj();
    j.key("aid");
    j.str(d.aid);
    j.key("kel");
    j.b64(d.kel.span());
    j.key("check_only");
    j.boolean(true);
    j.end_obj();
    uint8_t sk[64];
    d.signing_key(0, sk);
    Collect c;
    Status s = d.signed_post("register", "/register", body, c, 0, sk);
    wipe(sk, sizeof sk);
    if (!s.ok()) return s;
    JsonTop t(1024);
    Span st;
    if (!t.parse(c.data()) || !t.get("status", &st)) return mk(Err::Protocol, "check_only");
    *open = st.eq("admitted") || st.eq("open");
    return s;
}

// Builds icp + witness rot (seq 1, revealing k1, committing to key(aid, 2)).
static bool witness_kel(Node::Impl& d, uint64_t ts, Buf& kel_out) {
    uint8_t pk1[32], sk1[64], next[32];
    ed25519_keypair(d.k1, sk1, pk1);
    recovery_next_digest(d.rs, d.aid, 2, next);
    EventSpec e;
    memset(&e, 0, sizeof e);
    e.type = 'r';
    e.aid = d.aid;
    e.seq = 1;
    e.prev = d.self.head;
    memcpy(e.key, pk1, 32);
    memcpy(e.next, next, 32);
    e.ts = ts > d.self.last_ts ? ts : d.self.last_ts + 1;
    e.witness = d.hub;
    e.toad = kToadAgent;
    Buf ev;
    if (!encode_event(e, ev)) return false;
    char id[kCidTextLen + 1];
    cid_of(kCodecDagCbor, ev.data(), ev.size(), id);
    uint8_t sig[64];
    ed25519_sign(sk1, ev.data(), ev.size(), sig);
    wipe(sk1, sizeof sk1);
    // The stored KEL is the icp alone: [icp] -> [icp, rot].
    CborR r(d.kel.span());
    size_t n;
    if (!r.array(&n) || n != 1) return false;
    Buf events;
    events.append(d.kel.data() + r.pos(), d.kel.size() - r.pos());
    kel_append_signed(events, ev.span(), sig, id);
    kel_out.clear();
    return kel_wrap(events.span(), 2, kel_out);
}

static Status register_once(Node::Impl& d, Span kel2, Span signed_keys, const uint8_t* seed, const uint8_t* nonce,
                            size_t nonce_len, Collect& c) {
    Buf body(4096);
    JsonW j(body);
    j.obj();
    j.key("aid");
    j.str(d.aid);
    j.key("name");
    j.str(d.opt.name);
    j.key("kel");
    j.b64(kel2);
    j.key("enc_keys");
    j.b64(signed_keys);
    j.key("prev_seq");
    j.num(0);
    if (seed) {
        j.key("pow");
        j.obj();
        j.key("seed");
        j.b64(Span(seed, 32));
        j.key("nonce");
        j.b64(Span(nonce, nonce_len));
        j.end_obj();
    }
    j.end_obj();
    if (!body.ok()) return mk(Err::NoMemory);
    uint8_t sk[64];
    d.signing_key(1, sk);
    Status s = d.signed_post("register", "/register", body, c, 1, sk);
    wipe(sk, sizeof sk);
    return s;
}

Status Node::register_node(PowProgress* progress) {
    if (!d_ || !d_->have_id) return mk(Err::NoIdentity);
    Impl& d = *d_;
    if (!d.have_hub) return mk(Err::NoHub);
    if (d.registered) return Status();
    if (!d.have_k0) return mk(Err::Invalid, "no_inception_key");
    uint8_t seed[32], nonce[8];
    bool have_pow = false;
    for (int round = 0; round < 3; ++round) {
        Buf kel2;
        uint64_t now = d.now();
        if (!witness_kel(d, now, kel2)) return mk(Err::Protocol, "rot");
        KelTip k2;
        {
            KelInfo* k = new (std::nothrow) KelInfo;
            bool ok = k && kel_replay(kel2.span(), k);
            if (ok) kel_tip(*k, &k2);
            delete k;
            if (!ok) return mk(Err::Protocol, "rot");
        }
        // The first key set, signed under key state 1.
        KelTip saved = d.self;
        d.self = k2;
        d.key_seq = 1;
        Buf signed_keys;
        uint64_t seq = now > d.keys_seq ? now : d.keys_seq + 1;
        bool built = d.build_keyset(now, signed_keys, seq);
        if (!built) {
            d.self = saved;
            d.key_seq = 0;
            return mk(Err::Protocol, "keyset");
        }
        Collect c;
        Status s = register_once(d, kel2.span(), signed_keys.span(), have_pow ? seed : nullptr, nonce, 8, c);
        if (s.ok()) {
            JsonTop t(8192);
            Span st, notice, ks;
            if (!t.parse(c.data()) || !t.get("status", &st) || !st.eq("registered")) {
                d.self = saved;
                d.key_seq = 0;
                return mk(Err::Protocol, "register_answer");
            }
            d.kel.clear();
            d.kel.append(kel2.span());
            d.registered = true;
            d.have_k0 = false;
            wipe(d.k0, 32);
            d.keys.clear();
            d.keys.append(signed_keys.span());
            d.keys_seq = seq;
            if (!d.save_blob(kStKel, d.kel.span()) || !d.save_blob(kStKeys, d.keys.span()) || !d.save_id())
                return mk(Err::Storage);
            if (t.get("key_state_notice", &notice)) d.take_notice(notice);
            if (t.get("keys_status", &ks) && !ks.eq("ok") && !ks.eq("unchanged")) {
                Status w;
                snprintf(w.reason, sizeof w.reason, "keys_%.*s", static_cast<int>(ks.n < 30 ? ks.n : 30),
                         reinterpret_cast<const char*>(ks.p));
                return w;
            }
            return s;
        }
        d.self = saved;
        d.key_seq = 0;
        if (s.err != Err::Http || strcmp(s.reason, "pow_required") != 0 || have_pow) return s;
        // Solve the challenge for this AID.
        JsonTop t(2048);
        Span sd;
        uint64_t bits = 0;
        size_t sl = 0;
        if (!t.parse(c.data()) || !t.get("challenge.seed", &sd) || !t.get_u64("challenge.bits", &bits) || bits < 1 ||
            bits > 32 || !b64url_decode(reinterpret_cast<const char*>(sd.p), sd.n, seed, &sl) || sl != 32)
            return mk(Err::Protocol, "pow_challenge");
        PowSearch ps;
        uint8_t start[8];
        d.rnd.fill(start, 8);
        uint64_t ctr = get_be32(start) & 0x7fffffffu;  // a random start below 2^31
        ctr <<= 16;
        if (!ps.init(d.hub, d.aid, seed, static_cast<int>(bits), ctr)) return mk(Err::NoMemory);
        uint64_t expected = pow_expected_attempts(static_cast<int>(bits));
        while (!ps.run(1 << 14)) {
            if (progress && !progress->step(ps.counter() - ctr, expected)) return mk(Err::Aborted, "pow");
        }
        if (progress) progress->step(ps.counter() - ctr + 1, expected);
        ps.nonce(nonce);
        have_pow = true;
    }
    return mk(Err::Protocol, "register");
}

// ---- encryption keys -------------------------------------------------------------------

// Epoch secrets form a hash chain from chain_base: ch(b) = chain,
// ch(e + 1) = HMAC(ch(e), "anetlite-chain/v1"); the epoch's X25519 secret is
// HMAC(ch(e), "anetlite-epoch-key/v1"). Advancing the base deletes every
// earlier secret.
void Node::Impl::epoch_secret(uint64_t epoch, uint8_t sk[32]) {
    uint8_t ch[32];
    memcpy(ch, chain, 32);
    for (uint64_t e = chain_base; e < epoch; ++e) hmac_sha256(ch, 32, "anetlite-chain/v1", 17, ch);
    hmac_sha256(ch, 32, "anetlite-epoch-key/v1", 21, sk);
    wipe(ch, sizeof ch);
}

bool Node::Impl::build_keyset(uint64_t now, Buf& out, uint64_t seq) {
    uint64_t e = now / kEpochMs;
    // Forward secrecy: move the chain base to e - kKeepEpochs.
    if (e > chain_base + kKeepEpochs) {
        uint64_t nb = e - kKeepEpochs;
        uint8_t ch[32];
        memcpy(ch, chain, 32);
        for (uint64_t x = chain_base; x < nb; ++x) hmac_sha256(ch, 32, "anetlite-chain/v1", 17, ch);
        memcpy(chain, ch, 32);
        wipe(ch, sizeof ch);
        chain_base = nb;
    }
    // Keys: the previous epoch while it drains (1 h delivery deadline and a
    // 15 min margin), the current one and kAheadEpochs ahead.
    uint64_t first = e;
    if (e > chain_base && now < e * kEpochMs + kDeliveryDeadlineMs + 15 * 60 * 1000) first = e - 1;
    EncKeyView ks[kAheadEpochs + 2];
    int n = 0;
    for (uint64_t x = first; x <= e + kAheadEpochs; ++x) {
        uint8_t sk[32];
        epoch_secret(x, sk);
        x25519_public(sk, ks[n].pub);
        wipe(sk, sizeof sk);
        enc_kid(ks[n].pub, ks[n].kid);
        ks[n].suite = kSuiteX25519;
        ks[n].not_before = x * kEpochMs;
        ks[n].not_after = (x + 1) * kEpochMs;
        ++n;
    }
    // The kid table: every epoch from the chain base on, so mail sealed to a
    // key no longer published still opens until its secret is deleted.
    Kid table[kKidSlots];
    int nt = 0;
    for (int i = 0; i < n_kids && nt < kKidSlots; ++i)
        if (kids[i].epoch >= chain_base && kids[i].epoch < first) table[nt++] = kids[i];
    for (int i = 0; i < n && nt < kKidSlots; ++i) {
        table[nt].epoch = ks[i].not_before / kEpochMs;
        memcpy(table[nt].kid, ks[i].kid, 16);
        ++nt;
    }
    memcpy(kids, table, sizeof(Kid) * nt);
    n_kids = nt;
    Buf kb(nt * 24 + 8);
    CborW kw(kb);
    kw.array(static_cast<size_t>(nt));
    for (int i = 0; i < nt; ++i) {
        kw.array(2);
        kw.uint(kids[i].epoch);
        kw.bytes(kids[i].kid, 16);
    }
    if (!kb.ok() || !save_blob(kStKids, kb.span())) return false;
    uint8_t mpk[32];
    ed25519_public(mbox, mpk);
    KeySetSpec sp;
    sp.aid = aid;
    sp.seq = seq;
    sp.issued_at = now;
    sp.mbox_epoch = mbox_epoch;
    memcpy(sp.mbox_pub, mpk, 32);
    sp.n = n;
    sp.keys = ks;
    Buf set(2048);
    if (!keyset_encode(sp, set)) return false;
    uint8_t sk[64];
    signing_key(key_seq, sk);
    out.clear();
    bool ok = keyset_sign(set.span(), key_seq, sk, out);
    wipe(sk, sizeof sk);
    return ok && save_id();
}

bool Node::Impl::epoch_key(const uint8_t kid[16], uint8_t sk[32]) {
    for (int i = 0; i < n_kids; ++i) {
        if (memcmp(kids[i].kid, kid, 16) == 0 && kids[i].epoch >= chain_base) {
            epoch_secret(kids[i].epoch, sk);
            return true;
        }
    }
    return false;
}

bool Node::Impl::ix_key(const uint8_t*, uint8_t*, char*, size_t, char*, size_t) {
    return false;  // this node announces no interaction keys (inner key 15)
}

Status Node::Impl::publish_keys(bool force) {
    uint64_t now_ms = now();
    uint64_t e = now_ms / kEpochMs;
    if (!force && keys.size()) {
        KeySetInfo info;
        // Republish when fewer than kRepublishBelow future epochs remain, or
        // when the previous epoch's key should be dropped from the set.
        CborMap m;
        Span inner;
        if (m.parse(keys.span()) && m.get_bytes(1, &inner) && keyset_decode(inner, &info)) {
            EncKeyView last, first;
            if (keyset_key(inner, info.n_keys - 1, &last) && keyset_key(inner, 0, &first)) {
                uint64_t last_epoch = last.not_before / kEpochMs;
                bool stale_first = first.not_before / kEpochMs + 1 < e ||
                                   (first.not_before / kEpochMs + 1 == e &&
                                    now_ms > e * kEpochMs + kDeliveryDeadlineMs + 15 * 60 * 1000);
                if (last_epoch >= e + kRepublishBelow && !stale_first && info.mbox_epoch == mbox_epoch) return Status();
            }
        }
    }
    uint64_t prev = keys_seq;
    uint64_t seq = now_ms > keys_seq ? now_ms : keys_seq + 1;
    Buf signed_set;
    if (!build_keyset(now_ms, signed_set, seq)) return mk(Err::Protocol, "keyset");
    Buf body(signed_set.size() * 2 + 64);
    JsonW j(body);
    j.obj();
    j.key("keys");
    j.b64(signed_set.span());
    j.key("prev_seq");
    j.num(prev);
    j.end_obj();
    char path[96];
    snprintf(path, sizeof path, "/agents/%s/keys", aid);
    uint8_t sk[64];
    signing_key(key_seq, sk);
    Collect c;
    Status s = signed_post("keys", path, body, c, key_seq, sk);
    wipe(sk, sizeof sk);
    if (!s.ok()) return s;
    keys.clear();
    keys.append(signed_set.span());
    keys_seq = seq;
    if (!save_blob(kStKeys, keys.span()) || !save_id()) return mk(Err::Storage);
    return s;
}

Status Node::maintain_keys(bool force) {
    if (!d_ || !d_->have_id) return mk(Err::NoIdentity);
    if (!d_->registered) return mk(Err::NotRegistered);
    return d_->publish_keys(force);
}

uint64_t pow_expected_attempts(int bits) { return bits >= 63 ? UINT64_MAX : (uint64_t(1) << bits); }

double pow_measure_rate(uint64_t attempts, uint64_t (*now_us)()) {
    uint8_t seed[32] = {1};
    PowSearch p;
    p.init("bafyreie3sxjyevt22xosqm4tfdax7wre76ssmj2dqg37543kagfisbh5ce",
           "bafyreihfpnzk5cf3myl5nplcdur4tcgs3d72g763rcrq4j7tftpwq2wbce", seed, 64, 0);
    uint64_t t0 = now_us();
    p.run(attempts);
    uint64_t t1 = now_us();
    return t1 > t0 ? attempts * 1e6 / static_cast<double>(t1 - t0) : 0;
}

}  // namespace anetlite
