// anetlite::Node: the mailbox. A poll answer is read as it arrives: each
// envelope's base64url text is decoded, both HPKE layers are opened and the
// body is parsed in one pass, with large byte fields going to sinks. At the
// end of each envelope the message is verified (time, key history, witness
// notice, signature, key set, grant), judged, handed to the Handler and
// answered with a delivery token; the acknowledgements follow the poll.
#include <cstdio>
#include <new>

#include "node_impl.h"

namespace anetlite {

static const char kJson[] = "application/json";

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

namespace {

enum class BodyType : uint8_t { Unknown, Delegate, Message, Status, Result, PeerCred };

BodyType classify(Span t) {
    if (t.eq(kTypeDelegate)) return BodyType::Delegate;
    if (t.eq(kTypeMessage)) return BodyType::Message;
    if (t.eq(kTypeStatus)) return BodyType::Status;
    if (t.eq(kTypeResult)) return BodyType::Result;
    if (t.eq(kTypePeerCred)) return BodyType::PeerCred;
    return BodyType::Unknown;
}

// The message body: a skeleton, with large attachment data and result
// deliverables streamed to sinks.
class InBody : public OpenerClient, public CborPushHandler {
public:
    struct SinkUse {
        uint32_t hole;
        ByteSink* sink;
        Sha256 hash;
        uint8_t digest[32];
        uint64_t size;
        bool ended;
    };

    InBody(Node::Impl& d, Opener*& op, size_t cap) : d_(d), op_(op), push_(*this, cap) {}
    ~InBody() override { close(false); }

    bool body_begin(Span type, uint64_t len) override {
        type_ = classify(type);
        (void)len;
        return true;
    }
    // The body of a grant-only message (anet.peercred/1) is ignored: it is
    // neither parsed nor kept (the opener still hashes it for the signature).
    bool body_bytes(const uint8_t* p, size_t n) override {
        return type_ == BodyType::PeerCred || (push_.feed(p, n) && !failed_);
    }
    bool body_end() override { return type_ == BodyType::PeerCred || (push_.done() && !failed_); }

    StrAction on_string(const CborPath* path, int depth, uint8_t major, uint64_t len) override {
        if (major != kMajBytes || len <= d_.opt.inline_max) return StrAction::Buffer;
        bool att = depth == 3 && path[1].map == false && path[2].map && path[2].key == 5 &&
                   ((type_ == BodyType::Delegate && path[0].key == 5) || (type_ == BodyType::Message && path[0].key == 3));
        bool del = type_ == BodyType::Result && depth == 1 && path[0].key == 2;
        if (!att && !del) return StrAction::Buffer;  // must fit the skeleton
        if (!d_.sinks || n_ == 4) {
            failed_ = true;
            reason_ = "too_large";
            return StrAction::Skip;
        }
        char task[kTaskIdMax] = {0}, from[kCidTextLen + 1] = {0}, name[96] = {0}, mime[64] = {0};
        Span s;
        if (op_ && op_->inner_text(5, &s)) copy_str(task, sizeof task, s);
        if (op_ && op_->inner_text(1, &s)) copy_str(from, sizeof from, s);
        if (att) {
            text_at(name_off_, name, sizeof name);
            text_at(mime_off_, mime, sizeof mime);
        }
        SinkInfo si{task, from, att ? "attachment" : "deliverable", name, mime, len};
        ByteSink* sk = d_.sinks->open(si);
        if (!sk) {
            failed_ = true;
            unavailable_ = true;
            reason_ = "sink";
            return StrAction::Skip;
        }
        SinkUse& u = uses_[n_++];
        u.hole = push_.holes();
        u.sink = sk;
        u.hash.reset();
        u.size = 0;
        u.ended = false;
        return StrAction::Stream;
    }
    bool on_stream(const CborPath*, int, const uint8_t* p, size_t n) override {
        SinkUse& u = uses_[n_ - 1];
        u.hash.update(p, n);
        u.size += n;
        if (!u.sink->write(p, n)) {
            failed_ = true;
            unavailable_ = true;
            reason_ = "sink";
            return false;
        }
        return true;
    }
    bool on_stream_end(const CborPath*, int) override {
        SinkUse& u = uses_[n_ - 1];
        u.hash.final(u.digest);
        u.ended = true;
        return true;
    }
    bool on_item(const CborPath* path, int depth, size_t start, size_t end) override {
        // Name and media type of the attachment being read (keys 1 and 2).
        if (depth == 3 && path[2].map) {
            if (path[2].key == 1) name_off_ = Off{start, end};
            if (path[2].key == 2) mime_off_ = Off{start, end};
        }
        if (depth == 2 && !path[1].map) name_off_ = mime_off_ = Off{0, 0};
        return true;
    }

