// Both sides of the card's Noise against a published vector: noise <pattern> <prologue> <psk|-> <s i> <e i> <s r> <e r> <hash> (<payload> <ciphertext>)…, all in hex
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "anetlite/noise.h"
using V = std::vector<uint8_t>;
static V H(const char* s) { V r; for (; s[0] && s[1]; s += 2) { unsigned x; std::sscanf(s, "%2x", &x); r.push_back(x); } return r; }
int main(int n, char** a) {
    using namespace anetlite; const bool ik = !std::strcmp(a[1], "IK"); const auto p = ik ? NoisePattern::kIK : NoisePattern::kXXpsk3; const V pro = H(a[2]), psk = H(a[3]), si = H(a[4]), ei = H(a[5]), sr = H(a[6]), er = H(a[7]), hash = H(a[8]);
    uint8_t rs[32]; noise_public(sr.data(), rs); NoiseHandshake i, r; i.Start(p, true, pro.data(), pro.size(), si.data(), ik ? rs : nullptr, ik ? nullptr : psk.data(), ei.data()); r.Start(p, false, pro.data(), pro.size(), sr.data(), nullptr, ik ? nullptr : psk.data(), er.data());
    uint8_t ks[2][2][32]; uint64_t c[2] = {}; bool open = false; int bad = 0;
    for (int k = 9, m = 0; k + 1 < n; k += 2, ++m) {
        const V load = H(a[k]), want = H(a[k + 1]); uint8_t out[400], back[400]; const int who = m % 2;
        if (!open) { NoiseHandshake &x = who ? r : i, &y = who ? i : r; const int w = x.Write(load.data(), load.size(), out, sizeof out); bad += w != int(want.size()) || std::memcmp(out, want.data(), w); const int g = y.Read(out, w, back, sizeof back); bad += g != int(load.size()) || std::memcmp(back, load.data(), g); if (i.Done() && r.Done()) { open = true; i.Split(ks[0][0], ks[0][1]); r.Split(ks[1][0], ks[1][1]); bad += std::memcmp(i.Hash(), hash.data(), 32) || std::memcmp(r.Hash(), hash.data(), 32); } }
        else { noise_seal(ks[who][0], c[who], nullptr, 0, load.data(), load.size(), out); bad += std::memcmp(out, want.data(), want.size()) != 0; bad += !noise_open(ks[1 - who][1], c[who], nullptr, 0, out, want.size(), back) || std::memcmp(back, load.data(), load.size()); ++c[who]; }
    }
    // a changed byte anywhere ends the handshake
    for (int at = 0; at < 96 && ik; ++at) { NoiseHandshake x, y; x.Start(p, true, nullptr, 0, si.data(), rs, nullptr, ei.data()); y.Start(p, false, nullptr, 0, sr.data(), nullptr, nullptr, er.data()); uint8_t out[200], back[200]; const int w = x.Write(nullptr, 0, out, sizeof out); out[at] ^= 1; bad += y.Read(out, w, back, sizeof back) >= 0; }
    std::printf(bad ? "%d wrong\n" : "good\n", bad); return bad != 0;
}
