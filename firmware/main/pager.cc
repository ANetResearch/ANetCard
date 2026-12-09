// Large-type pager layout; see pager.h.
#include "pager.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "readfont.h"
#include "look.h"

namespace pager {
namespace {

constexpr float kPi = 3.14159265f;

gfx::Color Scale(gfx::Color c, float k) {
    k = std::clamp(k, 0.0f, 1.0f);
    const int r = ((c >> 11) & 31) * k + 0.5f;
    const int g = ((c >> 5) & 63) * k + 0.5f;
    const int b = (c & 31) * k + 0.5f;
    return static_cast<gfx::Color>((r << 11) | (g << 5) | b);
}

int Utf8Chars(const char* s, int begin, int end) {
    int n = 0;
    for (int i = begin; i < end; ++i) {
        if ((static_cast<uint8_t>(s[i]) & 0xC0) != 0x80) ++n;
    }
    return n;
}

}  // namespace

// Tones follow the brand palette: text colour for what is live, grey for
// the rest, brand red only while recording (red is never an error colour).
gfx::Color ToneColor(Tone tone) {
    switch (tone) {
        case Tone::kListen:
        case Tone::kSpeak:
        case Tone::kPeople:
        case Tone::kDone: return look::kFg;
        case Tone::kThink: return look::kMuted;
        case Tone::kRecord: return look::kPrimary;
        case Tone::kError: return look::kMuted;
        case Tone::kMine: return gfx::kGray300;
        default: return look::kFaint;
    }
}

// The rule under the header (0.6): a hairline. The animated bars it used to
// carry repeated what the header's dot already says; only recording keeps a
// line of its own, in brand red, breathing slowly.
void DrawAccent(Tone tone, float phase, float level, int y) {
    (void)level;
    if (tone == Tone::kRecord) {
        const float k = 0.6f + 0.4f * std::sin(phase * 2.0f * kPi / 2.4f);
        gfx::Fill(0, y, gfx::kWidth, 2, Scale(ToneColor(tone), k));
        return;
    }
    gfx::Fill(0, y, gfx::kWidth, 1, look::kBorder);
}

void DrawHeader(const char* title, const char* meta, Tone tone, float phase, bool live) {
    const gfx::Color c = ToneColor(tone);
    const float pulse = live ? 0.5f + 0.5f * std::sin(phase * 2.0f * kPi / 1.2f) : 1.0f;
    gfx::Disc(15, 15, live ? 4 + static_cast<int>(std::lround(pulse * 2.0f)) : 5, live ? Scale(c, 0.6f + 0.4f * pulse) : c);
    const int meta_w = meta && meta[0] ? gfx::TextWidth(kFontSmall, meta) + 16 : 8;
    gfx::TextFit(kFontTitle, 28, 5, title, gfx::kWidth - 28 - meta_w, gfx::kWhite);
    if (meta && meta[0]) gfx::TextRight(kFontSmall, gfx::kWidth - 10, 10, meta, gfx::kGray400);
}

void Body::SetText(const char* text) {
    const bool grew = text_[0] && std::strncmp(text, text_, std::strlen(text_)) == 0;
    std::snprintf(text_, sizeof(text_), "%s", text);
    count_ = gfx::Wrap(readfont::Pager(), width_, text_, spans_, kMaxLines);
    int total = 0;
    for (int i = 0; i < count_; ++i) {
        chars_before_[i] = total;
        total += Utf8Chars(text_, spans_[i].begin, spans_[i].end);
    }
    chars_before_[count_] = total;
    if (!grew) {
        target_ = 0;
        offset_ = 0.0f;
        velocity_ = 0.0f;
        clock_ = 0.0f;
        manual_ = false;
    }
    target_ = std::min(target_, MaxFirst());
}

void Body::Scroll(int lines) {
    manual_ = true;
    follow_ = -1.0f;
    target_ = std::clamp(target_ + lines, 0, MaxFirst());
}

float Body::DwellFor(int line) const {
    if (line < 0 || line >= count_) return 2.0f;
    const int chars = chars_before_[line + 1] - chars_before_[line];
    return std::max(1.4f, chars * 0.22f) + (line == 0 ? 0.8f : 0.0f);
}

bool Body::Update(float dt) {
    bool changed = false;
    if (follow_ >= 0.0f && count_ > 0) {
        const int total = chars_before_[count_];
        const int at = static_cast<int>(std::clamp(follow_, 0.0f, 1.0f) * total);
        int line = 0;
        while (line + 1 < count_ && chars_before_[line + 1] <= at) ++line;
        // The line being read stays second from the top.
        const int want = std::clamp(line - 1, 0, MaxFirst());
        if (want > target_) target_ = want;
    } else if (auto_ && !manual_ && Overflows()) {
        clock_ += dt;
        if (target_ < MaxFirst()) {
            if (clock_ > DwellFor(target_ + kVisibleLines - 1)) {
                ++target_;
                clock_ = 0.0f;
            }
        } else if (loop_ && clock_ > 3.5f) {
            target_ = 0;
            clock_ = 0.0f;
        }
    }
    // Critically damped spring toward the target line.
    const float response = 0.30f;
    const float k = (2.0f * kPi / response) * (2.0f * kPi / response);
    const float c = 2.0f * 0.95f * (2.0f * kPi / response);
    const float x = offset_ - target_;
    if (std::fabs(x) > 0.002f || std::fabs(velocity_) > 0.002f) {
        velocity_ += (-k * x - c * velocity_) * dt;
        offset_ += velocity_ * dt;
        if (std::fabs(offset_ - target_) < 0.002f && std::fabs(velocity_) < 0.01f) {
            offset_ = target_;
            velocity_ = 0.0f;
        }
        changed = true;
    }
    return changed;
}

void Body::Draw(gfx::Color color, int y, int lines) const {
    const anet_font_t& font = readfont::Pager();
    gfx::ClipLocal({kBodyX - 2, y - 2, width_ + 4, lines * kLineH + 2});
    const int first = std::max(0, static_cast<int>(std::floor(offset_)));
    for (int i = first; i < std::min(count_, first + lines + 1); ++i) {
        const int ly = y + static_cast<int>(std::lround((i - offset_) * kLineH));
        gfx::TextSpan(font, kBodyX, ly, text_, spans_[i], color);
    }
    gfx::UnclipLocal();
}

void Body::DrawScrollbar(int y, int h) const {
    if (!Overflows()) return;
    const int x = gfx::kWidth - 4;
    gfx::Fill(x, y, 2, h, gfx::kGray900);
    const int thumb = std::max(10, h * kVisibleLines / count_);
    const int pos = static_cast<int>((h - thumb) * std::clamp(offset_ / std::max(1, MaxFirst()), 0.0f, 1.0f));
    gfx::Fill(x, y + pos, 2, thumb, gfx::kGray400);
}

}  // namespace pager
