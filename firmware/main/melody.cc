// The pairing tune; see melody.h.
#include "melody.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "assets/melody_data.h"

namespace melody {
namespace {

constexpr int kTable = 512;

// One cycle with the given harmonic amplitudes, normalised to full scale
// (two passes: no scratch buffer).
float Sample(const float* amp, int count, int i) {
    float v = 0;
    for (int k = 1; k <= count; ++k) {
        if (amp[k - 1] != 0) v += amp[k - 1] * std::sin(2.0f * static_cast<float>(M_PI) * k * i / kTable);
    }
    return v;
}

void Build(int16_t* out, const float* amp, int count) {
    float peak = 1e-6f;
    for (int i = 0; i < kTable; ++i) peak = std::max(peak, std::fabs(Sample(amp, count, i)));
    for (int i = 0; i < kTable; ++i) out[i] = static_cast<int16_t>(Sample(amp, count, i) / peak * 32000.0f);
}

uint32_t StepFor(int midi, uint32_t rate) {
    const double hz = 440.0 * std::pow(2.0, (midi - 69) / 12.0);
    return static_cast<uint32_t>(hz * 4294967296.0 / rate);
}

}  // namespace

bool Player::Begin(uint32_t rate, float speed) {
    End();
    tables_ = static_cast<int16_t*>(std::malloc(3 * kTable * sizeof(int16_t)));
    if (!tables_) return false;
    // Lead: square, odd harmonics to the 9th (the highest note, B♭5, stays below 9 kHz).
    float a[15] = {};
    for (int k = 1; k <= 9; k += 2) a[k - 1] = 1.0f / k;
    Build(tables_, a, 9);
    // Chords: 25 % pulse to the 7th harmonic.
    for (int k = 1; k <= 15; ++k) a[k - 1] = 0;
    for (int k = 1; k <= 7; ++k) a[k - 1] = std::sin(static_cast<float>(M_PI) * k * 0.25f) / k;
    Build(tables_ + kTable, a, 7);
    // Bass: square to the 15th; a small speaker plays its upper harmonics
    // and the ear supplies the fundamental.
    for (int k = 1; k <= 15; ++k) a[k - 1] = (k % 2) ? 1.0f / k : 0.0f;
    Build(tables_ + 2 * kTable, a, 15);
    rate_ = rate;
    const double cell = rate * 60.0 / (melody_data::kBpm * speed) / 4.0;
    cell_q16_ = static_cast<uint64_t>(cell * 65536.0);
    pos_ = 0;
    next_cell_ = 0;
    lead_i_ = bass_i_ = chord_i_ = 0;
    lead_ = bass_ = chord_[0] = chord_[1] = Voice{};
    finished_ = false;
    return true;
}

void Player::End() {
    std::free(tables_);
    tables_ = nullptr;
}

void Player::Start(Voice& v, const int16_t* table, int midi, int32_t level, uint32_t length, uint32_t attack_samples,
                   int32_t decay_q16) {
    v.table = table;
    v.step = StepFor(midi, rate_);
    if (!v.on) v.phase = 0;
    v.env = v.on ? v.env / 2 : 0;   // a re-attack dips first, as the recording does
    v.attack = 32767 / static_cast<int32_t>(std::max<uint32_t>(attack_samples, 1));
    v.decay_q16 = decay_q16;
    v.off_at = pos_ + length;
    v.level = level;
    v.on = true;
}

void Player::Events(uint32_t cell) {
    using namespace melody_data;
    const uint32_t c = static_cast<uint32_t>(cell_q16_ >> 16);
    const uint32_t ms = rate_ / 1000;
    while (lead_i_ < static_cast<int>(sizeof(kLead) / sizeof(kLead[0])) && kLead[lead_i_].cell == cell) {
        const auto& n = kLead[lead_i_++];
        Start(lead_, tables_, n.midi, 6000, n.length * c - 8 * ms, 4 * ms, 65536);
    }
    while (bass_i_ < static_cast<int>(sizeof(kBass) / sizeof(kBass[0])) && kBass[bass_i_].cell == cell) {
        const auto& n = kBass[bass_i_++];
        const uint32_t cells = std::min<uint32_t>(std::max<uint32_t>(n.length, 2), 3);
        Start(bass_, tables_ + 2 * kTable, n.midi, 4500, cells * c * 85 / 100, 4 * ms, 65449);   // decays over 0.5 s
    }
    while (chord_i_ < static_cast<int>(sizeof(kChords) / sizeof(kChords[0])) && kChords[chord_i_].cell == cell) {
        const auto& n = kChords[chord_i_++];
        const uint32_t length = std::min<uint32_t>(c * 3 / 2, 200 * ms);
        if (n.a) Start(chord_[0], tables_ + kTable, n.a, 2200, length, 30 * ms, 65173);   // 120 ms decay
        if (n.b) Start(chord_[1], tables_ + kTable, n.b, 2200, length, 30 * ms, 65173);
    }
}

int32_t Player::Next(Voice& v) {
    if (!v.on) return 0;
    if (pos_ < v.off_at) {
        if (v.attack) {
            v.env += v.attack;
            if (v.env >= 32767) {
                v.env = 32767;
                v.attack = 0;
            }
        } else if ((pos_ & 31) == 0 && v.decay_q16 != 65536) {
            v.env = static_cast<int32_t>((static_cast<int64_t>(v.env) * v.decay_q16) >> 16);
        }
    } else {
        v.env -= 32767 / static_cast<int32_t>(rate_ / 100);   // 10 ms release
        if (v.env <= 0) {
            v.env = 0;
            v.on = false;
            return 0;
        }
    }
    const uint32_t i = v.phase >> 23;
    const int32_t frac = static_cast<int32_t>((v.phase >> 7) & 0xffff);
    const int32_t s0 = v.table[i], s1 = v.table[(i + 1) & (kTable - 1)];
    const int32_t s = s0 + (((s1 - s0) * frac) >> 16);
    v.phase += v.step;
    return static_cast<int32_t>((static_cast<int64_t>(s) * v.env >> 15) * v.level >> 15);
}

void Player::Mix(int16_t* out, int n, int gain) {
    if (!tables_) return;
    for (int i = 0; i < n; ++i) {
        const uint32_t due = static_cast<uint32_t>((static_cast<uint64_t>(next_cell_) * cell_q16_) >> 16);
        if (pos_ >= due) {
            if (next_cell_ <= melody_data::kCells) Events(next_cell_);
            ++next_cell_;
        }
        const int32_t v = Next(lead_) + Next(bass_) + Next(chord_[0]) + Next(chord_[1]);
        const int32_t mixed = out[i] + v * gain / 256;
        out[i] = static_cast<int16_t>(std::clamp<int32_t>(mixed, -32767, 32767));
        ++pos_;
    }
    finished_ = next_cell_ > melody_data::kCells + 4 && !lead_.on && !bass_.on && !chord_[0].on && !chord_[1].on;
}

uint32_t Player::SamplesToBeat() const {
    const int beat = (next_cell_ + 3) / 4 * 4;
    const uint32_t at = static_cast<uint32_t>((static_cast<uint64_t>(beat) * cell_q16_) >> 16);
    return at > pos_ ? at - pos_ : 0;
}

}  // namespace melody
