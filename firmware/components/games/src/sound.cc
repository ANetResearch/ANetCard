#include "games/sound.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#if ESP_PLATFORM
#include <esp_heap_caps.h>
#include <esp_timer.h>
#else
#include <chrono>
#endif

namespace games {
namespace {

struct Part { char kind; int8_t count; int16_t path; int8_t points; float v[12]; };
struct Entry { const char* name; int16_t loud; int8_t steps; int16_t part; int8_t parts; };
struct Pair { const char *name, *a, *b; };
#include "sound_data.inc"
constexpr int kOwn = sizeof kSounds / sizeof *kSounds, kLouds = sizeof kLoud / sizeof *kLoud;
// a second table, for one game: name, loudness and first part in a line, its further parts in lines without a name
struct TideRow { const char* name; float loud; Part part; };
#include "sound_tide.inc"
constexpr int kTideRowsN = sizeof kTideRows / sizeof *kTideRows;
constexpr int TideCount() { int n = 0; for (const TideRow& r : kTideRows) n += r.name != nullptr; return n; }
struct TideTable { Entry e[TideCount()]; };
constexpr TideTable Index() { TideTable t{}; int n = -1; for (int i = 0; i < kTideRowsN; ++i) { if (kTideRows[i].name) ++n, t.e[n] = {kTideRows[i].name, static_cast<int16_t>(kLouds + n), 1, static_cast<int16_t>(i), 0}; ++t.e[n].parts; } return t; }
constexpr TideTable kTide = Index();
struct TideLoud { float v[TideCount()]; };      // apart from the rows: the pocket edition has recorded sounds, asks only for this, and leaves the rows out of its program
constexpr TideLoud Louds() { TideLoud t{}; int n = 0; for (const TideRow& r : kTideRows) if (r.name) t.v[n++] = r.loud; return t; }
constexpr TideLoud kTideLoud = Louds();
constexpr int kCount = kOwn + TideCount();
const Entry& Of(int i) { return i < kOwn ? kSounds[i] : kTide.e[i - kOwn]; }
bool Second(const Entry& e) { return e.loud >= kLouds; }
float LoudOf(const Entry& e, int step) { return Second(e) ? kTideLoud.v[e.loud - kLouds] : kLoud[e.loud + step]; }
constexpr float kPi2 = 6.2831853f, kNone = 1e8f;      // kNone and more: not given
constexpr int kTakes = 3;                              // of the sounds that come often no two presses are alike
constexpr int R = kSoundRate;

void* Large(size_t bytes) {
#if ESP_PLATFORM
    return heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM);
#else
    return std::calloc(1, bytes);
#endif
}

uint32_t dice = 0x9e3779b9;
float Rnd() { dice ^= dice << 13; dice ^= dice >> 17; dice ^= dice << 5; return dice * (1.0f / 4294967296.0f); }
float Hiss() { const float a = Rnd(), b = Rnd(); return (a + b + Rnd() - 1.5f) * 2; }

int Semis(int i) { static constexpr int k[5] = {0, 2, 4, 7, 9}; const int o = i >= 0 ? i / 5 : -((4 - i) / 5); return 12 * o + k[i - o * 5]; }
float Pitch(float s) { const int k = static_cast<int>(std::floor(s)); return 261.6256f * std::exp2((Semis(k) + (s - k) * (Semis(k + 1) - Semis(k))) / 12); }

void Biquad(float* x, int n, bool high, float f) {
    if (f > 0.46f * R) return;
    const float w = kPi2 * f / R, c = std::cos(w), a = std::sin(w) * 0.70710678f, m = 1 + a, b0 = (high ? 1 + c : 1 - c) / 2 / m, b1 = (high ? -2 : 2) * b0, a1 = -2 * c / m, a2 = (1 - a) / m;
    float p = 0, q = 0;
    for (int i = 0; i < n; ++i) { const float v = x[i], y = b0 * v + p; p = b1 * v - a1 * y + q; q = b0 * v - a2 * y; x[i] = y; }
}

// Adds a part to y (n samples), beginning at `at` seconds. Returns nothing: what does not fit is cut.
struct Bench { float* y; int n; float* t; int tn; };      // t: room for one part
int Length(char kind, const float* v, const float* path, int points) {
    switch (kind) {
        case 'n': return static_cast<int>(std::ceil((v[0] + 7 * v[1] + 0.004f) * R));
        case 's': return static_cast<int>(std::ceil(((v[4]) + 7 * v[1]) * R));
        case 'p': return static_cast<int>((v[1] + v[6]) * R);
        default: return static_cast<int>(path[(points - 1) * 3] * R);
    }
}
void Burst(float* x, int n, const float* v) {      // rise, dying, from, to, level
    const int up = static_cast<int>(v[0] * R); const float k = std::exp(-1 / (v[1] * R)), a = v[4]; float e = a;
    for (int i = 0; i < n; ++i) { if (i < up) x[i] = Hiss() * a * i / up; else { x[i] = Hiss() * e; e *= k; } }
    Biquad(x, n, true, v[2]); Biquad(x, n, false, v[3]);
}
void Body(float* x, int n, const float* v) {       // pitch, dying, level, bend, rise
    const float w = kPi2 * v[0] / R, k = std::exp(-1 / (v[1] * R)), a = v[2], bend = v[3]; const int up = static_cast<int>(v[4] * R);
    if (v[0] > 0.48f * R) { std::fill(x, x + n, 0.0f); return; }
    float e = 1, c = 1, s = 0;
    if (bend != 0) for (int i = 0; i < n; ++i) { x[i] = a * e * std::sin(std::fmod(w * (i + bend * v[1] * R * (1 - e)), kPi2)); e *= k; }
    else { const float cw = std::cos(w), sw = std::sin(w); for (int i = 0; i < n; ++i) { x[i] = a * e * s; e *= k; const float z = c * cw - s * sw; s = s * cw + c * sw; c = z; } }
    for (int i = 0; i < up && i < n; ++i) x[i] *= static_cast<float>(i) / up;
}
void Pulse(float* x, int n, const float* v) {      // step, length, level, duty, decay, sustain, release, bright, from, glide, tremolo
    const float to = Pitch(v[0]), bright = v[7]; const bool slides = v[8] < kNone; const float glide = v[9] < kNone ? v[9] : 0.03f, trem = v[10] < kNone ? v[10] : 0, k = slides ? Pitch(v[8]) / to : 1;
    float h[64]; const int H = std::min(64, static_cast<int>(bright / (to * std::max(1.0f, k))));
    for (int i = 1; i <= H; ++i) { const float q = i * to * k / bright; h[i - 1] = i * to * std::max(1.0f, k) > 0.48f * R ? 0 : 2 / (i * kPi2 / 2) * std::sin(kPi2 / 2 * i * v[3]) * std::exp(-0.5f * q * q); }
    const float w = kPi2 * to / R, ke = std::exp(-1 / (v[4] * R)), kg = std::exp(-1 / (glide * R)), up = 0.004f * R, lk = std::log(k), sus = v[5]; const int end = static_cast<int>(v[1] * R);
    float ph = 0, e = 1, g = 1;
    for (int i = 0; i < n; ++i) {
        ph += slides ? w * std::exp(lk * g) : w; g *= kg; if (ph > kPi2) ph -= kPi2;
        const float c = std::cos(ph); float y = 0, u = 1, z = c;
        for (int j = 0; j < H; ++j) { y += h[j] * z; const float q = 2 * c * z - u; u = z; z = q; }
        y *= v[2] * 0.5f * (sus + (1 - sus) * e); e *= ke;
        if (i < up) y *= i / up;
        if (i > end) y *= static_cast<float>(n - i) / (n - end);
        if (trem > 0) y *= 0.55f - 0.45f * std::cos(std::fmod(kPi2 * trem * i / R, kPi2));
        x[i] = y;
    }
}
void Air(float* x, int n, const float* v, const float* path, int points) {      // quality, level; path: second, Hz, level
    const float k = 1 / v[0], a = v[1]; int j = 0; float c = 0, a1 = 0, lev = 0, up = 0, s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    for (int i = 0; i < n; ++i) {
        if (i % 32 == 0) {
            const float t = static_cast<float>(i) / R; while (j < points - 2 && path[(j + 1) * 3] < t) ++j;
            const float *p = path + j * 3, z = (t - p[0]) / (p[3] - p[0]);
            c = std::tan(kPi2 / 2 * std::min(p[1] * std::pow(p[4] / p[1], z), 0.45f * R) / R); a1 = 1 / (1 + c * (c + k));
            const float to = p[2] + (p[5] - p[2]) * z; up = i ? (to - lev) / 32 : 0;
        }
        lev += up;
        float b = a1 * (s0 + c * (Hiss() - s1)), l = s1 + c * b; s0 = 2 * b - s0; s1 = 2 * l - s1;
        b = a1 * (s2 + c * (b * k - s3)); l = s3 + c * b; s2 = 2 * b - s2; s3 = 2 * l - s3;
        x[i] = b * k * lev * a;
    }
}

struct One { char kind; float at; float v[11]; const float* path; int points; };
// The parts of a sound at a step, one after the other; a bar is a mallet and up to three bodies.
template <class F> void Each(const Entry& e, int step, F&& f) {
    for (int i = 0; i < e.parts; ++i) {
        const Part& p = Second(e) ? kTideRows[e.part + i].part : kParts[e.part + i]; One o{p.kind, p.v[0], {}, p.path < 0 ? nullptr : (Second(e) ? kTidePaths : kPaths) + p.path, p.points};
        if (p.kind == 'b') {
            const float hz = Pitch(p.v[1] + step), a = p.v[2], hard = p.v[4], d = p.v[3] * std::pow(523.25f / hz, 0.4f);
            o.kind = 'n'; const float m[5] = {0.0002f, 0.0015f, 1500, 7000, a * 0.1f * hard}; std::memcpy(o.v, m, sizeof m); f(o);
            static constexpr float r[3][3] = {{1, 1, 1}, {2.756f, 0.3f, 0.24f}, {5.404f, 0.11f, 0.12f}};
            for (int k = 0; k < 3; ++k) if (!k || hz * r[k][0] < 0.47f * R) { o.kind = 's'; const float b[5] = {hz * r[k][0], d * r[k][1], k ? a * r[k][2] * hard : a, 0, 0}; std::memcpy(o.v, b, sizeof b); f(o); }
            continue;
        }
        for (int k = 0; k < 11; ++k) o.v[k] = k + 1 < p.count ? p.v[k + 1] : p.kind == 'p' ? kNone * 10 : 0;
        if (p.kind == 'p') { o.v[0] += step; if (o.v[8] < kNone) o.v[8] += step; }
        f(o);
    }
}

Pcm Make(const Entry& e, int step) {
    int n = 1, most = 1;
    Each(e, step, [&](const One& o) { const int l = Length(o.kind, o.v, o.path, o.points); most = std::max(most, l); n = std::max(n, static_cast<int>(o.at * R + 0.5f) + l + 1); });
    auto* y = static_cast<float*>(Large(static_cast<size_t>(n) * 4)); auto* t = static_cast<float*>(Large(static_cast<size_t>(most) * 4)); auto* out = static_cast<int16_t*>(Large(static_cast<size_t>(n) * 2));
    Pcm pcm;
    if (y && t && out) {
        Each(e, step, [&](const One& o) {
            const int l = Length(o.kind, o.v, o.path, o.points), at = static_cast<int>(o.at * R + 0.5f);
            if (o.kind == 'n') Burst(t, l, o.v); else if (o.kind == 's') Body(t, l, o.v); else if (o.kind == 'p') Pulse(t, l, o.v); else Air(t, l, o.v, o.path, o.points);
            for (int i = 0; i < l; ++i) y[at + i] += t[i];
        });
        if (Second(e)) {      // a second of silence at the end costs as much memory as a second of sound
            int k = n; while (k > 64 && std::fabs(y[k - 1]) * LoudOf(e, step) < 0.0028f) --k;
            if (auto* less = k < n * 9 / 10 ? static_cast<int16_t*>(Large(static_cast<size_t>(k) * 2)) : nullptr) std::free(out), out = less, n = k;
        }
        for (int i = 0; i < 48 && i < n; ++i) y[n - 1 - i] *= i / 48.0f;
        for (int i = 0; i < n; ++i) out[i] = static_cast<int16_t>(std::clamp(y[i], -2.0f, 1.9999f) * 16384);      // 16384: one
        pcm.data = out; pcm.n = n;
    } else std::free(out);
    std::free(y); std::free(t);
    return pcm;
}

constexpr int kAll = kLouds + TideCount();
Pcm made[kAll][kTakes];
uint8_t takes[kAll];
// What has been made stays, up to this much: a long evening with "Tidings" would otherwise gather 1.5 MB. Beyond it the sound goes that has not been asked for the longest, but
// never one of the last kResting seconds: the mixer may still be playing it (none lasts longer than five).
constexpr int kRoomBytes = 640 * 1024; constexpr uint32_t kResting = 12;
int bytes = 0;
uint32_t asked[kAll];
uint32_t Seconds() {
#if ESP_PLATFORM
    return static_cast<uint32_t>(esp_timer_get_time() / 1000000);
#else
    return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}
void MakeRoom(int keep) {
    const uint32_t now = Seconds();
    while (bytes > kRoomBytes) {
        int old = -1; for (int i = 0; i < kAll; ++i) if (takes[i] && i != keep && now - asked[i] > kResting && (old < 0 || asked[i] < asked[old])) old = i;
        if (old < 0) return; for (Pcm& p : made[old]) { bytes -= p.n * 2; std::free(p.data); p = {}; } takes[old] = 0;
    }
}
bool Often(const char* n) { return !std::strncmp(n, "step", 4) || !std::strcmp(n, "wheel") || !std::strcmp(n, "type"); }
int Find(const char* name, size_t len) { for (int i = 0; i < kCount; ++i) if (std::strlen(Of(i).name) == len && !std::strncmp(Of(i).name, name, len)) return i; return -1; }
int Find(const char* name) { return Find(name, std::strlen(name)); }

}  // namespace

