// Sealing: the pull readers and Sealer.
#include <cstring>

#include "cbor.h"
#include "seal.h"

namespace anetlite {

const char kTypeDelegate[] = "anet.delegate/1";
const char kTypeMessage[] = "anet.message/1";
const char kTypeStatus[] = "anet.status/1";
const char kTypeResult[] = "anet.result/1";
const char kTypePeerCred[] = "anet.peercred/1";

static const char kSealLabel[] = "anet-seal/v2";
static const char kIxLabel[] = "anet-ix/v2";
static const char kSigLabel[] = "anet-relay-sig/v2";
static const char kDackExporter[] = "anet-dack/v1";

bool MemSource::read(uint64_t offset, uint8_t* buf, size_t n) {
    if (offset > n_ || n > n_ - offset) return false;
    memcpy(buf, p_ + offset, n);
    return true;
}

void enc_kid(const uint8_t pub[32], uint8_t kid[16]) {
    Sha256 h;
    h.update_str("anet-enc-kid/v1");
    h.update_byte(kSuiteX25519);
    h.update(pub, 32);
    uint8_t d[32];
    h.final(d);
    memcpy(kid, d, 16);
}

bool hpke_info(const char* label, const char* to, const uint8_t kid[16], Buf& out) {
    out.clear();
    CborW w(out);
    w.map(4);
    w.kv_text(1, Span(label));
    w.kv_text(2, Span(to));
    w.kv_uint(3, kSuiteX25519);
    w.kv_bytes(4, Span(kid, 16));
    return w.ok();
}

size_t padme(size_t n) {
    if (n < 2) return n;
    int e = 63 - __builtin_clzll(static_cast<unsigned long long>(n));  // floor(log2 n)
    int s = 64 - __builtin_clzll(static_cast<unsigned long long>(e));  // floor(log2 e) + 1
    size_t mask = (size_t(1) << (e - s)) - 1;
    return (n + mask) & ~mask;
}

static bool pad_len_for(size_t d, size_t* out) {
    static const size_t hs[] = {1, 2, 3, 5, 9};
    for (size_t h : hs) {
        if (d + 1 < h) continue;
        size_t n = d - (h - 1);
        if (cbor_head_len(n) == h) { *out = n; return true; }
    }
    return false;
}

// ---- SegList -------------------------------------------------------------------------

bool SegList::mem(const uint8_t* p, size_t n) {
    if (n == 0) return true;
    if (n_ == kMax) return false;
    seg_[n_++] = Seg{0, p, nullptr, nullptr, 0, n};
    total_ += n;
    return true;
}
bool SegList::zeros(size_t n) {
    if (n == 0) return true;
    if (n_ == kMax) return false;
    seg_[n_++] = Seg{1, nullptr, nullptr, nullptr, 0, n};
    total_ += n;
    return true;
}
bool SegList::src(ByteSource* s, uint64_t off, uint64_t n) {
    if (n == 0) return true;
    if (n_ == kMax) return false;
    seg_[n_++] = Seg{2, nullptr, s, nullptr, off, n};
    total_ += n;
    return true;
}
bool SegList::sub(Pull* p) {
    if (n_ == kMax) return false;
    seg_[n_++] = Seg{3, nullptr, nullptr, p, 0, p->length()};
    total_ += p->length();
    return true;
}

void SegList::rewind() {
    cur_ = 0;
    pos_ = 0;
    fail_ = false;
    for (int i = 0; i < n_; ++i)
        if (seg_[i].kind == 3) seg_[i].sub->rewind();
}

size_t SegList::read(uint8_t* out, size_t n) {
    size_t done = 0;
    while (done < n && cur_ < n_ && !fail_) {
        Seg& s = seg_[cur_];
        uint64_t left = s.len - pos_;
        size_t take = n - done;
        if (take > left) take = static_cast<size_t>(left);
        switch (s.kind) {
            case 0: memcpy(out + done, s.p + pos_, take); break;
            case 1: memset(out + done, 0, take); break;
            case 2:
                if (!s.s->read(s.off + pos_, out + done, take)) { fail_ = true; return done; }
                break;
            case 3: {
                size_t got = 0;
                while (got < take) {
                    size_t k = s.sub->read(out + done + got, take - got);
                    if (k == 0) break;
                    got += k;
                }
                if (got != take) { fail_ = true; return done; }
                break;
            }
        }
        done += take;
        pos_ += take;
        if (pos_ == s.len) { ++cur_; pos_ = 0; }
    }
    return done;
}

// ---- AeadPull ------------------------------------------------------------------------

void AeadPull::init(Pull* inner, const uint8_t key[32], const uint8_t nonce[12]) {
    inner_ = inner;
    memcpy(key_, key, 32);
    memcpy(nonce_, nonce, 12);
    rewind();
}

void AeadPull::rewind() {
    inner_->rewind();
    c_.start(key_, nonce_, nullptr, 0);
    pos_ = 0;
}

size_t AeadPull::read(uint8_t* out, size_t n) {
    uint64_t body = inner_->length();
    size_t done = 0;
    while (done < n) {
        if (pos_ < body) {
            uint64_t left = body - pos_;
            size_t want = n - done;
            if (want > left) want = static_cast<size_t>(left);
            size_t k = inner_->read(out + done, want);
            if (k == 0) return done;
            c_.encrypt(out + done, out + done, k);
            pos_ += k;
            done += k;
            if (pos_ == body) c_.tag(tag_);
        } else if (pos_ < body + 16) {
            if (body == 0 && pos_ == 0) c_.tag(tag_);
            size_t take = static_cast<size_t>(body + 16 - pos_);
            if (take > n - done) take = n - done;
            memcpy(out + done, tag_ + (pos_ - body), take);
            pos_ += take;
            done += take;
        } else {
            break;
        }
    }
    return done;
}

// ---- Sealer -----------------------------------------------------------------------------

namespace {

// The signature preimage v2 of a message this node seals.
class SealPre : public MsgWriter {
public:
    Span head_fields, tail_fields;  // inner fields 1..8 and 10..15, as encoded
    size_t count = 0;               // entries of the preimage map
    uint8_t digest[32];
    const uint8_t* enc = nullptr;
    const uint8_t* kid = nullptr;
    const uint8_t* ikid = nullptr;
    const uint8_t* enc2 = nullptr;
    void write(Sha512& h) const override {
        uint8_t b[64];
        size_t n = cbor_head(kMajMap, count, b);
        n += cbor_head(kMajUint, 0, b + n);
        n += cbor_head(kMajText, strlen(kSigLabel), b + n);
        h.update(b, n);
        h.update(kSigLabel, strlen(kSigLabel));
        h.update(head_fields.p, head_fields.n);
        n = cbor_head(kMajUint, 9, b);
        n += cbor_head(kMajBytes, 32, b + n);
        h.update(b, n);
        h.update(digest, 32);
        h.update(tail_fields.p, tail_fields.n);
        n = cbor_head(kMajUint, 30, b);
        n += cbor_head(kMajBytes, 32, b + n);
        h.update(b, n);
        h.update(enc, 32);
        n = cbor_head(kMajUint, 31, b);
        n += cbor_head(kMajBytes, 16, b + n);
        h.update(b, n);
        h.update(kid, 16);
        n = cbor_head(kMajUint, 32, b);
        n += cbor_head(kMajUint, kSuiteX25519, b + n);
        n += cbor_head(kMajUint, 33, b + n);
        h.update(b, n);
        if (ikid) {
            n = cbor_head(kMajBytes, 16, b);
            h.update(b, n);
            h.update(ikid, 16);
            n = cbor_head(kMajUint, 34, b);
            n += cbor_head(kMajBytes, 32, b + n);
            h.update(b, n);
            h.update(enc2, 32);
        } else {
            b[0] = 0xf6;
            n = 1 + cbor_head(kMajUint, 34, b + 1);
            b[n++] = 0xf6;
            h.update(b, n);
        }
    }
};

}  // namespace

Sealer::~Sealer() {
    c1_.clear();
    c2_.clear();
    wipe(ack_, sizeof ack_);
}

bool Sealer::init(const InnerSpec& in, Pull* body, const uint8_t recipient_pub[32], const uint8_t* peer_rk,
                  const uint8_t skE[32], const uint8_t skE2[32], uint64_t outer_exp, PreimageSigner& signer) {
    if (!in.from || !in.to || !in.type || !in.ix || in.ts == 0 || in.exp < in.ts || in.exp - in.ts > kMaxMessageLifetimeMs)
        return fail("invalid inner");
    if (outer_exp && outer_exp != in.exp) return fail("outer exp");
    bool bare = in.kel.n == 0;
    if (!bare && (in.notice.n == 0 || in.keys.n == 0)) return fail("kel, notice and keys go together");
    exp_ = outer_exp;

    // Layer-1 context; the kid of the recipient key.
    uint8_t kid[16], enc[32];
    enc_kid(recipient_pub, kid);
    Buf info;
    if (!hpke_info(kSealLabel, in.to, kid, info)) return fail("oom");
    if (!hpke_setup_sender(recipient_pub, skE, info.span(), enc, &c1_)) return fail("recipient key");
    hpke_export(c1_, Span(kDackExporter), ack_, 32);
    // Layer-2 context.
    uint8_t ikid[16], enc2[32];
    two_ = peer_rk != nullptr;
    if (two_) {
        enc_kid(peer_rk, ikid);
        if (!hpke_info(kIxLabel, in.to, ikid, info)) return fail("oom");
        if (!hpke_setup_sender(peer_rk, skE2, info.span(), enc2, &c2_)) return fail("peer rk");
    }

    // Body digest: one pass over the body.
    SealPre pre;
    {
        Sha256 h;
        body->rewind();
        uint8_t chunk[256];
        uint64_t got = 0;
        for (;;) {
            size_t k = body->read(chunk, sizeof chunk);
            if (k == 0) break;
            h.update(chunk, k);
            got += k;
        }
        if (body->failed() || got != body->length()) return fail("body source");
        h.final(pre.digest);
        body->rewind();
    }

    // Inner head: map head, keys 1..8, key 9 and the body's head.
    size_t count = 9 + (bare ? 0 : 3) + (in.grant.n ? 1 : 0) + (in.rk ? 1 : 0) + 1;
    inner_head_.clear();
    CborW w(inner_head_);
    w.map(count);
    size_t hf0 = inner_head_.size();
    w.kv_text(1, Span(in.from));
    w.kv_uint(2, in.seq);
    w.kv_text(3, Span(in.to));
    w.kv_text(4, Span(in.type));
    w.kv_text(5, Span(in.ix));
    w.kv_bytes(6, Span(in.mid, 16));
    w.kv_uint(7, in.ts);
    w.kv_uint(8, in.exp);
    size_t hf1 = inner_head_.size();
    w.uint(9);
    w.head(kMajBytes, body->length());
    // Inner tail: keys 10..15, then 20.
    inner_tail_.clear();
    CborW t(inner_tail_);
    if (!bare) {
        t.kv_bytes(10, in.kel);
        t.uint(11);
        t.array(1);
        t.bytes(in.notice);
        t.kv_bytes(12, in.keys);
    }
    if (in.grant.n) {
        t.uint(14);
        t.raw(in.grant);
    }
    if (in.rk) {
        t.uint(15);
        t.map(2);
        t.kv_uint(1, kSuiteX25519);
        t.kv_bytes(2, Span(in.rk, 32));
    }
    size_t tf1 = inner_tail_.size();
    if (!inner_head_.ok() || !inner_tail_.ok()) return fail("oom");

    pre.head_fields = Span(inner_head_.data() + hf0, hf1 - hf0);
    pre.tail_fields = Span(inner_tail_.data(), tf1);
    pre.count = (count - 1) + 6;
    pre.enc = enc;
    pre.kid = kid;
    pre.ikid = two_ ? ikid : nullptr;
    pre.enc2 = two_ ? enc2 : nullptr;
    uint8_t sig[64];
    signer.sign(pre, sig);
    t.uint(20);
    t.bytes(sig, 64);
    if (!inner_tail_.ok()) return fail("oom");

    inner_.clear();
    inner_.mem(inner_head_.data(), inner_head_.size());
    inner_.sub(body);
    inner_.mem(inner_tail_.data(), inner_tail_.size());

    // The Wrap: [1 ikid, 2 enc2,] 3 body, 21 pad.
    Pull* wbody = &inner_;
    if (two_) {
        aead2_.init(&inner_, c2_.key, c2_.nonce);
        wbody = &aead2_;
    }
    uint64_t wlen = wbody->length();
    wrap_head_.clear();
    CborW wh(wrap_head_);
    wh.map(two_ ? 4 : 2);
    if (two_) {
        wh.kv_bytes(1, Span(ikid, 16));
        wh.kv_bytes(2, Span(enc2, 32));
    }
    wh.uint(3);
    wh.head(kMajBytes, wlen);
    // Padding: base = the Wrap with an empty pad.
    // Key 21 (one byte, 21 < 24) and an empty byte string (one byte).
    size_t base = wrap_head_.size() + static_cast<size_t>(wlen) + 2;
    size_t target = padme(base), padn = 0;
    while (!pad_len_for(target - base, &padn)) target = padme(target + 1);
    pad_ = padn;
    wrap_tail_.clear();
    CborW wt(wrap_tail_);
    wt.uint(21);
    wt.head(kMajBytes, padn);
    if (!wrap_head_.ok() || !wrap_tail_.ok()) return fail("oom");
    wrap_.clear();
    wrap_.mem(wrap_head_.data(), wrap_head_.size());
    wrap_.sub(wbody);
    wrap_.mem(wrap_tail_.data(), wrap_tail_.size());
    wrap_.zeros(padn);
    if (wrap_.length() != target) return fail("padding");

    aead1_.init(&wrap_, c1_.key, c1_.nonce);

    // Outer without the map head: keys 1..6 (6 with the ct's head).
    outer_head_.clear();
    CborW oh(outer_head_);
    oh.kv_uint(1, 2);
    oh.kv_text(2, Span(in.to));
    oh.kv_uint(3, kSuiteX25519);
    oh.kv_bytes(4, Span(kid, 16));
    oh.kv_bytes(5, Span(enc, 32));
    oh.uint(6);
    oh.head(kMajBytes, aead1_.length());
    if (!outer_head_.ok()) return fail("oom");
    return set_access(Span());
}

bool Sealer::set_access(Span access) {
    // Outer layout: map head | keys 1..6 | ct | [7 access] | [8 exp].
    outer_tail_.clear();
    CborW t(outer_tail_);
    size_t n = 6;
    if (access.n) {
        t.uint(7);
        t.raw(access);
        ++n;
    }
    if (exp_) {
        t.kv_uint(8, exp_);
        ++n;
    }
    access_.clear();
    CborW mh(access_);  // holds the map head
    mh.map(n);
    if (!outer_tail_.ok() || !access_.ok()) return fail("oom");
    outer_.clear();
    outer_.mem(access_.data(), access_.size());
    outer_.mem(outer_head_.data(), outer_head_.size());
    outer_.sub(&aead1_);
    outer_.mem(outer_tail_.data(), outer_tail_.size());
    outer_.rewind();
    total_ = outer_.length();
    return true;
}

bool Sealer::env_digest(uint8_t out[32]) {
    Sha256 h;
    h.update("anet-env/v2", 11);
    h.update_byte(0);
    uint8_t b[16];
    h.update(b, cbor_head(kMajMap, exp_ ? 7 : 6, b));
    h.update(outer_head_.data(), outer_head_.size());
    aead1_.rewind();
    uint8_t chunk[256];
    uint64_t got = 0;
    for (;;) {
        size_t k = aead1_.read(chunk, sizeof chunk);
        if (k == 0) break;
        h.update(chunk, k);
        got += k;
    }
    if (aead1_.failed() || got != aead1_.length()) return fail("body source");
    if (exp_) {
        size_t n = cbor_head(kMajUint, 8, b);
        n += cbor_head(kMajUint, exp_, b + n);
        h.update(b, n);
    }
    h.final(out);
    outer_.rewind();
    return true;
}

}  // namespace anetlite
