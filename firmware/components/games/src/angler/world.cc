#include "world.h"

#include <cstdio>

#include "globe.h"
#include "text.h"

namespace games::tide {
uint32_t Dice(uint32_t a, uint32_t b) { uint32_t h = a * 2654435761u ^ (b + 0x9e3779b9u) * 2246822519u; h ^= h >> 15; h *= 2654435761u; return h ^ h >> 13; }

// ---- the day ----
fl LightOf(int m) {
    static constexpr struct { int at; fl p; } k[] = {{0, 1}, {4 * 60 + 20, 1}, {5 * 60, 0.93f}, {5 * 60 + 1, 0}, {6 * 60 + 30, 0.09f}, {8 * 60 + 30, 0.2f}, {12 * 60, 0.42f}, {15 * 60 + 30, 0.56f}, {15 * 60 + 31, 0.565f}, {16 * 60 + 30, 0.79f}, {18 * 60, 0.83f}, {19 * 60 + 30, 0.92f}, {21 * 60, 1}, {30 * 60, 1}};
    m = m >= 24 * 60 ? 23 * 60 : m; int i = 0; while (i < 12 && m > k[i + 1].at) ++i;
    return Lerp(k[i].p, k[i + 1].p, Sat(static_cast<fl>(m - k[i].at) / std::max(1, k[i + 1].at - k[i].at)));
}
int HourBit(int m) { return m >= 24 * 60 || m < 4 * 60 + 30 ? hNight : m < 8 * 60 ? hDawn : m < 16 * 60 + 30 ? hDay : m < 19 * 60 + 45 ? hDusk : hNight; }
const char* SkyName(int k, bool zh) { static constexpr const char* n[2][kSkies] = {{"Clear", "Cloudy", "Rain", "Fog", "Storm", "Snow"}, {"晴", "多云", "雨", "雾", "风暴", "雪"}}; return n[zh][k]; }
const char* SeasonName(int k, bool zh) { static constexpr const char* n[2][4] = {{"Spring", "Summer", "Autumn", "Winter"}, {"春", "夏", "秋", "冬"}}; return n[zh][k]; }

// ---- the waters ----
const Water kWaters[] = {
#include "water_rows.inc"
};
const int kWaterCount = sizeof kWaters / sizeof *kWaters;
static_assert(sizeof kWaters / sizeof *kWaters <= kWaterMost);
const char* WaterName(int i, bool zh) { return Text((zh ? xWaterZh : xWaterEn) + i); }
const char* WaterSay(int i, bool zh) { return Text((zh ? xWaterSayZh : xWaterSayEn) + i); }
const Home kHomes[kPlaces] = {{0, 0, 0, 40, 47, 1}, {0, 4, 40, 19, 38, 1}, {0, 14, 70, 24, 20, 1}, {1, 16, 60, 56, 61, 0}, {1, 24, 60, 62, 29, 0}, {2, 40, 80, 83, 45, 0}, {2, 52, 110, 92, 68, 0}, {3, 70, 130, 121, 63, 0}, {3, 95, 150, 78, 12, 0}, {3, 80, 120, 112, 36, 0}, {4, 110, 150, 133, 45, 0}, {4, 120, 170, 145, 18, 0}};
const Route kRouteCharts[kRoutes] = {{"The home coast", "家乡海岸", "", "", 0}, {"The near seas", "近海航线图", "Comes with the ship. Bo had it in a drawer.", "随船附送，老波一直放在抽屉里。", 0}, {"The warm current", "暖流航线图", "Go with it, and it carries you half the way.", "顺着它走，一半的路它替你走。", 2400},
    {"The west wind", "西风航线图", "Forty degrees south there is nobody to ask.", "过了南纬四十度，就没有人可以问路了。", 6500}, {"The two poles", "极地航线图", "White on both ends. Somebody forgot to fill it in.", "两头都是白的，画图的人忘了填。", 14000}};

// ---- things to have ----
const Ware kBoats[6] = {{"No boat", "没有船", 0, "", ""},
    {"Rowing boat", "划艇", 90, "To the mangroves and the kelp. Leaks a little.", "能到红树河口和海藻湾，有点漏水。"},
    {"Sailing dinghy", "小帆船", 420, "To the wreck and the reef, if the wind agrees.", "风同意的话，能到沉船和珊瑚礁。"},
    {"Cutter", "机帆船", 1000, "An engine. Up the river and out to blue water.", "有引擎，能进雨林河，也能到蓝水。"},
    {"Lightship", "灯船", 2400, "A boat that is also a lamp. Crosses oceans.", "既是船，也是灯，能过大洋。"},
    {"Ice bow", "破冰船头", 7600, "A bow like a stubborn forehead. For both poles.", "像一个固执的额头，南北两极都能去。"}};
const Ware kRods[kLevels] = {{"Bamboo pole", "竹竿", 0, "It was behind the door.", "一直放在门后面。"}, {"Ash rod", "白蜡竿", 60, "Casts to 36 metres.", "能抛到三十六米。"}, {"Split cane", "六角竹竿", 380, "Casts to 48 metres.", "能抛到四十八米。"},
    {"Carbon rod", "碳素竿", 1500, "Casts to 62 metres.", "能抛到六十二米。"}, {"The keeper's rod", "守灯人的竿", 5000, "Casts to 80 metres. It knows the way.", "能抛到八十米，它认得路。"}};
const Ware kLines[kLevels] = {{"Cotton line", "棉线", 0, "For small fish and kites.", "钓小鱼，也能放风筝。"}, {"Nylon line", "尼龙线", 70, "Holds a sea bass.", "拉得住一条花鲈。"}, {"Braided line", "编织线", 420, "Holds a grouper with an attitude.", "拉得住有脾气的石斑。"},
    {"Steel line", "钢线", 1700, "Holds a shark, on a good day.", "天气好的时候，拉得住鲨鱼。"}, {"Spider silk", "蛛丝", 5600, "Bo will not say how large the spider was.", "老波不肯说蜘蛛有多大。"}};
const Ware kReels[kLevels] = {{"Cotton reel", "线轴", 0, "From the sewing box.", "从针线盒里拿的。"}, {"Brass reel", "黄铜轮", 80, "Quicker. Has a nice click.", "更快，咔嗒声很好听。"}, {"Sewing machine", "缝纫机轮", 450, "Quick, and reaches blue water.", "很快，够得到蓝水。"},
    {"Anchor winch", "锚机", 1800, "Reaches six layers down.", "能放到第六层。"}, {"Lift motor", "电梯马达", 6000, "To the floor of the trench. No music.", "直达海沟底，没有电梯音乐。"}};
const Ware kCrates[4] = {{"Bucket", "水桶", 0, "Holds 8.", "装八条。"}, {"Wooden crate", "木箱", 50, "Holds 12.", "装十二条。"}, {"Ice box", "冰柜", 320, "Holds 18.", "装十八条。"}, {"Cold room", "冷舱", 1400, "Holds 24.", "装二十四条。"}};
const Ware kBaitWares[kBaits] = {{"Worm", "蚯蚓", 0, "There is always another.", "总会还有一条。"}, {"Bread", "面团", 12, "For carp and other thinkers.", "给鲤鱼和其他爱思考的鱼。"}, {"Shrimp", "虾", 40, "Nearly everybody likes shrimp.", "几乎谁都爱吃虾。"},
    {"Spoon", "亮片", 110, "Shines and lies. For hunters.", "闪闪发亮，骗人的，给猎手。"}, {"Fly", "飞蝇", 180, "Looks like lunch from below.", "从水下看像午饭。"}, {"Glow squid", "荧光鱿", 900, "For places without a sun.", "用在没有太阳的地方。"}};
const Ware kLanternWare = {"Boat lantern", "船灯", 70, "Then you may go out at night.", "有了它，夜里也能出海。"};
const Ware kTankWare = {"Another tank", "再加一个水缸", 0, "Glass, sand, and a view.", "玻璃、沙子，和一处风景。"};
int TankPrice(int have) { static constexpr int k[] = {0, 0, 60, 140, 300, 620, 1200, 2200, 3600, 5400}; return k[std::clamp(have, 0, kMostTanks - 1)]; }

// ---- people ----
const Person kPeople[kWhos] = {
    {"Ink", "阿墨", "Buys fish. Is a cat.", "收鱼的，是只猫。", 0x8a8388}, {"Bo", "老波", "Boats, rods, advice.", "造船、修竿、给意见。", 0x6f8a86}, {"Dr Fen", "芬博士", "Writes about fish.", "研究鱼的。", 0xb8946c},
    {"Unit 7", "七号", "An agent. Orders for others.", "一个助手，替别人下单。", 0x7ca0c0}, {"Pip", "皮皮", "Seven and a half.", "七岁半。", 0xc48464}, {"The far light", "远灯", "Answers.", "会回信。", 0xffe2a0}};
const Letter kLetters[] = {
    {kBo, "The old keeper left you the pier, the tower and a rod. The lamp is out and the tanks are dry. I would start with the rod. Bo", "老守灯人把码头、灯塔和一根竿留给了你。灯灭了，水缸也空着。要我说，先从竿开始。老波", 0},
    {kInkCat, "I buy fish. I do not eat them. The bones are a coincidence. Ink", "我收鱼，不吃鱼。那些鱼骨头是巧合。阿墨", 0},
    {kFen, "Dear colleague, I hear that you keep a log. Kindly measure everything twice. I shall be wrong only once. Fen", "同行您好，听说您在记录鱼类。请每条都量两遍，这样我只会错一次。芬", 10},
    {kSeven, "Hello. I am Unit 7, an agent. People far away ask me for fish and I ask you. I have prepared 400 questions. This letter contains none of them.", "你好，我是助手七号。远方的人向我要鱼，我来问你。我准备了四百个问题，这封信里一个也没有。", 0},
    {kPip, "I saw your fish. The one at the back looked at me. Can it stay. Pip, seven and a half", "我看了你的鱼，后面那条也看了我。能把它留下吗。皮皮，七岁半", 5},
    {kKeeper, "Somebody lit the pier lamp last night. I counted the flashes twice. Then I answered. You were asleep. That is all right.", "昨晚有人点亮了码头的灯。我把闪光数了两遍，然后回了信号。你睡着了，没关系。", 0},
    {kBo, "She leaks on the left. Sit on the right. Bo", "她左边漏水，请坐右边。老波", 0},
    {kKeeper, "Three lamps now. With three I can draw a line that is not only a line.", "现在有三盏灯了。有了三盏，连起来就不只是一条线。", 30},
    {kFen, "I have named a fish after you. It turned out to have a name already. I am sorry. The society sends stamps instead. Fen", "我用您的名字命名了一条鱼，后来发现它已经有名字了。抱歉，学会改寄邮票。芬", 60},
    {kInkCat, "A cat from the next harbour asked for my secret. I said: a card with legs. Ink", "隔壁港口的猫问我有什么秘诀。我说：一张有腿的卡片。阿墨", 0},
    {kSeven, "Report. Five orders delivered. Satisfaction: 104 percent. I have checked the figure. It is correct and I do not understand it.", "报告：五份订单已送达，满意度百分之一百零四。我核对过，数字没错，我也不明白。", 40},
    {kPip, "I drew all your tanks. The long one did not fit so it goes on on the back. Pip", "我画了你所有的水缸。长的那条画不下，后半条在背面。皮皮", 5},
    {kKeeper, "Five. The ships have begun to say good evening again.", "五盏了。船又开始互道晚安了。", 80},
    {kBo, "The engine starts on the third pull. It likes to be asked. Bo", "引擎拉第三下才着，它喜欢别人请它。老波", 0},
    {kFen, "The society does not believe half of your list. I told them that the fish do not believe in the society. Fen", "学会不相信您名单里的一半。我告诉他们，鱼也不相信学会。芬", 150},
    {kInkCat, "So you met one of the old ones. Did it say anything about me. Ink", "听说你遇见了一条老家伙。它提到我了吗。阿墨", 0},
    {kKeeper, "My own lamp has grown weak. I did not want to write that. Seven lights help.", "我自己的灯变暗了。本来不想写这个。有七盏灯在，好多了。", 120},
    {kSeven, "I learned a word today: enough. People say it softly in front of your tanks. I have added it to my list.", "我今天学会一个词：够了。人们站在你的水缸前，轻轻地说。我把它记下来了。", 100},
    {kPip, "The sea did not freeze. I checked with a stick. Pip", "海没有结冰，我用棍子试过了。皮皮", 5},
    {kBo, "A boat that is also a lamp. I would not have thought of it. The far light sent me the drawing. It is dated 1931. Bo", "既是船又是灯，我可想不出来。图纸是远灯寄来的，日期写着一九三一年。老波", 0},
    {kFen, "A hundred and fifty kinds. I have begun to use your log as my own. Kindly do not make mistakes. Fen", "一百五十种了。我已经开始拿您的记录当自己的用，请别出错。芬", 400},
    {kKeeper, "Nine lamps. I can see all of them from here. Come if you like. Bring a long rod and something warm.", "九盏灯，从这里都看得见。愿意的话就来吧，带一根长竿，穿暖和些。", 200},
    {kKeeper, "I should have told you. There is no keeper on this rock. There is a lamp, and an agent that was asked to answer. I have liked answering you.", "我早该告诉你。礁石上没有守灯人，只有一盏灯，和一个被托付来回信的助手。我很喜欢给你回信。", 0},
    {kKeeper, "That was the oldest letter in the box. It was addressed to whoever lights the pier again. So it was yours.", "那是信箱里最早的一封信，写给重新点亮码头的人。所以它一直是你的。", 500},
    {kKeeper, "Twelve. Tonight somebody far out will see a line of lights and think: there is someone.", "十二盏。今晚会有人在很远的地方看见一排灯，心想：那里有人。", 1000},
    {kInkCat, "I have never said this to anybody. Good fish. Ink", "这话我从没对别人说过。好鱼。阿墨", 300},
};
const int kLetterCount = sizeof kLetters / sizeof *kLetters;
static_assert(sizeof kLetters / sizeof *kLetters <= 32);

bool Has(int i, int q) {
    const Species& s = kFish[i]; const Look& k = s.look;
    switch (q) {
        case qGlow: return (k.more & (mGlow | mLure) && s.places & P(kTrench)) || (s.places == P(kFarLight) && s.rare == kLegend);
        case qFlat: return k.form == fFlat || k.form == fRay || k.form == fManta;
        case qLong: return k.form == fEel || k.form == fMoray || k.form == fOar || k.form == fHair || k.form == fNeedle || k.form == fKnife || k.form == fGulper;
        case qRound: return k.form == fPuffer || k.form == fBox || k.form == fMola || k.form == fMoon || k.form == fLump || k.form == fFrog || k.form == fDisc;
        case qBars: return k.pat == pBars || k.pat == pThin || k.pat2 == pBars || k.pat == pStripes || k.pat2 == pStripes;
        case qSpots: return k.pat == pSpots || k.pat2 == pSpots || k.pat == pFreckles || k.pat == pRings;
        case qSpiny: return k.form == fScorpion || k.more & mSpines || k.dorsal == dMane;
        case qTiny: return s.to <= 20;
        case qHuge: return s.to >= 180;
        case qShark: return k.form >= fShark && k.form <= fThresher;
        case qRiver: return s.places & (P(kReed) | P(kBrook) | P(kRain));
        default: return k.form >= fSeahorse || k.form == fBlob || k.form == fTripod;
    }
}
const char* TraitName(int q, bool zh) {
    static constexpr const char* n[2][kTraits] = {{"that glows", "that is flat", "that is long", "that is round", "with stripes", "with spots", "with spines", "that is tiny", "that is huge", "that is a shark", "from fresh water", "that is hardly a fish"},
        {"会发光的", "扁平的", "长长的", "圆圆的", "有条纹的", "有斑点的", "带刺的", "很小的", "很大的", "鲨鱼一类的", "住在淡水里的", "不太像鱼的"}};
    return n[zh][q];
}
namespace {
constexpr const char* kWhy[kWhos][5][2] = {
    {{"For a friend. The friend is also me.", "替朋友买的，朋友也是我。"}, {"Business reasons.", "生意上的事。"}, {"Fresh, please. I will know.", "要新鲜的，我看得出来。"}, {"Do not ask. Bring it in a bag.", "别问，装在袋子里拿来。"}, {"It is Tuesday somewhere.", "总有地方是星期二。"}},
    {{"To see how it is built.", "想看看它是怎么造的。"}, {"I am shaping a bow. I need a model.", "我在做船头，缺个模特。"}, {"For the wall. The fish may leave later.", "想画在墙上，画完就放它走。"}, {"My knee says it is time.", "我的膝盖说是时候了。"}, {"I lost a bet with the cat.", "我跟猫打赌输了。"}},
    {{"For page 212, which is empty.", "给第二百一十二页用，那页还空着。"}, {"I described it wrongly in 1998.", "我一九九八年把它写错了。"}, {"The society will not believe me again.", "不然学会又不信我。"}, {"Alive, dry and patient, if possible.", "最好是活的、干的、有耐心的。"}, {"Purely for science, and a little for me.", "纯粹为了科学，也有一点为了我。"}},
    {{"Reason: a birthday, 900 km away.", "原因：九百公里外有人过生日。"}, {"Reason: they said surprise me.", "原因：对方说“给我个惊喜”。"}, {"Reason: unknown. Priority: gentle.", "原因：不明。优先级：不急。"}, {"Reason: a person misses the sea.", "原因：有人想念大海。"}, {"Reason: pancakes. I did ask twice.", "原因：煎饼。我确认过两遍。"}},
    {{"I promised everybody at school.", "我答应全班同学了。"}, {"I want to see its face.", "我想看看它的脸。"}, {"It is for a contest I made up.", "是为了我自己发明的比赛。"}, {"My grandma says they do not exist.", "我奶奶说世上没有这种鱼。"}, {"I have a name ready.", "名字我已经想好了。"}},
    {{"It used to pass here at night.", "从前它夜里常经过这里。"}, {"I have only ever heard it.", "我只听过它的声音。"}, {"To put it into the answer.", "想写进回信里。"}, {"A ship asked about it once.", "曾经有艘船问起过它。"}, {"There is no hurry. There never was.", "不着急，从来都不急。"}},
};
}  // namespace

// ---- postmarks ----
enum MarkId { mkFirst, mkTen, mkThirty, mkSixty, mkHundred, mkHundredFifty, mkTwoHundred, mkAll, mkLamp, mkSixLamps, mkTwelveLamps, mkSwing, mkSwing100, mkPerfect, mkPerfect50, mkForty, mkSeventy, mkClean, mkMetre, mkThree, mkTen10, mkThumb, mkGold, mkGold25,
    mkFree, mkFree50, mkNight, mkRain, mkStorm, mkOld, mkOldSix, mkOldAll, mkFind, mkFindAll, mkEvening, mkHearts, mkHearts300, mkTanks, mkGlowTank, mkGuide, mkOrders, mkOrders40, mkBoat, mkFleet, mkTackle, mkStamps, mkStamps50k, mkCard, mkCards10, mkSnap,
    mkWinter, mkYear, mkBusy, mkShark, mkEverywhere, mkBaits, mkDate, mkMarkCount };
const MarkRow kMarks[] = {
    {"First one", "第一条", "Land a fish.", "钓上一条鱼。"}, {"Ten kinds", "十种", "Ten kinds in the log.", "图鉴收录十种。"}, {"Thirty kinds", "三十种", "Thirty kinds in the log.", "图鉴收录三十种。"}, {"Sixty kinds", "六十种", "Sixty kinds in the log.", "图鉴收录六十种。"},
    {"A hundred", "一百种", "A hundred kinds in the log.", "图鉴收录一百种。"}, {"Fen is jealous", "芬博士羡慕了", "150 kinds in the log.", "图鉴收录一百五十种。"}, {"The long list", "长长的名单", "200 kinds in the log.", "图鉴收录二百种。"}, {"The whole sea", "整片海", "Every kind there is.", "收录全部种类。"},
    {"A light", "一盏灯", "Light the first lamp.", "点亮第一盏灯。"}, {"A line of lights", "一排灯", "Six lamps burn.", "点亮六盏灯。"}, {"There is someone", "那里有人", "All twelve lamps burn.", "点亮全部十二盏灯。"},
    {"In the wrist", "手腕的功夫", "Cast by swinging the card.", "挥动卡片抛竿。"}, {"Good arm", "好臂力", "100 casts by swing.", "挥竿一百次。"}, {"Let go", "松手的瞬间", "10 perfect casts.", "十次完美抛竿。"}, {"Metronome", "节拍器", "50 perfect casts.", "五十次完美抛竿。"},
    {"Over there", "那边", "Cast 40 metres.", "抛出四十米。"}, {"Beyond there", "那边的那边", "Cast 70 metres.", "抛出七十米。"}, {"Awake", "很清醒", "25 clean strikes.", "二十五次干净提竿。"}, {"Taller than you", "比你高", "A fish of one metre.", "钓上一米长的鱼。"},
    {"Longer than the boat", "比船长", "A fish of three metres.", "钓上三米长的鱼。"}, {"Ten metres", "十米", "A fish of nine metres. Close enough.", "钓上九米长的鱼，差不多了。"}, {"Thumbnail", "指甲盖", "A fish under five centimetres.", "钓上不到五厘米的鱼。"}, {"Gold", "金章", "A fish near the largest of its kind.", "钓上同类里数一数二大的鱼。"}, {"Gold row", "一排金章", "25 kinds with gold.", "二十五种鱼得到金章。"},
    {"Off you go", "走吧", "Let 5 fish go.", "放走五条鱼。"}, {"Known to be kind", "出了名的好心", "Let 50 fish go.", "放走五十条鱼。"}, {"Night shift", "夜班", "10 fish at night.", "夜里钓上十条鱼。"}, {"Wet socks", "湿袜子", "10 fish in the rain.", "雨中钓上十条鱼。"}, {"Not sensible", "不太理智", "A fish in a storm.", "风暴中钓上一条鱼。"},
    {"One of the old ones", "老家伙", "Land a fish from no book.", "钓上一条书里没有的鱼。"}, {"Six of them", "六位老家伙", "Six fish from no book.", "钓上六条书里没有的鱼。"}, {"All of them", "全都见过", "All twelve.", "十二条全部见过。"}, {"Not a fish", "不是鱼", "Pull up something else.", "钓上别的东西。"}, {"Lost property", "失物招领", "Find everything that was lost.", "找回所有丢失的东西。"},
    {"Doors open", "开门", "Hold an open evening.", "举办一次开放夜。"}, {"Liked", "受欢迎", "50 hearts from visitors.", "得到五十颗心。"}, {"Well loved", "很受欢迎", "300 hearts from visitors.", "得到三百颗心。"}, {"Full house", "客满", "Six tanks with fish.", "六个水缸都有鱼。"}, {"Reading light", "夜灯", "Three glowing fish in one tank.", "一个水缸里有三条发光的鱼。"}, {"This way, please", "这边请", "Show 30 visitors to the right tank.", "带三十位客人找到想看的鱼。"},
    {"By return", "即刻回复", "Fill 5 orders.", "完成五份订单。"}, {"Regular post", "定期邮路", "Fill 40 orders.", "完成四十份订单。"}, {"Afloat", "下水", "Have a boat.", "拥有一条船。"}, {"The last mile", "最后一程", "Have the lightship.", "拥有灯船。"}, {"The right tools", "趁手的工具", "The best rod, line and reel.", "拥有最好的竿、线和轮。"},
    {"Collector", "集邮者", "Earn 2,000 stamps.", "累计两千枚邮票。"}, {"Post office", "邮局", "Earn 50,000 stamps.", "累计五万枚邮票。"}, {"Wish you were here", "愿你也在", "Print a postcard.", "印一张明信片。"}, {"Correspondence", "书信往来", "Print 10 postcards.", "印十张明信片。"}, {"Generous with line", "舍得用线", "Lose 10 lines. It happens.", "断线十次，常有的事。"},
    {"First winter", "第一个冬天", "Fish in winter.", "在冬天钓鱼。"}, {"A whole year", "整整一年", "Four seasons at the pier.", "在码头度过四季。"}, {"One of those days", "好日子", "5 new kinds in one day.", "一天发现五个新种类。"}, {"Teeth", "牙齿", "Land a shark.", "钓上一条鲨鱼。"}, {"Everywhere", "到处都去过", "A fish from every water.", "每处水域都有收获。"}, {"Tackle box", "钓具盒", "Have every bait.", "拥有全部鱼饵。"}, {"Fish of the day", "今日之鱼", "Catch the fish on the postcard of the day.", "钓上当日明信片上的鱼。"},
};
const int kMarkCount = sizeof kMarks / sizeof *kMarks;
static_assert(sizeof kMarks / sizeof *kMarks == mkMarkCount && mkMarkCount <= 64);

// ---- the state ----
void World::Fresh(uint32_t seed) { s = Saved{}; s.seed = seed | 1; r = Random(seed ^ 0x51ed27); for (int i = 0; i < kMostTanks; ++i) s.sand[i] = i % 4; Post(0); news_n_ = 0; }
namespace {
constexpr int kFish1 = 288;
struct Saved1 {      // as version 1 wrote it
    uint32_t seed, stamps, earned; uint16_t day, minute; uint8_t place, boat, rod, line, reel, crate, lantern, tanks, baits, bait, opened, luck, hold_n, mail_n, told, spare; uint16_t lights, seen_day; uint32_t story; uint16_t count[kFish1], best[kFish1], first[kFish1]; uint8_t finds[kMostFinds];
    Caught hold[kMostHold]; Pet pets[kMostPets]; uint8_t decor[kMostTanks][2], sand[kMostTanks]; Order orders[kOrders]; uint8_t mail[kMostMail]; uint32_t marks[2]; uint32_t casts, swings, perfect, landed, lost, snapped, freed, visitors, hearts, delivered; uint16_t farthest, sent, streak, guided, night, rainy, storms, clean, day_catch, day_new; uint32_t day_pay; int32_t date; uint16_t free_fish[kFish1 / 16];
};
}  // namespace
bool World::Take1(const void* data, int n) {
    if (n != static_cast<int>(sizeof(Saved1))) return false; const Saved1& a = *static_cast<const Saved1*>(data); new (&s) Saved;
    s.seed = a.seed; s.stamps = a.stamps; s.earned = a.earned; s.day = a.day; s.minute = a.minute; s.boat = a.boat; s.rod = a.rod; s.line = a.line; s.reel = a.reel; s.crate = a.crate; s.lantern = a.lantern; s.tanks = a.tanks; s.baits = a.baits; s.bait = a.bait; s.opened = a.opened; s.luck = a.luck; s.hold_n = a.hold_n; s.mail_n = a.mail_n; s.told = a.told; s.spare = a.spare;
    s.lights = a.lights; s.seen_day = a.seen_day; s.story = a.story; std::memcpy(s.finds, a.finds, sizeof a.finds); std::memcpy(s.hold, a.hold, sizeof a.hold); std::memcpy(s.pets, a.pets, sizeof a.pets); std::memcpy(s.decor, a.decor, sizeof a.decor); std::memcpy(s.sand, a.sand, sizeof a.sand); std::memcpy(s.orders, a.orders, sizeof a.orders); std::memcpy(s.mail, a.mail, sizeof a.mail); std::memcpy(s.marks, a.marks, sizeof a.marks);
    for (int i = 0; i < kFish1; ++i) s.count[i] = a.count[i], s.best[i] = a.best[i], s.first[i] = a.first[i]; std::memcpy(s.free_fish, a.free_fish, sizeof a.free_fish);
    s.casts = a.casts; s.swings = a.swings; s.perfect = a.perfect; s.landed = a.landed; s.lost = a.lost; s.snapped = a.snapped; s.freed = a.freed; s.visitors = a.visitors; s.hearts = a.hearts; s.delivered = a.delivered; s.farthest = a.farthest; s.sent = a.sent; s.streak = a.streak; s.guided = a.guided; s.night = a.night; s.rainy = a.rainy; s.storms = a.storms; s.clean = a.clean; s.day_catch = a.day_catch; s.day_new = a.day_new; s.day_pay = a.day_pay; s.date = a.date;
    Mend(); return true;
}
void World::Mend() {
    auto top = [](auto& v, int most) { if (v > static_cast<std::remove_reference_t<decltype(v)>>(most)) v = static_cast<std::remove_reference_t<decltype(v)>>(most); };
    top(s.base, kWaterCount - 1); if (s.base < kPlaces) s.base = 0; top(s.place, kWaterCount - 1); top(s.routes, kRoutes - 1); if (s.boat >= kShip) s.routes = std::max<uint8_t>(s.routes, 1); top(s.boat, 5); top(s.rod, kLevels - 1); top(s.line, kLevels - 1); top(s.reel, kLevels - 1); top(s.crate, 3); top(s.tanks, kMostTanks); s.tanks = std::max<uint8_t>(s.tanks, 2); top(s.bait, kBaits - 1); s.baits |= 1; if (!(s.baits >> s.bait & 1)) s.bait = 0;
    top(s.hold_n, kMostHold); top(s.mail_n, kMostMail); top(s.minute, kDayEnd); top(s.stamps, 999999); top(s.luck, 5); r = Random(s.seed ^ s.day * 7919u ^ s.casts * 31u);
    int n = 0; for (int i = 0; i < s.hold_n; ++i) if (s.hold[i].fish < kFishCount) s.hold[n++] = s.hold[i]; s.hold_n = static_cast<uint8_t>(n);
    for (Pet& p : s.pets) if (p.fish >= kFishCount || p.tank >= s.tanks) p = Pet{};
    for (Order& o : s.orders) if (o.who >= kWhos || o.kind > oFree || (o.kind == oFish && o.what >= kFishCount) || (o.kind == oPlace && o.what >= kWaterCount) || (o.kind == oTrait && o.what >= kTraits)) o = Order{};
    n = 0; for (int i = 0; i < s.mail_n; ++i) if (s.mail[i] < kLetterCount) s.mail[n++] = s.mail[i]; s.mail_n = static_cast<uint8_t>(n);
    for (auto& d : s.decor) for (uint8_t& v : d) if (v > kMostFinds) v = 0;
    if (!Open(s.place)) s.place = s.base;
}
int World::SkyAt(int day, int minute, int at) const {
    static constexpr uint8_t k[4][kSkies] = {{40, 25, 20, 12, 3, 0}, {52, 20, 14, 4, 10, 0}, {32, 25, 20, 15, 8, 0}, {34, 22, 5, 10, 5, 24}};
    const int season = (day / kSeasonDays + (kWaters[at].lat < 0 ? 2 : 0)) % 4; const fl lat = std::fabs(kWaters[at].lat);      // no snow near the equator, no rain where it freezes
    const int part = minute < 9 * 60 ? 0 : minute < 14 * 60 ? 1 : minute < 18 * 60 ? 2 : 3; if (!day && part < 3) return part == 2 ? kCloud : kClear;
    int now = kClear; for (int i = 0; i <= part; ++i) { const uint32_t d = Dice(s.seed + day * 4 + i, 77 + at / kPlaces * at); if (i && d % 100 < 45) continue; int v = d >> 8 & 0xffff; v %= 100; int w = 0; while (w < kSkies - 1 && v >= k[season][w]) v -= k[season][w++]; now = w; }
    if (now == kSnowy && lat < 32) now = kRainy; if (now == kRainy && lat > 60 && season != 1) now = kSnowy; if (now == kFoggy && lat < 20) now = kCloud; return now;
}
int World::Kinds() const { int n = 0; for (int i = 0; i < kFishCount; ++i) n += s.count[i] > 0; return n; }
int World::Known(int place, int* of) const { int n = 0, all = 0; for (int i = 0; i < kFishCount; ++i) if (Lives(i, place) && kFish[i].rare != kLegend) ++all, n += s.count[i] > 0; if (of) *of = all; return n; }
int World::LightAt(int place) const { int all; Known(place, &all); return place < kPlaces ? std::clamp(all * 45 / 100, 4, place == kPier ? 10 : 18) : std::clamp(all * 55 / 100, 5, 55); }
bool World::Open(int p) const {
    if (s.base) return p == s.base; if (p >= kPlaces) return false; const Home& w = kHomes[p]; if (s.boat < w.boat) return false; if (p == kFarLight) { int n = 0; for (int i = 0; i < kFarLight; ++i) n += s.lights >> i & 1; return n >= 9; }
    return Kinds() >= w.kinds;
}
World::Voyage World::To(int to) const {
    Voyage v; const Water &a = kWaters[s.base], &b = kWaters[to]; v.km = R(Between(a.lat, a.lon, b.lat, b.lon)); v.days = std::clamp((v.km + 1200) / 2400, 1, 6); v.fare = to == 0 ? 0 : 60 + v.km / 30;      // the way home is free: nobody is left standing at the end of the world
    v.ship = s.boat >= kShip + (b.route >= 4); v.chart = b.route <= s.routes; return v;
}
void World::Sail(int to) { const Voyage v = To(to); if (!Pay(v.fare)) return; s.sailed += v.km; for (int i = 0; i < v.days; ++i) NextDay(); s.base = static_cast<uint8_t>(to >= kPlaces ? to : 0); s.place = s.base; s.visited |= 1ull << s.base; for (Order& o : s.orders) if (o.kind == oFish || o.kind == oPlace) o = Order{}; FillOrders(); Check(); }
bool World::Bites(int i, int place, int minute, int sky) const { const Species& f = kFish[i]; return Lives(i, place) && f.hours & HourBit(minute) && f.seasons >> SeasonAt(place) & 1 && f.skies >> sky & 1; }
int World::LegendOf(int place) const { for (int i = kFishCount - 1; i >= 0; --i) if (kFish[i].rare == kLegend && kFish[i].where == 1ull << place) return i; return -1; }
bool World::LegendReady(int place) const { const int i = LegendOf(place); return i >= 0 && s.lights >> place & 1 && Bites(i, place, s.minute, SkyNow()) && (place != kMangrove || (Moon() >= 3 && Moon() <= 5)); }
fl World::Weight(int i, int place, int layer, fl far, int bait, int sky, int date) const {      // how many of this kind swim by, compared with the others
    static constexpr fl kOften[5] = {100, 44, 15, 4.5f, 0}; const Species& f = kFish[i]; const int all = (1 << kWaters[place].layers) - 1, at = f.layers & all ? f.layers & all : (all + 1) / 2;      // who lives deeper than this water goes, lies on its ground
    if (!(at >> layer & 1) || !Bites(i, place, s.minute, sky)) return 0;
    fl w = kOften[f.rare]; w *= f.rare == kCommon ? 1 - 0.35f * far : 1 + (f.rare - 0.5f) * 0.55f * far; if (f.rare >= kRare) w *= 1 + 0.16f * s.luck;
    if (!s.count[i]) w *= 1.35f; if (i == date) w *= 2.5f; if (f.bait == bait) w *= 1.5f;
    const uint32_t homes = f.where & ((1u << kPlaces) - 1); if (!homes) w *= 1.6f; else if (place < kPlaces && homes & (homes - 1)) w *= 0.8f; return w;      // abroad, first of all what lives only abroad
}
int World::Choose(int place, int layer, fl far, int bait) {
    if (Rnd() < 0.035f) return -1;
    const int sky = SkyNow(), date = DateFish(); fl sum = 0; for (int i = 0; i < kFishCount; ++i) sum += Weight(i, place, layer, far, bait, sky, date);
    if (sum <= 0) return -2;
    fl v = Rnd() * sum; for (int i = 0; i < kFishCount; ++i) { v -= Weight(i, place, layer, far, bait, sky, date); if (v < 0) return i; }
    return -2;
}
int World::SizeOf(int i, fl far) { const Species& f = kFish[i]; const fl u = std::pow(Rnd(), 1.75f - 0.55f * far); return R((f.from + (f.to - f.from) * u) * 10); }
int World::Rank(int i, int mm) const { const Species& f = kFish[i]; if (f.rare == kLegend) return 3; const fl q = (mm * 0.1f - f.from) / std::max(1, f.to - f.from); return q >= 0.88f ? 3 : q >= 0.68f ? 2 : q >= 0.42f ? 1 : 0; }
int World::Price(int i, int mm) const { static constexpr fl k[5] = {2.2f, 5, 13, 42, 320}; const Species& f = kFish[i]; const fl q = Sat((mm * 0.1f - f.from) / std::max(1, f.to - f.from)); return std::max(1, R(k[f.rare] * (0.6f + 0.8f * q + f.force * 0.055f))); }
int World::Charm(int i, int mm) const { static constexpr fl k[5] = {1, 1.8f, 3.2f, 6.5f, 20}; const Species& f = kFish[i]; const fl q = Sat((mm * 0.1f - f.from) / std::max(1, f.to - f.from)); return std::max(1, R(k[f.rare] * (0.8f + 0.7f * q))); }
fl World::Range() const { static constexpr fl k[kLevels] = {26, 36, 48, 62, 80}; return k[s.rod]; }
fl World::Strength() const { static constexpr fl k[kLevels] = {6, 9.5f, 13.5f, 18, 24}; return k[s.line] + s.rod * 0.4f; }
fl World::ReelSpeed() const { static constexpr fl k[kLevels] = {4.2f, 5.4f, 6.8f, 8.4f, 10.5f}; return k[s.reel]; }
fl World::Spool() const { static constexpr fl k[kLevels] = {60, 85, 125, 180, 260}; return k[s.reel]; }
int World::Layers(int place) const { static constexpr int k[kLevels] = {3, 4, 5, 6, 7}; return std::min<int>(kWaters[place].layers, k[s.reel]); }
int World::HoldRoom() const { static constexpr int k[4] = {8, 12, 18, 24}; return k[s.crate]; }

World::Entry World::Note(int i, int mm) {
    Entry e; e.fresh = !s.count[i]; e.record = !e.fresh && mm > s.best[i]; e.rank = Rank(i, mm); e.date = i == DateFish();
    if (s.count[i] < 0xffff) ++s.count[i]; s.best[i] = static_cast<uint16_t>(std::max<int>(s.best[i], mm)); if (!s.first[i]) s.first[i] = static_cast<uint16_t>(s.day + 1);
    ++s.landed; ++s.day_catch; if (e.fresh) ++s.day_new; if (e.date) Win(mkDate); if (HourNow() == hNight) ++s.night; const int sky = SkyNow(); if (sky == kRainy || sky == kStormy) ++s.rainy; if (sky == kStormy) ++s.storms;
    if (kFish[i].rare >= kRare) s.luck = 0;
    Check(); return e;
}
void World::Free(int i) { ++s.freed; s.free_fish[i >> 4] |= 1 << (i & 15); s.luck = static_cast<uint8_t>(std::min(5, s.luck + 1)); for (Order& o : s.orders) if (o.kind == oFree && o.got < o.need) { ++o.got; if (o.got >= o.need) { Earn(o.pay); ++s.delivered; Tell(Told::kOrderDone, o.who); o = Order{}; } break; } Check(); }
bool World::Store(int i, int mm) { if (s.hold_n >= HoldRoom()) return false; s.hold[s.hold_n++] = {static_cast<uint16_t>(i), static_cast<uint16_t>(mm)}; return true; }
void World::Drop(int k) { if (k < 0 || k >= s.hold_n) return; for (int i = k + 1; i < s.hold_n; ++i) s.hold[i - 1] = s.hold[i]; --s.hold_n; }
int World::Worth() const { int n = 0; for (int i = 0; i < s.hold_n; ++i) n += Price(s.hold[i].fish, s.hold[i].mm10); return n; }
int World::SellAll() {
    int n = 0; for (int i = s.hold_n - 1; i >= 0; --i) { bool wanted = false; for (const Order& o : s.orders) wanted |= o.kind && Fits(o, s.hold[i].fish, s.hold[i].mm10); if (!wanted) n += Price(s.hold[i].fish, s.hold[i].mm10), Drop(i); }
    Earn(n); Check(); return n;
}

int World::TankCount(int t) const { int n = 0; for (const Pet& p : s.pets) n += p.fish != kNoFish && p.tank == t; return n; }
bool World::ToTank(int hold, int t) {
    if (hold < 0 || hold >= s.hold_n || TankCount(t) >= kPerTank) return false;
    for (Pet& p : s.pets) if (p.fish == kNoFish) { p = {s.hold[hold].fish, s.hold[hold].mm10, static_cast<uint8_t>(t), 1}; Drop(hold); Check(); return true; }
    return false;
}
int World::PetAt(int t, int k) const { for (int i = 0; i < kMostPets; ++i) if (s.pets[i].fish != kNoFish && s.pets[i].tank == t && k-- == 0) return i; return -1; }
void World::Feed(int t) { for (Pet& p : s.pets) if (p.fish != kNoFish && p.tank == t) p.fed = 2; }
int World::TankCharm(int t) const { int n = 0, all = 0; for (const Pet& p : s.pets) if (p.fish != kNoFish && p.tank == t) n += Charm(p.fish, p.mm10) * (p.fed ? 3 : 2), ++all; for (uint8_t d : s.decor[t]) if (d) n += 3; return all ? (n + 1) / 2 : 0; }

void World::NextDay() {
    ++s.day; s.minute = 5 * 60 + 30; s.opened = 0; s.place = s.base; s.day_catch = s.day_new = 0; s.day_pay = 0;
    for (Pet& p : s.pets) if (p.fish != kNoFish) { if (p.fed > 1) p.mm10 = static_cast<uint16_t>(std::min<int>(kFish[p.fish].to * 10, p.mm10 + 1 + p.mm10 / 120)); if (p.fed) --p.fed; }      // who was fed grows a little
    for (Order& o : s.orders) if (o.kind && s.day - o.day > 5) o = Order{};      // nobody minds
    FillOrders(); Check();
}
Order World::Make(int who) {
    Order o; o.who = static_cast<uint8_t>(who); o.day = s.day; const int known = Kinds(); int places[kPlaces], n = 0; if (s.base) places[n++] = s.base; else for (int p = 0; p < kPlaces; ++p) if (Open(p)) places[n++] = p;
    const fl pick = Rnd(); const int place = places[std::max(Pick(n), Pick(n))];
    if (pick < 0.42f) {      // a species one can catch in this season, seen before or common enough
        for (int k = 0; k < 60; ++k) { const int i = Pick(kFishCount); const Species& f = kFish[i]; if (!Lives(i, place) || !(f.seasons >> SeasonAt(place) & 1) || f.guard || f.rare >= kPrized || f.force > Strength() * 1.1f || (!s.count[i] && f.rare > (known > 40 ? kUncommon : kCommon)) || (f.hours == hNight && !s.lantern) || !(s.baits >> f.bait & 1) || (f.skies != wAny && f.rare)) continue; o.kind = oFish; o.what = static_cast<uint16_t>(i); o.need = static_cast<uint8_t>(f.rare == kCommon ? 1 + Pick(3) : 1); o.pay = static_cast<uint16_t>(o.need * Price(i, f.to * 6) * 2 + 8); return o; }
    }
    if (pick < 0.6f) { o.kind = oPlace; o.what = static_cast<uint16_t>(place); o.need = static_cast<uint8_t>(3 + Pick(3)); o.pay = static_cast<uint16_t>(o.need * (place < kPlaces ? 6 + kHomes[place].kinds / 4 : 26) + 10); return o; }
    if (pick < 0.76f) { static constexpr uint16_t k[5] = {40, 60, 80, 100, 130}; o.kind = oSize; o.need = 1; o.size = k[std::min(4, static_cast<int>(s.line + (Rnd() < 0.5f)))]; o.pay = static_cast<uint16_t>(o.size / 3 + 6); return o; }
    if (pick < 0.9f) { for (int k = 0; k < 20; ++k) { const int q = Pick(kTraits); int c = 0; for (int i = 0; i < kFishCount; ++i) if (Has(i, q) && s.count[i]) ++c; if (c < 2) continue; o.kind = oTrait; o.what = static_cast<uint16_t>(q); o.need = static_cast<uint8_t>(1 + Pick(2)); o.pay = static_cast<uint16_t>(o.need * 14 + known / 3); return o; } }
    o.kind = oFree; o.need = static_cast<uint8_t>(3 + Pick(3)); o.pay = static_cast<uint16_t>(o.need * 5 + known / 4 + 6); return o;
}
void World::FillOrders() {
    for (int k = 0; k < kOrders; ++k) if (!s.orders[k].kind && (k == 0 || s.day >= k)) { const int most = s.lights & 1 ? kWhos : kWhos - 1; int who = Pick(most); for (int t = 0; t < 6; ++t) { bool taken = false; for (const Order& o : s.orders) taken |= o.kind && o.who == who; if (!taken) break; who = (who + 1) % most; } s.orders[k] = Make(who); }
}
bool World::Fits(const Order& o, int i, int mm) const { return o.kind == oFish ? i == o.what : o.kind == oPlace ? Lives(i, o.what) : o.kind == oSize ? mm >= o.size * 10 : o.kind == oTrait ? Has(i, o.what) : false; }
int World::Give(int k) {
    Order& o = s.orders[k]; int n = 0; if (!o.kind) return 0;
    while (o.got < o.need) { int at = -1, worth = 1 << 30; for (int i = 0; i < s.hold_n; ++i) if (Fits(o, s.hold[i].fish, s.hold[i].mm10) && Price(s.hold[i].fish, s.hold[i].mm10) < worth) at = i, worth = Price(s.hold[i].fish, s.hold[i].mm10); if (at < 0) break; Drop(at); ++o.got; ++n; }      // the least dear of those that fit
    if (o.got >= o.need) { Earn(o.pay); ++s.delivered; Tell(Told::kOrderDone, o.who); o = Order{}; Check(); }
    return n;
}
void World::OrderText(const Order& o, bool zh, char* out, int size) const {
    const char* why = kWhy[o.who][Dice(o.day * 8 + o.who, o.what) % 5][zh]; const int n = o.need;
    switch (o.kind) {
        case oFish: if (zh) std::snprintf(out, size, "%s，%d 条。%s", FishName(o.what, true), n, why); else std::snprintf(out, size, "%s, %d. %s", FishName(o.what, false), n, why); break;
        case oPlace: if (zh) std::snprintf(out, size, "%s的鱼，%d 条。%s", WaterName(o.what, true), n, why); else std::snprintf(out, size, o.what < kPlaces ? "%d fish from %c%s. %s" : "%d fish from here, %c%s. %s", n, WaterName(o.what, false)[0] | (o.what < kPlaces ? 32 : 0), WaterName(o.what, false) + 1, why); break;
        case oSize: if (zh) std::snprintf(out, size, "一条 %d 厘米以上的鱼。%s", o.size, why); else std::snprintf(out, size, "A fish of %d cm or more. %s", o.size, why); break;
        case oTrait: if (zh) std::snprintf(out, size, "%s，%d 条。%s", TraitName(o.what, true), n, why); else std::snprintf(out, size, "Something %s, %d. %s", TraitName(o.what, false), n, why); break;
        case oFree: if (zh) std::snprintf(out, size, "请放走 %d 条鱼。%s", n, "不用带来，放了就好。"); else std::snprintf(out, size, "Let %d fish go. %s", n, "No need to bring them."); break;
        default: std::snprintf(out, size, "%s", ""); break;
    }
}
int World::DateFish() const {
    const uint32_t day = outside ? static_cast<uint32_t>(outside) : s.day + 4000u; int n = 0, got = -1;
    for (int i = 0; i < kFishCount; ++i) { const Species& f = kFish[i]; if (f.rare > kRare || f.guard || !(f.seasons >> SeasonNow() & 1)) continue; bool open = s.base && Lives(i, s.base); for (int p = 0; p < kPlaces && !open; ++p) open = Lives(i, p) && (s.lights >> p & 1 || p == 0) && Open(p); if (!open || (f.hours == hNight && !s.lantern)) continue; if (Dice(day, 5) % static_cast<uint32_t>(++n) == 0) got = i; }
    return got;
}

void World::Post(int l) { if (s.story >> l & 1) return; s.story |= 1u << l; if (s.mail_n >= kMostMail) { for (int i = 1; i < s.mail_n; ++i) s.mail[i - 1] = s.mail[i]; --s.mail_n; if (s.spare) --s.spare; } s.mail[s.mail_n++] = static_cast<uint8_t>(l); if (kLetters[l].gift) Earn(kLetters[l].gift); Tell(Told::kLetter, l); }
void World::Check() {
    if (s.boat >= kShip && !s.routes) s.routes = 1;      // the first chart lies in the ship
    const int n = Kinds(); int lamps = 0, golds = 0, old = 0, finds = 0, tanks = 0; bool metre = false, three = false, nine = false, thumb = false, shark = false;
    for (int p = 0; p < kWaterCount; ++p) { if (!(s.lights >> p & 1) && (p < kPlaces || s.visited >> p & 1) && Known(p, nullptr) >= LightAt(p)) { s.lights |= 1ull << p; Earn(p < kPlaces ? 20 + 25 * p : 400); Tell(Told::kLight, p); } lamps += s.lights >> p & 1; }
    uint16_t where = 0; for (int i = 0; i < kFishCount; ++i) if (s.count[i]) { const int mm = s.best[i]; golds += Rank(i, mm) == 3; old += kFish[i].rare == kLegend; metre |= mm >= 1000; three |= mm >= 3000; nine |= mm >= 9000; thumb |= kFish[i].from < 5; shark |= Has(i, qShark); for (int p = 0; p < kPlaces; ++p) if (Lives(i, p)) where |= 1 << p; }
    for (int i = 0; i < kFindCount; ++i) finds += s.finds[i] > 0;
    for (int t = 0; t < s.tanks; ++t) { int g = 0; for (const Pet& p : s.pets) if (p.fish != kNoFish && p.tank == t && Has(p.fish, qGlow)) ++g; if (g >= 3) Win(mkGlowTank); tanks += TankCount(t) > 0; }
    static constexpr struct { int at, mark; } kSteps[] = {{1, mkFirst}, {10, mkTen}, {30, mkThirty}, {60, mkSixty}, {100, mkHundred}, {150, mkHundredFifty}, {200, mkTwoHundred}};
    for (const auto& k : kSteps) if (n >= k.at) Win(k.mark);
    const struct { bool is; int mark; } all[] = {{n >= 600, mkAll}, {lamps >= 1, mkLamp}, {lamps >= 6, mkSixLamps}, {lamps >= 12, mkTwelveLamps}, {s.swings >= 1, mkSwing}, {s.swings >= 100, mkSwing100}, {s.perfect >= 10, mkPerfect}, {s.perfect >= 50, mkPerfect50}, {s.farthest >= 400, mkForty}, {s.farthest >= 700, mkSeventy}, {s.clean >= 25, mkClean},
        {metre, mkMetre}, {three, mkThree}, {nine, mkTen10}, {thumb, mkThumb}, {golds >= 1, mkGold}, {golds >= 25, mkGold25}, {s.freed >= 5, mkFree}, {s.freed >= 50, mkFree50}, {s.night >= 10, mkNight}, {s.rainy >= 10, mkRain}, {s.storms >= 1, mkStorm}, {old >= 1, mkOld}, {old >= 6, mkOldSix}, {old >= 12, mkOldAll}, {finds >= 1, mkFind}, {finds >= kFindCount, mkFindAll},
        {s.visitors >= 1, mkEvening}, {s.hearts >= 50, mkHearts}, {s.hearts >= 300, mkHearts300}, {tanks >= 6, mkTanks}, {s.guided >= 30, mkGuide}, {s.delivered >= 5, mkOrders}, {s.delivered >= 40, mkOrders40}, {s.boat >= 1, mkBoat}, {s.boat >= 5, mkFleet}, {s.rod == kLevels - 1 && s.line == kLevels - 1 && s.reel == kLevels - 1, mkTackle}, {s.earned >= 2000, mkStamps}, {s.earned >= 50000, mkStamps50k},
        {s.sent >= 1, mkCard}, {s.sent >= 10, mkCards10}, {s.snapped >= 10, mkSnap}, {SeasonNow() == kWinter && s.day_catch, mkWinter}, {s.day >= 4 * kSeasonDays, mkYear}, {s.day_new >= 5 && s.day > 0, mkBusy}, {shark, mkShark}, {where == (1 << kPlaces) - 1, mkEverywhere}, {s.baits == (1 << kBaits) - 1, mkBaits}};
    for (const auto& k : all) if (k.is) Win(k.mark);
    const struct { bool due; int letter; } mail[] = {{n >= 1, 1}, {n >= 3, 2}, {s.day >= 1, 3}, {s.visitors >= 1, 4}, {lamps >= 1, 5}, {s.boat >= 1, 6}, {lamps >= 3, 7}, {n >= 45, 8}, {n >= 28, 9}, {s.delivered >= 5, 10}, {s.tanks >= 4, 11}, {lamps >= 5, 12}, {s.boat >= 3, 13}, {n >= 85, 14}, {old >= 1, 15}, {lamps >= 7, 16}, {s.delivered >= 20, 17}, {s.day >= 3 * kSeasonDays, 18}, {s.boat >= 5, 19}, {n >= 150, 20}, {lamps >= 9, 21},
        {[&] { for (int i = 0; i < kFishCount; ++i) if (s.count[i] && s.lights >> kFarLight & 1) return true; return false; }(), 22}, {LegendOf(kFarLight) >= 0 && s.count[LegendOf(kFarLight)], 23}, {lamps >= 12, 24}, {n >= 230, 25}};
    for (const auto& k : mail) if (k.due) Post(k.letter);
}
}  // namespace games::tide
