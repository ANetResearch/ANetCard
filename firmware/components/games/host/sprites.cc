// The painted parts of "Tidings" as pictures with a transparent ground, for other pages and games.   sprites <folder>
// Each file is a strip: <name>_<width of a frame>x<height>_<frames>.pam, one pixel for one pixel; tools/sprites_png.py turns them into PNG.
#include <cstdio>
#include <string>

#include "../src/angler/app.h"
#include "../src/angler/fish.h"
#include "../src/angler/text.h"
using namespace games; using namespace games::tide;
static std::string to;
template <class F> void Strip(const std::string& name, int w, int h, int n, F draw) {
    Pen all(w * n, h); std::memset(all.data, 0, w * n * h * 4u); Pen one(w, h);
    for (int i = 0; i < n; ++i) { std::memset(one.data, 0, w * h * 4u); draw(one, i); for (int y = 0; y < h; ++y) std::memcpy(all.data + y * w * n + i * w, one.data + y * w, w * 4u); }
    char b[64]; std::snprintf(b, sizeof b, "_%dx%d_%d.pam", w, h, n); FILE* f = std::fopen((to + "/" + name + b).c_str(), "wb"); if (!f) return;
    std::fprintf(f, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", w * n, h); for (int i = 0; i < w * n * h; ++i) { const uint32_t v = all.data[i]; const uint8_t q[4] = {uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v), uint8_t(v >> 24)}; std::fwrite(q, 1, 4, f); } std::fclose(f);
}
int main(int argc, char** v) {
    if (argc < 2) return 1; to = v[1]; if (!OpenContent()) return 2; const Air day = AirAt(600, kClear, 0), night = AirAt(1290, kClear, 0);
    static const char* const boats[] = {"", "rowboat", "sailboat", "steamer", "lightship", "icebreaker"};
    for (int b = 1; b <= 5; ++b) { Strip(std::string("boat_") + boats[b] + "_day", 112, 72, 8, [&](Pen& p, int i) { Boat(p, b, 52, 58, i * 0.25f, day, false); }); Strip(std::string("boat_") + boats[b] + "_night", 112, 72, 8, [&](Pen& p, int i) { Boat(p, b, 52, 58, i * 0.25f, night, true); }); }
    static const char* const fish[] = {"Atlantic mackerel", "Black seabream", "Common carp", "Starry puffer", "Whitespotted conger", "Spotted sea bass", "Northern pike", "Garfish", "Red gurnard", "European flounder", "Grass carp", "Largemouth bass"};
    for (const char* s : fish) { const int k = FishIndex(s); if (k < 0) { std::printf("no %s\n", s); continue; } std::string n = s; for (char& c : n) c = c == ' ' ? '-' : static_cast<char>(std::tolower(c)); for (int size : {32, 64}) Strip("fish_" + n + "_" + std::to_string(size), size + 16, size * 3 / 4 + 8, 8, [&](Pen& p, int i) { Dress d; d.t = i * 0.13f; d.face = 1; DrawFish(p, k, p.w / 2.0f, p.h / 2.0f, size, d); }); }
    Strip("angler_walk", 28, 30, 8, [&](Pen& p, int i) { Face f; f.frame = i; f.mouth = Mouth::kSmile; f.eyes = Eyes::kOpen; Smiley(p, 14, 28, f); });
    Strip("angler_moods", 28, 30, 7, [&](Pen& p, int i) { Face f; f.eyes = i == 1 ? Eyes::kShut : i == 5 ? Eyes::kTight : Eyes::kOpen; f.mouth = i == 2 ? Mouth::kO : i == 3 ? Mouth::kOpen : i == 5 ? Mouth::kFlat : Mouth::kSmile; f.lean = i == 5 ? -1 : 0; f.squash = i == 5; f.pose = i == 6 ? Pose::kSit : f.pose; Smiley(p, 14, 28, f); });
    Strip("float", 9, 9, 1, [&](Pen& p, int) { p.Rect(3, 1, 3, 3, kSignal); p.Rect(3, 4, 3, 2, kCardWhite); p.Dot(4, 0, kCardInk); });
    struct Look { const char* n; int water, minute, sky, surf; }; static constexpr Look looks[] = {{"noon", 0, 660, kClear, 40}, {"dusk", 0, 1110, kClear, 40}, {"night", 0, 1300, kClear, 40}, {"reef", 6, 660, kClear, 34}, {"high-sea", 9, 1100, kClear, 46}, {"storm", 9, 700, kStormy, 46}, {"ice", 8, 640, kSnowy, 44}, {"kelp", 4, 700, kClear, 24}};
    for (const Look& l : looks) Strip(std::string("water_") + l.n, 160, 86, 60, [&](Pen& p, int i) { const Air a = AirAt(l.minute, l.sky, l.water); const fl t = 5 + i / 15.0f; Heaven(p, a, l.surf, t, 4, l.minute, 20); Backdrop(p, a, l.water, 20, l.surf, t); UnderWater(p, a, l.water, 20, l.surf, 3, t); Skin(p, a, l.water, 20, l.surf, t); Weather(p, a, t, 1, l.surf); });
    return 0;
}
