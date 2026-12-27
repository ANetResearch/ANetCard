// "Tidings" on the ESP32-C6: the pocket edition (components/games, games/pocket.h) as a page of the product. The other half of arcade_page.h.
//
// The card has 60 KB to spare and one processor without a floating point unit. So nothing of this exists before the page is opened, and nothing is left when it
// is closed: the game, its three tasks and the speaker channel are made in Open() and given back in Close(). The pictures cost no memory at all: the game paints
// into the picture memory of the card (gfx::Framebuffer), and the page sends the rows doubled to the panel by itself: only those that have changed, by a task of
// its own, while the next picture is painted. Only while something lies over the page (a
// toast, the island) or a page opens or closes does the interface draw, as everywhere else.
#include "sdkconfig.h"
#if CONFIG_IDF_TARGET_ESP32C6

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>

#include <sys/stat.h>
#include <unistd.h>

#include <esp_cpu.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_partition.h>
#ifdef ANET_TEST_BUILD
#include <sys/stat.h>
#endif
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "anode.h"
#include "arcade_page.h"
#include "fx.h"
#include "games/pocket.h"
#include "games/pocket_sound.h"
#include "hw.h"
#include "i18n.h"
#include "look.h"
#include "mind.h"
#include "mm.h"
#include "pocket_content.h"
#include "power.h"
#include "store.h"

