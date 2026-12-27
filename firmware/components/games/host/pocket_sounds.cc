// The sounds of the pocket edition of "Tidings" as one block of its packed file:  pocket_sounds <content/tidings/pocket.snd>
// Every sound is made by the synthesis of the full edition, cut where its end can no longer be heard, taken at 8000 or 4000 samples a second when nothing is lost by it, and packed
// to four bits. Then tools/gen_tidings.py takes the block into content/tidepock.pak. With a second argument (a folder) the sounds are also written there to listen to, as the
// pocket plays them, and with the noise that packing has added.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "games/pocket_sound.h"
#include "games/sound.h"
using namespace games;
namespace {
constexpr int kSteps[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
constexpr int kTurns[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
std::vector<uint8_t> Packed(const std::vector<int>& x, int index, double* noise) {
    std::vector<uint8_t> o((x.size() + 1) / 2); int now = 0; double e = 0, a = 1;
    for (size_t i = 0; i < x.size(); ++i) {
        const int s = kSteps[index]; int d = x[i] - now, c = 0; if (d < 0) c = 8, d = -d; if (d >= s) c |= 4, d -= s; if (d >= s >> 1) c |= 2, d -= s >> 1; if (d >= s >> 2) c |= 1;
        int t = s >> 3; if (c & 1) t += s >> 2; if (c & 2) t += s >> 1; if (c & 4) t += s; now = std::clamp(c & 8 ? now - t : now + t, -32768, 32767); index = std::clamp(index + kTurns[c & 7], 0, 88);
        o[i >> 1] |= c << (i & 1 ? 4 : 0); e += std::pow(now - x[i], 2.0); a += std::pow(x[i], 2.0);
    }
    *noise = 10 * std::log10(e / a + 1e-9); return o;
}
}  // namespace
int main(int n, char** v) {
    if (n < 2) return 1;
    // the names as the game calls them, with the numbers it uses where these are sounds of their own
    static const struct { const char* name; int step; } all[] = {{"flee", 0}, {"run", 0}, {"wheel", 5}, {"splash", 0}, {"splash", 1}, {"perfect", 0}, {"bob", 0}, {"tick", 0}, {"tick", 1}, {"strike", 0}, {"stamp", 0}, {"page", 0}, {"old", 0}, {"pluck", 10}, {"pluck-low", 0}, {"pulse-low", 0},
        {"notice", 0}, {"gulp", 0}, {"friend", 0}, {"fanfare", 1}, {"drip", 0}, {"dive", 0}, {"dip", 0}, {"dip-small", 0}, {"count", 0}, {"count", 1}, {"count", 2}, {"count", 3}, {"count", 4}, {"count", 5}, {"count", 6}, {"count", 7}, {"count", 8}, {"count", 9}, {"whoosh", 0}, {"thunder", 0}, {"thunder", 1}, {"strain", 0}, {"snap", 0},
        {"slap", 0}, {"reel-in", 0}, {"radio-on", 0}, {"radio-off", 0}, {"place", 0}, {"paper", 0}, {"morning", 0}, {"lift", 0}, {"home", 0}, {"gull", 0}, {"foghorn", 0}, {"drop", 0}, {"drag", 0}, {"creak-rod", 0}, {"coin", 0}, {"new", 0}, {"nope", 0}, {"say-boat", 0}, {"say-jules", 0}, {"say-seven", 0}, {"say-dou", 0}, {"say-xiaohong", 0}, {"say-henrietta", 0}, {"postmark", 0}, {"lamp-on", 0}, {"lit", 0},
        // the harbour and what is behind it
        {"door", 0}, {"built", 0}, {"set-out", 0}, {"step", 0}, {"step", 1}, {"cat", 0}, {"chat", 0}, {"horn", 0}, {"bubbles", 0}, {"frog", 0}, {"letter", 0}, {"creak", 0}};
    std::vector<Grain> rows; std::vector<uint8_t> data; std::map<std::string, bool> have;
    for (const auto& q : all) {
        Tone t; if (!Resolve(q.name, q.step, 1, &t)) { std::printf("missing: %s\n", q.name); return 1; } const std::string name = NameOf(t), key = name + "/" + std::to_string(t.step); if (have[key]) continue; have[key] = true; if (name.size() > 13) { std::printf("too long: %s\n", name.c_str()); return 1; }
        const Pcm* p = Take(t); int len = p->n; std::vector<int> x(p->data, p->data + len);
        { double most = 0, tail = 0; for (int s : x) most += double(s) * s; const bool rings = len > 8000; const int fade = rings ? 2400 : 160; while (len > 800 && tail < most * (rings ? 1.2e-3 : 1.5e-5)) --len, tail += double(x[len]) * x[len]; len = std::min(p->n, len + fade / 2); x.resize(len); for (int i = 0; i < fade && i < len; ++i) x[len - 1 - i] = x[len - 1 - i] * i / fade; }      // the end that nobody hears on a small speaker; what rings on for a second or two is led out softly a little earlier
        // Half the samples when nearly nothing lies above what they can hold, and half of them again: a filter of 95 taps keeps the rest. (4000 only for what is very low: the pocket draws straight lines between the samples.)
        int half = 0; std::vector<int> y = x; double whole = 1, high = 0; for (int s : x) whole += double(s) * s;
        for (int k = 1; k <= 2 && len >= (k == 1 ? 700 : 3000); ++k) {
            const double cut = k == 1 ? 3520 : 900; std::vector<double> h(95); double sum = 0; for (int i = 0; i < 95; ++i) { const int q = i - 47; h[i] = (q ? std::sin(6.2831853 * cut / 16000 * q) / (3.14159265 * q) : 2 * cut / 16000) * (0.42 - 0.5 * std::cos(6.2831853 * i / 94) + 0.08 * std::cos(12.5663706 * i / 94)); sum += h[i]; } for (double& c : h) c /= sum;
            std::vector<int> low(len); double lost = 0; for (int i = 0; i < len; ++i) { double z = 0; for (int q = 0; q < 95; ++q) if (const int j = i + q - 47; j >= 0 && j < len) z += h[q] * x[j]; low[i] = static_cast<int>(std::clamp(std::lround(z), -32768l, 32767l)); lost += std::pow(x[i] - z, 2.0); }
            if (k == 1) high = lost; if (lost / whole > (k == 1 ? (len < 9600 ? 0.06 : 0.12) : 0.004)) break; half = k; y.clear(); for (int i = 0; i < len; i += 1 << k) y.push_back(low[i]);
        }
        double noise = 0, best = 99; int from = 0; for (int i = 0; i < 89; ++i) if (Packed(y, i, &noise); noise < best) best = noise, from = i;      // a sound that begins with a crack would lose it otherwise
        const std::vector<uint8_t> o = Packed(y, from, &noise); Grain g{}; std::strncpy(g.name, name.c_str(), 13); g.step = static_cast<uint8_t>(t.step | half << 4); g.begin = static_cast<uint8_t>(from); g.at = static_cast<uint32_t>(data.size()); g.n = static_cast<uint32_t>(y.size()); rows.push_back(g); data.insert(data.end(), o.begin(), o.end());
        std::printf("%-12s %d  %5d ms of %5d  %5.1f %% above 3.5 kHz  %5d  %6zu bytes  noise %5.1f dB\n", name.c_str(), t.step, len / 16, p->n / 16, 100 * high / whole, 16000 >> half, o.size(), noise);
    }
    const uint32_t count = static_cast<uint32_t>(rows.size()), head = 4 + count * sizeof(Grain); for (Grain& g : rows) g.at += head;
    std::vector<uint8_t> block(head); std::memcpy(block.data(), &count, 4); std::memcpy(block.data() + 4, rows.data(), count * sizeof(Grain)); block.insert(block.end(), data.begin(), data.end());
    FILE* f = std::fopen(v[1], "wb"); if (!f) return 1; std::fwrite(block.data(), 1, block.size(), f); std::fclose(f); std::printf("%u sounds, %zu bytes\n", count, block.size());
    if (n < 3) return 0;
    PocketMixer a; if (!a.Open(block.data(), static_cast<uint32_t>(block.size()))) return 1; Mixer b;
    for (const auto& q : all) {      // the two mixers side by side
        Tone t; Resolve(q.name, q.step, 1, &t); b.Start(Take(t), t.loud, t.lean); a.Start(q.name, q.step); std::vector<int16_t> x, y; int16_t s[240]; double e = 0, w = 1; int peak = 0;
        for (int k = 0; k < 300; ++k) { const bool more = b.Mix(s, 240); x.insert(x.end(), s, s + 240); a.Mix(s, 240); y.insert(y.end(), s, s + 240); if (!more) break; }
        for (size_t i = 0; i < x.size(); ++i) { double best = 1e18; for (int d = -2; d <= 2; ++d) if (const long j = static_cast<long>(i) + d; j >= 0 && j < static_cast<long>(y.size())) best = std::min(best, std::pow(x[i] - y[j], 2.0)); e += best; w += double(x[i]) * x[i]; peak = std::max(peak, std::abs(static_cast<int>(y[i]))); }
        std::printf("%-12s %d  against the full mixer %6.1f dB  peak %5.1f dB\n", q.name, q.step, 10 * std::log10(e / w), 20 * std::log10(peak / 32768.0 + 1e-9));
        const std::string at = std::string(v[2]) + "/" + q.name + std::to_string(q.step) + ".wav"; FILE* o = std::fopen(at.c_str(), "wb"); if (!o) continue; const uint32_t bytes = static_cast<uint32_t>(y.size() * 2), h[11] = {0x46464952, 36 + bytes, 0x45564157, 0x20746d66, 16, 0x00010001, kSoundRate, kSoundRate * 2, 0x00100002, 0x61746164, bytes}; std::fwrite(h, 4, 11, o); std::fwrite(y.data(), 2, y.size(), o); std::fclose(o);
    }
    for (const auto& q : {std::pair{0.03f, 1.0f}, {0.04f, 0.4f}, {0.05f, 0.0f}}) { a.Hold(400, q.first, q.second); b.Hold(400, q.first, q.second); double x = 0, y = 0; int16_t s[240]; for (int k = 0; k < 200; ++k) { a.Mix(s, 240); if (k > 100) for (int16_t c : s) x += double(c) * c; b.Mix(s, 240); if (k > 100) for (int16_t c : s) y += double(c) * c; } std::printf("held tone, level %.2f noise %.1f: %.2f dB against the full mixer\n", q.first, q.second, 10 * std::log10(x / y)); }
    return 0;
}
