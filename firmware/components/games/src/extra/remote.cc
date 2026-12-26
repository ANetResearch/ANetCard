// "Remote": the card in the hands while the game runs on a computer (docs/link.md). It sends how it is held, swung and pressed, and shows, trembles and sounds
// what the other side tells it. The eyes stay on the computer: the display has one thing at a time, large enough for the corner of an eye.
#include "../angler/swing.h"
#include "../wire/frames.h"
#include "base.h"

namespace games {
using namespace extra;
const Meta kRemoteMeta = {"remote", "Remote", "遥控器", "", "", 0.7f, Meta::kBoth, true, false, true, true, true, true, true};

namespace remote_ {
using namespace wire;

// The rhythms of the motor, on and off in milliseconds (docs/link.md, 2.3). The same words as in the game of the card.
struct Rhythm { uint8_t n; uint16_t ms[8]; };
constexpr Rhythm kRhythms[] = {
    {0, {}}, {1, {14}}, {1, {90}}, {5, {20, 60, 20, 40, 20}}, {3, {30, 120, 30}}, {3, {30, 40, 60}}, {3, {60, 40, 30}}, {1, {18}}, {3, {40, 30, 110}},
    {7, {12, 28, 12, 22, 14, 18, 16}}, {7, {8, 12, 8, 12, 8, 12, 8}}, {8, {0, 700, 110, 5, 110, 5, 110, 70}}, {1, {55}}, {1, {12}}, {3, {50, 60, 25}}};
constexpr const char* kSounds[] = {"", "bob", "gulp", "drag", "splash", "tick", "tick", "", "count", "", "pluck", "", "pluck-low", "tick", "new"};

class Remote final : public Stepped {
public:
    explicit Remote(uint32_t seed) : Stepped(seed) {}
    int Score() const override { return 0; }
    void Rest(Sink& out) override { out.Wire(false); open_ = false; out.Hold(0, 0); }

    void Step(const Hands& h, Sink& out) override {
        if (!open_) { open_ = true; out.Wire(true); quiet_ = 9; }
        state_ = out.WireState();
        quiet_ += kDt;
        uint8_t f[kMost];
        for (int n; (n = out.WireTake(f, kMost)) > 0;) { SceneFrame s; if (Read(f, n, &s)) { Hear(s); quiet_ = 0; } }
        if (quiet_ > 1) { beats_ = 0; scene_.stage = gFree; scene_.todo = tNone; }      // the other side is silent: so is the card
        Sense(h, out);
        Beat(out);
        Tell(h, out);
        for (num& l : lamps) l *= 0.86;
        if (scene_.stage == gFight) for (int i = 0; i < 5; ++i) lamps[i] = Sat(scene_.tension / 255.0f * 5 - i);
        if (state_ == 2) lamps[5] = std::max(lamps[5], num{0.35});
    }

private:
    void Hear(const SceneFrame& s) {
        const bool fight = s.stage >= gFight && s.stage <= gLeader, was = scene_.stage >= gFight && scene_.stage <= gLeader;
        if (fight && !was) settle_ = 0.25f;      // how the card is held now is upright
        for (const auto& e : s.feels) {
            if (!e.kind || e.kind >= sizeof kRhythms / sizeof *kRhythms || Known(e.id)) continue;
            felt_[felt_at_++ & 7] = e.id;
            rhythm_ = e.kind; beats_ = kRhythms[e.kind].n; beat_ = 0; beat_t_ = 0; sound_ = true;
            if (e.kind == fBite) { bite_ = e.id; bite_t_ = 0; flash_ = 1; struck_ = false; }
            if (e.kind == fBroken || e.kind == fEaten) bite_ = 0;
        }
        scene_ = s;
    }
    bool Known(uint8_t id) const { for (uint8_t k : felt_) if (k == id) return true; return false; }

