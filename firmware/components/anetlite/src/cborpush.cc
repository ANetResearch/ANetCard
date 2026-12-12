#include "cborpush.h"

#include "cbor.h"

namespace anetlite {

size_t cbor_hole_marker(uint32_t i, uint8_t* out) {
    size_t n = cbor_head(kMajTag, kHoleTag, out);
    n += cbor_head(kMajUint, i, out + n);
    return n;
}

bool CborPush::put(const uint8_t* p, size_t n) {
    if (sk_.size() + n > cap_) return fail();
    if (!sk_.append(p, n)) return fail();
    return true;
}

bool CborPush::feed(const uint8_t* p, size_t n) {
    if (err_) return false;
    consumed_ += n;
    size_t i = 0;
    while (i < n) {
        if (done_) return fail();  // trailing bytes
        if (raw_) {
            size_t used = 0;
            if (!raw_feed(p + i, n - i, &used)) return false;
            i += used;
            continue;
        }
        if (in_str_) {
            size_t take = n - i;
            if (take > str_left_) take = static_cast<size_t>(str_left_);
            switch (act_) {
                case StrAction::Buffer:
                    if (!put(p + i, take)) return false;
                    break;
                case StrAction::Stream:
                    if (!h_.on_stream(st_, depth_, p + i, take)) return fail();
                    break;
                case StrAction::Skip:
                    break;
            }
            i += take;
            str_left_ -= take;
            if (str_left_ == 0) {
                in_str_ = false;
                if (act_ == StrAction::Stream && !h_.on_stream_end(st_, depth_)) return fail();
                if (!item_complete(str_start_)) return false;
            }
            continue;
        }
        // Head bytes.
        if (hlen_ == 0 && depth_ > 0 && st_[depth_ - 1].map && !st_[depth_ - 1].at_key && h_.raw_value(st_, depth_)) {
            raw_ = true;
            raw_pending_ = 1;
            raw_str_ = 0;
            raw_start_ = sk_.size();
            continue;
        }
        uint8_t c = p[i++];
        if (hlen_ == 0) {
            hb_[0] = c;
            hlen_ = 1;
            uint8_t ai = c & 31;
            if (ai < 24) hneed_ = 1;
            else if (ai <= 27) hneed_ = 1 + (size_t(1) << (ai - 24));
            else return fail();  // indefinite or reserved
        } else {
            hb_[hlen_++] = c;
        }
        if (hlen_ == hneed_) {
            if (!head_complete()) return false;
        }
    }
    return true;
}

bool CborPush::head_complete() {
    uint8_t major = hb_[0] >> 5;
    uint8_t ai = hb_[0] & 31;
    uint64_t v = 0;
    if (ai < 24) {
        v = ai;
    } else {
        for (size_t k = 1; k < hneed_; ++k) v = (v << 8) | hb_[k];
        if ((ai == 24 && v < 24) || (ai == 25 && v <= 0xff) || (ai == 26 && v <= 0xffff) ||
            (ai == 27 && v <= 0xffffffffull))
            return fail();  // not the shortest head
    }
    size_t hl = hlen_;
    hlen_ = 0;
    // A map key must be an unsigned integer.
    if (depth_ > 0 && st_[depth_ - 1].map && st_[depth_ - 1].at_key) {
        if (major != kMajUint) return fail();
        CborPath& f = st_[depth_ - 1];
        if (f.index > 0 && v <= f.key) return fail();  // ascending, no duplicates
        size_t start = sk_.size();
        if (!put(hb_, hl)) return false;
        (void)start;
        f.key = v;
        f.at_key = false;
        return true;
    }
    size_t start = sk_.size();
    switch (major) {
        case kMajUint:
        case kMajNint:
            if (!put(hb_, hl)) return false;
            return item_complete(start);
        case kMajSimple:
            if (ai >= 24 || (v != 20 && v != 21 && v != 22)) return fail();
            if (!put(hb_, hl)) return false;
            return item_complete(start);
        case kMajTag:
            return fail();
        case kMajBytes:
        case kMajText: {
            if (v == 0) {
                if (!put(hb_, hl)) return false;
                return item_complete(start);
            }
            act_ = h_.on_string(st_, depth_, major, v);
            if (act_ == StrAction::Buffer) {
                // One allocation for the whole string.
                if (sk_.size() + hl + v > cap_ || !sk_.reserve_exact(sk_.size() + hl + static_cast<size_t>(v)))
                    return fail();
                if (!put(hb_, hl)) return false;
            } else {
                uint8_t mk[16];
                size_t ml = cbor_hole_marker(holes_++, mk);
                if (!put(mk, ml)) return false;
            }
            in_str_ = true;
            str_left_ = v;
            str_start_ = start;
            return true;
        }
        case kMajArray:
        case kMajMap: {
            if (!put(hb_, hl)) return false;
            if (v == 0) return item_complete(start);
            if (depth_ == kMaxDepth) return fail();
            if (v > (uint64_t(1) << 24)) return fail();
            CborPath& f = st_[depth_++];
            f.map = major == kMajMap;
            f.at_key = f.map;
            f.key = 0;
            f.index = 0;
            f.left = static_cast<uint32_t>(v);
            f.start = static_cast<uint32_t>(start);
            return true;
        }
    }
    return fail();
}

// A raw value: heads of any length are taken as they are; the item ends when
// every item its containers announced has been read.
bool CborPush::raw_feed(const uint8_t* p, size_t n, size_t* used) {
    size_t i = 0;
    while (i < n) {
        if (raw_str_) {
            size_t take = n - i;
            if (take > raw_str_) take = static_cast<size_t>(raw_str_);
            if (!put(p + i, take)) return false;
            i += take;
            raw_str_ -= take;
        } else {
            uint8_t c = p[i++];
            if (hlen_ == 0) {
                uint8_t ai = c & 31;
                if (ai >= 28) return fail();  // indefinite length, break, or reserved
                hneed_ = ai < 24 ? 1 : 1 + (size_t(1) << (ai - 24));
            }
            hb_[hlen_++] = c;
            if (hlen_ < hneed_) continue;
            if (!raw_head()) return false;
        }
        if (raw_pending_ == 0 && raw_str_ == 0) {
            raw_ = false;
            *used = i;
            return item_complete(raw_start_);
        }
    }
    *used = i;
    return true;
}

bool CborPush::raw_head() {
    const uint8_t major = hb_[0] >> 5, ai = hb_[0] & 31;
    uint64_t v = ai;
    if (ai >= 24) {
        v = 0;
        for (size_t k = 1; k < hneed_; ++k) v = (v << 8) | hb_[k];
    }
    const size_t hl = hlen_;
    hlen_ = 0;
    --raw_pending_;
    switch (major) {
        case kMajUint:
        case kMajNint:
            break;
        case kMajBytes:
        case kMajText:
            if (sk_.size() + hl > cap_ || v > cap_ - sk_.size() - hl) return fail();
            if (v && !sk_.reserve_exact(sk_.size() + hl + static_cast<size_t>(v))) return fail();
            raw_str_ = v;
            break;
        case kMajArray:
        case kMajMap:
            if (v > kRawMaxEntries) return fail();
            raw_pending_ += major == kMajMap ? 2 * v : v;
            break;
        case kMajTag:
            return fail();
        case kMajSimple:
            if (ai == 24 && v < 32) return fail();  // not well-formed (RFC 8949 3.3)
            break;
    }
    return put(hb_, hl);
}

bool CborPush::item_complete(size_t start) {
    for (;;) {
        if (depth_ == 0) {
            done_ = true;
            return true;
        }
        CborPath& f = st_[depth_ - 1];
        if (!h_.on_item(st_, depth_, start, sk_.size())) return fail();
        if (f.map) f.at_key = true;
        ++f.index;
        if (--f.left > 0) return true;
        // The container is complete: it becomes an item of its parent.
        start = f.start;
        --depth_;
    }
}

}  // namespace anetlite
