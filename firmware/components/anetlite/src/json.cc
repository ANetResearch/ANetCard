#include "json.h"

#include <cstring>

#include "codec.h"

namespace anetlite {

// ---- writer -------------------------------------------------------------------

void JsonW::str_raw(Span s) {
    b_.push('"');
    static const char* hex = "0123456789abcdef";
    for (size_t i = 0; i < s.n; ++i) {
        uint8_t c = s.p[i];
        switch (c) {
            case '"': b_.append_str("\\\""); break;
            case '\\': b_.append_str("\\\\"); break;
            case '\n': b_.append_str("\\n"); break;
            case '\r': b_.append_str("\\r"); break;
            case '\t': b_.append_str("\\t"); break;
            default:
                if (c < 0x20) {
                    char e[7] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15], 0};
                    b_.append_str(e);
                } else {
                    b_.push(c);
                }
        }
    }
    b_.push('"');
}

void JsonW::b64(Span bytes) {
    sep();
    b_.push('"');
    b64url_append(b_, bytes.p, bytes.n);
    b_.push('"');
}

void JsonW::num(uint64_t v) {
    sep();
    char t[24];
    b_.append(t, u64_to_dec(v, t));
}

void JsonW::num_i(int64_t v) {
    if (v < 0) {
        sep();
        b_.push('-');
        char t[24];
        b_.append(t, u64_to_dec(static_cast<uint64_t>(-(v + 1)) + 1, t));
    } else {
        num(static_cast<uint64_t>(v));
    }
}

// ---- tokenizer ----------------------------------------------------------------

static bool is_ws(uint8_t c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }

bool JsonTok::after_value() {
    s_ = depth_ == 0 ? kDone : kAfterValue;
    if (depth_ == 0) done_ = true;
    return true;
}

bool JsonTok::scalar_done(char kind) {
    if (!h_.value(st_, depth_, kind, Span(reinterpret_cast<uint8_t*>(sbuf_), slen_))) return false;
    slen_ = 0;
    return after_value();
}

bool JsonTok::flush_string_piece() {
    if (slen_ == 0) return true;
    bool ok = h_.string_chunk(st_, depth_, Span(reinterpret_cast<uint8_t*>(sbuf_), slen_));
    slen_ = 0;
    return ok;
}

bool JsonTok::emit_string_end() {
    if (in_key_) {
        JsonFrame& f = st_[depth_ - 1];
        size_t k = slen_ < sizeof f.key - 1 ? slen_ : sizeof f.key - 1;
        memcpy(f.key, sbuf_, k);
        f.key[k] = 0;
        slen_ = 0;
        in_key_ = false;
        s_ = kColon;
        return true;
    }
    if (streaming_) {
        streaming_ = false;
        if (!flush_string_piece()) return false;
        if (!h_.string_end(st_, depth_)) return false;
        return after_value();
    }
    return scalar_done('s');
}

bool JsonTok::string_byte(uint8_t c) {
    if (slen_ == sizeof sbuf_) {
        if (in_key_) return true;  // keys are truncated
        if (!streaming_) streaming_ = true;
        if (!flush_string_piece()) return false;
    }
    sbuf_[slen_++] = static_cast<char>(c);
    if (streaming_ && slen_ == sizeof sbuf_) return flush_string_piece();
    return true;
}

static size_t utf8_put(uint32_t cp, uint8_t* o) {
    if (cp < 0x80) { o[0] = static_cast<uint8_t>(cp); return 1; }
    if (cp < 0x800) { o[0] = 0xc0 | (cp >> 6); o[1] = 0x80 | (cp & 63); return 2; }
    if (cp < 0x10000) { o[0] = 0xe0 | (cp >> 12); o[1] = 0x80 | ((cp >> 6) & 63); o[2] = 0x80 | (cp & 63); return 3; }
    o[0] = 0xf0 | (cp >> 18); o[1] = 0x80 | ((cp >> 12) & 63); o[2] = 0x80 | ((cp >> 6) & 63); o[3] = 0x80 | (cp & 63);
    return 4;
}

