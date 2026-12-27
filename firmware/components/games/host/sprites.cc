// The painted parts of "Tidings" as pictures with a transparent ground, for other pages and games.   sprites <folder>
// Each file is a strip: <name>_<width of a frame>x<height>_<frames>.pam, one pixel for one pixel; tools/sprites_png.py turns them into PNG.
#include <algorithm>
#include <cstdio>
#include <cstring>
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
// ---- Cole, who is no smiley: 15 pixels high, looks to the left ----
struct Tip { float x, y; };
static std::string tips;
static constexpr uint32_t kHair = 0x262b42, kHairLight = 0x4b587c, kSkin = 0xd09a74, kSkinDark = 0x9c654c, kCoat = 0x35486a, kCoatLight = 0x5a7499, kCloth = 0x5a463e, kBoots = 0x2b2430, kPencil = 0xf0b84a;
enum Pose1 { cSit, cStand, cWind, cLean, cGone, cArms };
static void Bow(Pen& p, float x0, float y0, float x1, float y1, float bend) {      // the rod: thick at the hand, and bent towards the water
    const float mx = (x0 + x1) / 2 - 2 - bend * 2, my = (y0 + y1) / 2 - 3 - bend * 7; float ox = x0 + 4, oy = y0 + 3; for (int i = 0; i <= 14; ++i) { const float q = i / 14.0f, a = (1 - q) * (1 - q), b = 2 * q * (1 - q), c = q * q, x = a * x0 + b * mx + c * x1, y = a * y0 + b * my + c * y1; p.Line(ox, oy, x, y, i < 6 ? 0x9a6c40 : i < 11 ? 0xc79a62 : 0xe6cfa0); ox = x; oy = y; }
}
static Tip Cole(Pen& p, int x, int y, Pose1 pose, int f) {      // x: the middle of the body, y: the soles
    static constexpr const char* head[] = {"..hHHhH..", ".hHHHHHH.", "hHHHHHHHy", "HhsHHsHH.", ".sesssHs.", ".ssssdsH.", "..sssdd.."}, *shut[] = {"..hHHhH..", ".hHHHHHH.", "hHHHHHHHy", "HhsHHsHH.", ".sdsssHs.", ".ssssdsH.", "..sssdd.."}, *open[] = {"..hHHhH..", ".hHHHHHH.", "hHHHHHHHy", "HhsHHsHH.", ".sesssHs.", ".sedsdsH.", "..sssdd.."}, *glad[] = {"..hHHhH..", ".hHHHHHH.", "hHHHHHHHy", "HhsHHsHH.", ".sesssHs.", ".swwsdsH.", "..sssdd.."};
    static constexpr const char* coat[] = {"..JJjjj..", ".JJjjjjj.", ".Jjjjjjj.", "..Jjjjj.."}; static constexpr const char* stand[] = {"..ttttt..", "..tt.tt..", "..tt.tt..", "..bb.bb.."}, *wide[] = {"..ttttt..", ".tt..tt..", ".tt...tt.", "bb....bb."}, *sit[] = {"ttttttt..", "tt.......", "bb......."};
    const Inks inks{{'h', kHairLight}, {'H', kHair}, {'s', kSkin}, {'d', kSkinDark}, {'e', 0x17151d}, {'w', 0xf6efe2}, {'y', kPencil}, {'j', kCoat}, {'J', kCoatLight}, {'t', kCloth}, {'b', kBoots}};
    const bool breath = f == 1 || f == 2; int lean = 0, top = y - 15 + 1, down = 0; if (pose == cSit) down = 3; if (pose == cSit || pose == cStand) down += breath; if (pose == cWind) lean = 1 + (f & 1); if (pose == cLean) lean = 3 + (f == 1 || f == 2), down = 1; if (pose == cGone) lean = f == 0 ? 5 : f == 1 ? 3 : 1, down = f == 0 ? 2 : f == 1 ? 1 : 0; if (pose == cArms) lean = 1, down = f & 1;
    const int l = x - 4; if (pose == cSit) p.Draw(Art(sit), l - 2, y - 2, inks); else p.Draw(Art(pose == cStand || pose == cArms ? stand : wide), l, y - 3, inks);
    for (int i = 0; i < 4; ++i) { const char* row[1] = {coat[i]}; p.Draw(Art(row), l + lean * (4 - i) / 5, top + 7 + down + i, inks); }
    if (down > 0 && pose != cSit) p.Rect(l + 2, top + 11 + down - 1, 5, 1, kCoat);
    const int hx = l + lean, hy = top + down; p.Draw(Art(pose == cGone ? open : pose == cArms ? glad : (pose == cSit || pose == cStand) && f == 3 ? shut : head), hx, hy, inks);
    Tip t{0, 0}; const float ax = static_cast<float>(hx) + 1, ay = static_cast<float>(hy) + 10;      // where the hands are
    const auto hand = [&](float u, float v) { p.Rect(R(u), R(v), 2, 2, kSkin); };
    switch (pose) {
        case cSit: case cStand: t = {ax - 25, ay - 15 + (f == 1) - (f == 3)}; Bow(p, ax, ay, t.x, t.y, 0.1f); p.Line(ax + 4, ay - 1, ax + 1, ay, kCoatLight); hand(ax - 1, ay - 1); break;
        case cWind: { t = {ax - 23, ay - 13 + (f & 1)}; Bow(p, ax, ay, t.x, t.y, 0.5f); static constexpr int8_t c[4][2] = {{0, -2}, {-2, 0}, {0, 2}, {2, 0}}; p.Rect(R(ax) + 1, R(ay), 3, 3, 0xb98238); p.Dot(R(ax) + 2, R(ay) + 1, 0x6b4a24); p.Line(ax + 5, ay - 1, ax + 2 + c[f][0], ay + 1 + c[f][1], kCoatLight); p.Rect(R(ax) + 2 + c[f][0], R(ay) + 1 + c[f][1], 2, 1, kSkin); hand(ax - 2, ay - 1); break; }
        case cLean: t = {ax - 20 + (f & 1), ay - 6 + (f == 2)}; Bow(p, ax, ay - 1, t.x, t.y, 1.25f); p.Line(ax + 4, ay - 1, ax, ay - 1, kCoatLight); p.Line(ax + 5, ay, ax + 2, ay + 1, kCoat); hand(ax - 1, ay - 2); hand(ax + 2, ay); break;
        case cGone: t = {ax - (f == 0 ? 10 : f == 1 ? 16 : 20), ay - (f == 0 ? 25 : f == 1 ? 23 : 20)}; Bow(p, ax, ay - 1, t.x, t.y, -0.2f); if (f < 3) { p.Line(t.x, t.y, t.x - 3 - f, t.y + 3 + f * 2, 0xe8e5e2); p.Dot(R(t.x) - 5 - f, R(t.y) + 3 + f * 3, 0xe8e5e2); } p.Line(ax + 4, ay - 1, ax, ay - 1, kCoatLight); hand(ax - 1, ay - 2); break;
        default: { Dress d; d.t = f * 0.16f; d.face = -1; DrawFish(p, FishIndex("Spotted sea bass"), x - 2.0f, static_cast<float>(hy) + 13, 22, d); p.Rect(l, hy + 12, 2, 2, kSkin); p.Rect(l + 8, hy + 13, 2, 2, kSkin); p.Rect(l + 8, hy + 10, 2, 3, kCoat); p.Rect(l + 1, hy + 9, 2, 3, kCoatLight); break; }
    }
    return t;
}
static void Turn(Pen& p) { for (int y = 0; y < p.h; ++y) std::reverse(p.data + y * p.w, p.data + (y + 1) * p.w); }
int main(int argc, char** v) {
    if (argc < 2) return 1; to = v[1]; if (!OpenContent()) return 2; const Air day = AirAt(600, kClear, 0), night = AirAt(1290, kClear, 0);
    static const char* const boats[] = {"", "rowboat", "sailboat", "steamer", "lightship", "icebreaker"};
    for (int b = 1; b <= 5; ++b) { Strip(std::string("boat_") + boats[b] + "_day", 112, 72, 8, [&](Pen& p, int i) { Boat(p, b, 52, 58, i * 0.25f, day, false); }); Strip(std::string("boat_") + boats[b] + "_night", 112, 72, 8, [&](Pen& p, int i) { Boat(p, b, 52, 58, i * 0.25f, night, true); }); }
    static const char* const poses[] = {"sit", "stand", "wind", "lean", "gone", "fish"}; tips = "{";
    for (int light = 0; light < 2; ++light) Strip(std::string("boat_rowboat_left_") + (light ? "night" : "day"), 112, 72, 8, [&](Pen& p, int i) { Boat(p, 1, 52, 58, i * 0.25f, light ? night : day, light); Turn(p); });
    for (int k = 0; k < 6; ++k) {
        std::string t; const auto add = [&](int i, Tip q) { char b[40]; std::snprintf(b, sizeof b, "%s[%d,%d]", i ? "," : "", R(q.x), R(q.y)); t += b; };
        Strip(std::string("cole_") + poses[k], 56, 40, 4, [&](Pen& p, int i) { add(i, Cole(p, 38, 38, static_cast<Pose1>(k), i)); }); tips += std::string(tips.size() > 1 ? "," : "") + "\"cole_" + poses[k] + "\":[" + t + "]"; t.clear();
        Strip(std::string("cole_boat_") + poses[k], 112, 72, 4, [&](Pen& p, int i) { const Tip q = Cole(p, 61, k == 0 ? 50 : 51, static_cast<Pose1>(k), i); Pen b(112, 72); std::memset(b.data, 0, 112 * 72 * 4u); Boat(b, 1, 52, 58, 0, day, false); Turn(b); for (int j = 0; j < 112 * 72; ++j) if (b.data[j] >> 24) p.data[j] = b.data[j]; add(i, q); }); tips += ",\"cole_boat_" + std::string(poses[k]) + "\":[" + t + "]";
    }
    if (FILE* f = std::fopen((to + "/tips.json").c_str(), "wb")) std::fprintf(f, "%s}\n", tips.c_str()), std::fclose(f);
    static const char* const fish[] = {"Atlantic mackerel", "Black seabream", "Common carp", "Starry puffer", "Whitespotted conger", "Spotted sea bass", "Northern pike", "Garfish", "Red gurnard", "European flounder", "Grass carp", "Largemouth bass"};
    for (const char* s : fish) { const int k = FishIndex(s); if (k < 0) { std::printf("no %s\n", s); continue; } std::string n = s; for (char& c : n) c = c == ' ' ? '-' : static_cast<char>(std::tolower(c)); for (int size : {32, 64}) Strip("fish_" + n + "_" + std::to_string(size), size + 16, size * 3 / 4 + 8, 8, [&](Pen& p, int i) { Dress d; d.t = i * 0.13f; d.face = 1; DrawFish(p, k, p.w / 2.0f, p.h / 2.0f, size, d); }); }
    Strip("angler_walk", 28, 30, 8, [&](Pen& p, int i) { Face f; f.frame = i; f.mouth = Mouth::kSmile; f.eyes = Eyes::kOpen; Smiley(p, 14, 28, f); });
    Strip("angler_moods", 28, 30, 7, [&](Pen& p, int i) { Face f; f.eyes = i == 1 ? Eyes::kShut : i == 5 ? Eyes::kTight : Eyes::kOpen; f.mouth = i == 2 ? Mouth::kO : i == 3 ? Mouth::kOpen : i == 5 ? Mouth::kFlat : Mouth::kSmile; f.lean = i == 5 ? -1 : 0; f.squash = i == 5; f.pose = i == 6 ? Pose::kSit : f.pose; Smiley(p, 14, 28, f); });
    Strip("float", 9, 9, 1, [&](Pen& p, int) { p.Rect(3, 1, 3, 3, kSignal); p.Rect(3, 4, 3, 2, kCardWhite); p.Dot(4, 0, kCardInk); });
    struct Look { const char* n; int water, minute, sky, surf; }; static constexpr Look looks[] = {{"noon", 0, 660, kClear, 40}, {"dusk", 0, 1110, kClear, 40}, {"night", 0, 1300, kClear, 40}, {"reef", 6, 660, kClear, 34}, {"high-sea", 9, 1100, kClear, 46}, {"storm", 9, 700, kStormy, 46}, {"ice", 8, 640, kSnowy, 44}, {"kelp", 4, 700, kClear, 24}};
    for (const Look& l : looks) Strip(std::string("water_") + l.n, 160, 86, 60, [&](Pen& p, int i) { const Air a = AirAt(l.minute, l.sky, l.water); const fl t = 5 + i / 15.0f; Heaven(p, a, l.surf, t, 4, l.minute, 20); Backdrop(p, a, l.water, 20, l.surf, t); UnderWater(p, a, l.water, 20, l.surf, 3, t); Skin(p, a, l.water, 20, l.surf, t); Weather(p, a, t, 1, l.surf); });
    return 0;
}
