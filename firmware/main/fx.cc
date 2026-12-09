#include "fx.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#include "hw.h"

namespace fx {
namespace {

constexpr char kNamespace[] = "anetcard";
constexpr int kChain = 5;
constexpr float kTwoPi = 6.2831853f;

struct Rgb {
    float r, g, b;
};
constexpr Rgb kBlack{0.0f, 0.0f, 0.0f};
constexpr Rgb kCyan{0.0f, 0.75f, 1.0f};
constexpr Rgb kWhite{1.0f, 1.0f, 1.0f};
constexpr Rgb kAmber{1.0f, 0.45f, 0.0f};
constexpr Rgb kGreen{0.15f, 1.0f, 0.35f};
constexpr Rgb kMint{0.75f, 0.85f, 1.0f};   // system white, slightly cool
constexpr Rgb kRed{1.0f, 0.0f, 0.02f};
constexpr Rgb kBlue{0.2f, 0.45f, 1.0f};
constexpr Rgb kCalm{0.45f, 0.65f, 1.0f};
constexpr Rgb kViolet{0.65f, 0.0f, 1.0f};
constexpr Rgb kLaps[] = {kRed, kAmber, kGreen, kCyan, kViolet};

Rgb Scale(Rgb c, float k) {
    k = std::clamp(k, 0.0f, 1.0f);
    return {c.r * k, c.g * k, c.b * k};
}

Rgb Brighter(Rgb a, Rgb b) { return {std::max(a.r, b.r), std::max(a.g, b.g), std::max(a.b, b.b)}; }

struct Frame {
    Rgb chain[kChain];
    Rgb status;
};

// 0..1, rising and falling once per period (a breath).
float Breath(float t, float period) { return 0.5f - 0.5f * std::cos(kTwoPi * std::fmod(t, period) / period); }

StateFn state_fn = nullptr;
TaskHandle_t task = nullptr;
std::atomic<bool> lights{true};
std::atomic<bool> haptics{true};
std::atomic<bool> breathing{true};
std::atomic<bool> suspended{false};
std::atomic<bool> muted{false};
std::atomic<uint8_t> style{static_cast<uint8_t>(Style::kActive)};

portMUX_TYPE spin = portMUX_INITIALIZER_UNLOCKED;
struct Active {
    Cue cue;
    int arg;
    int64_t start;
    bool on;
};
Active chain_cue{};
Active status_cue{};
float unlock_p = -1.0f;

struct Pulse {
    int64_t at;
    uint16_t ms;
};
Pulse pulses[8];
int pulse_count = 0;

void AddPulse(int64_t now, int offset_ms, int ms) {
    if (pulse_count < 8) pulses[pulse_count++] = {now + offset_ms * 1000LL, static_cast<uint16_t>(ms)};
}

// Durations in ms; 0 = the cue does not touch that LED.
uint32_t ChainMs(Cue c) {
    switch (c) {
        case Cue::kHold: return 400;
        case Cue::kRelease: return 220;
        case Cue::kUnlock: return 650;
        case Cue::kLock: return 320;
        case Cue::kCaptureStart: return 650;
        case Cue::kCaptureEnd: return 600;
        case Cue::kCaptureChosen: return 520;
        case Cue::kMark: return 220;
        case Cue::kAnswered: return 520;
        case Cue::kDone: return 820;
        case Cue::kReminder: return 1000;
        case Cue::kError: return 420;
        case Cue::kVolume: return 1200;
        case Cue::kPairStart: return 500;
        case Cue::kPairFound: return 700;
        case Cue::kPaired: return 900;
        case Cue::kPing: return 1100;
        case Cue::kAlarm: return 2000;
        case Cue::kCelebrate: return 1800;
        case Cue::kAccent: return 260;
        default: return 0;
    }
}

uint32_t StatusMs(Cue c) {
    switch (c) {
        case Cue::kKey: return 130;
        case Cue::kUnlock: return 400;
        case Cue::kDone: return 600;
        case Cue::kNotice: return 380;
        case Cue::kReminder: return 1000;
        case Cue::kError: return 420;
        case Cue::kPaired: return 900;
        case Cue::kPing: return 1100;
        case Cue::kAlarm: return 2000;
        case Cue::kCelebrate: return 1800;
        default: return 0;
    }
}

// Vibration for each cue: (offset ms, length ms) pairs.
void Haptic(Cue c, int64_t now) {
    const bool alert = c == Cue::kReminder || c == Cue::kPing || c == Cue::kAlarm;
    if (!alert && !haptics.load()) return;
    switch (c) {
        case Cue::kKey: AddPulse(now, 0, 12); break;
        case Cue::kHold: AddPulse(now, 0, 30); break;
        case Cue::kRelease: AddPulse(now, 0, 14); break;
        case Cue::kUnlock:
            AddPulse(now, 0, 18);
            AddPulse(now, 90, 34);
            break;
        case Cue::kCaptureStart:   // two even pulses: recording, discreetly
            AddPulse(now, 0, 45);
            AddPulse(now, 260, 45);
            break;
        case Cue::kCaptureEnd:     // one long pulse
            AddPulse(now, 0, 110);
            break;
        case Cue::kAlarm:          // two triplets
            for (int k = 0; k < 3; ++k) AddPulse(now, k * 150, 80);
            for (int k = 0; k < 3; ++k) AddPulse(now, 800 + k * 150, 80);
            break;
        case Cue::kCelebrate:      // a quick roll and a firm end
            AddPulse(now, 0, 16);
            AddPulse(now, 70, 16);
            AddPulse(now, 140, 16);
            AddPulse(now, 260, 70);
            break;
        case Cue::kPairStart:      // short, short, long
            AddPulse(now, 0, 20);
            AddPulse(now, 130, 20);
            AddPulse(now, 260, 70);
            break;
        case Cue::kPairFound:
            AddPulse(now, 0, 40);
            AddPulse(now, 160, 40);
            break;
        case Cue::kPaired:
            AddPulse(now, 0, 18);
            AddPulse(now, 100, 18);
            AddPulse(now, 200, 60);
            break;
        case Cue::kCaptureChosen: AddPulse(now, 0, 22); break;
        case Cue::kMark: AddPulse(now, 0, 20); break;
        case Cue::kAccent: AddPulse(now, 0, 9); break;
        case Cue::kDone:
            AddPulse(now, 0, 16);
            AddPulse(now, 110, 16);
            break;
        case Cue::kPing:
            AddPulse(now, 0, 30);
            AddPulse(now, 160, 30);
            AddPulse(now, 320, 30);
            break;
        case Cue::kReminder:
            AddPulse(now, 0, 60);
            AddPulse(now, 180, 60);
            AddPulse(now, 360, 60);
            break;
        case Cue::kError: AddPulse(now, 0, 70); break;
        default: break;
    }
}

// Chain distance from the centre LED.
float FromCentre(int i) { return std::fabs(i - (kChain - 1) / 2.0f); }

// Lights LEDs out from the centre: radius 0 lights none, 2.5 all five.
float CentreFill(int i, float radius) { return std::clamp(radius - FromCentre(i), 0.0f, 1.0f); }

// Returns the frame interval in ms the ambient wants (0 = static).
uint32_t RenderAmbient(const State& s, float t, Frame* f) {
    switch (s.ambient) {
        case Ambient::kOff:
            return 0;
        case Ambient::kStandby: {
            if (!breathing.load()) return 0;
            switch (s.mood) {
                case Mood::kCalm: f->status = Scale(kCalm, 0.04f + 0.42f * Breath(t, 6.0f)); break;
                case Mood::kUnread: f->status = Scale(kAmber, 0.05f + 0.6f * Breath(t, 4.0f)); break;
                case Mood::kReminder: {
                    const float p = std::fmod(t, 2.5f);
                    const bool beat = p < 0.12f || (p > 0.26f && p < 0.38f);
                    f->status = Scale(kAmber, beat ? 0.85f : 0.06f);
                    break;
                }
                case Mood::kLowBattery: f->status = Scale(kRed, 0.04f + 0.4f * Breath(t, 8.0f)); break;
            }
            return 150;
        }
        case Ambient::kListen:
            for (int i = 0; i < kChain; ++i) {
                const float wave = 0.5f + 0.5f * std::sin(kTwoPi * t / 1.6f - FromCentre(i) * 0.9f);
                f->chain[i] = Scale(kCyan, 0.2f + 0.45f * wave);
            }
            f->status = Scale(kCyan, 0.35f);
            return 33;
        case Ambient::kHear: {
            const float radius = 0.6f + 2.2f * s.level;
            for (int i = 0; i < kChain; ++i) f->chain[i] = Scale({0.4f, 0.9f, 1.0f}, 0.12f + 0.88f * CentreFill(i, radius));
            f->status = Scale(kCyan, 0.7f);
            return 33;
        }
        case Ambient::kThink: {
            const float pos = 2.0f + 2.0f * std::sin(kTwoPi * t / 1.3f);
            for (int i = 0; i < kChain; ++i) {
                const float d = std::max(0.0f, 1.0f - std::fabs(i - pos) * 0.7f);
                f->chain[i] = Scale(kAmber, 0.06f + 0.9f * d * d);
            }
            f->status = Scale(kAmber, 0.25f + 0.25f * Breath(t, 1.3f));
            return 33;
        }
        case Ambient::kSpeak: {
            const float radius = 0.5f + 2.3f * s.level;
            for (int i = 0; i < kChain; ++i) f->chain[i] = Scale(kBlue, 0.1f + 0.9f * CentreFill(i, radius));
            f->status = Scale(kBlue, 0.5f);
            return 33;
        }
        case Ambient::kPair:
            for (int i = 0; i < kChain; ++i) {
                const float wave = 0.5f + 0.5f * std::sin(kTwoPi * t / 1.0f - FromCentre(i) * 1.2f);
                f->chain[i] = Scale(kGreen, 0.1f + 0.6f * wave);
            }
            f->status = Scale(kGreen, 0.2f + 0.6f * Breath(t, 1.0f));
            return 33;
        case Ambient::kCapture: {
            // Silent: nothing lights or moves while the screen is off. With
            // the screen on, the minutes show as a still bar (no breath).
            if (!s.screen_on) return 0;
            const uint32_t minutes = s.capture_ms / 60000;
            const int lap = static_cast<int>(minutes / kChain);
            const int filled = static_cast<int>(minutes % kChain);
            const Rgb now_c = kLaps[lap % 5];
            const Rgb prev_c = lap ? kLaps[(lap - 1) % 5] : kBlack;
            for (int i = 0; i < kChain; ++i) {
                if (i < filled) f->chain[i] = Scale(now_c, 0.45f);
                else if (i == filled) f->chain[i] = Brighter(Scale(now_c, 0.18f), Scale(prev_c, 0.12f));
                else f->chain[i] = Scale(prev_c, 0.12f);
            }
            return 1000;
        }
    }
    return 0;
}

// Draws the cues over the ambient frame; returns true while any is running.
bool RenderCues(int64_t now, Frame* f) {
    Active c, st;
    float unlock;
    taskENTER_CRITICAL(&spin);
    c = chain_cue;
    st = status_cue;
    unlock = unlock_p;
    taskEXIT_CRITICAL(&spin);
    bool active = false;
    if (unlock >= 0.0f) {
        const float head = unlock * kChain;
        for (int i = 0; i < kChain; ++i) f->chain[i] = Scale(kMint, 0.08f + 0.85f * std::clamp(head - i, 0.0f, 1.0f));
        active = true;
    }
    if (c.on) {
        const float t = (now - c.start) / 1e6f;
        const float d = ChainMs(c.cue) / 1000.0f;
        if (t < d) {
            active = true;
            Frame g = *f;
            switch (c.cue) {
                case Cue::kHold: {
                    const float fade = t > 0.25f ? 1.0f - (t - 0.25f) / 0.15f : 1.0f;
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kCyan, CentreFill(i, t / 0.25f * 2.6f) * fade);
                    break;
                }
                case Cue::kRelease:
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kCyan, CentreFill(i, 2.6f * (1.0f - t / d)));
                    break;
                case Cue::kUnlock: {
                    const float fade = t > 0.3f ? 1.0f - (t - 0.3f) / 0.35f : 1.0f;
                    for (int i = 0; i < kChain; ++i) {
                        g.chain[i] = Scale(kMint, std::clamp(t / 0.3f * kChain - i, 0.0f, 1.0f) * fade);
                    }
                    break;
                }
                case Cue::kLock:
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kWhite, 0.5f * CentreFill(i, 2.6f * (1.0f - t / d)));
                    break;
                case Cue::kCaptureStart:
                    for (int i = 0; i < kChain; ++i) {
                        g.chain[i] = Scale(kRed, std::clamp(t / 0.4f * kChain - i, 0.0f, 1.0f) * (t > 0.45f ? 0.5f : 1.0f));
                    }
                    break;
                case Cue::kCaptureEnd:
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kRed, i < kChain * (1.0f - t / 0.5f) ? 0.9f : 0.0f);
                    break;
                case Cue::kCaptureChosen:
                    for (int i = 0; i < kChain; ++i) g.chain[i] = i < t / 0.4f * kChain ? Scale(kRed, 0.9f) : Scale(kCyan, 0.6f);
                    break;
                case Cue::kMark:
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Brighter(f->chain[i], Scale(kWhite, 1.0f - t / d));
                    break;
                case Cue::kAccent: {
                    // A wipe from left to right in the colour, fading behind.
                    const Rgb col{((c.arg >> 16) & 255) / 255.0f, ((c.arg >> 8) & 255) / 255.0f, (c.arg & 255) / 255.0f};
                    const float head = t / d * (kChain + 1.5f);
                    for (int i = 0; i < kChain; ++i) {
                        const float k = std::clamp(1.0f - std::fabs(head - i - 0.5f) / 1.6f, 0.0f, 1.0f);
                        g.chain[i] = Brighter(f->chain[i], Scale(col, 0.8f * k));
                    }
                    break;
                }
                case Cue::kAnswered:
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kGreen, (0.7f - 0.15f * FromCentre(i)) * (1.0f - t / d));
                    break;
                case Cue::kDone: {
                    const float fade = t > 0.4f ? 1.0f - (t - 0.4f) / 0.42f : 1.0f;
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kGreen, CentreFill(i, t / 0.3f * 2.6f) * fade);
                    break;
                }
                case Cue::kReminder: {
                    const float p = std::fmod(t, 0.35f);
                    const float k = p < 0.2f ? std::sin(3.14159f * p / 0.2f) : 0.0f;
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kAmber, k);
                    break;
                }
                case Cue::kError: {
                    const bool on = t < 0.12f || (t > 0.22f && t < 0.34f);
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kRed, on ? 1.0f : 0.0f);
                    break;
                }
                case Cue::kPairStart:
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kGreen, CentreFill(i, t / 0.3f * 2.6f));
                    break;
                case Cue::kPairFound: {
                    const bool on = t < 0.15f || (t > 0.3f && t < 0.45f);
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kGreen, on ? 1.0f : 0.15f);
                    break;
                }
                case Cue::kPaired: {
                    const float fade = t > 0.5f ? 1.0f - (t - 0.5f) / 0.4f : 1.0f;
                    for (int i = 0; i < kChain; ++i) {
                        g.chain[i] = Scale(kGreen, std::clamp(t / 0.4f * kChain - i, 0.0f, 1.0f) * fade);
                    }
                    break;
                }
                case Cue::kPing: {
                    const float p = std::fmod(t, 0.36f);
                    const float k = p < 0.22f ? std::sin(3.14159f * p / 0.22f) : 0.0f;
                    for (int i = 0; i < kChain; ++i) g.chain[i] = Scale(kGreen, k);
                    break;
                }
                case Cue::kAlarm: {
                    // Violet and white sweeping across, twice a second.
                    for (int i = 0; i < kChain; ++i) {
                        const float w = 0.5f + 0.5f * std::sin(kTwoPi * (t * 2.0f - i / static_cast<float>(kChain)));
                        g.chain[i] = Brighter(Scale(kViolet, 0.25f + 0.75f * w), Scale(kWhite, w > 0.92f ? 0.8f : 0.0f));
                    }
                    break;
                }
                case Cue::kCelebrate: {
                    // A rainbow running round, then fading.
                    constexpr Rgb kRainbow[] = {kRed, kAmber, kGreen, kCyan, kBlue, kViolet};
                    const float fade = t > 1.2f ? 1.0f - (t - 1.2f) / 0.6f : 1.0f;
                    for (int i = 0; i < kChain; ++i) {
                        const int k = (static_cast<int>(t * 10.0f) + i) % 6;
                        g.chain[i] = Scale(kRainbow[k], fade);
                    }
                    break;
                }
                case Cue::kVolume: {
                    const float lit = std::clamp(c.arg, 0, 10) / 2.0f;
                    const float fade = t > 0.9f ? 1.0f - (t - 0.9f) / 0.3f : 1.0f;
                    for (int i = 0; i < kChain; ++i) {
                        g.chain[i] = Scale(kWhite, (0.06f + 0.84f * std::clamp(lit - i, 0.0f, 1.0f)) * fade);
                    }
                    break;
                }
                default:
                    break;
            }
            std::memcpy(f->chain, g.chain, sizeof(g.chain));
        } else {
            taskENTER_CRITICAL(&spin);
            if (chain_cue.start == c.start) chain_cue.on = false;
            taskEXIT_CRITICAL(&spin);
        }
    }
    if (st.on) {
        const float t = (now - st.start) / 1e6f;
        const float d = StatusMs(st.cue) / 1000.0f;
        if (t < d) {
            active = true;
            switch (st.cue) {
                case Cue::kKey: f->status = Brighter(f->status, Scale(kWhite, 1.0f - t / d)); break;
                case Cue::kUnlock: f->status = Scale(kMint, 1.0f - t / d); break;
                case Cue::kDone: f->status = Scale(kGreen, 1.0f - t / d); break;
                case Cue::kNotice: f->status = Scale(kBlue, (t < 0.1f || (t > 0.2f && t < 0.3f)) ? 1.0f : 0.0f); break;
                case Cue::kReminder: {
                    const float p = std::fmod(t, 0.35f);
                    f->status = Scale(kAmber, p < 0.2f ? 1.0f : 0.0f);
                    break;
                }
                case Cue::kError: f->status = Scale(kRed, (t < 0.12f || (t > 0.22f && t < 0.34f)) ? 1.0f : 0.0f); break;
                case Cue::kPaired: f->status = Scale(kGreen, 1.0f - t / d); break;
                case Cue::kPing: f->status = Scale(kGreen, std::fmod(t, 0.36f) < 0.22f ? 1.0f : 0.0f); break;
                case Cue::kAlarm: f->status = Scale(kViolet, std::fmod(t, 0.5f) < 0.3f ? 1.0f : 0.1f); break;
                case Cue::kCelebrate: f->status = Scale(kGreen, 1.0f - t / d); break;
                default: break;
            }
        } else {
            taskENTER_CRITICAL(&spin);
            if (status_cue.start == st.start) status_cue.on = false;
            taskEXIT_CRITICAL(&spin);
        }
    }
    return active;
}