bool JsonTok::feed(const uint8_t* p, size_t n) {
    if (err_) return false;
    for (size_t i = 0; i < n; ++i) {
        uint8_t c = p[i];
    again:
        switch (s_) {
            case kDone:
                if (!is_ws(c)) { err_ = true; return false; }
                break;
            case kValue:
                if (is_ws(c)) break;
                if (expect_value_or_end_ && c == ']') {
                    expect_value_or_end_ = false;
                    if (!h_.end(st_, depth_, false)) { err_ = true; return false; }
                    --depth_;
                    after_value();
                    break;
                }
                expect_value_or_end_ = false;
                if (c == '{' || c == '[') {
                    if (depth_ == kMaxDepth) { err_ = true; return false; }
                    if (!h_.begin(st_, depth_, c == '{')) { err_ = true; return false; }
                    JsonFrame& f = st_[depth_++];
                    f.object = c == '{';
                    f.key[0] = 0;
                    f.index = 0;
                    if (f.object) { s_ = kKey; expect_key_or_end_ = true; }
                    else { s_ = kValue; expect_value_or_end_ = true; }
                } else if (c == '"') {
                    s_ = kString;
                    in_key_ = false;
                    slen_ = 0;
                    streaming_ = h_.stream_string(st_, depth_);
                } else if (c == '-' || (c >= '0' && c <= '9')) {
                    s_ = kNumber;
                    slen_ = 0;
                    sbuf_[slen_++] = static_cast<char>(c);
                } else if (c == 't' || c == 'f' || c == 'n') {
                    s_ = kLiteral;
                    lit_len_ = 0;
                    lit_[lit_len_++] = static_cast<char>(c);
                } else {
                    err_ = true;
                    return false;
                }
                break;
            case kKey:
                if (is_ws(c)) break;
                if (c == '}' && expect_key_or_end_) {
                    expect_key_or_end_ = false;
                    if (!h_.end(st_, depth_, true)) { err_ = true; return false; }
                    --depth_;
                    after_value();
                    break;
                }
                expect_key_or_end_ = false;
                if (c != '"') { err_ = true; return false; }
                s_ = kString;
                in_key_ = true;
                slen_ = 0;
                streaming_ = false;
                break;
            case kColon:
                if (is_ws(c)) break;
                if (c != ':') { err_ = true; return false; }
                s_ = kValue;
                break;
            case kAfterValue: {
                if (is_ws(c)) break;
                JsonFrame& f = st_[depth_ - 1];
                if (c == ',') {
                    if (f.object) s_ = kKey;
                    else { ++f.index; s_ = kValue; }
                } else if ((c == '}' && f.object) || (c == ']' && !f.object)) {
                    if (!h_.end(st_, depth_, f.object)) { err_ = true; return false; }
                    --depth_;
                    after_value();
                } else {
                    err_ = true;
                    return false;
                }
                break;
            }
            case kString:
                if (c == '"') {
                    if (!emit_string_end()) { err_ = true; return false; }
                } else if (c == '\\') {
                    s_ = kEscape;
                } else if (c < 0x20) {
                    err_ = true;
                    return false;
                } else if (!string_byte(c)) {
                    err_ = true;
                    return false;
                }
                break;
            case kEscape: {
                uint8_t o = 0;
                switch (c) {
                    case '"': o = '"'; break;
                    case '\\': o = '\\'; break;
                    case '/': o = '/'; break;
                    case 'b': o = '\b'; break;
                    case 'f': o = '\f'; break;
                    case 'n': o = '\n'; break;
                    case 'r': o = '\r'; break;
                    case 't': o = '\t'; break;
                    case 'u': s_ = kUnicode; uni_ = 0; uni_n_ = 0; break;
                    default: err_ = true; return false;
                }
                if (s_ == kEscape) {
                    s_ = kString;
                    if (!string_byte(o)) { err_ = true; return false; }
                }
                break;
            }
            case kUnicode: {
                int v;
                if (c >= '0' && c <= '9') v = c - '0';
                else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
                else { err_ = true; return false; }
                uni_ = (uni_ << 4) | uint32_t(v);
                if (++uni_n_ == 4) {
                    s_ = kString;
                    uint32_t cp = uni_;
                    if (cp >= 0xd800 && cp <= 0xdbff) {
                        hi_surrogate_ = cp;
                        break;
                    }
                    if (cp >= 0xdc00 && cp <= 0xdfff) {
                        if (!hi_surrogate_) { err_ = true; return false; }
                        cp = 0x10000 + ((hi_surrogate_ - 0xd800) << 10) + (cp - 0xdc00);
                        hi_surrogate_ = 0;
                    }
                    uint8_t u[4];
                    size_t k = utf8_put(cp, u);
                    for (size_t j = 0; j < k; ++j)
                        if (!string_byte(u[j])) { err_ = true; return false; }
                }
                break;
            }
            case kNumber:
                if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                    if (slen_ == 40) { err_ = true; return false; }
                    sbuf_[slen_++] = static_cast<char>(c);
                    break;
                }
                if (!scalar_done('n')) { err_ = true; return false; }
                goto again;
            case kLiteral: {
                lit_[lit_len_++] = static_cast<char>(c);
                const char* want = lit_[0] == 't' ? "true" : lit_[0] == 'f' ? "false" : "null";
                size_t wl = strlen(want);
                if (lit_[lit_len_ - 1] != want[lit_len_ - 1]) { err_ = true; return false; }
                if (lit_len_ == wl) {
                    slen_ = 0;
                    if (!scalar_done(lit_[0] == 'n' ? 'z' : lit_[0])) { err_ = true; return false; }
                }
                break;
            }
        }
    }
    // A number at the very end of the input (top-level number) completes on
    // finish; ANet bodies are objects, so this does not arise.
    return true;
}