    void Sense(const Hands& h, Sink& out) {
        flash_ = std::max(0.0f, flash_ - kDt * 3);
        if (bite_) { bite_t_ += kDt; if (bite_t_ > 1.6f) bite_ = 0; }
        const bool armed = scene_.stage == gCast || state_ != 2;
        swing_.Settle(settle_ > 0 || (scene_.stage != gFight && scene_.stage != gLeader)); settle_ = std::max(0.0f, settle_ - kDt);
        swing_.Read(h.motion, h.motions, armed, h.a);
        tide::Cast c; bool cast = swing_.Free(&c);
        if (armed && !cast && swing_.Late()) { c = swing_.Let(); cast = true; }
        if (armed && !cast && a_ && !h.a && swing_.Moving()) { c = swing_.Let(); cast = true; }
        if (cast) { Note(eCast, R(c.power * 1000), c.perfect | c.side << 1); power_ = c.power; perfect_ = c.perfect; thrown_ = 1.6f; out.Rumble(60); out.Sound("whoosh"); }
        thrown_ = std::max(0.0f, thrown_ - kDt);
        const fl jerk = swing_.Jerk();
        if (bite_ && !struck_ && (jerk > tide::kSwing.jerk || (h.a && !a_))) {      // the hook is set: how long after the blow in the hand, and how hard
            struck_ = true; Note(eStrike, R(bite_t_ * 1000), bite_ << 8 | R(Sat(jerk / 450) * 255)); bite_ = 0; out.Sound("strike");
        }
        const bool up = swing_.LeanY() > 0.8f, down = swing_.LeanY() < -0.8f;
        if (up && !up_) Note(eUp, 0, 0);
        if (down && !down_) Note(eDown, 0, 0);
        up_ = up; down_ = down;
        const bool still = swing_.Quiet();
        still_t_ = still && !h.a && !h.b ? still_t_ + kDt : 0;
        const bool lies = still_t_ > 3;
        if (lies != lies_) { lies_ = lies; Note(lies ? ePutDown : ePickUp, 0, 0); }
        fl x, y; swing_.Aim(&x, &y); aim_x_ += x; aim_y_ += y; wheel_ += h.wheel;
        a_ = h.a;
    }
    void Note(uint8_t kind, int a, int b) { for (int i = 2; i > 0; --i) hand_.events[i] = hand_.events[i - 1]; hand_.events[0] = {static_cast<uint8_t>(++event_ ? event_ : ++event_), kind, static_cast<uint16_t>(a), static_cast<uint16_t>(b)}; fresh_ = 0.4f; }

    void Tell(const Hands& h, Sink& out) {
        const uint16_t keys = static_cast<uint16_t>(h.left * kLeft | h.right * kRight | h.up * kUp | h.down * kDown | h.a * kA | h.b * kB | h.select * kSelect);
        if (keys != hand_.keys || wheel_ != hand_.wheel || !swing_.Quiet()) fresh_ = std::max(fresh_, 0.25f);
        fresh_ = std::max(0.0f, fresh_ - kDt);
        shown_ = keys;
        if (state_ != 2 || (fresh_ <= 0 && ++skip_ % 6)) return;
        hand_.time = static_cast<uint32_t>(t_ * 1000); hand_.keys = keys; hand_.wheel = static_cast<int16_t>(wheel_);
        const auto part = [](fl v) { return static_cast<int8_t>(R(Sat(v, -1, 1) * 100)); };
        hand_.helm = lies_ ? 0 : part(h.tilt_x); hand_.side = lies_ ? 0 : part(swing_.LeanX()); hand_.lift = lies_ ? 0 : part(swing_.LeanY());
        hand_.look_x = static_cast<int16_t>(R(aim_x_ * 10)); hand_.look_y = static_cast<int16_t>(R(aim_y_ * 10));      // sums that run round, as the wheel: a lost frame loses nothing
        hand_.flags = static_cast<uint8_t>(swing_.Alive() | lies_ << 1);
        uint8_t f[kMost]; const int n = Write(f, hand_, ++count_);
        out.WireSend(f, n);
    }

