// All that lives in the waters of "Tidings". The rows are written in content/tidings/fish.txt and checked by tools/gen_tidings.py.
#include <cstdio>
#include <cstring>

#include "fish.h"
#include "text.h"

namespace games::tide {
static_assert(kFishCount <= kMostFish);
const int kKins = nKinEn;
// ---- the unknown: twenty-four for every player, no two players alike. Each lives in one water, at one time of the day, and has two words for a name. ----
const char* const kWordEn[2][24] = {{"Lantern", "Paper", "Sunday", "Velvet", "Quiet", "Copper", "Lesser", "Honest", "Winter", "Borrowed", "Upstairs", "Salted", "Second", "Inkwell", "Patient", "Hollow", "Tin", "Moth", "Courteous", "Late", "Ribbon", "Chalk", "Doubtful", "Midnight"},
    {"minnow", "drifter", "sleeper", "bream", "whisperer", "darter", "ray", "eel", "cousin", "clerk", "wanderer", "perch", "monk", "pilot", "widow", "postman", "sprat", "gurnard", "neighbour", "angel", "tailor", "goby", "lodger", "dancer"}};
const char* const kWordZh[2][24] = {{"灯笼", "纸片", "星期天", "天鹅绒", "安静的", "铜色", "小号", "老实的", "过冬的", "借来的", "楼上的", "咸味", "第二位", "墨水瓶", "有耐心的", "空心", "铁皮", "飞蛾", "有礼貌的", "迟到的", "丝带", "粉笔", "可疑的", "半夜的"},
    {"鱼", "漂客", "睡鱼", "鲷", "耳语鱼", "箭鱼", "鳐", "鳗", "表亲", "办事员", "过路鱼", "鲈", "和尚鱼", "领航员", "寡妇鱼", "邮差鱼", "小鲱", "鲂", "邻居", "天使", "裁缝鱼", "虾虎", "房客", "舞者"}};
namespace {
uint32_t seed_ = 0; const uint8_t (*names_)[2] = nullptr;
uint32_t Roll(int i, int k) { uint32_t h = seed_ * 2654435761u + static_cast<uint32_t>(i * 7919 + k * 104729); h = (h ^ (h >> 15)) * 2246822519u; h = (h ^ (h >> 13)) * 3266489917u; return h ^ (h >> 16); }
}  // namespace
void MakeUnknown(uint32_t seed, const uint8_t (*names)[2]) {
    seed_ = seed; names_ = names;
#if TIDE_POCKET      // the small content has none of them
    if (!Complete()) return; if (!kFish.odd) kFish.odd = new (std::nothrow) Species[kUnknown]; if (!kFish.odd) return; Species* const all = kFish.odd - kFirstUnknown;
#else
    if (!kFish) return; auto* all = const_cast<Species*>(kFish);
#endif
    {
    static constexpr uint8_t form[] = {fPerch, fBass, fMackerel, fHerring, fSalmon, fPike, fBream, fDisc, fMoon, fCarp, fCatfish, fEel, fGoby, fWrasse, fGrouper, fScorpion, fPuffer, fHatchet, fGulper, fNeedle, fKnife, fLump, fTrigger, fSurgeon, fIdol, fBlob, fJack, fGurnard, fDragon, fRay, fSeahorse, fSquid, fCuttle, fJelly, fShrimp, fSlug, fStar, fNautilus};
    static constexpr uint8_t dark[] = {kSoot, kSlate, kNavy, kPlum, kPine, kUmber, kDusk, kBark, kTeal, kWine}, mid[] = {kSteel, kFog, kMauve, kOchre, kLagoon, kOlive, kClay, kSkyH, kLilac, kTan}, pale[] = {kPearl, kCream, kIce, kStraw, kBlush, kMint, kPeach, kWhiteH}, odd[] = {kGlow, kLamp, kCoral, kHoney, kRose, kIce, kMint, kBerry};
    static constexpr uint8_t pat[] = {pNone, pSpots, pBars, pStripes, pBand, pLine, pMarble, pScales, pFreckles, pRings, pNet, pWaves};
    for (int i = 0; i < kUnknown; ++i) {
        Species& s = all[kFirstUnknown + i]; s = Species{}; auto d = [&](int k, int n) { return static_cast<int>(Roll(i, k) % static_cast<uint32_t>(n)); };
        s.where = 1ull << (i < 12 ? i : 12 + d(1, 39)); s.from = static_cast<uint16_t>(6 + d(2, 50)); s.to = static_cast<uint16_t>(s.from * (2 + d(3, 3)) + 6); s.hours = static_cast<uint8_t>(1 << d(4, 4) | 1 << d(5, 4)); s.seasons = static_cast<uint8_t>(15 & ~(1 << d(6, 4))); s.skies = static_cast<uint8_t>(d(7, 3) ? static_cast<int>(wAny) : wCloud | wRain | wFog | wSnow); s.layers = static_cast<uint8_t>(1 << d(8, 7) | 1 << d(9, 7) | 1 << d(10, 3)); s.rare = kPrized; s.bait = static_cast<uint8_t>(d(11, kBaits)); s.bite = static_cast<uint8_t>(d(12, 5)); s.fight = static_cast<uint8_t>(d(13, 8)); s.force = static_cast<uint8_t>(4 + d(14, 9)); s.kin = 24;
        Look& k = s.look; k.form = form[d(15, sizeof form)]; k.h = static_cast<uint8_t>(82 + d(16, 44)); k.back = dark[d(17, sizeof dark)]; k.body = mid[d(18, sizeof mid)]; k.belly = pale[d(19, sizeof pale)]; k.fin = d(20, 2) ? odd[d(21, sizeof odd)] : mid[d(21, sizeof mid)]; k.mark = odd[d(22, sizeof odd)]; k.pat = pat[1 + d(23, sizeof pat - 1)]; k.n = static_cast<uint8_t>(4 + d(24, 13)); if (d(25, 2)) k.pat2 = pat[1 + d(26, sizeof pat - 1)], k.n2 = static_cast<uint8_t>(3 + d(27, 7)), k.mark2 = pale[d(28, sizeof pale)]; s.high = 60;
        static constexpr uint32_t more[] = {0, 0, mBarbels, mBigEye, mTeeth, mTips, mLure, mSnout}; k.more = k.form < fRay ? more[d(29, 8)] : 0;
        Dress e; e.t = 0.5f; e.plate = true; int a = 99, b = 0;
#if TIDE_POCKET      // in the picture itself, which shows nothing yet
        Pen p(kViewW, kViewH, reinterpret_cast<uint32_t*>(pocket_room.picture)); p.Clear(); DrawFish(p, kFirstUnknown + i, 80, 43, 60, e); for (int q = 0; q < kViewW * kViewH; ++q) if (p.data[q]) a = std::min(a, q / kViewW), b = std::max(b, q / kViewW);
#else
        Pen p(100, 100); p.Clear(); DrawFish(p, kFirstUnknown + i, 50, 50, 60, e); for (int q = 0; q < 10000; ++q) if (p.data[q]) a = std::min(a, q / 100), b = std::max(b, q / 100);
#endif
        s.high = static_cast<uint8_t>(std::max(6, (b - a + 1) * 100 / 60));      // drawn once, to see how high it is
    }
    }
}
const char* FormName(int f, bool zh) { static constexpr const char *en[kForms1] = {"", "Nearly white", "Golden", "Nearly black", "With an old scar", "With a tag", "The one that got away"}, *z[kForms1] = {"", "几乎全白", "金色", "几乎全黑", "带着旧伤", "带着标签", "跑掉过的那条"}; return f > 0 && f < kForms1 ? (zh ? z[f] : en[f]) : ""; }
const char* FishName(int i, bool zh) {
    if (!IsUnknown(i)) return i < kFishCount ? Text((zh ? xFishZh : xFishEn) + i) : ""; const int k = i - kFirstUnknown; const uint8_t* n = names_ ? names_[k] : nullptr; if (!n || !n[0]) return zh ? "没有名字的" : "Nameless";
    static char b[4][40]; static int at = 0; at = (at + 1) & 3; std::snprintf(b[at], sizeof b[at], zh ? "%s%s" : "%s %s", (zh ? kWordZh[0][(n[0] - 1) % 24] : kWordEn[0][(n[0] - 1) % 24]), (zh ? kWordZh[1][n[1] % 24] : kWordEn[1][n[1] % 24])); return b[at];
}
const char* FishLine(int i, bool zh) {
    if (!IsUnknown(i)) return i < kFishCount ? Text((zh ? xLineZh : xLineEn) + i) : ""; static constexpr const char *en[6] = {"In no book. Henrietta has looked twice and then once more.", "Nobody has ever written it down. You may.", "It looked surprised to be met.", "There may be only one. There may be thousands, laughing.", "Drawn by hand, because no picture of it exists.", "It has always been here. The book has not."}, *z[6] = {"哪本书里都没有。亨丽埃塔查了两遍，又查了一遍。", "从没有人把它写下来，你可以。", "被人遇见，它自己也很意外。", "也许只有这一条，也许有几千条，正在笑。", "没有它的照片，只好照着样子画。", "它一直都在，不在的是书。"}; return (zh ? z[Roll(i, 77) % 6] : en[Roll(i, 77) % 6]);
}
const char* KinName(int k, bool zh) { return Text((zh ? xKinZh : xKinEn) + k); }
int FishIndex(const char* en) { for (int i = 0; i < kFishCount; ++i) if (!std::strcmp(FishName(i, false), en)) return i; return -1; }
}  // namespace games::tide
