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

// ---- generic values (ANetCore's decoder, CORE-K4) -----------------------------

namespace {

constexpr uint64_t kGenericMaxEntries = 131072;
constexpr int kGenericMaxDepth = 32;

struct GHead {
    uint8_t major, ai;
    uint64_t v;
    size_t len;  // head bytes
};

// One head at pos of a definite-length item; no tag, no reserved or
// misplaced initial byte, no two-byte simple value below 32.
bool ghead(Span s, size_t pos, GHead* h) {
    if (pos >= s.n) return false;
    const uint8_t ib = s.p[pos];
    h->major = ib >> 5;
    h->ai = ib & 31;
    if (h->ai >= 28 || h->major == kMajTag) return false;
    h->len = h->ai < 24 ? 1 : 1 + (size_t(1) << (h->ai - 24));
    if (h->len > s.n - pos) return false;
    h->v = h->ai;
    if (h->ai >= 24) {
        h->v = 0;
        for (size_t k = 1; k < h->len; ++k) h->v = (h->v << 8) | s.p[pos + k];
    }
    if (h->major == kMajSimple && h->ai == 24 && h->v < 32) return false;
    return true;
}

// The offset after the head and content of the key at pos.
size_t gafter(size_t pos, const GHead& h) {
    return pos + h.len + (h.major == kMajBytes || h.major == kMajText ? static_cast<size_t>(h.v) : 0);
}

// Skips one item at *pos (already checked by cbor_generic_ok).
void gskip(Span s, size_t* pos) {
    uint64_t pending = 1;
    while (pending) {
        GHead h;
        if (!ghead(s, *pos, &h)) return;
        *pos = gafter(*pos, h);
        --pending;
        if (h.major == kMajArray) pending += h.v;
        else if (h.major == kMajMap) pending += 2 * h.v;
    }
}

uint32_t half_bits_to_float(uint16_t h) {
    const uint32_t sign = uint32_t(h & 0x8000) << 16;
    uint32_t exp = (h >> 10) & 0x1f, man = h & 0x3ff;
    if (exp == 0x1f) return sign | 0x7f800000 | (man << 13);  // infinity, NaN
    if (exp == 0) {
        if (man == 0) return sign;  // zero
        exp = 127 - 15 + 1;  // subnormal: normalize
        while ((man & 0x400) == 0) {
            man <<= 1;
            --exp;
        }
        return sign | (exp << 23) | ((man & 0x3ff) << 13);
    }
    return sign | ((exp + 127 - 15) << 23) | (man << 13);
}

// A map key as the decoder sees it.
struct GKey {
    enum Kind : uint8_t { Uint, Nint, Bytes, Text, Float, Bool, Nil, Simple } kind;
    uint64_t u;
    double f;
    Span s;
};

GKey gkey(Span s, size_t pos, const GHead& h) {
    GKey k{GKey::Uint, h.v, 0, Span()};
    switch (h.major) {
        case kMajUint: break;
        case kMajNint: k.kind = GKey::Nint; break;
        case kMajBytes:
        case kMajText:
            k.kind = h.major == kMajBytes ? GKey::Bytes : GKey::Text;
            k.s = Span(s.p + pos + h.len, static_cast<size_t>(h.v));
            break;
        case kMajSimple:
            if (h.ai == 25) {
                uint32_t b = half_bits_to_float(static_cast<uint16_t>(h.v));
                float x;
                memcpy(&x, &b, 4);
                k.kind = GKey::Float;
                k.f = x;
            } else if (h.ai == 26) {
                uint32_t b = static_cast<uint32_t>(h.v);
                float x;
                memcpy(&x, &b, 4);
                k.kind = GKey::Float;
                k.f = x;
            } else if (h.ai == 27) {
                memcpy(&k.f, &h.v, 8);
                k.kind = GKey::Float;
            } else if (h.v == 20 || h.v == 21) {
                k.kind = GKey::Bool;
                k.u = h.v;
            } else if (h.v == 22 || h.v == 23) {
                k.kind = GKey::Nil;
            } else {
                k.kind = GKey::Simple;
            }
            break;
    }
    return k;
}

// A total order in which equal keys are adjacent: by kind, then value;
// floats by value with every NaN last (a NaN equals nothing, gkey_eq).
int gkey_cmp(const GKey& a, const GKey& b) {
    if (a.kind != b.kind) return a.kind < b.kind ? -1 : 1;
    switch (a.kind) {
        case GKey::Bytes:
        case GKey::Text: {
            if (a.s.n != b.s.n) return a.s.n < b.s.n ? -1 : 1;
            const int c = a.s.n ? memcmp(a.s.p, b.s.p, a.s.n) : 0;
            return c < 0 ? -1 : c > 0 ? 1 : 0;
        }
        case GKey::Float: {
            const bool an = a.f != a.f, bn = b.f != b.f;
            if (an || bn) return an == bn ? 0 : an ? 1 : -1;
            return a.f < b.f ? -1 : b.f < a.f ? 1 : 0;
        }
        case GKey::Nil:
            return 0;
        default:
            return a.u < b.u ? -1 : a.u > b.u ? 1 : 0;
    }
}

bool gkey_eq(const GKey& a, const GKey& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case GKey::Bytes:
        case GKey::Text:
            return a.s.n == b.s.n && (a.s.n == 0 || memcmp(a.s.p, b.s.p, a.s.n) == 0);
        case GKey::Float:
            return a.f == b.f;
        case GKey::Nil:
            return true;
        default:
            return a.u == b.u;
    }
}