namespace arcade_page {
namespace {

constexpr int kSpare = 14 * 1024;                   // what must be left when the game has everything it wants: 8 KB for the moment in which a record is written (store.h), the rest for the card
constexpr int kTasks = 3072 + 2560 + 2560 + 1536;   // the stacks of the three tasks, and what belongs to them
constexpr int kSpeaker = 5 * 1024;                  // the channel to the speaker with its four blocks
constexpr int64_t kPictureUs = 33000;               // not more than one picture in this time: the rest of it belongs to the other tasks, and to the battery

// What exists while the page is open: one piece of memory.
struct Room {
    games::PocketMixer mixer;
    games::Motion ring[32];                         // 160 ms of readings
    std::atomic<uint32_t> in{0}, out{0};
    std::atomic<bool> end{false};                   // the tasks are to end
    std::atomic<bool> dark{false};                  // the screen was off meanwhile: the game waits for a key
    std::atomic<TaskHandle_t> mix{nullptr}, motion{nullptr}, send{nullptr};
    // The picture on its way: belongs to the sending task from the notification until `idle` is given.
    SemaphoreHandle_t idle = nullptr; const games::Pocket* from = nullptr; games::Pocket::Rows runs[games::Pocket::kMostRuns]; int count = 0;
    std::atomic<bool> failed{false}; std::atomic<uint32_t> send_us{0}, send_most{0}, rows{0}, windows{0};
    std::atomic<uint32_t> gaps{0}, level{0}, level_least{~0u}, blocks{0}, mix_left{0}, motion_left{0}, readings{0}, late{0}, lost{0}, longest{0};
};
// No connection begins while the game is open (hw::NetHold): the room of the encrypted ones holds the stacks of the tasks and what they share.
struct Loan {
    uint8_t* pool = nullptr; size_t size = 0, used = 0; TaskHandle_t tasks[3] = {}; int n = 0;
    void Take() { if (!pool) pool = static_cast<uint8_t*>(mm::LendPool(&size)), used = 0, n = 0; }
    void* Get(size_t n) { n = (n + 15) & ~size_t{15}; if (!pool || used + n > size) return nullptr; void* p = pool + used; used += n; return p; }
    bool Has(const void* p) const { return pool && p >= pool && p < pool + size; }
    // A task that deletes itself is taken out of the lists by the idle task some time later, and until then its stack must stay. So these wait, and are deleted here.
    void Return() {
        for (; n > 0; --n) { while (eTaskGetState(tasks[n - 1]) != eSuspended) vTaskDelay(1); vTaskDelete(tasks[n - 1]); }
        if (pool) mm::ReturnPool(pool);
        pool = nullptr;
    }
} loan;
BaseType_t Begin(TaskFunction_t f, const char* name, uint32_t stack, UBaseType_t priority, TaskHandle_t* t) {
    auto* tcb = static_cast<StaticTask_t*>(loan.Get(sizeof(StaticTask_t))); auto* s = tcb ? static_cast<StackType_t*>(loan.Get(stack)) : nullptr;
    if (!s) return xTaskCreate(f, name, stack, nullptr, priority, t);
    *t = xTaskCreateStatic(f, name, stack / sizeof(StackType_t), nullptr, priority, s, tcb); if (!*t) return pdFAIL;
    loan.tasks[loan.n++] = *t; return pdPASS;
}
[[noreturn]] void End() { if (int here; loan.Has(&here)) while (true) vTaskSuspend(nullptr); vTaskDelete(nullptr); while (true) {} }
Room* room = nullptr; std::atomic<bool> give_{false};

// Above everything that paints or talks to the network: a block of 15 ms takes less than one to mix.
void MixTask(void*) {
    Room& r = *room; int16_t block[240]; int silent = 0; uint32_t sent_at = 0; bool on = false; int64_t ends = 0; bool full = false;      // full: it has been full since the sound began; ends: when what has been given to the speaker will have been played
    while (!r.end.load()) {
        const bool lit = power::ScreenOn(), any = lit && r.mixer.Mix(block, 240);      // in the dark nothing sounds, not even the sea: the interface sleeps and could not end a tone
        if (!lit) std::memset(block, 0, sizeof block);
        silent = any ? 0 : silent + 1;
        if (silent > 100) {      // a second and a half: the amplifier rests
            if (on) hw::AudioPlayStop();
            on = full = false; r.mix_left.store(uxTaskGetStackHighWaterMark(nullptr)); ulTaskNotifyTake(pdTRUE, portMAX_DELAY); silent = 0; continue;
        }
        const int64_t now = esp_timer_get_time(); if (on) { const uint32_t left = ends > now ? static_cast<uint32_t>(ends - now) : 0; r.level.fetch_add(left / 100); r.blocks.fetch_add(1); if (full && left < r.level_least.load()) r.level_least.store(left); }      // how much sound is still there when the next block is ready
        if (on) r.gaps.fetch_add(hw::AudioUnderruns() - sent_at);
        on = true; if (hw::AudioPlayStream(block, 240) != ESP_OK) vTaskDelay(pdMS_TO_TICKS(15)); sent_at = hw::AudioUnderruns();
        const int64_t t = esp_timer_get_time(); full |= t - now > 2000; ends = t - now > 2000 ? t + 60000 : std::max(ends, t) + 15000;      // it had to wait for room: then all four blocks of the speaker are full
    }
    if (on) hw::AudioPlayStop();
    r.mix_left.store(uxTaskGetStackHighWaterMark(nullptr)); r.mix.store(nullptr); End();
}
// A swing is over in a tenth of a second: the sensor is read two hundred times a second, however long a picture takes.
void MotionTask(void*) {
    Room& r = *room; int64_t last = 0; TickType_t wake = xTaskGetTickCount();
    while (!r.end.load()) {
        if (!power::ScreenOn()) { r.dark.store(true); last = 0; vTaskDelay(pdMS_TO_TICKS(100)); wake = xTaskGetTickCount(); continue; }
        hw::ImuSample s;
        if (hw::ImuRead(&s) == ESP_OK) {
            const int64_t now = esp_timer_get_time(); const uint32_t i = r.in.load();
            // Late: more than 8 ms after the one before. Lost: nobody has fetched the last 32; the interface stands still (a record is written, a test on the console).
            if (i - r.out.load() >= 32) r.lost.fetch_add(1); else {
                if (const uint32_t us = static_cast<uint32_t>(now - last); last && us > 8000) { r.late.fetch_add(1); if (us > r.longest.load()) r.longest.store(us); }
                r.ring[i % 32] = {s.ax, s.ay, s.az, s.gx, s.gy, s.gz, last ? std::min(0.1f, (now - last) / 1e6f) : 0.005f, (hw::InputKeysDown() & hw::kKeyActA) != 0}; r.in.store(i + 1); last = now; r.readings.fetch_add(1);
            }
        }
        if (xTaskGetTickCount() - wake > pdMS_TO_TICKS(50)) wake = xTaskGetTickCount();
        xTaskDelayUntil(&wake, std::max<TickType_t>(1, pdMS_TO_TICKS(5)));
    }
    r.motion_left.store(uxTaskGetStackHighWaterMark(nullptr)); r.motion.store(nullptr); End();
}

// A row takes 0.26 ms on the wire and a tenth of that to make ready, so it mostly sleeps. Above the interface, which paints meanwhile, below sensor and sound.
void SendTask(void*) {
    Room& r = *room;
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY); if (r.end.load()) break;
        const int64_t t0 = esp_timer_get_time(); esp_err_t result = ESP_OK; int rows = 0;
        for (int i = 0; i < r.count && result == ESP_OK; ++i) {
            const auto& q = r.runs[i]; result = hw::DisplayBegin(0, q.from * 2, gfx::kWidth, q.n * 2); if (result != ESP_OK) break;
            for (int y = q.from; y < q.from + q.n && result == ESP_OK; ++y) {
                uint16_t fine[gfx::kWidth]; bool face = false;      // a portrait stands there: both rows of the panel are different
                for (int half = 0; half < 2 && result == ESP_OK && r.from->Faced(y, half, fine); ++half) { face = true; for (uint16_t& v : fine) v = __builtin_bswap16(v); result = hw::DisplayStream(fine, sizeof fine); }
                if (!face) result = hw::DisplayDoubled(r.from->Copy(y), gfx::kWidth / 2);
            }
            const esp_err_t end = hw::DisplayEnd(); if (result == ESP_OK) result = end; rows += q.n;
        }
        const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - t0); r.send_us.fetch_add(us); if (us > r.send_most.load()) r.send_most.store(us); r.rows.fetch_add(rows); r.windows.fetch_add(r.count);
        if (result != ESP_OK) r.failed.store(true);
        xSemaphoreGive(r.idle);
    }
    r.send.store(nullptr); End();
}
void UntilSent() { if (room && room->idle) { xSemaphoreTake(room->idle, portMAX_DELAY); xSemaphoreGive(room->idle); } }

