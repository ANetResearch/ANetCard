// The picture of the memory palace (view.js). Every room is painted once in full light and kept in five tones, from night to bright; for each
// picture a map says how much light falls on every pixel, and the picture is put together from the tones. What nobody has seen yet stays
// dark, also where the glow of the smiley falls on it: a lit tile is a remembered tile, and only that one can be trusted.
#pragma once
#include "art.h"
#include "visit.h"

namespace games::palace_ {

struct Ring { num share; int light; };      // a glow has some of them, from the middle outwards

class View {
public:
    explicit View(Visit& v);
    void Update();      // one step: dust, sparks and drops
    Pen& Draw();
    // a small knock: one pixel to the side or down
    int ShakeX() const { return shake_ > 5 ? (shake_ & 2) - 1 : 0; }
    int ShakeY() const { return shake_ < 6 && shake_ & 2 ? 1 : 0; }

private:
    static constexpr int VW = kViewW, VH = kViewH, N = VW * VH, kInksMax = 128;      // a room has about 50 colours
    struct Stage { int room = -1, inks = 0; uint8_t ink[N]; uint32_t tone[5][kInksMax], haze[5]; };      // a room painted: the ink of each pixel, each ink in five tones
    struct Bit { num x = 0, y = 0, u = 0, w = 0, g = 0, life = 0; int floor = 99; uint32_t c = 0; };
    struct Spot { int x, y; };

    void Keep(Bit b) { bit_ = (bit_ + 1) % 48; bits_[bit_] = b; }
    void Show(int stage, int room);      // room() on the page
    void Paint(Stage& s, const Room& q);
    void Glow(num cx, num cy, num rx, num ry, const Ring* rings, int n, int flag = 0);
    void Lit(int i, int l, int soft = 1, int flag = 0);
    void All(int l);
    void Storm(int s);
    void Edge(num at, bool right, int l);
    Spot Reading() const; num Hang() const;
    void ShowItself(int s, int left);
    void Light();
    int At(int x, int y) const;
    uint32_t InkAt(uint32_t c, int x, int y) const;
    void Put(int x0 = 0, int y0 = 0, int x1 = VW, int y1 = VH);
    void Dots(); void Alive(int s, bool look); void Doors(); void Leaf(bool right, int i, bool on); void Chain();
    void Figures(); void DrawCat(int x, int y); void Walks(); void Falls(); void Wish();
    void Dissolve(num k);

    Visit& v_; Random r_;
    Pen pen_{VW, VH}, page_{VW, VH}, mirror_{21, 24};      // the picture; where a room is painted
    Hand p{pen_};
    Stage stage_[2]; int a_ = 0, b_ = 1;                   // the room one is in, the one that goes
    Stage* S = stage_;                                     // the one that is drawn, its light, what happens in it (kNone in the one that goes), is its door open
    const Room* q = nullptr; const Inks* C = nullptr;
    uint8_t lv[N] = {}; State now = State::kNone; bool wide = false;
    num dx_[VW];                                           // for Glow
    int t = 0, hx = 0, hy = 0, shake_ = 0, bit_ = 0;
    num blink_ = 80, hz = 0, size_ = 1;
    Bit bits_[48];
};

}  // namespace games::palace_
