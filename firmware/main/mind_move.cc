#include "mind_move.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "assets/fonts.h"
#include "gfx.h"
#include "hw.h"
#include "i18n.h"
#include "look.h"
#include "monocypher.h"
#include "readfont.h"

namespace mind {
namespace {

using ui::Rect;
constexpr char kSigns[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr int kLength = 52, kAcross = 8;

class Page final : public ui::Page {
public:
    const char* Name() const override { return "mind-move"; }
    gfx::Color Background() const override { return look::kBg; }
    uint32_t IdleTimeoutMs() const override { return 600000; }         // the paper has to be read
    void Enter() override { Clear(); focus = 0; }
    void Removed() override { Clear(); }
    void Draw() override {
        char right[16];
        std::snprintf(right, sizeof(right), "%d/%d", n_, kLength);
        look::Header(T("Recovery code", "输入恢复码"), right);
        const int w = gfx::kWidth - 2 * look::kInset;
        if (!n_) {
            gfx::TextWrap(kFontSmall, look::kInset, 31, w, OwnTf() ? T("Of the card this TF card comes from. What is only on this card's own TF card does not come along.", "原卡片“恢复码”页上的 52 个字符。只存在本卡自己 TF 卡上的记忆不会并入。") : T("The 52 signs from the page Recovery code of the other card. A enters, B takes back.", "原卡片“恢复码”页上的 52 个字符。A 键输入，B 键退一格。"), look::kMuted, 2, 18);
        } else {
            for (int i = 0; i * 4 < n_ + 1 && i < 13; ++i) {
                char four[6];
                const int m = std::min(4, n_ - i * 4);
                std::snprintf(four, sizeof(four), "%.*s%s", m, code_ + i * 4, m < 4 && n_ < kLength ? "_" : "");
                gfx::Text(kFontSmall, look::kInset + i % 7 * 42, 31 + i / 7 * 19, four, i * 4 + 4 > n_ - 4 ? look::kFg : look::kMuted);
            }
        }
        for (int i = 0; i < FocusCount(); ++i) {
            const Rect r = FocusRect(i);
            const char s[2] = {kSigns[i], 0};
            look::Card(r.x, r.y, r.w, r.h, focus == i);
            gfx::TextCentered(kFontSmall, r.x + r.w / 2, r.y + (r.h - kFontSmall.height) / 2, s, look::kFg);
        }
    }
    int FocusCount() const override { return 32; }
    int FocusRadius(int) const override { return 6; }
    Rect FocusRect(int i) const override { return {look::kInset + i % kAcross * 37, 73 + i / kAcross * 24, 34, 22}; }
    void Activate(int i) override {
        if (n_ < kLength) code_[n_++] = kSigns[i];
        if (n_ < kLength) return;
        switch (Adopt(code_)) {
            case Moved::kDone: Clear(); ui::Pop(); ui::Toast(T("The memory is on this card now", "记忆已转到这张卡片")); return;
            case Moved::kCode: ui::Toast(T("Not right. Compare the signs", "恢复码不正确，请逐字核对"), true); return;
            case Moved::kNoCard: ui::Toast(T("No TF card. Put it in, press A", "没有 TF 卡，插入后再按 A"), true); return;
            case Moved::kNoFolder: ui::Toast(T("No memory on this TF card", "这张 TF 卡上没有记忆"), true); return;
            case Moved::kOther: ui::Toast(T("The code is of another card", "恢复码不属于这份记忆"), true); return;
            default: ui::Toast(T("Not done. Nothing is lost", "没有完成，原有记忆未受影响"), true); return;
        }
    }
    bool HandleKey(const hw::KeyEvent& e) override {
        if (e.key != hw::kKeyActB || !n_) return false;
        if (e.pressed) { code_[--n_] = 0; ui::RequestFullRedraw(); }
        return true;
    }

private:
    void Clear() { crypto_wipe(code_, sizeof(code_)); n_ = 0; }
    char code_[kLength + 1] = "";
    int n_ = 0;
} page;

}  // namespace

ui::Page* MovePage() { return &page; }

}  // namespace mind