    void close(bool commit) {
        for (int i = 0; i < n_; ++i) uses_[i].sink->close(commit && uses_[i].ended);
        n_ = 0;
    }
    const SinkUse* use_of(uint32_t hole) const {
        for (int i = 0; i < n_; ++i)
            if (uses_[i].hole == hole) return &uses_[i];
        return nullptr;
    }
    Span skeleton() const { return push_.skeleton().span(); }
    BodyType type() const { return type_; }
    bool failed() const { return failed_; }
    bool unavailable() const { return unavailable_; }
    const char* reason() const { return reason_; }

private:
    struct Off { size_t start, end; };
    void text_at(Off o, char* out, size_t cap) {
        out[0] = 0;
        if (o.end <= o.start) return;
        CborR r(Span(push_.skeleton().data() + o.start, o.end - o.start));
        Span s;
        if (r.text(&s)) copy_str(out, cap, s);
    }
    Node::Impl& d_;
    Opener*& op_;
    CborPush push_;
    BodyType type_ = BodyType::Unknown;
    SinkUse uses_[4];
    int n_ = 0;
    Off name_off_{0, 0}, mime_off_{0, 0};
    bool failed_ = false, unavailable_ = false;
    const char* reason_ = "";
};

struct AckItem {
    uint64_t id;
    bool with_dack;
    uint8_t handle[16];
    uint8_t dack[kDackLen];
};

// One envelope being read.
struct MsgCtx {
    MsgCtx(Node::Impl& d) : body(d, op, 12 * 1024) {}
    ~MsgCtx() { delete op; }
    Opener* op = nullptr;
    InBody body;
    B64Stream b64;
    uint64_t id = 0, accepted_at = 0;
    bool have_id = false;
    bool feed_failed = false;
    uint32_t alloc_failures_at = alloc_failures().load(std::memory_order_relaxed);
};

class PollReader : public HttpResponse, public JsonHandler {
public:
    explicit PollReader(Node::Impl& d) : d_(d), tok_(*this) {}
    ~PollReader() override { delete m_; }
    void status(int code) override { code_ = code; }
    bool body(const uint8_t* p, size_t n) override {
        if (code_ != 200) {
            if (err_.size() + n > 4096) return false;
            err_.append(p, n);
            return true;
        }
        return tok_.feed(p, n);
    }

    bool begin(const JsonFrame* path, int depth, bool object) override {
        if (depth == 2 && object && strcmp(path[0].key, "messages") == 0 && !path[1].object) {
            delete m_;
            m_ = new (std::nothrow) MsgCtx(d_);
            if (!m_) return false;
            m_->op = new (std::nothrow) Opener(d_.aid, d_, m_->body, 12 * 1024);
            if (!m_->op) return false;
        }
        return true;
    }
    bool end(const JsonFrame* path, int depth, bool object) override {
        if (depth == 3 && object && strcmp(path[0].key, "messages") == 0 && m_) {
            finish_message();
            delete m_;
            m_ = nullptr;
        }
        return true;
    }
    bool value(const JsonFrame* path, int depth, char kind, Span text) override {
        if (depth == 1) {
            if (strcmp(path[0].key, "more") == 0) more_ = kind == 't';
            if (strcmp(path[0].key, "key_state_notice") == 0 && kind == 's') {
                notice_.clear();
                notice_.append(text);
            }
            return true;
        }
        if (depth == 3 && m_ && strcmp(path[0].key, "messages") == 0) {
            if (strcmp(path[2].key, "id") == 0 && kind == 'n') m_->have_id = parse_u64(text, &m_->id);
            if (strcmp(path[2].key, "accepted_at") == 0 && kind == 'n') parse_u64(text, &m_->accepted_at);
            if (strcmp(path[2].key, "envelope") == 0 && kind == 's') return env_piece(text) && env_end();
        }
        return true;
    }
    bool stream_string(const JsonFrame* path, int depth) override {
        if (depth == 1 && strcmp(path[0].key, "key_state_notice") == 0) return true;
        return depth == 3 && strcmp(path[0].key, "messages") == 0 && strcmp(path[2].key, "envelope") == 0;
    }
    bool string_chunk(const JsonFrame* path, int depth, Span piece) override {
        if (depth == 1) {
            if (notice_.size() + piece.n > 4096) return false;
            notice_.append(piece);
            return true;
        }
        return m_ ? env_piece(piece) : true;
    }
    bool string_end(const JsonFrame* path, int depth) override {
        (void)path;
        if (depth == 1) return true;
        return m_ ? env_end() : true;
    }

