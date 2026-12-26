// The same as play.mjs with the game of this folder.   play <small|run|quiet|palace> <seed> <auto|hands|cover> [steps] [best] [picture-step out.ppm]
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "games/game.h"
using namespace games;

static uint32_t Hash(const Pen& p) { uint32_t h = 2166136261u; for (int i = 0; i < p.w * p.h; ++i) h = (h ^ p.data[i]) * 16777619u; return h; }
static void Save(const Pen& p, const char* file) {
    FILE* f = std::fopen(file, "wb"); std::fprintf(f, "P6 %d %d 255\n", p.w, p.h);
    for (int i = 0; i < p.w * p.h; ++i) { const uint8_t c[3] = {uint8_t(p.data[i] >> 16), uint8_t(p.data[i] >> 8), uint8_t(p.data[i])}; std::fwrite(c, 1, 3, f); }
    std::fclose(f);
}
struct Out : Sink { int step = 0; void Sound(const char* name, int n) override { std::printf("%d sound %s %d\n", step, name, n * 1000); } };
struct Script : HandSource {
    Player* player = nullptr; uint32_t q = 0; Hands h;
    uint32_t Rnd() { q = q * 1664525u + 1013904223u; return q >> 16; }
    Hands Next() override {
        if (player) return player->Step();
        const uint32_t r = Rnd();
        if (r % 9 == 0) { const int k = r >> 4 & 15; h.left = k == 1 || k == 2; h.right = k > 2 && k < 9; h.up = k == 9; h.down = k == 10 || k == 11; }
        if ((r >> 8) % 11 == 0) h.a = !h.a;
        return h;
    }
};
int main(int n, char** v) {
    if (n < 4) return 1;
    const char *id = v[1], *how = v[3]; const uint32_t seed = std::strtoul(v[2], nullptr, 10); const int steps = n > 4 ? std::atoi(v[4]) : 3600, best = n > 5 ? std::atoi(v[5]) : 0, shot = n > 7 ? std::atoi(v[6]) : -1;
    const struct { const char* id; Game* (*begin)(uint32_t, int); void (*cover)(Pen&, num); } all[] = {
#ifdef WITH_small
        {"small", BeginSmall, CoverSmall},
#endif
#ifdef WITH_run
        {"run", BeginRun, CoverRun},
#endif
#ifdef WITH_quiet
        {"quiet", BeginQuiet, CoverQuiet},
#endif
#ifdef WITH_palace
        {"palace", BeginPalace, CoverPalace},
#endif
    };
    for (auto& e : all) if (!std::strcmp(e.id, id)) {
        if (!std::strcmp(how, "cover")) { Pen p(72, 48); for (int i = 0; i <= steps; ++i) { e.cover(p, i / 30.0); std::printf("%d %08x\n", i, Hash(p)); if (i == shot) Save(p, v[7]); } return 0; }
        std::unique_ptr<Game> g(e.begin(seed, best)); Script s; s.q = seed ^ 0x9e3779b9u; if (!std::strcmp(how, "auto")) s.player = g->Auto(); Out out; int after = 0;
        for (int i = 1; i <= steps; ++i) {
            out.step = i; g->Run(1.0 / 60 + 1e-7, s, out);
            if (i % 6 == 0) { Pen& p = g->Draw(); std::printf("%d %08x %d %d ", i, Hash(p), g->Score(), g->Over()); for (int k = 0; k < 6; ++k) std::printf("%d%c", Round(g->lamps[k] * 1000), k < 5 ? ',' : '\n'); if (i == shot) Save(p, v[7]); }
            if (g->Over() && i > 60 && i % 6 == 0 && ++after > 60) break;
        }
        return 0;
    }
    return 1;
}
