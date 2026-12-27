// The memory of the card on a computer: g++ -std=c++20 -g -fsanitize=address,undefined tools/mind/test.cc firmware/main/mind_core.cc <monocypher.c> …; tools/mind/test.sh
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <random>
#include <sys/stat.h>
#include <unistd.h>
#include "../../firmware/main/mind_core.h"
using namespace mind;
static std::mt19937 rng(7);
static void Rand(uint8_t* p, size_t n) { while (n--) *p++ = rng(); }
static int bad = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++bad; } } while (0)
static Memory M(Kind k, const char* t, const char* w = "", Sens s = Sens::kOpen, uint32_t at = 1766700000) { Memory m{}; m.kind = k; m.sens = s; m.at = at; std::snprintf(m.text, sizeof m.text, "%s", t); std::snprintf(m.why, sizeof m.why, "%s", w); std::snprintf(m.source, sizeof m.source, "test"); return m; }
static std::vector<std::string> All(Vault& v) { std::vector<std::string> r; v.Each([](const Memory& m, void* a) { static_cast<std::vector<std::string>*>(a)->push_back(m.text); return true; }, &r); return r; }
int main(int, char** argv) {
    const std::string dir = argv[1], p = dir + "/mind.log"; uint8_t key[32], other[32]; Rand(key, 32); Rand(other, 32);
    unlink(p.c_str());
    Vault v; CHECK(v.Open(p.c_str(), key, Rand));
    using A = Vault::Added;
    auto a = M(Kind::kChoice, "屏幕固定在上方，不再移动", "移动屏幕会让外壳和排线全部重做"); CHECK(v.Add(&a) == A::kNew);
    auto b = M(Kind::kLike, "喜欢克制的文案，不用感叹号"); CHECK(v.Add(&b) == A::kNew);
    auto c = M(Kind::kPerson, "女儿在学钢琴，每周三上课", "", Sens::kPrivate); CHECK(v.Add(&c) == A::kNew);
    auto s = M(Kind::kFact, "The board has four layers and is made at JLC", "", Sens::kOpen); CHECK(v.Add(&s) == A::kNew);
    auto same = M(Kind::kLike, "喜欢克制的文案，不用感叹号。"); CHECK(v.Add(&same) == A::kSame);
    auto better = M(Kind::kPerson, "女儿在学钢琴，每周五上课"); CHECK(v.Add(&better) == A::kBetter); CHECK(better.replaces == c.id); CHECK(better.sens == Sens::kPrivate);
    CHECK(v.GetStats().living == 4);
    // One number or one denial makes another statement, however long the sentence is.
    {
        const std::string q = dir + "/turn.log"; unlink(q.c_str()); Vault w; CHECK(w.Open(q.c_str(), key, Rand));
        const char* const kPairs[][2] = {{"The frame of the lamp in the hall is held by 4 brass screws and one long bolt", "The frame of the lamp in the hall is held by 5 brass screws and one long bolt"},
            {"每周例会定在下午3点，在三楼的小会议室，全组都参加，会前把材料发到群里", "每周例会定在下午4点，在三楼的小会议室，全组都参加，会前把材料发到群里"},
            {"妈妈的药改成早上三片，饭后半小时吃，和降压药分开，瓶子放在厨房的蓝盒子里", "妈妈的药改成早上两片，饭后半小时吃，和降压药分开，瓶子放在厨房的蓝盒子里"},
            {"老周同意我们把展台搬到东门旁边的空地上，时间照旧，电费由展会承担，桌椅自带", "老周不同意我们把展台搬到东门旁边的空地上，时间照旧，电费由展会承担，桌椅自带"},
            {"Anna does want the orange chairs from the old office moved to the new studio in spring", "Anna doesn't want the orange chairs from the old office moved to the new studio in spring"}};
        for (const auto& k : kPairs) {
            auto one = M(Kind::kFact, k[0]), two = M(Kind::kFact, k[1]), again = M(Kind::kFact, k[1]);
            CHECK(w.Add(&one) == A::kNew); CHECK(w.Add(&two) == A::kBetter); CHECK(two.replaces == one.id); CHECK(w.Add(&again) == A::kSame);
        }
        w.Close(); unlink(q.c_str());
    }
    Memory out[5]; int n = v.Find("屏幕能不能往下移动一点？", Sens::kOpen, out, 5); CHECK(n >= 1 && out[0].id == a.id);
    n = v.Find("女儿的钢琴课是哪天", Sens::kOpen, out, 5); CHECK(n == 0);
    n = v.Find("女儿的钢琴课是哪天", Sens::kPrivate, out, 5); CHECK(n == 1 && std::strstr(out[0].text, "周五"));
    n = v.Find("How many layers does the board have?", Sens::kOpen, out, 5); CHECK(n >= 1 && out[0].id == s.id);
    CHECK(v.Forget(b.id)); CHECK(!v.Forget(b.id)); CHECK(!v.Forget(9999)); CHECK(v.GetStats().living == 3);
    auto before = All(v); v.Close();
    CHECK(!v.Open(p.c_str(), other, Rand));                            // another key does not open it, and does not harm it
    CHECK(v.Open(p.c_str(), key, Rand)); CHECK(All(v) == before); CHECK(v.GetStats().living == 3);
    CHECK(v.Tidy()); CHECK(All(v) == before); CHECK(v.GetStats().gone == 0);
    // the words must not be in the file
    { FILE* f = std::fopen(p.c_str(), "rb"); std::string t(100000, 0); t.resize(std::fread(t.data(), 1, t.size(), f)); std::fclose(f); CHECK(t.find("屏幕") == t.npos && t.find("board") == t.npos); }
    // a loss of power at every byte of the last record
    struct stat st; stat(p.c_str(), &st); const long whole = st.st_size; auto last = M(Kind::kEvent, "今天把四条线都开工了"); CHECK(v.Add(&last) == A::kNew); stat(p.c_str(), &st); const long after = st.st_size; v.Close();
    { FILE* f = std::fopen(p.c_str(), "rb"); std::string t(after, 0); CHECK(std::fread(t.data(), 1, after, f) == size_t(after)); std::fclose(f);
      const std::string q = dir + "/cut.log";
      for (long cut = whole; cut < after; ++cut) { FILE* g = std::fopen(q.c_str(), "wb"); std::fwrite(t.data(), 1, cut, g); std::fclose(g); Vault w; CHECK(w.Open(q.c_str(), key, Rand)); CHECK(w.GetStats().living == 3); auto x = M(Kind::kWords, "再来一回"); CHECK(w.Add(&x) == A::kNew); w.Close(); }
      // a changed byte anywhere is noticed
      for (int i = 0; i < 300; ++i) { std::string u = t; u[32 + rng() % (after - 32)] ^= 1 << rng() % 8; FILE* g = std::fopen(q.c_str(), "wb"); std::fwrite(u.data(), 1, u.size(), g); std::fclose(g); const std::string cut = dir + "/cut.cut"; unlink(cut.c_str()); Vault w; if (w.Open(q.c_str(), key, Rand)) { struct stat cs; CHECK(w.GetStats().living == 3 || (!stat(cut.c_str(), &cs) && cs.st_size > 100)); w.Close(); } }
      // two records exchanged
    }
    // many, with random changes against a model
    unlink(p.c_str()); CHECK(v.Open(p.c_str(), key, Rand)); std::vector<std::pair<uint32_t, std::string>> model;
    for (int i = 0; i < 1400; ++i) { char t[200]; std::snprintf(t, sizeof t, "%u %u %u %u", unsigned(rng()), unsigned(rng()), unsigned(rng()), unsigned(rng())); auto m = M(Kind(rng() % 9), t); const auto r = v.Add(&m); CHECK(r == A::kNew); model.push_back({m.id, t}); if (rng() % 5 == 0) { const size_t k = rng() % model.size(); CHECK(v.Forget(model[k].first)); model.erase(model.begin() + k); } if (i == 1000) { CHECK(v.Tidy()); std::vector<uint32_t> ids; v.Each([](const Memory& m, void* a) { static_cast<std::vector<uint32_t>*>(a)->push_back(m.id); return true; }, &ids); CHECK(ids.size() == model.size()); for (size_t k = 0; k < ids.size(); ++k) CHECK(model[k].first == ids[k]); } }
    auto all = All(v); CHECK(all.size() == model.size()); for (size_t i = 0; i < all.size() && i < model.size(); ++i) CHECK(all[i] == model[i].second);
    std::printf("%zu living, %u bytes\n", all.size(), v.GetStats().bytes);
    { auto t = M(Kind::kThread, "外壳的公差还没有量"); std::snprintf(t.topic, sizeof t.topic, "%s", "示例外壳项目"); CHECK(v.Add(&t) == A::kNew); Memory g; CHECK(v.Get(t.id, &g) && !std::strcmp(g.topic, "示例外壳项目") && g.kind == Kind::kThread); Memory h; CHECK(v.At(g.place, &h) && h.id == t.id && !std::strcmp(h.text, t.text)); CHECK(!v.At(g.place + 1, &h)); CHECK(v.Forget(t.id)); CHECK(!v.At(g.place, &h)); }
    char code[kCodeChars]; uint8_t back[32]; KeyToCode(key, code); CHECK(std::strlen(code) == kCodeChars - 1); CHECK(CodeToKey(code, back) && !std::memcmp(key, back, 32)); std::printf("code %.9s…\n", code); code[7] = code[7] == 'A' ? 'B' : 'A'; int hit = CodeToKey(code, back); (void)hit;
    CHECK(Alike("喜欢喝咖啡", "喜欢喝茶") < 62);
    std::string longt(900, 'x'); longt = "很长" + longt; auto l = M(Kind::kFact, ""); std::snprintf(l.text, sizeof l.text, "%s", longt.c_str()); CHECK(v.Add(&l) == A::kNew);
    v.Close(); std::printf(bad ? "%d failed\n" : "all good\n", bad); return bad != 0;
}