uint8_t Level(float v) {
    return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * hw::kLedChannelLimit));
}

void Task(void*) {
    uint8_t last[3 * (kChain + 1)] = {};
    bool last_valid = false;
    const int64_t epoch = esp_timer_get_time();
    while (true) {
        const int64_t now = esp_timer_get_time();
        // Vibration.
        int64_t next_pulse = 0;
        taskENTER_CRITICAL(&spin);
        for (int i = 0; i < pulse_count;) {
            if (pulses[i].at <= now + 2000) {
                const uint16_t ms = pulses[i].ms;
                pulses[i] = pulses[--pulse_count];
                taskEXIT_CRITICAL(&spin);
                hw::MotorPulse(ms);
                taskENTER_CRITICAL(&spin);
                continue;
            }
            if (!next_pulse || pulses[i].at < next_pulse) next_pulse = pulses[i].at;
            ++i;
        }
        taskEXIT_CRITICAL(&spin);

        uint32_t interval_ms = 0;
        if (suspended.load()) {
            last_valid = false;
        } else {
            const State s = state_fn ? state_fn() : State{};
            Frame f{};
            interval_ms = RenderAmbient(s, (now - epoch) / 1e6f, &f);
            const bool cue_running = RenderCues(now, &f);
            if (cue_running) interval_ms = 20;
            if (static_cast<Style>(style.load()) == Style::kQuiet) {
                // Quiet: no light while recording; elsewhere the chain stays
                // dark unless an alert runs, and the status LED is softer.
                Active c;
                taskENTER_CRITICAL(&spin);
                c = chain_cue;
                taskEXIT_CRITICAL(&spin);
                const bool alert = c.on && (c.cue == Cue::kReminder || c.cue == Cue::kAlarm || c.cue == Cue::kPing ||
                                            c.cue == Cue::kCelebrate || c.cue == Cue::kError);
                const bool recording = s.ambient == Ambient::kCapture;
                for (int i = 0; i < kChain; ++i) {
                    f.chain[i] = recording ? kBlack : alert ? Scale(f.chain[i], 0.45f) : Scale(f.chain[i], 0.0f);
                }
                f.status = recording && !alert ? kBlack : Scale(f.status, 0.35f);
            }
            uint8_t bytes[3 * (kChain + 1)] = {};
            if (lights.load()) {
                for (int i = 0; i < kChain; ++i) {
                    bytes[3 * i + 0] = Level(f.chain[i].r);
                    bytes[3 * i + 1] = Level(f.chain[i].g);
                    bytes[3 * i + 2] = Level(f.chain[i].b);
                }
                bytes[15] = Level(f.status.r);
                bytes[16] = Level(f.status.g);
                bytes[17] = Level(f.status.b);
            }
            if (!last_valid || std::memcmp(bytes, last, 15) != 0) hw::LedArray(bytes);
            if (!last_valid || std::memcmp(bytes + 15, last + 15, 3) != 0) hw::LedStatus(bytes[15], bytes[16], bytes[17]);
            std::memcpy(last, bytes, sizeof(last));
            last_valid = true;
        }
        TickType_t wait = portMAX_DELAY;
        if (interval_ms) wait = pdMS_TO_TICKS(interval_ms);
        if (next_pulse) {
            const int64_t until = std::max<int64_t>(1000, next_pulse - esp_timer_get_time());
            wait = std::min<TickType_t>(wait, std::max<TickType_t>(1, pdMS_TO_TICKS(until / 1000)));
        }
        ulTaskNotifyTake(pdTRUE, wait);
    }
}

