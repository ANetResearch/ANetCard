#include "json.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace json {
namespace {

const char* SkipWs(const char* p, const char* end) {
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p;
    return p;
}

// p at the opening quote; returns the position after the closing quote.
const char* SkipString(const char* p, const char* end) {
    for (++p; p < end; ++p) {
        if (*p == '\\') {
            ++p;
        } else if (*p == '"') {
            return p + 1;
        }
    }
    return nullptr;
}

const char* SkipValue(const char* p, const char* end) {
    if (p >= end) return nullptr;
    if (*p == '"') return SkipString(p, end);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (p < end) {
            const char c = *p;
            if (c == '"') {
                p = SkipString(p, end);
                if (!p) return nullptr;
                continue;
            }
            if (c == '{' || c == '[') ++depth;
            if (c == '}' || c == ']') {
                if (--depth == 0) return p + 1;
            }
            ++p;
        }
        return nullptr;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' && *p != '\r' && *p != '\t') ++p;
    return p;
}

int Hex4(const char* p) {
    int v = 0;
    for (int i = 0; i < 4; ++i) {
        const char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return -1;
    }
    return v;
}

size_t PutUtf8(uint32_t cp, char* out) {
    if (cp < 0x80) {
        out[0] = static_cast<char>(cp);
        return 1;
    }
    if (cp < 0x800) {
        out[0] = static_cast<char>(0xC0 | (cp >> 6));
        out[1] = static_cast<char>(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = static_cast<char>(0xE0 | (cp >> 12));
        out[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out[2] = static_cast<char>(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = static_cast<char>(0xF0 | (cp >> 18));
    out[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out[3] = static_cast<char>(0x80 | (cp & 0x3F));
    return 4;
}

}  // namespace

Value Parse(const char* doc, size_t length) {
    const char* end = doc + length;
    const char* p = SkipWs(doc, end);
    if (p >= end || !SkipValue(p, end)) return {};
    return {p, end};
}

bool Value::IsNull() const { return p_ && end_ - p_ >= 4 && std::strncmp(p_, "null", 4) == 0; }

Value Value::Get(const char* key) const {
    if (!IsObject()) return {};
    const size_t key_len = std::strlen(key);
    const char* p = SkipWs(p_ + 1, end_);
    while (p < end_ && *p == '"') {
        const char* name = p + 1;
        const char* after = SkipString(p, end_);
        if (!after) return {};
        const bool match = static_cast<size_t>(after - 1 - name) == key_len && std::memcmp(name, key, key_len) == 0;
        p = SkipWs(after, end_);
        if (p >= end_ || *p != ':') return {};
        p = SkipWs(p + 1, end_);
        if (match) return {p, end_};
        p = SkipValue(p, end_);
        if (!p) return {};
        p = SkipWs(p, end_);
        if (p < end_ && *p == ',') p = SkipWs(p + 1, end_);
    }
    return {};
}

Value Value::At(int index) const {
    if (!IsArray() || index < 0) return {};
    const char* p = SkipWs(p_ + 1, end_);
    for (int i = 0; p < end_ && *p != ']'; ++i) {
        if (i == index) return {p, end_};
        p = SkipValue(p, end_);
        if (!p) return {};
        p = SkipWs(p, end_);
        if (p < end_ && *p == ',') p = SkipWs(p + 1, end_);
    }
    return {};
}

int Value::Size() const {
    if (!IsArray() && !IsObject()) return 0;
    const char* p = SkipWs(p_ + 1, end_);
    int n = 0;
    while (p < end_ && *p != ']' && *p != '}') {
        if (IsObject()) {
            p = SkipString(p, end_);
            if (!p) return n;
            p = SkipWs(p, end_);
            if (p >= end_ || *p != ':') return n;
            p = SkipWs(p + 1, end_);
        }
        p = SkipValue(p, end_);
        if (!p) return n;
        ++n;
        p = SkipWs(p, end_);
        if (p < end_ && *p == ',') p = SkipWs(p + 1, end_);
    }
    return n;
}

Value Value::Path(const char* path) const {
    Value v = *this;
    char key[48];
    while (*path && v.ok()) {
        if (*path == '.') {
            ++path;
            continue;
        }
        if (*path == '[') {
            v = v.At(std::atoi(path + 1));
            while (*path && *path != ']') ++path;
            if (*path) ++path;
            continue;
        }
        size_t n = 0;
        while (*path && *path != '.' && *path != '[' && n + 1 < sizeof(key)) key[n++] = *path++;
        key[n] = '\0';
        v = v.Get(key);
    }
    return v;
}

bool Value::Str(char* out, size_t size) const {
    if (!IsString() || size == 0) return false;
    size_t n = 0;
    const char* p = p_ + 1;
    while (p < end_ && *p != '"') {
        char buf[4];
        size_t len = 1;
        if (*p != '\\') {
            buf[0] = *p++;
        } else {
            if (p + 1 >= end_) return false;
            const char e = p[1];
            p += 2;
            switch (e) {
                case 'n': buf[0] = '\n'; break;
                case 't': buf[0] = '\t'; break;
                case 'r': buf[0] = '\r'; break;
                case 'b': buf[0] = '\b'; break;
                case 'f': buf[0] = '\f'; break;
                case 'u': {
                    if (end_ - p < 4) return false;
                    int cp = Hex4(p);
                    if (cp < 0) return false;
                    p += 4;
                    if (cp >= 0xD800 && cp < 0xDC00 && end_ - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                        const int lo = Hex4(p + 2);
                        if (lo >= 0xDC00 && lo < 0xE000) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            p += 6;
                        }
                    }
                    len = PutUtf8(static_cast<uint32_t>(cp), buf);
                    break;
                }
                default: buf[0] = e; break;  // \" \\ \/
            }
        }
        if (n + len >= size) {
            out[n] = '\0';
            return false;
        }
        std::memcpy(out + n, buf, len);
        n += len;
    }
    out[n] = '\0';
    return p < end_;
}

bool Value::Equals(const char* text) const {
    if (!IsString()) return false;
    const size_t len = std::strlen(text);
    return static_cast<size_t>(end_ - p_) > len + 1 && std::memcmp(p_ + 1, text, len) == 0 && p_[len + 1] == '"';
}

bool Value::Num(double* out) const {
    if (!p_ || !(*p_ == '-' || (*p_ >= '0' && *p_ <= '9'))) return false;
    char buf[32];
    const size_t n = std::min<size_t>(Length(), sizeof(buf) - 1);
    std::memcpy(buf, p_, n);
    buf[n] = '\0';
    *out = std::strtod(buf, nullptr);
    return true;
}

size_t Value::Length() const {
    if (!p_) return 0;
    const char* after = SkipValue(p_, end_);
    return after ? static_cast<size_t>(after - p_) : 0;
}

int Escape(const char* text, char* out, size_t size) {
    size_t n = 0;
    for (const char* p = text; *p; ++p) {
        const auto c = static_cast<unsigned char>(*p);
        char esc[8];
        size_t len = 1;
        esc[0] = static_cast<char>(c);
        if (c == '"' || c == '\\') {
            esc[0] = '\\';
            esc[1] = static_cast<char>(c);
            len = 2;
        } else if (c == '\n') {
            std::memcpy(esc, "\\n", 2);
            len = 2;
        } else if (c < 0x20) {
            static const char kHex[] = "0123456789abcdef";
            std::memcpy(esc, "\\u00", 4);
            esc[4] = kHex[c >> 4];
            esc[5] = kHex[c & 15];
            len = 6;
        }
        if (out) {
            if (n + len >= size) return -1;
            std::memcpy(out + n, esc, len);
        }
        n += len;
    }
    if (out) {
        if (n >= size) return -1;
        out[n] = '\0';
    }
    return static_cast<int>(n);
}

}  // namespace json