    void Beat(Sink& out) {
        if (sound_) { sound_ = false; if (*kSounds[rhythm_]) out.Sound(kSounds[rhythm_]); }
        if (beat_ >= beats_) return;
        beat_t_ -= kDt * 1000; if (beat_t_ > 0) return;
        const int ms = kRhythms[rhythm_].ms[beat_]; if (!(beat_ & 1) && ms) out.Rumble(ms); beat_t_ += ms; ++beat_;
    }

    static void Arrow(Pen& p, int cx, int cy, int dx, int dy, uint32_t c) {      // a thick one, 40 pixels long
        for (int i = 0; i < 18; ++i) { const int w = i; const int x = cx + dx * (20 - i), y = cy + dy * (20 - i); if (dx) p.Rect(x, y - w, 1, 2 * w + 1, c); else p.Rect(x - w, y, 2 * w + 1, 1, c); }
        if (dx) p.Rect(std::min(cx + dx * 2, cx - dx * 20), cy - 7, 19, 15, c); else p.Rect(cx - 7, std::min(cy + dy * 2, cy - dy * 20), 15, 19, c);
    }

    void Picture(Pen& p) override {
        const uint32_t night = 0x17141c, ink = 0xf1e8d8, red = 0xe93024;
        if (state_ != 2) {      // the card and a computer, and something that goes to and fro between them
            p.Rect(0, 0, 160, 86, night);
            p.Rect(96, 24, 44, 30, 0x6b6472); p.Rect(98, 26, 40, 26, 0x28303c); p.Rect(114, 54, 8, 6, 0x6b6472); p.Rect(106, 60, 24, 2, 0x6b6472);
            p.Rect(98, 44, 40, 8, 0x35566a); for (int i = 0; i < 40; i += 5) p.Rect(98 + i, 43 + (static_cast<int>(t_ * 3) + i / 5) % 2, 3, 1, 0x9cc3c9);
            Face f; f.eyes = std::fmod(t_, 3.4f) < 0.12f ? Eyes::kShut : Eyes::kOpen; f.look[0] = 1; Smiley(p, 36, 62, f);
            for (int i = 0; i < 4; ++i) { const bool on = static_cast<int>(t_ * 3) % 5 == i; p.Rect(60 + i * 8, 38, 3, 3, on ? 0xffe2a0 : 0x3a363f); }
            if (state_ == 0) { p.Line(66, 30, 82, 48, red, 2); p.Line(82, 30, 66, 48, red, 2); }
            Keys(p, 0x3a363f, 0xffe2a0);
            return;
        }
        const uint8_t g = scene_.stage;
        if (g == gFight || g == gLeader) {
            const fl t = scene_.tension / 255.0f; const uint32_t c = t < 0.5f ? Tint(0x24506a, 0xc98a2e, t * 2) : Tint(0xc98a2e, 0xd02a20, (t - 0.5f) * 2);
            p.Rect(0, 0, 160, 86, t > 0.85f && std::fmod(t_, 0.2f) < 0.1f ? 0xff6a50 : c);
            const int cx = 80, cy = 40;
            switch (scene_.todo) {
                case tLeft: Arrow(p, cx, cy, -1, 0, ink); break;
                case tRight: Arrow(p, cx, cy, 1, 0, ink); break;
                case tUp: Arrow(p, cx, cy, 0, -1, ink); break;
                case tDown: Arrow(p, cx, cy, 0, 1, ink); break;
                case tLet: p.Ring(cx, cy, 20, ink); p.Ring(cx, cy, 19, ink); p.Ring(cx, cy, 18, ink); break;      // an open hand: let the line go
                case tReel: { p.Disc(cx, cy, 20, ink); p.Disc(cx, cy, 7, c); const fl a = t_ * 8; p.Disc(cx + std::sin(a) * 13, cy - std::cos(a) * 13, 4, c); break; }
                default: break;
            }
            Number(p, scene_.distance / 10, 6, 74, ink, 0x1c1b1f);
            p.Rect(100, 77, 54, 4, Tint(c, 0, 0.4f)); p.Rect(100, 77, scene_.strength * 54 / 255, 4, ink);
        } else if (g == gCast || thrown_ > 0) {
            p.Rect(0, 0, 160, 86, night); const fl k = thrown_ > 0 ? power_ : Sat(swing_.Back() / 90);
            for (int i = 0; i < 4; ++i) p.Ring(80, 42, 10 + i * 9, k * 4 > i ? (perfect_ && thrown_ > 0 ? 0xffe2a0 : ink) : 0x3a363f);
            if (thrown_ > 0) p.Disc(80, 42, 7, perfect_ ? 0xffe2a0 : ink);
            if (g == gFly) Number(p, scene_.distance / 10, 6, 74, ink, 0x1c1b1f);
        } else {
            p.Rect(0, 0, 160, 86, night); Face f; f.look[0] = shown_ & kRight ? 1 : shown_ & kLeft ? -1 : 0; f.look[1] = shown_ & kDown ? 1 : shown_ & kUp ? -1 : 0; f.eyes = lies_ ? Eyes::kShut : Eyes::kOpen; f.lean = hand_.helm / 100.0f * 3; Smiley(p, 80, 62, f);
            if (g == gDrive) { p.Rect(20, 74, 120, 1, 0x3a363f); p.Disc(80 + hand_.helm * 0.6f, 74, 4, ink); }
            Keys(p, 0x3a363f, 0xffe2a0);
        }
        if (flash_ > 0.3f && !struck_) p.Rect(0, 0, 160, 86, std::fmod(flash_, 0.2f) < 0.1f ? 0xffffff : red);
    }
    void Keys(Pen& p, uint32_t off, uint32_t on) {      // what is pressed is lit: the hand learns where it is
        const int x = 10, y = 74; auto c = [&](int k) { return shown_ & k ? on : off; };
        p.Rect(x - 6, y, 5, 5, c(kLeft)); p.Rect(x + 6, y, 5, 5, c(kRight)); p.Rect(x, y - 6, 5, 5, c(kUp)); p.Rect(x, y + 6, 5, 5, c(kDown)); p.Disc(148, y - 1, 5, c(kA)); p.Disc(134, y + 4, 5, c(kB));
    }

