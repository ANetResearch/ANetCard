// Hands against fish, by the thousand: how many are landed, how long it takes, in which of the four ways they are lost (src/angler/fight.h, docs/fight.md).
//   fights [n]                 the table
//   fights order [n]           whether two fights of one species have the same order of parts
//   fights one <steady> <dash> <weave> <dive> <nerve> <force> <strength> <metres> <hand> <seed>     one fight, told line by line
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../src/angler/hand.h"
using namespace games::tide;
constexpr fl kStep1 = 1 / 60.0f;
using Hand1 = BoutHand;
static const char* const kName[] = {"human", "holds on", "by feel", "hammers", "does nothing", "keeps time"};
static const int kOrder[] = {hHuman, hFeel, hHammer, hHold, hIdle, hBeat};
struct Case { const char* name; Temper t; fl force, strength, line; int only; bool quick; };
static const Case kCases[] = {
    {"anchovy: rhythm only", {8, 2, 2, 2, 1}, 1, 6, 14, boRhythm, false}, {"mackerel: hammer only", {4, 9, 4, 5, 4}, 1.3f, 6, 15, boHammer, false}, {"puffer: hold only", {7, 2, 5, 3, 2}, 1.3f, 6, 14, boHold, false}, {"flounder: give only", {7, 1, 3, 7, 2}, 1.3f, 6, 15, boGive, false},
    {"early, mixed", {7, 3, 3, 3, 2}, 2, 3, 18, -1, false}, {"bass", {4, 6, 4, 3, 5}, 6, 6, 26, -1, false}, {"conger", {5, 2, 6, 7, 3}, 7, 7, 26, -1, true}, {"pike", {3, 8, 5, 3, 6}, 9, 9, 30, -1, true}, {"tuna", {4, 8, 4, 8, 4}, 15, 13, 40, -1, true}, {"marlin", {2, 9, 7, 6, 8}, 19, 16, 45, -1, true}};
