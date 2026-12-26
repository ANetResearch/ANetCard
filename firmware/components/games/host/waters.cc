// Can every fish of Tidings be caught? All waters, hours, kinds of weather, seasons, depths and baits are asked what swims by, many times over;
// for each species the best place and hour is kept, and how many of a hundred shadows it is there.   waters [the rarest N to print]
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../src/angler/world.h"
using namespace games; using namespace games::tide;

int main(int argc, char** argv) {
    static World w; w.Fresh(7); w.s.boat = 5; w.s.rod = w.s.line = w.s.reel = kLevels - 1; w.s.lantern = 1; w.s.baits = 0xff; for (auto& c : w.s.count) c = 1;
    struct Best { float p = 0; int place = 0, minute = 0, sky = 0, season = 0, layer = 0, bait = 0; }; std::vector<Best> best(kFishCount);
    std::vector<int> n(kFishCount); long asked = 0, finds = 0, empty = 0; int still[kPlaces] = {}, deaf = 0;
    for (int place = 0; place < kPlaces; ++place) for (int season = 0; season < 4; ++season) for (int sky = 0; sky < kSkies; ++sky)
        for (int m : {330, 420, 600, 780, 960, 1110, 1200, 1320, 1500}) { int alive = 0; for (int layer = 0; layer < w.Layers(place); ++layer) for (int bait = 0; bait < kBaits; ++bait) {
            w.s.day = season * kSeasonDays; w.s.minute = m; w.sky_test = sky; std::fill(n.begin(), n.end(), 0); constexpr int kAsk = 120; int none = 0;
            for (int i = 0; i < kAsk; ++i) { const int f = w.Choose(place, layer, 0.8f, bait); ++asked; if (f == -2) { ++empty; ++none; continue; } if (f < 0) { ++finds; continue; } if (!w.Lives(f, place)) { std::printf("%s is not at home at %s\n", FishName(f, false), WaterName(place, false)); return 1; } ++n[f]; }
            for (int f = 0; f < kFishCount; ++f) if (const float p = n[f] / float(kAsk); p > best[f].p) best[f] = {p, place, m, sky, season, layer, bait};
            if (!bait) alive += none < kAsk / 2, still[place] += none >= kAsk / 2;
        } if (!alive) ++deaf, std::printf("EMPTY  %s at %d:%02d, %s\n", WaterName(place, false), m / 60, m % 60, SkyName(sky, false)); }
    int never = 0, old = 0; std::vector<int> order;
    for (int f = 0; f < kFishCount; ++f) { if (kFish[f].rare == kLegend) { ++old; int at = 0; for (int p = 0; p < kPlaces; ++p) at += w.LegendOf(p) == f; if (at != 1) std::printf("the old one %s lives at %d waters\n", FishName(f, false), at); continue; } if (best[f].p <= 0) ++never, std::printf("NEVER  %s / %s\n", FishName(f, false), FishName(f, true)); order.push_back(f); }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return best[a].p < best[b].p; });
    std::printf("%ld shadows, %ld of them finds; %d species, %d old ones, never seen: %d\n", asked, finds, static_cast<int>(order.size()), old, never);
    for (int i = 0; i < (argc > 1 ? std::atoi(argv[1]) : 12) && i < static_cast<int>(order.size()); ++i) { const Best& b = best[order[i]]; std::printf("  %5.1f %%  %-26s %-18s %2d:%02d  %-8s %-7s layer %d bait %d\n", b.p * 100, FishName(order[i], false), WaterName(b.place, false), b.minute / 60, b.minute % 60, SkyName(b.sky, false), SeasonName(b.season, false), b.layer, b.bait); }
    std::printf("%ld times nothing at that depth; depths without fish at some hour:", empty); for (int p = 0; p < kPlaces; ++p) std::printf(" %d", still[p]); std::printf(" of %d for each layer\n", 4 * kSkies * 9);
    return never > 0 || deaf > 0;
}