    int code() const { return code_; }
    bool complete() const { return tok_.finish(); }
    bool more() const { return more_; }
    Span notice() const { return notice_.span(); }
    Span err() const { return err_.span(); }
    int n_items = 0;
    AckItem items[4];
    int handled = 0;
    uint64_t last_id = 0;
    int seen_msgs = 0;  // messages in the page (answered or left for later)

private:
    bool env_piece(Span s) {
        if (m_->feed_failed) return true;
        uint8_t out[192];
        while (s.n) {
            size_t take = s.n > 192 ? 192 : s.n;
            size_t got = 0;
            if (!m_->b64.feed(reinterpret_cast<const char*>(s.p), take, out, &got) || !m_->op->feed(out, got)) {
                m_->feed_failed = true;
                return true;
            }
            s.p += take;
            s.n -= take;
        }
        return true;
    }
    bool env_end() {
        if (m_->feed_failed) return true;
        uint8_t out[4];
        size_t got = 0;
        if (!m_->b64.finish(out, &got) || !m_->op->feed(out, got)) m_->feed_failed = true;
        return true;
    }
    void finish_message();
    // detail: what the log shows instead of the reason sent back.
    void answer(uint64_t id, const uint8_t* ack_key, uint8_t outcome, const char* reason, const char* detail = nullptr);

