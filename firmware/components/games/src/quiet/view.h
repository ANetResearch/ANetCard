// The picture of "Quiet" (view.js). Behind: sky, town and roof (scene.h); before it what comes, the face, and as few signs as possible: the moon that
// fills, the number at the upper right, and the red badge that everybody knows.
#pragma once
#include "art.h"
#include "rules.h"
#include "scene.h"

namespace games::quiet_ {

constexpr num kFalls = 0.3, kStrikes = 2.45, kLies = 3;     // the end, seconds after the last hit: they fall, the cat strikes the number off, and lies down

class View {
public:
    explicit View(World& w);
    void Update(num dt);                                    // after each step of the world
    Pen& Draw();
    num lamps[6] = {};

private:
    struct Ghost : Thing { How how = How::kNone; num t = 0, wait = 0, life = 1; };      // what is over and still to be seen
    struct Bit { num x, y, vx, vy, g, t, life; char c; int s; };                        // sparks, dust
    struct Circle { num x, y, t, life; int v; };                                        // rings of calm
    struct Sip { num x, y, t, life, s; };                                               // small lights on their way to the moon
    struct Cat { num x, y; int v; num vy, t; int sits; };                               // the cat on the roof, when it goes by
    struct Star { const Thing* q; uint32_t id; num x, y; };                             // where a star of the night comes from
    template <class T, int N> struct Row {      // what is over leaves the row
        T a[N]; int n = 0;
        void Add(const T& v) { if (n < N) a[n++] = v; }
        void Keep() { int k = 0; for (int i = 0; i < n; ++i) if (a[i].t < a[i].life) { if (k != i) a[k] = a[i]; ++k; } n = k; }
        T* begin() { return a; } T* end() { return a + n; }
    };

    void Spark(num x, num y, num vx, num vy, num life, char c = 'w', num g = 0, int s = 1) { bits_.Add({x, y, vx, vy, g, 0, life, c, s}); }
    void Rays(int n, num x, num y, num r, num v, num life, char c = 'w', num a = 0.3, num d = 0);
    void Leaves(const Thing& q, How how, num vx, num vy, num life = 1, num wait = 0, num s = -1);
    void Happens(const Event& e);
    void SipFrom(num x, num y, int n);
    void Strolls(num dt);
    void Burst(const Thing& q) { Leaves(q, How::kStruck, (q.x - w_.x) * 5, -70); }
    void ToSleep(const Thing* const* things, int n, How how);
    void Sleeps(Ghost& g, num dt);
    void Lights(num dt);

    void Spread(int side);
    void Stars();
    void DrawCircle(const Circle& c);
    void Quietly(const Thing& q);
    void Umbrella(int x, int y);
    void DrawThing(const Thing& q, const Colors& c, num a = 1, bool still = false);
    void Tray(const Thing& q, const Colors& c);
    void Numeral(const Thing& q, const Colors& c, bool still);
    void Talk(const Thing& q, const Colors& c, num a, bool still);
    void Phone(const Thing& q, const Colors& c, bool still);
    void Box(const Thing& q, const Colors& c, bool still);
    void Dashes(int x, int y, int w, int h, uint32_t c);
    void Window(const Thing& q, const Colors& c);
    void Sheet(int x, int y, int w, int h, const Colors& c, int look);
    void Cross(int x, int y, const Colors& c, bool on);
    void DrawGhost(const Ghost& g);
    void Smiles(int x, int y, uint32_t c);
    void Friends(const Ghost& g);
    void Blow();
    void Walks();
    void Black(const Sprite& s, int x, int y, bool flip);
    void Face();
    void Heap();
    void Lies(int i, num t, const Colors& c);
    void Many(int x, int y);
    void Key(int x, int y);
    void Count();
    void Jolt();

    World& w_; Pen pen_{kViewW, kViewH}, num_{44, 12}; Scene day_, dark_; const Tones* tones_ = nullptr; Random r_;
    Row<Bit, 90> bits_; Row<Ghost, 96> ghosts_; Row<Circle, 16> circles_; Row<Sip, 48> sips_;
    Cat cat_ = {}; bool has_cat_ = false;
    num t_ = 0, side_ = 0, light_ = 0, iris_ = 0;           // iris: the night that comes before its time, how far it has spread
    num shake_ = 0, pop_ = 9, joy_ = 9, phew_ = 9, wince_ = 9, blink_ = 2, tail_ = 0, vx_ = 0, vy_ = 0, moon_, waits_ = 0, asleep_ = 0, beam_ = 9;
    num no_ = 9, ends_ = -1, cat_t_ = 9, wind_ = 9, paw_ = 0, flash_ = 0, runs_ = 9, night_ = 9, from_x_ = 0, from_y_ = 0;
    int shown_ = -1, num_w_ = 0, form_ = 0, form_t_ = 0, gust_ = 1, paw_x_ = 1; bool woken_ = false;
    What has_ = What::kStar;                                // what was collected last
    Star from_[kMaxThings]; int from_n_ = 0; bool from_face_ = false;
    Colors faded_ = kPlain, rim_ = kPlain;
};

}  // namespace games::quiet_