int main(int argc, char** v) {
    if (argc > 11 && !std::strcmp(v[1], "one")) {
        Temper t{uint8_t(atoi(v[2])), uint8_t(atoi(v[3])), uint8_t(atoi(v[4])), uint8_t(atoi(v[5])), uint8_t(atoi(v[6]))}; Bout b; b.Begin(t, atof(v[7]), atof(v[8]), atof(v[9]), 0.8f, Tackle{}, atoi(v[11])); Hand1 h(atoi(v[10]), atoi(v[11])); fl at = 0; int part = 0; static const char* nm[] = {"rhythm", "hammer", "hold", "give"};
        while (!b.Over() && at < 200) { Bout::Say q; int n; while (b.Next(&q, &n)) h.Hear(q, n); const Press p = h.Step(b, kStep1); b.Step(p, kStep1); at += kStep1; if (b.Parts() != part) part = b.Parts(), std::printf("%5.1f s  %-7s line %.0f pull %.2f fresh %.2f heat %.2f\n", at, nm[b.Now()], b.Line(), b.Pull(), b.Fresh(), b.Heat()); }
        std::printf("%5.1f s  end %d in %s\n", at, b.Over(), nm[b.Fault()]); return 0;
    }
    if (argc > 1 && !std::strcmp(v[1], "order")) {
        const int n = argc > 2 ? atoi(v[2]) : 20; for (const Case& c : kCases) { if (c.only >= 0) continue; Orders past; std::map<std::string, int> seen; for (int i = 0; i < n; ++i) { Bout b; b.Begin(c.t, c.force, c.strength, c.line, 0.8f, Tackle{}, 9000 + i * 7, -1, c.quick, &past, 1); Hand1 h(hHuman, 77 + i); std::string o; int part = 0; for (fl at = 0; !b.Over() && at < 200; at += kStep1) { Bout::Say q; int k; while (b.Next(&q, &k)) h.Hear(q, k); b.Step(h.Step(b, kStep1), kStep1); if (b.Parts() != part) part = b.Parts(), o += "RHOG"[b.Now()]; } ++seen[o]; } int most = 0; std::string which; for (auto& [o, k] : seen) if (k > most) most = k, which = o; std::printf("%-22s %d fights, %zu orders, the commonest %d times (%s)\n", c.name, n, seen.size(), most, which.c_str()); } return 0;
    }
    if (argc > 1 && !std::strcmp(v[1], "ways")) {      // each way alone, against fish of growing strength: mistakes in ten seconds, and what of ten fights is lost
        const int n = 200; static const char* nm[] = {"rhythm", "hammer", "hold", "give"}; for (int way = 0; way < kBouts; ++way) for (int who : {hHuman, hFeel, hHammer}) { std::printf("%-7s %-8s", nm[way], kName[who]); for (fl force : {1.0f, 2.0f, 4.0f, 7.0f, 11.0f, 16.0f}) { fl wrongs = 0, secs = 0; int lost = 0; for (int i = 0; i < n; ++i) { Temper t{5, 5, 5, 5, 0}; Bout b; b.Begin(t, force, std::max(3.0f, force), 20 + force, 0.8f, Tackle{1, force > 6 ? 6.5f : 5.8f}, 5 + i * 31, way, force > 6); Hand1 h(who, 1000 + i * 17); fl at = 0; for (; !b.Over() && at < 100; at += kStep1) { Bout::Say q; int k; while (b.Next(&q, &k)) h.Hear(q, k); b.Step(h.Step(b, kStep1), kStep1); } wrongs += b.Wrongs(); secs += at; lost += b.Over() != Bout::eLanded; } std::printf("  %4.1f %3d%% %3.0fs", wrongs / secs * 10, lost * 100 / n, secs / n); } std::printf("\n"); } return 0;
    }
    const int n = argc > 1 ? atoi(v[1]) : 300;
    for (const Case& c : kCases) { std::printf("%-22s", c.name); for (int who : kOrder) {
        fl wrongs = 0; int by[kBouts] = {}; int won = 0, lost[kBouts] = {}, end[8] = {}; std::vector<fl> times; for (int i = 0; i < n; ++i) { Bout b; b.Begin(c.t, c.force, c.strength, c.line, c.only >= 0 ? 1 : 0.8f, Tackle{}, 5 + i * 31, c.only, c.quick); Hand1 h(who, 1000 + i * 17); fl at = 0; for (int was = 0; !b.Over() && at < 240; at += kStep1) { Bout::Say q; int k; while (b.Next(&q, &k)) h.Hear(q, k); const Bout1 in = b.Now(); b.Step(h.Step(b, kStep1), kStep1); by[in] += b.Wrongs() - was; was = b.Wrongs(); } wrongs += b.Wrongs(); ++end[b.Over()]; if (b.Over() == Bout::eLanded) ++won, times.push_back(at); else if (b.Over()) ++lost[b.Fault()]; }
        std::sort(times.begin(), times.end()); if (who == hHuman) std::printf(" human %3d%%  %4.0f s (90%%: %3.0f)  lost in R%d H%d O%d G%d  mistakes %.1f: R%d H%d O%d G%d  by cut %d heat %d slack %d empty %d off %d bird %d open %d |", won * 100 / n, times.empty() ? 0 : times[times.size() / 2], times.empty() ? 0 : times[times.size() * 9 / 10], lost[0] * 100 / n, lost[1] * 100 / n, lost[2] * 100 / n, lost[3] * 100 / n, wrongs / n, R(by[0] * 100 / std::max(1.0f, wrongs)), R(by[1] * 100 / std::max(1.0f, wrongs)), R(by[2] * 100 / std::max(1.0f, wrongs)), R(by[3] * 100 / std::max(1.0f, wrongs)), end[2] * 100 / n, end[3] * 100 / n, end[4] * 100 / n, end[5] * 100 / n, end[6] * 100 / n, end[7] * 100 / n, end[0] * 100 / n); else std::printf(" %s %d%%", kName[who], won * 100 / n); }
        std::printf("\n"); }
}