constexpr char kSaves[] = "/store/g";
class Card final : public games::Sink {
public:
    void Sound(const char* name, int n) override {
        if (room) { room->mixer.Start(name, n); if (TaskHandle_t t = room->mix.load()) xTaskNotifyGive(t); }
        static constexpr struct { const char* name; int ms; } kFelt[] = {{"thunder", 90}, {"puff", 30}};
        for (const auto& f : kFelt) if (!std::strcmp(name, f.name)) Rumble(f.ms);
    }
    void Rumble(int ms) override { if (fx::Haptics() && ms > 0) hw::MotorPulse(ms), ++pulses; }
    void Hold(float hz, float level, float noise) override { if (!room) return; room->mixer.Hold(hz, level, noise); if (level > 0) if (TaskHandle_t t = room->mix.load()) xTaskNotifyGive(t); }
    bool Chinese() override { return i18n::Zh(); }
    // Written at once and by the task of the interface: there is no memory for a copy. The game asks for it only where the picture stands still.
    int Load(const char* name, void* data, int most) override {
        int n = -1; store::Pin(true);
        if (store::Available()) {
            char path[40]; std::snprintf(path, sizeof path, "%s/%s", kSaves, name);
            if (FILE* f = std::fopen(path, "rb")) { std::setvbuf(f, nullptr, _IONBF, 0); n = static_cast<int>(std::fread(data, 1, most, f)); std::fclose(f); }
            else n = errno == ENOENT || errno == ENOTDIR ? 0 : -1;
        }
        store::Pin(false); read = true; return n;      // the volume is released after this step: the game reads several records in one
    }
    bool Save(const char* name, const void* data, int n) override {
        const int64_t t0 = esp_timer_get_time(); store::Pin(true); bool ok = false;
        if (store::Available()) {
            char path[40]; std::snprintf(path, sizeof path, "%s/%s", kSaves, name); struct stat old;
            FILE* f = !stat(path, &old) && old.st_size == n ? std::fopen(path, "r+b") : nullptr; if (!f) f = std::fopen(path, "wb");      // over the old one of the same length: the table of the files stays as it is
            if (!f) { mkdir(kSaves, 0775); f = std::fopen(path, "wb"); }
            if (f) { std::setvbuf(f, nullptr, _IONBF, 0); ok = std::fwrite(data, 1, n, f) == static_cast<size_t>(n) && !fsync(fileno(f)); ok = !std::fclose(f) && ok; }
        }
        store::Pin(false); store::Release(); save_ms = static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000); ++saves; saved = ok; if (!ok) ESP_LOGW("games", "%s was not kept", name); return ok;
    }
    games::Clock Outside() override {
        if (!hw::TimeValid()) return {};
        const time_t now = time(nullptr); tm t{}; localtime_r(&now, &t); const int y = t.tm_year + 1900 - (t.tm_mon < 2), m = (t.tm_mon + 10) % 12, era = y / 400, yoe = y - era * 400, doy = (153 * m + 2) / 5 + t.tm_mday - 1;
        return {true, era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468, t.tm_hour * 60 + t.tm_min};
    }
    uint32_t save_ms = 0, saves = 0, pulses = 0; bool saved = false, read = false;
};
Card card;

// The keys as they were pressed, one change a step, so that a short press between two pictures is not lost; and what the sensor has read.
class Fingers final : public games::HandSource {
public:
    games::Hands Next() override {
        if (n_) { const uint8_t k = q_[0]; std::memmove(q_, q_ + 1, --n_); down_[k & 7] = k & 8; }
        games::Hands h; h.left = down_[0]; h.right = down_[1]; h.up = down_[2]; h.down = down_[3]; h.a = down_[4]; h.b = down_[5]; h.select = down_[6]; h.motion = m_; h.motions = got_; got_ = 0; return h;
    }
    void Press(int k, bool down) { if (n_ < static_cast<int>(sizeof q_)) q_[n_++] = static_cast<uint8_t>(k | (down ? 8 : 0)); }
    void Read() { if (!room) return; const uint32_t in = room->in.load(); uint32_t i = room->out.load(); for (got_ = 0; i != in && got_ < 32; ++i) m_[got_++] = room->ring[i % 32]; room->out.store(i); }
    void Clear() { n_ = got_ = 0; std::fill(down_, down_ + 7, false); }
private:
    uint8_t q_[16]; int n_ = 0, got_ = 0; bool down_[7] = {}; games::Motion m_[32];
};

