#include "island.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <esp_timer.h>

#include "assets/fonts.h"
#include "uianim.h"
#include "ui.h"

namespace island {
namespace {

constexpr int kTop = 4;
constexpr int kCompactH = 34;
constexpr int kExpandedW = 300;
constexpr int kExpandedH = 64;

Kind kind = Kind::kNone;
char title[72] = "";
char detail[160] = "";
int64_t collapse_at = 0;
bool hidden = false;
ui::Spring expand;     // 0 compact, 1 expanded
ui::Spring presence;   // 0 gone, 1 shown
uianim::Player* big = nullptr;
uianim::Player* small = nullptr;
gfx::Rect last_rect{};
bool text_changed = false;

int CompactWidth() {
    const int text = std::min(gfx::TextWidth(kFontUi, title), 150);
    return std::max(96, 8 + 28 + 8 + text + 16);
}

gfx::Rect PillRect() {
    const float e = std::clamp(expand.value, 0.0f, 1.2f);
    const float p = std::clamp(presence.value, 0.0f, 1.0f);
    const int cw = CompactWidth();
    int w = static_cast<int>(std::lround(cw + (kExpandedW - cw) * e));
    int h = static_cast<int>(std::lround(kCompactH + (kExpandedH - kCompactH) * e));
    // Appears from a small pill at the top edge.
    w = static_cast<int>(std::lround(w * (0.4f + 0.6f * p)));
    h = static_cast<int>(std::lround(h * (0.5f + 0.5f * p)));
    return {(gfx::kWidth - w) / 2, kTop, w, h};
}

}  // namespace

const char* StateName(Kind k) {
    switch (k) {
        case Kind::kListen: return "listen";
        case Kind::kThink: return "think";
        case Kind::kSearch: return "search";
        case Kind::kWork: return "work";
        case Kind::kDone: return "done";
        case Kind::kAsk: return "ask";
        case Kind::kError: return "error";
        case Kind::kSpeak: return "speak";
        case Kind::kRec: return "rec";
        case Kind::kHappy: return "happy";
        case Kind::kNone: break;
    }
    return "none";
}

void Init() {
    if (!big) big = new uianim::Player("md");
    if (!small) small = new uianim::Player("sm");
}

void Show(Kind k, const char* t, const char* d, uint32_t expand_ms) {
    Init();
    const bool restart = k != kind;
    kind = k;
    std::snprintf(title, sizeof(title), "%s", t ? t : "");
    std::snprintf(detail, sizeof(detail), "%s", d ? d : "");
    if (k == Kind::kNone) {
        Clear();
        return;
    }
    big->Play(StateName(k), restart);
    small->Play(StateName(k), restart);
    presence.target = 1.0f;
    if (expand_ms) {
        expand.target = 1.0f;
        collapse_at = esp_timer_get_time() + static_cast<int64_t>(expand_ms) * 1000;
    }
    text_changed = true;
    std::printf("HC island state=%s expand_ms=%lu title=\"%s\"\n", StateName(k), static_cast<unsigned long>(expand_ms), title);
    ui::Wake();
}

void SetText(const char* t, const char* d) {
    if (t) std::snprintf(title, sizeof(title), "%s", t);
    if (d) std::snprintf(detail, sizeof(detail), "%s", d);
    text_changed = true;
    ui::Wake();
}

void Clear() {
    kind = Kind::kNone;
    presence.target = 0.0f;
    expand.target = 0.0f;
    collapse_at = 0;
    text_changed = true;
    ui::Wake();
}

Kind Current() { return kind; }
bool Expanded() { return expand.target > 0.5f; }
void SetHidden(bool h) {
    if (h == hidden) return;
    text_changed = true;
    hidden = h;
    // A page borrowed the 48 px player while the island was hidden.
    if (!h && big && kind != Kind::kNone) big->Play(StateName(kind), true);
}

uianim::Player* SharedFace() {
    Init();
    return big;
}

bool Update(float dt, gfx::Rect* dirty) {
    if (!big) return false;
    bool changed = text_changed;
    text_changed = false;
    if (collapse_at && esp_timer_get_time() > collapse_at) {
        collapse_at = 0;
        expand.target = 0.0f;
    }
    changed |= expand.Step(dt, 0.42f, 0.78f);
    changed |= presence.Step(dt, 0.30f, 0.85f);
    if (presence.value > 0.01f && !hidden) {
        // Only the visible sprite advances; the other one restarts when shown.
        if (expand.value > 0.5f) changed |= big->Update(dt);
        else changed |= small->Update(dt);
    }
    if (!changed) return false;
    const gfx::Rect now = presence.value > 0.01f && !hidden ? PillRect() : gfx::Rect{};
    gfx::Rect r = last_rect.Empty() ? now : now.Empty() ? last_rect : gfx::Union(last_rect, now);
    last_rect = now;
    *dirty = {r.x - 2, r.y - 2, r.w + 4, r.h + 4};
    return !r.Empty() || changed;
}

void Draw() {
    if (!big || hidden || presence.value <= 0.01f) return;
    const gfx::Rect r = PillRect();
    gfx::ResetView();
    gfx::RoundFill(r.x, r.y, r.w, r.h, r.h / 2, gfx::kBlack);
    gfx::RoundOutline(r.x, r.y, r.w, r.h, r.h / 2, gfx::kGray800);
    if (presence.value < 0.8f) return;
    gfx::SetClip({r.x + 1, r.y + 1, r.w - 2, r.h - 2});
    const float e = expand.value;
    if (e > 0.6f) {
        big->Draw(r.x + 10, r.y + (r.h - 48) / 2);
        const int tx = r.x + 66;
        const int tw = r.Right() - 16 - tx;
        // Titles come from the model: the UI face carries the full GB2312
        // level-1 set; the bold title face only the firmware's own strings.
        gfx::TextFit(kFontUi, tx, r.y + 12, title, tw, gfx::kWhite);
        gfx::TextFit(kFontSmall, tx, r.y + 36, detail, tw, gfx::kGray400);
    } else if (e < 0.4f) {
        small->Draw(r.x + 6, r.y + (r.h - 28) / 2);
        gfx::TextFit(kFontUi, r.x + 40, r.y + (r.h - 16) / 2, title, r.Right() - 14 - (r.x + 40), gfx::kWhite);
    }
    gfx::ResetView();
}

}  // namespace island
