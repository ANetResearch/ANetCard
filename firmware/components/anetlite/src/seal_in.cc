// Opening: a push decoder for the outer envelope, the Wrap and the inner
// message, with both HPKE layers decrypted as the bytes arrive.
#include <cstring>
#include <initializer_list>

#include "cbor.h"
#include "seal.h"

namespace anetlite {

static const char kSealLabel[] = "anet-seal/v2";
static const char kIxLabel[] = "anet-ix/v2";
// Containers a value under inner key 14 or 64 and above may nest: ANetCore's
// decoder allows 32 levels, the first of them the inner map.
static const int kInnerGenericDepth = 31;
static const char kSigLabel[] = "anet-relay-sig/v2";
static const char kDackExporter[] = "anet-dack/v1";

Opener::Opener(const char* self_aid, OpenerKeys& keys, OpenerClient& client, size_t inner_cap)
    : self_(self_aid), keys_(keys), client_(client), outer_p_(*this, 1024), wrap_p_(*this, 160),
      inner_p_(*this, inner_cap), pre_(*this) {
    to_[0] = 0;
    key_ix_[0] = 0;
    key_peer_[0] = 0;
}

Opener::~Opener() {
    c1_.clear();
    wipe(ack_, sizeof ack_);
}

bool Opener::feed(const uint8_t* p, size_t n) {
    if (failed_) return false;
    level_ = 0;
    if (!outer_p_.feed(p, n)) {
        if (!failed_) fail(outer_p_.error() ? "bad-outer" : "bad-outer");
        return false;
    }
    return true;
}

StrAction Opener::on_string(const CborPath* path, int depth, uint8_t major, uint64_t len) {
    if (depth != 1) return StrAction::Buffer;
    uint64_t key = path[0].key;
    switch (level_) {
        case 0:
            if (key == 6) {
                ct1_len_ = len;
                ct1_pos_ = 0;
                if (major != kMajBytes || len < 16 || !start_layer1()) {
                    if (!failed_) fail("bad-outer");
                    return StrAction::Skip;  // the parser fails on the callback's false below
                }
                return StrAction::Stream;
            }
            return key >= 64 ? StrAction::Skip : StrAction::Buffer;
        case 1:
            if (key == 3) {
                if (major != kMajBytes) { fail("bad-wrap"); return StrAction::Skip; }
                has_wbody_ = true;
                if (has_ikid_ != has_enc2_) { fail("bad-wrap"); return StrAction::Skip; }
                if (has_ikid_) {
                    ct2_len_ = len;
                    ct2_pos_ = 0;
                    if (len < 16 || !start_layer2()) return StrAction::Skip;
                }
                return StrAction::Stream;
            }
            if (key == 21) {
                has_pad_ = true;
                return StrAction::Stream;  // checked for zeros
            }
            return key >= 64 ? StrAction::Skip : StrAction::Buffer;
        case 2:
            if (key == 9) {
                if (major != kMajBytes) { fail("bad-inner"); return StrAction::Skip; }
                iv_.body_len = len;
                body_started_ = true;
                // The type (key 4) precedes the body.
                Span type;
                for (int i = 0; i < nf_; ++i) {
                    if (fields_[i].key == 4) {
                        CborR r(Span(inner_p_.skeleton().data() + fields_[i].start, fields_[i].end - fields_[i].start));
                        r.text(&type);
                    }
                }
                if (!client_.body_begin(type, len)) { fail("body-refused"); return StrAction::Skip; }
                return StrAction::Stream;
            }
            return StrAction::Buffer;
    }
    return StrAction::Buffer;
}

bool Opener::on_stream(const CborPath* path, int depth, const uint8_t* p, size_t n) {
    if (failed_) return false;
    uint64_t key = path[0].key;
    switch (level_) {
        case 0:
            return key == 6 ? ct1_bytes(p, n) : true;
        case 1:
            if (key == 3) return wrap_body_bytes(p, n);
            if (key == 21) {
                for (size_t i = 0; i < n; ++i)
                    if (p[i]) pad_ok_ = false;
            }
            return true;
        case 2:
            if (key == 9) {
                body_hash_.update(p, n);
                if (!client_.body_bytes(p, n)) return fail("body-refused");
            }
            return true;
    }
    return true;
}

bool Opener::on_stream_end(const CborPath* path, int depth) {
    if (failed_) return false;
    uint64_t key = path[0].key;
    if (level_ == 0 && key == 6) {
        if (!tag1_ok_) return fail("decrypt-failed");
    } else if (level_ == 1 && key == 3 && two_) {
        if (!tag2_ok_) return fail("decrypt-failed");
    } else if (level_ == 2 && key == 9) {
        body_hash_.final(iv_.body_digest);
        body_done_ = true;
        if (!client_.body_end()) return fail("body-refused");
    }
    return true;
}

bool Opener::on_item(const CborPath* path, int depth, size_t start, size_t end) {
    if (failed_) return false;
    if (depth != 1) return true;
    uint64_t key = path[0].key;
    switch (level_) {
        case 0: {
            const Buf& sk = outer_p_.skeleton();
            return outer_value(key, Span(sk.data() + start, end - start));
        }
        case 1: {
            const Buf& sk = wrap_p_.skeleton();
            return wrap_value(key, Span(sk.data() + start, end - start));
        }
        case 2:
            if (key == 0 || (key >= 13 && key < 64 && key != 14 && key != 15 && key != 20)) return fail("unknown-critical-field");
            if (nf_ == static_cast<int>(sizeof fields_ / sizeof fields_[0])) return fail("bad-inner");
            if (key == 9 && !body_started_) {
                // An empty body (a zero-length byte string, as ANetCore seals a
                // grant-only message) is never streamed: the push parser
                // reports it only as this item. Any other unstreamed key 9 is
                // not a byte string.
                if (end - start != 1 || inner_p_.skeleton().data()[start] != (kMajBytes << 5)) return fail("bad-inner");
                Span type;
                inner_text(4, &type);  // key 4 precedes key 9
                iv_.body_len = 0;
                body_started_ = true;
                if (!client_.body_begin(type, 0)) return fail("body-refused");
                body_hash_.final(iv_.body_digest);  // SHA-256 of no bytes
                body_done_ = true;
                if (!client_.body_end()) return fail("body-refused");
            }
            // The grant and the keys of 64 and above are kept as received
            // (raw_value): ANetCore's rule for a generic value, the inner map
            // being the first of the decoder's 32 levels. A grant that is no
            // valid Grant is ignored later (CORE-K4), not refused here.
            if ((key == 14 || key >= 64) &&
                !cbor_generic_ok(Span(inner_p_.skeleton().data() + start, end - start), kInnerGenericDepth))
                return fail("bad-inner");
            fields_[nf_++] = Field{key, static_cast<uint32_t>(start), static_cast<uint32_t>(end)};
            return true;
    }
    return true;
}

bool Opener::raw_value(const CborPath* path, int depth) {
    return level_ == 2 && depth == 1 && (path[0].key == 14 || path[0].key >= 64);
}

bool Opener::outer_value(uint64_t key, Span raw) {
    CborR r(raw);
    switch (key) {
        case 1: {
            uint64_t v;
            if (!r.uint(&v)) return fail("bad-outer");
            if (v != 2) return fail("bad-version");
            has_v_ = true;
            return true;
        }
        case 2: {
            Span t;
            if (!r.text(&t) || t.n == 0 || t.n >= sizeof to_) return fail("bad-outer");
            memcpy(to_, t.p, t.n);
            to_[t.n] = 0;
            if (strcmp(to_, self_) != 0) return fail("wrong-recipient");
            has_to_ = true;
            return true;
        }
        case 3:
            if (!r.uint(&suite_)) return fail("bad-outer");
            if (suite_ != kSuiteX25519) return fail("unknown-suite");
            has_suite_ = true;
            return true;
        case 4: {
            Span k;
            if (!r.bytes(&k) || k.n != 16) return fail("bad-outer");
            memcpy(kid_, k.p, 16);
            has_kid_ = true;
            return true;
        }
        case 5: {
            Span e;
            if (!r.bytes(&e) || e.n != 32) return fail("bad-outer");
            memcpy(enc_, e.p, 32);
            has_enc_ = true;
            return true;
        }
        case 6:
            return true;
        case 7: {
            // Structure only; the credential was checked by the hub.
            CborMap m;
            uint64_t kind;
            if (!m.parse(raw) || !m.get_uint(1, &kind) || kind > 1) return fail("access-invalid");
            has_access_ = true;
            return true;
        }
        case 8:
            if (!r.uint(&exp_)) return fail("bad-outer");
            has_exp_ = true;
            return true;
        default:
            if (key < 64) return fail("unknown-critical-field");
            return true;
    }
}

bool Opener::start_layer1() {
    if (!has_v_ || !has_to_ || !has_suite_ || !has_kid_ || !has_enc_) return fail("bad-outer");
    uint8_t sk[32];
    if (!keys_.epoch_key(kid_, sk)) return fail("sealed-to-unknown-key");
    Buf info;
    if (!hpke_info(kSealLabel, to_, kid_, info)) return fail("internal-error");
    bool ok = hpke_setup_recipient(enc_, sk, info.span(), &c1_);
    wipe(sk, sizeof sk);
    if (!ok) return fail("decrypt-failed");
    hpke_export(c1_, Span(kDackExporter), ack_, 32);
    have_ack_ = true;
    a1_.start(c1_.key, c1_.nonce, nullptr, 0);
    return true;
}

bool Opener::ct1_bytes(const uint8_t* p, size_t n) {
    uint64_t body = ct1_len_ - 16;
    uint8_t buf[256];
    while (n) {
        if (ct1_pos_ < body) {
            size_t take = n;
            if (take > body - ct1_pos_) take = static_cast<size_t>(body - ct1_pos_);
            if (take > sizeof buf) take = sizeof buf;
            a1_.decrypt(p, buf, take);
            ct1_pos_ += take;
            p += take;
            n -= take;
            int saved = level_;
            level_ = 1;
            bool ok = wrap_p_.feed(buf, take);
            level_ = saved;
            if (!ok) return failed_ ? false : fail("bad-wrap");
        } else {
            size_t take = static_cast<size_t>(ct1_len_ - ct1_pos_);
            if (take > n) take = n;
            memcpy(tag1_ + (ct1_pos_ - body), p, take);
            ct1_pos_ += take;
            p += take;
            n -= take;
            if (ct1_pos_ == ct1_len_) tag1_ok_ = a1_.verify(tag1_);
        }
    }
    return true;
}

bool Opener::wrap_value(uint64_t key, Span raw) {
    CborR r(raw);
    Span b;
    switch (key) {
        case 1:
            if (!r.bytes(&b) || b.n != 16) return fail("bad-wrap");
            memcpy(ikid_, b.p, 16);
            has_ikid_ = true;
            return true;
        case 2:
            if (!r.bytes(&b) || b.n != 32) return fail("bad-wrap");
            memcpy(enc2_, b.p, 32);
            has_enc2_ = true;
            return true;
        case 3:
            return true;
        case 21:
            // A non-empty pad was streamed (on_string set has_pad_). An empty
            // one, which the sender writes when the Wrap already has a Padme
            // length, is never streamed: the push parser reports a
            // zero-length string only as this item.
            if (r.bytes(&b) && b.n == 0) has_pad_ = true;
            return true;
        default:
            if (key < 64) return fail("bad-wrap");
            return true;
    }
}

bool Opener::start_layer2() {
    uint8_t sk[32];
    if (!keys_.ix_key(ikid_, sk, key_ix_, sizeof key_ix_, key_peer_, sizeof key_peer_))
        return fail("sealed-to-closed-interaction");
    Buf info;
    if (!hpke_info(kIxLabel, to_, ikid_, info)) return fail("internal-error");
    HpkeCtx c2;
    bool ok = hpke_setup_recipient(enc2_, sk, info.span(), &c2);
    wipe(sk, sizeof sk);
    if (!ok) return fail("decrypt-failed");
    a2_.start(c2.key, c2.nonce, nullptr, 0);
    c2.clear();
    two_ = true;
    return true;
}

bool Opener::wrap_body_bytes(const uint8_t* p, size_t n) {
    if (!two_) return inner_bytes(p, n);
    uint64_t body = ct2_len_ - 16;
    uint8_t buf[256];
    while (n) {
        if (ct2_pos_ < body) {
            size_t take = n;
            if (take > body - ct2_pos_) take = static_cast<size_t>(body - ct2_pos_);
            if (take > sizeof buf) take = sizeof buf;
            a2_.decrypt(p, buf, take);
            ct2_pos_ += take;
            p += take;
            n -= take;
            if (!inner_bytes(buf, take)) return false;
        } else {
            size_t take = static_cast<size_t>(ct2_len_ - ct2_pos_);
            if (take > n) take = n;
            memcpy(tag2_ + (ct2_pos_ - body), p, take);
            ct2_pos_ += take;
            p += take;
            n -= take;
            if (ct2_pos_ == ct2_len_) tag2_ok_ = a2_.verify(tag2_);
        }
    }
    return true;
}

bool Opener::inner_bytes(const uint8_t* p, size_t n) {
    int saved = level_;
    level_ = 2;
    bool ok = inner_p_.feed(p, n);
    level_ = saved;
    if (!ok) return failed_ ? false : fail("bad-inner");
    return true;
}

bool Opener::finish() {
    if (failed_) return false;
    if (!outer_p_.done()) return fail("bad-outer");
    if (!has_access_) return fail("access-invalid");
    if (!tag1_ok_) return fail("decrypt-failed");
    if (!wrap_p_.done() || !has_wbody_ || !has_pad_ || !pad_ok_) return fail("bad-wrap");
    if (two_ && !tag2_ok_) return fail("decrypt-failed");
    if (!inner_p_.done() || !body_done_) return fail("bad-inner");
    const Buf& sk = inner_p_.skeleton();
    bool has[64] = {false};
    for (int i = 0; i < nf_; ++i) {
        const Field& f = fields_[i];
        Span raw(sk.data() + f.start, f.end - f.start);
        CborR r(raw);
        bool ok = true;
        if (f.key < 64) has[f.key] = true;
        switch (f.key) {
            case 1: ok = r.text(&iv_.from); break;
            case 2: ok = r.uint(&iv_.seq); break;
            case 3: ok = r.text(&iv_.to); break;
            case 4: ok = r.text(&iv_.type); break;
            case 5: ok = r.text(&iv_.ix); break;
            case 6: ok = r.bytes(&iv_.mid) && iv_.mid.n == 16; break;
            case 7: ok = r.uint(&iv_.ts); break;
            case 8: ok = r.uint(&iv_.exp); break;
            case 9: break;
            case 10: ok = r.bytes(&iv_.kel); break;
            case 11: {
                size_t cnt;
                ok = r.array(&cnt) && cnt == 1 && r.bytes(&iv_.notice) && iv_.notice.n <= 1024;
                break;
            }
            case 12: ok = r.bytes(&iv_.keys); break;
            case 14: iv_.grant = raw; break;  // any generic value (CORE-K4)
            case 15: {
                CborMap m;
                uint64_t suite;
                Span pub;
                ok = m.parse(raw) && m.count() == 2 && m.get_uint(1, &suite) && suite == kSuiteX25519 &&
                     m.get_bytes(2, &pub) && pub.n == 32;
                if (ok) {
                    memcpy(iv_.rk_pub, pub.p, 32);
                    iv_.has_rk = true;
                    iv_.rk_raw = raw;
                } else {
                    return fail("bad-rk");
                }
                break;
            }
            case 20: ok = r.bytes(&iv_.sig) && iv_.sig.n == 64; break;
            default: break;
        }
        if (!ok || (f.key < 64 && f.key != 14 && f.key != 15 && !r.at_end() && f.key != 9)) return fail("bad-inner");
    }
    for (int k : {1, 2, 3, 4, 5, 6, 7, 8, 9, 20})
        if (!has[k]) return fail("bad-inner");
    if (has[10] != has[11]) return fail("bad-inner");
    if (memchr(iv_.from.p, 0, iv_.from.n) || memchr(iv_.ix.p, 0, iv_.ix.n)) return fail("bad-inner");
    if (two_) {
        if (!iv_.ix.eq(key_ix_) || !iv_.from.eq(key_peer_)) return fail("ikey-mismatch");
    }
    if (!iv_.to.eq(to_)) return fail("to-mismatch");
    if (has_exp_ && exp_ != iv_.exp) return fail("exp-mismatch");
    return true;
}

bool Opener::inner_text(uint64_t key, Span* out) const {
    const Buf& sk = inner_p_.skeleton();
    for (int i = 0; i < nf_; ++i) {
        if (fields_[i].key != key) continue;
        CborR r(Span(sk.data() + fields_[i].start, fields_[i].end - fields_[i].start));
        return r.text(out);
    }
    return false;
}

// The signature preimage: the inner fields as received except 20, with 9
// replaced by the body digest, plus 0 and 30-34 (core section 3.3).
void Opener::Pre::write(Sha512& h) const {
    const Opener& o = o_;
    const Buf& sk = o.inner_p_.skeleton();
    uint8_t b[24];
    size_t count = 6;
    for (int i = 0; i < o.nf_; ++i)
        if (o.fields_[i].key != 20) ++count;
    size_t n = cbor_head(kMajMap, count, b);
    n += cbor_head(kMajUint, 0, b + n);
    n += cbor_head(kMajText, strlen(kSigLabel), b + n);
    h.update(b, n);
    h.update(kSigLabel, strlen(kSigLabel));
    auto field = [&](const Field& f) {
        size_t k = cbor_head(kMajUint, f.key, b);
        h.update(b, k);
        if (f.key == 9) {
            k = cbor_head(kMajBytes, 32, b);
            h.update(b, k);
            h.update(o.iv_.body_digest, 32);
        } else {
            h.update(sk.data() + f.start, f.end - f.start);
        }
    };
    for (int i = 0; i < o.nf_; ++i)
        if (o.fields_[i].key < 20) field(o.fields_[i]);
    n = cbor_head(kMajUint, 30, b);
    n += cbor_head(kMajBytes, 32, b + n);
    h.update(b, n);
    h.update(o.enc_, 32);
    n = cbor_head(kMajUint, 31, b);
    n += cbor_head(kMajBytes, 16, b + n);
    h.update(b, n);
    h.update(o.kid_, 16);
    n = cbor_head(kMajUint, 32, b);
    n += cbor_head(kMajUint, o.suite_, b + n);
    n += cbor_head(kMajUint, 33, b + n);
    h.update(b, n);
    if (o.two_) {
        n = cbor_head(kMajBytes, 16, b);
        h.update(b, n);
        h.update(o.ikid_, 16);
        n = cbor_head(kMajUint, 34, b);
        n += cbor_head(kMajBytes, 32, b + n);
        h.update(b, n);
        h.update(o.enc2_, 32);
    } else {
        b[0] = 0xf6;
        n = 1 + cbor_head(kMajUint, 34, b + 1);
        b[n++] = 0xf6;
        h.update(b, n);
    }
    for (int i = 0; i < o.nf_; ++i)
        if (o.fields_[i].key >= 64) field(o.fields_[i]);
}

}  // namespace anetlite