class PocketPage final : public ui::Page {
public:
    const char* Name() const override { return "games"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    bool CursorVisible() const override { return false; }
    bool FadeTransition() const override { return true; }
    uint32_t IdleTimeoutMs() const override { return game_ && !game_->Paused() ? 300000 : 60000; }      // a game without an end must not burn all night

    void Enter() override { open_ = true; mine_ = xTaskGetCurrentTaskHandle(); hw::NetHold(true); mind::Yield(true); since_open_ = esp_timer_get_time(); by_ui_ = true; asked_ = false; copied_ = 0; std::fill(shown_, shown_ + 6, 255); Count(); }
    void Leave() override { open_ = false; mine_ = nullptr; hw::NetHold(false); pocket_content::End(); Close(); mind::Yield(false); }

    bool HandleKey(const hw::KeyEvent& e) override {
        int k;
        switch (e.key) {
            case hw::kKeyLeft: k = 0; break;
            case hw::kKeyRight: k = 1; break;
            case hw::kKeyUp: k = 2; break;
            case hw::kKeyDown: k = 3; break;
            case hw::kKeyActA: k = 4; break;       // the product shell: the large A at the side, so that it can be held while the pad is used
            case hw::kKeyActB: k = 5; break;
            case hw::kKeyPwrA: k = 7; break;
            case hw::kKeyPwrB: k = 6; break;
            default: return true;
        }
        Press(k, e.pressed); return true;
    }
    void Press(int k, bool down) {
        if (!game_) { if (down && k == 5) ui::Pop(); return; }
        if (k == 7) { if (down) game_->Start(); } else fingers_->Press(k, down);
    }

    bool Update(float dt) override {
        if (!open_) return false;
        if (give_.load()) { ui::Pop(); return false; }      // somebody wants to write where the content lies
        if (!game_) return Try();
        if (room->dark.exchange(false) && !game_->Paused()) fingers_->Clear(), game_->Start();      // once: a key that comes during the pause, with the display dark, is for the pause
        const int64_t t0 = esp_timer_get_time(); fingers_->Read(); game_->Run(dt, *fingers_, card); if (card.read) card.read = false, store::Release();      // mounted it would hold 9 KB for 45 s more
        const int64_t t1 = esp_timer_get_time(); step_us_ += t1 - t0; step_most_ = std::max(step_most_, t1 - t0); if (t1 - t0 > 60000) std::printf("HC games long step ms=%.1f page=%s\n", (t1 - t0) / 1000.0, game_->Where());
        if (game_->Over()) { ui::Pop(); return false; }
        if (script_) Follow();
        Lamps();
        const bool above = by_ui_ || ui::Above(); by_ui_ = false;      // the interface has just drawn this page: it opens, or something lies over it. It goes on until it has nothing more to draw
        if (t1 - sent_at_ < kPictureUs || !game_->Fresh()) return false;
        if (above) return ui::Above();
        game_->Draw(); const int64_t t2 = esp_timer_get_time(); draw_us_ += t2 - t1; draw_most_ = std::max(draw_most_, t2 - t1);
        UntilSent(); const int64_t t3 = esp_timer_get_time(); wait_us_ += t3 - t2; Send(); copy_us_ += esp_timer_get_time() - t3; sent_at_ = t1; ++pictures_; return false;
    }
    // For the interface. It has cleared the picture memory, so that the picture is painted anew, spread over it, and painted once more afterwards.
    void Draw() override {
        by_ui_ = true; sent_at_ = esp_timer_get_time();
        if (!game_) { if (asked_) { char b[64]; if (copied_ > 0) std::snprintf(b, sizeof b, T("Copying from the TF card: %d%%", "正在从 TF 卡复制：%d%%"), copied_); gfx::TextCentered(kFontUi, gfx::kWidth / 2, gfx::kHeight / 2 - kFontUi.height / 2, copied_ > 0 ? b : T("One moment", "请稍候"), look::kMuted); } return; }
        Show();
    }
    void Show() { if (!game_) return; UntilSent(); game_->Forget(); game_->Anew(); game_->Draw(); game_->Spread(); }

    bool There() const { return mine_ != nullptr; }
    bool Mine() const { return mine_ == xTaskGetCurrentTaskHandle(); }
    bool Playing() const { return game_ != nullptr; }
    void Watch() { if (game_) game_->Auto(); }
    void Jump(const char* word) { const bool ok = game_ && game_->GoTo(word); Count(); std::printf("HC games jump ok=%d to=%s\n", ok, word); }
    // It plays by itself until it has landed something, says what happens and when, and pauses. Nothing of it is kept: a game that plays by itself does not save.
    void Catch() { if (!game_) return; if (game_->Paused()) game_->Start(); game_->Auto(); game_->Counts(&landed_, &lost_); script_ = true; landing_ = 0; script_at_ = esp_timer_get_time(); gaps_ = room->gaps.load(); pulses_ = card.pulses; where_ = ""; Count(); }
    // A record is written while something sounds: a melody and a held tone. Three times, with a rest between.
    void SaveTest() {
        if (!game_) return;
        for (int k = 0; k < 3; ++k) {
            card.Sound("home", 0); card.Hold(220, 0.05f, 0.2f); vTaskDelay(pdMS_TO_TICKS(300)); const uint32_t gaps = room->gaps.load(), saves = card.saves; const int64_t t = esp_timer_get_time(); game_->Keep(card); const int64_t spent = esp_timer_get_time() - t; vTaskDelay(pdMS_TO_TICKS(300));
            std::printf("HC games save %d kept=%d ok=%d ms=%.1f gaps=%u free=%u lowest=%u ui_stack=%u\n", k + 1, static_cast<int>(card.saves - saves), card.saved, spent / 1000.0, static_cast<unsigned>(room->gaps.load() - gaps), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                        static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
        }
        card.Hold(0, 0, 0);
    }

    void Report() {
        const int64_t now = esp_timer_get_time(); const double n = std::max<uint32_t>(1, pictures_), s = std::max<int64_t>(1, now - since_) / 1e6;
        std::printf("HC games state=%s page=%s kinds=%d fps=%.1f step_ms=%.2f step_most=%.1f draw_ms=%.1f draw_most=%.1f wait_ms=%.1f copy_ms=%.1f send_ms=%.1f send_most=%.1f rows=%.1f windows=%.1f gaps=%u sound_ms=%.0f sound_least=%.0f readings=%u rate=%.0f late=%u longest_ms=%.1f lost=%u saves=%u save_ms=%u free=%u largest=%u lowest=%u ui_stack=%u mix_stack=%u motion_stack=%u send_stack=%u pulses=%u\n",
                    game_ ? game_->Paused() ? "pause" : "run" : "-", game_ ? game_->Where() : "", game_ ? game_->Score() : 0, pictures_ / s, step_us_ / 1000.0 / n, step_most_ / 1000.0, draw_us_ / 1000.0 / n, draw_most_ / 1000.0, wait_us_ / 1000.0 / n, copy_us_ / 1000.0 / n,
                    room ? room->send_us.load() / 1000.0 / n : 0.0, room ? room->send_most.load() / 1000.0 : 0.0, room ? room->rows.load() / n : 0.0, room ? room->windows.load() / n : 0.0,
                    static_cast<unsigned>(room ? room->gaps.load() : 0), room ? room->level.load() / 10.0 / std::max<uint32_t>(1, room->blocks.load()) : 0.0, room && room->blocks.load() ? room->level_least.load() / 1000.0 : 0.0, static_cast<unsigned>(room ? room->readings.load() : 0), room ? room->readings.load() / s : 0.0, static_cast<unsigned>(room ? room->late.load() : 0), room ? room->longest.load() / 1000.0 : 0.0, static_cast<unsigned>(room ? room->lost.load() : 0), static_cast<unsigned>(card.saves), static_cast<unsigned>(card.save_ms),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                    static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)), static_cast<unsigned>(Left(room ? room->mix.load() : nullptr)), static_cast<unsigned>(Left(room ? room->motion.load() : nullptr)), static_cast<unsigned>(Left(room ? room->send.load() : nullptr)), static_cast<unsigned>(card.pulses));
        Count();
    }
    // How long this processor takes for a million instructions, for a picture of the game, and for sending one. The shortest of three, since the radio and the clock interrupt.
    void Speed() {
        int64_t loop = 1 << 30, add = 1 << 30, paint = 1 << 30, send = 1 << 30; uint32_t cycles = ~0u; volatile float keep = 0;
        for (int k = 0; k < 3; ++k) {
            int64_t t = esp_timer_get_time(); const uint32_t c = esp_cpu_get_cycle_count(); uint32_t n = 500000; asm volatile("1: addi %0, %0, -1\n bnez %0, 1b" : "+r"(n)); cycles = std::min(cycles, esp_cpu_get_cycle_count() - c); loop = std::min(loop, esp_timer_get_time() - t);
            t = esp_timer_get_time(); float f = 0.1f + k; for (int i = 0; i < 10000; ++i) f = f * 0.999f + 0.37f; keep = f; add = std::min(add, esp_timer_get_time() - t);
            if (game_) { UntilSent(); game_->Anew(); game_->Forget(); t = esp_timer_get_time(); game_->Draw(); int64_t u = esp_timer_get_time(); paint = std::min(paint, u - t); Send(); UntilSent(); send = std::min(send, esp_timer_get_time() - u); }
        }
        (void)keep;
        std::printf("HC games speed million_ms=%.2f cycles=%u float_us=%.2f", loop / 1000.0, static_cast<unsigned>(cycles), add / 10000.0);      // float: one multiplication and one addition
        if (game_) std::printf(" page=%s picture_ms=%.1f send_ms=%.1f\n", game_->Where(), paint / 1000.0, send / 1000.0); else std::printf("\n");
        Count();
    }

private:
    void Follow() {
        int landed, lost; game_->Counts(&landed, &lost); const double at = (esp_timer_get_time() - script_at_) / 1e6; const unsigned gaps = room->gaps.load() - gaps_, pulses = card.pulses - pulses_;
        if (std::strcmp(where_, game_->Where())) where_ = game_->Where(), std::printf("HC games catch t=%.1f page=%s gaps=%u pulses=%u\n", at, where_, gaps, pulses);
        if (lost != lost_) lost_ = lost, std::printf("HC games catch t=%.1f lost gaps=%u pulses=%u\n", at, gaps, pulses);
        if (landed != landed_) landed_ = landed, landing_ = 1, std::printf("HC games catch t=%.1f landed gaps=%u pulses=%u\n", at, gaps, pulses);
        if (landing_ == 1 && !std::strcmp(where_, "catch")) landing_ = 2;
        if (landing_ == 2 && std::strcmp(where_, "catch")) { landing_ = 0; script_ = false; game_->Start(); std::printf("HC games catch over t=%.1f gaps=%u pulses=%u\n", at, gaps, pulses); Report(); }      // from the page of the catch back on the water
    }
    static unsigned Left(TaskHandle_t t) { return t ? uxTaskGetStackHighWaterMark(t) : 0; }
    void Count() { since_ = esp_timer_get_time(); pictures_ = 0; step_us_ = draw_us_ = wait_us_ = copy_us_ = step_most_ = draw_most_ = 0; if (room) room->send_us.store(0), room->send_most.store(0), room->rows.store(0), room->windows.store(0), room->readings.store(0), room->late.store(0), room->lost.store(0), room->level.store(0), room->blocks.store(0), room->level_least.store(~0u), room->longest.store(0); }
    // A handshake with the network needs the memory the game wants: it is waited for, and no new one begins while the page is open (card.cc).
    bool Try() {
        if (by_ui_ && !asked_) { by_ui_ = false; asked_ = true; return true; }      // first the words, then the work
        if (copied_ == 0 && anode::Busy() && esp_timer_get_time() - since_open_ < 20000000) { by_ui_ = false; return false; }      // looking on the TF card takes 14 KB: not beside a fetch
        if (copied_ >= 0 && (copied_ > 0 || pocket_content::Wanted())) { by_ui_ = false; const int k = pocket_content::Step(); if (k < 0 || k == 100) { copied_ = -1; since_open_ = esp_timer_get_time(); } else copied_ = std::max(1, k); return true; }      // the rest of the coast comes from the TF card, once
        copied_ = -1; const int64_t waited = esp_timer_get_time() - since_open_; if ((anode::Busy() && waited < 20000000) || (!Enough() && waited < 8000000)) { by_ui_ = false; return false; }      // soon after the card has started, the network still holds memory that it gives back
        if (!Open()) { open_ = false; Close(); ui::Pop(); ui::Toast(T("Not enough memory now", "现在内存不够"), true); return false; }
        std::printf("HC games open content=%u pages=%d free=%u largest=%u\n", games::Pocket::Content(), games::Pocket::FirstPage(), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
        by_ui_ = false; Count(); return false;
    }
    static bool Enough() {
        return static_cast<int>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)) >= games::Pocket::Need() + static_cast<int>(sizeof(Fingers)) + kTasks + (mm::PoolIdle() ? -games::Pocket::Largest() - 3072 : static_cast<int>(sizeof(Room))) + kSpeaker + kSpare && static_cast<int>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)) >= (mm::PoolIdle() ? 9 * 1024 : games::Pocket::Largest() + 1024);
    }
    bool Open() {
        const size_t free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        std::printf("HC games before free=%u largest=%u\n", static_cast<unsigned>(free), static_cast<unsigned>(largest)); free_before_ = free;
        if (!Enough()) return false;
        loan.Take(); void *const lap = loan.Get(games::Pocket::Largest()), *const at = loan.Get(sizeof(Room));      // the largest first: the stacks that do not fit any more come from the heap
         if (!(room = at ? new (at) Room : new (std::nothrow) Room) || !(fingers_ = new (std::nothrow) Fingers) || !(game_ = games::Pocket::Open(esp_random(), gfx::Framebuffer(), lap))) return false;
        const uint8_t* sounds = nullptr; uint32_t size = 0; if (game_->Sounds(&sounds, &size)) room->mixer.Open(sounds, size);
        TaskHandle_t t = nullptr;
        if (hw::AudioHold(true) == ESP_OK && Begin(MixTask, "game_mix", 3072, 8, &t) == pdPASS) room->mix.store(t); else return false;
        if (!(room->idle = xSemaphoreCreateBinary())) return false;
        xSemaphoreGive(room->idle); room->from = game_; if (Begin(SendTask, "game_send", 3072, 6, &t) == pdPASS) room->send.store(t); else return false;
        game_->Wait(UntilSent); gfx::BeforeFrame(UntilSent);
        if (Begin(MotionTask, "game_motion", 2560, 7, &t) == pdPASS) room->motion.store(t);      // without it the keys are left
        return true;
    }
    void Close() {
        if (game_) { game_->Rest(card); }
        if (room) {
            UntilSent(); gfx::BeforeFrame(nullptr); room->end.store(true); room->mixer.Stop();
            for (int i = 0; i < 300 && (room->mix.load() || room->motion.load() || room->send.load()); ++i) { for (TaskHandle_t t : {room->mix.load(), room->send.load()}) if (t) xTaskNotifyGive(t); vTaskDelay(pdMS_TO_TICKS(10)); }
            vTaskDelay(pdMS_TO_TICKS(20));      // the idle task gives their stacks back
            hw::AudioHold(false);
        }
        const bool had = game_; if (loan.Has(game_)) game_->~Pocket(); else delete game_; game_ = nullptr; delete fingers_; fingers_ = nullptr; if (room && room->idle && !room->send.load()) vSemaphoreDelete(room->idle), room->idle = nullptr;
        if (room && (room->mix.load() || room->motion.load() || room->send.load())) { ESP_LOGE("games", "a task did not end"); loan.pool = nullptr; loan.n = 0; }      // rather lost than taken from under it
        else { if (loan.Has(room)) room->~Room(); else delete room; loan.Return(); }
        room = nullptr; games::Pocket::Release(); store::Release(); hw::LedsOff();
        if (had) std::printf("HC games closed free=%u before=%u\n", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), static_cast<unsigned>(free_before_));
    }
    // Hands over the rows that have changed. Nothing is on its way: UntilSent.
    void Send() {
        if (room->failed.exchange(false)) game_->Forget();      // the panel has not got all of it
        room->count = game_->Changed(room->runs); if (!room->count) return;
        xSemaphoreTake(room->idle, portMAX_DELAY); xTaskNotifyGive(room->send.load()); ui::PanelTaken();
    }
    // Warm white, only when something has changed, thirty times a second at most.
    void Lamps() {
        const int64_t now = esp_timer_get_time(); if (now - lamps_at_ < 33000) return; uint8_t v[6], rgb[15];
        for (int i = 0; i < 6; ++i) v[i] = fx::Lights() ? static_cast<uint8_t>(std::lround(std::clamp(static_cast<float>(game_->lamps[i]), 0.0f, 1.0f) * hw::kLedChannelLimit)) : 0;
        if (!std::memcmp(v, shown_, 6)) return;
        lamps_at_ = now; for (int i = 0; i < 5; ++i) { rgb[3 * i] = v[i]; rgb[3 * i + 1] = v[i] * 3 / 4; rgb[3 * i + 2] = v[i] / 2; }
        if (std::memcmp(v, shown_, 5)) hw::LedArray(rgb);
        if (v[5] != shown_[5]) hw::LedStatus(v[5], v[5] * 3 / 4, v[5] / 2);
        std::memcpy(shown_, v, 6);
    }

    games::Pocket* game_ = nullptr; Fingers* fingers_ = nullptr;
    bool open_ = false, by_ui_ = false, asked_ = false, script_ = false; int landing_ = 0, landed_ = 0, lost_ = 0; uint32_t gaps_ = 0, pulses_ = 0; int64_t script_at_ = 0; const char* where_ = ""; uint8_t shown_[6] = {}; size_t free_before_ = 0;
    TaskHandle_t mine_ = nullptr;      // of the interface, while the page is there
    int copied_ = 0;      // per cent; -1: there is nothing to copy
    int64_t since_open_ = 0, sent_at_ = 0, lamps_at_ = 0, since_ = 0, step_us_ = 0, draw_us_ = 0, wait_us_ = 0, copy_us_ = 0, step_most_ = 0, draw_most_ = 0; uint32_t pictures_ = 0;
};
PocketPage page;
}  // namespace
// Whoever writes to the partitions behind which the content lies has the game closed first; the pages are given back in Leave(). CMakeLists.txt leads every call of these two functions here (--wrap), so that no update can forget it.
bool FreeContent() {      // false: it could not be closed, and nothing may be written
    if (page.Mine() && pocket_content::Copying()) return true;      // the installer writes there itself, before the game is opened
    if (!page.There()) return true;
    if (page.Mine()) { ui::Pop(); page.Leave(); return true; }
    give_.store(true); for (int i = 0; i < 500 && page.There(); ++i) vTaskDelay(pdMS_TO_TICKS(10));
    give_.store(false); return !page.There();
}
namespace {
}  // namespace

