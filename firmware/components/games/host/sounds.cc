// Writes sounds as WAV files to listen to and prints their length and peak:  sounds <folder> [name n]...   (without names: all, first step)
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "games/sound.h"
using namespace games;
int main(int n, char** v) {
    if (n < 2) return 1;
    static const char* kAll[] = {"a-down", "cross-down", "wheel", "save", "jump", "land", "step", "take", "near", "hit", "count", "door", "lamp-on", "slot", "splash", "ping", "pulse", "ring", "full", "wind", "cat", "hundred", "friend", "bell", "note", "tick", "flame", "puff", "clang", "thunder", "think", "best", "over", "mark", "place", "home", "message"};
    double total = 0;
    for (int i = 0; i < (n > 2 ? (n - 2) / 2 : static_cast<int>(sizeof kAll / sizeof *kAll)); ++i) {
        const char* name = n > 2 ? v[2 + 2 * i] : kAll[i]; const int k = n > 2 ? std::atoi(v[3 + 2 * i]) : 0;
        Tone t[2]; if (!Resolve(name, k, 1, t)) { std::printf("%-12s missing\n", name); return 1; }
        const Pcm* p = Take(t[0]); Mixer m; m.Start(p, t[0].loud, t[0].lean);
        std::string f = std::string(v[1]) + "/" + name + ".wav"; FILE* o = std::fopen(f.c_str(), "wb"); int16_t b[240]; int peak = 0, len = p->n / 240 + 2; double e = 0;
        const uint32_t bytes = len * 480, h[11] = {0x46464952, 36 + bytes, 0x45564157, 0x20746d66, 16, 0x00010001, kSoundRate, kSoundRate * 2, 0x00100002, 0x61746164, bytes}; std::fwrite(h, 4, 11, o);
        for (int q = 0; q < len; ++q) { m.Mix(b, 240); for (int16_t s : b) { peak = std::max(peak, std::abs(s)); e += double(s) * s; if (s != s) return 1; } std::fwrite(b, 2, 240, o); }
        std::fclose(o); total += p->n / double(kSoundRate);
        std::printf("%-12s %5.0f ms  peak %5.1f dB  rms %5.1f dB\n", name, p->n * 1000.0 / kSoundRate, 20 * std::log10(peak / 32768.0 + 1e-9), 10 * std::log10(e / (len * 240) / 32768 / 32768 + 1e-12));
    }
    std::printf("%.1f s in all\n", total);
}
