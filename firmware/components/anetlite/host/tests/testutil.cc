#include "testutil.h"

#include <fstream>
#include <sstream>

namespace t {

int g_failures = 0;
int g_checks = 0;

std::string hex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    s.reserve(2 * n);
    for (size_t i = 0; i < n; ++i) { s.push_back(d[p[i] >> 4]); s.push_back(d[p[i] & 15]); }
    return s;
}

std::vector<uint8_t> unhex(const std::string& s) {
    std::vector<uint8_t> out;
    auto v = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i + 1 < s.size(); i += 2) out.push_back(static_cast<uint8_t>(v(s[i]) * 16 + v(s[i + 1])));
    return out;
}

std::string read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool write_file(const std::string& path, const uint8_t* p, size_t n) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(p, 1, n, f) == n;
    fclose(f);
    return ok;
}

static J g_null;

const J& J::operator[](const char* k) const {
    for (auto& kv : obj)
        if (kv.first == k) return *kv.second;
    return g_null;
}
const J& J::at(size_t i) const { return i < arr.size() ? *arr[i] : g_null; }
bool J::has(const char* k) const {
    for (auto& kv : obj)
        if (kv.first == k) return true;
    return false;
}

struct P {
    const std::string& s;
    size_t i = 0;
    void ws() { while (i < s.size() && isspace(static_cast<unsigned char>(s[i]))) ++i; }
    std::string str() {
        std::string out;
        ++i;  // "
        while (i < s.size() && s[i] != '"') {
            if (s[i] == '\\') {
                ++i;
                char c = s[i++];
                switch (c) {
                    case 'n': out.push_back('\n'); break;
                    case 't': out.push_back('\t'); break;
                    case 'r': out.push_back('\r'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'u': {
                        unsigned cp = std::stoul(s.substr(i, 4), nullptr, 16);
                        i += 4;
                        if (cp >= 0xd800 && cp <= 0xdbff && s[i] == '\\') {
                            unsigned lo = std::stoul(s.substr(i + 2, 4), nullptr, 16);
                            i += 6;
                            cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                        }
                        if (cp < 0x80) out.push_back(static_cast<char>(cp));
                        else if (cp < 0x800) { out.push_back(static_cast<char>(0xc0 | (cp >> 6))); out.push_back(static_cast<char>(0x80 | (cp & 63))); }
                        else if (cp < 0x10000) { out.push_back(static_cast<char>(0xe0 | (cp >> 12))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 63))); out.push_back(static_cast<char>(0x80 | (cp & 63))); }
                        else { out.push_back(static_cast<char>(0xf0 | (cp >> 18))); out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 63))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 63))); out.push_back(static_cast<char>(0x80 | (cp & 63))); }
                        break;
                    }
                    default: out.push_back(c);
                }
            } else {
                out.push_back(s[i++]);
            }
        }
        ++i;
        return out;
    }
    JP val() {
        ws();
        auto j = std::make_shared<J>();
        char c = s[i];
        if (c == '{') {
            j->kind = J::Obj;
            ++i;
            ws();
            if (s[i] == '}') { ++i; return j; }
            for (;;) {
                ws();
                std::string k = str();
                ws();
                ++i;  // :
                j->obj.emplace_back(k, val());
                ws();
                if (s[i] == ',') { ++i; continue; }
                ++i;
                break;
            }
        } else if (c == '[') {
            j->kind = J::Arr;
            ++i;
            ws();
            if (s[i] == ']') { ++i; return j; }
            for (;;) {
                j->arr.push_back(val());
                ws();
                if (s[i] == ',') { ++i; continue; }
                ++i;
                break;
            }
        } else if (c == '"') {
            j->kind = J::Str;
            j->raw = str();
        } else if (s.compare(i, 4, "true") == 0) {
            j->kind = J::Bool; j->b = true; i += 4;
        } else if (s.compare(i, 5, "false") == 0) {
            j->kind = J::Bool; i += 5;
        } else if (s.compare(i, 4, "null") == 0) {
            i += 4;
        } else {
            j->kind = J::Num;
            size_t st = i;
            while (i < s.size() && (isdigit(static_cast<unsigned char>(s[i])) || s[i] == '-' || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+')) ++i;
            j->raw = s.substr(st, i - st);
            j->num = strtod(j->raw.c_str(), nullptr);
        }
        return j;
    }
};

JP parse_json(const std::string& text) {
    P p{text};
    return p.val();
}

JP load_json(const std::string& path) {
    std::string s = read_file(path);
    if (s.empty()) {
        fprintf(stderr, "cannot read %s\n", path.c_str());
        exit(2);
    }
    return parse_json(s);
}

std::string core_dir() {
    const char* e = getenv("ANETCORE_DIR");
    return e ? e : "build/anetcore";
}

std::string testdata_dir() {
    const char* e = getenv("ANETLITE_TESTDATA");
    return e ? e : "tests/testdata";
}

}  // namespace t
