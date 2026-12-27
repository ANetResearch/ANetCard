#include "games/pocket_sound.h"

#include <algorithm>
#include <cstring>

#include "games/sound.h"

namespace games {
namespace {
constexpr int16_t kSteps[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
constexpr int8_t kTurns[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
// a turn of the held tone, 256 = one: a sine s, and a quarter of its cube on top
constexpr int kTurn = 64;
struct Wave { int16_t v[kTurn + 1]; };
constexpr Wave MakeWave() {
    Wave w{}; for (int i = 0; i <= kTurn; ++i) {
        double x = (i % kTurn) * 6.283185307179586 / kTurn; if (x > 3.141592653589793) x -= 6.283185307179586; double s = x, t = x; for (int k = 1; k < 12; ++k) t *= -x * x / ((2 * k) * (2 * k + 1)), s += t;
        const double y = (s + 0.25 * s * s * s) * 16384; w.v[i] = static_cast<int16_t>(y < 0 ? y - 0.5 : y + 0.5);
    } return w;
}
constexpr Wave kWave = MakeWave();
// Straight up to 0.6 of the limit, then bent, as the mixer of the full edition does it: 0.6 + 0.29 tanh((y - 0.6) / 0.29), for every sixteenth between 0.6 and 1.76 of the limit.
constexpr int16_t kBend[17] = {19661, 21988, 24052, 25696, 26898, 27722, 28262, 28606, 28821, 28954, 29036, 29085, 29116, 29134, 29145, 29152, 29156};
constexpr int kKnee = 19661, kStep = 2376;
inline int16_t Bent(int32_t x) { const int32_t y = x < 0 ? -x : x; if (y < kKnee) return static_cast<int16_t>(x); const int32_t d = y - kKnee, k = d / kStep; const int32_t z = k >= 16 ? kBend[16] : kBend[k] + (kBend[k + 1] - kBend[k]) * (d - k * kStep) / kStep; return static_cast<int16_t>(x < 0 ? -z : z); }
}  // namespace

bool PocketMixer::Open(const uint8_t* block, uint32_t size) {
    uint32_t n = 0; if (size < 4) return false; std::memcpy(&n, block, 4); if (n > 256 || 4 + n * sizeof(Grain) > size) return false;
    block_ = block; grains_ = reinterpret_cast<const Grain*>(block + 4); count_ = static_cast<int>(n); return true;
}
void PocketMixer::Start(const char* name, int n) {
    Tone t; if (!Resolve(name, n, 1, &t)) return; const char* what = games::NameOf(t); const Grain *g = nullptr, *like = nullptr;
    for (int i = 0; i < count_ && !g; ++i) if (!std::strncmp(grains_[i].name, what, sizeof grains_[i].name)) { like = grains_ + i; if ((grains_[i].step & 15) == t.step) g = like; }
    // The content in the program is without some long sounds that are heard seldom (tools/gen_tidings.py): something like them takes their place.
    static constexpr const char* kLike[][2] = {{"lit", "home"}, {"lamp-on", "tick"}, {"fanfare", "new"}, {"old", "perfect"}, {"thunder-near", "thunder"}, {"morning", "home"}, {"postmark", "stamp"}, {"place", "drop"}, {"friend", "new"}, {"foghorn", "gulp"}};
    if (!g && !like) for (const auto& q : kLike) if (!std::strcmp(q[0], what)) for (int i = 0; i < count_ && !like; ++i) if (!std::strncmp(grains_[i].name, q[1], sizeof grains_[i].name)) like = grains_ + i;
    if (!g && !(g = like)) { ++missed; return; }
    const uint32_t i = in_.load(); if (i - out_.load() >= 8) return; q_[i & 7] = {g, static_cast<uint32_t>(t.lean * (65536 >> (g->step >> 4))), static_cast<int32_t>(t.loud * 4096)}; in_.store(i + 1);
}
void PocketMixer::Hold(float hz, float level, float noise) { pitch_.store(static_cast<int32_t>(hz * (4294967296.0f / kSoundRate))); level_.store(static_cast<int32_t>(level * 1048576)); noise_.store(static_cast<int32_t>(noise * 256)); }
inline void PocketMixer::Next(Voice& v) {
    v.was = v.now; if (v.at >= v.n) { v.data = nullptr; return; }
    const int c = v.data[v.at >> 1] >> (v.at & 1 ? 4 : 0) & 15, s = kSteps[v.index]; ++v.at; int d = s >> 3; if (c & 1) d += s >> 2; if (c & 2) d += s >> 1; if (c & 4) d += s;
    v.now = static_cast<int16_t>(std::clamp(c & 8 ? v.now - d : v.now + d, -32768, 32767)); v.index = static_cast<uint8_t>(std::clamp(v.index + kTurns[c & 7], 0, 88));
}
bool PocketMixer::Mix(int16_t* out, int n) {
    if (stop_.exchange(false)) { for (Voice& v : v_) v.data = nullptr; out_.store(in_.load()); level_.store(0); }
    for (uint32_t i = out_.load(); i != in_.load(); ++i) {
        const Order o = q_[i & 7]; out_.store(i + 1); Voice* w = &v_[0]; uint32_t best = 0;      // a free one, or the one with the least left to play
        for (Voice& v : v_) { const uint32_t left = v.data ? ~(v.n - v.at) : ~0u; if (left >= best) best = left, w = &v; }
        *w = Voice{}; w->data = block_ + o.grain->at; w->n = o.grain->n; w->step = o.step; w->gain = o.gain; w->index = std::min<uint8_t>(88, o.grain->begin); Next(*w);
    }
    bool any = false; std::fill(mix_, mix_ + n, 0);
    for (Voice& v : v_) {
        if (!v.data) continue; any = true;
        for (int i = 0; i < n; ++i) {
            mix_[i] += ((v.was + ((v.now - v.was) * static_cast<int32_t>(v.part >> 4) >> 12)) * v.gain) >> 11;      // samples have 16384 for one, the sum has 32768
            for (v.part += v.step; v.part >= 65536 && v.data; v.part -= 65536) Next(v);
            if (!v.data) break;
        }
    }
    const int32_t lev = level_.load(), inc = pitch_.load(), nz = noise_.load();
    if (lev > 0 || lev_ > 524) {
        any = true;
        for (int i = 0; i < n; ++i) {
            lev_ += (lev - lev_) / 512; inc_ += (inc - inc_) / 256; phase_ += static_cast<uint32_t>(inc_);
            dice_ ^= dice_ << 13; dice_ ^= dice_ >> 17; dice_ ^= dice_ << 5; low_ += ((static_cast<int32_t>(dice_) >> 16) - low_) * 90 >> 8;
            const uint32_t k = phase_ >> 26; const int32_t f = static_cast<int32_t>(phase_ >> 18 & 255), tone = (kWave.v[k] * (256 - f) + kWave.v[k + 1] * f) >> 7;      // 32768 for one
            const int32_t s = (tone * (256 - nz) + (low_ * 45 >> 5) * nz) >> 8; mix_[i] += static_cast<int32_t>((lev_ >> 6) * (s >> 1)) >> 13;
        }
    }
    for (int i = 0; i < n; ++i) out[i] = Bent(mix_[i]);
    return any;
}
}  // namespace games
