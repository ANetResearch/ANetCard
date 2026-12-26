#include "sprites.h"

namespace games::run_ {
namespace {

constexpr const char* kParcel[] = {
    "kkkkkkkkkkkkkk",
    "kccccbbccccWWk",
    "kccccbbccccWWk",
    "kccccbbcccccck",
    "kbbbbbbbbbbbbk",
    "kccccbbcccccck",
    "kccccbbcccccck",
    "kccccbbcccccck",
    "kddddbbddddddk",
    "kkkkkkkkkkkkkk"};
constexpr const char* kPresent[] = {
    "kkkkkkkkkk",
    "kllluullWk",
    "kllluulllk",
    "kuuuuuuuuk",
    "kllluulllk",
    "kggguugggk",
    "kkkkkkkkkk"};
constexpr const char* kTower[] = {
    "..kkkkkkkkkk..",
    "..kllluullWk..",
    "..kllluulllk..",
    "..kuuuuuuuuk..",
    "..kllluulllk..",
    "..kllluulllk..",
    "..kllluulllk..",
    "..kggguugggk..",
    "kkkkkkkkkkkkkk",
    "kccccbbccccWWk",
    "kccccbbccccWWk",
    "kccccbbcccccck",
    "kccccbbcccccck",
    "kbbbbbbbbbbbbk",
    "kccccbbcccccck",
    "kccccbbcccccck",
    "kddddbbddddddk",
    "kkkkkkkkkkkkkk"};
constexpr const char* kCat[] = {
    "kk....kk.....",
    "kgk..kgk.....",
    "kggkkggk.....",
    "kggggggk...k.",
    "kgkggkgk..kgk",
    "kggbbggk..kgk",
    ".kggggkkk.kgk",
    "..kWWggggkkgk",
    "..kWWgggggkgk",
    "..kWWgggggggk",
    "..kgkgkggggk.",
    "..kkkkkkkkk.."};
constexpr const char* kCat2[] = {
    "kk....kk.....",
    "kgk..kgk.....",
    "kggkkggk.....",
    "kggggggk.....",
    "kgkggkgk...kk",
    "kggbbggk..kgk",
    ".kggggkkkkgk.",
    "..kWWggggkgk.",
    "..kWWggggkgk.",
    "..kWWgggggggk",
    "..kgkgkggggk.",
    "..kkkkkkkkk.."};
constexpr const char* kKitten[] = {
    "k...k....",
    "kk.kk....",
    "kcccck...",
    "kkckck.k.",
    "kcccckkck",
    ".kccccdck",
    ".kccdccck",
    ".kkkkkkk."};
constexpr const char* kAsleep[] = {
    ".k..k.......",
    "kgkkgkkkkk..",
    "kggggkggggk.",
    "kkggkkgggggk",
    "kgbgggkggggk",
    ".kkkgggkkggk",
    "kgggggggggk.",
    ".kkkkkkkkk.."};
constexpr const char* kHat[] = {
    "..kkkkkkk..",
    "..knnnnnk..",
    "..kbbbbbk..",
    "kkkkkkkkkkk"};
constexpr const char* kCap[] = {
    "...WWWWW...",
    ".WWWWWWWWW.",
    "WWWWlWWWWWl",
    ".lWWllWWll."};
constexpr const char* kBird[] = {
    "..kkk...",
    ".kccck..",
    "dkkcckkk",
    ".kWWcddk",
    "..kWWkk.",
    "...k.k.."};
constexpr const char* kBoat[] = {
    ".....k.....",
    "....kWk....",
    "...kWWlk...",
    "kkkkkkkkkkk",
    ".kWWWWllgk.",
    "..kWWllgk.."};
constexpr const char* kHedgehog[] = {
    "....k.k.k....",
    "..kkekekekk..",
    ".kekekekekek.",
    ".ccekekekekek",
    "cckcekekekeke",
    "kccccekekekek",
    ".kcccccccccck",
    "..kk.k..kk.k."};
constexpr const char* kHedgehog2[] = {
    "....k.k.k....",
    "..kkekekekk..",
    ".kekekekekek.",
    ".ccekekekekek",
    "cckcekekekeke",
    "kccccekekekek",
    ".kcccccccccck",
    "..k.kk.k..kk."};
constexpr const char* kSmall[] = {
    "..kkkk.",
    ".cekeke",
    "kccekek",
    ".kccck.",
    "..k.k.."};
constexpr const char* kBush[] = {
    "......kkkkk.......",
    "....kkppppkkk.....",
    "...kppWpppppbkk...",
    "..kpppppbpppppbk..",
    "..kbppppppppWppk..",
    ".kppppbpppppppppk.",
    ".kpWpppppbpppppbk.",
    "kppppppppppppbpppk",
    "kbpppbpppWpppppbbk",
    "kbbppppppppppbbbbk",
    "kbbbbpbbpppbbbbbnk",
    ".knbbbbbbbbbbbnnk.",
    ".kknnnbbbbnnnnnkk.",
    "...kkkkkkkkkkkk..."};
constexpr const char* kLog[] = {
    "..kkkkkkkkkkkkkkkkkkkkkkkkkk..",
    ".kcckddddddddddddeeddddddddkk.",
    "kcddckdeeeeddddddddddddeeeddk.",
    "kdccdkddddddddeeedddddddddddek",
    "kcdcdkdddeedddddddddeeeedddddk",
    "kdccdkddddddddddeeddddddddeedk",
    "kcddckeeeddddeeedddddeeeddddek",
    ".kcckeeeeeeeeeeeeeeeeeeeeeeek.",
    "..kkkkkkkkkkkkkkkkkkkkkkkkkk.."};
constexpr const char* kCrate[] = {
    "kkkkkkkkkkkkkkkk",
    "kcccccccccccccck",
    "kkkkkkkkkkkkkkkk",
    "kdkddddddddddkdk",
    "kdkkddddddddkkdk",
    "kdkdkddddddkdkdk",
    "kdkddkddddkddkdk",
    "kdkdddkddkdddkdk",
    "kdkddddkkddddkdk",
    "kdkdddkddkdddkdk",
    "kkkkkkkkkkkkkkkk",
    "keeeeeeeeeeeeeek",
    "kkkkkkkkkkkkkkkk"};
constexpr const char* kBollard[] = {
    ".kkkkkkk.",
    "kgssssnnk",
    "kgssssnnk",
    ".kkkkkkk.",
    "..kgsnk..",
    "..kgsnk..",
    "..kgsnk..",
    "..kgsnk..",
    ".kgssnnk.",
    ".kgssnnk.",
    ".kkkkkkk."};
constexpr const char* kChimney[] = {
    "kkkkkkkkkkkk",
    "kcccccccccek",
    "kkkkkkkkkkkk",
    ".kdddkddddk.",
    ".kdddkddddk.",
    ".kkkkkkkkkk.",
    ".kdkddddkdk.",
    ".kdkddddkdk.",
    ".kkkkkkkkkk.",
    ".kdddkddddk.",
    ".kdddkddddk.",
    ".kkkkkkkkkk.",
    ".kdkddddkdk.",
    ".kdkddddkdk.",
    ".kkkkkkkkkk.",
    ".keeekeeeek."};
constexpr const char* kSledge[] = {
    ".kk.................",
    "kckkkkkkkkkkkkkkkkkk",
    "kckppbpppppbpppppbpk",
    "kckbbbbbbbbbbbbbbbbk",
    "kckkkkkkkkkkkkkkkkkk",
    "kkck.kdk.....kdk....",
    ".kckkkdkkkkkkkdkkkk.",
    "..kcccccccccccccccck",
    "...kkkkkkkkkkkkkkkkk"};
constexpr const char* kFir[] = {
    ".......k.......",
    "......kWk......",
    "......kWk......",
    ".....kWWnk.....",
    "....kWnnnnk....",
    ".....knnnk.....",
    "....kWWnnnk....",
    "...kWWnnnnnk...",
    "..kknnnnnnnkk..",
    "....kWWnnnk....",
    "..kWWWnnnnnnk..",
    ".kWnnnnnnnnnnk.",
    "kkkkkkknkkkkkkk",
    "......kek......",
    "......kek......",
    ".....WWWWW....."};
constexpr const char* kSnowman[] = {
    "....kkkkkkk....",
    "....knnnnnk....",
    "....kbbbbbk....",
    "..kkkkkkkkkkk..",
    "...kWWWWWWgk...",
    "..kWkWWkWWWgk..",
    "..dccWWWWWWgk..",
    "..kWWkkWWWWgk..",
    "...kbbbbbbbk...",
    "...kkbbkkkk....",
    "..kWkbbWWWWgk..",
    ".kWWkbkkWWWWgk.",
    ".kWWWkWWWWWWgk.",
    "kWWWWWWkWWWWWgk",
    "kWWWWWWWWWWWWgk",
    "kWWWWWWkWWWWWgk",
    "kWWWWWWWWWWWggk",
    ".kWWWWWWWWWggk.",
    "..kggWWWWgggk..",
    "...kkkkkkkkk..."};
constexpr const char* kPlane[] = {
    "...............kk",
    "............kkkWk",
    ".........kkkWWWk.",
    "......kkkWWWWWk..",
    "...kkkWWWWWWlk...",
    "kkkWWWWWgggglk...",
    "..kkkkkgggggk....",
    "......kkgggk.....",
    "........kkk......"};
constexpr const char* kGull[] = {
    "......kk.........",
    "......kWk........",
    ".....kWWWk.......",
    "..kk.kWWWWkkk....",
    ".kWWkkWWWWWWWkkk.",
    "dckWWWWWWWWWggggk",
    ".kkWWWWWWWgggkkk.",
    "...kkkkkkkkkk...."};
constexpr const char* kWing[] = {
    "kkk.................kkkkkkkkkk........",
    "kWWkkk..........kkkkWWWWWWWWWWkkkk....",
    ".kWWWWkkkkkkkkkkWWWWWWWWWWWWWWWWWWkkk.",
    "..kkWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWk",
    "....kkkgggggggggggggggggggggggggkkkkk.",
    ".......kkkkgggggggggggggkkkkkkkk......",
    "...........kkkkkkkkkkkkk.............."};
constexpr const char* kGull2[] = {
    "..kk.............",
    ".kWWkkkkkkkkkkkk.",
    "dckWWWWWWWWWggggk",
    ".kkWWWWWWWgggkkk.",
    "...kkWWWWWkkk....",
    ".....kWWWWk......",
    "......kWWk.......",
    ".......kk........"};

}  // namespace

const Art kArt[sNone] = {kParcel, kPresent, kTower, kCat, kCat2, kKitten, kAsleep, kHat, kCap, kBird, kBoat, kHedgehog, kHedgehog2, kSmall, kBush, kLog, kCrate, kBollard, kChimney, kSledge, kFir, kSnowman, kPlane, kGull, kWing, kGull2, {kSnowman + 4, 16}};

}  // namespace games::run_
