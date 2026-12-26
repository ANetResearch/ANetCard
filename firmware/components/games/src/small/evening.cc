#include "small/evening.h"

#include "games/parts.h"

namespace games::small_ {

void Evening::Draw(Pen& p, const std::vector<Find>& found, num ms, Sink& out, bool still) {
    const num t = still ? 1e6 : ms;
    const int total = static_cast<int>(found.size());
    int taken = 0;
    for (auto& q : found) taken += q.taken;
    const num each = std::min(80.0, 1200.0 / std::max(1, total));      // ms from one to the next
    const int m = taken ? total : 0, rows = m > 9 ? 2 : 1, per = m > 9 ? (m + 1) / 2 : std::max(1, m), size = 2 * Floor(std::min(30.0, 292.0 / per) / 2), y0 = rows > 1 ? 10 : 24;
    const bool all = taken == m;
    const num end = 160 + m * each;
    int n = 0;
    for (int i = 0; i < m; ++i) {
        const num k = Clamp((t - 160 - i * each) / 160); const Find& q = found[i];
        if (k == 0) break;
        if (q.taken) n++;
        // everything of the day: once more they all hop, one after the other
        const num w = all && m > 5 ? Clamp((t - end - 260 - i * 34) / 220) : 0, hop = !q.taken ? 0 : std::sin((k < 1 ? k : w) * kPi) * 3;
        const int row = i / per, in = row < rows - 1 ? per : m - per * (rows - 1);
        const num x = (320 - in * size) / 2.0 + (i % per + 0.5) * size;
        Thing(p, q.kind, Round(x / 2), (y0 + row * 28 + 14) / 2 - Round(hop), q.taken ? 0 : 0.8);
    }
    if (n > shown_) { shown_ = n; if (!still) out.Sound("count", n); }

    const int k = Floor((t - end - 140) / 34);
    line = {}; foot = {};
    if (k > 0) {
        line.text = m == 0 ? "none" : taken == 1 ? "one" : all ? "all" : "day";
        line.n = taken; line.letters = std::min(k, letters_); line.x = 18; line.y = rows > 1 ? 72 : m ? 66 : 42; line.width = 288; line.pitch = 33; line.size = 25;
    }
    if (k > letters_) { foot.text = "tomorrow"; foot.letters = 99; foot.x = 278; foot.y = 164; foot.align = Word::kRight; foot.size = 24; foot.colour = 0xfbf9f6; foot.in = Clamp((k - letters_) / 6.0); }
    done = k > letters_ + 8 && t > end + 500 + m * 34;
}

}  // namespace games::small_