GKey gkey_at(Span v, size_t pos) {
    GHead h;
    ghead(v, pos, &h);
    return gkey(v, pos, h);
}

// Sorts the key offsets o[0..n) by key (heapsort: no recursion, no worst case
// an input can force) and reports whether two adjacent keys are equal.
template <typename Off>
bool gkeys_distinct_sorted(Span v, Off* o, uint32_t n) {
    auto less = [&](uint32_t a, uint32_t b) { return gkey_cmp(gkey_at(v, o[a]), gkey_at(v, o[b])) < 0; };
    auto sift = [&](uint32_t root, uint32_t end) {
        for (;;) {
            uint32_t child = 2 * root + 1;
            if (child >= end) return;
            if (child + 1 < end && less(child, child + 1)) ++child;
            if (!less(root, child)) return;
            const Off t = o[root];
            o[root] = o[child];
            o[child] = t;
            root = child;
        }
    };
    for (uint32_t i = n / 2; i-- > 0;) sift(i, n);
    for (uint32_t end = n; end-- > 1;) {
        const Off t = o[0];
        o[0] = o[end];
        o[end] = t;
        sift(0, end);
    }
    for (uint32_t i = 1; i < n; ++i)
        if (gkey_eq(gkey_at(v, o[i - 1]), gkey_at(v, o[i]))) return false;
    return true;
}

// Whether the n keys of the (checked) map whose first key is at first are
// distinct. Up to 16 keys each is compared with the others; above that their
// offsets are sorted in a buffer of 2 bytes a key (4 for an item of 64 KiB or
// more), whose failure counts as an allocation failure.
bool gmap_distinct(Span v, size_t first, uint32_t n) {
    if (n < 2) return true;
    if (n <= 16) {
        size_t qi = first;
        for (uint32_t i = 0; i < n; ++i) {
            const GKey ki = gkey_at(v, qi);
            size_t qj = first;
            for (uint32_t j = 0; j < i; ++j) {
                GHead hj;
                ghead(v, qj, &hj);
                if (gkey_eq(gkey(v, qj, hj), ki)) return false;
                qj = gafter(qj, hj);
                gskip(v, &qj);
            }
            GHead hi;
            ghead(v, qi, &hi);
            qi = gafter(qi, hi);
            gskip(v, &qi);
        }
        return true;
    }
    const bool wide = v.n > 0xffff;
    Buf buf;
    if (!buf.resize(size_t(n) * (wide ? 4 : 2))) return false;
    size_t q = first;
    for (uint32_t i = 0; i < n; ++i) {
        if (wide) {
            const uint32_t off = static_cast<uint32_t>(q);
            memcpy(buf.data() + 4 * size_t(i), &off, 4);
        } else {
            const uint16_t off = static_cast<uint16_t>(q);
            memcpy(buf.data() + 2 * size_t(i), &off, 2);
        }
        GHead h;
        ghead(v, q, &h);
        q = gafter(q, h);
        gskip(v, &q);
    }
    if (wide) return gkeys_distinct_sorted(v, reinterpret_cast<uint32_t*>(buf.data()), n);
    return gkeys_distinct_sorted(v, reinterpret_cast<uint16_t*>(buf.data()), n);
}

}  // namespace

bool cbor_generic_ok(Span v, int max_depth) {
    struct Frame {
        uint32_t left;   // items left (keys and values of a map)
        uint32_t index;  // items read
        uint32_t first;  // offset of the first key of a map
        bool map;
    };
    if (max_depth > kGenericMaxDepth) max_depth = kGenericMaxDepth;
    Frame st[kGenericMaxDepth];
    int d = 0;
    size_t pos = 0;
    bool top = false;
    for (;;) {
        while (d > 0 && st[d - 1].left == 0) {
            --d;
            if (st[d].map && !gmap_distinct(v, st[d].first, st[d].index / 2)) return false;  // a repeated key
        }
        if (d == 0 && top) break;
        Frame* parent = d > 0 ? &st[d - 1] : nullptr;
        const bool is_key = parent && parent->map && (parent->index & 1) == 0;
        GHead h;
        if (!ghead(v, pos, &h)) return false;
        if (is_key) {
            if (h.major == kMajArray || h.major == kMajMap) return false;  // not a usable key
            if (h.major == kMajNint && h.v > uint64_t(INT64_MAX)) return false;  // a big.Int: not a usable key
        }
        switch (h.major) {
            case kMajBytes:
            case kMajText:
                if (h.v > v.n - pos - h.len) return false;
                if (h.major == kMajText && !utf8_valid(v.p + pos + h.len, static_cast<size_t>(h.v))) return false;
                break;
            case kMajArray:
            case kMajMap:
                if (h.v > kGenericMaxEntries || h.v > v.n - pos - h.len || d + 1 > max_depth) return false;
                break;
            default:
                break;
        }
        if (parent) {
            --parent->left;
            ++parent->index;
        } else {
            top = true;
        }
        pos += h.len;
        if (h.major == kMajBytes || h.major == kMajText) {
            pos += static_cast<size_t>(h.v);
        } else if ((h.major == kMajArray || h.major == kMajMap) && h.v) {
            st[d].left = static_cast<uint32_t>(h.major == kMajMap ? 2 * h.v : h.v);
            st[d].index = 0;
            st[d].first = static_cast<uint32_t>(pos);
            st[d].map = h.major == kMajMap;
            ++d;
        }
    }
    return pos == v.n;
}

}  // namespace anetlite
