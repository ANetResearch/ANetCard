// Short films between two pages: some seconds of enormous importance, and then it was only this. Each film is one function that paints the moment t of
// its time line and says what is heard and felt at which moment; the reel sees to the rest. Any key skips; after a few times a film begins near its end.
#pragma once
#include "app.h"
#include "globe.h"

namespace games::tide {
enum FilmId : uint8_t { fmWhere, fmVoyage, fmFilms };

struct Cues { struct { const char* s; int k; } hear[8]; int heard = 0, beat = -1; fl drone = 0; };      // what the picture left behind for the next step

class Reel {
public:
    App& g; Pen& p; const fl t, dt; const int n;      // t: now; n: what it is about (a fish, a place, a boat)
    Reel(App& a, Pen& pen, Cues& c, fl now, fl step, int about) : g(a), p(pen), t(now), dt(step), n(about), cues_(c) {}
    bool In(fl a, fl b) const { return t >= a && t < b; }
    fl Q(fl a, fl b) const { return Sat((t - a) / (b - a)); }                                   // how far between two moments
    fl Ease(fl a, fl b) const { const fl q = Q(a, b); return q * q * (3 - 2 * q); }              // begins and ends softly
    fl Rush(fl a, fl b) const { const fl q = Q(a, b); return q * q * q; }                        // slow, then all at once
    fl Land(fl a, fl b) const { const fl q = 1 - Q(a, b); return 1 - q * q * q; }                // all at once, then slow
    bool At(fl a) const { return t >= a && t - dt < a; }                                         // once
    void Hear(fl at, const char* s, int k = 0) const { if (At(at) && cues_.heard < 8) cues_.hear[cues_.heard++] = {s, k}; }
    void Beat(fl at, tide::Beat b) const { if (At(at)) cues_.beat = b; }
    void Say(fl at, const char* s, int k, tide::Beat b) const { Hear(at, s, k); Beat(at, b); }
    // on the picture
    void Black(uint32_t c = 0x030306) const { p.Rect(0, 0, p.w, p.h, c); }
    void Bars(fl q) const { const int h = R(10 * q); p.Rect(0, 0, p.w, h, 0); p.Rect(0, p.h - h, p.w, h, 0); }
    void Rays(fl cx, fl cy, fl from, uint32_t c, int many = 44) const;      // speed lines towards a point; new ones in every third picture
    void Flash(fl at, fl s, uint32_t c = 0xffffff) const { if (In(at, at + s)) { const fl k = 1 - (t - at) / s; for (int i = 0; i < p.w * p.h; ++i) p.data[i] = Tint(p.data[i] & 0xffffff, c, k) | kInk; } }
    void Title(const char* big, const char* small, fl from) const;           // the name of a place, letter by letter, and a line below it
    void Tremble(fl k) const;                                                // moves the whole picture
    void Drone(fl level) const { cues_.drone = level; }

private:
    Cues& cues_;
};
struct FilmRow { fl length, brief; void (*draw)(Reel& r); };      // brief: where it begins when it has been seen three times
extern const FilmRow kFilms[fmFilms];

// the hero, very near: x, y the middle of the face, s its width
struct Near { fl eyes = 1, look = 0, frown = 0, smile = 1, line = 1, body = 1, below = 0, lift = 0; };      // eyes: how far open; below: light from below
void DrawNear(Pen& p, fl x, fl y, fl s, const Near& f);
void DrawArm(Pen& p, fl x0, fl y0, fl x1, fl y1, fl w, fl light = 1);        // from the shoulder to the tip of the finger
void DrawStudy(Pen& p, const Earth& e, fl t, bool points);           // the room with the desk, the globe on it and the one who chooses
Page* NewFilm(App& a);
}  // namespace games::tide
