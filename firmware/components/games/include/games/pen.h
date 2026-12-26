// A small picture of whole pixels: rectangles, lines, discs and drawings made of letters. Colours are 0xRRGGBB; a pixel that nobody has drawn is
// clear. The same drawing as launch/site/src/js/os/game/pen.js, pixel by pixel.
#pragma once
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string_view>

#include "games/js.h"

namespace games {

constexpr int kViewW = 160, kViewH = 86;      // a game draws in pixels of two by two
constexpr uint32_t kInk = 0xFF000000u;        // drawn

// Letters and their colours: Inks{{'W', 0xfbf9f6}, {'k', 0x1c1b1f}}. A letter without a colour stays clear.
class Inks {
public:
    constexpr Inks() = default;
    constexpr Inks(std::initializer_list<std::pair<char, uint32_t>> l) { for (auto& p : l) Set(p.first, p.second); }
    constexpr void Set(char k, uint32_t c) { v_[Slot(k)] = c | kInk; }
    constexpr void Unset(char k) { v_[Slot(k)] = 0; }
    constexpr bool Has(char k) const { return v_[Slot(k)] != 0; }
    constexpr uint32_t operator[](char k) const { return v_[Slot(k)] & 0xFFFFFF; }
    constexpr uint32_t Raw(char k) const { return v_[Slot(k)]; }
    // every colour towards c
    Inks Faded(uint32_t c, num t) const { Inks o; for (int i = 0; i < 96; ++i) if (v_[i]) o.v_[i] = Mix(v_[i] & 0xFFFFFF, c, t) | kInk; return o; }
private:
    static constexpr int Slot(char k) { return k >= 32 && k < 127 ? k - 32 : 95; }
    uint32_t v_[96] = {};
};

// Rows of letters. constexpr const char* kLoaf[] = {"..WW..", ...}; Art art(kLoaf);
struct Art {
    const char* const* rows = nullptr;
    int h = 0, w = 0;      // w: the length of the first row
    constexpr Art() = default;
    template <int N> constexpr Art(const char* const (&a)[N]) : rows(a), h(N), w(static_cast<int>(std::string_view(a[0]).size())) {}
    constexpr Art(const char* const* a, int n) : rows(a), h(n), w(static_cast<int>(std::string_view(a[0]).size())) {}
};

class Fine;
class Pen {
public:
    int w, h;
    uint32_t* data;      // kInk | 0xRRGGBB, or 0: clear
    Fine* fine = nullptr; int fine_x = 0, fine_y = 0;      // shapes at the fineness of the display (fine.h) and how far they stand aside; most pictures have none
    Pen(int w, int h);
    Pen(int w, int h, uint32_t* room) : w(w), h(h), data(room), own_(false) {}      // on memory that belongs to somebody else
    ~Pen();
    Pen(const Pen&) = delete;
    Pen& operator=(const Pen&) = delete;

    void Clear() { std::memset(data, 0, static_cast<size_t>(w) * h * 4); }
    // The coordinates may be whole or broken numbers: they are cut like on the page.
    template <class X, class Y> void Dot(X x, Y y, uint32_t c) {
        const int u = Cut(x), v = Cut(y);
        if (u >= 0 && v >= 0 && u < w && v < h) data[v * w + u] = c | kInk;
    }
    template <class X, class Y, class W, class H> void Rect(X x, Y y, W rw, H rh, uint32_t c) {
        RectInt(std::max(0, Cut(x)), std::max(0, Cut(y)), std::min(w, Cut(x + rw)), std::min(h, Cut(y + rh)), c | kInk);
    }
    template <class X, class Y, class W, class H> void Box(X x, Y y, W rw, H rh, uint32_t c) {
        Rect(x, y, rw, 1, c); Rect(x, y + rh - 1, rw, 1, c); Rect(x, y, 1, rh, c); Rect(x + rw - 1, y, 1, rh, c);
    }
    void Line(num x0, num y0, num x1, num y1, uint32_t c, int t = 1);
    void Veil(num x, num y, num rw, num rh, uint32_t c, int k = 0);      // every second pixel
    void Disc(num x, num y, num r, uint32_t c);
    void Ring(num x, num y, num r, uint32_t c, num a = 0, num b = 6.3);
    void Draw(const Art& a, num x, num y, const Inks& inks, bool flip = false);      // art() on the page
    // Another pen on top of this one, its clear pixels left out.
    void Lay(const Pen& p, int x = 0, int y = 0);

private:
    void RectInt(int x0, int y0, int x1, int y1, uint32_t v);
    bool own_ = true;
};

}  // namespace games
