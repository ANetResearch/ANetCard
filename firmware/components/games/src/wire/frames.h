// The frames between the card and a computer (docs/link.md, section 4): the two that are sent all the time. Little endian, one after the other, no gaps.
#pragma once
#include <cstdint>
#include <cstring>

namespace games::wire {

constexpr int kVersion = 1, kMost = 180;
enum Kind : uint8_t { kHand = 1, kScene = 2, kHello = 3 };

// keys, one bit each
enum Key : uint16_t { kLeft = 1, kRight = 2, kUp = 4, kDown = 8, kA = 16, kB = 32, kSelect = 64 };
enum Event : uint8_t { eNone, eCast, eStrike, eUp, eDown, ePress, ePutDown, ePickUp };      // eCast: power 0..1000, bit 0 perfect, bit 1 from the side; eStrike: milliseconds, bite << 8 | force 0..255
enum Stage : uint8_t { gFree, gDrive, gCast, gFly, gWait, gBite, gFight, gLeader, gChoice };
enum Todo : uint8_t { tNone, tReel, tLet, tLeft, tRight, tUp, tDown, tStrike };
enum Feel : uint8_t { fNone, fNibble, fBite, fRunSoon, fJumpSoon, fTurnLeft, fTurnRight, fPressed, fHead, fStrain, fScrape, fEaten, fBroken, fTap, fKeep };

struct HandFrame {      // 38 bytes
    uint32_t time = 0; uint16_t keys = 0; int16_t wheel = 0; int8_t helm = 0, side = 0, lift = 0; int16_t look_x = 0, look_y = 0; uint8_t flags = 0;      // flags: 1 there is a motion sensor, 2 it lies still
    struct { uint8_t id = 0, kind = 0; uint16_t a = 0, b = 0; } events[3];
};
struct SceneFrame {     // 31 bytes
    uint8_t stage = 0, todo = 0, tension = 0, drag = 0, line = 0, strength = 0; uint16_t distance = 0, depth = 0; uint8_t speed = 0, heading = 0; int8_t fish = 0; uint16_t flags = 0;      // distance and depth in tenths of a metre
    struct { uint8_t id = 0, kind = 0, force = 0, sound = 0; } feels[3];
};

class Writer {
public:
    explicit Writer(uint8_t* to, uint8_t kind, uint16_t n) : p_(to) { U8(kVersion); U8(kind); U16(n); }
    void U8(int v) { p_[n_++] = static_cast<uint8_t>(v); }
    void U16(int v) { U8(v); U8(v >> 8); }
    void U32(uint32_t v) { U16(static_cast<int>(v & 0xffff)); U16(static_cast<int>(v >> 16)); }
    int n() const { return n_; }
private:
    uint8_t* p_; int n_ = 0;
};
class Reader {
public:
    Reader(const uint8_t* from, int n) : p_(from), n_(n) {}
    int U8() { return at_ < n_ ? p_[at_++] : (++at_, 0); }
    int U16() { const int a = U8(); return a | U8() << 8; }
    bool Good() const { return at_ <= n_; }
private:
    const uint8_t* p_; int n_, at_ = 0;
};

inline int Write(uint8_t* to, const HandFrame& h, uint16_t n) {
    Writer w(to, kHand, n); w.U32(h.time); w.U16(h.keys); w.U16(h.wheel); w.U8(h.helm); w.U8(h.side); w.U8(h.lift); w.U16(h.look_x); w.U16(h.look_y); w.U8(h.flags);
    for (const auto& e : h.events) { w.U8(e.id); w.U8(e.kind); w.U16(e.a); w.U16(e.b); }
    return w.n();
}
inline bool Read(const uint8_t* f, int n, SceneFrame* s) {
    Reader r(f, n); if (r.U8() != kVersion || r.U8() != kScene) return false; r.U16();
    SceneFrame q; q.stage = r.U8(); q.todo = r.U8(); q.tension = r.U8(); q.drag = r.U8(); q.line = r.U8(); q.strength = r.U8(); q.distance = r.U16(); q.depth = r.U16(); q.speed = r.U8(); q.heading = r.U8(); q.fish = static_cast<int8_t>(r.U8()); q.flags = r.U16();
    for (auto& e : q.feels) { e.id = r.U8(); e.kind = r.U8(); e.force = r.U8(); e.sound = r.U8(); }
    if (!r.Good()) return false;
    *s = q; return true;
}
}  // namespace games::wire
