// anetlite::Node: directory lookups, first-contact sessions and sending.
#include <cstdio>
#include <new>

#include "node_impl.h"

namespace anetlite {

static const char kJson[] = "application/json";
static const char kEnvType[] = "application/vnd.anet.envelope+cbor";

static Status mk(Err e, const char* reason = "") {
    Status s;
    s.err = e;
    snprintf(s.reason, sizeof s.reason, "%s", reason);
    return s;
}

static void copy_str(char* dst, size_t cap, Span s) {
    size_t n = s.n < cap - 1 ? s.n : cap - 1;
    if (n) memcpy(dst, s.p, n);
    dst[n] = 0;
}

static void hex_id(Random& r, const char* prefix, char* out, size_t cap) {
    uint8_t b[16];
    r.fill(b, 16);
    char hx[33];
    hex_encode(b, 16, hx);
    snprintf(out, cap, "%s%s", prefix, hx);
}

// ---- directory --------------------------------------------------------------------------

namespace {

// Reads a /directory:bucket answer and keeps the one box whose h matches.
class BucketReader : public HttpResponse, public JsonHandler {
public:
    BucketReader(const char* want_h, size_t cap) : tok_(*this), want_(want_h), cap_(cap) {}
    void status(int code) override { code_ = code; }
    bool body(const uint8_t* p, size_t n) override {
        if (code_ != 200) {
            if (err_.size() + n > 4096) return false;
            err_.append(p, n);
            return true;
        }
        return tok_.feed(p, n);
    }
    bool value(const JsonFrame* path, int depth, char kind, Span text) override {
        if (depth == 1 && path[0].object) {
            if (strcmp(path[0].key, "next") == 0 && kind == 's') copy_str(next_, sizeof next_, text);
            if (strcmp(path[0].key, "partial") == 0) partial_ = kind == 't';
            return true;
        }
        if (depth == 3 && strcmp(path[0].key, "entries") == 0 && path[2].object) {
            if (strcmp(path[2].key, "h") == 0) match_ = text.eq(want_);
            if (strcmp(path[2].key, "box") == 0 && match_ && !found_) return box_piece(text) && box_end();
        }
        return true;
    }
    bool stream_string(const JsonFrame* path, int depth) override {
        return depth == 3 && strcmp(path[0].key, "entries") == 0 && strcmp(path[2].key, "box") == 0;
    }
    bool string_chunk(const JsonFrame* path, int depth, Span piece) override {
        (void)path;
        (void)depth;
        return (match_ && !found_) ? box_piece(piece) : true;
    }
    bool string_end(const JsonFrame* path, int depth) override {
        (void)path;
        (void)depth;
        return (match_ && !found_) ? box_end() : true;
    }
    bool done() const { return tok_.finish(); }
    int code() const { return code_; }
    bool found() const { return found_; }
    Buf& box() { return box_; }
    const char* next() const { return next_; }
    bool partial() const { return partial_; }
    Span err() const { return err_.span(); }

private:
    bool box_piece(Span s) {
        if (box_.size() + s.n > cap_) return false;
        size_t at = box_.size();
        if (!box_.resize(at + s.n)) return false;
        size_t got = 0;
        if (!b64_.feed(reinterpret_cast<const char*>(s.p), s.n, box_.data() + at, &got)) return false;
        box_.resize(at + got);
        return true;
    }
    bool box_end() {
        uint8_t tail[4];
        size_t got = 0;
        if (!b64_.finish(tail, &got)) return false;
        box_.append(tail, got);
        found_ = true;
        return true;
    }
    JsonTok tok_;
    const char* want_;
    size_t cap_;
    int code_ = 0;
    bool match_ = false, found_ = false, partial_ = false;
    B64Stream b64_;
    Buf box_, err_;
    char next_[128] = {0};
};

}  // namespace

Status Node::Impl::resolve(const char* peer, PeerRec* out) {
    if (!have_hub) return mk(Err::NoHub);
    if (!valid_aid(peer, strlen(peer))) return mk(Err::Invalid, "aid");
    uint8_t h[32];
    dir_hash(peer, h);
    char hb[48];
    b64url_encode(h, 32, hb);
    uint32_t bits = dir_max_bits < 10 ? dir_max_bits : 10;
    Buf box;
    char cursor[128] = {0};
    bool found = false;
    for (int page = 0; page < 16 && !found; ++page) {
        size_t n = (bits + 7) / 8;
        uint8_t prefix[2] = {0, 0};
        memcpy(prefix, h, n);
        if (bits % 8) prefix[n - 1] &= static_cast<uint8_t>(0xff << (8 - bits % 8));
        Req q;
        q.init("POST", "/directory:bucket");
        q.header("Content-Type", Span(kJson));
        JsonW j(q.body);
        j.obj();
        j.key("prefix");
        j.b64(Span(prefix, n));
        j.key("bits");
        j.num(bits);
        if (cursor[0]) {
            j.key("cursor");
            j.str(cursor);
        }
        j.end_obj();
        q.r.body = q.body.data();
        q.r.body_len = q.body.size();
        BucketReader br(hb, 16384);
        Status s = exchange(q, br);
        if (!s.ok()) return s;
        if (br.code() != 200) {
            JsonTop t(2048);
            uint64_t mb = 0;
            Span reason;
            if (t.parse(br.err()) && t.get("reason", &reason) && reason.eq("bucket_too_narrow") &&
                t.get_u64("max_bits", &mb) && mb < bits && page == 0) {
                bits = static_cast<uint32_t>(mb);
                continue;
            }
            Status e = mk(Err::Http);
            e.http = br.code();
            if (t.get("reason", &reason)) copy_str(e.reason, sizeof e.reason, reason);
            return e;
        }
        if (br.found()) {
            box.append(br.box().span());
            found = true;
            break;
        }
        if (!br.done()) return mk(Err::Protocol, "bucket");
        if (!br.next()[0]) {
            if (br.partial()) return mk(Err::PeerUnknown, "partial");
            return mk(Err::PeerUnknown, "not_in_directory");
        }
        copy_str(cursor, sizeof cursor, Span(br.next()));
    }
    if (!found) return mk(Err::PeerUnknown, "not_in_directory");
    if (box.size() < 12 + 16) return mk(Err::Protocol, "box");
    uint8_t key[32];
    dir_box_key(peer, key);
    Buf pt;
    if (!pt.resize(box.size() - 28)) return mk(Err::NoMemory);
    bool ok = chachapoly_open(key, box.data(), h, 32, box.data() + 12, box.size() - 12, pt.data());
    wipe(key, sizeof key);
    if (!ok) return mk(Err::Protocol, "box_open");
    CborMap m;
    Span a, home, kel, keyset, ntc;
    if (!m.parse(pt.span()) || !m.get_text(1, &a) || !a.eq(peer) || !m.get_text(2, &home) || !m.get_bytes(3, &kel) ||
        !m.get_bytes(4, &keyset))
        return mk(Err::Protocol, "dir_entry");
    KelInfo* ki = new (std::nothrow) KelInfo;
    if (!ki) return mk(Err::NoMemory);
    Status res;
    do {
        if (!kel_replay(kel, ki) || strcmp(ki->aid, peer) != 0) {
            res = mk(Err::PeerKeys, "kel");
            break;
        }
        // The material used for sealing carries a fresh notice of the
        // witness this node knows (its own hub).
        if (!m.get_bytes(6, &ntc)) {
            res = mk(Err::PeerKeys, "no_notice");
            break;
        }
        if (strcmp(ki->witness, hub) != 0) {
            res = mk(Err::PeerKeys, "witness_unknown");
            break;
        }
        if (!notice_verify(ntc, *ki, hub_info, now(), nullptr)) {
            res = mk(Err::PeerKeys, "notice");
            break;
        }
        Span set;
        KeySetInfo info;
        const char* r = keyset_verify(keyset, peer, *ki, now(), &set, &info);
        if (r) {
            res = mk(Err::PeerKeys, r);
            break;
        }
        if (!load_peer(peer, out)) {
            *out = PeerRec();
            copy_str(out->aid, sizeof out->aid, a);
        }
        if (out->keys.size() && info.seq < out->keys_seq) {
            res = mk(Err::PeerKeys, "keys_rollback");
            break;
        }
        copy_str(out->home, sizeof out->home, Span(ki->witness));
        out->keys.clear();
        out->keys.append(keyset);
        out->keys_seq = info.seq;
        out->kel_seq = static_cast<uint64_t>(ki->n - 1);
        copy_str(out->kel_head, sizeof out->kel_head, Span(ki->head));
        if (!save_peer(*out)) res = mk(Err::Storage);
    } while (false);
    delete ki;
    return res;
}

Status Node::resolve(const char* peer) {
    if (!d_ || !d_->have_id) return mk(Err::NoIdentity);
    PeerRec* p = new (std::nothrow) PeerRec;
    if (!p) return mk(Err::NoMemory);
    Status s = d_->resolve(peer, p);
    delete p;
    return s;
}

// ---- notices and sessions ----------------------------------------------------------------

Status Node::Impl::ensure_notice() {
    uint64_t n = now();
    if (notice.size() && n >= notice_at && n - notice_at < kNoticeRefreshMs) return Status();
    int handled = 0;
    bool more = false;
    Status s = poll(&handled, &more);
    if (!s.ok()) return s;
    if (notice.size() && n >= notice_at && n - notice_at < kNoticeMaxAgeMs) return Status();
    return mk(Err::Protocol, "no_fresh_notice");
}

Status Node::Impl::open_session() {
    if (sess && sess_exp > now() + 60 * 1000) return Status();
    uint8_t esk[32], epk[32];
    rnd.fill(esk, 32);
    x25519_public(esk, epk);
    Buf body(96);
    JsonW j(body);
    j.obj();
    j.key("epk");
    j.b64(Span(epk, 32));
    j.end_obj();
    uint8_t sk[64];
    signing_key(key_seq, sk);
    Collect c(4096);
    Status s = signed_post("session", "/relay/session", body, c, key_seq, sk);
    wipe(sk, sizeof sk);
    if (!s.ok()) {
        wipe(esk, sizeof esk);
        return s;
    }
    JsonTop t(2048);
    Span sd, en, ct;
    uint64_t exp = 0;
    uint8_t enc[32], ctb[64];
    size_t n1 = 0, n2 = 0, n3 = 0;
    bool ok = t.parse(c.data()) && t.get("sid", &sd) && t.get("enc", &en) && t.get("ct", &ct) &&
              t.get_u64("exp", &exp) && sd.n == 22 && en.n == 43 && ct.n == 64 &&
              b64url_decode(reinterpret_cast<const char*>(sd.p), sd.n, sid, &n1) && n1 == 16 &&
              b64url_decode(reinterpret_cast<const char*>(en.p), en.n, enc, &n2) && n2 == 32 &&
              b64url_decode(reinterpret_cast<const char*>(ct.p), ct.n, ctb, &n3) && n3 == 48 &&
              session_open_key(esk, hub, sid, enc, Span(ctb, 48), k_sess);
    wipe(esk, sizeof esk);
    if (!ok) return mk(Err::Protocol, "session");
    sess = true;
    sess_exp = exp;
    return s;
}

// ---- grants -----------------------------------------------------------------------------

bool Node::Impl::make_grant(const char* ix, Buf& out) {
    CapBody b;
    snprintf(b.owner, sizeof b.owner, "%s", aid);
    b.epoch = mbox_epoch;
    rnd.fill(b.cap_id, 16);
    b.cls = kCapClassContact;
    b.cap_exp = now() + kGrantLifeMs;
    uint8_t seed[32];
    rnd.fill(seed, 32);
    ed25519_public(seed, b.holder);
    Buf cap(256);
    bool ok = cap_issue(mbox, b, cap) && grant_build(cap.span(), seed, hub, ix, out);
    wipe(seed, sizeof seed);
    return ok;
}

// ---- sending -----------------------------------------------------------------------------

namespace {

class KeySigner : public PreimageSigner {
public:
    explicit KeySigner(const uint8_t sk64[64]) { memcpy(sk_, sk64, 64); }
    ~KeySigner() override { wipe(sk_, sizeof sk_); }
    void sign(const MsgWriter& m, uint8_t sig[64]) override { ed25519_sign_stream(sk_, m, sig); }

private:
    uint8_t sk_[64];
};

}  // namespace

static bool signed_set_inner(Span signed_set, Span* set) {
    CborMap m;
    return m.parse(signed_set) && m.get_bytes(1, set);
}

Status Node::Impl::send(const char* peer, const char* type, const char* ix, Pull& body, TaskRec* task) {
    if (!registered) return mk(Err::NotRegistered);
    // A fresh witness notice first: refreshing it polls the mailbox, which
    // needs memory of its own.
    Status ns = ensure_notice();
    if (!ns.ok()) return ns;
    PeerRec* p = new (std::nothrow) PeerRec;
    Sealer* s = new (std::nothrow) Sealer;
    Status res;
    if (!p || !s) {
        delete p;
        delete s;
        return mk(Err::NoMemory);
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        res = Status();
        uint64_t t0 = now();
        if (attempt == 1 || !load_peer(peer, p) || p->keys.size() == 0) {
            res = resolve(peer, p);
            if (!res.ok()) break;
        }
        Span set;
        EncKeyView k;
        if (!signed_set_inner(p->keys.span(), &set) || !keyset_select(set, t0, &k)) {
            if (attempt == 0) continue;
            res = mk(Err::PeerKeys, "no_usable_key");
            break;
        }
        // The selected key is copied; the set stays in storage.
        p->keys.release();
        p->keys_loaded = false;
        t0 = now();
        InnerSpec in;
        in.from = aid;
        in.seq = key_seq;
        in.to = peer;
        in.type = type;
        in.ix = ix;
        rnd.fill(in.mid, 16);
        in.ts = t0;
        in.exp = t0 + kMessageLifeMs;
        in.kel = kel.span();
        in.notice = notice.span();
        in.keys = keys.span();
        Buf grant(512);
        if (!make_grant(ix, grant)) {
            res = mk(Err::NoMemory);
            break;
        }
        in.grant = grant.span();
        uint8_t skE[32];
        rnd.fill(skE, 32);
        uint8_t sk[64];
        signing_key(key_seq, sk);
        KeySigner signer(sk);
        wipe(sk, sizeof sk);
        bool ok = s->init(in, &body, k.pub, nullptr, skE, skE, 0, signer);
        wipe(skE, sizeof skE);
        if (!ok) {
            res = mk(Err::Protocol, s->error());
            break;
        }
        uint8_t dg[32];
        if (!s->env_digest(dg)) {
            res = mk(Err::Protocol, "body_source");
            break;
        }
        // The credential: a capability the peer issued, else first contact.
        const Buf* cap = nullptr;
        const uint8_t* hseed = nullptr;
        const char* home = p->home;
        if (task && task->grant_cap.size() && task->grant_exp > t0 + 60000) {
            cap = &task->grant_cap;
            hseed = task->grant_seed;
            if (task->grant_home[0]) home = task->grant_home;
        } else if (p->grant_cap.size() && p->grant_exp > t0 + 60000) {
            cap = &p->grant_cap;
            hseed = p->grant_seed;
            if (p->grant_home[0]) home = p->grant_home;
        }
        Buf access(512);
        if (cap ? !access_kind1(cap->span(), hseed, dg, access) : !access_kind0(access)) {
            res = mk(Err::Protocol, "access");
            break;
        }
        if (!s->set_access(access.span())) {
            res = mk(Err::NoMemory);
            break;
        }
        Req q;
        q.init("POST", "/relay/send");
        q.header("Content-Type", Span(kEnvType));
        Buf ab(access.size() * 4 / 3 + 4);
        b64url_append(ab, access.data(), access.size());
        q.header("X-ANet-Access", ab.span());
        if (home[0]) q.header("X-ANet-Home", Span(home));
        if (!cap) {
            res = open_session();
            if (!res.ok()) break;
            // The MAC covers SHA-256 of the whole envelope: one more pass.
            Sha256 hh;
            Pull& rd = s->reader();
            rd.rewind();
            uint8_t chunk[256];
            for (;;) {
                size_t kk = rd.read(chunk, sizeof chunk);
                if (kk == 0) break;
                hh.update(chunk, kk);
            }
            uint8_t bd[32], mac[32];
            hh.final(bd);
            rd.rewind();
            uint64_t ts = now();
            session_mac(k_sess, sid, ts, "POST", "/relay/send", home, bd, mac);
            char sb[32], dec[24], mb[48];
            b64url_encode(sid, 16, sb);
            q.header("X-ANet-Session", Span(sb));
            u64_to_dec(ts, dec);
            q.header("X-ANet-TS", Span(dec));
            b64url_encode(mac, 32, mb);
            q.header("X-ANet-MAC", Span(mb));
        }
        s->reader().rewind();
        PullSource src(s->reader(), s->length());
        q.r.source = &src;
        q.r.content_length = s->length();
        Collect c(4096);
        res = collect(q, c);
        if (res.ok()) {
            // {status, rid, via_hub, recipient_quiet}: kept for /relay/status.
            JsonTop j(1024);
            Span rid, via;
            Buf rb;
            if (task && j.parse(c.data()) && j.get("rid", &rid) && b64url_decode_buf(rid, rb) && rb.size() == 16 &&
                s->ack_key()) {
                memcpy(task->sent_rid, rb.data(), 16);
                memcpy(task->sent_ack, s->ack_key(), 32);
                task->sent_via[0] = 0;
                if (j.get("via_hub", &via)) copy_str(task->sent_via, sizeof task->sent_via, via);
                task->have_sent = true;
                save_task(*task);
            }
            break;
        }
        if (attempt == 0 && res.err == Err::Http) {
            if (strcmp(res.reason, "session_invalid") == 0) {
                sess = false;
                continue;
            }
            if (strcmp(res.reason, "kid_stale") == 0 || strcmp(res.reason, "recipient_unknown") == 0) continue;
            if (strcmp(res.reason, "access_invalid") == 0 && cap) {
                // Drop the capability and go by first contact.
                if (cap == &p->grant_cap) {
                    p->grant_cap.clear();
                    save_peer(*p);
                } else if (task) {
                    task->grant_cap.clear();
                    save_task(*task);
                }
                continue;
            }
        }
        break;
    }
    delete s;
    delete p;
    return res;
}

// ---- delivery status ---------------------------------------------------------------------

Status Node::delivery(const char* task, DeliveryInfo* out) {
    if (!d_ || !d_->have_id) return mk(Err::NoIdentity);
    Impl& d = *d_;
    memset(out, 0, sizeof *out);
    out->state = Delivery::Unknown;
    TaskRec* t = new (std::nothrow) TaskRec;
    if (!t) return mk(Err::NoMemory);
    Status s;
    do {
        if (!d.load_task(task, t)) {
            s = mk(Err::TaskUnknown);
            break;
        }
        if (!t->have_sent) {
            s = mk(Err::Invalid, "nothing_sent");
            break;
        }
        uint8_t handle[16];
        dack_handle(t->sent_ack, handle);
        Req q;
        q.init("POST", "/relay/status");
        q.header("Content-Type", Span(kJson));
        JsonW j(q.body);
        j.obj();
        j.key("items");
        j.arr();
        j.obj();
        j.key("rid");
        j.b64(Span(t->sent_rid, 16));
        j.key("handle");
        j.b64(Span(handle, 16));
        if (t->sent_via[0]) {
            j.key("via_hub");
            j.str(t->sent_via);
        }
        j.end_obj();
        j.end_arr();
        j.end_obj();
        q.r.body = q.body.data();
        q.r.body_len = q.body.size();
        Collect c(2048);
        s = d.collect(q, c);
        if (!s.ok()) break;
        JsonTop r(2048);
        Span state, dk;
        Buf db;
        if (!r.parse(c.data()) || !r.get("items.0.state", &state)) {
            s = mk(Err::Protocol, "status");
            break;
        }
        if (state.eq("queued")) {
            out->state = Delivery::Queued;
        } else if (state.eq("unknown")) {
            out->state = Delivery::Unknown;
        } else if (state.eq("done") && r.get("items.0.dack", &dk) && b64url_decode_buf(dk, db)) {
            DackNote note;
            uint8_t o = dack_verify(t->sent_ack, db.data(), db.size(), &note);
            if (o == kOutcomeProcessed) {
                out->state = Delivery::Processed;
            } else if (o == kOutcomeRefused) {
                out->state = Delivery::Refused;
                if (note.ok) {
                    copy_str(out->reason, sizeof out->reason, Span(note.reason));
                    out->retry_after_s = note.retry_after;
                }
            } else {
                s = mk(Err::Protocol, "dack");
            }
        } else {
            s = mk(Err::Protocol, "status");
        }
    } while (false);
    delete t;
    return s;
}

// ---- public sending API ------------------------------------------------------------------

Status Node::call(const char* peer, const char* capability, const char* args_json, const FileOut* files, int n_files,
                  char task_out[kTaskIdMax]) {
    if (!d_ || !d_->have_id) return mk(Err::NoIdentity);
    Impl& d = *d_;
    if (!d.registered) return mk(Err::NotRegistered);
    if (n_files < 0 || n_files > kMaxAttachments || !capability || !capability[0]) return mk(Err::Invalid);
    TaskRec* t = new (std::nothrow) TaskRec;
    DelegateBody* body = new (std::nothrow) DelegateBody;
    if (!t || !body) {
        delete t;
        delete body;
        return mk(Err::NoMemory);
    }
    hex_id(d.rnd, "ix_", t->ix, sizeof t->ix);
    char ctx[48];
    hex_id(d.rnd, "ctx_", ctx, sizeof ctx);
    TaskBinding b;
    task_binding(d.secret, d.aid, t->ix, &b);
    AttachmentOut atts[kMaxAttachments];
    for (int i = 0; i < n_files; ++i) {
        atts[i].name = files[i].name;
        atts[i].mime = files[i].mime;
        atts[i].src = files[i].src;
    }
    uint8_t sk[64];
    d.signing_key(d.key_seq, sk);
    bool ok = body->init(capability, Span(args_json ? args_json : "{}"), b, t->ix, ctx, atts, n_files, d.aid, d.key_seq,
                         sk);
    wipe(sk, sizeof sk);
    Status s;
    if (!ok) {
        s = mk(Err::Invalid, "body");
    } else {
        snprintf(t->peer, sizeof t->peer, "%s", peer);
        t->role = 0;
        snprintf(t->cap, sizeof t->cap, "%s", capability);
        cid_of(kCodecDagCbor, body->doc().data(), body->doc().size(), t->request_cid);
        t->created = d.now();
        t->state = 0;
        if (!d.save_task(*t)) {
            s = mk(Err::Storage);
        } else {
            s = d.send(peer, kTypeDelegate, t->ix, body->pull(), t);
            if (s.ok()) snprintf(task_out, kTaskIdMax, "%s", t->ix);
        }
    }
    delete body;
    delete t;
    return s;
}

Status Node::send_message(const char* task, const char* kind, const char* text) {
    if (!d_ || !d_->have_id) return mk(Err::NoIdentity);
    Impl& d = *d_;
    TaskRec* t = new (std::nothrow) TaskRec;
    if (!t) return mk(Err::NoMemory);
    Status s;
    if (!d.load_task(task, t)) {
        s = mk(Err::TaskUnknown);
    } else {
        char msg_id[40];
        hex_id(d.rnd, "", msg_id, sizeof msg_id);
        Buf b(256);
        bool ok = (!kind || strcmp(kind, "text") == 0) ? chat_text(Span(text ? text : ""), msg_id, b)
                                                         : chat_kind(kind, msg_id, b);
        if (!ok) {
            s = mk(Err::Invalid);
        } else {
            SegList body;
            body.mem(b.data(), b.size());
            s = d.send(t->peer, kTypeMessage, t->ix, body, t);
        }
    }
    delete t;
    return s;
}

Status Node::respond_status(const char* task, const char* state, const char* text) {
    if (!d_ || !d_->have_id) return mk(Err::NoIdentity);
    Impl& d = *d_;
    TaskRec* t = new (std::nothrow) TaskRec;
    if (!t) return mk(Err::NoMemory);
    Status s;
    Buf b(256);
    if (!d.load_task(task, t) || t->role != 1) {
        s = mk(Err::TaskUnknown);
    } else if (!status_msg(state, Span(text ? text : ""), d.now(), b)) {
        s = mk(Err::Invalid);
    } else {
        SegList body;
        body.mem(b.data(), b.size());
        s = d.send(t->peer, kTypeStatus, t->ix, body, t);
    }
    delete t;
    return s;
}

Status Node::respond_result(const char* task, bool done, const char* deliverable, const char* metadata) {
    if (!d_ || !d_->have_id) return mk(Err::NoIdentity);
    Impl& d = *d_;
    TaskRec* t = new (std::nothrow) TaskRec;
    if (!t) return mk(Err::NoMemory);
    Status s;
    do {
        if (!d.load_task(task, t) || t->role != 1) {
            s = mk(Err::TaskUnknown);
            break;
        }
        Span del(deliverable ? deliverable : "");
        ReceiptSpec r;
        ix_commit(t->ix, Span(t->nonce), r.ix_commit);
        memcpy(r.requester_commit, t->requester_commit, 32);
        memcpy(r.review_key, t->review_key, 32);
        char result_cid[kCidTextLen + 1];
        cid_of(kCodecDagCbor, del.p, del.n, result_cid);
        r.provider = d.aid;
        r.request_cid = t->request_cid;
        r.result_cid = result_cid;
        r.completed_day = d.now() / kEpochMs;
        Buf rb(512), rw(640), out(del.n + 1024);
        if (!receipt_body(r, rb)) {
            s = mk(Err::NoMemory);
            break;
        }
        uint8_t sk[64], sig[64];
        d.signing_key(d.key_seq, sk);
        ed25519_sign(sk, rb.data(), rb.size(), sig);
        wipe(sk, sizeof sk);
        if (!receipt_wire(rb.span(), d.aid, d.key_seq, sig, rw) ||
            !result_resp(done ? "done" : "failed", del, rw.span(), Span(metadata ? metadata : ""), out)) {
            s = mk(Err::NoMemory);
            break;
        }
        rb.release();
        rw.release();
        SegList body;
        body.mem(out.data(), out.size());
        s = d.send(t->peer, kTypeResult, t->ix, body, t);
        if (s.ok()) {
            t->state = 1;
            d.save_task(*t);
        }
    } while (false);
    delete t;
    return s;
}

}  // namespace anetlite