// ---- top-level member collector ----------------------------------------------------

void JsonTop::reset() {
    n_ = 0;
    open_ = false;
    store_.clear();
    tok_.reset();
}

bool JsonTop::parse(Span body) {
    reset();
    if (!feed(body.p, body.n)) return false;
    return finish();
}

bool JsonTop::start_item(const JsonFrame* path, int depth, char kind) {
    if (depth < 1 || depth > 3 || !path[0].object) return false;
    if (n_ == kMax) return false;
    char name[sizeof items_[0].key];
    size_t kl = 0;
    for (int i = 0; i < depth; ++i) {
        char part[sizeof path[0].key + 1];
        if (path[i].object) {
            size_t n = strnlen(path[i].key, sizeof path[i].key);
            memcpy(part, path[i].key, n);
            part[n] = 0;
        } else {
            if (path[i].index > 3) return false;
            part[0] = static_cast<char>('0' + path[i].index);
            part[1] = 0;
        }
        size_t pn = strlen(part);
        if (kl + (i ? 1 : 0) + pn > sizeof name - 1) return false;
        if (i) name[kl++] = '.';
        memcpy(name + kl, part, pn);
        kl += pn;
    }
    name[kl] = 0;
    Item& it = items_[n_++];
    memcpy(it.key, name, kl + 1);
    it.kind = kind;
    it.off = store_.size();
    it.len = 0;
    return true;
}

bool JsonTop::value(const JsonFrame* path, int depth, char kind, Span text) {
    if (!start_item(path, depth, kind)) return true;
    items_[n_ - 1].len = text.n;
    store_.append(text);
    return store_.size() <= cap_;
}

bool JsonTop::string_chunk(const JsonFrame* path, int depth, Span piece) {
    if (!open_) {
        if (!start_item(path, depth, 's')) return true;  // not collected; ignored
        open_ = true;
    }
    items_[n_ - 1].len += piece.n;
    store_.append(piece);
    return store_.size() <= cap_;
}

bool JsonTop::string_end(const JsonFrame* path, int depth) {
    (void)path;
    (void)depth;
    open_ = false;
    return true;
}

bool JsonTop::get(const char* key, Span* v, char* kind) const {
    for (int i = 0; i < n_; ++i) {
        if (strcmp(items_[i].key, key) == 0) {
            *v = Span(store_.data() + items_[i].off, items_[i].len);
            if (kind) *kind = items_[i].kind;
            return true;
        }
    }
    return false;
}

bool JsonTop::get_u64(const char* key, uint64_t* v) const {
    Span s;
    char k;
    return get(key, &s, &k) && k == 'n' && parse_u64(s, v);
}

bool parse_u64(Span s, uint64_t* v) {
    if (s.n == 0 || s.n > 20) return false;
    uint64_t r = 0;
    for (size_t i = 0; i < s.n; ++i) {
        uint8_t c = s.p[i];
        if (c < '0' || c > '9') return false;
        uint64_t d = c - '0';
        if (r > (UINT64_MAX - d) / 10) return false;
        r = r * 10 + d;
    }
    *v = r;
    return true;
}

}  // namespace anetlite
