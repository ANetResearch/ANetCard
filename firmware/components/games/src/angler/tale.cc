#include "tale.h"
#include "craft.h"
#include "label.h"
#include "model.h"
#include "piece.h"

#include <cstdio>

#include "world.h"

namespace games::tide {
namespace {
const TaleRow* rows = nullptr; const TaleCond* conds = nullptr; const TaleStep* steps = nullptr; int count = 0; int just_ = -1, size_ = 0, kinds_ = 0, golds_ = 0, forms_ = 0;
// names for people who write once: short, from many coasts, none of a person one could mean
constexpr const char* kNameEn[] = {"Mara", "Tove", "Ivo", "Nils", "Asa", "Bram", "Lior", "Suni", "Kip", "Wren", "Olle", "Yara", "Teo", "Runa", "Dag", "Mika"};
constexpr const char* kNameZh[] = {"阿满", "小渡", "伊沃", "阿南", "小潮", "老布", "阿里", "小雪", "阿基", "小鹪", "奥勒", "雅拉", "阿泰", "小如", "老达", "米卡"};
}  // namespace

bool OpenTales() {
    static unsigned turn = 0; if (turn != ContentTurn()) turn = ContentTurn(), rows = nullptr, count = 0;
    if (rows) return true; const Pack::Block b = Content("tales"); if (b.size < 16) return false; uint32_t h[4]; std::memcpy(h, b.data, sizeof h);
    if (b.size != 16 + h[0] * sizeof(TaleRow) + h[1] * sizeof(TaleStep) + h[2] * sizeof(TaleCond)) return false;
    count = static_cast<int>(h[0]); rows = reinterpret_cast<const TaleRow*>(b.data + 16); steps = reinterpret_cast<const TaleStep*>(rows + h[0]); conds = reinterpret_cast<const TaleCond*>(steps + h[1]); return true;
}
int TaleCount() { return count; }
const TaleRow& TaleAt(int row) { return rows[row]; }
const TaleStep& StepAt(const TaleRow& t, int i) { return steps[t.step + i]; }
int TaleOf(int slot) { for (int i = 0; i < count; ++i) if (rows[i].slot == slot) return i; return -1; }
const char* TaleText(int i, bool zh) { return Text(xTale + i * 2 + zh); }

void LookAt(const World& w) {
    kinds_ = w.Kinds(); golds_ = forms_ = 0; const Saved& s = w.s; for (uint8_t f : s.forms) for (; f; f &= f - 1) ++forms_;
    for (int i = 0; i < kFishCount; ++i) golds_ += s.count[i] && w.Rank(i, s.best[i]) == 3;
}
bool Holds(const World& w, const TaleRow& t) {
    const Saved& s = w.s; const int water = w.Now();
    for (int i = 0; i < t.conds; ++i) {
        const TaleCond& c = conds[t.cond + i]; const int a = c.a; bool is = false;
        switch (c.op) {
            case cWater: is = water == a; break;
            case cAbroad: is = s.base != 0; break;
            case cScene: is = kWaters[water].scene == a; break;
            case cHour: is = HourBit(s.minute) & a; break;
            case cSky: is = 1 << w.SkyNow() & a; break;
            case cSeason: is = 1 << w.SeasonNow() & a; break;
            case cMoon: is = w.Moon() == a; break;
            case cKinds: is = kinds_ >= a; break;
            case cDay: is = s.day >= a; break;
            case cLamps: { int n = 0; for (uint64_t q = s.lights; q; q &= q - 1) ++n; is = n >= a; break; }
            case cBoat: is = s.boat >= a; break;
            case cLanded: is = s.landed >= static_cast<uint32_t>(a); break;
            case cEmpty: is = s.empty >= a; break;
            case cEmpties: is = s.empties >= a; break;
            case cFind: is = a < kMostFinds && s.finds[a]; break;
            case cFlag: is = s.flags[a >> 3] >> (a & 7) & 1; break;
            case cAfter: is = w.Told_(a); break;
            case cDone: is = s.done[a >> 3] >> (a & 7) & 1; break;
            case cCaught: is = a < kFishCount && s.count[a]; break;
            case cJust: is = just_ >= 0 && kFish[just_].kin == a; break;
            case cSize: is = size_ >= a * 10; break;
            case cSeasonDay: is = s.day % kSeasonDays == a; break;
            case cYear: is = s.day / (4 * kSeasonDays) >= a; break;
            case cVisits: is = s.visitors >= static_cast<uint32_t>(a); break;
            case cStamps: is = s.stamps >= static_cast<uint32_t>(a); break;
            case cCount: is = s.counts[a >> 8] >= (a & 255); break;
            case cLantern: is = s.lantern; break;
            case cSailed: is = s.sailed >= a * 1000u; break;
            case cNone: is = !s.day_catch; break;
            case cLamp: is = s.lights >> a & 1; break;
            case cBeen: is = s.visited >> a & 1; break; case cModels: is = ModelsStanding(s) >= static_cast<int>(a); break; case cPieces: is = PiecesOf(s, a >> 8) >= (a & 255); break; case cLesson: is = w.Lesson() == static_cast<int>(a); break;
            case cMark: is = s.marks[a >> 5] >> (a & 31) & 1; break;
            case cWorks: is = s.works >= a; break; case cLabels: is = LabelsOf(s) >= a; break; case cGilts: is = LabelsOf(s, true) >= a; break; case cGolds: is = golds_ >= a; break; case cForms: is = forms_ >= a; break;
            case cFreed: is = s.freed >= static_cast<uint32_t>(a); break; case cOrders: is = s.delivered >= static_cast<uint32_t>(a); break; case cSkill: is = CraftLevel(s.craft[a >> 8 & 7]) >= (a & 255); break;
            default: break;
        }
        if (is == static_cast<bool>(c.no)) return false;
    }
    return true;
}
namespace { bool May(const World& w, const TaleRow& t, int moment) { return t.moment == moment && (!w.Told_(t.slot) || (t.cool && !w.Lately(t.slot, t.cool))) && Holds(w, t); } }
bool Pressing(const World& w, int moment) { LookAt(w); for (int i = 0; i < count; ++i) if (rows[i].weight >= 95 && May(w, rows[i], moment)) return true; return false; }
int DrawTale(World& w, int moment, int just, int mm10) {
    just_ = just; size_ = mm10; LookAt(w); int best = -1; fl sum = 0; const bool pressing = moment != mPost && Pressing(w, moment);
    for (int i = 0; i < count; ++i) {      // one pass: each takes the place of the one before with the chance that is due to it
        const TaleRow& t = rows[i]; if ((pressing && t.weight < 95) || !May(w, t, moment)) continue; const bool told = w.Told_(t.slot);
        const fl k = t.weight * (told ? 0.12f : 1); sum += k; if (w.Rnd() * sum < k) best = i;
    }
    just_ = -1; size_ = 0; return best;
}
void Fill(const World& w, const char* text, int slot, bool zh, char* out, int size) {
    int n = 0; auto add = [&](const char* s) { while (*s && n < size - 1) out[n++] = *s++; };
    while (*text && n < size - 1) {
        if (*text != '{') { out[n++] = *text++; continue; }
        const char* e = text; while (*e && *e != '}') ++e; const int l = static_cast<int>(e - text - 1); char b[12]; auto is = [&](const char* k) { return static_cast<int>(std::strlen(k)) == l && !std::strncmp(text + 1, k, l); };
        const uint32_t d = Dice(w.s.seed + 77, slot); const int day = slot >= 1024 ? slot / 1024 - 1 : w.s.day;      // a letter that comes again is known by its day, and speaks of what was so then
        auto mine = [&] { int f = static_cast<int>(d % kFishCount); for (int i = 0; i < kFishCount && !(w.s.first[f] && w.s.first[f] <= day + 1 && kFish[f].rare != kLegend); ++i) f = (f + 1) % kFishCount; return f; };      // one out of the log
        if (is("fish")) { int f = d % kFishCount; for (int i = 0; i < kFishCount && !(w.s.count[f] && kFish[f].rare != kLegend); ++i) f = (f + 1) % kFishCount; add(FishName(f, zh)); }
        else if (is("mine")) add(FishName(mine(), zh)); else if (is("when") || is("ago")) { const int first = std::max(1, static_cast<int>(w.s.first[mine()])); std::snprintf(b, sizeof b, "%d", is("when") ? first : std::max(0, day + 1 - first)); add(b); }
        else if (is("far")) add(WaterName(kPlaces + static_cast<int>((d >> 6) % static_cast<uint32_t>(kWaterCount - kPlaces)), zh));
        else if (is("place")) add(WaterName(w.Now(), zh)); else if (is("name")) add(zh ? kNameZh[d & 15] : kNameEn[d & 15]);
        else { std::snprintf(b, sizeof b, "%d", is("day") ? w.s.day + 1 : is("kinds") ? w.Kinds() : is("empty") ? w.s.empty : is("empties") ? w.s.empties : is("landed") ? static_cast<int>(w.s.landed) : 0); add(b); }
        text = *e ? e + 1 : e;
    }
    while (n > 0 && n == size - 1 && (out[n - 1] & 0xc0) == 0x80) --n;      // never half a character
    if (n > 0 && n >= size - 2 && (out[n - 1] & 0xc0) == 0xc0) --n;
    out[n] = 0;
}
}  // namespace games::tide
