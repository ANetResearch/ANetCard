// The label of "Small things": the first light over the roofs. The smiley walks, and on every beat something small comes along that is worth a
// hop. (game/cover.js)
#include "games/game.h"
#include "games/parts.h"

namespace games {
namespace small_ {
namespace {

constexpr int W = 72, H = 48, G = 39;
constexpr num kBeat = 1.3;
constexpr uint8_t kComes[] = {kLoaf, kBell, kLeaf, kCup, kCandle, kTicket};
// roofs: x, width, height; the far ones come round after 96, the near ones after 120
constexpr int kFar[][3] = {{0, 14, 9}, {14, 9, 13}, {23, 17, 7}, {40, 12, 11}, {52, 20, 8}, {72, 8, 14}, {80, 16, 9}};
constexpr int kNear[][3] = {{4, 22, 10}, {40, 15, 15}, {58, 26, 8}, {96, 18, 12}};

num Wrap(num v, num n) { return Mod(Mod(v, n) + n, n); }

}  // namespace
}  // namespace small_

void CoverSmall(Pen& p, num t) {
    using namespace small_;
    static const Tones L = Light(0.13);
    const num cam = t * 26, u = t / kBeat, k = u - Floor(u), a = Wrap(cam * 0.12, 96), b = Wrap(cam * 0.42, 120);
    // the sky in bands, their edges set by hand; the sun comes up behind the roofs
    p.Rect(0, 0, W, 12, L.top); p.Rect(0, 12, W, 11, L.mid); p.Rect(0, 23, W, G - 23, L.low);
    for (int x = 0; x < W; x += 2) { p.Dot(x, 12, L.top); p.Dot(x + 1, 22, L.low); }
    p.Disc(51, 24, 7, Mix(L.low, 0xffffff, 0.45)); p.Disc(51, 24, 5, 0xffffff);
    for (auto& [x, w, h] : kFar) for (int o : {0, 96}) p.Rect(Round(x + o - a), G - h - 3, w, h + 3, L.far);
    const uint32_t wall = Mix(L.back, L.far, 0.25), pane = Mix(L.low, 0xffffff, 0.25);
    for (auto& [x, w, h] : kNear) for (int o : {0, 120}) {
        const int q = Round(x + o - b);
        p.Rect(q, G - h, w, h, wall); p.Rect(q - 1, G - h - 1, w + 2, 1, L.back2); p.Rect(q + 3, G - h - 5, 3, 4, wall);
        if (h > 9) { p.Rect(q + 5, G - h + 3, 2, 3, pane); p.Rect(q + 10, G - h + 3, 2, 3, x & 4 ? L.back2 : pane); }
    }
    // the wall it walks on
    p.Rect(0, G, W, H - G, L.ground); p.Rect(0, G, W, 1, L.edge); p.Rect(0, G + 1, W, 1, Mix(L.edge, L.ground, 0.55));
    for (int i = -1; i < 7; ++i) { const int x = i * 14 - Cut(Wrap(Round(cam), 14)); p.Rect(x, G + 5, 9, 1, L.ground2); p.Rect(x + 7, G + 7, 1, 2, L.ground2); }
    // what comes along is taken at the top of the hop
    const num hop = k > 0.36 && k < 0.8 ? std::sin((k - 0.36) / 0.44 * kPi) * 11 : 0;
    if (k < 0.56) Thing(p, kComes[Floor(u) % 6], Round(33 + (0.58 - k) * kBeat * 40), G - 27 + Round(std::sin(t * 5)));
    else if (const num q = (k - 0.56) * 5; q < 1) for (int i = 0; i < 6; ++i) { const num r = i * kPi / 3 + 0.4; p.Dot(Round(33 + std::cos(r) * (5 + q * 7)), Round(G - 27 + std::sin(r) * (4 + q * 6)), 0xffffff); }
    Face o;
    o.tail = -1;
    if (hop > 0.5) { o.pose = k < 0.58 ? Pose::kJump : Pose::kFall; o.mouth = Mouth::kOpen; o.eyes = k > 0.56 && k < 0.7 ? Eyes::kShut : Eyes::kOpen; }
    else { o.frame = Floor(t * 9) & 7; o.squash = k >= 0.8 && k < 0.84 ? 1 : 0; }
    Smiley(p, 27, G - Round(hop), o);
}

}  // namespace games
