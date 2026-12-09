// Own avatar and its editor; see avatar_page.h.
#include "avatar_page.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <esp_timer.h>
#include <nvs.h>

#include "fx.h"
#include "gfx.h"
#include "i18n.h"

namespace avatar_page {
namespace {

using ui::Rect;
using avatar::Category;

constexpr char kNamespace[] = "cardprefs";
constexpr char kKey[] = "avatar";

avatar::Code mine = avatar::Default();
char mine_text[avatar::kCodeChars] = "a1-";
void (*on_changed)() = nullptr;

// English names in catalogue order (avatar.h; avatar::Name() and
// avatar::CategoryName() give the Chinese ones). Items are only ever
// appended, so an index never changes meaning; an entry these tables do not
// cover yet keeps its Chinese name.
constexpr const char* kCategoryEn[] = {"Colors", "Style", "Headwear", "Eyewear", "Face", "Neck"};
constexpr const char* kPaletteEn[] = {"Classic", "Light", "Mono", "Indigo", "Teal", "Amber", "Rose"};
constexpr const char* kStyleEn[] = {"Standard", "Outline", "Pixel"};
constexpr const char* kHatEn[] = {"None",      "Beanie", "Cap",    "Top hat", "Beret",   "Mortarboard",
                                  "Chef's hat", "Party hat", "Crown", "Halo", "Cat ears", "Bow",
                                  "Flower",     "Antenna",   "Headphones", "Sprout"};
constexpr const char* kEyewearEn[] = {"None",    "Round glasses", "Square glasses", "Sunglasses",
                                      "Monocle", "Visor",         "Heart glasses",  "Eye patch"};
constexpr const char* kFaceEn[] = {"None",  "Mustache", "Thin mustache", "Handlebar", "Beard",
                                   "Goatee", "Blush",   "Freckles",      "Tongue"};
constexpr const char* kNeckEn[] = {"None", "Bow tie", "Tie", "Scarf", "Bell", "Medal", "Bandana"};

template <size_t N>
const char* Pick(const char* const (&names)[N], int index, const char* fallback) {
    return index >= 0 && index < static_cast<int>(N) ? names[index] : fallback;
}

// The name of an entry in the interface language.
const char* ItemName(Category c, int v) {
    const char* zh = avatar::Name(c, v);
    if (i18n::Zh()) return zh;
    if (v < 0 || v >= avatar::Count(c)) v = 0;   // as avatar::Name()
    switch (c) {
        case Category::kPalette: return Pick(kPaletteEn, v, zh);
        case Category::kStyle: return Pick(kStyleEn, v, zh);
        case Category::kHat: return Pick(kHatEn, v, zh);
        case Category::kEyewear: return Pick(kEyewearEn, v, zh);
        case Category::kFace: return Pick(kFaceEn, v, zh);
        case Category::kNeck: return Pick(kNeckEn, v, zh);
    }
    return zh;
}

// Not CategoryName: argument-dependent lookup would also find avatar::CategoryName.
const char* CategoryLabel(Category c) {
    return i18n::Zh() ? avatar::CategoryName(c) : Pick(kCategoryEn, static_cast<int>(c), avatar::CategoryName(c));
}

void Save(const avatar::Code& code) {
    mine = code;
    avatar::Encode(mine, mine_text);
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, kKey, mine.v, sizeof(mine.v));
        nvs_commit(h);
        nvs_close(h);
    }
    std::printf("HC avatar saved code=%s\n", mine_text);
    if (on_changed) on_changed();
}

