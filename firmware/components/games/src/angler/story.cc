// The page on which a tale is told (tale.h): people on the quay or on deck, what they say on a slip of paper below, now and then a question. And letters: how a
// letter lies on the table, whoever wrote it.
#include <cstdio>

#include "app.h"
#include "games/portrait.h"
#include "piece.h"
#include "tale.h"

namespace games::tide {
namespace {
constexpr int kFloor = 43;                                              // the row on which people stand
// The text goes on below: which part of it this is (lines 0: there is no room for that), and an arrow in the colour of the keys. It stands there from the first moment, so that a sentence that stops at the edge is never taken for the end.
void GoesOn(Pen& p, int right, int y, int from, int lines, fl t) {
    char b[12]; const int bob = static_cast<int>(t * 3) & 1; if (lines) std::snprintf(b, sizeof b, "%d/%d", (from + 2) / 3 + 1, (lines + 2) / 3), Tiny(p, b, right - 10 - TinyWidth(b), y, kFaint); for (int i = 0; i < 4; ++i) p.Rect(right - 7 + i, y + bob + i, 7 - 2 * i, 1, kBerryC);
}
class TalePage final : public Page {
public:
    explicit TalePage(App& a) : Page(a) {}
    void Enter() override {
        t_ = 0; at_ = -1; branch_ = 0; from_ = 0; lines_ = 0; pick_ = 0; asking_ = false; over_ = false; who_ = -1; find_ = g.tale.find; fish_ = -1; drawn_ = -9; nod_ = 0; said_ = false;
        if (g.tale.row < 0) { g.Go(g.tale.then, g.tale.arg); over_ = true; return; }
        const TaleRow& r = T_(); letter_ = r.moment >= mPost; if (r.who != 255) who_ = r.who;
        if (g.tale.asks) { while (++at_ < r.steps && StepAt(r, at_).op != eAsk) {} if (at_ < r.steps) Ask(); else End(); return; }
        if (letter_) { g.Sound("paper"); g.w.Post(g.tale.row, true); day_ = g.w.s.day; } else { g.w.Tell_(r.slot); if (r.moment == mBite) g.Sound("place"); }
        g.Dirty(); Next();
    }
    void Step(const Keys& k) override {
        t_ += kDt; nod_ = std::max(0.0f, nod_ - kDt); const int now = who_ >= 0 ? FaceOf(who_) : said_ && find_ < 0 && fish_ < 0 ? static_cast<int>(fcCole) : -1; if (now != seen_) seen_ = now, in_ = 0; in_ += kDt;      // a portrait comes in once, not with every sentence
        if (over_ || t_ < 0.18f) return;
        if (asking_) {
            const int n = StepAt(T_(), at_).n, was = pick_; if (k.down || k.right || k.wheel > 0) pick_ = (pick_ + 1) % n; if (k.up || k.left || k.wheel < 0) pick_ = (pick_ + n - 1) % n; if (was != pick_) g.Sound("tick");
            if (k.a) { branch_ = pick_ + 1; asking_ = false; const int s = T_().slot; g.w.s.done[s >> 3] |= 1 << (s & 7); g.Dirty(); g.Sound(letter_ ? "stamp" : "place"); g.Feel(fPeck); letter_ = false; Next(); }
            return;
        }
        if (k.down && from_ + 3 < lines_) ++from_, g.Sound("tick"); if (k.up && from_ > 0) --from_, g.Sound("tick");
        if (k.a || k.b) { if (from_ + 3 < lines_) from_ = std::min(from_ + 3, lines_ - 3), g.Sound("page"); else Next(); }
    }
    void Draw(Pen& p) override {
        if (g.tale.row < 0) { p.Rect(0, 0, 160, 86, 0x14131c); return; }
        if (letter_ && !asking_) {
            drawn_ = -9; p.Rect(0, 0, 160, 86, 0x4a3a36); for (int j = 0; j < 86; j += 11) p.Rect(0, j, 160, 1, 0x3e302d); p.Rect(9, 8, 146, 74, 0xd9cdb8); lines_ = DrawLetter(p, g, g.tale.row, day_, 5 + R((1 - EaseOut(t_ / 0.2f)) * 30), from_, t_);
            if (from_ + 3 >= lines_ && t_ > 0.5f) DrawSign(p, Mark::kA, 146, 74); return;
        }
        Stage(p); const World& w = g.w; const fl t = g.t;
        if (find_ >= 0) { const fl q = EaseOut(t_all_() / 0.3f); DrawFind(p, find_, 80, R(kFloor - 10 - q * 6)); }
        if (fish_ >= 0) { Dress d; d.t = t; d.swim = 0.4f; DrawFish(p, fish_, 80, 25, 54, d); }
        Face f; f.eyes = std::fmod(t, 3.4f) < 0.12f ? Eyes::kShut : Eyes::kOpen; if (find_ >= 0 && t_ < 0.8f) f.mouth = Mouth::kOpen; const bool me = said_ && who_ < 0 && find_ < 0 && fish_ < 0; if (!me) Cole(p, 40, kFloor, f);
        if (who_ >= 0 && !HasFace(FaceOf(who_))) { const bool talks = said_ && t_ < 1.1f; const int up = talks ? static_cast<int>(t_ * 9) & 1 : 0; if (who_ < 16) Somebody(p, who_, 118, kFloor - up, t, -1, -1, talks); else Guest(p, who_ - 16, 118, kFloor - up, t, -1, -1, talks); }
        if (me) Portrait(p, fcCole, false, 46, in_ / 0.2f); else if (who_ >= 0 && HasFace(FaceOf(who_))) Portrait(p, FaceOf(who_), true, 46, in_ / 0.2f);
        Sheet(p, 2, 46, 156, 40);
        if (asking_) { const TaleStep& s = StepAt(T_(), at_); const int y0 = 46 + (40 - s.n * 13) / 2; for (int i = 0; i < s.n; ++i) { if (i == pick_) p.Rect(6, y0 + i * 13, 148, 13, kPaper2), p.Rect(6, y0 + i * 13, 2, 13, kBerryC); Say(p, TaleText(s.a + i, g.zh), 12, y0 + 11 + i * 13, i == pick_ ? kPaperInk : kFaint); } DrawSign(p, Mark::kA, 144, y0 + pick_ * 13 + 1, 0); return; }
        if (said_) { char b[420]; Fill(w, TaleText(text_, g.zh), T_().slot, g.zh, b, sizeof b); lines_ = SayWrap(p, b, 8, 58, 137, 3, kPaperInk, from_, 12); }
        if (said_ && from_ + 3 < lines_) GoesOn(p, 154, 77, from_, 0, t); else if (t_ > 0.6f) DrawSign(p, Mark::kA, 147, 75 + (static_cast<int>(t * 2) & 1), 0);
    }
    Keys Play() override { Keys k; if (t_ > (asking_ ? 0.6f : 0.9f)) { if (asking_ && pick_ != static_cast<int>(Dice(T_().slot, g.w.s.seed) % StepAt(T_(), at_).n)) k.down = true; else k.a = true; t_ = 0.3f; } return k; }

private:
    const TaleRow& T_() const { return TaleAt(g.tale.row); }
    fl t_all_() const { return t_; }
    void Ask() { asking_ = true; pick_ = 0; t_ = 0; }
    void End() { over_ = true; g.w.Check(); if (g.got.fish >= 0 && caught_) { caught_ = false; g.got.find = -1; g.Go(pgCatch); return; } g.Go(g.tale.then, g.tale.arg); }
    void Next() {      // on to the next step that shows something
        const TaleRow& r = T_(); World& w = g.w; Saved& s = w.s; from_ = 0; lines_ = 0;
        while (++at_ < r.steps) {
            const TaleStep& q = StepAt(r, at_); if (q.branch && q.branch != branch_) continue;
            switch (q.op) {
                case eSay: if (q.x != 255) who_ = q.x == 254 ? -1 : q.x; text_ = q.a + static_cast<int>(Dice(s.seed + 5, r.slot * 8 + at_) % std::max<int>(1, q.n)); said_ = true; t_ = 0; if (!letter_) { if (who_ >= 0 && who_ < kKeeper) g.Speak(who_, 5); else g.Sound(who_ >= 0 ? "chat" : "page", who_ & 7); } return;
                case eAsk: Ask(); return;
                case ePicFind: find_ = q.a; fish_ = -1; break;
                case ePicFish: fish_ = q.a; find_ = -1; break;
                case ePicWater: find_ = fish_ = who_ = -1; break;
                case eStamps: w.Earn(q.a); g.Sound("coin", 5); g.Feel(fCoin); break;
                case eLose: s.stamps -= std::min<uint32_t>(s.stamps, q.a); g.Sound("coin", 1); break;
                case eFind: find_ = q.a; if (s.finds[q.a] < 255) ++s.finds[q.a]; break;
                case eFlag: s.flags[q.a >> 3] |= 1 << (q.a & 7); break;
                case eClear: s.flags[q.a >> 3] &= ~(1 << (q.a & 7)); break;
                case ePiece: if (const int n = NextPiece(s, q.a, Dice(s.seed, s.casts)); n >= 0) GivePiece(&s, n), find_ = kPieceFind + n, fish_ = -1, g.Feel(fNew), g.Sound("new"); break;
                case eCraft: s.crafts |= static_cast<uint8_t>(1u << q.a); s.craft_day = s.day; break;
                case eLuck: s.luck = static_cast<uint8_t>(std::min<int>(5, s.luck + q.a)); g.Feel(fHeart); break;
                case eCount: s.counts[q.a & 15] = static_cast<uint8_t>(std::min<int>(255, s.counts[q.a & 15] + q.b)); break;
                case eTime: s.minute = static_cast<uint16_t>(std::min<int>(kDayEnd, s.minute + q.a)); break;
                case eFilm: break;      // shown before the page is opened: App::Tale
                case ePost: w.Later(q.a, q.b); break;
                case eCatch: g.got = {}; g.got.fish = q.a; g.got.mm10 = q.b; caught_ = true; break;
                case eSound: { static constexpr const char* k[] = {"foghorn", "gull", "splash", "bubbles", "horn", "door", "cat", "frog", "fanfare", "drip"}; g.Sound(k[std::min<int>(q.a, 9)]); break; }
                case eFeel: g.Feel(static_cast<Beat>(std::min<int>(q.a, fBeats - 1))); break;
                default: break;
            }
        }
        End();
    }
    void Stage(Pen& p) {      // where one stands: painted four times a second, that is enough for a picture behind people
        Pen& s = kPocket ? p : Scratch(0); const World& w = g.w; const int water = w.Now(); const bool due = g.t - drawn_ > 0.25f || g.t < drawn_ || wiped_ != Wiped(); wiped_ = Wiped(); if (due) { drawn_ = g.t; const Air a = AirAt(w.s.minute, w.SkyNow(), water); Heaven(s, a, 38, g.t, w.Moon(), w.s.minute); Backdrop(s, a, water, 0, 38, g.t); s.Rect(0, 38, 160, 48, a.sea); Skin(s, a, water, 0, 38, g.t); const uint32_t c = Tint(w.Abroad() ? 0x8a6248 : 0x7a6a62, a.back, 0.25f + 0.35f * a.dark), l = Tint(c, 0xffffff, 0.14f), d = Tint(c, 0x17151d, 0.35f); s.Rect(0, kFloor - 1, 160, 6, c); s.Rect(0, kFloor - 1, 160, 1, l); for (int x = 7; x < 160; x += 19) s.Rect(x, kFloor, 1, 5, d); Weather(s, a, g.t, 0, kFloor); }
        if (!kPocket) std::memcpy(p.data, s.data, sizeof(uint32_t) * p.w * p.h); else if (due) KeepRows(p, 0, 86); else TakeRows(p, 0, 86);
    }
    unsigned wiped_ = 0; int seen_ = -9; fl in_ = 0, t_ = 0, drawn_ = -9, nod_ = 0; int at_ = -1, branch_ = 0, from_ = 0, lines_ = 0, pick_ = 0, who_ = -1, find_ = -1, fish_ = -1, text_ = 0, day_ = 0; bool asking_ = false, over_ = false, letter_ = false, said_ = false, caught_ = false;
};
}  // namespace

const char* SenderOf(const TaleRow& t, bool zh) { return t.by != 0xffff ? TaleText(t.by, zh) : zh ? kPeople[std::min<int>(t.who, kWhos - 1)].zh : kPeople[std::min<int>(t.who, kWhos - 1)].en; }
void DrawStamp(Pen& p, int slot, int x, int y, int n) {      // its colour and its little picture belong to the letter
    static constexpr uint32_t k[] = {0x5f757a, 0x8d3751, 0x9c7a4a, 0x55663e, 0x5e5478, 0x41648e}; const uint32_t d = Dice(slot, 31), c = k[d % 6]; const int m = n - 6, X = x + 3, Y = y + 3, u = X + m / 2; Sheet(p, x, y, n, n, true); p.Rect(X, Y, m, m, Tint(c, kPaper, 0.35f)); p.Rect(X, Y + m * 6 / 10, m, m - m * 6 / 10, Tint(c, kPaperInk, 0.2f));
    switch (d >> 8 & 3) { case 0: p.Rect(u - 1, Y + 2, 2, m * 4 / 10, kWarm); break; case 1: p.Rect(u - m * 3 / 10, Y + m * 4 / 10, m * 6 / 10, 2, kPaper); p.Rect(u, Y + 1, 1, m * 3 / 10, kPaper); break; case 2: p.Rect(u - m * 3 / 10, Y + m * 3 / 10, m / 2, 2, kPaper); p.Dot(u + m * 2 / 10, Y + m * 2 / 10, kPaper); p.Dot(u + m * 2 / 10, Y + m / 2, kPaper); break; default: Blob(p, u, Y + m * 3 / 10, m * 0.2f, kWarm); break; }
}
int DrawLetter(Pen& p, App& g, int row, int day, int x, int from, fl t) {
    Sheet(p, x, 4, 148, 76); if (row < 0) return 0; const TaleRow& r = TaleAt(row); const bool zh = g.zh, near = r.by == 0xffff && r.who < kWhos; const uint32_t d = Dice(r.slot, 31); auto& b = g.letter;
    Pen& s = Spare<5200>(28, 40); s.Clear(); if (near) Somebody(s, r.who, 13, 36, g.t, 1);
    if (near) { const int top = HeadOf(r.who); for (int j = 0; j < 18; ++j) for (int i = 0; i < 24; ++i) if (s.data[(top + j) * 28 + i + 2]) p.Dot(x + 4 + i, 8 + j, s.data[(top + j) * 28 + i + 2]); }
    else if (r.moment == mBottle) { p.Rect(x + 8, 14, 15, 7, 0xbcd4de); p.Rect(x + 7, 15, 17, 5, 0xbcd4de); p.Rect(x + 24, 16, 4, 3, 0x5f9c9a); p.Rect(x + 28, 16, 2, 3, 0xb98238); p.Rect(x + 10, 16, 10, 3, kPaper); p.Rect(x + 11, 17, 8, 1, kFaint); p.Rect(x + 9, 14, 12, 1, 0xf1f6f6); }
    else { p.Rect(x + 8, 11, 20, 13, kPaper2); p.Box(x + 8, 11, 20, 13, kFaint); p.Line(x + 8, 11, x + 18, 18, kFaint); p.Line(x + 27, 11, x + 18, 18, kFaint); }
    Say(p, SenderOf(r, zh), x + 34, 19, kPaperInk);
    DrawStamp(p, r.slot, x + 126, 8, 16);
    Postmark(p, x + 121, 17, 7, 0xb98a96, static_cast<int>(d >> 12 & 3)); p.Rect(x + 5, 27, 138, 1, kPaper2);
    // All that is said before the question, one after the other. A letter that comes again and again is put together anew each time: by the day on which it came.
    int n = 0; if (day < 0 && r.cool) day = g.w.LastTold(r.slot); const int key = r.slot + (r.cool ? 1024 * (day + 1) : 0); b[0] = 0;
    for (int i = 0; i < r.steps && n < static_cast<int>(sizeof b) - 8; ++i) { const TaleStep& q = StepAt(r, i); if (q.op == eAsk || q.branch) break; if (q.op != eSay) continue; const int text = q.a + static_cast<int>(Dice(g.w.s.seed + 5, key * 8 + i) % std::max<int>(1, q.n)); if (n && !zh) b[n++] = ' '; Fill(g.w, TaleText(text, zh), key, zh, b + n, static_cast<int>(sizeof b) - n); n += static_cast<int>(std::strlen(b + n)); }
    if (!n) return 0; const int lines = SayWrap(p, b, x + 7, 39, 134, 3, kPaperInk, from, 12);
    if (day >= 0) std::snprintf(b, sizeof b, zh ? "第 %d 天" : "Day %d", day + 1), Say(p, b, x + 7, 76, kFaint); if (r.gift) Money(p, r.gift, x + 92, 69, kFaint);
    if (from + 3 < lines) GoesOn(p, x + 141, 70, from, lines, t);
    return lines;
}
bool Asks(const World& w, int row) { const TaleRow& t = TaleAt(row); if (w.s.done[t.slot >> 3] >> (t.slot & 7) & 1) return false; for (int k = 0; k < t.steps; ++k) if (StepAt(t, k).op == eAsk) return true; return false; }
bool App::Tale(int moment, PageId then, int a, int just, int mm10) { if (!Complete()) return false; const int row = DrawTale(w, moment, just, mm10); if (row < 0) return false; tale = {row, then, a, -1, -1, false}; if (const TaleRow& q = TaleAt(row); q.steps && StepAt(q, 0).op == eFilm && Reel(StepAt(q, 0).a, 0, pgTale)) return true; if (moment == mBottle && Reel(Rnd() < 0.5f ? fiLetter : fiBottle2, 0, pgTale, 0, 0.5f)) return true; Go(pgTale); return true; }
Page* NewTale(App& a) { return new TalePage(a); }
}  // namespace games::tide
