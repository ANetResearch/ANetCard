// Near-ultrasonic channel measurements; see ultra.h.
#include "ultra.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include <esp_check.h>

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "hw.h"
#include "melody.h"
#include "voice.h"

namespace ultra {
namespace {

constexpr uint32_t kRate = 48000;
bool trace = false;

// ---------------------------------------------------------------- modem ----
// Differential FSK: each symbol's tone is (previous + 1 + value) mod T, so two
// symbols in a row never share a tone and a symbol is simply the blocks
// between two tone changes; no silence is needed between symbols. A symbol
// lasts four analysis blocks.
struct Profile {
    uint32_t rate;
    int block;            // analysis block, samples
    int tones;            // T
    int bits;             // per symbol: values 0 .. 2^bits - 1 <= T - 2
    float hz[17];
    int fade;             // samples at each end of a symbol
    int16_t amplitude;
    float volume_db;      // fixed speaker volume while sending
    uint8_t preamble[4];  // absolute tones
    int lead_in;          // symbols before the preamble
    int64_t absolute;     // a tone below this power is not one
};

// Near-ultrasonic: 17.6–20.8 kHz, 20 ms symbols, 4 bits.
constexpr Profile kUltraProfile = {
    48000, 240, 17, 4,
    {17600, 17800, 18000, 18200, 18400, 18600, 18800, 19000, 19200, 19400, 19600, 19800, 20000, 20200, 20400, 20600, 20800},
    96, 19000, -8.0f, {3, 12, 3, 12}, 8,
    9800000};   // -62 dBFS: (N/2)^2 * 32768^2 * 10^-6.2 for N = 240


int16_t sine[256];

void Tables() {
    static bool done = false;
    if (done) return;
    for (int i = 0; i < 256; ++i) sine[i] = static_cast<int16_t>(32767.0 * std::sin(2.0 * M_PI * i / 256.0));
    done = true;
}

uint16_t Crc16(const uint8_t* p, size_t n) {
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < n; ++i) {
        crc ^= static_cast<uint16_t>(p[i]) << 8;
        for (int b = 0; b < 8; ++b) crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
    }
    return crc;
}

uint32_t Step(float hz, uint32_t rate) { return static_cast<uint32_t>(static_cast<double>(hz) * 4294967296.0 / rate); }

// One symbol of `tone` (-1: silence) into `out`, at `amplitude`.
void Symbol(const Profile& pr, int tone, int16_t amplitude, int16_t* out) {
    const int n = 4 * pr.block;
    const uint32_t step = tone >= 0 ? Step(pr.hz[tone], pr.rate) : 0;
    uint32_t phase = 0;
    for (int i = 0; i < n; ++i) {
        int32_t v = 0;
        if (tone >= 0) {
            v = static_cast<int32_t>(sine[phase >> 24]) * amplitude / 32767;
            const int edge = std::min(i, n - 1 - i);
            if (edge < pr.fade) {
                const int32_t s = sine[edge * 64 / pr.fade];   // 0..90 degrees: sin^2 fades
                v = v * (s * s / 32767) / 32767;
            }
            phase += step;
        }
        out[i] = static_cast<int16_t>(v);
    }
}

// A frame as its symbols' tones: preamble, the bytes `bits` at a time
// (differential), two silences. Returns the count.
int Frame(const Profile& pr, const uint8_t* data, size_t n, int* tones) {
    uint8_t bytes[1 + kMaxBytes + 2];
    bytes[0] = static_cast<uint8_t>(n);
    std::memcpy(bytes + 1, data, n);
    const uint16_t crc = Crc16(bytes, 1 + n);
    bytes[1 + n] = static_cast<uint8_t>(crc >> 8);
    bytes[2 + n] = static_cast<uint8_t>(crc);
    int count = 0, prev = 0;
    for (uint8_t p : pr.preamble) tones[count++] = prev = p;
    const int total = 8 * (3 + static_cast<int>(n));
    for (int bit = 0; bit < total; bit += pr.bits) {
        int value = 0;
        for (int k = 0; k < pr.bits; ++k) {
            const int b = bit + k;
            value = (value << 1) | (b < total ? (bytes[b / 8] >> (7 - b % 8)) & 1 : 0);
        }
        tones[count++] = prev = (prev + 1 + value) % pr.tones;
    }
    tones[count++] = -1;
    tones[count++] = -1;
    return count;
}
constexpr int kFrameTones = 4 + (8 * (3 + static_cast<int>(kMaxBytes)) + 3) / 4 + 2;

struct Rx {
    const Profile* pr;
    int32_t coeff[17];   // 2 cos(w) in Q14
    int16_t acc[320];    // samples gathered into one analysis block
    int acc_n = 0;
    uint8_t* out;
    size_t cap;
    int64_t until;
    const std::atomic_bool* cancel;
    // Symbol segmentation: the current tone and its blocks; another tone
    // must hold two blocks before it starts the next symbol.
    int cur = -1, cur_blocks = 0, cand = -1, cand_blocks = 0, quiet = 0;
    // Frame.
    uint8_t window[4];
    bool in_frame = false;
    int prev = -1;            // the last symbol's tone (differential decoding)
    uint32_t bits = 0;        // bit accumulator
    int bit_count = 0;
    uint8_t bytes[1 + kMaxBytes + 2];
    int byte_count = 0;
    int result = -1;
    // Trace for the console.
    int blocks = 0, on_blocks = 0;
    int64_t loudest = 0;
    uint8_t runs[48][2];
    int run_count = 0;
};

int64_t Power(const int16_t* x, int n, int32_t c) {
    int64_t s1 = 0, s2 = 0;
    for (int i = 0; i < n; ++i) {
        const int64_t s0 = x[i] + ((c * s1) >> 14) - s2;
        s2 = s1;
        s1 = s0;
    }
    return s1 * s1 + s2 * s2 - ((c * s1) >> 14) * s2;
}

void Value(Rx& r, int value) {
    r.bits = (r.bits << r.pr->bits) | static_cast<uint32_t>(value);
    r.bit_count += r.pr->bits;
    while (r.bit_count >= 8 && r.byte_count < static_cast<int>(sizeof(r.bytes))) {
        r.bytes[r.byte_count++] = static_cast<uint8_t>(r.bits >> (r.bit_count - 8));
        r.bit_count -= 8;
    }
    if (r.byte_count < 1) return;
    const int len = r.bytes[0];
    if (len > static_cast<int>(kMaxBytes)) {
        r.in_frame = false;
        return;
    }
    if (r.byte_count < 1 + len + 2) return;
    const uint16_t crc = static_cast<uint16_t>((r.bytes[1 + len] << 8) | r.bytes[2 + len]);
    if (Crc16(r.bytes, 1 + len) == crc && static_cast<size_t>(len) <= r.cap) {
        std::memcpy(r.out, r.bytes + 1, len);
        r.result = len;
    } else {
        std::printf("HC ultra frame crc failed len=%d\n", len);
    }
    r.in_frame = false;
}

// A symbol of `tone` that lasted `blocks` blocks.
void Emit(Rx& r, int tone, int blocks) {
    if (r.run_count < 48) {
        r.runs[r.run_count][0] = static_cast<uint8_t>(tone);
        r.runs[r.run_count++][1] = static_cast<uint8_t>(std::min(blocks, 255));
    }
    if (blocks < 2) return;
    if (!r.in_frame) {
        std::memmove(r.window, r.window + 1, 3);
        r.window[3] = static_cast<uint8_t>(tone);
        if (std::memcmp(r.window, r.pr->preamble, 4) == 0) {
            r.in_frame = true;
            r.prev = tone;
            r.bits = 0;
            r.bit_count = r.byte_count = 0;
            std::memset(r.window, 0xff, 4);
        }
        return;
    }
    const int T = r.pr->tones;
    const int value = ((tone - r.prev - 1) % T + T) % T;
    r.prev = tone;
    if (value >= (1 << r.pr->bits)) {   // never sent: a symbol was lost
        r.in_frame = false;
        std::printf("HC ultra frame broke at byte %d\n", r.byte_count);
        return;
    }
    Value(r, value);
}

void Analyse(Rx& r, const int16_t* samples) {
    const Profile& pr = *r.pr;
    int64_t best = 0, second = 0;
    int tone = -1;
    for (int k = 0; k < pr.tones; ++k) {
        const int64_t p = Power(samples, pr.block, r.coeff[k]);
        if (p > best) {
            second = best;
            best = p;
            tone = k;
        } else if (p > second) {
            second = p;
        }
    }
    // A tone: a clear winner above the absolute floor. (No running noise
    // estimate: blocks half tone, half silence would lift it to the tone.)
    const bool on = tone >= 0 && best > 5 * second && best > pr.absolute;
    ++r.blocks;
    if (on) ++r.on_blocks;
    r.loudest = std::max(r.loudest, best);
    if (on) {
        r.quiet = 0;
        if (tone == r.cur) {
            ++r.cur_blocks;
            r.cand = -1;
            r.cand_blocks = 0;
        } else if (tone == r.cand) {
            if (++r.cand_blocks >= 2) {
                if (r.cur >= 0) Emit(r, r.cur, r.cur_blocks);
                r.cur = r.cand;
                r.cur_blocks = r.cand_blocks;
                r.cand = -1;
                r.cand_blocks = 0;
            }
        } else if (r.cur < 0) {
            r.cur = tone;
            r.cur_blocks = 1;
        } else {
            r.cand = tone;
            r.cand_blocks = 1;
        }
    } else if (++r.quiet >= 4) {
        // Silence: the last symbol is complete; a frame still open broke off.
        if (r.cur >= 0) Emit(r, r.cur, r.cur_blocks);
        r.cur = r.cand = -1;
        r.cur_blocks = r.cand_blocks = 0;
        if (r.in_frame && r.quiet == 4) {
            r.in_frame = false;
            std::printf("HC ultra frame lost at byte %d\n", r.byte_count);
        }
    }
}

// Any key, or a cancelled page, stops playback and listening at once.
std::atomic<bool> stop_all{false};

// Test noise added to what the microphone hears ("ultra noise <dBFS>"):
// white, uniform, at this RMS level; 0 is off.
int noise_db = 0;
int32_t noise_amp = 0;   // the uniform distribution's half width
uint32_t noise_state = 0x12345678;

int16_t Noisy(int16_t x) {
    if (!noise_amp) return x;
    noise_state = noise_state * 1664525u + 1013904223u;
    const int32_t n = static_cast<int32_t>((static_cast<int64_t>(noise_state >> 16) * (2 * noise_amp + 1)) >> 16) - noise_amp;
    return static_cast<int16_t>(std::clamp<int32_t>(x + n, -32768, 32767));
}

bool OnModemBlock(const int16_t* samples, size_t count, float, void* context) {
    auto* r = static_cast<Rx*>(context);
    for (size_t i = 0; i < count; ++i) {
        r->acc[r->acc_n++] = Noisy(samples[i]);
        if (r->acc_n == r->pr->block) {
            Analyse(*r, r->acc);
            r->acc_n = 0;
            if (r->result >= 0) return false;
        }
    }
    if ((r->cancel && r->cancel->load()) || stop_all.load()) return false;
    return esp_timer_get_time() < r->until;
}

// --------------------------------------------------------- measurements ----
constexpr float kBins[] = {1000, 4000, 8000, 12000, 15000, 16000, 17000, 17600, 18000,
                           18600, 19000, 19600, 20000, 20600, 21000, 22000};
constexpr int kBinCount = sizeof(kBins) / sizeof(kBins[0]);

struct Listen {
    double power[kBinCount] = {};
    int blocks = 0;
    int64_t until = 0;
};

bool OnBlock(const int16_t* samples, size_t count, float, void* context) {
    auto* l = static_cast<Listen*>(context);
    for (int b = 0; b < kBinCount; ++b) {
        const float coeff = 2.0f * std::cos(2.0f * static_cast<float>(M_PI) * kBins[b] / kRate);
        float s1 = 0, s2 = 0;
        for (size_t i = 0; i < count; ++i) {
            const float s = samples[i] / 32768.0f + coeff * s1 - s2;
            s2 = s1;
            s1 = s;
        }
        // |X|^2 of a full-scale sine is (N/2)^2.
        const float p = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        l->power[b] += p / ((count / 2.0) * (count / 2.0));
    }
    ++l->blocks;
    return esp_timer_get_time() < l->until;
}

struct Tone {
    float hz, amp;
    uint32_t ms;
    volatile bool done;
};

void ToneTask(void* arg) {
    auto* t = static_cast<Tone*>(arg);
    vTaskDelay(pdMS_TO_TICKS(60));   // the listener is running first
    hw::AudioPlayTone(t->hz, t->ms, t->amp);
    t->done = true;
    vTaskDelete(nullptr);
}

void Report(const char* what, const Listen& l) {
    std::printf("HC ultra %s blocks=%d", what, l.blocks);
    for (int b = 0; b < kBinCount; ++b) {
        const double mean = l.blocks ? l.power[b] / l.blocks : 0;
        std::printf(" %.1fk=%.0f", kBins[b] / 1000.0f, mean > 0 ? 10.0 * std::log10(mean) : -120.0);
    }
    std::printf("\n");
}

}  // namespace

