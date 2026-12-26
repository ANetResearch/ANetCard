// The rooms of the palace: seven kinds, a floor of 8 x 4 tiles; what lies there and where one may not step (rooms.js). A tile is an index
// 0..31; signs on the floor: '.' floor, 'c' carpet, 'o' a place one falls into, '#' something that stands in the way.
#pragma once
#include <vector>

#include "games/parts.h"

namespace games::palace_ {

constexpr int kBeat = 32;      // steps of 1/60 s: 112.5 beats a minute
enum Type : uint8_t { kHall, kLibrary, kKitchen, kGreenhouse, kAttic, kCellar, kObservatory };
constexpr int kNames = 14;     // key loaf bell letter leaf cup glasses paw shell candle ticket watch photo star
constexpr int kWide = 6;       // columns of the plan

inline num Ease(num t) { const num u = 1 - Clamp(t); return 1 - u * u * u; }

// Some tiles, in order
template <int N> struct Tiles {
    int8_t n = 0, at[N] = {};
    constexpr void Add(int i) { at[n++] = static_cast<int8_t>(i); }
    constexpr const int8_t* begin() const { return at; }
    constexpr const int8_t* end() const { return at + n; }
    constexpr int operator[](int i) const { return at[i]; }
    constexpr int Find(int i) const { for (int k = 0; k < n; ++k) if (at[k] == i) return k; return -1; }
    constexpr bool Has(int i) const { return Find(i) >= 0; }
};
using Path = Tiles<32>;        // n = 0: there is no way

struct AroundTable {
    Tiles<4> v[32];
    constexpr AroundTable() { for (int i = 0; i < 32; ++i) { if ((i & 7) < 7) v[i].Add(i + 1); if (i < 24) v[i].Add(i + 8); if (i & 7) v[i].Add(i - 1); if (i > 7) v[i].Add(i - 8); } }
};
inline constexpr AroundTable kAround;
constexpr const Tiles<4>& Around(int i) { return kAround.v[i]; }

struct Room {
    int8_t cell[2] = {0, 0};   // column and floor in the plan
    uint8_t type = kHall;
    bool twice = false;        // it shares its place with another one
    bool echo = false, known = false, asked = false;
    uint8_t side = 0, kind = 0, pace = 0;      // side: 0 entered from the left, 1 from the right
    int8_t s = 0, t = 0, e = 0, first = -1;    // start, thing, way out, where the thing lies before the cat has it
    int n = 0, light = 0, wax = 0;
    uint32_t flowers = 0;      // one bit for each tile
    char map[32] = {};
    Path path{}, cat_way{};
    constexpr char At(int i) const { return i >= 0 && i < 32 ? map[i] : 0; }
};

struct FreeTile { bool operator()(char s, int = 0) const { return s != 'o' && s != '#'; } };
constexpr FreeTile Free;

// Steps from a tile to every other one; -1: no way there. open(sign, tile)
template <class F> void Reach(const char* map, int from, int8_t* d, F open) {
    Path q;
    for (int i = 0; i < 32; ++i) d[i] = -1;
    d[from] = 0; q.Add(from);
    for (int k = 0; k < q.n; ++k) for (int n : Around(q[k])) if (d[n] < 0 && open(map[n], n)) { d[n] = static_cast<int8_t>(d[q[k]] + 1); q.Add(n); }
}
// The shortest way from a to b, few corners; was: the direction in which it would like to begin
template <class F> Path Way(const char* map, int a, int b, F open, int was = 0) {
    int8_t d[32]; Path out;
    Reach(map, b, d, [&](char s, int i) { return i == a || open(s, i); });
    if (d[a] < 0) return out;
    out.Add(a);
    for (int at = a; at != b; out.Add(at)) {
        int n = -1;
        for (int z : Around(at)) if (d[z] == d[at] - 1) { if (n < 0) n = z; if (z == at + was) { n = z; break; } }
        was = n - at; at = n;
    }
    return out;
}
inline Path Way(const char* map, int a, int b) { return Way(map, a, b, Free); }

int Tune(int type, int n);     // the step of the scale for the nth right step
Room MakeRoom(Random& r, int type, int n, int side, int row, int kind);
// The place of a new room in the plan; false: there is none
bool Place(Random& r, const std::vector<Room>& rooms, int type, const Room& from, int8_t cell[2]);

// What one sees of a tile while the room shows itself, s steps since the light went on
bool Shows(const Room& q, int i, int s);
num Cloud(const Room& q, int s);      // the greenhouse: how far the shadow has come
num Shut(const Room& q, int s);       // the kitchen: how far the door of the refrigerator has closed
num Swing(const Room& q, int s);      // the cellar: where the lamp hangs
inline int Flash(int s) { constexpr char k[] = "000000003333300033333322222111111"; s %= 4 * kBeat; return s < 33 ? k[s] - '0' : 0; }      // the attic: 0..3
inline bool Flicker(int s) { return s > 3 && s < 20 && (s < 8 || s > 11); }                                                                    // a room one knows already

}  // namespace games::palace_
