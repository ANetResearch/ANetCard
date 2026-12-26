// What the games that exist only on the card have in common: whole steps, one picture, a pool of sparks, and how the hands lead.
#pragma once
#include <algorithm>
#include <cmath>

#include "games/game.h"
#include "games/parts.h"

namespace games::extra {

using fl = float;      // the processor of the card has them in hardware
constexpr fl kDt = 1.0f / 60, kPiF = 3.14159265f;
inline fl Lerp(fl a, fl b, fl t) { return a + (b - a) * t; }
inline fl Sat(fl v, fl a = 0, fl b = 1) { return std::min(b, std::max(a, v)); }
inline int R(fl v) { return static_cast<int>(std::floor(v + 0.5f)); }
inline int Part(fl t) { return static_cast<int>(Sat(t) * 256); }
inline uint32_t TintBy(uint32_t a, uint32_t b, int k) {      // k: Part(t), once for many pixels
    auto f = [&](int s) { const int u = a >> s & 255, v = b >> s & 255; return static_cast<uint32_t>(u + ((v - u) * k >> 8)); };
    return f(16) << 16 | f(8) << 8 | f(0);
}
inline uint32_t Tint(uint32_t a, uint32_t b, fl t) { return TintBy(a, b, Part(t)); }      // Mix, without halves

class Stepped : public Game {
public:
    void Run(num dt, HandSource& hands, Sink& out) final {
        rest_ = std::min(0.16, rest_ + dt);
        while (rest_ >= kStep) { rest_ -= kStep; t_ += kDt; Step(hands.Next(), out); if (over_) over_t_ += kDt; for (Spark& s : sparks_) if (s.life > 0) { s.x += s.vx * kDt; s.y += s.vy * kDt; s.vy += s.fall * kDt; s.life -= kDt; } }
    }
    Pen& Draw() final { Picture(pen_); return pen_; }
    bool Over() const final { return over_ && over_t_ > 0.9f; }

protected:
    explicit Stepped(uint32_t seed) : pen_(kViewW, kViewH), r_(seed) {}
    virtual void Step(const Hands& h, Sink& out) = 0;
    virtual void Picture(Pen& p) = 0;
    fl Rnd() { return static_cast<fl>(r_()); }
    fl Rnd(fl a, fl b) { return a + (b - a) * Rnd(); }
    int Pick(int n) { return std::min(n - 1, static_cast<int>(Rnd() * n)); }
    const Tones& LightAt(fl p) { if (std::fabs(p - light_p_) > 0.004f) light_p_ = p, light_ = Light(p); return light_; }

    struct Spark { fl x = 0, y = 0, vx = 0, vy = 0, fall = 0, life = 0, full = 1; uint32_t c = 0; uint8_t size = 1; };
    void Burst(fl x, fl y, int n, fl speed, fl life, uint32_t c, fl fall = 0, int size = 1) {
        for (int i = 0; i < n; ++i) { const fl a = (i + Rnd()) / n * 2 * kPiF, v = speed * Rnd(0.5f, 1); Fly(x, y, std::cos(a) * v, std::sin(a) * v, life * Rnd(0.6f, 1), c, fall, size); }
    }
    void Fly(fl x, fl y, fl vx, fl vy, fl life, uint32_t c, fl fall = 0, int size = 1) { Spark& s = sparks_[at_++ % kSparks]; s = {x, y, vx, vy, fall, life, life, c, static_cast<uint8_t>(size)}; }
    void Sparks(Pen& p, fl dx = 0, fl dy = 0) { for (const Spark& s : sparks_) if (s.life > 0 && (s.life > s.full * 0.35f || (static_cast<int>(s.life * 60) & 1))) p.Rect(R(s.x - dx), R(s.y - dy), s.size, s.size, s.c); }

    static constexpr int kSparks = 40;
    Pen pen_; Random r_;
    fl t_ = 0, over_t_ = 0; bool over_ = false;

private:
    num rest_ = 0; Spark sparks_[kSparks]; uint32_t at_ = 0; Tones light_{}; fl light_p_ = -1;
};

// sky in bands with edges set by hand
inline void Sky(Pen& p, const Tones& L, int to, int from = 0) {
    const int h = to - from, a = from + h * 2 / 5, b = from + h * 7 / 10;
    p.Rect(0, from, p.w, a - from, L.top); p.Rect(0, a, p.w, b - a, L.mid); p.Rect(0, b, p.w, to - b, L.low);
    const uint32_t ab = Tint(L.top, L.mid, 0.5f), bc = Tint(L.mid, L.low, 0.5f);
    p.Rect(0, a - 3, p.w, 3, ab); p.Rect(0, b - 3, p.w, 3, bc);
    for (int x = 0; x < p.w; x += 2) { p.Dot(x, a - 4, ab); p.Dot(x + 1, a, ab); p.Dot(x, b - 4, bc); p.Dot(x + 1, b, bc); }
}
// the stars of a night, always the same ones; k: how much of them is to be seen
inline void Stars(Pen& p, uint32_t sky, int to, fl k, fl t, int from = 0) {
    if (k <= 0) return;
    for (int i = 0; i < 34; ++i) { const uint32_t q = (i * 2654435761u) ^ 0x5bd1e995u; const int x = q % 160, y = (q >> 9) % 60; if (y + from >= to) continue; const fl b = k * (0.35f + 0.65f * ((q >> 17 & 7) / 7.0f)) * (0.8f + 0.2f * std::sin(t * (1 + (q >> 20 & 3)) + i)); p.Dot(x, y + from, Tint(sky, 0xfff6e2, b)); }
}

}  // namespace games::extra