esp_err_t Send(const uint8_t* data, size_t n) {
    if (n > kMaxBytes) return ESP_ERR_INVALID_SIZE;
    const Profile& pr = kUltraProfile;
    Tables();
    ESP_RETURN_ON_ERROR(hw::AudioSetRate(pr.rate), "ultra", "rate");
    int tones[kFrameTones];
    const int count = Frame(pr, data, n, tones);
    const int samples = 4 * pr.block;
    auto* buf = static_cast<int16_t*>(std::malloc(samples * sizeof(int16_t)));
    if (!buf) return ESP_ERR_NO_MEM;
    const float volume = hw::AudioVolume();
    hw::AudioSetVolume(pr.volume_db);
    stop_all = false;
    for (int i = -pr.lead_in; i < count && !stop_all.load(); ++i) {   // lead-in: the amplifier settles
        Symbol(pr, i < 0 ? -1 : tones[i], pr.amplitude, buf);
        hw::AudioPlayStream(buf, samples);
    }
    hw::AudioPlayStop();
    hw::AudioSetVolume(volume);
    std::free(buf);
    return stop_all.load() ? ESP_ERR_INVALID_STATE : ESP_OK;
}

esp_err_t SendOverMusic(const uint8_t* data, size_t n, uint32_t max_ms, bool (*stop)(void*), void* context, float speed) {
    if (n > kMaxBytes) return ESP_ERR_INVALID_SIZE;
    const Profile& pr = kUltraProfile;
    Tables();
    ESP_RETURN_ON_ERROR(hw::AudioSetRate(pr.rate), "ultra", "rate");
    int tones[kFrameTones];
    const int count = Frame(pr, data, n, tones);
    const int samples = 4 * pr.block;
    auto* buf = static_cast<int16_t*>(std::malloc(samples * sizeof(int16_t)));
    auto* music = new (std::nothrow) melody::Player;
    if (!buf || !music || !music->Begin(pr.rate, speed)) {
        std::free(buf);
        if (music) music->End();
        delete music;
        return ESP_ERR_NO_MEM;
    }
    const float volume = hw::AudioVolume();
    hw::AudioSetVolume(pr.volume_db);
    stop_all = false;
    const int64_t t0 = esp_timer_get_time();
    const int64_t until = t0 + static_cast<int64_t>(max_ms) * 1000;
    // The data at full strength (as Send), the music 6 dB under its table
    // level: loud music pushed the weaker top tones (20 kHz and up) below
    // detection at -86 dBm spacing, while the same frame alone decoded.
    constexpr int16_t kDataAmplitude = 19000;
    constexpr int kMusicGain = 128;             // of 256; the music peaks near 6600
    const uint32_t fade = pr.rate * 3 / 10;     // 0.3 s
    int k = -8;                                  // 160 ms of music before the first frame
    uint32_t left = 0;                           // samples still to play once ending
    uint32_t span = fade;                        // the fade at the end of them
    bool ending = false, answered = false;
    int frames = 0;
    for (;;) {
        if (!ending) {
            const bool key = stop_all.load();
            answered = !key && stop && stop(context);
            if (key || answered || esp_timer_get_time() >= until || music->Finished()) {
                ending = true;
                // To the next beat, then a fade; a key stops at once.
                span = key ? pr.rate / 20 : fade;
                left = key ? span : std::min<uint32_t>(music->SamplesToBeat(), pr.rate / 2) + fade;
            }
        }
        const int tone = !ending && k >= 0 ? tones[k % count] : -1;
        if (!ending && k >= 0 && k % count == 0) ++frames;
        Symbol(pr, tone, kDataAmplitude, buf);
        for (int i = 0; i < samples; i += 96) {   // the gain moves every 2 ms
            int gain = kMusicGain;
            if (ending) {
                const uint32_t rest = left > static_cast<uint32_t>(i) ? left - i : 0;
                gain = rest >= span ? kMusicGain : static_cast<int>(kMusicGain * rest / span);
            }
            music->Mix(buf + i, 96, gain);
        }
        hw::AudioPlayStream(buf, samples);
        ++k;
        if (ending) {
            if (left <= static_cast<uint32_t>(samples)) break;
            left -= samples;
        }
    }
    hw::AudioPlayStop();
    hw::AudioSetVolume(volume);
    std::printf("HC ultra music ms=%lld frames=%d answered=%d\n", (esp_timer_get_time() - t0) / 1000, frames, answered);
    music->End();
    delete music;
    std::free(buf);
    return stop_all.load() ? ESP_ERR_INVALID_STATE : ESP_OK;
}