bool LoadFlag(nvs_handle_t h, const char* key, bool fallback) {
    uint8_t v = fallback;
    nvs_get_u8(h, key, &v);
    return v != 0;
}

void SaveFlag(const char* key, bool on) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, key, on ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
}

}  // namespace

void Init(StateFn state) {
    state_fn = state;
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
        lights = LoadFlag(h, "fx_light", true);
        haptics = LoadFlag(h, "fx_haptic", true);
        breathing = LoadFlag(h, "fx_breath", true);
        uint8_t st = 0;
        if (nvs_get_u8(h, "fx_style", &st) == ESP_OK && st <= 1) style = st;
        nvs_close(h);
    }
    // The stack lives in the LP RAM (unused otherwise), leaving the DMA-capable
    // RAM to the Wi-Fi driver's buffers.
    if (!task && xTaskCreateWithCaps(Task, "fx", 3072, nullptr, 3, &task, MALLOC_CAP_RTCRAM | MALLOC_CAP_8BIT) != pdPASS) {
        task = nullptr;
        xTaskCreate(Task, "fx", 3072, nullptr, 3, &task);
    }
    std::printf("HC fx init lights=%d haptics=%d breathing=%d\n", lights.load(), haptics.load(), breathing.load());
}

void Poke() {
    if (task) xTaskNotifyGive(task);
}

