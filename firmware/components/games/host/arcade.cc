// The shelf and what stands over the games, driven by a list of keys, as a sheet of pictures.
//   arcade <out.ppm> <columns> <word>...   words: l r u d a b start select (a short press), wait<ms>, shot, zh, best<n>, watch:<id>, tilt<-100..100>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "games/arcade.h"
#include "games/sound.h"
using namespace games;
struct Card : Host {
    bool zh = false; std::map<std::string, int> best; std::string heard;
    void Sound(const char* s, int n, float) override { Tone t[2]; if (!Resolve(s, n, 1, t)) heard += "?"; heard += s; heard += ' '; }
    void Rumble(int) override {} void Hold(float, float, float) override {} void Prepare(const char*) override {} void Senses(bool, bool) override {}
    int Best(const char* id) override { return best.count(id) ? best[id] : 0; } void KeepBest(const char* id, int n) override { best[id] = n; } bool Chinese() override { return zh; } uint32_t Seed() override { return 5; }
};
int main(int n, char** v) {
    if (n < 4) return 1;
    Card card; Arcade a(card); num now = 1000; std::vector<std::vector<uint32_t>> shots; a.Open(now);
    auto run = [&](int ms) { for (int i = 0; i < ms; i += 16) { now += 16; a.Move(0.016, now); if (i % 32 == 0) a.Draw(now); } };
    for (int i = 3; i < n; ++i) {
        const std::string w = v[i]; Button b; bool key = true;
        if (w == "l") b = Button::kLeft; else if (w == "r") b = Button::kRight; else if (w == "u") b = Button::kUp; else if (w == "d") b = Button::kDown; else if (w == "a") b = Button::kA; else if (w == "b") b = Button::kB; else if (w == "start") b = Button::kStart; else if (w == "select") b = Button::kSelect; else key = false, b = Button::kA;
        if (key) { if (!a.Key(b, true, now)) std::printf("leaves with %s\n", w.c_str()); run(48); a.Key(b, false, now); run(16); }
        else if (w == "zh") card.zh = true; else if (w.rfind("wait", 0) == 0) run(std::atoi(w.c_str() + 4)); else if (w.rfind("best", 0) == 0) for (int k = 0; k < kShelfCount; ++k) card.best[kShelf[k]->entry.meta.id] = std::atoi(w.c_str() + 4);
        else if (w.rfind("watch:", 0) == 0) a.Watch(w.c_str() + 6, now); else if (w.rfind("tilt", 0) == 0) a.Feel(std::atoi(w.c_str() + 4) / 100.0f, 0, 0);
        else if (w == "shot") { Pen& p = a.Draw(now); shots.emplace_back(p.data, p.data + p.w * p.h); }
    }
    const int cols = std::atoi(v[2]), rows = (static_cast<int>(shots.size()) + cols - 1) / cols, W = cols * 164, H = rows * 90; std::vector<uint32_t> img(W * H, 0x202020);
    for (size_t k = 0; k < shots.size(); ++k) for (int y = 0; y < kViewH; ++y) for (int x = 0; x < kViewW; ++x) img[(k / cols * 90 + 2 + y) * W + k % cols * 164 + 2 + x] = shots[k][y * kViewW + x] & 0xffffff;
    FILE* f = std::fopen(v[1], "wb"); std::fprintf(f, "P6 %d %d 255\n", W * 2, H * 2);
    for (int y = 0; y < H * 2; ++y) for (int x = 0; x < W * 2; ++x) { const uint32_t c = img[y / 2 * W + x / 2]; const uint8_t b[3] = {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)}; std::fwrite(b, 1, 3, f); }
    std::fclose(f); std::printf("%zu pictures, state %s; heard: %s\n", shots.size(), a.State(), card.heard.substr(0, 700).c_str());
}