    Node::Impl& d_;
    JsonTok tok_;
    int code_ = 0;
    bool more_ = false;
    Buf notice_, err_;
    MsgCtx* m_ = nullptr;
};

void PollReader::answer(uint64_t id, const uint8_t* ack_key, uint8_t outcome, const char* reason, const char* detail) {
    if (outcome == kOutcomeRefused && reason) d_.h.on_dropped(id, detail && *detail ? detail : reason);
    else if (!ack_key) d_.h.on_dropped(id, "undecryptable");
    if (n_items == 4) return;
    AckItem& it = items[n_items++];
    it.id = id;
    it.with_dack = ack_key != nullptr;
    if (ack_key) {
        uint8_t nonce[12];
        d_.rnd.fill(nonce, 12);
        dack_handle(ack_key, it.handle);
        const char* r = outcome == kOutcomeRefused && reason && dack_valid_reason(reason, strlen(reason)) ? reason : "";
        if (!dack_make(ack_key, outcome, r, 0, nonce, it.dack)) it.with_dack = false;
    }
}

struct Strs {
    char from[kCidTextLen + 1];
    char task[kTaskIdMax];
    char cap[64];
    char kind[24];
    char names[4][96];
    char mimes[4][64];
    char cids[4][kCidTextLen + 1];
};

static void files_of(const AttachmentIn* a, int n, const InBody& body, FileIn* out, Strs& s, bool* ok) {
    for (int i = 0; i < n && i < 4; ++i) {
        copy_str(s.names[i], sizeof s.names[i], a[i].name);
        copy_str(s.mimes[i], sizeof s.mimes[i], a[i].mime);
        copy_str(s.cids[i], sizeof s.cids[i], a[i].cid);
        out[i].name = s.names[i];
        out[i].mime = s.mimes[i];
        out[i].cid = s.cids[i];
        out[i].size = a[i].size;
        out[i].in_sink = false;
        out[i].data = nullptr;
        uint8_t digest[32];
        uint64_t got = 0;
        if (a[i].data.hole) {
            const InBody::SinkUse* u = body.use_of(a[i].data.hole_no);
            if (!u || !u->ended) { *ok = false; continue; }
            memcpy(digest, u->digest, 32);
            got = u->size;
            out[i].in_sink = true;
        } else if (a[i].data.present) {
            sha256(a[i].data.inline_bytes.p, a[i].data.inline_bytes.n, digest);
            got = a[i].data.inline_bytes.n;
            out[i].data = a[i].data.inline_bytes.p;
        } else {
            *ok = false;
            continue;
        }
        char cid[kCidTextLen + 1];
        cid_from_digest(kCodecRaw, digest, cid);
        if (got != a[i].size || strcmp(cid, s.cids[i]) != 0) *ok = false;
    }
}

void PollReader::finish_message() {
    MsgCtx& m = *m_;
    if (!m.have_id) return;
    last_id = m.id;
    ++seen_msgs;
    Opener& op = *m.op;
    bool opened = !m.feed_failed && op.finish();
    if (!opened) {
        if (m.body.unavailable()) return;  // a sink was refused: offered again later
        if (alloc_failures().load(std::memory_order_relaxed) != m.alloc_failures_at && d_.defer(m.id)) {
            d_.h.on_deferred(m.id, op.reason());  // short of memory: offered again later
            return;
        }
        if (op.layer1_open()) answer(m.id, op.ack_key(), kOutcomeRefused, "invalid", op.reason());
        else answer(m.id, nullptr, 0, nullptr);  // not for this node's keys: dropped
        return;
    }
    const uint8_t* ack = op.ack_key();
    const InnerView& in = op.inner();
    uint64_t now = d_.now();
    uint64_t arrival = m.accepted_at ? m.accepted_at : now;
    // Step 4a and 5: the keys the type needs; the time.
    uint64_t oexp;
    if (op.outer_exp(&oexp) || in.kel.n == 0 || in.notice.n == 0 || in.keys.n == 0) {
        answer(m.id, ack, kOutcomeRefused, "invalid");
        return;
    }
    if (in.exp < in.ts || in.exp - in.ts > kMaxMessageLifetimeMs || now > in.exp || in.ts > now + kClockSkewMs) {
        answer(m.id, ack, kOutcomeRefused, "invalid");
        return;
    }
    // Step 6: the sender's key history; 6b: its witness notice.
    KelInfo* kel = new (std::nothrow) KelInfo;
    if (!kel) return;
    struct Free { KelInfo* k; ~Free() { delete k; } } free_kel{kel};
    if (!kel_replay(in.kel, kel) || !in.from.eq(kel->aid)) {
        answer(m.id, ack, kOutcomeRefused, "invalid");
        return;
    }
    if (strcmp(kel->witness, d_.hub) != 0 || !notice_verify(in.notice, *kel, d_.hub_info, arrival, nullptr)) {
        answer(m.id, ack, kOutcomeRefused, "key_state");
        return;
    }
    // Step 7: the signature, under a key the sender may use at the arrival.
    if (in.seq >= static_cast<uint64_t>(kel->n) || !key_usable_at(kel->st[in.seq], arrival, true) ||
        !ed25519_verify_stream(kel->st[in.seq].key, op.preimage(), in.sig.p)) {
        answer(m.id, ack, kOutcomeRefused, "invalid");
        return;
    }
    char from[kCidTextLen + 1];
    copy_str(from, sizeof from, in.from);
    // A message already handled is answered again, not handled twice.
    if (d_.seen_check_add(Span(from), in.mid)) {
        d_.h.on_dropped(m.id, "duplicate");
        answer(m.id, ack, kOutcomeProcessed, nullptr);
        return;
    }
    // Step 8: the sender's key set and grant (advisory). The peer record is
    // updated and released before the message is handed over.
    GrantView gv;
    bool grant_ok = false;
    {
    PeerRec* p = new (std::nothrow) PeerRec;
    if (!p) return;
    struct FreeP { PeerRec* p; ~FreeP() { delete p; } } free_p{p};
    bool known = d_.load_peer(from, p, false);
    if (!known) {
        *p = PeerRec();
        snprintf(p->aid, sizeof p->aid, "%s", from);
    }
    Span set;
    KeySetInfo ksi;
    bool keys_ok = keyset_verify(in.keys, from, *kel, now, &set, &ksi) == nullptr;
    Span keep_keys;  // empty: the stored set stays
    if (keys_ok && ksi.seq >= p->keys_seq) {
        keep_keys = in.keys;
        p->keys_seq = ksi.seq;
    }
    snprintf(p->home, sizeof p->home, "%s", kel->witness);
    p->kel_seq = static_cast<uint64_t>(kel->n - 1);
    snprintf(p->kel_head, sizeof p->kel_head, "%s", kel->head);
    grant_ok = keys_ok && in.grant.n && grant_check(in.grant, from, in.ix, in.ts, &ksi, now, &gv) == nullptr;
    if (grant_ok && !gv.has_ix) {
        p->grant_cap.clear();
        p->grant_cap.append(gv.cap);
        memcpy(p->grant_seed, gv.holder_seed, 32);
        p->grant_exp = gv.body.cap_exp;
        snprintf(p->grant_home, sizeof p->grant_home, "%s", gv.home);
    }
    d_.save_peer(*p, keep_keys);
    }
    Strs* s = new (std::nothrow) Strs;
    if (!s) return;
    struct FreeS { Strs* p; ~FreeS() { delete p; } } free_s{s};
    copy_str(s->from, sizeof s->from, in.from);
    copy_str(s->task, sizeof s->task, in.ix);

    // Steps 9 and 10: judge and hand over.
    InBody& body = m.body;
    Span skel = body.skeleton();
    TaskRec* t = new (std::nothrow) TaskRec;
    if (!t) return;
    struct FreeT { TaskRec* p; ~FreeT() { delete p; } } free_t{t};
    bool have_task = d_.load_task(s->task, t) && strcmp(t->peer, s->from) == 0;
    auto keep_grant = [&]() {
        if (grant_ok && gv.has_ix && have_task) {
            t->grant_cap.clear();
            t->grant_cap.append(gv.cap);
            memcpy(t->grant_seed, gv.holder_seed, 32);
            t->grant_exp = gv.body.cap_exp;
            snprintf(t->grant_home, sizeof t->grant_home, "%s", gv.home);
        }
    };
    const char* refuse = nullptr;
    bool commit = false;
    bool by_handler = false;   // the refusal is the handler's own
    bool handler_defers = false;   // the handler answered kDefer
    switch (body.type()) {
        case BodyType::Delegate: {
            DelegateView dv;
            TaskDocView tv;
            Buf pre;
            if (!delegate_read(skel, &dv) || !dv.ix.eq(in.ix) || !taskdoc_read(dv.doc.inline_bytes, &tv) ||
                !tv.bound || tv.capability.n == 0 || !dv.env_signer.eq(in.from) ||
                !taskdoc_preimage(dv.doc.inline_bytes, pre) || !kel_verify_object(*kel, dv.env_seq, in.ts, pre.span(), dv.env_sig.p)) {
                refuse = "bad_request";
                break;
            }
            if (have_task) {  // the same delegation again
                break;
            }
            if (d_.load_task(s->task, t)) {  // the task id is another peer's
                refuse = "bad_request";
                break;
            }
            bool listed = false;
            for (int i = 0; i < d_.n_allow; ++i)
                if (strcmp(d_.allow[i], s->from) == 0) listed = true;
            if (!listed) {
                refuse = "denied";
                break;
            }
            CallIn c;
            memset(&c, 0, sizeof c);
            copy_str(s->cap, sizeof s->cap, tv.capability);
            Buf args;
            args.append(tv.args);
            args.push(0);
            c.from = s->from;
            c.task = s->task;
            c.capability = s->cap;
            c.args = args.c_str();
            c.args_len = tv.args.n;
            bool files_ok = true;
            files_of(dv.atts, dv.n_atts, body, c.files, *s, &files_ok);
            c.n_files = dv.n_atts;
            if (!files_ok || !args.ok()) {
                refuse = "bad_request";
                break;
            }
            *t = TaskRec();
            snprintf(t->ix, sizeof t->ix, "%s", s->task);
            snprintf(t->peer, sizeof t->peer, "%s", s->from);
            t->role = 1;
            snprintf(t->cap, sizeof t->cap, "%s", s->cap);
            cid_of(kCodecDagCbor, dv.doc.inline_bytes.p, dv.doc.inline_bytes.n, t->request_cid);
            t->created = now;
            copy_str(t->nonce, sizeof t->nonce, tv.nonce);
            memcpy(t->requester_commit, tv.requester_commit, 32);
            memcpy(t->review_key, tv.review_key, 32);
            have_task = true;
            keep_grant();
            refuse = d_.h.on_call(c);
            by_handler = true;
            if (refuse && strcmp(refuse, kDefer) == 0) handler_defers = true;
            if (!refuse) {
                d_.save_task(*t);
                commit = true;
            }
            break;
        }
        case BodyType::Message: {
            ChatView cv;
            if (!have_task) {
                refuse = "task_not_found";
                break;
            }
            if (!chat_read(skel, &cv)) {
                refuse = "bad_request";
                break;
            }
            MessageIn mi;
            memset(&mi, 0, sizeof mi);
            copy_str(s->kind, sizeof s->kind, cv.kind);
            Buf text;
            text.append(cv.body);
            text.push(0);
            bool files_ok = true;
            files_of(cv.atts, cv.n_atts, body, mi.files, *s, &files_ok);
            if (!files_ok || !text.ok()) {
                refuse = "bad_request";
                break;
            }
            mi.from = s->from;
            mi.task = s->task;
            mi.kind = s->kind;
            mi.text = text.c_str();
            mi.text_len = cv.body.n;
            mi.n_files = cv.n_atts;
            keep_grant();
            d_.save_task(*t);
            d_.h.on_message(mi);
            commit = true;
            break;
        }
        case BodyType::Status: {
            StatusView sv;
            if (!have_task || t->role != 0) {
                refuse = "task_not_found";
                break;
            }
            if (!status_read(skel, &sv)) {
                refuse = "bad_request";
                break;
            }
            Buf state, text;
            state.append(sv.state);
            state.push(0);
            text.append(sv.text);
            text.push(0);
            StatusIn si{s->from, s->task, state.c_str(), text.c_str()};
            keep_grant();
            d_.save_task(*t);
            d_.h.on_status(si);
            commit = true;
            break;
        }
        case BodyType::Result: {
            ResultView rv;
            if (!have_task || t->role != 0) {
                refuse = "task_not_found";
                break;
            }
            if (!result_read(skel, &rv)) {
                refuse = "bad_request";
                break;
            }
            ResultIn ri;
            memset(&ri, 0, sizeof ri);
            ri.from = s->from;
            ri.task = s->task;
            ri.capability = t->cap;
            ri.done = rv.status.eq("done");
            uint8_t digest[32];
            bool have_digest = false;
            if (rv.deliverable.hole) {
                const InBody::SinkUse* u = body.use_of(rv.deliverable.hole_no);
                if (u && u->ended) {
                    memcpy(digest, u->digest, 32);
                    have_digest = true;
                }
                ri.deliverable_in_sink = true;
            } else if (rv.deliverable.present) {
                ri.deliverable = rv.deliverable.inline_bytes.p;
                ri.deliverable_len = rv.deliverable.inline_bytes.n;
                sha256(ri.deliverable, ri.deliverable_len, digest);
                have_digest = true;
            }
            Buf meta;
            meta.append(rv.metadata);
            meta.push(0);
            ri.metadata = meta.c_str();
            if (have_digest && rv.receipt.n) {
                char result_cid[kCidTextLen + 1];
                cid_from_digest(kCodecDagCbor, digest, result_cid);
                TaskBinding b;
                task_binding(d_.secret, d_.aid, t->ix, &b);
                ri.receipt_verified =
                    receipt_check(rv.receipt, *kel, s->from, t->ix, b, t->request_cid, result_cid, in.ts);
            }
            t->state = 1;
            keep_grant();
            d_.save_task(*t);
            d_.h.on_result(ri);
            commit = true;
            break;
        }
        case BodyType::PeerCred:
            // Grant-only (connectivity v2, specification 4.2.3): the grant was
            // checked and kept in step 8 like any other; no handler runs and
            // the body is ignored. The message is acknowledged as processed.
            break;
        default:
            refuse = "invalid";
    }
    // Refused by this library while an allocation failed, or deferred by
    // the handler: the message is left in the mailbox, and handled at a
    // later poll.
    const bool shortage = refuse && !by_handler && alloc_failures().load(std::memory_order_relaxed) != m.alloc_failures_at;
    if ((shortage || handler_defers) && d_.defer(m.id)) {
        body.close(false);
        d_.seen_forget(Span(from), in.mid);
        d_.h.on_deferred(m.id, refuse);
        return;
    }
    if (handler_defers) refuse = "busy";   // deferred too often
    body.close(commit);
    ++handled;
    answer(m.id, ack, refuse ? kOutcomeRefused : kOutcomeProcessed, refuse);
}

}  // namespace

Status Node::Impl::poll(int* handled, bool* more) {
    *handled = 0;
    if (more) *more = false;
    if (!registered) return mk(Err::NotRegistered);
    if (!have_hub) return mk(Err::NoHub);
    PollReader* pr = new (std::nothrow) PollReader(*this);
    if (!pr) return mk(Err::NoMemory);
    Status s;
    do {
        Buf body(64);
        JsonW j(body);
        j.obj();
        j.key("limit");
        int lim = opt.poll_limit < 1 ? 1 : (opt.poll_limit > 4 ? 4 : opt.poll_limit);
        j.num(static_cast<uint64_t>(lim));
        if (poll_after) {
            // Past messages left in the mailbox (a sink was not available):
            // the rest of the mailbox is read before returning to them.
            j.key("after_id");
            j.num(poll_after);
        }
        j.end_obj();
        // The poll is a signed request whose answer is streamed.
        Req q;
        q.init("POST", "/relay/poll");
        uint64_t ts = next_ts();
        uint8_t dg[32], sig[64], sk[64];
        relay_body_digest("POST", "/relay/poll", body.span(), dg);
        signing_key(key_seq, sk);
        relay_sign(sk, "poll", aid, hub, ts, dg, sig);
        wipe(sk, sizeof sk);
        char dec[24], sigb[90];
        q.header("Content-Type", Span(kJson));
        q.header("X-ANet-AID", Span(aid));
        u64_to_dec(ts, dec);
        q.header("X-ANet-TS", Span(dec));
        u64_to_dec(key_seq, dec);
        q.header("X-ANet-Seq", Span(dec));
        b64url_encode(sig, 64, sigb);
        q.header("X-ANet-Sig", Span(sigb));
        q.r.body = body.data();
        q.r.body_len = body.size();
        s = exchange(q, *pr);
        if (!s.ok()) break;
        if (pr->code() != 200) {
            s = mk(Err::Http);
            s.http = pr->code();
            JsonTop t(2048);
            Span reason;
            uint64_t floor = 0;
            if (t.parse(pr->err()) && t.get("reason", &reason)) copy_str(s.reason, sizeof s.reason, reason);
            if (t.get_u64("floor", &floor) && floor > last_ts) last_ts = floor;
            break;
        }
        if (!pr->complete()) {
            s = mk(Err::Protocol, "poll_answer");
            // Still acknowledge what was handled.
        }
        if (pr->notice().n) take_notice(pr->notice());
        if (more) *more = pr->more();
        poll_after = pr->more() && pr->seen_msgs > pr->n_items ? pr->last_id : 0;
        *handled = pr->handled;
        if (pr->n_items == 0) break;
        // POST /relay/ack with the delivery tokens.
        Buf ab(128 + pr->n_items * 200);
        JsonW a(ab);
        a.obj();
        a.key("items");
        a.arr();
        for (int i = 0; i < pr->n_items; ++i) {
            const AckItem& it = pr->items[i];
            a.obj();
            a.key("id");
            a.num(it.id);
            if (it.with_dack) {
                a.key("handle");
                a.b64(Span(it.handle, 16));
                a.key("dack");
                a.b64(Span(it.dack, kDackLen));
            }
            a.end_obj();
        }
        a.end_arr();
        a.end_obj();
        Collect c(2048);
        signing_key(key_seq, sk);
        Status as = signed_post("ack", "/relay/ack", ab, c, key_seq, sk);
        wipe(sk, sizeof sk);
        if (s.ok() && !as.ok()) s = as;
    } while (false);
    delete pr;
    return s;
}

Status Node::poll(int* handled, bool* more) {
    if (!d_ || !d_->have_id) return mk(Err::NoIdentity);
    int h = 0;
    Status s = d_->poll(&h, more);
    if (handled) *handled = h;
    return s;
}

}  // namespace anetlite
