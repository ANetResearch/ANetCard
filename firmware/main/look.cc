// The visual language; see look.h.
#include "look.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "assets/icons.h"

namespace look {

namespace {

// y of a cubic Bézier easing curve (0,0) (x1,y1) (x2,y2) (1,1) at time t.
float Bezier(float t, float x1, float y1, float x2, float y2) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    auto coord = [](float s, float a, float b) {
        const float u = 1.0f - s;
        return 3.0f * u * u * s * a + 3.0f * u * s * s * b + s * s * s;
    };
    // Solve x(s) = t by bisection (a few frames a second: cost is no matter).
    float lo = 0.0f, hi = 1.0f, s = t;
    for (int i = 0; i < 18; ++i) {
        s = 0.5f * (lo + hi);
        if (coord(s, x1, x2) < t) lo = s;
        else hi = s;
    }
    return coord(s, y1, y2);
}

}  // namespace

float EaseOut(float t) { return Bezier(t, 0.22f, 1.0f, 0.36f, 1.0f); }
float EaseInOut(float t) { return Bezier(t, 0.42f, 0.0f, 0.58f, 1.0f); }

void Card(int x, int y, int w, int h, bool selected) {
    gfx::RoundFill(x, y, w, h, kRadius, selected ? kSecondary : kCard);
    gfx::RoundOutline(x, y, w, h, kRadius, selected ? kFg : kBorder);
}

void Header(const char* title, const char* right) {
    gfx::Text(kFontTitle, kInset + 2, kHeaderY, title, kFg);
    if (right && right[0]) gfx::TextRight(kFontSmall, gfx::kWidth - kInset - 2, kHeaderY + 4, right, kMuted);
}

int Caps(int x, int y, const char* text, Color color) { return gfx::Text(kFontCaps, x, y, text, color); }

void Separator(int x, int y, int w) { gfx::Fill(x, y, w, 1, kBorder); }

int PillWidth(const char* text) { return gfx::TextWidth(kFontSmall, text) + 14; }

int Pill(int x, int y, const char* text, Badge variant) {
    const int w = PillWidth(text);
    constexpr int kH = 20;   // room for Chinese glyphs, which sit lower than Inter's
    Color fill = kSecondary, ink = kFg;
    switch (variant) {
        case Badge::kDefault: fill = kFg, ink = kBg; break;
        case Badge::kSecondary: break;
        case Badge::kOutline: fill = kBg; break;
        case Badge::kPrimary: fill = kPrimary, ink = gfx::kWhite; break;
    }
    gfx::RoundFill(x, y, w, kH, kH / 2, fill);
    if (variant == Badge::kOutline) gfx::RoundOutline(x, y, w, kH, kH / 2, kBorder);
    gfx::Text(kFontSmall, x + 7, y + (kH - kFontSmall.height) / 2, text, ink);
    return w;
}

int CountWidth(int value) {
    char text[8];
    std::snprintf(text, sizeof(text), "%d", std::min(value, 99));
    return std::max(16, gfx::TextWidth(kFontSmall, text) + 9);
}

int Count(int x, int y, int value) {
    char text[8];
    std::snprintf(text, sizeof(text), "%d", std::min(value, 99));
    const int w = CountWidth(value);
    gfx::RoundFill(x, y, w, 16, 8, kPrimary);
    gfx::TextCentered(kFontSmall, x + w / 2, y + (16 - kFontSmall.height) / 2, text, gfx::kWhite);
    return w;
}

void Progress(int x, int y, int w, int h, float value) {
    const int r = h / 2;
    gfx::RoundFill(x, y, w, h, r, kSecondary);
    const int fill = static_cast<int>(w * std::clamp(value, 0.0f, 1.0f));
    if (fill > 0) gfx::RoundFill(x, y, std::max(h, fill), h, r, kFg);
}

void Switch(int x, int y, bool on) {
    gfx::RoundFill(x, y, kSwitchW, kSwitchH, kSwitchH / 2, on ? kFg : kBorder);
    const int d = kSwitchH - 4;
    const int tx = on ? x + kSwitchW - 2 - d : x + 2;
    gfx::Disc(tx + d / 2, y + kSwitchH / 2, d / 2, on ? kBg : kMuted);
}

void StatusIcon(int x, int y, const uint8_t* icon, int count, bool selected, Color color) {
    if (selected) gfx::RoundFill(x - 5, y - 5, ANET_ICON_SIZE + 10, ANET_ICON_SIZE + 10, 8, kFg);
    gfx::Mask(x, y, ANET_ICON_SIZE, ANET_ICON_SIZE, icon, selected ? kBg : color);
    if (count > 0) Count(x + ANET_ICON_SIZE - 6, y - 9, count);
}

}  // namespace look