    tide::Swing swing_; SceneFrame scene_; HandFrame hand_;
    bool open_ = false, a_ = false, up_ = false, down_ = false, lies_ = false, perfect_ = false, struck_ = false, sound_ = false; int state_ = 0, wheel_ = 0, skip_ = 0, beats_ = 0, beat_ = 0, rhythm_ = 0; uint16_t count_ = 0, shown_ = 0;
    uint8_t event_ = 0, bite_ = 0, felt_[8] = {}; uint32_t felt_at_ = 0;
    fl quiet_ = 9, settle_ = 0, bite_t_ = 0, flash_ = 0, power_ = 0, thrown_ = 0, still_t_ = 0, fresh_ = 0, beat_t_ = 0, aim_x_ = 0, aim_y_ = 0;
};
}  // namespace remote_

Game* BeginRemote(uint32_t seed, int) { return new remote_::Remote(seed); }
void CoverRemote(Pen& p, num time) {
    const fl t = static_cast<fl>(time); p.Rect(0, 0, 72, 48, 0x232733); p.Rect(38, 8, 28, 20, 0x8a8388); p.Rect(40, 10, 24, 16, 0x28303c); p.Rect(40, 20, 24, 6, 0x35566a); p.Rect(49, 28, 6, 4, 0x8a8388); p.Rect(44, 32, 16, 2, 0x8a8388);
    for (int i = 0; i < 24; i += 4) p.Rect(40 + i, 19 + (static_cast<int>(t * 3) + i / 4) % 2, 2, 1, 0x9cc3c9);
    Face f; f.lean = std::sin(t * 3) * 1.5f; Smiley(p, 18, 42, f); for (int i = 0; i < 2; ++i) if (static_cast<int>(t * 3) % 3 > i) p.Ring(22, 24, 9 + i * 5, 0xffe2a0, -0.3f, 0.9f);
}
}  // namespace games
