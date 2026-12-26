// What stands in the board, in the order of a day: the first light on the left, night on the right. A build leaves out what is not listed in
// GAMES_WITH_* (CMakeLists.txt).
#include "games/arcade.h"
#include "games/sound.h"

namespace games {
namespace {
// the signs on the backs, six pixels wide
constexpr const char* kSmallSign[] = {"..s...", ".s..s.", "..s..s", ".s..s.", "......", "wwwww.", "bbbbbw", "bwbb.w", "bwbbbw", "bbbbb.", ".bbb.."};
constexpr const char* kRunSign[] = {"rrr...", "rrr...", "rrw...", "rrrw..", "rrrrr.", "rrrrrr", "wwwwww"};
constexpr const char* kQuietSign[] = {"..yyy.", ".yyy..", "yyy...", "yyy...", "yyyy.y", ".yyyy.", "..yy.."};
constexpr const char* kPalaceSign[] = {"..f...", "..ff..", ".ffrf.", ".frrf.", "..rr..", "......", ".wwwg.", ".wwwg.", ".wwwg.", ".wwwg.", "gwwwgg"};
constexpr const char* kStackSign[] = {"..yy..", ".yyyy.", "cccccc", "dddddd", "rrrrrr", "cccccc", "dddddd", "wwwwww", ".gggg."};
constexpr const char* kBoatSign[] = {"..w...", "..ww..", ".www..", ".wwww.", "g....g", "wggggw", ".wwww.", "......", "b.bb.b"};
constexpr const char* kLanternSign[] = {".rrrr.", "rroorr", "roffor", "roffor", "rroorr", ".rrrr.", "..ww..", "......", "..y...", "...y.."};
constexpr const char* kFishSign[] = {".....s", ".....s", ".....s", ".....s", "......", ".bbb.b", "bwbbbb", "bbbbbb", ".bbb.b"};
constexpr const char* kLightsSign[] = {"yy.nn.", "yy.nn.", "......", "nn.yy.", "nn.yy.", "......", "nn.nn.", "nn.nn."};
constexpr const char* kRadioSign[] = {"....s.", "...s..", "dddddd", "dyyyyd", "dyrryd", "dddddd", "dkdkdd", "dddkdd", "dddddd"};
constexpr const char* kRemoteSign[] = {"......", "ssssss", "sbbbbs", "sbbbbs", "ssssss", "..ss..", "......", "rr..rr", "rr..rr"};
constexpr const char* kTidingsSign[] = {"..yy..", "..ww..", "..rr..", "..ww..", ".rrrr.", ".wwww.", "......", "bb..bb", "..bb.."};

#define ENTRY(name) {k##name##Meta, Begin##name, Cover##name}
#if GAMES_WITH_WEB
const Cartridge kSmall{ENTRY(Small), {0xe6ddcc, 0xf9f4ea, 0xbbae9c}, kSmallSign, {{'w', 0xfbf9f6}, {'b', 0xa34963}, {'s', 0x8b8885}}, "step jump land take splash count place home"};
const Cartridge kRun{ENTRY(Run), {0xe0d7c8, 0xf4eee2, 0x6c6b72}, kRunSign, {{'r', 0xe93024}, {'w', 0xfbf9f6}}, "step jump land take near hit splash pulse wind cat hundred friend bell over best"};
const Cartridge kQuiet{ENTRY(Quiet), {0xb7b0b5, 0xd9d3d7, 0x8b8389}, kQuietSign, {{'y', 0xf6dfa8}}, "ping pulse ring window words full wind cat alarm take near hit land page over best"};
const Cartridge kPalace{ENTRY(Palace), {0x807c7b, 0xa7a3a1, 0x545150}, kPalaceSign, {{'f', 0xf6c98a}, {'r', 0xe93024}, {'w', 0xfbf9f6}, {'g', 0xc9c3c7}}, "note tick flame puff clang thunder think lamp-on lamp-off door take step jump land splash hit count cat wind over best"};
#endif
const Cartridge kStack{ENTRY(Stack), {0xe5d294, 0xf6e9bb, 0xb3a064}, kStackSign, {{'y', 0xffd27a}, {'c', 0xf0cf9e}, {'d', 0xa66f4e}, {'r', 0xd9404a}, {'w', 0xfbf9f6}, {'g', 0xb0a9ae}}, "take land hit friend hundred over best"};
#if GAMES_WITH_EXTRA
const Cartridge kBoat{ENTRY(Boat), {0xa9b8a6, 0xc8d4c3, 0x7d8d7b}, kBoatSign, {{'w', 0xfbf9f6}, {'g', 0xc9c3c7}, {'b', 0x5f8fa8}}, "take splash hit wind hundred cat friend over best"};
const Cartridge kLantern{ENTRY(Lantern), {0x5c6689, 0x7f8aae, 0x414a69}, kLanternSign, {{'r', 0xd9404a}, {'o', 0xf08a4b}, {'f', 0xffe2a0}, {'w', 0x8b8885}, {'y', 0xffe2b0}}, "note take wind thunder puff bell hundred over best"};
const Cartridge kFish{ENTRY(Fish), {0x5f8288, 0x82a5aa, 0x446167}, kFishSign, {{'s', 0xc9c3c7}, {'b', 0x9cc3c9}, {'w', 0xfbf9f6}}, "splash tick ping take friend hit bell wheel hundred over best"};
const Cartridge kTidings{ENTRY(Tidings), {0x3f5a68, 0x5f7f8c, 0x2b404c}, kTidingsSign, {{'y', 0xffe2a0}, {'w', 0xf1e8d8}, {'r', 0x8d3751}, {'b', 0x9cc3c9}}, "whoosh splash bob gulp strike wheel drag run slap page tick pluck pluck-low count new stamp paper"};
const Cartridge kLights{ENTRY(Lights), {0x4f4b57, 0x74707e, 0x35323b}, kLightsSign, {{'y', 0xffe2a0}, {'n', 0x2a2733}}, "lamp-on lamp-off friend tick bell count over best"};
const Cartridge kRemote{ENTRY(Remote), {0x6b6472, 0x8f8898, 0x4a4552}, kRemoteSign, {{'s', 0xc9c3c7}, {'b', 0x35566a}, {'r', 0xe93024}}, "whoosh splash bob gulp strike drag tick pluck pluck-low count new"};
const Cartridge kRadio{ENTRY(Radio), {0xa98268, 0xc9a48a, 0x7c5c47}, kRadioSign, {{'s', 0xc9c3c7}, {'d', 0xd9a77c}, {'y', 0xffe2a0}, {'r', 0xe93024}, {'k', 0x3a2a24}}, "wheel note take friend tick over best"};
#endif
}  // namespace

const Cartridge* const kShelf[] = {
#if GAMES_WITH_WEB
    &kSmall,
#endif
    &kStack,
#if GAMES_WITH_WEB
    &kRun,
#endif
#if GAMES_WITH_EXTRA
    &kBoat, &kLantern,
#endif
#if GAMES_WITH_WEB
    &kQuiet,
#endif
#if GAMES_WITH_EXTRA
    &kRadio, &kTidings, &kFish, &kLights, &kRemote,
#endif
#if GAMES_WITH_WEB
    &kPalace,
#endif
};
const int kShelfCount = sizeof kShelf / sizeof *kShelf;
}  // namespace games
