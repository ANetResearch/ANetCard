// Recordings list and detail; see rec_page.h.
#include "rec_page.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <esp_heap_caps.h>

#include "hw.h"
#include "i18n.h"
#include "pager.h"
#include "readfont.h"
#include "rec.h"
#include "setup_page.h"

namespace rec_page {
namespace {

using ui::Rect;

constexpr int kMaxItems = 20;

void Started(uint32_t at, char* out, size_t size) {
    if (!at) {
        std::snprintf(out, size, "%s", T("Time unknown", "时间未知"));
        return;
    }
    const time_t t0 = at;
    struct tm t;
    localtime_r(&t0, &t);
    std::snprintf(out, size, "%02d-%02d %02d:%02d", t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min);
}

pager::Tone StateTone(rec::State state) {
    switch (state) {
        case rec::State::kDone: return pager::Tone::kDone;
        case rec::State::kAnalyzing: return pager::Tone::kThink;
        case rec::State::kFailed: return pager::Tone::kError;
        default: return pager::Tone::kNeutral;
    }
}

class DetailPage : public ui::Page {
public:
    const char* Name() const override { return "recording"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    bool CursorVisible() const override { return false; }
    void Open(const rec::Item& item) {
        item_ = item;
        char text[pager::Body::kMaxText];
        size_t used = 0;
        auto add = [&](const char* s) {
            const int n = std::snprintf(text + used, sizeof(text) - used, "%s", s);
            if (n > 0) used = std::min(sizeof(text) - 1, used + n);
        };
        if (item.state == rec::State::kDone) {
            add(item.summary[0] ? item.summary : T("Transcribed.", "已转写。"));
            char todos[1024];
            if (hw::StorageMount() == ESP_OK) {
                if (rec::Todos(item.id, todos, sizeof(todos))) {
                    // "[{"title":"…","due":0},…]": one line per to-do.
                    for (const char* p = std::strstr(todos, "\"title\":\""); p; p = std::strstr(p, "\"title\":\"")) {
                        p += 9;
                        const char* end = std::strchr(p, '"');
                        if (!end) break;
                        char line[180];
                        std::snprintf(line, sizeof(line), "\n· %.*s", static_cast<int>(std::min<ptrdiff_t>(end - p, 160)), p);
                        add(line);
                        p = end;
                    }
                }
                hw::StorageUnmount();
            }
        } else if (item.state == rec::State::kAnalyzing || item.state == rec::State::kQueued) {
            add(T("Recording saved. It is transcribed and summarized when the card is online and idle; the inbox shows "
                  "the result.",
                  "录音已保存。卡片联网且空闲时自动转写并整理，完成后在收件箱提示。"));
        } else if (item.state == rec::State::kFailed) {
            add(T("Processing failed. It is retried when the card is online.", "整理未成功，将在联网后重试。"));
        } else {
            add(T("Recording saved; not yet processed.", "录音已保存，尚未整理。"));
        }
        body_.SetText(text);
        body_.SetAuto(true, false);
        ui::Push(this);
    }
    bool Update(float dt) override {
        clock_ += dt;
        bool changed = body_.Update(dt);
        const rec::Progress p = rec::GetProgress();
        if (std::strcmp(p.id, item_.id) == 0 && p.segments_done != shown_done_) {
            shown_done_ = p.segments_done;
            changed = true;
        }
        return changed || item_.state == rec::State::kAnalyzing;
    }
    void Draw() override {
        char meta[40];
        char when[20];
        Started(item_.started, when, sizeof(when));
        std::snprintf(meta, sizeof(meta), T("%s · %lu min", "%s · %lu 分钟"), when,
                      static_cast<unsigned long>((item_.duration_s + 59) / 60));
        const pager::Tone tone = StateTone(item_.state);
        pager::DrawHeader(item_.title[0] ? item_.title : rec::StateLabel(item_.state), meta, tone, clock_,
                          item_.state == rec::State::kAnalyzing);
        pager::DrawAccent(tone, clock_);
        body_.Draw(gfx::kWhite, pager::kBodyY, 3);
        const rec::Progress p = rec::GetProgress();
        char hint[64];
        if (std::strcmp(p.id, item_.id) == 0 && p.segments_total) {
            std::snprintf(hint, sizeof(hint), T("Transcribing %d of %d parts", "正在转写 %d / %d 段"), p.segments_done,
                          p.segments_total);
        } else {
            std::snprintf(hint, sizeof(hint), "%s", rec::StateLabel(item_.state));
        }
        gfx::Text(kFontSmall, pager::kBodyX, 150, hint, gfx::kGray500);
        gfx::TextRight(kFontSmall, gfx::kWidth - 12, 150, T("A Send to phone", "A 传到手机"), gfx::kGray300);
    }
    bool HandleKey(const hw::KeyEvent& event) override {
        if (!event.pressed) return false;
        if (event.key == hw::kKeyUp || event.key == hw::kKeyDown) {
            body_.Scroll(event.key == hw::kKeyUp ? -1 : 1);
            return true;
        }
        return false;
    }
    int FocusCount() const override { return 1; }
    Rect FocusRect(int) const override { return {0, 0, gfx::kWidth, gfx::kHeight}; }
    void Activate(int) override { setup_page::Open(portal::Mode::kFiles); }

private:
    rec::Item item_{};
    pager::Body body_;
    float clock_ = 0.0f;
    int shown_done_ = -1;
};

DetailPage detail_page;

class ListPage : public ui::Page {
public:
    const char* Name() const override { return "recordings"; }
    gfx::Color Background() const override { return gfx::kBlack; }

