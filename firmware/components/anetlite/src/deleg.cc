#include "deleg.h"

#include <cstring>

#include "cbor.h"
#include "crypto.h"

namespace anetlite {

static const char kReceiptType[] = "anet.receipt/2";

// ---- task binding ------------------------------------------------------------------------

static void derive(const uint8_t secret[32], const char* ix, const char* what, uint8_t out[32]) {
    HmacSha256 m(secret, 32);
    m.update(Span("anetlite-task/v1"));
    m.update_byte(0);
    m.update(Span(ix));
    m.update_byte(0);
    m.update(Span(what));
    m.final(out);
}

void task_binding(const uint8_t secret[32], const char* self_aid, const char* ix, TaskBinding* b) {
    uint8_t n[32];
    derive(secret, ix, "nonce", n);
    b64url_encode(n, 16, b->nonce);
    derive(secret, ix, "rsalt", b->rsalt);
    derive(secret, ix, "review", b->review_seed);
    ed25519_public(b->review_seed, b->review_key);
    Sha256 h;
    h.update_str("anet-receipt-requester/v2");
    h.update_byte(0);
    h.update_str(self_aid);
    h.update_byte(0);
    h.update(b->rsalt, 32);
    h.final(b->requester_commit);
}

void ix_commit(const char* ix, Span nonce, uint8_t out[32]) {
    Sha256 h;
    h.update_str("anet-receipt-ix/v2");
    h.update_byte(0);
    h.update_str(ix);
    h.update_byte(0);
    h.update(nonce.p, nonce.n);
    h.final(out);
}

// ---- outbound ----------------------------------------------------------------------------

static void context_entry(CborW& w, const char* key, Span value, const char* format, const char* visibility) {
    w.map(visibility ? 4 : 3);
    w.kv_text(1, Span(key));
    w.kv_text(2, value);
    w.kv_text(4, Span(format));
    if (visibility) w.kv_text(5, Span(visibility));
}

bool taskdoc_capability(const char* cap, Span args_json, const TaskBinding& b, Buf& doc) {
    Buf goal(96);
    goal.append(Span("invoke capability "));
    goal.append(Span(cap));
    char rc[48], rk[48];
    b64url_encode(b.requester_commit, 32, rc);
    b64url_encode(b.review_key, 32, rk);
    CborW w(doc);
    w.map(2);
    w.uint(1);
    w.map(1);
    w.kv_uint(1, 1);
    w.uint(4);
    w.array(1);
    w.map(3);
    w.uint(10);  // intent {1 summary, 3 body}
    w.map(2);
    w.kv_text(1, goal.span());
    w.kv_text(3, goal.span());
    w.uint(11);  // requires
    w.array(1);
    w.map(3);
    w.kv_text(1, Span(cap));
    w.kv_text(2, Span("capability"));
    w.kv_text(3, Span("must"));
    w.uint(13);  // contexts
    w.array(4);
    context_entry(w, "args", args_json, "json", nullptr);
    context_entry(w, "anet.nonce", Span(b.nonce), "text", "private");
    context_entry(w, "anet.requester_commit", Span(rc), "text", "private");
    context_entry(w, "anet.review_key", Span(rk), "text", "private");
    return w.ok() && goal.ok();
}

bool aobj_envelope(const char* signer, uint64_t seq, const uint8_t sig[64], Buf& out) {
    CborW w(out);
    w.map(4);
    w.kv_text(1, Span(signer));
    w.kv_uint(2, seq);
    w.uint(3);
    w.integer(-8);
    w.kv_bytes(4, Span(sig, 64));
    return w.ok();
}

static bool raw_cid_of(ByteSource* s, char out[kCidTextLen + 1]) {
    Sha256 h;
    uint8_t buf[256];
    uint64_t n = s->size(), off = 0;
    while (off < n) {
        size_t k = n - off > sizeof buf ? sizeof buf : static_cast<size_t>(n - off);
        if (!s->read(off, buf, k)) return false;
        h.update(buf, k);
        off += k;
    }
    uint8_t d[32];
    h.final(d);
    cid_from_digest(kCodecRaw, d, out);
    return true;
}

static void json_string(Buf& b, const char* s) {
    b.push('"');
    for (; *s; ++s) {
        unsigned char c = static_cast<unsigned char>(*s);
        if (c == '"' || c == '\\') {
            b.push('\\');
            b.push(c);
        } else if (c < 0x20) {
            char e[8];
            static const char hx[] = "0123456789abcdef";
            e[0] = '\\'; e[1] = 'u'; e[2] = '0'; e[3] = '0'; e[4] = hx[c >> 4]; e[5] = hx[c & 15];
            b.append(reinterpret_cast<const uint8_t*>(e), 6);
        } else {
            b.push(c);
        }
    }
    b.push('"');
}

bool DelegateBody::init(const char* cap, Span args_json, const TaskBinding& b, const char* ix, const char* context_id,
                        AttachmentOut* atts, int n, const char* signer, uint64_t seq, const uint8_t sk64[64]) {
    if (n < 0 || n > kMaxAttachments) return false;
    // args, with "$files" naming each attachment.
    Buf args;
    if (n == 0) {
        args.append(args_json);
    } else {
        size_t i = 0;
        while (i < args_json.n && args_json.p[i] != '{') ++i;
        if (i == args_json.n) return false;
        size_t j = i + 1;
        while (j < args_json.n && (args_json.p[j] == ' ' || args_json.p[j] == '\n' || args_json.p[j] == '\t' ||
                                   args_json.p[j] == '\r'))
            ++j;
        bool empty = j < args_json.n && args_json.p[j] == '}';
        args.append(args_json.p, i + 1);
        args.append(Span("\"$files\":["));
        for (int k = 0; k < n; ++k) {
            if (!raw_cid_of(atts[k].src, atts[k].cid)) return false;
            if (k) args.push(',');
            args.append(Span("{\"name\":"));
            json_string(args, atts[k].name);
            args.append(Span(",\"mime\":"));
            json_string(args, atts[k].mime);
            char dec[24];
            u64_to_dec(atts[k].src->size(), dec);
            args.append(Span(",\"size\":"));
            args.append(Span(dec));
            args.append(Span(",\"cid\":\""));
            args.append(Span(atts[k].cid));
            args.append(Span("\"}"));
        }
        args.push(']');
        if (!empty) args.push(',');
        args.append(args_json.p + i + 1, args_json.n - i - 1);
    }
    if (!args.ok()) return false;
    doc_.clear();
    if (!taskdoc_capability(cap, args.span(), b, doc_)) return false;
    uint8_t sig[64];
    ed25519_sign(sk64, doc_.data(), doc_.size(), sig);
    // Head: {1 doc, 2 env, 4 ix[, 5 [ first attachment head ...
    size_t keys = 3 + (n ? 1 : 0) + (context_id && context_id[0] ? 1 : 0);
    for (auto& p : parts_) p.clear();
    seg_.clear();
    CborW h(parts_[0]);
    h.map(keys);
    h.kv_bytes(1, doc_.span());
    h.uint(2);
    if (!aobj_envelope(signer, seq, sig, parts_[0])) return false;
    h.kv_text(4, Span(ix));
    if (n) {
        h.uint(5);
        h.array(static_cast<size_t>(n));
    }
    for (int k = 0; k < n; ++k) {
        CborW a(parts_[k]);
        a.map(5);
        a.kv_text(1, Span(atts[k].name));
        a.kv_text(2, Span(atts[k].mime));
        a.kv_uint(3, atts[k].src->size());
        a.kv_text(4, Span(atts[k].cid));
        a.uint(5);
        a.head(kMajBytes, atts[k].src->size());
    }
    if (context_id && context_id[0]) {
        CborW t(parts_[n]);
        t.kv_text(7, Span(context_id));
    }
    for (int k = 0; k <= n; ++k)
        if (!parts_[k].ok()) return false;
    for (int k = 0; k < n; ++k) {
        seg_.mem(parts_[k].data(), parts_[k].size());
        seg_.src(atts[k].src, 0, atts[k].src->size());
    }
    seg_.mem(parts_[n].data(), parts_[n].size());
    return true;
}

bool chat_text(Span text, const char* msg_id, Buf& out) {
    CborW w(out);
    w.map(3);
    w.kv_text(1, Span("text"));
    w.kv_text(2, text);
    w.kv_text(9, Span(msg_id));
    return w.ok();
}

bool chat_kind(const char* kind, const char* msg_id, Buf& out) {
    CborW w(out);
    w.map(2);
    w.kv_text(1, Span(kind));
    w.kv_text(9, Span(msg_id));
    return w.ok();
}

bool status_msg(const char* state, Span text, uint64_t at, Buf& out) {
    CborW w(out);
    w.map(text.n ? 3 : 2);
    w.kv_text(1, Span(state));
    if (text.n) w.kv_text(2, text);
    w.kv_uint(4, at);
    return w.ok();
}

bool result_resp(const char* status, Span deliverable, Span receipt, Span metadata, Buf& out) {
    CborW w(out);
    w.map(1 + (deliverable.n ? 1 : 0) + (receipt.n ? 1 : 0) + (metadata.n ? 1 : 0));
    w.kv_text(1, Span(status));
    if (deliverable.n) w.kv_bytes(2, deliverable);
    if (receipt.n) w.kv_bytes(3, receipt);
    if (metadata.n) w.kv_bytes(5, metadata);
    return w.ok();
}

bool receipt_body(const ReceiptSpec& r, Buf& out) {
    CborW w(out);
    w.map(8);
    w.kv_text(0, Span(kReceiptType));
    w.kv_bytes(1, Span(r.ix_commit, 32));
    w.kv_bytes(2, Span(r.requester_commit, 32));
    w.kv_bytes(3, Span(r.review_key, 32));
    w.kv_text(4, Span(r.provider));
    w.kv_text(5, Span(r.request_cid));
    w.kv_text(6, Span(r.result_cid));
    w.kv_uint(7, r.completed_day);
    return w.ok();
}

bool receipt_wire(Span body, const char* signer, uint64_t seq, const uint8_t sig[64], Buf& out) {
    CborW w(out);
    w.map(2);
    w.kv_bytes(1, body);
    w.uint(2);
    return aobj_envelope(signer, seq, sig, out) && w.ok();
}

// ---- inbound ----------------------------------------------------------------------------

bool blob_of(Span raw, BlobRef* b) {
    CborR r(raw);
    r.allow_holes(true);
    uint8_t major;
    uint64_t v;
    b->present = true;
    if (!r.peek(&major)) return false;
    if (major == kMajTag) {
        if (!r.head(&major, &v) || v != kHoleTag || !r.uint(&v) || v > 0xffffffffu || !r.at_end()) return false;
        b->hole = true;
        b->hole_no = static_cast<uint32_t>(v);
        return true;
    }
    b->hole = false;
    return r.bytes(&b->inline_bytes) && r.at_end();
}

static bool attachments_read(Span raw, AttachmentIn* out, int* n) {
    CborR r(raw);
    r.allow_holes(true);
    size_t cnt;
    if (!r.array(&cnt) || cnt > static_cast<size_t>(kMaxAttachments)) return false;
    for (size_t i = 0; i < cnt; ++i) {
        Span item;
        if (!r.item(&item)) return false;
        CborMap m;
        if (!m.parse(item, true)) return false;
        static const uint64_t ak[] = {1, 2, 3, 4, 5};
        if (!m.keys_within(ak, 5)) return false;
        AttachmentIn& a = out[i];
        a = AttachmentIn();
        if (!m.get_text(1, &a.name) || !m.get_uint(3, &a.size) || !m.get_text(4, &a.cid)) return false;
        if (m.has(2) && !m.get_text(2, &a.mime)) return false;
        if (const Span* d = m.get(5)) {
            if (!blob_of(*d, &a.data)) return false;
        }
    }
    *n = static_cast<int>(cnt);
    return r.at_end();
}

bool delegate_read(Span skel, DelegateView* v) {
    CborMap m;
    if (!m.parse(skel, true)) return false;
    static const uint64_t dk[] = {1, 2, 4, 5, 7, 8};
    if (!m.keys_within(dk, 6)) return false;
    const Span* doc = m.get(1);
    const Span* env = m.get(2);
    if (!doc || !env || !blob_of(*doc, &v->doc) || v->doc.hole) return false;
    CborMap e;
    int64_t alg;
    if (!e.parse(*env) || !e.get_text(1, &v->env_signer) || !e.get_uint(2, &v->env_seq) || !e.get_int(3, &alg) ||
        alg != -8 || !e.get_bytes(4, &v->env_sig) || v->env_sig.n != 64 || e.has(5))
        return false;
    if (!m.get_text(4, &v->ix) || v->ix.n == 0) return false;
    v->n_atts = 0;
    if (const Span* a = m.get(5)) {
        if (!attachments_read(*a, v->atts, &v->n_atts)) return false;
    }
    if (m.has(7) && !m.get_text(7, &v->context_id)) return false;
    return true;
}

static bool b64_32(Span s, uint8_t out[32]) {
    if (s.n != 43) return false;
    size_t n = 0;
    return b64url_decode(reinterpret_cast<const char*>(s.p), s.n, out, &n) && n == 32;
}

bool taskdoc_read(Span doc, TaskDocView* v) {
    *v = TaskDocView();
    CborMap m;
    if (!m.parse(doc)) return false;
    static const uint64_t tk[] = {1, 2, 3, 4, 7};
    if (!m.keys_within(tk, 5)) return false;
    const Span* tasks = m.get(4);
    if (!tasks) return false;
    CborR r(*tasks);
    size_t cnt;
    Span t0;
    if (!r.array(&cnt) || cnt == 0 || !r.item(&t0)) return false;
    CborMap t;
    if (!t.parse(t0)) return false;
    if (const Span* intent = t.get(10)) {
        CborMap im;
        if (im.parse(*intent)) im.get_text(3, &v->goal);
    }
    if (const Span* req = t.get(11)) {
        CborR rr(*req);
        size_t rn;
        if (!rr.array(&rn)) return false;
        for (size_t i = 0; i < rn; ++i) {
            Span it;
            CborMap q;
            Span id, type, nec;
            if (!rr.item(&it) || !q.parse(it)) return false;
            if (q.get_text(1, &id) && q.get_text(2, &type) && type.eq("capability") && q.get_text(3, &nec) &&
                nec.eq("must") && v->capability.n == 0)
                v->capability = id;
        }
    }
    int found = 0;
    bool bad = false;
    if (const Span* ctx = t.get(13)) {
        CborR cr(*ctx);
        size_t cn;
        if (!cr.array(&cn)) return false;
        for (size_t i = 0; i < cn; ++i) {
            Span it;
            CborMap c;
            Span key, val, fmt, vis;
            if (!cr.item(&it) || !c.parse(it) || !c.get_text(1, &key)) return false;
            c.get_text(2, &val);
            bool binding = key.eq("anet.nonce") || key.eq("anet.requester_commit") || key.eq("anet.review_key");
            if (key.eq("args")) v->args = val;
            if (!binding) continue;
            if (!c.get_text(5, &vis) || !vis.eq("private") || c.has(3) || (c.get_text(4, &fmt) && !fmt.eq("text")))
                bad = true;
            if (key.eq("anet.nonce")) {
                if (v->nonce.n) bad = true;
                v->nonce = val;
                if (val.n == 0 || memchr(val.p, 0, val.n)) bad = true;
                found |= 1;
            } else if (key.eq("anet.requester_commit")) {
                if (found & 2) bad = true;
                if (!b64_32(val, v->requester_commit)) bad = true;
                found |= 2;
            } else {
                if (found & 4) bad = true;
                if (!b64_32(val, v->review_key)) bad = true;
                found |= 4;
            }
        }
    }
    v->bound = found == 7 && !bad;
    return true;
}

bool taskdoc_preimage(Span doc, Buf& out) {
    CborMap m;
    if (!m.parse(doc)) return false;
    const Span* ver = m.get(1);
    const Span* tasks = m.get(4);
    if (!ver || !tasks) return false;
    CborMap vm;
    uint64_t major;
    if (!vm.parse(*ver) || !vm.get_uint(1, &major)) return false;
    const Span* links = m.get(3);
    CborW w(out);
    w.map(links ? 3 : 2);
    w.uint(1);
    w.map(1);
    w.kv_uint(1, major);
    if (links) {
        w.uint(3);
        w.raw(*links);
    }
    w.uint(4);
    w.raw(*tasks);
    return w.ok();
}

bool chat_read(Span skel, ChatView* v) {
    *v = ChatView();
    CborMap m;
    if (!m.parse(skel, true)) return false;
    static const uint64_t ck[] = {1, 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 13};
    if (!m.keys_within(ck, 12) || !m.get_text(1, &v->kind)) return false;
    if (m.has(2) && !m.get_text(2, &v->body)) return false;
    if (m.has(9) && !m.get_text(9, &v->msg_id)) return false;
    if (const Span* a = m.get(3)) {
        if (!attachments_read(*a, v->atts, &v->n_atts)) return false;
    }
    return true;
}

bool status_read(Span skel, StatusView* v) {
    *v = StatusView();
    CborMap m;
    if (!m.parse(skel)) return false;
    static const uint64_t sk[] = {1, 2, 3, 4};
    if (!m.keys_within(sk, 4) || !m.get_text(1, &v->state) || !m.get_uint(4, &v->at)) return false;
    if (m.has(2) && !m.get_text(2, &v->text)) return false;
    return true;
}

bool result_read(Span skel, ResultView* v) {
    *v = ResultView();
    CborMap m;
    if (!m.parse(skel, true)) return false;
    static const uint64_t rk[] = {1, 2, 3, 5, 6};
    if (!m.keys_within(rk, 5) || !m.get_text(1, &v->status)) return false;
    if (!v->status.eq("done") && !v->status.eq("failed")) return false;
    if (const Span* d = m.get(2)) {
        if (!blob_of(*d, &v->deliverable)) return false;
    }
    if (m.has(3) && !m.get_bytes(3, &v->receipt)) return false;
    if (m.has(5) && !m.get_bytes(5, &v->metadata)) return false;
    if (const Span* r = m.get(6)) {
        CborMap rm;
        if (!rm.parse(*r, true) || !rm.get_text(1, &v->reply_kind)) return false;
        rm.get_text(2, &v->reply_body);
        v->has_reply = true;
    }
    return true;
}

bool receipt_check(Span wire, const KelInfo& kel, const char* provider, const char* ix, const TaskBinding& b,
                   const char* request_cid, const char* result_cid, uint64_t at) {
    CborMap w;
    Span body;
    if (!w.parse(wire) || w.count() != 2 || !w.get_bytes(1, &body)) return false;
    const Span* env = w.get(2);
    CborMap e;
    Span signer, sig;
    uint64_t seq;
    int64_t alg;
    if (!env || !e.parse(*env) || !e.get_text(1, &signer) || !e.get_uint(2, &seq) || !e.get_int(3, &alg) || alg != -8 ||
        !e.get_bytes(4, &sig) || sig.n != 64 || e.has(5))
        return false;
    CborMap m;
    if (!m.parse(body) || m.count() != 8) return false;
    Span t, ixc, rc, rk, prov, req, res;
    uint64_t day;
    if (!m.get_text(0, &t) || !t.eq(kReceiptType) || !m.get_bytes(1, &ixc) || !m.get_bytes(2, &rc) ||
        !m.get_bytes(3, &rk) || !m.get_text(4, &prov) || !m.get_text(5, &req) || !m.get_text(6, &res) ||
        !m.get_uint(7, &day))
        return false;
    uint8_t want[32];
    ix_commit(ix, Span(b.nonce), want);
    if (ixc.n != 32 || memcmp(ixc.p, want, 32) != 0) return false;
    if (rc.n != 32 || memcmp(rc.p, b.requester_commit, 32) != 0) return false;
    if (rk.n != 32 || memcmp(rk.p, b.review_key, 32) != 0) return false;
    if (!prov.eq(provider) || !signer.eq(provider) || !req.eq(request_cid) || !res.eq(result_cid)) return false;
    return kel_verify_object(kel, seq, at, body, sig.p);
}

}  // namespace anetlite
