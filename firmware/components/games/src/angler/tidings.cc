// "Tidings": a fishing game about a pier, twelve waters and a chain of lamps. This is the frame round its pages; see docs/angler.rst.
#include "app.h"
#include "tale.h"
#include "games/fine.h"

namespace games {
namespace tide {
namespace {
class Tidings final : public extra::Stepped {
public:
    explicit Tidings(uint32_t seed) : Stepped(seed), whole_(OpenContent() && OpenTales()), app_(seed) { app_.lamps = lamps; }
    // the shelf writes the title and the best; here: how many kinds stand in the log
    int Score() const override { return whole_ ? app_.w.Kinds() : 0; }
    Player* Auto() override { app_.automatic = true; return &nobody_; }      // the pages play themselves (Page::Play)
    void Rest(Sink& out) override { app_.out = &out; if (whole_) app_.Save(); }
#if GAMES_JUMP
    bool Jump(const char* word, Sink& out) override { app_.out = &out; return whole_ && begun_ && app_.Jump(word); }
#endif

private:
    struct Nobody final : Player { Hands Step() override { return {}; } } nobody_;
    Page& At(PageId i) {
        static constexpr Page* (*make[pgPages])(App&) = {NewHarbour, NewChart, NewSea, NewCatch, NewStall, NewShop, NewMail, NewBook, NewTanks, NewEvening, NewCard, NewLamp, NewNight, NewFilm, NewGlobe, NewTale, NewCert, NewModels};
        if (!pages_[i]) pages_[i].reset(make[i](app_)); return *pages_[i];
    }
    void Step(const Hands& h, Sink& out) override {
        if (!whole_) { app_.zh = out.Chinese(); return; } app_.out = &out; Keys k; app_.Tick(h, &k); PageId to; if (app_.Strange() || !app_.Ready()) return; if (!begun_) { begun_ = true; At(app_.page).Enter(); }
        if (app_.LampDue() >= 0 && app_.page == pgHarbour) app_.Go(pgLamp);
        if (close_ > 0) { close_ -= kDt; k = Keys{}; if (close_ <= 0 && app_.Turned(&to)) { app_.Turning(); At(to).Enter(); open_ = kFade; } }
        else { SetDay(app_.w.s.day); if (open_ > 0) open_ -= kDt; if (app_.automatic && !app_.stay_test) k = At(app_.page).Play(); At(app_.page).Step(k); if (app_.Going()) close_ = kFade; }
        app_.After();
    }
    void Picture(Pen& p) override {
        if (!whole_) { p.Rect(0, 0, p.w, p.h, kPaper); SayWrap(p, app_.zh ? "钓鱼的箱子没有送到，请重新安装游戏内容。" : "The tackle box has not arrived. Please install the contents of this game again.", 12, 34, 136, 4, kPaperInk, 0, 12); return; }
        if (app_.Strange()) { app_.DrawStrange(p); return; }
        if (!begun_) { p.Rect(0, 0, p.w, p.h, 0x14131c); return; }
        fine_.Clear(); p.fine = &fine_; At(app_.page).Draw(p); if (!fine_.Any()) p.fine = nullptr;
        if (app_.shake_x || app_.shake_y) { Move(p, app_.shake_x, app_.shake_y); if (p.fine) p.fine->Shift(2 * app_.shake_x, 2 * app_.shake_y); }
        const fl dark = close_ > 0 ? 1 - close_ / kFade : open_ > 0 ? open_ / kFade : 0; if (dark > 0.02f) Dim(p, R((1 - dark) * 256));
        if (app_.page == pgSea || app_.page == pgHarbour) app_.radio.Draw(app_, p, app_.busy);
        app_.DrawToast(p);
    }
    static void Move(Pen& p, int dx, int dy) { const int w = p.w, h = p.h; for (int j = 0; j < h; ++j) { const int y = dy > 0 ? h - 1 - j : j, from = std::clamp(y - dy, 0, h - 1); std::memmove(p.data + y * w + std::max(0, dx), p.data + from * w + std::max(0, -dx), (w - std::abs(dx)) * 4); } }
    static constexpr fl kFade = 0.13f;
    friend App& tide::AppOf(Game&);
    const bool whole_; App app_; Fine fine_; std::unique_ptr<Page> pages_[pgPages]; fl close_ = 0, open_ = 0; bool begun_ = false;
};
}  // namespace
Game* Begin(uint32_t seed) { return new Tidings(seed); }
App& AppOf(Game& g) { return static_cast<Tidings&>(g).app_; }
}  // namespace tide

const Meta kTidingsMeta = {.id = "tidings", .name_en = "Tidings", .name_zh = "海上来信", .unit_en = "{n} species", .unit_zh = "{n} 种", .hour = 0.8f, .hands = Meta::kBoth, .uses_tilt = true, .uses_motion = true, .uses_wheel = true, .keeps_b = true, .endless = true};
Game* BeginTidings(uint32_t seed, int) { return tide::Begin(seed); }
void CoverTidings(Pen& p, num time) {      // a small float at dusk, and what is under it
    using namespace tide; const fl t = static_cast<fl>(time); const Air a = AirAt(18 * 60 + 5, kClear, kPier); extra::Sky(p, a, 20); Blob(p, 54, 14, 5, 0xf0a27c); for (int y = 20; y < 48; ++y) p.Rect(0, y, 72, 1, Tint(a.sea, a.deep, (y - 20) / 28.0f));
    for (int i = 0; i < 5; ++i) p.Rect(49 + i % 2 * 2 + R(std::sin(t * 2 + i)), 21 + i * 2, 9 - i, 1, Tint(a.sea, 0xf0a27c, 0.5f - i * 0.08f)); for (int x = 0; x < 72; ++x) p.Dot(x, 20 + (std::sin(x * 0.3f + t * 1.6f) > 0.5f), a.foam);
    for (int j = 0; j < 14; ++j) { const int w = 2 + j / 6; p.Rect(12 - w, 6 + j, 2 * w + 1, 1, j / 3 & 1 ? 0x8d5a6a : 0xe8d9c8); } p.Rect(9, 5, 7, 1, 0x3a3642); p.Rect(11, 1, 3, 4, kWarm); p.Rect(10, 0, 5, 1, 0x3a3642); p.Rect(4, 19, 18, 2, 0x3a3240); const fl q = std::cos(t * 1.4f); if (q > 0.1f) for (int i = 3; i < q * 40; ++i) for (int v = -i / 9; v <= i / 9; ++v) if ((i + v) & 1 && 3 + v >= 0) { uint32_t& d = p.data[(3 + v) * p.w + 12 + i]; d = Tint(d & 0xffffff, kWarm, 0.3f) | kInk; }
    if (!OpenContent()) return; static const int fish = FishIndex("Number Nine"); Dress d; d.t = t * 0.5f; d.face = -1; d.shade = true; d.edge = false; d.veil = 0x14131f; DrawFish(p, fish < 0 ? 0 : fish, 36, 36, 58, d);
    const int bob = 20 + R(std::sin(t * 1.6f + 11) * 0.8f) + (std::fmod(t, 5.0f) < 0.25f ? 2 : 0); p.Line(37, bob - 3, 71, 2, 0xb0a9ae); p.Rect(35, bob - 4, 3, 3, kSignal); p.Rect(35, bob - 1, 3, 2, kCardWhite); p.Dot(36, bob - 5, kCardInk);
}
}  // namespace games
