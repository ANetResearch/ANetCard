// Host test helpers: a tiny test runner and a small JSON DOM for reading the
// ANetCore golden vector files (test-only code; the library has its own
// streaming JSON tokenizer).
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace t {

extern int g_failures;
extern int g_checks;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        ++t::g_checks;                                                              \
        if (!(cond)) {                                                              \
            ++t::g_failures;                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
        }                                                                           \
    } while (0)

#define CHECK_EQ_HEX(bytes_ptr, len, hexstr)                                        \
    do {                                                                            \
        ++t::g_checks;                                                              \
        std::string _h = t::hex(bytes_ptr, len);                                    \
        if (_h != std::string(hexstr)) {                                            \
            ++t::g_failures;                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n  got  %s\n  want %s\n", __FILE__,      \
                    __LINE__, #bytes_ptr, _h.c_str(), std::string(hexstr).c_str()); \
        }                                                                           \
    } while (0)

std::string hex(const uint8_t* p, size_t n);
std::vector<uint8_t> unhex(const std::string& s);
std::string read_file(const std::string& path);
bool write_file(const std::string& path, const uint8_t* p, size_t n);

struct J;
using JP = std::shared_ptr<J>;
struct J {
    enum Kind { Null, Bool, Num, Str, Arr, Obj } kind = Null;
    bool b = false;
    double num = 0;
    std::string raw;  // number text or string
    std::vector<JP> arr;
    std::vector<std::pair<std::string, JP>> obj;
    const J& operator[](const char* k) const;
    const J& at(size_t i) const;
    bool has(const char* k) const;
    const std::string& s() const { return raw; }
    std::vector<uint8_t> bytes() const { return unhex(raw); }
    uint64_t u() const { return strtoull(raw.c_str(), nullptr, 10); }
    size_t size() const { return kind == Arr ? arr.size() : obj.size(); }
};
JP parse_json(const std::string& text);
JP load_json(const std::string& path);

// Root of the ANetCore v0.16.2 tree (env ANETCORE_DIR).
std::string core_dir();
// This library's own vectors, tests/testdata (env ANETLITE_TESTDATA).
std::string testdata_dir();

}  // namespace t
