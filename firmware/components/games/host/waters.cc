// Can every fish of Tidings be caught? For all waters, hours, kinds of weather, seasons, depths and baits it is reckoned what swims by;
// for each species the best place and hour is kept, and how many of a hundred shadows it is there.   waters [the rarest N to print]
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../src/angler/world.h"
using namespace games; using namespace games::tide;

int main(int argc, char** argv) {
    OpenContent(); static World w; w.Fresh(7); w.s.boat = 5; w.s.rod = w.s.line = w.s.reel = kLevels - 1; w.s.lantern = 1; w.s.baits = 0xff; for (auto& c : w.s.count) c = 1;
    struct Best { float p = 0; int place = 0, minute = 0, sky = 0, season = 0, layer = 0, bait = 0; }; std::vector<Best> best(kFishCount);
    std::vector<float> n(kFishCount); long empty[kWaterMost] = {}, asked = 0; int deaf = 0; if (!OpenContent()) return std::puts("no content"), 1;
    for (int place = 0; place < kWaterCount; ++place) for (int season = 0; season < 4; ++season) for (int sky = 0; sky < kSkies; ++sky)
        for (int m : {330, 420, 600, 780, 960, 1110, 1200, 1320, 1500}) { bool alive = false; w.s.day = season * kSeasonDays; w.s.minute = m; for (int layer = 0; layer < w.Layers(place); ++layer) for (int bait = 0; bait < kBaits; ++bait) {
            float sum = 0; for (int f = 0; f < kFishCount; ++f) sum += n[f] = w.Weight(f, place, layer, 0.8f, bait, sky, -1); ++asked; if (sum <= 0) { ++empty[place]; continue; } alive = true;
            for (int f = 0; f < kFishCount; ++f) if (const float p = n[f] / sum; p > best[f].p) best[f] = {p, place, m, sky, season, layer, bait};
        } if (!alive) ++deaf, std::printf("EMPTY  %s at %d:%02d, %s, %s\n", WaterName(place, false), m / 60, m % 60, SkyName(sky, false), SeasonName(season, false)); }
    int never = 0, old = 0; std::vector<int> order;
    for (int f = 0; f < kFishCount; ++f) { if (kFish[f].rare == kLegend) { ++old; int at = 0; for (int p = 0; p < kPlaces; ++p) at += w.LegendOf(p) == f; if (at != 1) std::printf("the old one %s lives at %d waters\n", FishName(f, false), at); continue; } if (best[f].p <= 0) ++never, std::printf("NEVER  %s / %s\n", FishName(f, false), FishName(f, true)); order.push_back(f); }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return best[a].p < best[b].p; });
    std::printf("%ld questions; %d species, %d old ones, never seen: %d\n", asked, static_cast<int>(order.size()), old, never);
    for (int i = 0; i < (argc > 1 ? std::atoi(argv[1]) : 12) && i < static_cast<int>(order.size()); ++i) { const Best& b = best[order[i]]; std::printf("  %5.1f %%  %-26s %-18s %2d:%02d  %-8s %-7s layer %d bait %d\n", b.p * 100, FishName(order[i], false), WaterName(b.place, false), b.minute / 60, b.minute % 60, SkyName(b.sky, false), SeasonName(b.season, false), b.layer, b.bait); }
    std::printf("of a hundred depths and hours, without anything:"); for (int p = 0; p < kWaterCount; ++p) std::printf(" %s %ld,", WaterName(p, false), empty[p] * 100 * kWaterCount / asked); std::puts("");
    return never > 0 || deaf > 0;
}
