// The pocket edition of "Tidings" (edition.h): the frame round its pages, and the two pages that only it has: the quay, from which one goes to fish or to sleep, and the log of
// the old pier. What happens on the water, what was caught, the lamp and the end of a day are the pages of the full edition.
#include "edition.h"
#if TIDE_POCKET
#include "games/portrait.h"
#include "games/pocket.h"

#include <cstdio>
#include <cstdlib>
#include <new>

#include "app.h"
#include "pocket_test.h"
#include "tale.h"

namespace games {
namespace tide {
PocketRoom pocket_room;
unsigned* PocketSmall() { PocketRoom& r = pocket_room; if (r.soiled) { if (r.wait) r.wait(); std::memset(r.small, 0, kSmallW * kSmallH * 4); r.soiled = false; } return r.small; }
namespace {
int Living(int* list, int most) { int n = 0; for (int i = 0; i < kFishCount && n < most; ++i) if (kFish[i].where >> kPier & 1) list[n++] = i; return n; }

// ---- the quay ----
class Quay final : public Page {
public:
    explicit Quay(App& a) : Page(a) {}
    void Enter() override {
        World& w = g.w; t_ = 0; w.s.place = 0; seen_ = -1; g.Tune(w.s.minute < 9 * 60 ? 0 : w.s.minute < 16 * 60 ? 1 : w.s.minute < 20 * 60 ? 2 : 3); at_ = Late() ? kSleep : kFish_; if (g.before == pgBook) { at_ = kLog; return; }
        if (w.s.hold_n) { const int n = w.s.hold_n, pay = w.SellAll(); char b[60]; std::snprintf(b, sizeof b, g.zh ? "%d 条，%d 枚邮票" : "%d fish, %d stamps", n, pay); g.Toast(g.T("Xiaohong takes them", "小红把鱼收走了"), b, 3); }
        if (g.before == pgSea) g.Sound("home"), g.Save();
    }
    void Step(const Keys& k) override {
        World& w = g.w; t_ += kDt; if (seen_ != w.s.minute / 4) seen_ = w.s.minute / 4, air_ = AirAt(w.s.minute, w.SkyNow(), kPier); g.Hiss(300, 0.012f + 0.008f * std::sin(g.t * 0.8f), 1);
        if (k.up || k.down) at_ = (at_ + (k.down ? 1 : kItems - 1)) % kItems, g.Sound("tick"); if (no_ > 0) no_ -= kDt; if (!k.a || t_ < 0.3f) return;
        switch (at_) {
            case kFish_: if (Late()) { No(); return; } w.s.day_cast |= 0; g.Sound("page"); g.Feel(fPage); g.Go(pgSea); break;
            case kLog: g.Sound("page"); g.Go(pgBook); break;
            case kSleep: g.Sound("page"); g.Go(pgNight); break;
            default: No(); g.Toast(g.T("The charts have not come", "海图还没有送到"), g.T("Only the old pier for now", "目前只有老码头")); break;
        }
    }
    void Draw(Pen& p) override {
        const World& w = g.w; const fl t = g.t; const int surf = 66; char b[40]; const bool zh = g.zh; Heaven(p, air_, surf, t, w.Moon(), w.s.minute); Backdrop(p, air_, kPier, 0, surf, t); for (int y = surf; y < 86; ++y) p.Rect(0, y, 160, 1, Tint(air_.sea, air_.deep, (y - surf) / 60.0f)); Skin(p, air_, kPier, 0, surf, t); Bank(p, air_, kPier, 0, surf);
        Face f; f.pose = Pose::kSit; f.leg = R(std::sin(t * 1.4f)); f.eyes = std::fmod(t, 3.3f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.mouth = Mouth::kSmile; f.look[0] = 1; Cole(p, 30, surf - 10, f); Cat(p, 12, surf - 10, t, 1); Weather(p, air_, t, w.SkyNow() == kStormy ? 4 : 1, surf);
        Letters(p, zh ? "海上来信" : "Tidings", 6, 24, 2, {kCardWhite, kCardInk, 1, Align::kLeft});
        const char *en[kItems] = {"Fish", "Log", "Sleep", "Chart"}, *z[kItems] = {"钓鱼", "图鉴", "睡到明天", "海图"}; const int x = 100, y = 17; Panel(p, x, y, 56, 4 * 14 + 4); for (int i = 0; i < kItems; ++i) { const bool on = i == at_, can = i == kFish_ ? !Late() : i != kChart; const int v = y + 13 + i * 14; if (on) p.Rect(x + 2, v - 11, 52, 14, kBerryC); Say(p, zh ? z[i] : en[i], x + 6 + (on && no_ > 0 ? R(std::sin(no_ * 60)) : 0), v, can ? kCardWhite : kDim); if (i == kLog) { std::snprintf(b, sizeof b, "%d", w.Kinds()); Tiny(p, b, x + 52 - TinyWidth(b), v - 7, on ? kCardWhite : kHoneyC); } }
        std::snprintf(b, sizeof b, "%d:%02d", w.s.minute % 1440 / 60, w.s.minute % 60 / 10 * 10); const int cx = 157 - TinyWidth(b); Tiny(p, b, cx, 4, kCardWhite, kCardInk); SkySign(p, w.SkyNow(), w.Moon(), air_.dark > 0.5f, cx - 14, 2); std::snprintf(b, sizeof b, zh ? "%s，第 %d 天" : "%s, day %d", SeasonName(w.SeasonNow(), zh), w.s.day + 1); Say(p, b, 6, 82, kPale, Align::kLeft, 1); if (t_ < 6 && g.before != pgSea) Say(p, g.T("pocket", "口袋版"), 56, 40, kWarm, Align::kLeft, 1);
        Money(p, w.s.stamps, 154, 77, kCardWhite, kCardInk);
    }
    Keys Play() override { Keys k; if (t_ > 0.8f && static_cast<int>(t_ * 60) % 24 == 0) { const int to = Late() || g.w.s.minute > kNightFall ? kSleep : kFish_; if (at_ != to) k.down = true; else k.a = true; } return k; }
private:
    enum Item : uint8_t { kFish_, kLog, kSleep, kChart, kItems };
    bool Late() const { return g.w.s.minute >= kDayEnd - 30; }
    void No() { g.Sound("nope"); g.Feel(fPeck); no_ = 0.3f; }
    fl t_ = 0, no_ = 0; int at_ = 0, seen_ = -1; Air air_;
};

// ---- the log: one animal on each leaf ----
class Leaf final : public Page {
public:
    explicit Leaf(App& a) : Page(a) {}
    void Enter() override { n_ = Living(list_, kMost); if (g.got.fish >= 0 && g.before == pgSea) for (int i = 0; i < n_; ++i) if (list_[i] == g.got.fish) at_ = i; at_ = std::clamp(at_, 0, n_ - 1); back_ = g.arg ? pgSea : pgHarbour; t_ = 0; new_ = true; g.Tune(-1); }
    void Step(const Keys& k) override {
        t_ += kDt; const int d = k.right ? 1 : k.left ? -1 : k.down ? 10 : k.up ? -10 : 0; if (d) at_ = (at_ + d % n_ + n_) % n_, new_ = true, g.Sound("page"); if ((k.b || k.select || k.a) && t_ > 0.2f) g.Sound("tick"), g.Go(back_);
    }
    bool New() { const bool n = new_; new_ = false; return n; }
    void Draw(Pen& p) override {
        const World& w = g.w; const bool zh = g.zh; char b[64], c[24]; const int i = list_[at_]; const Species& s = kFish[i]; const bool known = w.s.count[i] > 0;
        p.Rect(0, 0, 160, 86, kPaper); for (int x = 0; x < 160; x += 4) p.Rect(x, 0, 2, 1, 0xd9cbb4), p.Rect(x, 85, 2, 1, 0xd9cbb4);
        std::snprintf(b, sizeof b, "%s", WaterName(kPier, zh)); Say(p, b, 6, 13, kFaint); std::snprintf(b, sizeof b, "%d/%d", w.Kinds(), n_); Tiny(p, b, 154 - TinyWidth(b), 5, kFaint);
        Dress d; d.plate = known; d.shade = !known; d.edge = known; d.veil = 0xcfc1ac; d.t = 0.4f; d.swim = 0.35f; int n = std::clamp(PixelsFor(s.to * 0.8f, 200) * 6 / 5, 34, 110); while (n > 24 && FishHeight(i, n) > 32) n -= 4; DrawFish(p, i, 80, 30, n, d);
        if (known) { const char* name = FishName(i, zh); Centi(c, sizeof c, w.s.best[i], zh); const bool wide = LettersWidth(name) + LettersWidth(c) > 134; Say(p, name, 6, 58, kPaperInk); if (!wide) Say(p, c, 142, 58, kPaperInk, Align::kRight); Medal(p, w.Rank(i, w.s.best[i]), 147, 50); std::snprintf(b, sizeof b, "%d", w.s.count[i]); Tiny(p, b, 154 - TinyWidth(b), 14, kFaint); SayWrap(p, FishLine(i, zh), 6, 70, 150, 2, kFaint, 0, 11); }
        else {      // what one may know before one has seen it: when it is there, and what it takes
            Say(p, s.rare == kLegend ? g.T("In no book", "书里没有") : g.T("Not met yet", "还没见过"), 6, 58, kPaperInk); static constexpr const char *en[4] = {"dawn", "day", "dusk", "night"}, *z[4] = {"清晨", "白天", "黄昏", "夜里"}; b[0] = 0; for (int k = 0; k < 4; ++k) if (s.hours >> k & 1) { if (b[0]) std::strcat(b, zh ? "、" : ", "); std::strcat(b, zh ? z[k] : en[k]); } if (s.rare != kLegend) { Say(p, s.hours == hAny ? g.T("at any hour", "任何时候") : b, 6, 71, kFaint); BaitSign(p, s.bait, 144, 62); }
        }
        for (int k = 0; k < 2; ++k) for (int j = 0; j < 4; ++j) p.Rect(k ? 155 - j : 4 + j, 30 - j, 1, 2 * j + 1, kBerryC);
    }
    Keys Play() override { Keys k; k.b = t_ > 1; return k; }
private:
    static constexpr int kMost = 72; int list_[kMost] = {}, n_ = 0, at_ = 0; PageId back_ = pgHarbour; fl t_ = 0; bool new_ = true;
};

class PocketGame final : public Pocket {
public:
    ~PocketGame() override { for (auto& q : pages_) q.reset(); ForgetFinds(); delete[] kFish.odd; kFish.odd = nullptr; pocket_room = {}; }
    PocketGame(uint32_t seed, void* frame) : frame_(static_cast<uint32_t*>(frame)), p_(kViewW, kViewH, frame_ + kPocketFrame / 8), app_(seed) { app_.lamps = lamps;  static_assert(kViewW * kViewH * 2 >= kSmallW * kSmallH * 4 && 2 * kViewW * kViewH * 2 <= kPocketFrame / 2); }
    void Run(num dt, HandSource& hands, Sink& out) override {
        app_.out = &out; if (over_) return; if (paused_) { const Hands h = hands.Next(); if (h.a && !was_a_) paused_ = false, now_ = true, out.Sound("tick", 0); if (h.b && !was_b_) over_ = true; was_a_ = h.a; was_b_ = h.b; return; }
        for (rest_ = std::min<fl>(0.16f, rest_ + static_cast<fl>(dt)); rest_ >= kDt; rest_ -= kDt) { const Hands h = hands.Next(); was_a_ = h.a; was_b_ = h.b; Step(h); if (paused_) break; }
    }
    Pen& Draw() override {
        if (pocket_room.anew) now_ = true;
        if (app_.Strange()) { app_.DrawStrange(p_); return p_; }
        if (paused_) { if (!now_) return p_; now_ = false; Page_(app_.page).Draw(p_); Dim(p_, 110); DrawPaused(p_, app_.T("Paused", "暂停"), {app_.T("Leave", "离开"), app_.T("Go on", "继续"), false, false}, 1000); return p_; }
        now_ = false; Page_(app_.page).Draw(p_); if (app_.page != pgSea && app_.page != pgTale) pocket_room.anew = true;      // the sheet belongs to the sea alone
        if (app_.shake_x || app_.shake_y) Move(p_, app_.shake_x, app_.shake_y); const fl dark = close_ > 0 ? 1 - close_ / kFade : open_ > 0 ? open_ / kFade : 0; if (dark > 0.02f) Dim(p_, R((1 - dark) * 256)); faded_ = dark > 0;
        if (app_.page == pgSea || app_.page == pgHarbour) app_.radio.Draw(app_, p_, app_.busy); told_ = app_.Telling(); app_.DrawToast(p_); return p_;
    }
    bool Fresh() override { return paused_ ? now_ || pocket_room.anew : app_.page != pgBook || Complete() || now_ || static_cast<Leaf&>(Page_(pgBook)).New() || close_ > 0 || open_ > 0 || faded_ || told_ || app_.Telling(); }
    int Score() const override { return app_.w.Kinds(); }
    bool Over() const override { return over_; }
    void Rest(Sink& out) override { app_.out = &out; app_.Save(); out.Hold(0, 0, 0); }
    Player* Auto() override { app_.automatic = true; return &nobody_; }
    void Anew() override { pocket_room.anew = pocket_room.soiled = true; ++pocket_room.wiped; now_ = true; }
    int Changed(Rows* runs) override {
        PocketRoom& r = pocket_room; if (r.wait) r.wait(); r.soiled = true; auto* to = reinterpret_cast<uint32_t*>(r.small); const uint32_t* s = p_.data; int n = 0, last = -99;
        for (int y = 0; y < kViewH; ++y) {
            uint32_t sum = 0x9e3779b9, all = 0; bool face = false;      // of what the row looks like on the panel; two pixels at a time. In the first sum a change of red can be undone by the blue of the next pixel, in the second it cannot
            for (int x = 0; x < kViewW / 2; ++x, s += 2) { const uint32_t a = s[0], b = s[1]; face |= IsFace(a) | IsFace(b); uint32_t v = (a >> 8 & 0xf800) | (a >> 5 & 0x07e0) | (a >> 3 & 0x001f) | (b << 8 & 0xf8000000) | (b << 11 & 0x07e00000) | (b << 13 & 0x001f0000); if (face) v = Keyed(a, v & 0xffff) | Keyed(b, v >> 16) << 16; *to++ = v; sum = ((sum << 5 | sum >> 27) ^ v) * 0x9e3779b1u; all += v; }
            sum = (sum ^ sum >> 16) * 0xc2b2ae35u ^ all;
            if (face) sum ^= static_cast<uint32_t>(face_at.who * 7 + face_at.x * 131 + face_at.y * 65537 + 1);
            if (sum == sent_[y] && !all_) continue; sent_[y] = sum;
            if (n && (y - last <= kGap || n == kMostRuns)) runs[n - 1].n = static_cast<uint8_t>(y - runs[n - 1].from + 1); else runs[n++] = {static_cast<uint8_t>(y), 1}; last = y;
        }
        all_ = false; shown_ = face_at; return n;
    }
    bool Faced(int y, int half, uint16_t* row) const override {
        const uint16_t* s = Copy(y); int from = 0; while (from < kViewW && s[from] != kKey) ++from; if (from == kViewW) return false; for (int x = 0; x < kViewW; ++x) row[2 * x] = row[2 * x + 1] = s[x]; return FaceOver(shown_, 2 * y + half, s, kViewW, kKey, row);
    }
    const uint16_t* Copy(int y) const override { return reinterpret_cast<const uint16_t*>(pocket_room.small) + y * kViewW; }
    void Forget() override { all_ = true; }
    void Wait(void (*until_sent)()) override { pocket_room.wait = until_sent; }
    void Keep(Sink& out) override { app_.out = &out; app_.Save(); }
    void Counts(int* landed, int* lost) const override { *landed = static_cast<int>(app_.w.s.landed); *lost = static_cast<int>(app_.w.s.lost); }
    bool GoTo(const char* word) override {
        if (!app_.automatic || !begun_ || !Complete()) return false; World& w = app_.w; Saved& s = w.s; const auto is = [&](const char* p) { return !std::strncmp(word, p, std::strlen(p)); };
        s.boat = kMostBoat; s.rod = s.line = s.reel = kLevels - 1; s.crate = 3; s.lantern = 1; s.baits = 63; s.works = 9; s.stamps = std::max<uint32_t>(s.stamps, 5000); s.minute = 10 * 60; s.place = 0; for (int i = 0; i < kFishCount; i += 3) if (!s.count[i] && kFish[i].rare != kLegend) s.count[i] = 1, s.first[i] = 1, s.best[i] = static_cast<uint16_t>(kFish[i].to * 7);
        if (!s.pets[5].mm10) { s.tanks = kMostTanks; int k = 0; for (int i = 3; i < kFishCount && k < kMostPets; i += 5) if (kFish[i].rare < kLegend && kFish[i].to < 150) s.pets[k] = {static_cast<uint16_t>(i), static_cast<uint16_t>(w.SizeOf(i, 0.6f)), static_cast<uint8_t>(k / kPerTank), 1}, ++k; }
        while (s.hold_n < 16) w.Store(5 + s.hold_n * 7, w.SizeOf(5 + s.hold_n * 7, 0.6f)); w.Check(); for (Told t; w.News(&t);) {} app_.TakeLamp(); stay_ = true; const char* n = word + std::strcspn(word, "0123456789"); const int k = std::atoi(n);
        if (is("water")) stay_ = false, s.place = static_cast<uint8_t>(std::clamp(k, 0, kPlaces - 1)), app_.Go(pgSea); else if (is("harbour")) app_.Go(pgHarbour); else if (is("stall")) app_.Go(pgStall); else if (is("shop")) app_.Go(pgShop); else if (is("chart")) app_.Go(pgChart); else if (is("book")) app_.Go(pgBook, k ? k * 4 - 2 : 0);
        else if (is("tanks")) app_.Go(pgTanks); else if (is("evening")) s.minute = 18 * 60, app_.Go(pgEvening); else if (is("mail")) { if (!s.mail_n) for (int i = 0, m = 0; i < TaleCount() && m < 5; ++i) if (TaleAt(i).moment == mPost) w.Post(i, false), ++m; app_.Go(pgMail); }
        else if (is("globe")) s.boat = 5, s.routes = kRoutes - 1, app_.Go(pgGlobe); else if (is("far")) stay_ = false, s.base = s.place = static_cast<uint8_t>(std::clamp(k, static_cast<int>(kPlaces), kWaterCount - 1)), app_.Go(pgSea); else if (is("abroad")) s.base = s.place = static_cast<uint8_t>(std::clamp(k, static_cast<int>(kPlaces), kWaterCount - 1)), app_.Go(pgHarbour);
        else if (is("fight")) stay_ = false, app_.fight_test = k, app_.Go(pgSea); else if (is("tale")) app_.tale = {std::clamp(k, 0, TaleCount() - 1), pgHarbour, 0, -1, -1, false}, app_.Go(pgTale); else return stay_ = false; return true;
    }
    void Start() override { if (paused_) paused_ = false; else if (begun_) paused_ = true, app_.Save(), app_.out->Hold(0, 0, 0); now_ = true; }
    bool Paused() const override { return paused_; }
    const char* Where() const override { static constexpr const char* n[] = {"quay", "chart", "sea", "catch", "stall", "shop", "mail", "log", "tanks", "evening", "card", "lamp", "night", "film", "globe", "tale"}; return app_.page < 16 ? n[app_.page] : "?"; }
    void Spread() override {      // from above: row y lies at 640 y behind the middle and goes to 1280 y, so that only the last one would write over itself
        auto* to = static_cast<uint16_t*>(static_cast<void*>(frame_)); for (int y = 0; y < kViewH - 1; ++y) Row(p_, y, to + y * 640);
        uint32_t last[kViewW]; std::memcpy(last, p_.data + (kViewH - 1) * kViewW, sizeof last); { const FaceAt was = face_at; face_at.y = static_cast<int16_t>(face_at.y - (kViewH - 1)); Row(Pen(kViewW, 1, last), 0, to + (kViewH - 1) * 640); face_at = was; } Anew();
    }
    App& app() { return app_; }

private:
    struct Nobody final : Player { Hands Step() override { return {}; } } nobody_;
    // A page is made when it is wanted, and given back when one leaves it, but for those that go on where they were.
    Page& Page_(PageId i) {
        if (!pages_[i]) {
            static constexpr Page* (*make[])(App&) = {NewHarbour, NewChart, NewSea, NewCatch, NewStall, NewShop, NewMail, NewBook, NewTanks, NewEvening, nullptr, NewLamp, NewNight, nullptr, NewGlobe, NewTale};
            if (!Complete() && i == pgBook) pages_[i].reset(new Leaf(app_)); else if (!Complete() && i != pgSea && i != pgCatch && i != pgNight && i != pgLamp) pages_[i].reset(new Quay(app_)); else pages_[i].reset((i < sizeof make / sizeof *make && make[i] ? make[i] : NewHarbour)(app_));
        } return *pages_[i];
    }
    void Leave(PageId from, PageId to) { if (from != to && from != pgHarbour && from != pgSea && from != pgNight && !(from == pgTale && to == pgCatch) && !(from == pgBook && to == pgTale)) pages_[from].reset(); }
    void Step(const Hands& h) {
        Keys k; app_.Tick(h, &k); PageId to; if (app_.Strange()) { over_ |= k.b; return; } if (!app_.Ready()) return; if (!begun_) { begun_ = true; if (!Complete()) Gift(); Page_(app_.page).Enter(); }
        SetDay(app_.w.s.day);
        if (app_.LampDue() >= 0 && app_.page == pgHarbour) app_.Go(pgLamp); if (app_.page == pgHarbour && k.b && close_ <= 0 && open_ <= 0) { Start(); return; } if (app_.page == pgCatch) k.select = false;      // and there are no cards to send
        if (close_ > 0) { close_ -= kDt; k = Keys{}; if (close_ <= 0 && app_.Turned(&to)) { pocket_room.anew = true; app_.Turning(); Leave(app_.before, to); Page_(to).Enter(); open_ = kFade; } }
        else { if (open_ > 0) open_ -= kDt; if (app_.automatic && !stay_) k = Page_(app_.page).Play(); Page_(app_.page).Step(k); if (app_.Going()) close_ = kFade; }
        app_.After();
    }
    void Gift() { Saved& s = app_.w.s; s.lantern = 1; s.baits |= 1 << bWorm | 1 << bShrimp | 1 << bSpoon; }      // there is no workshop to buy them in: a lamp for the night, and three baits
    static void Move(Pen& p, int dx, int dy) { const int w = p.w, h = p.h; for (int j = 0; j < h; ++j) { const int y = dy > 0 ? h - 1 - j : j, from = std::clamp(y - dy, 0, h - 1); std::memmove(p.data + y * w + std::max(0, dx), p.data + from * w + std::max(0, -dx), (w - std::abs(dx)) * 4); } }
    static constexpr fl kFade = 0.13f; static constexpr int kGap = 4;
    // In the copy a pixel under a portrait has this colour, the darkest blue but one; one that is really so is made black.
    static constexpr uint16_t kKey = 0x0001; static uint32_t Keyed(uint32_t pixel, uint32_t v) { return IsFace(pixel) ? kKey : v == kKey ? 0u : v; }
    uint32_t sent_[kViewH] = {}; bool all_ = true; FaceAt shown_;
    uint32_t* frame_; Pen p_; App app_; std::unique_ptr<Page> pages_[pgPages]; fl rest_ = 0, close_ = 0, open_ = 0; bool stay_ = false, begun_ = false, paused_ = false, over_ = false, now_ = true, faded_ = false, told_ = false, was_a_ = true, was_b_ = true;
};
}  // namespace
App& PocketApp(Pocket& g) { return static_cast<PocketGame&>(g).app(); }
}  // namespace tide

int Pocket::FirstPage() { return tide::ContentPage(); }
void Pocket::Release() { tide::CloseContent(); }
unsigned Pocket::Content() { return tide::OpenContent() ? tide::ContentVersion() : 0; }
bool Pocket::PartAt(int i, Part* p) { const Pack::Place* w = tide::PartOf(i); if (w) *p = {w->partition, w->kind, w->at, w->room}; return w != nullptr; }
uint32_t Pocket::Key() { return tide::ProgramKey(); }
int Pocket::Largest() { return static_cast<int>(sizeof(tide::PocketGame)); }
int Pocket::Need() { return Largest() + (tide::OpenContent() && tide::Complete() ? 8192 : 4096); }      // the game, and its pages
Pocket* Pocket::Open(uint32_t seed, void* frame, void* at) {
    using namespace tide; if (!OpenContent()) return nullptr; OpenTales(); pocket_room = {static_cast<uint16_t*>(frame), reinterpret_cast<unsigned*>(static_cast<uint8_t*>(frame) + kViewW * kViewH * 2)}; pocket_room.picture = static_cast<unsigned*>(frame) + kPocketFrame / 8;      // first of all: the unknown animals are drawn while the game is made
    auto* g = at ? new (at) PocketGame(seed, frame) : new (std::nothrow) PocketGame(seed, frame); if (!g) return nullptr;
    return g;
}
bool Pocket::Sounds(const uint8_t** data, uint32_t* size) { const Pack::Block b = tide::Content("sounds"); *data = b.data; *size = b.size; return static_cast<bool>(b); }
void Pocket::Row(const Pen& p, int y, uint16_t* two) {
    const uint32_t* s = p.data + y * kViewW; auto* d = reinterpret_cast<uint32_t*>(two);
    for (int x = 0; x < kViewW; ++x) { const uint32_t v = s[x], c = (v >> 8 & 0xf800) | (v >> 5 & 0x07e0) | (v >> 3 & 0x001f); d[x] = c | c << 16; }
    std::memcpy(two + 320, two, 640); bool face = false; for (int x = 0; x < kViewW && !face; x += 1) face = IsFace(s[x]); if (!face) return; uint32_t f[128];
    for (int half = 0; half < 2; ++half) if (FaceRow(face_at.who, 2 * (y - face_at.y) + half, f)) for (int x = 0; x < kViewW; ++x) if (const int i = 2 * (x - face_at.x); IsFace(s[x]) && i >= 0 && i < 128) for (int k = 0; k < 2; ++k) { const uint32_t v = f[i + k]; two[half * 320 + 2 * x + k] = static_cast<uint16_t>((v >> 8 & 0xf800) | (v >> 5 & 0x07e0) | (v >> 3 & 0x001f)); }
}
}  // namespace games
#endif
