// The picture of "Small things": a sky with the light of the day, hills and roofs far behind, the five places as calm shapes, the ground, and on
// it the smiley, the only thing in red. Layers move at different speeds. (game/view.js; the places are in places.cc)
#pragma once
#include "small/walk.h"

namespace games::small_ {

constexpr int VW = kViewW, VH = kViewH, GY = 70;      // the ground
constexpr num kFarPace = 0.22, kBackPace = 0.6;       // how fast the layers go by
constexpr int kRest = 55, kMoon = 84;                 // the last picture: the smiley sits at x 55, the moon stands over the table

class View {
public:
    explicit View(const Walk& walk);
    void Update(num dt);                 // one step: what has happened (walk.out) becomes dust, drops and light
    Pen& Draw();
    num cam;

private:
    enum Look : uint8_t { kDust, kDrop, kSpark };
    struct Bit { num x, y, vx, vy, g, t, life; uint8_t s; Look c; };
    struct Ripple { const Piece* p; num t; };
    struct Flight { int kind; num x, y, t; };
    struct Bird { num name, x, h, vx, vy; uint32_t c; bool flies; };      // name: 0 on the bench, else the bollard
    struct Hole { int u, y, w, h; };

    void Dust(int n, num x, num h, num v = 1);
    void Drops(int n, num x, num v = 1);
    num Rain() const;
    int Behind(num x) const { return Round((x - VW) * kBackPace + VW - cam_ * kBackPace); }      // where the layer of the places shows x

    void Sky(num day);
    void Far();
    void Kitchen(int o, int end);
    void Station(int o, int end);
    void Workshop(int o, int end);
    void Harbour(int o, int end);
    void Cafe(int o);
    void Wall(uint32_t c, int x0, int x1, std::span<const Hole> holes, int o);
    void Pane(int x, int y, int w, int h, int nx = 2, int ny = 2);
    void Clock(int x, int y, num rim, num face, num shorter, num longer, uint32_t c);      // the time of the day
    void Ground();
    void Props();
    void SitBird(num name, int x, int h, uint32_t c);
    void FlyBirds();
    void Crate(const Piece& b, int x);
    void Board(const Piece& b, int x);
    void Friend();
    void Umbrella(int x, int y, num k, int dir);
    void Figure();
    void Front(num rain);
    void Counter();
    void Ring(int x, int y, int r, uint32_t c);      // as Pen::Ring, from the table
    num At(int n) const;                             // a number of its own for every place in a pattern

    const Walk& w_;
    Pen p_{VW, VH};
    Random r_;
    Tones l_{};
    int cam_ = 0;                        // the camera in whole pixels, for this picture
    num t_ = 0;
    List<Bit, 72> bits_;                 // dust and drops
    List<Ripple, 6> ripples_;
    List<Flight, 8> flying_;             // things on their way to the counter
    List<Bird, 3> birds_;                // they are met on the way
    num pop_ = 9, joy_ = 9, blink_ = 2, tail_ = 0, lean_ = 0;
    int shown_;
    bool train_ = false;
    num train_x_ = 0, train_v_ = 6;
    num lamps_ = 0;                      // of the terrace: they go on one after the other
    num brolly_ = 0;                     // 0 closed, 1 open
    // What the page works out again for each picture and never changes: the board has no sine to spare.
    static constexpr int kHills = 832, kRound = 12;
    num at_[96];
    int8_t hill_[kHills], slope_[kHills];
    int8_t ring_[7 * kRound * (kRound + 1) / 2 + kRound][2];
};

}  // namespace games::small_
