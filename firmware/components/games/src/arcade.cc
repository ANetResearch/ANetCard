#include "games/arcade.h"

#include <cstdio>
#include <cstring>

namespace games {
namespace {
// ms: the shelf slides; the cartridges fall into their slots, one after the other; its light travels, the label comes on; the cartridge goes in, its
// picture opens; the name stands, and leaves; one beat of the counting before it goes on; after the end no press counts
constexpr num kSlide = 200, kFall = 150, kNext = 50, kDawn = 420, kWake = 70, kOpen = 130, kPush = 120, kIris = 130, kName = 500, kAway = 250, kBeat = 200, kLock = 400;
constexpr int VW = kViewW, VH = kViewH, GY = 70, LW = 72, LH = 48, kWide = 80, kSlim = 12, kGap = 3, kLeft = 8, kStand = 4, kEdge = 137;
constexpr num kLift = 4;
int Lift(bool chosen, num lift) { return chosen ? Round(lift) : 0; }
}  // namespace

int ShelfIndex(const char* id) { for (int i = 0; i < kShelfCount; ++i) if (!std::strcmp(kShelf[i]->entry.meta.id, id)) return i; return -1; }

Arcade::Arcade(Host& host) : host_(host), pen_(VW, VH), label_(LW, LH) { open_[0] = from_[0] = 1; day_ = day_from_ = M().hour; }
Arcade::~Arcade() = default;
const char* Arcade::NameOf(int i) const { const Meta& m = kShelf[i]->entry.meta; return host_.Chinese() ? m.name_zh : m.name_en; }
const char* Arcade::UnitOf(int i) const { const Meta& m = kShelf[i]->entry.meta; return host_.Chinese() ? m.unit_zh : m.unit_en; }
const char* Arcade::State() const { static constexpr const char* k[] = {"shelf", "title", "run", "pause", "count", "over"}; return k[static_cast<int>(mode_)]; }
FootWords Arcade::Words(const char* right) const { return {host_.Chinese() ? "小游戏" : "Games", right, held_[4] || held_[6], held_[5]}; }
bool Arcade::BestLine(char* out, int size, int i) const {
    const int n = host_.Best(kShelf[i]->entry.meta.id); if (n <= 0) return false;
    char v[24]; Fill(v, sizeof v, UnitOf(i), n); std::snprintf(out, size, host_.Chinese() ? "最佳 %s" : "Best %s", v); return true;
}

// ---- the shelf ----
void Arcade::Open(num now) {
    on_shelf_ = true; push_at_ = woke_at_ = 0; fell_at_ = now; landed_ = 0; chosen_at_ = now - kSlide; day_from_ = day_ = M().hour; cam_from_ = cam_ = first_ * (kSlim + kGap);
    for (int i = 0; i < kShelfCount; ++i) open_[i] = from_[i] = i == at_;
}
void Arcade::Choose(int i, num now) {
    if (push_at_ || i == at_) return;
    if (i < 0 || i >= kShelfCount) { host_.Sound("tick", 0, 0.5f); return; }
    std::copy(open_, open_ + kShelfCount, from_); day_from_ = day_; cam_from_ = cam_; at_ = i; chosen_at_ = dawn_at_ = hop_at_ = now; woke_at_ = 0;
    // the chosen one keeps a neighbour on both sides as long as there is one
    first_ = std::clamp(first_, std::min(i + 1, kShelfCount - 1) - kStand + 1, std::max(0, i - 1)); first_ = std::clamp(first_, 0, std::max(0, kShelfCount - kStand));
    host_.Sound("count", i, 1);
}
void Arcade::Insert(num now) { if (push_at_) return; push_at_ = hop_at_ = now; host_.Sound("slot", 0, 1); }
std::unique_ptr<Game> Arcade::Fresh() { return std::unique_ptr<Game>(kShelf[at_]->entry.begin(host_.Seed() % 1000000000u, own_ ? 0 : host_.Best(M().id))); }
void Arcade::Clear() { game_.reset(); auto_ = nullptr; mode_ = Mode::kNone; name_out_ = 0; page_done_ = false; queued_ = 0; wheel_ = 0; std::fill(held_, held_ + 8, false); std::fill(seen_, seen_ + 8, false); }
void Arcade::Begin(num now) {
    const bool waits = !own_ && kept_ && kept_at_ == at_;
    Clear(); push_at_ = 0; last_.reset(); game_ = waits ? std::move(kept_) : Fresh(); if (!own_) kept_.reset();
    mode_ = waits ? Mode::kCount : Mode::kTitle; beat_ = -1; since_ = iris_at_ = hint_at_ = now; acted_ = waits; on_shelf_ = false;
    host_.Prepare(kShelf[at_]->sounds); host_.Senses(M().uses_tilt, M().uses_voice); if (M().uses_motion) host_.Motions(true);
}

// ---- a game ----
void Arcade::Rest() {
    if (!game_ || mode_ == Mode::kOver) return;
    game_->Rest(*this); const int n = game_->Score();
    if (M().endless && !own_ && n > host_.Best(M().id)) host_.KeepBest(M().id, n);
}
void Arcade::Swing(const Motion* m, int n) { if (mode_ != Mode::kRun) { swings_ = 0; return; } for (int i = 0; i < n && swings_ < static_cast<int>(sizeof swing_ / sizeof *swing_); ++i) swing_[swings_++] = m[i]; }
void Arcade::Play(num now) { if (mode_ == Mode::kTitle) name_out_ = now; mode_ = Mode::kRun; since_ = now; }
void Arcade::Pause(num now) { if (!game_ || mode_ == Mode::kPause || mode_ == Mode::kOver) return; host_.Hold(0, 0, 0); Rest(); mode_ = Mode::kPause; since_ = now; queued_ = 0; std::fill(seen_, seen_ + 8, false); }
void Arcade::GoOn(num now) { mode_ = Mode::kCount; beat_ = -1; since_ = now; }
void Arcade::Finish(num now) {
    host_.Hold(0, 0, 0); score_ = game_->Score(); const int was = own_ ? 0 : host_.Best(M().id);
    mode_ = Mode::kOver; since_ = now; new_best_ = was > 0 && score_ > was; shown_ = 0; page_done_ = false;
    if (!own_ && score_ > was) host_.KeepBest(M().id, score_);
    if (new_best_) host_.Rumble(60);
}
void Arcade::Again(num now) { auto_ = nullptr; game_ = Fresh(); name_out_ = 0; queued_ = 0; Play(now); host_.Sound("slot", 0, 1); }
void Arcade::Back(num now) {      // the picture closes into its cartridge
    const bool waits = game_ && mode_ != Mode::kOver && !own_;
    Rest(); host_.Sound("slot", 1, 1); host_.Hold(0, 0, 0); host_.Senses(false, false); if (M().uses_motion) host_.Motions(false);
    if (waits) kept_ = std::move(game_), kept_at_ = at_; else last_ = std::move(game_);
    Clear(); own_ = false; shut_at_ = now; on_shelf_ = true; woke_at_ = now - kOpen; fell_at_ = -1e9; landed_ = kMost; chosen_at_ = now - 1000; day_ = day_from_ = M().hour;
    for (int i = 0; i < kShelfCount; ++i) open_[i] = from_[i] = i == at_;
}
void Arcade::Close() { Rest(); if (M().uses_motion) host_.Motions(false); if (game_ && !own_ && mode_ != Mode::kOver) kept_ = std::move(game_), kept_at_ = at_; host_.Hold(0, 0, 0); host_.Senses(false, false); last_.reset(); own_ = false; Clear(); on_shelf_ = true; }
bool Arcade::Watch(const char* id, num now) {
    const int i = ShelfIndex(id); if (i < 0) return false;
    Close(); at_ = i; first_ = std::clamp(i - 1, 0, std::max(0, kShelfCount - kStand)); own_ = true; Open(now); Begin(now); return true;
}

// ---- hands ----
bool Arcade::Key(Button k, bool down, num now) {
    const int i = static_cast<int>(k);
    if (on_shelf_) {
        held_[i] = down; if (!down) return true;
        switch (k) {
            case Button::kLeft: case Button::kUp: Choose(at_ - 1, now); break;
            case Button::kRight: case Button::kDown: Choose(at_ + 1, now); break;
            case Button::kA: case Button::kStart: Insert(now); break;
            default: return false;
        }
        return true;
    }
    held_[i] = down;
    const bool pages = M().keeps_b && (mode_ == Mode::kRun || !down) && (k == Button::kB || k == Button::kSelect);
    if (i <= static_cast<int>(Button::kA) || pages) {
        if (queued_ < static_cast<int>(sizeof queue_)) queue_[queued_++] = static_cast<uint8_t>(i | (down ? 16 : 0));
        if (down) { point_ = false; acted_ = true; if (k == Button::kA) Pressed(now); }
        return true;
    }
    if (!down) return true;
    if (k == Button::kB) Back(now); else if (k == Button::kSelect) return false; else if (mode_ == Mode::kRun || mode_ == Mode::kCount) { Pause(now); host_.Sound("tick", 0, 1); } else Pressed(now);
    return true;
}
void Arcade::Pressed(num now) { if (mode_ == Mode::kTitle) Play(now); else if (mode_ == Mode::kPause) GoOn(now); else if (mode_ == Mode::kOver && now - since_ >= kLock) Again(now); }
void Arcade::Turn(int n, num now) { if (!n) return; if (on_shelf_) Choose(std::clamp(at_ + (n > 0 ? 1 : -1), 0, kShelfCount - 1), now); else { wheel_ += n; acted_ = true; } }
void Arcade::Point(bool down, bool lead, num x, num y, num now) {
    const bool press = down && !point_down_;
    if (on_shelf_) {
        point_down_ = down; if (!press) return;
        for (int i = 0; i < kShelfCount; ++i) if (y > 4 && y < 141 && x >= px_[i] * 2 - 3 && x < (px_[i] + pw_[i]) * 2 + 3 && x < kEdge * 2) { if (i == at_) Insert(now); else Choose(i, now); return; }
        return;
    }
    x_ = x; y_ = y; point_ = lead; point_down_ = down;
    if (press) { acted_ = true; if (mode_ == Mode::kTitle) Play(now); else if (mode_ == Mode::kPause || mode_ == Mode::kOver) { if (x < 110 && y > 138) Back(now); else Pressed(now); } }
}
Hands Arcade::Next() {
    if (own_) { if (mode_ == Mode::kOver) return {}; if (!auto_) auto_ = game_->Auto(); return auto_ ? auto_->Step() : Hands{}; }
    // one change of a key in one step: down now, up in the next
    int kept = 0; uint8_t done = 0;
    for (int i = 0; i < queued_; ++i) { const int k = queue_[i] & 15; if (done >> k & 1) queue_[kept++] = queue_[i]; else { done |= 1 << k; seen_[k] = queue_[i] & 16; } }
    queued_ = kept;
    Hands h; if (mode_ == Mode::kOver) return h;
    h.left = seen_[0]; h.right = seen_[1]; h.up = seen_[2]; h.down = seen_[3]; h.a = seen_[4];
    h.touch = true; h.point = point_; h.point_down = point_down_; h.x = x_; h.y = y_; h.wheel = wheel_; wheel_ = 0;
    h.tilt_x = tilt_x_; h.tilt_y = tilt_y_; h.loud = loud_;
    h.b = seen_[5]; h.select = seen_[7]; h.motion = swing_; h.motions = swings_; swings_ = 0;
    return h;
}

// ---- time ----
bool Arcade::Move(num dt, num now) { if (on_shelf_) MoveShelf(dt, now); else MoveGame(dt, now); return on_shelf_ || mode_ != Mode::kPause || now - since_ < 220; }
void Arcade::MoveGame(num dt, num now) {
    const num t = now - since_;
    switch (mode_) {
        case Mode::kTitle: if (t >= kName) Play(now); return;
        case Mode::kPause: case Mode::kNone: return;
        case Mode::kCount: { const int b = Floor(t / kBeat); if (b > beat_) { beat_ = b; if (b < 3) host_.Sound("count", b, 1); else Play(now); } return; }
        case Mode::kOver: if (M().page_of_its_own) return; break;
        default: break;
    }
    game_->Run(dt + 1e-7, *this, *this);
    if (game_->Over() && mode_ == Mode::kRun) Finish(now);
}
void Arcade::MoveShelf(num dt, num now) {
    const num k = EaseOut((now - chosen_at_) / kSlide), q = Clamp((now - dawn_at_) / kDawn);
    for (int i = 0; i < kShelfCount; ++i) open_[i] = from_[i] + ((i == at_) - from_[i]) * k;
    cam_ = cam_from_ + (first_ * (kSlim + kGap) - cam_from_) * k;
    day_ = day_from_ + (M().hour - day_from_) * q * q * (3 - 2 * q);
    // the smiley beside it: blinks, taps with a foot, hops when something is chosen
    const num h = now - hop_at_, s = Mod(now / 1000, 9);
    hop_ = h < 260 ? std::sin(h / 260 * kPi) * 5 : 0; blink_ = Mod(s, 3.7) < 0.14; tap_ = s > 6.2 && s < 8 && Cut(s * 5) % 2 == 1;
    // the cartridge goes down into its slot, with a short knock
    const num p = push_at_ ? now - push_at_ : -1;
    lift_ = p < 0 ? kLift * (0.4 + 0.6 * k) : kLift * std::max(0.0, 1 - p / 60); jolt_ = p >= 50 && p < 90 ? 1 : 0;
    for (int i = 0; i < kShelfCount; ++i) {
        const int slot = std::max(0, i - first_); const num t = now - fell_at_ - slot * kNext;
        fall_[i] = t < 0 ? 99 : t < kFall ? Round(74 * (1 - (t / kFall) * (t / kFall))) : t < kFall + 90 ? Round(1.6 * std::sin((t - kFall) / 90 * kPi)) : 0;
        if (t >= kFall && landed_ == slot && slot < kStand && i >= first_) { host_.Sound("count", slot, 0.5f); if (++landed_ == std::min(kStand, kShelfCount)) hop_at_ = now; }
    }
    if (!woke_at_ && now - chosen_at_ >= kWake && now - fell_at_ >= (at_ - first_) * kNext + kFall) { woke_at_ = now; label_t_ = 0; }
    if (woke_at_) label_t_ += dt;
    if (p >= kPush) Begin(now);
}

// ---- the display ----
void Arcade::DrawWall(const Tones& L, int from, int to) {
    Pen& p = pen_; const uint32_t c = L.back, d = Mix(c, L.low, 0.13); const num night = std::max(0.0, (day_ - 0.86) / 0.14);
    p.Rect(from, 0, to - from, GY, c);
    auto bar = [&](int x, int y, int w, uint32_t v) { const int a = std::max(x, from), b = std::min(x + w, to); if (b > a) p.Rect(a, y, b - a, 1, v); };
    // the light comes in at a slant through a window that one does not see: from the left in the morning, from the right at dusk
    const num s = Clamp((day_ - 0.5) / 0.38, -1, 1), slope = -s * 1.15, x0 = 40 - slope * 34 - s * 6; const uint32_t lit = Mix(c, L.low, 0.3 * (1 - night)), dim = Mix(c, L.low, 0.1 * (1 - night));
    if (night < 1) for (int y = 0; y < GY; ++y) { const int a = Round(x0 + slope * y); if (y == 30 || y == 31) { bar(a, y, 80, dim); continue; } bar(a, y, 80, lit); bar(a + 38, y, 3, dim); }
    for (int j = 0; j < 7; ++j) for (int x = 4 + (j % 2) * 6; x < VW; x += 12) if (x >= from && x < to) p.Dot(x, 5 + j * 9, d);
}
void Arcade::DrawCartridge(const Tones& L, int i) {
    Pen& p = pen_; const Cartridge& c = *kShelf[i]; const int x = px_[i], w = pw_[i], lift = Lift(i == at_, lift_), up = static_cast<int>(fall_[i]); const num k = open_[i]; const bool chosen = i == at_, wide = w > 26;
    box_[i].wide = false;
    if (up > 66 || x + w < -3 || x > kEdge + 4) return;
    const int h = Round(53 + 5 * k), y = GY - h - lift - up; const num far = 0.16 + 0.26 * L.warm;
    auto tone = [&](uint32_t v) { return chosen ? Mix(v, L.low, 0.06 + 0.1 * L.warm) : Mix(Mix(v, L.low, 0.1), L.back, far); };
    const uint32_t face = tone(c.shell.face), edge = tone(c.shell.edge), shade = tone(c.shell.shade), line = Mix(kCardInk, L.back3, 0.25), dark = Mix(L.back, 0, 0.24); const int cut = Round(2 + 5 * k);
    // its shadow on the wall, and the contacts that go into the board
    p.Rect(x + w, y + 3, 2, h - 3 + lift, dark);
    const int out = up > 3 ? 4 : lift;
    if (out > 0) { const int m = wide ? 8 : 2, a = x + m, b = w - 2 * m; if (lift) p.Rect(x + 2, y + h, w - 2, lift, dark); if (b > 0) { p.Rect(a, y + h, b, out, line); for (int u = wide ? 2 : 1; u < b - 1; u += wide ? 4 : 3) p.Rect(a + u, y + h, 2, out - 1, tone(0xd0a468)); } }
    for (int j = 0; j < h; ++j) {
        const int l = j < cut ? cut - j : 0, r = j == 0 ? 2 : j == 1 ? 1 : 0;
        p.Rect(x + l, y + j, w - l - r, 1, j ? face : line); p.Dot(x + l, y + j, line); p.Dot(x + w - 1 - r, y + j, line);
        if (j) { p.Dot(x + l + 1, y + j, edge); p.Dot(x + w - 2 - r, y + j, shade); }
    }
    p.Rect(x + cut + 1, y + 1, w - cut - 4, 1, edge); p.Rect(x, y + h - 1, w, 1, line);
    if (!std::strcmp(c.entry.meta.id, "run")) p.Rect(x + 1, y + h - (wide ? 3 : 7), w - 2, wide ? 2 : 6, shade);
    for (int j : {3, 5}) p.Rect(x + (wide ? 14 : 3), y + j, w - (wide ? 28 : 6), 1, shade);
    // the window: the label, or the sign on the back
    const int m = wide ? 4 : 2, wx = x + m, wy = y + (wide ? 7 : 9), ww = w - 2 * m, wh = wide ? LH : 25;
    p.Rect(wx - 1, wy - 1, ww + 2, wh + 2, tone(0x857c80)); p.Rect(wx, wy, ww, wh, 0x0c0b0e);
    if (!wide) { Inks t; for (char n = 'a'; n <= 'z'; ++n) if (c.inks.Has(n)) t.Set(n, tone(c.inks[n])); p.Draw(c.sign, x + ((w - c.sign.w) >> 1), wy + ((wh - c.sign.h) >> 1), t); p.Rect(x + 3, y + h - 12, w - 6, 1, shade); p.Rect(x + 3, y + h - 10, w - 6, 1, shade); }
    box_[i] = {wx, wy, ww, std::min(wh, GY - wy), wide};
}
// the picture of a game through the window of its cartridge (k = 0) or on the whole display (k = 1)
void Arcade::Through(Pen& from, num k, int dy) {
    pen_.fine = from.fine;
    const auto& b = box_[at_]; const int x0 = Round(b.x * (1 - k)), y0 = Round(b.y * (1 - k)) + dy, x1 = Round(b.x + b.w + (VW - b.x - b.w) * k), y1 = Round(b.y + b.h + (VH - b.y - b.h) * k) + dy;
    for (int y = std::max(0, y0); y < std::min(VH, y1); ++y) if (x1 > x0) std::memcpy(pen_.data + y * VW + x0, from.data + y * VW + x0, static_cast<size_t>(x1 - x0) * 4);
}
void Arcade::DrawShelf(num now) {
    Pen& p = pen_; const Tones L = Light(day_);
    num x = kLeft + 2.5 * std::max(0, 4 - kShelfCount) - cam_;
    for (int i = 0; i < kShelfCount; ++i) { const num w = kSlim + (kWide - kSlim) * open_[i]; const int a = Round(x), b = Round(x + w); px_[i] = a; pw_[i] = b - a; x += w + kGap; }
    DrawWall(L, 0, VW);
    for (int i = 0; i < kShelfCount; ++i) if (i != at_) DrawCartridge(L, i);
    DrawCartridge(L, at_);
    // the board ends here, and the smiley stands in front of the wall beside it
    if (kShelfCount > kStand) { DrawWall(L, kEdge, VW); if (cam_ < (kShelfCount - kStand) * (kSlim + kGap) - 1) p.Rect(kEdge, 20, 1, GY - 20, Mix(L.back, 0, 0.24)); }
    Face f; f.face = -1; f.eyes = blink_ ? Eyes::kShut : Eyes::kOpen; f.mouth = hop_ ? Mouth::kOpen : Mouth::kSmile; f.pose = hop_ > 1 ? Pose::kJump : Pose::kStand; f.leg = tap_;
    Smiley(p, 148, GY - Round(hop_), f);
    p.Rect(0, GY, VW, VH - GY, L.ground); p.Rect(0, GY, VW, 1, L.edge); p.Rect(0, GY + 1, VW, 1, Mix(L.edge, L.ground, 0.55));
    // the label comes on like a display: from a line in its middle
    const auto& b = box_[at_]; const num shut = (now - shut_at_) / kIris; const bool waits = kept_ && kept_at_ == at_;
    const int h = woke_at_ ? 2 * Round(b.h * EaseOut((now - woke_at_) / kOpen) / 2) : 0;
    if ((last_ || waits) && shut < 1) Through((waits ? kept_ : last_)->Draw(), 1 - EaseOut(shut), 0);
    else {
        last_.reset();
        if (waits && b.wide) {
            Through(kept_->Draw(), 0, 0);
            for (int u : {-8, 2}) { p.Rect(b.x + b.w / 2 + u - 1, b.y + b.h / 2 - 9, 8, 18, kCardInk); p.Rect(b.x + b.w / 2 + u, b.y + b.h / 2 - 8, 6, 16, kCardWhite); }
        } else if (h > 0 && b.wide) {
            kShelf[at_]->entry.cover(label_, label_t_);
            const int sx = (LW - b.w) >> 1, sy = (LH - h) >> 1, ty = b.y + (b.h - h) / 2;
            for (int v = 0; v < h; ++v) for (int u = 0; u < b.w; ++u) p.Dot(b.x + u, ty + v, label_.data[(sy + v) * LW + sx + u] & 0xffffff);
        }
    }
    DrawSign(p, Mark::kA, 143, 74, held_[4] || push_at_ > 0);
    const int dy = Round((1 - Clamp((now - chosen_at_) / 90)) * 3); Script s; s.align = Align::kLeft; s.e = 0; Letters(p, NameOf(at_), 9, 83 + dy, 1, s);
    char best[40]; if (BestLine(best, sizeof best, at_)) {
        const int room = 124 - LettersWidth(NameOf(at_)); const int n = host_.Best(M().id);
        if (LettersWidth(best) > room) Fill(best, sizeof best, UnitOf(at_), n);
        if (LettersWidth(best) > room) std::snprintf(best, sizeof best, "%d", n);
        s.align = Align::kRight; s.ink = 0xa79ea4; Letters(p, best, 138, 83 + dy, 1, s);
    }
    if (jolt_) for (int y = VH - 1; y > 0; --y) std::memcpy(p.data + y * VW, p.data + (y - 1) * VW, VW * 4);
}
Pen& Arcade::Draw(num now) {
    pen_.fine = nullptr; pen_.fine_x = pen_.fine_y = 0;
    if (on_shelf_ || !game_) { DrawShelf(now); return pen_; }
    Pen& p = pen_; const num t = now - since_, iris = (now - iris_at_) / kIris; const bool zh = host_.Chinese();
    if (mode_ == Mode::kOver && M().page_of_its_own) {
        if (game_->LastPage(p, t, *this, zh)) page_done_ = true;
        if (page_done_) DrawFoot(p, Words(zh ? "再来" : "Again"), 1, 0);
        return p;
    }
    Pen& g = game_->Draw();
    const bool named = name_out_ && now - name_out_ < kAway, hint = !own_ && !acted_ && iris >= 1 && now - hint_at_ < 7000;
    p.fine = g.fine;
    if (iris >= 1 && mode_ == Mode::kRun && (game_->shake_x || game_->shake_y)) {      // the edge that comes free stays as it was
        const int sx = game_->shake_x, sy = game_->shake_y, x0 = std::max(0, sx), n = VW - std::abs(sx); p.fine_x = 2 * sx; p.fine_y = 2 * sy;
        for (int y = std::max(0, sy); y < std::min(VH, VH + sy); ++y) std::memcpy(p.data + y * VW + x0, g.data + (y - sy) * VW + x0 - sx, n * 4);
        if (named) DrawName(p, NameOf(at_), 1, (now - name_out_) / kAway);
        return p;
    }
    if (iris >= 1 && mode_ == Mode::kRun && !named && !hint) return g;      // nothing stands over it
    if (iris < 1) Through(g, EaseOut(iris), 0); else std::memcpy(p.data, g.data, VW * VH * 4);
    if (mode_ == Mode::kTitle) { if (iris >= 1) DrawName(p, NameOf(at_), (t - kIris) / 120, 0); } else if (named) DrawName(p, NameOf(at_), 1, (now - name_out_) / kAway);
    if (hint && (mode_ == Mode::kTitle || mode_ == Mode::kRun)) DrawHint(p, M().hands, now - hint_at_);
    if (mode_ == Mode::kPause) DrawPaused(p, zh ? "暂停" : "Paused", Words(zh ? "继续" : "Go on"), t);
    if (mode_ == Mode::kCount) DrawCount(p, t / kBeat);
    if (mode_ == Mode::kOver && t > 240) { char best[40]; const bool b = !own_ && BestLine(best, sizeof best, at_); shown_ = DrawEnd(p, {t - 240, score_, UnitOf(at_), b ? best : nullptr, new_best_, Words(zh ? "再来" : "Again"), shown_}, *this); }
    return p;
}
void Arcade::Lamps(num o[6], num now) const {
    const num t = now - since_; std::fill(o, o + 6, 0.0);
    if (on_shelf_) { const num q = at_ * 4.0 / std::max(1, kShelfCount - 1), h = now - hop_at_; for (int i = 0; i < 5; ++i) o[i] = 0.5 * std::max(0.0, 1 - std::fabs(i - q)) + (h < 200 ? 0.3 * (1 - h / 200) : 0); }
    else if (mode_ == Mode::kTitle) for (int i = 0; i < 5; ++i) o[i] = t < i * 70 ? 0 : std::max(0.0, 1 - (t - i * 70) / 320);
    else if (mode_ == Mode::kCount) { const int b = Floor(t / kBeat); for (int i = 0; i < 5; ++i) o[i] = std::abs(i - 2) <= b ? 0.75 : 0; }
    else if (mode_ == Mode::kPause) o[2] = 0.3;
    else if (game_) { for (int i = 0; i < 6; ++i) o[i] = Clamp(game_->lamps[i]); if (mode_ == Mode::kOver && new_best_ && t > 660 && t < 2200) for (int i = 0; i < 5; ++i) o[i] = std::max(0.0, 1 - std::fabs(Mod((t - 660) / 90, 8) - i) * 0.5); }
}

}  // namespace games
