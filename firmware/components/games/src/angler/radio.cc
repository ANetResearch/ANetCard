#include "radio.h"

#include "app.h"

namespace games::tide {
namespace {
struct Row { uint8_t call, who; uint16_t text; };
struct Table { const Row* row = nullptr; int n = 0; };
Table Rows() { static Pack::Block b; static unsigned turn = ~0u; if (turn != ContentTurn()) turn = ContentTurn(), b = Content("radio"); return {reinterpret_cast<const Row*>(b.data), static_cast<int>(b.size / sizeof(Row))}; }
int Rank(Call c) { return c >= rcEaten ? 3 : c >= rcBig ? 2 : 1; }
}  // namespace

void Radio::Say(App& g, Call c, fl chance) {
    if (g.Rnd() > chance || (row_ >= 0 ? Rank(c) < 3 && (Rank(c) == 1 || c <= what_ || Rank(what_) == 3) : rest_ > 0 && Rank(c) < 3)) return;
    const Table all = Rows(); int fits = 0, fresh = 0; auto was = [&](int i) { return said_[i >> 6] >> (i & 63) & 1; };
    for (int i = 0; i < all.n; ++i) if (all.row[i].call == c) ++fits, fresh += !was(i);
    if (!fits) return; if (!fresh) { for (int i = 0; i < all.n; ++i) if (all.row[i].call == c && (fits == 1 || i != row_)) said_[i >> 6] &= ~(1ull << (i & 63)); fresh = fits; }
    int k = g.Pick(fresh); for (int i = 0; i < all.n; ++i) if (all.row[i].call == c && !was(i) && k-- == 0) {
        const Row& r = all.row[i]; row_ = i; what_ = c; t_ = 0; said_[i >> 6] |= 1ull << (i & 63); const int w = LettersWidth(Text(r.text + g.zh)); end_ = 2.2f + w * 0.008f; left_ = std::min(11, 3 + w / 18); next_ = 0.14f; g.Sound("radio-on");
        return;
    }
}
void Radio::Step(App& g) {
    rest_ = std::max(0.0f, rest_ - kDt); if (row_ < 0) return;
    if (left_ > 0 && t_ >= next_) { --left_; const Row& r = Rows().row[row_]; g.Sound(Text(xRadioWho + r.who * 3 + 2), g.Pick(7)); next_ += left_ % 4 == 3 ? 0.27f : 0.1f + 0.05f * g.Rnd(); if (!left_) next_ += 0.1f, left_ = -1; }      // words, and between them a breath
    else if (left_ < 0 && t_ >= next_) left_ = 0, g.Sound("radio-off");
    if ((t_ += kDt) > end_) row_ = -1, rest_ = Rank(what_) == 1 ? 14.0f : 6.0f;
}
void Radio::Draw(App& g, Pen& p, bool low) {
    if (row_ < 0 || row_ >= Rows().n) return; const Row& r = Rows().row[row_]; const char* s = Text(r.text + g.zh); const char* who = Text(xRadioWho + r.who * 3 + g.zh);
    const fl in = Sat(t_ / 0.12f) * Sat((end_ - t_) / 0.12f); const int name = LettersWidth(who) + 18, w = LettersWidth(s); const bool one = name + w <= 150; int l[3][2]; const int lines = one ? 0 : LettersWrap(s, low ? 144 : 148, 1, l, 3), h = low && !one ? 3 + 12 * lines : one ? 15 : 17 + 12 * lines, y = low ? 86 - R(h * in) : R(h * in) - h, W = one ? name + w + 6 : low ? 160 : std::max(std::min(w, 148), name) + 10, x = 80 - W / 2;
    p.Rect(x, y, W, h, kGlass); p.Rect(x, low ? y : y + h - 1, W, 1, 0x5b5268); auto bars = [&](int X, int Y) { for (int i = 0; i < 3; ++i) { const int k = 2 + i * 2 - (std::fmod(t_ * 5 + i, 3.0f) < 1); p.Rect(X + i * 2, Y - k, 1, k, kHoneyC); } };      // it speaks
    if (low && !one) { bars(x + 3, y + 10); SayWrap(p, s, x + 12, y + 11, 144, 3, kCardWhite, 0, 12); return; }      // in a fight there is no room for the name of somebody who talks for long
    bars(x + 5, y + 10); tide::Say(p, who, x + 14, y + 11, kHoneyC); if (one) tide::Say(p, s, x + name, y + 11, kCardWhite); else SayWrap(p, s, x + 5, y + 23, 148, 3, kCardWhite, 0, 12);
}
}  // namespace games::tide
