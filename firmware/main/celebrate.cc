// The new-friend celebration; see celebrate.h.
#include "celebrate.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <esp_random.h>

#include "fx.h"
#include "gfx.h"
#include "i18n.h"
#include "power.h"
#include "readfont.h"
#include "look.h"

namespace celebrate {
namespace {

using ui::Rect;

constexpr float kPi = 3.14159265f;
constexpr int kAvatar = 64;
constexpr int kAvatarY = 46;
constexpr int kLeftX = 52;                          // final positions
constexpr int kRightX = gfx::kWidth - 52 - kAvatar;
constexpr float kGravity = 240.0f;                  // px/s²
constexpr int kParticles = 64;

// Brand palette: whites and greys with a little brand red.
constexpr gfx::Color kColors[] = {
    gfx::kWhite, look::kFg, gfx::kGray300, look::kMuted, look::kPrimary, gfx::kWhite, gfx::kGray400,
};
constexpr int kColorCount = sizeof(kColors) / sizeof(kColors[0]);

float Random(float lo, float hi) { return lo + (hi - lo) * (esp_random() % 10000) / 10000.0f; }

struct Particle {
    float x, y, vx, vy;
    float angle, spin;      // flip of a paper strip: its width follows cos(angle)
    float sway, phase;      // flutter while falling
    float delay;            // seconds before it appears
    uint8_t color, shape;   // shape: 0 strip, 1 dot, 2 diamond
    uint8_t w, h;
    bool live;
};

// Smooth step from 0 to 1 with a small overshoot (enter motion).
float Back(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float c = 1.6f;
    const float u = t - 1.0f;
    return 1.0f + (c + 1.0f) * u * u * u + c * u * u;
}

class CelebratePage : public ui::Page {
public:
    const char* Name() const override { return "celebrate"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    bool CursorVisible() const override { return false; }
    uint32_t IdleTimeoutMs() const override { return 20000; }

    void Open(const char* name, const char* card, const avatar::Code* peer, const avatar::Code& mine, const char* aid) {
        std::snprintf(name_, sizeof(name_), "%s", name && name[0] ? name : card);
        std::snprintf(card_, sizeof(card_), "%s", card ? card : "");
        std::snprintf(aid_, sizeof(aid_), "%s", aid ? aid : "");
        peer_ = peer ? *peer : avatar::Default();
        mine_ = mine;
        clock_ = 0.0f;
        opened_ = false;
        if (!parts_) parts_ = static_cast<Particle*>(std::calloc(kParticles, sizeof(Particle)));
        Seed();
        fx::Play(fx::Cue::kCelebrate);
        power::Touch();   // the whole screen time, from here into the chat
        if (ui::TopPage() != this) ui::Push(this, false);
        std::printf("HC celebrate name=\"%s\" card=%s\n", name_, card_);
    }

    void SetOpen(void (*open)(const char*)) { open_ = open; }

    void Removed() override {
        std::free(parts_);
        parts_ = nullptr;
        avatar::Release();
    }

    bool Update(float dt) override {
        dt = std::min(dt, 0.05f);
        clock_ += dt;
        const float drag = std::exp(-1.1f * dt);
        any_live_ = false;
        for (int i = 0; parts_ && i < kParticles; ++i) {
            Particle& p = parts_[i];
            if (!p.live) continue;
            if (p.delay > 0.0f) {
                p.delay -= dt;
                any_live_ = true;
                continue;
            }
            p.vx *= drag;
            p.vy = p.vy * drag + kGravity * dt;
            // Paper falls slowly once the burst is spent.
            if (p.shape == 0 && p.vy > 70.0f) p.vy = 70.0f + (p.vy - 70.0f) * 0.9f;
            p.x += (p.vx + p.sway * std::sin(clock_ * 5.0f + p.phase)) * dt;
            p.y += p.vy * dt;
            p.angle += p.spin * dt;
            if (p.y > gfx::kHeight + 8 || p.x < -12 || p.x > gfx::kWidth + 12) p.live = false;
            else any_live_ = true;
        }
        // Then straight into the chat with the new friend: talking is the
        // next thing to do, and the way there should not have to be found.
        if (clock_ > 3.4f && !opened_ && open_ && aid_[0]) {
            opened_ = true;
            ui::Pop(false);
            open_(aid_);
            return false;
        }
        // Moving until the confetti has fallen and the avatars have settled.
        return any_live_ || clock_ < 1.2f || (clock_ > 2.0f && !hint_drawn_);
    }

    void Draw() override {
        // Title.
        const anet_font_t& big = readfont::Pager();
        gfx::TextCentered(big, gfx::kWidth / 2, 4, T("Friend added", "已成为好友"), gfx::kWhite);

        // The avatars slide in from the edges and meet their places.
        const float in = Back(clock_ / 0.6f);
        const int left = static_cast<int>(-kAvatar + (kLeftX + kAvatar) * in);
        const int right = static_cast<int>(gfx::kWidth + (kRightX - gfx::kWidth) * in);
        // The ANet link: two strokes grow towards the middle, then a node lights.
        const int cy = kAvatarY + kAvatar / 2;
        const int from = kLeftX + kAvatar + 6, to = kRightX - 6, mid = (from + to) / 2;
        const float grow = std::clamp((clock_ - 0.45f) / 0.35f, 0.0f, 1.0f);
        if (grow > 0.0f) {
            const int reach = static_cast<int>((mid - from) * grow);
            gfx::Fill(from, cy - 1, reach, 3, look::kFg);
            gfx::Fill(to - reach, cy - 1, reach, 3, look::kFg);
        }
        if (clock_ > 0.8f) {
            const float pulse = std::clamp((clock_ - 0.8f) / 0.25f, 0.0f, 1.0f);
            const int r = static_cast<int>(3 + 4 * Back(pulse));
            gfx::Disc(mid, cy, r + 2, gfx::kBlack);
            gfx::Disc(mid, cy, r, look::kFg);
        }
        avatar::Draw(mine_, left, kAvatarY, kAvatar, gfx::kBlack, static_cast<uint32_t>(clock_ * 1000));
        avatar::Draw(peer_, right, kAvatarY, kAvatar, gfx::kBlack, static_cast<uint32_t>(clock_ * 1000) + 1700);

        // Who.
        char line[64];
        if (card_[0] && std::strcmp(name_, card_) != 0) {
            std::snprintf(line, sizeof(line), T("%s · Card %s", "%s · 卡片 %s"), name_, card_);
        } else {
            std::snprintf(line, sizeof(line), T("Card %s", "卡片 %s"), name_);
        }
        gfx::TextCentered(kFontUi, gfx::kWidth / 2, 118, line, gfx::kWhite);
        hint_drawn_ = clock_ > 1.2f;
        if (hint_drawn_) {
            gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 148, T("A Message    B Back", "A 发消息    B 返回"),
                              gfx::kGray500);
        }

        // Confetti over everything.
        for (int i = 0; parts_ && i < kParticles; ++i) {
            const Particle& p = parts_[i];
            if (!p.live || p.delay > 0.0f) continue;
            const gfx::Color c = kColors[p.color];
            const int x = static_cast<int>(p.x), y = static_cast<int>(p.y);
            switch (p.shape) {
                case 0: {   // a strip turning over: its width breathes with the flip
                    const float k = std::fabs(std::cos(p.angle));
                    const int w = std::max(1, static_cast<int>(p.w * k + 0.5f));
                    // Tilt: the strip leans one way or the other as it turns.
                    const int lean = std::sin(p.angle * 0.5f) > 0 ? 1 : -1;
                    gfx::Fill(x - w / 2, y, w, p.h / 2, c);
                    gfx::Fill(x - w / 2 + lean, y + p.h / 2, w, p.h - p.h / 2, c);
                    break;
                }
                case 1:
                    gfx::Disc(x, y, p.w / 2, c);
                    break;
                default: {   // diamond
                    const int r = p.w / 2;
                    for (int dy = -r; dy <= r; ++dy) {
                        const int half = r - std::abs(dy);
                        gfx::Fill(x - half, y + dy, half * 2 + 1, 1, c);
                    }
                    break;
                }
            }
        }
    }