void Stop() { stop_all = true; }

int Receive(uint8_t* out, size_t cap, uint32_t timeout_ms, const std::atomic_bool* cancel) {
    const Profile& pr = kUltraProfile;
    Tables();
    if (hw::AudioSetRate(pr.rate) != ESP_OK) return -1;
    auto* r = new (std::nothrow) Rx;
    if (!r) return -1;
    r->pr = &pr;
    for (int k = 0; k < pr.tones; ++k) {
        r->coeff[k] = static_cast<int32_t>(std::lround(2.0 * std::cos(2.0 * M_PI * pr.hz[k] / pr.rate) * 16384.0));
    }
    r->out = out;
    r->cap = cap;
    r->until = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    r->cancel = cancel;
    stop_all = false;
    std::memset(r->window, 0xff, sizeof(r->window));
    // Uniform noise of half width A has RMS A / sqrt(3).
    noise_amp = noise_db < 0 ? static_cast<int32_t>(32768.0 * std::pow(10.0, noise_db / 20.0) * 1.7320508) : 0;
    hw::AudioRecordChannel(0);   // one microphone: two mixed cancel some near-ultrasonic tones
    hw::AudioRecordStream(OnModemBlock, r);
    hw::AudioRecordChannel(-1);
    const int result = r->result;
    if (result < 0 || trace) {
        // (N/2)^2 * 32768^2 is a full-scale sine.
        const double full = (pr.block / 2.0) * (pr.block / 2.0) * 1073741824.0;
        std::printf("HC ultra rx blocks=%d on=%d loudest_db=%.0f runs=", r->blocks,
                    r->on_blocks, r->loudest > 0 ? 10.0 * std::log10(r->loudest / full) : -120.0);
        for (int i = 0; i < r->run_count; ++i) std::printf("%X:%u ", r->runs[i][0], r->runs[i][1]);
        std::printf("\n");
    }
    delete r;
    return result;
}

