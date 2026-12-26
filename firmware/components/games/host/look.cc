// A sheet of pictures of a game that plays itself, and how far such a player gets.
//   look <id> <seed> <out.ppm> <columns> <step> <step> ...     pictures at these steps (60 a second); c<step>: of the label
//   look <id> rounds <n>                                       n rounds to their end: the scores
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "games/arcade.h"
#include "games/sound.h"
using namespace games;
struct Out : Sink { std::map<std::string, int> n; void Sound(const char* s, int) override { ++n[s]; Tone t[2]; if (!Resolve(s, 0, 1, t)) std::printf("no sound: %s\n", s); } };
struct Own : HandSource { Player* p; Hands Next() override { return p->Step(); } };
int main(int n, char** v) {
    if (n < 4) return 1;
    const int i = ShelfIndex(v[1]); if (i < 0) return 1;
    const Entry& e = kShelf[i]->entry;
    if (!std::strcmp(v[2], "rounds")) {
        std::vector<int> s; double secs = 0; std::map<std::string, int> all;
        for (int k = 0; k < std::atoi(v[3]); ++k) { std::unique_ptr<Game> g(e.begin(100 + k * 77, 0)); Own o; o.p = g->Auto(); Out out; int t = 0; while (!g->Over() && t < 60 * 900) { g->Run(kStep + 1e-7, o, out); if (++t % 97 == 0) g->Draw(); } s.push_back(g->Score()); secs += t / 60.0; for (auto& [a, b] : out.n) all[a] += b; }
        std::sort(s.begin(), s.end()); std::printf("%s: %zu rounds, score min %d median %d max %d, mean length %.0f s; ", v[1], s.size(), s.front(), s[s.size() / 2], s.back(), secs / s.size());
        for (auto& [a, b] : all) std::printf("%s %d ", a.c_str(), b); std::printf("\n"); return 0;
    }
    const int cols = std::atoi(v[4]), m = n - 5, rows = (m + cols - 1) / cols, W = cols * 164, H = rows * 90; std::vector<uint32_t> img(W * H, 0x202020);
    std::unique_ptr<Game> g(e.begin(std::strtoul(v[2], nullptr, 10), 0)); Own o; o.p = g->Auto(); Out out; int t = 0;
    for (int k = 0; k < m; ++k) {
        Pen label(72, 48), *p;
        if (v[5 + k][0] == 'c') { e.cover(label, std::atoi(v[5 + k] + 1) / 60.0); p = &label; }
        else { const int to = std::atoi(v[5 + k]); while (t < to) { g->Run(kStep + 1e-7, o, out); ++t; } p = &g->Draw(); }
        for (int y = 0; y < p->h; ++y) for (int x = 0; x < p->w; ++x) img[(k / cols * 90 + 2 + y) * W + k % cols * 164 + 2 + x] = p->data[y * p->w + x] & 0xffffff;
    }
    FILE* f = std::fopen(v[3], "wb"); std::fprintf(f, "P6 %d %d 255\n", W * 2, H * 2);
    for (int y = 0; y < H * 2; ++y) for (int x = 0; x < W * 2; ++x) { const uint32_t c = img[y / 2 * W + x / 2]; const uint8_t b[3] = {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)}; std::fwrite(b, 1, 3, f); }
    std::fclose(f); std::printf("score %d over %d; ", g->Score(), g->Over()); for (auto& [a, b] : out.n) std::printf("%s %d ", a.c_str(), b); std::printf("\n");
}
