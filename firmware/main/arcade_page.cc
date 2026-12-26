#include "arcade_page.h"

#include "sdkconfig.h"
#if !CONFIG_IDF_TARGET_ESP32C6

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>
#include <nvs.h>

#include "anode.h"
#include "fx.h"
#include "games/arcade.h"
#include "games/sound.h"
#include "hw.h"
#include "i18n.h"
#include "power.h"
#include "voice.h"

namespace arcade_page {
namespace {

double Now() { return esp_timer_get_time() / 1000.0; }

// ---- sound ----
// Two tasks on the core the interface does not use: one makes the samples of a sound the first time it is asked for, the other mixes what sounds.
games::Mixer mixer;
QueueHandle_t wanted = nullptr;             // games::Tone
TaskHandle_t mix_task = nullptr;
std::atomic<const char*> prepare{nullptr};
std::atomic<bool> open{false};
std::atomic<uint32_t> gaps{0};

void MakerTask(void*) {
    games::Tone t;
    while (true) {
        const char* list = prepare.load();
        if (xQueueReceive(wanted, &t, list ? 0 : portMAX_DELAY) == pdTRUE) {
            if (t.sound < 0) continue;      // only woken: there is a list
            if (const games::Pcm* pcm = games::Take(t)) { mixer.Start(pcm, t.loud, t.lean); xTaskNotifyGive(mix_task); }
        } else if (list && !games::PrepareOne(list)) {
            prepare.compare_exchange_strong(list, nullptr);
        }
    }
}
void MixTask(void*) {
    static int16_t block[240];
    int silent = 0;
    uint32_t sent_at = 0;
    bool on = false;
    while (true) {
        const bool any = mixer.Mix(block, 240);
        silent = any ? 0 : silent + 1;
        if (silent > 100) {      // a second and a half: the amplifier rests
            if (on) hw::AudioPlayStop();
            on = false;
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            silent = 0;
            continue;
        }
        if (on) gaps.fetch_add(hw::AudioUnderruns() - sent_at, std::memory_order_relaxed);      // only what was missed while something sounds
        on = true;
        if (hw::AudioPlayStream(block, 240) != ESP_OK) vTaskDelay(pdMS_TO_TICKS(15));
        sent_at = hw::AudioUnderruns();
    }
}

// ---- microphone ----
std::atomic<bool> listen{false};
std::atomic<float> loud{0};
TaskHandle_t mic_task = nullptr;
void MicTask(void*) {
    while (true) {
        if (!listen.load()) { loud.store(0); ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }
        const esp_err_t result = hw::AudioRecordStream([](const int16_t*, size_t, float peak_dbfs, void*) {
            const float v = std::clamp((peak_dbfs + 52.0f) / 46.0f, 0.0f, 1.0f), was = loud.load();
            loud.store(was + (v - was) * (v > was ? 0.6f : 0.25f));
            return listen.load();
        }, nullptr);
        if (result != ESP_OK) vTaskDelay(pdMS_TO_TICKS(200));
    }
}

// ---- the card, as the games see it ----
class Card final : public games::Host {
public:
    void Begin() {
        if (wanted) return;
        wanted = xQueueCreate(24, sizeof(games::Tone));
        xTaskCreatePinnedToCoreWithCaps(MakerTask, "game_make", 4096, nullptr, 3, nullptr, 0, MALLOC_CAP_SPIRAM);
        xTaskCreatePinnedToCoreWithCaps(MixTask, "game_mix", 6144, nullptr, 9, &mix_task, 0, MALLOC_CAP_SPIRAM);
        xTaskCreatePinnedToCoreWithCaps(MicTask, "game_mic", 4608, nullptr, 8, &mic_task, 0, MALLOC_CAP_SPIRAM);
    }
    void Sound(const char* name, int n, float soft) override {
        games::Tone t[2];
        const int count = games::Resolve(name, n, soft, t);
        for (int i = 0; i < count; ++i) xQueueSend(wanted, &t[i], 0);
        ++sounds;
        // what one feels of it: only the hard ones, and the switch in the settings is respected
        static constexpr struct { const char* name; int ms; } kFelt[] = {{"clang", 60}, {"thunder", 90}, {"puff", 30}, {"alarm", 60}, {"slot", 18}};
        for (const auto& f : kFelt) if (!std::strcmp(name, f.name)) Rumble(f.ms);
        if (!std::strcmp(name, "hit") && !std::strcmp(who, "web")) Rumble(70);
    }
    void Rumble(int ms) override { if (fx::Haptics() && ms > 0) hw::MotorPulse(ms); }
    void Hold(float hz, float level, float noise) override { mixer.Hold(hz, level, noise); if (level > 0 && mix_task) xTaskNotifyGive(mix_task); }
    void Prepare(const char* names) override { prepare.store(names); const games::Tone t{-1, 0, 1, 0}; xQueueSend(wanted, &t, 0); }
    int Best(const char* id) override {
        const int i = games::ShelfIndex(id);
        if (i < 0) return 0;
        if (!read_) { read_ = true; nvs_handle_t h; if (nvs_open("games", NVS_READONLY, &h) == ESP_OK) { for (int k = 0; k < games::kShelfCount && k < kMost; ++k) { int32_t v = 0; if (nvs_get_i32(h, games::kShelf[k]->entry.meta.id, &v) == ESP_OK) best_[k] = v; } nvs_close(h); } }
        return best_[i];
    }
    void KeepBest(const char* id, int n) override {
        const int i = games::ShelfIndex(id);
        if (i < 0) return;
        best_[i] = n; nvs_handle_t h;
        if (nvs_open("games", NVS_READWRITE, &h) != ESP_OK) return;
        nvs_set_i32(h, id, n); nvs_commit(h); nvs_close(h);
    }
    bool Chinese() override { return i18n::Zh(); }
    uint32_t Seed() override { return esp_random(); }
    void Senses(bool tilt, bool voice) override {
        tilt_ = tilt; settle_ = 0; x0_ = y0_ = 0; tilt_x = tilt_y = 0;
        listen.store(voice); if (voice && mic_task) xTaskNotifyGive(mic_task);
    }
    // How the card is held, against how it was held when the game began. A ball on the display would roll that way.
    void Feel() {
        if (!tilt_) return;
        hw::ImuSample s;
        if (hw::ImuRead(&s) != ESP_OK) return;
        if (settle_ < 12) { ++settle_; x0_ += (s.ax - x0_) / settle_; y0_ += (s.ay - y0_) / settle_; return; }
        const float x = std::clamp(-(s.ax - x0_) / 0.55f, -1.0f, 1.0f), y = std::clamp((s.ay - y0_) / 0.55f, -1.0f, 1.0f);
        tilt_x += (x - tilt_x) * 0.35f; tilt_y += (y - tilt_y) * 0.35f;
    }
    float tilt_x = 0, tilt_y = 0;
    uint32_t sounds = 0;
    const char* who = "";

private:
    static constexpr int kMost = 16;
    int32_t best_[kMost] = {};
    bool read_ = false, tilt_ = false;
    int settle_ = 0;
    float x0_ = 0, y0_ = 0;
};
Card card;

class ArcadePage final : public ui::Page {
public:
    const char* Name() const override { return "games"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    bool CursorVisible() const override { return false; }
    bool FadeTransition() const override { return true; }
    // While somebody plays the screen stays on; tilting and humming are no keys.
    uint32_t IdleTimeoutMs() const override { return arcade_ && arcade_->Playing() ? 0 : 60000; }

    void Enter() override {
        card.Begin();
        if (!arcade_) arcade_ = new games::Arcade(card);
        gfx::Overlap(true);
        arcade_->Open(Now());
        open.store(true);
        std::fill(shown_, shown_ + 6, 255);
        frames_ = 0; since_ = esp_timer_get_time(); busy_ = 0; worst_ = 0;
    }
    void Leave() override {
        if (!open.exchange(false)) return;
        arcade_->Close();
        mixer.Stop();
        prepare.store(nullptr);
        hw::LedsOff();
        gfx::Overlap(false);
    }
    void Removed() override {}

    bool HandleKey(const hw::KeyEvent& e) override {
        games::Button b;
        switch (e.key) {
            case hw::kKeyLeft: b = games::Button::kLeft; break;
            case hw::kKeyRight: b = games::Button::kRight; break;
            case hw::kKeyUp: b = games::Button::kUp; break;
            case hw::kKeyDown: b = games::Button::kDown; break;
            case hw::kKeyActA: b = games::Button::kA; break;       // the product shell: the large A
            case hw::kKeyActB: b = games::Button::kB; break;
            case hw::kKeyPwrA: b = games::Button::kStart; break;
            case hw::kKeyPwrB: b = games::Button::kSelect; break;
            default: return true;
        }
        Press(b, e.pressed);
        return true;
    }
    void Press(games::Button b, bool down) {
        if (!arcade_ || leaving_) return;
        if (!arcade_->Key(b, down, Now()) && down) { leaving_ = true; ui::Pop(); leaving_ = false; }
    }

    bool Update(float dt) override {
        if (!arcade_ || !open.load()) return false;
        // Mail is fetched on this core below the display. A game that fills the core would stretch a handshake of 3 s until the server hangs up:
        // it gives a third of the time away while that lasts.
        if (anode::Busy()) vTaskDelay(pdMS_TO_TICKS(6));
        const int64_t t0 = esp_timer_get_time();
        const int i = games::ShelfIndex(arcade_->Id());
        card.who = i >= 0 && !IsExtra(arcade_->Id()) ? "web" : "";
        card.Feel();
        arcade_->Feel(card.tilt_x, card.tilt_y, loud.load());
        const bool moved = arcade_->Move(dt, Now());
        spent_ = esp_timer_get_time() - t0;
        steps_us_ += spent_;
        double l[6];
        arcade_->Lamps(l, Now());
        Lamps(l);
        return moved;
    }

    void Draw() override {
        if (!arcade_) return;
        const int64_t t0 = esp_timer_get_time();
        const games::Pen& p = arcade_->Draw(Now());
        const int64_t t1 = esp_timer_get_time();
        static DRAM_ATTR gfx::Color line[2 * gfx::kWidth];      // two rows of the display: every pixel of a game is two by two
        for (int y = 0; y < p.h; ++y) {
            const uint32_t* s = p.data + y * p.w;
            auto* d = reinterpret_cast<uint32_t*>(line);
            for (int x = 0; x < p.w; ++x) { const uint32_t v = s[x], c = (v >> 8 & 0xF800) | (v >> 5 & 0x07E0) | (v >> 3 & 0x001F); d[x] = c | c << 16; }
            std::memcpy(line + gfx::kWidth, line, gfx::kWidth * sizeof(gfx::Color));
            gfx::Blit(0, y * 2, gfx::kWidth, 2, line);
        }
        const int64_t t2 = esp_timer_get_time();
        ++frames_; draw_us_ += t1 - t0; copy_us_ += t2 - t1; busy_ += t2 - t0 + spent_; worst_ = std::max(worst_, t2 - t0 + spent_);
    }

    void Report() {
        const int64_t now = esp_timer_get_time();
        const uint32_t n = std::max<uint32_t>(1, frames_);
        std::printf("HC games state=%s id=%s score=%d fps=%.1f move_ms=%.2f draw_ms=%.2f copy_ms=%.2f worst_ms=%.1f sounds=%u tilt=%.2f,%.2f loud=%.2f underruns=%u internal=%u psram=%u\n",
                    arcade_ ? arcade_->State() : "-", arcade_ ? arcade_->Id() : "", arcade_ ? arcade_->Score() : 0, frames_ * 1e6 / std::max<int64_t>(1, now - since_), steps_us_ / 1000.0 / n, draw_us_ / 1000.0 / n,
                    copy_us_ / 1000.0 / n, worst_ / 1000.0, static_cast<unsigned>(card.sounds), card.tilt_x, card.tilt_y, loud.load(), static_cast<unsigned>(gaps.load()),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
        frames_ = 0; since_ = now; steps_us_ = draw_us_ = copy_us_ = busy_ = worst_ = 0;
    }
    games::Arcade* arcade() { return arcade_; }

private:
    static bool IsExtra(const char* id) { for (const char* k : {"stack", "boat", "lantern", "fish", "lights", "radio"}) if (!std::strcmp(id, k)) return true; return false; }
    // Warm white, only when something has changed, thirty times a second at most.
    void Lamps(const double l[6]) {
        const int64_t now = esp_timer_get_time();
        if (now - lamps_at_ < 33000) return;
        uint8_t v[6];
        for (int i = 0; i < 6; ++i) v[i] = fx::Lights() ? static_cast<uint8_t>(std::lround(std::clamp(l[i], 0.0, 1.0) * hw::kLedChannelLimit)) : 0;
        if (!std::memcmp(v, shown_, 6)) return;
        lamps_at_ = now;
        uint8_t rgb[15];
        for (int i = 0; i < 5; ++i) { rgb[3 * i] = v[i]; rgb[3 * i + 1] = v[i] * 3 / 4; rgb[3 * i + 2] = v[i] / 2; }
        if (std::memcmp(v, shown_, 5)) hw::LedArray(rgb);
        if (v[5] != shown_[5]) hw::LedStatus(v[5], v[5] * 3 / 4, v[5] / 2);
        std::memcpy(shown_, v, 6);
    }

    games::Arcade* arcade_ = nullptr;
    bool leaving_ = false;
    uint8_t shown_[6] = {};
    int64_t lamps_at_ = 0, since_ = 0, busy_ = 0, worst_ = 0, spent_ = 0, steps_us_ = 0, draw_us_ = 0, copy_us_ = 0;
    uint32_t frames_ = 0;
};
ArcadePage page;

}  // namespace

ui::Page* Page() { return &page; }
bool IsArcadePage(const ui::Page* p) { return p == &page; }
bool WantsKeys() { return open.load() && ui::TopPage() == &page; }
bool WantsWheel() { return WantsKeys() && page.arcade() && page.arcade()->Running() && !std::strcmp(page.arcade()->Id(), "radio"); }
void Turn(int notches) { if (page.arcade()) page.arcade()->Turn(notches, Now()); }

void Command(const char* a) {
    while (*a == ' ') ++a;
    power::Touch();
    if (!std::strncmp(a, "open", 4) || (!std::strncmp(a, "watch ", 6) && !WantsKeys())) {
        if (!ui::Contains(&page)) ui::Push(&page, false);
    }
    if (!std::strncmp(a, "watch ", 6)) { std::printf("HC games watch %s ok=%d\n", a + 6, page.arcade() && page.arcade()->Watch(a + 6, Now())); return; }
    if (!std::strncmp(a, "key ", 4)) {
        static constexpr struct { const char* name; games::Button b; } kKeys[] = {{"left", games::Button::kLeft}, {"right", games::Button::kRight}, {"up", games::Button::kUp}, {"down", games::Button::kDown}, {"a", games::Button::kA}, {"b", games::Button::kB}, {"start", games::Button::kStart}, {"select", games::Button::kSelect}};
        for (const auto& k : kKeys) if (!std::strcmp(a + 4, k.name) && WantsKeys()) { page.Press(k.b, true); if (WantsKeys()) page.Press(k.b, false); }
        return;
    }
    page.Report();
}

}  // namespace arcade_page

#else
namespace arcade_page {
ui::Page* Page() { return nullptr; }
bool IsArcadePage(const ui::Page*) { return false; }
bool WantsKeys() { return false; }
bool WantsWheel() { return false; }
void Turn(int) {}
void Command(const char*) {}
}  // namespace arcade_page
#endif