    void Enter() override { Load(); }
    void Removed() override {
        heap_caps_free(items_);
        items_ = nullptr;
        count_ = 0;
    }
    bool Update(float dt) override {
        clock_ += dt;
        bool changed = false;
        if (rec::TakeChanged()) {
            Load();
            changed = true;
        }
        if (focus < first_) first_ = focus;
        if (focus >= first_ + kVisible) first_ = focus - kVisible + 1;
        first_ = std::clamp(first_, 0, std::max(0, Rows() - kVisible));
        if (first_ != drawn_first_) {
            drawn_first_ = first_;
            changed = true;
        }
        return changed;
    }
    void Draw() override {
        char meta[24];
        std::snprintf(meta, sizeof(meta), T("%d total", "%d 条"), count_);
        pager::DrawHeader(T("Recordings", "录音"), tf_ ? meta : T("No TF card", "未检测到 TF 卡"),
                          tf_ ? pager::Tone::kRecord : pager::Tone::kError, clock_, false);
        pager::DrawAccent(pager::Tone::kNeutral, clock_);
        for (int i = first_; i < std::min(Rows(), first_ + kVisible); ++i) DrawRow(i, Row(i));
        if (count_ == 0) {
            gfx::Text(kFontSmall, 16, 148, tf_ ? T("Tap, then hold PWR A to record", "轻按后按住 PWR A 开始录音")
                                        : T("Insert a TF card to record", "插入 TF 卡后可录音与整理"),
                      gfx::kGray500);
        }
    }
    int FocusCount() const override { return Rows(); }
    Rect FocusRect(int index) const override { return Row(index); }
    int FocusRadius(int) const override { return 10; }
    void Activate(int index) override {
        if (index == count_) {   // the last row: the phone
            setup_page::Open(portal::Mode::kFiles);
            return;
        }
        if (index >= 0 && index < count_) detail_page.Open(items_[index]);
    }

private:
    static constexpr int kVisible = 3;
    static constexpr int kRowH = 40;
    int Rows() const { return count_ + (tf_ ? 1 : 0); }
    Rect Row(int i) const { return {8, pager::kBodyY + (i - first_) * (kRowH + 4), gfx::kWidth - 16, kRowH}; }

    void Load() {
        if (!items_) items_ = static_cast<rec::Item*>(heap_caps_calloc(kMaxItems, sizeof(rec::Item), MALLOC_CAP_8BIT));
        count_ = 0;
        tf_ = hw::StorageMount() == ESP_OK;
        if (tf_) {
            if (items_) count_ = rec::List(items_, kMaxItems);
            hw::StorageUnmount();
        }
        focus = std::min(focus, std::max(0, Rows() - 1));
    }

    void DrawRow(int i, const Rect& r) const {
        if (i == count_) {
            gfx::Text(readfont::Get(), r.x + 10, r.y + 8, T("Send to phone", "传到手机"), gfx::kWhite);
            gfx::TextRight(kFontSmall, r.Right() - 10, r.y + 13, T("Hotspot and QR code", "热点与二维码"), gfx::kGray500);
            return;
        }
        const rec::Item& item = items_[i];
        char title[80];
        if (item.title[0]) std::snprintf(title, sizeof(title), "%s", item.title);
        else std::snprintf(title, sizeof(title), T("Recording %s", "录音 %s"), item.id + 1);
        gfx::Disc(r.x + 9, r.y + 13, 3, pager::ToneColor(StateTone(item.state)));
        gfx::TextFit(readfont::Get(), r.x + 20, r.y + 1, title, r.w - 120, gfx::kWhite);
        char when[20];
        Started(item.started, when, sizeof(when));
        char line[64];
        std::snprintf(line, sizeof(line), T("%s · %lu min", "%s · %lu 分钟"), when,
                      static_cast<unsigned long>((item.duration_s + 59) / 60));
        gfx::Text(kFontSmall, r.x + 20, r.y + 25, line, gfx::kGray500);
        gfx::TextRight(kFontSmall, r.Right() - 10, r.y + 6, rec::StateLabel(item.state),
                       item.state == rec::State::kFailed ? gfx::kGray300 : gfx::kGray400);
    }

    rec::Item* items_ = nullptr;
    int count_ = 0;
    bool tf_ = false;
    int first_ = 0;
    int drawn_first_ = -1;
    float clock_ = 0.0f;
};

ListPage list_page;

}  // namespace

ui::Page* List() { return &list_page; }
bool IsRecPage(const ui::Page* page) { return page == &list_page || page == &detail_page; }

}  // namespace rec_page
