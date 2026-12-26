// One day of "Small things": where the ground is, what stands in the way and what lies about, from first light to night, past five places.
// Made from a seed. Lengths in pixels of the picture; heights are counted upwards from the ground. (game/day.js)
#pragma once
#include "games/parts.h"

namespace games::small_ {

enum Place : uint8_t { kKitchen, kStation, kWorkshop, kHarbour, kCafe, kPlaces };

// A list with a fixed end: what finds no room is left out.
template <class T, int N> struct List {
    T v[N];
    int n = 0;
    void Add(const T& t) { if (n < N) v[n++] = t; }
    template <class F> void Keep(F f) { int k = 0; for (int i = 0; i < n; ++i) if (f(v[i])) { if (k != i) v[k] = v[i]; ++k; } n = k; }
    int size() const { return n; }
    T* begin() { return v; }
    T* end() { return v + n; }
    const T* begin() const { return v; }
    const T* end() const { return v + n; }
    const T& operator[](int i) const { return v[i]; }
};

struct Item { int x, h; uint8_t kind; };            // a small thing; its place in the list is its number
struct Piece { int x, w, h; Place place; };         // a crate, a board, a puddle, a gap
struct Stretch { int from, to; };

struct Day {
    explicit Day(uint32_t seed);
    uint32_t seed;
    List<Item, 32> things;      // at most 28
    List<Piece, 16> boxes;      // 13; each list from left to right
    List<Piece, 4> boards;      // 3
    List<Piece, 12> puddles;    // 9
    List<Piece, 4> gaps;        // 2
    Stretch places[kPlaces];
    int home = 0, length = 0;   // the chair at the cafe where the day ends; the end of the picture
};

}  // namespace games::small_