void Play(Cue cue, int arg) {
    if (muted.load() && cue != Cue::kAlarm) return;
    const int64_t now = esp_timer_get_time();
    taskENTER_CRITICAL(&spin);
    if (ChainMs(cue)) chain_cue = {cue, arg, now, true};
    if (StatusMs(cue)) status_cue = {cue, arg, now, true};
    Haptic(cue, now);
    taskEXIT_CRITICAL(&spin);
    Poke();
}

void UnlockProgress(float p) {
    taskENTER_CRITICAL(&spin);
    unlock_p = p;
    taskEXIT_CRITICAL(&spin);
    Poke();
}

void Mute(bool m) {
    muted = m;
    Suspend(m);
}

void Suspend(bool s) {
    if (suspended.exchange(s) != s) Poke();
}

bool Lights() { return lights.load(); }
void SetLights(bool on) {
    lights = on;
    SaveFlag("fx_light", on);
    Poke();
}
bool Haptics() { return haptics.load(); }
void SetHaptics(bool on) {
    haptics = on;
    SaveFlag("fx_haptic", on);
}
Style GetStyle() { return static_cast<Style>(style.load()); }
void SetStyle(Style value) {
    style = static_cast<uint8_t>(value);
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "fx_style", static_cast<uint8_t>(value));
        nvs_commit(h);
        nvs_close(h);
    }
    Poke();
}
bool Breathing() { return breathing.load(); }
void SetBreathing(bool on) {
    breathing = on;
    SaveFlag("fx_breath", on);
    Poke();
}

}  // namespace fx