ui::Page* Page() { return &page; }
bool IsArcadePage(const ui::Page* p) { return p == &page; }
bool WantsKeys() { return ui::TopPage() == &page; }
bool WantsWheel() { return false; }
void Turn(int) {}
bool Playing() { return page.Playing(); }
void Show() { if (ui::TopPage() == &page) page.Show(); }

#ifdef ANET_TEST_BUILD
// "give": the content that lies in the flash goes to the TF card, into the folder tidings and nowhere else, for a test of pocket_content.cc.
static void Give(void*) {
    int parts = 0; if (hw::StorageMount() == ESP_OK) {
        mkdir("/sdcard/tidings", 0775); games::Pocket::Part p; auto* b = static_cast<uint8_t*>(malloc(4096));
        for (int i = 0; b && games::Pocket::PartAt(i, &p); ++i) {
            const esp_partition_t* q = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(p.kind), p.partition); uint32_t h[4] = {}; char path[48]; std::snprintf(path, sizeof path, "/sdcard/tidings/tidepock.%d.pak", i);
            if (!q || esp_partition_read(q, p.at, h, sizeof h) != ESP_OK || h[0] != 0x4b434150 || h[2] > p.room) break;
            FILE* f = std::fopen(path, "wb"); bool ok = f; for (uint32_t at = 0; ok && at < h[2]; at += 4096) { const uint32_t n = std::min<uint32_t>(4096, h[2] - at); ok = esp_partition_read(q, p.at + at, b, n) == ESP_OK && std::fwrite(b, 1, n, f) == n; }
            if (f) ok = !std::fclose(f) && ok;
            parts += ok;
        }
        free(b); hw::StorageUnmount(); std::printf("HC games given parts=%d\n", parts);
    } else std::printf("HC games given parts=0 no card\n");
    vTaskDelete(nullptr);
}
static void Spoil(void*) {
    const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x40), "bootanim"); const esp_err_t e = p ? esp_partition_erase_range(p, 0x78000 + 0x20000, 4096) : ESP_FAIL;
    std::printf("HC games spoiled=%s open=%d\n", esp_err_to_name(e), page.There());
}
#endif
void Command(const char* a) {
    while (*a == ' ') ++a;
    power::Touch();
    if (!std::strncmp(a, "open", 4)) { if (!ui::Contains(&page)) ui::Push(&page); return; }
    if (!std::strncmp(a, "speed", 5)) { page.Speed(); return; }
    if (!std::strncmp(a, "save", 4)) { page.SaveTest(); return; }
    if (!std::strncmp(a, "catch", 5)) { page.Catch(); return; }
    if (!std::strncmp(a, "jump ", 5)) { page.Jump(a + 5); return; }      // after "watch": harbour, stall, shop, mail, tanks, evening, chart, book<leaf>, water<0..11>, tale<row>
#ifdef ANET_TEST_BUILD
    if (!std::strncmp(a, "lang ", 5)) { i18n::Set(!std::strncmp(a + 5, "zh", 2) ? i18n::Lang::kZh : i18n::Lang::kEn); return; }
    if (!std::strncmp(a, "give", 4)) { xTaskCreate(Give, "give", 6144, nullptr, 3, nullptr); return; }
    if (!std::strncmp(a, "spoil", 5)) {      // what an update would do while the game is open: a sector in the midst of the second part is erased, from a task of its own ("spoil") or from this one ("spoil here"). The content has to be installed anew afterwards
        if (std::strstr(a, "here")) Spoil(nullptr); else xTaskCreate([](void*) { Spoil(nullptr); vTaskDelete(nullptr); }, "spoil", 3072, nullptr, 3, nullptr);
        return;
    }
#endif
    if (!std::strncmp(a, "watch", 5)) { page.Watch(); std::printf("HC games watch ok=%d\n", page.Playing()); return; }
    if (!std::strncmp(a, "key ", 4)) {      // key <name> [down|up]
        static constexpr const char* kNames[8] = {"left", "right", "up", "down", "a", "b", "select", "start"}; char name[8] = "", how[6] = ""; std::sscanf(a + 4, "%7s %5s", name, how);
        for (int k = 0; k < 8; ++k) if (!std::strcmp(name, kNames[k]) && WantsKeys()) { if (std::strcmp(how, "up")) page.Press(k, true); if (std::strcmp(how, "down")) page.Press(k, false); }
        return;
    }
    page.Report();
}
}  // namespace arcade_page
extern "C" {
esp_err_t __real_esp_partition_write(const esp_partition_t* p, size_t at, const void* data, size_t size);
esp_err_t __real_esp_partition_erase_range(const esp_partition_t* p, size_t at, size_t size);
// Only where the content itself lies: behind it in "fonts" the store of the card writes all the time.
static bool Holds(const esp_partition_t* p, size_t at, size_t size) {
    games::Pocket::Part q; if (p && p->type == ESP_PARTITION_TYPE_DATA) for (int i = 0; games::Pocket::PartAt(i, &q); ++i) if (p->subtype == q.kind && at < q.at + q.room && at + size > q.at) return true;
    return false;
}
esp_err_t __wrap_esp_partition_write(const esp_partition_t* p, size_t at, const void* data, size_t size) { return Holds(p, at, size) && !arcade_page::FreeContent() ? ESP_ERR_INVALID_STATE : __real_esp_partition_write(p, at, data, size); }
esp_err_t __wrap_esp_partition_erase_range(const esp_partition_t* p, size_t at, size_t size) { return Holds(p, at, size) && !arcade_page::FreeContent() ? ESP_ERR_INVALID_STATE : __real_esp_partition_erase_range(p, at, size); }
}
#endif