namespace {
struct LoopArgs {
    char text[kMaxBytes + 1];
    volatile bool done;
} loop_args;

void LoopSender(void*) {
    vTaskDelay(pdMS_TO_TICKS(300));
    Send(reinterpret_cast<const uint8_t*>(loop_args.text), std::strlen(loop_args.text));
    loop_args.done = true;
    vTaskDelete(nullptr);
}
}  // namespace

void Console(const char* args) {
    char sub[12] = "";
    float hz = 18500, amp = 0.5f;
    unsigned ms = 1000;
    const char* rest = args ? args : "";
    while (*rest == ' ') ++rest;
    std::sscanf(rest, "%11s", sub);
    rest += std::strlen(sub);
    while (*rest == ' ') ++rest;
    if (voice::Current() != voice::Mode::kIdle) {
        std::printf("HC ultra busy (voice)\n");
        return;
    }
    if (std::strcmp(sub, "noise") == 0) {
        noise_db = std::strcmp(rest, "off") == 0 ? 0 : std::atoi(rest);
        if (noise_db > 0) noise_db = -noise_db;
        std::printf("HC ultra noise dbfs=%d\n", noise_db);
        return;
    } else if (std::strcmp(sub, "music") == 0) {
        // "ultra music [seconds] <text>": the pairing tune with <text> as data
        // until a key or the time; another card's "ultra recv" decodes it.
        unsigned seconds = 8;
        if (std::sscanf(rest, "%u", &seconds) == 1) {
            while (*rest && *rest != ' ') ++rest;
            while (*rest == ' ') ++rest;
        }
        const size_t n = std::min(std::strlen(rest), kMaxBytes);
        const esp_err_t e = SendOverMusic(reinterpret_cast<const uint8_t*>(rest), n, std::min(seconds, 60u) * 1000, nullptr,
                                          nullptr, 0.75f);
        std::printf("HC ultra music result=%s\n", esp_err_to_name(e));
    } else if (std::strcmp(sub, "send") == 0) {
        const size_t n = std::min(std::strlen(rest), kMaxBytes);
        const int64_t t0 = esp_timer_get_time();
        const esp_err_t e = Send(reinterpret_cast<const uint8_t*>(rest), n);
        std::printf("HC ultra sent bytes=%u ms=%lld result=%s\n", static_cast<unsigned>(n), (esp_timer_get_time() - t0) / 1000,
                    esp_err_to_name(e));
    } else if (std::strcmp(sub, "recv") == 0) {
        std::sscanf(rest, "%u", &ms);
        uint8_t buf[kMaxBytes + 1];
        const int64_t t0 = esp_timer_get_time();
        const int n = Receive(buf, kMaxBytes, ms);
        buf[n > 0 ? n : 0] = 0;
        std::printf("HC ultra received bytes=%d ms=%lld text=\"%s\"\n", n, (esp_timer_get_time() - t0) / 1000,
                    reinterpret_cast<char*>(buf));
    } else if (std::strcmp(sub, "loop") == 0) {
        // One card plays a frame and decodes it itself (one clock at both ends).
        std::snprintf(loop_args.text, sizeof(loop_args.text), "%s", rest);
        loop_args.done = false;
        trace = true;
        xTaskCreate(LoopSender, "ultra_loop", 4096, nullptr, 5, nullptr);
        uint8_t buf[kMaxBytes + 1];
        const int n = Receive(buf, kMaxBytes, 3500);
        trace = false;
        while (!loop_args.done) vTaskDelay(pdMS_TO_TICKS(20));
        buf[n > 0 ? n : 0] = 0;
        std::printf("HC ultra loop bytes=%d text=\"%s\"\n", n,
                    reinterpret_cast<char*>(buf));
    } else if (std::strcmp(sub, "play") == 0 || std::strcmp(sub, "listen") == 0 || std::strcmp(sub, "self") == 0) {
        // Channel measurements at 48 kHz.
        if (hw::AudioSetRate(48000) != ESP_OK) return;
        if (std::strcmp(sub, "play") == 0) {
            std::sscanf(rest, "%f %u %f", &hz, &ms, &amp);
            hw::AudioPlayTone(hz, ms, amp);
            std::printf("HC ultra played hz=%.0f ms=%u amp=%.2f\n", hz, ms, amp);
        } else if (std::strcmp(sub, "listen") == 0) {
            std::sscanf(rest, "%u", &ms);
            Listen l;
            l.until = esp_timer_get_time() + static_cast<int64_t>(ms) * 1000;
            hw::AudioRecordStream(OnBlock, &l);
            Report("listen", l);
        } else {
            std::sscanf(rest, "%f %u %f", &hz, &ms, &amp);
            Listen quiet;
            quiet.until = esp_timer_get_time() + 300000;
            hw::AudioRecordStream(OnBlock, &quiet);
            Report("quiet", quiet);
            static Tone tone;
            tone = Tone{hz, amp, ms, false};
            Listen l;
            l.until = esp_timer_get_time() + static_cast<int64_t>(ms) * 1000 - 100000;
            xTaskCreate(ToneTask, "ultra_tone", 3072, &tone, 5, nullptr);
            vTaskDelay(pdMS_TO_TICKS(150));
            hw::AudioRecordStream(OnBlock, &l);
            while (!tone.done) vTaskDelay(pdMS_TO_TICKS(20));
            char what[24];
            std::snprintf(what, sizeof(what), "self_%.0f", hz);
            Report(what, l);
        }
    } else {
        std::printf("HC ultra rate=%lu\n", static_cast<unsigned long>(hw::AudioRate()));
    }
    hw::AudioSetRate(hw::kAudioSampleRate);
    hw::AudioPower(false);
}

}  // namespace ultra