    int FocusCount() const override { return 1; }
    Rect FocusRect(int) const override { return {0, 0, gfx::kWidth, gfx::kHeight}; }
    void Activate(int) override {
        if (opened_) return;
        opened_ = true;
        ui::Pop(false);
        if (open_ && aid_[0]) open_(aid_);
    }

private:
    bool opened_ = false;
    void Seed() {
        // Two bursts, one from each avatar (up and outwards), then a shower
        // from above.
        for (int i = 0; parts_ && i < kParticles; ++i) {
            Particle& p = parts_[i];
            p.live = true;
            p.color = static_cast<uint8_t>(esp_random() % kColorCount);
            const int pick = esp_random() % 10;
            p.shape = pick < 6 ? 0 : pick < 8 ? 1 : 2;
            p.w = static_cast<uint8_t>(p.shape == 0 ? Random(4, 7) : Random(3, 6));
            p.h = static_cast<uint8_t>(p.shape == 0 ? Random(6, 10) : p.w);
            p.angle = Random(0, 2 * kPi);
            p.spin = Random(6, 14) * (esp_random() % 2 ? 1 : -1);
            p.phase = Random(0, 2 * kPi);
            if (i < 40) {
                const bool from_left = i % 2 == 0;
                const float cx = from_left ? kLeftX + kAvatar * 0.5f : kRightX + kAvatar * 0.5f;
                const float spread = Random(-0.55f, 0.55f) + (from_left ? -0.25f : 0.25f);
                const float speed = Random(170, 280);
                p.x = cx + Random(-8, 8);
                p.y = kAvatarY + 10;
                p.vx = speed * std::sin(spread);
                p.vy = -speed * std::cos(spread);
                p.sway = Random(8, 22);
                p.delay = 0.55f + Random(0, 0.12f);   // when the link meets
            } else {
                p.x = Random(10, gfx::kWidth - 10);
                p.y = Random(-40, -6);
                p.vx = Random(-20, 20);
                p.vy = Random(20, 60);
                p.sway = Random(14, 30);
                p.delay = 0.9f + Random(0, 0.6f);
            }
        }
        any_live_ = true;
        hint_drawn_ = false;
    }

    Particle* parts_ = nullptr;   // kParticles, while the page is shown
    avatar::Code peer_{}, mine_{};
    char name_[32] = "", card_[8] = "", aid_[72] = "";
    float clock_ = 0.0f;
    bool any_live_ = false;
    bool hint_drawn_ = false;
    void (*open_)(const char*) = nullptr;
};

CelebratePage celebrate_page;

}  // namespace

void Show(const char* name, const char* card, const avatar::Code* peer_avatar, const avatar::Code& mine,
          const char* peer_aid) {
    celebrate_page.Open(name, card, peer_avatar, mine, peer_aid);
}

bool IsCelebratePage(const ui::Page* page) { return page == &celebrate_page; }

void SetOpenConversation(void (*open)(const char* aid)) { celebrate_page.SetOpen(open); }

}  // namespace celebrate