// The editor: the avatar large on the left, the six categories on the right.
// Up and down choose a category, left and right its value; A saves, B leaves
// without saving.
class EditorPage : public ui::Page {
public:
    const char* Name() const override { return "avatar"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    bool CursorVisible() const override { return false; }

    void Enter() override {
        draft_ = mine;
        focus = 2;   // 头饰: the first thing people change
        start_ = esp_timer_get_time();
    }

    bool Update(float) override {
        // The blink runs on its own clock; redraw a few times a second.
        const int64_t now = esp_timer_get_time();
        if (now - drawn_at_ > 120000) {
            drawn_at_ = now;
            return true;
        }
        return focus != drawn_focus_;
    }

    void Draw() override {
        drawn_focus_ = focus;
        const uint32_t ms = static_cast<uint32_t>((esp_timer_get_time() - start_) / 1000);
        avatar::Draw(draft_, 10, 22, kPreview, gfx::kBlack, ms);
        gfx::Text(kFontSmall, 12, 4, T("Card avatar", "卡片头像"), gfx::kGray500);
        for (int i = 0; i < avatar::kCategoryCount; ++i) {
            const Rect r = FocusRect(i);
            const bool on = i == focus;
            if (on) gfx::RoundFill(r.x, r.y, r.w, r.h, 7, gfx::kGray800);
            const auto c = static_cast<Category>(i);
            gfx::Text(kFontSmall, r.x + 8, r.y + (r.h - kFontSmall.height) / 2, CategoryLabel(c),
                      on ? gfx::kWhite : gfx::kGray500);
            char value[40];
            const int v = avatar::Get(draft_, c);
            if (on) std::snprintf(value, sizeof(value), "\x03 %s \x04", ItemName(c, v));
            else std::snprintf(value, sizeof(value), "%s", ItemName(c, v));
            gfx::TextRight(kFontSmall, r.Right() - 8, r.y + (r.h - kFontSmall.height) / 2, value,
                           on ? gfx::kWhite : gfx::kGray400);
        }
        gfx::TextRight(kFontSmall, gfx::kWidth - 10, 154, T("A Save    B Back", "A 保存    B 返回"), gfx::kGray500);
    }

    int FocusCount() const override { return avatar::kCategoryCount; }
    Rect FocusRect(int index) const override { return {kListX, 4 + index * kRowH, gfx::kWidth - kListX - 6, kRowH - 2}; }
    int FocusRadius(int) const override { return 7; }

    bool HandleKey(const hw::KeyEvent& event) override {
        if (!event.pressed || (event.key != hw::kKeyLeft && event.key != hw::kKeyRight)) return false;
        const auto c = static_cast<Category>(focus);
        const int n = std::max(1, avatar::Count(c));
        const int step = event.key == hw::kKeyRight ? 1 : -1;
        avatar::Set(&draft_, c, static_cast<uint8_t>((avatar::Get(draft_, c) + n + step) % n));
        fx::Play(fx::Cue::kKey);
        drawn_at_ = 0;
        return true;
    }

    void Removed() override { avatar::Release(); }

    void Activate(int) override {
        Save(draft_);
        ui::Pop();
        ui::Toast(T("Avatar saved", "头像已保存"));
    }

private:
    static constexpr int kPreview = 128;
    static constexpr int kListX = 146;
    static constexpr int kRowH = 24;
    avatar::Code draft_{};
    int64_t start_ = 0;
    int64_t drawn_at_ = 0;
    int drawn_focus_ = -1;
};

EditorPage editor;

}  // namespace

void Load() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
        avatar::Code code{};
        size_t size = sizeof(code.v);
        if (nvs_get_blob(h, kKey, code.v, &size) == ESP_OK && size == sizeof(code.v) && code.v[0] == avatar::kVersion) {
            mine = code;
        }
        nvs_close(h);
    }
    avatar::Encode(mine, mine_text);
}

const avatar::Code& Mine() { return mine; }
const char* MineText() { return mine_text; }
void SetMine(const avatar::Code& code) { Save(code); }

void Describe(char* out, size_t size) {
    size_t used = 0;
    out[0] = '\0';
    for (Category c : {Category::kHat, Category::kEyewear, Category::kFace, Category::kNeck}) {
        const int v = avatar::Get(mine, c);
        if (!v) continue;
        const int n = std::snprintf(out + used, size - used, "%s%s", used ? " · " : "", ItemName(c, v));
        if (n < 0 || used + n >= size) break;
        used += n;
    }
    if (!used) std::snprintf(out, size, "%s", T("Default", "默认"));
}

void SetOnChanged(void (*changed)()) { on_changed = changed; }
ui::Page* Editor() { return &editor; }
bool IsAvatarPage(const ui::Page* page) { return page == &editor; }

}  // namespace avatar_page
