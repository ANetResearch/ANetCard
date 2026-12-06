#include "cbor.h"

namespace anetlite {

size_t cbor_head_len(uint64_t v) {
    if (v < 24) return 1;
    if (v <= 0xff) return 2;
    if (v <= 0xffff) return 3;
    if (v <= 0xffffffffull) return 5;
    return 9;
}

size_t cbor_head(uint8_t major, uint64_t v, uint8_t* out) {
    uint8_t m = static_cast<uint8_t>(major << 5);
    if (v < 24) { out[0] = m | static_cast<uint8_t>(v); return 1; }
    if (v <= 0xff) { out[0] = m | 24; out[1] = static_cast<uint8_t>(v); return 2; }
    if (v <= 0xffff) { out[0] = m | 25; out[1] = static_cast<uint8_t>(v >> 8); out[2] = static_cast<uint8_t>(v); return 3; }
    if (v <= 0xffffffffull) { out[0] = m | 26; put_be32(out + 1, static_cast<uint32_t>(v)); return 5; }
    out[0] = m | 27;
    put_be64(out + 1, v);
    return 9;
}

void CborW::head(uint8_t major, uint64_t v) {
    uint8_t h[9];
    b_.append(h, cbor_head(major, v, h));
}

void CborW::integer(int64_t v) {
    if (v >= 0) head(kMajUint, static_cast<uint64_t>(v));
    else head(kMajNint, static_cast<uint64_t>(-(v + 1)));
}

bool CborR::peek(uint8_t* major) const {
    if (pos_ >= n_) return false;
    *major = p_[pos_] >> 5;
    return true;
}

bool CborR::head(uint8_t* major, uint64_t* arg) {
    if (err_ || !need(1)) return false;
    uint8_t ib = p_[pos_++];
    *major = ib >> 5;
    uint8_t ai = ib & 31;
    uint64_t v;
    if (ai < 24) {
        v = ai;
    } else if (ai <= 27) {
        size_t len = size_t(1) << (ai - 24);
        if (!need(len)) return false;
        v = 0;
        for (size_t i = 0; i < len; ++i) v = (v << 8) | p_[pos_ + i];
        pos_ += len;
        // Shortest form only.
        if ((ai == 24 && v < 24) || (ai == 25 && v <= 0xff) || (ai == 26 && v <= 0xffff) ||
            (ai == 27 && v <= 0xffffffffull))
            return fail();
    } else {
        return fail();  // indefinite lengths and reserved values
    }
    if (*major == kMajSimple && ai >= 24) return fail();  // floats and extended simple values
    *arg = v;
    return true;
}

bool CborR::uint(uint64_t* v) {
    uint8_t m;
    return head(&m, v) && (m == kMajUint || fail());
}

bool CborR::integer(int64_t* v) {
    uint8_t m;
    uint64_t a;
    if (!head(&m, &a)) return false;
    if (m == kMajUint && a <= uint64_t(INT64_MAX)) { *v = static_cast<int64_t>(a); return true; }
    if (m == kMajNint && a <= uint64_t(INT64_MAX)) { *v = -static_cast<int64_t>(a) - 1; return true; }
    return fail();
}

bool CborR::bytes(Span* v) {
    uint8_t m;
    uint64_t len;
    if (!head(&m, &len)) return false;
    if (m != kMajBytes || len > n_ - pos_) return fail();
    *v = Span(p_ + pos_, static_cast<size_t>(len));
    pos_ += static_cast<size_t>(len);
    return true;
}

bool CborR::text(Span* v) {
    uint8_t m;
    uint64_t len;
    if (!head(&m, &len)) return false;
    if (m != kMajText || len > n_ - pos_) return fail();
    *v = Span(p_ + pos_, static_cast<size_t>(len));
    pos_ += static_cast<size_t>(len);
    if (!utf8_valid(*v)) return fail();
    return true;
}

bool CborR::map(size_t* n) {
    uint8_t m;
    uint64_t a;
    if (!head(&m, &a)) return false;
    if (m != kMajMap || a > n_) return fail();
    *n = static_cast<size_t>(a);
    return true;
}

bool CborR::array(size_t* n) {
    uint8_t m;
    uint64_t a;
    if (!head(&m, &a)) return false;
    if (m != kMajArray || a > n_) return fail();
    *n = static_cast<size_t>(a);
    return true;
}

bool CborR::boolean(bool* v) {
    if (err_ || !need(1)) return false;
    uint8_t b = p_[pos_];
    if (b == 0xf4 || b == 0xf5) { *v = b == 0xf5; ++pos_; return true; }
    return fail();
}

bool CborR::null() {
    if (err_ || !need(1)) return false;
    if (p_[pos_] != 0xf6) return fail();
    ++pos_;
    return true;
}

bool CborR::skip() {
    if (++depth_ > 16) { --depth_; return fail(); }
    uint8_t m;
    uint64_t a;
    bool ok = head(&m, &a);
    if (ok) {
        switch (m) {
            case kMajUint:
            case kMajNint:
                break;
            case kMajBytes:
            case kMajText:
                if (a > n_ - pos_) ok = fail();
                else pos_ += static_cast<size_t>(a);
                break;
            case kMajArray:
                if (a > n_) { ok = fail(); break; }
                for (uint64_t i = 0; ok && i < a; ++i) ok = skip();
                break;
            case kMajMap:
                if (a > n_) { ok = fail(); break; }
                for (uint64_t i = 0; ok && i < 2 * a; ++i) ok = skip();
                break;
            case kMajTag:
                if (holes_ && a == kHoleTag) ok = skip();
                else ok = fail();
                break;
            case kMajSimple:
                if (a != 20 && a != 21 && a != 22) ok = fail();  // false, true, null
                break;
        }
    }
    --depth_;
    return ok;
}

bool CborR::item(Span* raw) {
    size_t start = pos_;
    if (!skip()) return false;
    *raw = Span(p_ + start, pos_ - start);
    return true;
}

bool CborMap::parse(Span m, bool allow_holes) {
    n_ = 0;
    CborR r(m);
    r.allow_holes(allow_holes);
    size_t cnt;
    if (!r.map(&cnt) || cnt > static_cast<size_t>(kMax)) return false;
    for (size_t i = 0; i < cnt; ++i) {
        uint64_t k;
        if (!r.uint(&k)) return false;
        if (n_ > 0 && k <= e_[n_ - 1].key) return false;  // order and duplicates
        Span v;
        if (!r.item(&v)) return false;
        e_[n_].key = k;
        e_[n_].raw = v;
        ++n_;
    }
    return r.at_end();
}

const Span* CborMap::get(uint64_t key) const {
    for (int i = 0; i < n_; ++i)
        if (e_[i].key == key) return &e_[i].raw;
    return nullptr;
}

bool CborMap::get_uint(uint64_t key, uint64_t* v) const {
    const Span* s = get(key);
    if (!s) return false;
    CborR r(*s);
    return r.uint(v) && r.at_end();
}

bool CborMap::get_int(uint64_t key, int64_t* v) const {
    const Span* s = get(key);
    if (!s) return false;
    CborR r(*s);
    return r.integer(v) && r.at_end();
}

bool CborMap::get_text(uint64_t key, Span* v) const {
    const Span* s = get(key);
    if (!s) return false;
    CborR r(*s);
    return r.text(v) && r.at_end();
}

bool CborMap::get_bytes(uint64_t key, Span* v) const {
    const Span* s = get(key);
    if (!s) return false;
    CborR r(*s);
    return r.bytes(v) && r.at_end();
}

bool CborMap::get_bool(uint64_t key, bool* v) const {
    const Span* s = get(key);
    if (!s) return false;
    CborR r(*s);
    return r.boolean(v) && r.at_end();
}

bool CborMap::keys_within(const uint64_t* allowed, int n) const {
    for (int i = 0; i < n_; ++i) {
        bool found = false;
        for (int j = 0; j < n; ++j)
            if (allowed[j] == e_[i].key) { found = true; break; }
        if (!found) return false;
    }
    return true;
}

bool utf8_valid(const uint8_t* p, size_t n) {
    size_t i = 0;
    while (i < n) {
        uint8_t c = p[i];
        if (c < 0x80) { ++i; continue; }
        size_t len;
        uint32_t cp;
        if ((c & 0xe0) == 0xc0) { len = 2; cp = c & 0x1f; }
        else if ((c & 0xf0) == 0xe0) { len = 3; cp = c & 0x0f; }
        else if ((c & 0xf8) == 0xf0) { len = 4; cp = c & 0x07; }
        else return false;
        if (i + len > n) return false;
        for (size_t k = 1; k < len; ++k) {
            if ((p[i + k] & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (p[i + k] & 0x3f);
        }
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10ffff)) ||
            (cp >= 0xd800 && cp <= 0xdfff))
            return false;
        i += len;
    }
    return true;
}

}  // namespace anetlite