int Resolve(const char* what, int n, float soft, Tone out[2]) {
    n = std::max(0, n);
    float lean = 1;
    if (!std::strcmp(what, "hundred") && n && n % 10 == 0) what = "mark", n = 0, soft = std::min(soft, 0.7f);
    else if (!std::strcmp(what, "hundred")) n = (n + 7) % 8;
    else if (!std::strcmp(what, "pulse")) lean = n % 4 ? 1 : 0.84f, n = 0;
    else if (!std::strcmp(what, "wheel")) lean = 1 + (n - 5) * 0.018f, n = 0;
    else if (!std::strncmp(what, "pluck", 5) || !std::strcmp(what, "pulse-low")) { const int q = n - (what[5] ? 0 : 10); lean = std::exp2(Semis(q) / 12.0f); n = 0; }      // a scale of five notes from one sample
    else if (!std::strcmp(what, "coin") || !std::strcmp(what, "chat") || !std::strcmp(what, "gull") || !std::strcmp(what, "frog")) lean = what[0] == 'c' && what[1] == 'o' ? std::exp2(Semis(n) / 24.0f) : 1 + (n * 5 % 7 - 2) * 0.07f, n = 0;
    else if (!std::strncmp(what, "say-", 4)) lean = 1 + (n % 7 - 3) * 0.045f, n = 0;      // no two syllables alike
    else if (!std::strcmp(what, "fanfare")) lean = n > 1 ? 0.8909f : n ? 1 : 1.1225f, n = 0;
    else if (!std::strcmp(what, "whoosh")) lean = 1.25f - n * 0.09f, n = 0;
    else if (!std::strcmp(what, "bob")) lean = n ? 0.7f : 1, n = 0;
    else for (const Pair& p : kPairs) if (!std::strcmp(p.name, what)) { what = (!std::strcmp(what, "step") || !std::strcmp(what, "tick") ? n & 1 : std::min(n, 1)) ? p.b : p.a; n = 0; break; }
    const int i = Find(what);
    if (i < 0) return 0;
    const Entry& e = Of(i);
    const int step = n < e.steps ? n : !std::strcmp(what, "take") || !std::strcmp(what, "count") ? e.steps - 5 + n % 5 : e.steps - 1;
    out[0] = {i, step, lean, soft * LoudOf(e, step)};
    return 1;
}
const char* NameOf(const Tone& t) { return Of(t.sound).name; }
bool Made(const Tone& t) { return takes[Of(t.sound).loud + t.step] > 0; }
const Pcm* Take(const Tone& t) {
    const Entry& e = Of(t.sound); const int at = e.loud + t.step; uint8_t& n = takes[at]; asked[at] = Seconds();
    const int most = Often(e.name) ? kTakes : 1;
    if (n < most) { made[at][n] = Make(e, t.step); if (!made[at][n].data) return nullptr; bytes += made[at][n].n * 2; ++n; MakeRoom(at); return &made[at][n - 1]; }
    return &made[at][most > 1 ? static_cast<int>(Rnd() * most) % most : 0];
}
bool PrepareOne(const char* names) {
    for (const char* p = names; *p;) {
        while (*p == ' ') ++p;
        const char* q = p; while (*q && *q != ' ') ++q;
        const size_t len = q - p; const char* both[2] = {nullptr, nullptr};
        for (const Pair& r : kPairs) if (std::strlen(r.name) == len && !std::strncmp(r.name, p, len)) both[0] = r.a, both[1] = r.b;
        for (int k = 0; k < 2; ++k) {
            const int i = both[0] ? Find(both[k]) : k ? -1 : Find(p, len);
            if (i >= 0) for (int s = 0; s < Of(i).steps; ++s) if (!takes[Of(i).loud + s]) return Take({i, s, 1, 1}) != nullptr;
        }
        p = q;
    }
    return false;
}
void ForgetSounds() { for (int i = 0; i < kAll; ++i) { for (Pcm& p : made[i]) { std::free(p.data); p = {}; } takes[i] = 0; } bytes = 0; }

