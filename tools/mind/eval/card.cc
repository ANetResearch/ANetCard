// The card's own code for memories, for the test of the quality on a computer (run.py calls it):
//   card rules                               the prompt
//   card keep <vault> <unix time> <source>   reads the answer of the model from standard input and stores what it holds, as the card does
//   card list <vault>                        every living memory as a line of JSON
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include "../../../firmware/main/mind_keep.h"
using namespace mind;
static void Rand(uint8_t* p, size_t n) { while (n--) *p++ = std::rand(); }
static std::string In() { std::string s; char b[4096]; size_t n; while ((n = std::fread(b, 1, sizeof b, stdin)) > 0) s.append(b, n); return s; }
static std::string J(const char* s) { std::string r = "\""; for (; *s; ++s) { if (*s == '"' || *s == '\\') r += '\\'; if (static_cast<unsigned char>(*s) >= 32) r += *s; } return r + "\""; }
static bool Show(const Memory& m, void*) { std::printf("{\"id\":%u,\"at\":%u,\"kind\":\"%s\",\"sens\":\"%s\",\"text\":%s,\"why\":%s,\"from\":%s}\n", m.id, m.at, KindName(m.kind), SensName(m.sens), J(m.text).c_str(), J(m.why).c_str(), J(m.source).c_str()); return true; }
int main(int argc, char** argv) {
    const std::string op = argc > 1 ? argv[1] : "";
    if (op == "rules") { std::puts(KeepRules()); return 0; }
    if (argc < 3) return 2;
    uint8_t key[32] = {1};
    Vault v;
    if (!v.Open(argv[2], key, Rand)) { std::fprintf(stderr, "the vault does not open\n"); return 1; }
    if (op == "list") return v.Each(Show, nullptr) ? 0 : 1;
    if (op == "keep" && argc == 5) {
        auto m = std::make_unique<Memory[]>(6);
        const int n = ReadKeep(In().c_str(), m.get(), 6);
        for (int i = 0; i < n; ++i) { m[i].at = std::strtoul(argv[3], nullptr, 10); std::snprintf(m[i].source, sizeof m[i].source, "%s", argv[4]); v.Add(&m[i]); }
        return 0;
    }
    return 2;
}