void Mixer::Start(const Pcm* pcm, float gain, float rate) {
    if (!pcm || !pcm->data) return;
    const uint32_t i = in_.load();
    if (i - out_.load() >= 16) return;
    q_[i & 15] = {pcm, gain, static_cast<uint32_t>(rate * 65536)};
    in_.store(i + 1);
}
void Mixer::Hold(float hz, float level, float noise) { hz_.store(hz); level_.store(level); noise_.store(noise); }
bool Mixer::Mix(int16_t* out, int n) {
    if (stop_.exchange(false)) { for (Voice& v : v_) v.pcm = nullptr; out_.store(in_.load()); level_.store(0); }
    for (uint32_t i = out_.load(); i != in_.load(); ++i) {
        const Order o = q_[i & 15]; out_.store(i + 1);
        Voice* w = &v_[0];      // a free one, or the one that is nearest its end
        float best = -1;
        for (Voice& v : v_) { const float done = v.pcm ? static_cast<float>(v.at >> 8) / v.pcm->n : 1e9f; if (done > best) best = done, w = &v; }
        *w = {o.pcm, 0, o.step, o.gain};
    }
    bool any = false;
    float mix[240];
    while (n > 0) {
        const int m = std::min(n, 240);
        std::fill(mix, mix + m, 0.0f);
        for (Voice& v : v_) {
            if (!v.pcm) continue;
            any = true;
            const float g = v.gain / 16384; const int16_t* d = v.pcm->data; const int len = v.pcm->n - 1;
            uint64_t at = static_cast<uint64_t>(v.at) << 8;      // Q16 in 40 bits
            for (int i = 0; i < m; ++i) {
                const int k = static_cast<int>(at >> 16);
                if (k >= len) { v.pcm = nullptr; break; }
                mix[i] += g * (v.step == 65536 ? d[k] : d[k] + (d[k + 1] - d[k]) * ((at & 0xffff) * (1 / 65536.0f)));
                at += v.step;
            }
            v.at = static_cast<uint32_t>(at >> 8);
        }
        const float lev = level_.load(), nz = noise_.load(), hz = hz_.load();
        if (lev > 0 || lev_ > 0.0005f) {
            any = true;
            for (int i = 0; i < m; ++i) {
                lev_ += (lev - lev_) * 0.002f; now_hz_ += (hz - now_hz_) * 0.004f;
                phase_ += now_hz_ * (kPi2 / kSoundRate); if (phase_ > kPi2) phase_ -= kPi2;
                dice_ ^= dice_ << 13; dice_ ^= dice_ >> 17; dice_ ^= dice_ << 5;
                lp_ += ((static_cast<int32_t>(dice_) * (1 / 2147483648.0f)) - lp_) * 0.35f;
                const float s = std::sin(phase_);
                mix[i] += lev_ * ((s + 0.25f * s * s * s) * (1 - nz) + lp_ * 1.4f * nz);
            }
        }
        // straight up to 0.6, then bent softly, never above the limit
        for (int i = 0; i < m; ++i) { const float x = mix[i], y = std::fabs(x), z = y < 0.6f ? y : 0.6f + 0.29f * std::tanh((y - 0.6f) / 0.29f); *out++ = static_cast<int16_t>((x < 0 ? -z : z) * 32767); }
        n -= m;
    }
    return any;
}

}  // namespace games
