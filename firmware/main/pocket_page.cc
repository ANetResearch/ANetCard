// "Tidings" on the ESP32-C6: the pocket edition (components/games, games/pocket.h) as a page of the product. The other half of arcade_page.h.
//
// The card has 60 KB to spare and one processor without a floating point unit. So nothing of this exists before the page is opened, and nothing is left when it
// is closed: the game, its two tasks and the speaker channel are made in Open() and given back in Close(). The pictures cost no memory at all: the game paints
// into the picture memory of the card (gfx::Framebuffer), and the page sends the rows doubled to the panel by itself. Only while something lies over the page (a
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
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "anode.h"
#include "arcade_page.h"
#include "fx.h"
#include "games/pocket.h"
#include "games/pocket_sound.h"
#include "hw.h"
#include "i18n.h"
#include "look.h"
#include "power.h"
#include "store.h"

namespace arcade_page {
namespace {

constexpr int kSpare = 14 * 1024;                   // what must be left when the game has everything it wants: 8 KB for the moment in which a record is written (store.h), the rest for the card
constexpr int kTasks = 3072 + 2560 + 1024;          // the stacks of the two tasks, and what belongs to them
constexpr int kSpeaker = 5 * 1024;                  // the channel to the speaker with its four blocks
constexpr int64_t kPictureUs = 45000;               // not more than one picture in this time: twenty in a second are enough, the rest belongs to sound and swing

// What exists while the page is open: one piece of memory.
struct Room {
    games::PocketMixer mixer;
    games::Motion ring[32];                         // 160 ms of readings
    std::atomic<uint32_t> in{0}, out{0};
    std::atomic<bool> end{false};                   // the tasks are to end
    std::atomic<bool> dark{false};                  // the screen was off meanwhile: the game waits for a key
    std::atomic<TaskHandle_t> mix{nullptr}, motion{nullptr};
    std::atomic<uint32_t> gaps{0}, mix_left{0}, motion_left{0}, readings{0}, late{0};
};
Room* room = nullptr;

// Above everything that paints or talks to the network: a block of 15 ms takes less than one to mix.
void MixTask(void*) {
    Room& r = *room; int16_t block[240]; int silent = 0; uint32_t sent_at = 0; bool on = false;
    while (!r.end.load()) {
        const bool lit = power::ScreenOn(), any = lit && r.mixer.Mix(block, 240);      // in the dark nothing sounds, not even the sea: the interface sleeps and could not end a tone
        if (!lit) std::memset(block, 0, sizeof block);
        silent = any ? 0 : silent + 1;
        if (silent > 100) {      // a second and a half: the amplifier rests
            if (on) hw::AudioPlayStop();
            on = false; r.mix_left.store(uxTaskGetStackHighWaterMark(nullptr)); ulTaskNotifyTake(pdTRUE, portMAX_DELAY); silent = 0; continue;
        }
        if (on) r.gaps.fetch_add(hw::AudioUnderruns() - sent_at);
        on = true; if (hw::AudioPlayStream(block, 240) != ESP_OK) vTaskDelay(pdMS_TO_TICKS(15)); sent_at = hw::AudioUnderruns();
    }
    if (on) hw::AudioPlayStop();
    r.mix_left.store(uxTaskGetStackHighWaterMark(nullptr)); r.mix.store(nullptr); vTaskDelete(nullptr);
}
// A swing is over in a tenth of a second: the sensor is read two hundred times a second, however long a picture takes.
void MotionTask(void*) {
    Room& r = *room; int64_t last = 0; TickType_t wake = xTaskGetTickCount();
    while (!r.end.load()) {
        if (!power::ScreenOn()) { r.dark.store(true); last = 0; vTaskDelay(pdMS_TO_TICKS(100)); wake = xTaskGetTickCount(); continue; }
        hw::ImuSample s;
        if (hw::ImuRead(&s) == ESP_OK) {
            const int64_t now = esp_timer_get_time(); const uint32_t i = r.in.load();
            if (last && now - last > 8000) r.late.fetch_add(1);
            if (i - r.out.load() < 32) { r.ring[i % 32] = {s.ax, s.ay, s.az, s.gx, s.gy, s.gz, last ? std::min(0.1f, (now - last) / 1e6f) : 0.005f}; r.in.store(i + 1); last = now; r.readings.fetch_add(1); }
        }
        if (xTaskGetTickCount() - wake > pdMS_TO_TICKS(50)) wake = xTaskGetTickCount();
        xTaskDelayUntil(&wake, std::max<TickType_t>(1, pdMS_TO_TICKS(5)));
    }
    r.motion_left.store(uxTaskGetStackHighWaterMark(nullptr)); r.motion.store(nullptr); vTaskDelete(nullptr);
}

constexpr char kSaves[] = "/store/g";
class Card final : public games::Sink {
public:
    void Sound(const char* name, int n) override {
        if (room) { room->mixer.Start(name, n); if (TaskHandle_t t = room->mix.load()) xTaskNotifyGive(t); }
        static constexpr struct { const char* name; int ms; } kFelt[] = {{"thunder", 90}, {"puff", 30}};
        for (const auto& f : kFelt) if (!std::strcmp(name, f.name)) Rumble(f.ms);
    }
    void Rumble(int ms) override { if (fx::Haptics() && ms > 0) hw::MotorPulse(ms); }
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
        store::Pin(false); return n;
    }
    bool Save(const char* name, const void* data, int n) override {
        const int64_t t0 = esp_timer_get_time(); store::Pin(true); bool ok = false;
        if (store::Available()) {
            char path[40]; std::snprintf(path, sizeof path, "%s/%s", kSaves, name); struct stat old;
            FILE* f = !stat(path, &old) && old.st_size == n ? std::fopen(path, "r+b") : nullptr; if (!f) f = std::fopen(path, "wb");      // over the old one of the same length: the table of the files stays as it is
            if (!f) { mkdir(kSaves, 0775); f = std::fopen(path, "wb"); }
            if (f) { std::setvbuf(f, nullptr, _IONBF, 0); ok = std::fwrite(data, 1, n, f) == static_cast<size_t>(n) && !fsync(fileno(f)); ok = !std::fclose(f) && ok; }
        }
        store::Pin(false); save_ms = static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000); ++saves; if (!ok) ESP_LOGW("games", "%s was not kept", name); return ok;
    }
    games::Clock Outside() override {
        if (!hw::TimeValid()) return {};
        const time_t now = time(nullptr); tm t{}; localtime_r(&now, &t); const int y = t.tm_year + 1900 - (t.tm_mon < 2), m = (t.tm_mon + 10) % 12, era = y / 400, yoe = y - era * 400, doy = (153 * m + 2) / 5 + t.tm_mday - 1;
        return {true, era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468, t.tm_hour * 60 + t.tm_min};
    }
    uint32_t save_ms = 0, saves = 0;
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

    void Enter() override { open_ = true; since_open_ = esp_timer_get_time(); by_ui_ = true; asked_ = false; std::fill(shown_, shown_ + 6, 255); Count(); }
    void Leave() override { open_ = false; Close(); }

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
        if (!game_) return Try();
        if (room->dark.exchange(false)) { fingers_->Clear(); if (!game_->Paused()) game_->Start(); }
        const int64_t t0 = esp_timer_get_time(); fingers_->Read(); game_->Run(dt, *fingers_, card); const int64_t t1 = esp_timer_get_time(); step_us_ += t1 - t0; step_most_ = std::max(step_most_, t1 - t0);
        if (game_->Over()) { ui::Pop(); return false; }
        Lamps();
        const bool above = by_ui_ || ui::Above(); by_ui_ = false;      // the interface has just drawn this page: it opens, or something lies over it. It goes on until it has nothing more to draw
        if (t1 - sent_at_ < kPictureUs || !game_->Fresh()) return false;
        if (above) return ui::Above();
        const games::Pen& p = game_->Draw(); const int64_t t2 = esp_timer_get_time(); draw_us_ += t2 - t1; draw_most_ = std::max(draw_most_, t2 - t1);
        Send(p); const int64_t t3 = esp_timer_get_time(); send_us_ += t3 - t2; sent_at_ = t1; ++pictures_; return false;
    }
    // For the interface. It has cleared the picture memory, so that the picture is painted anew, spread over it, and painted once more afterwards.
    void Draw() override {
        by_ui_ = true; sent_at_ = esp_timer_get_time();
        if (!game_) { if (asked_) gfx::TextCentered(kFontUi, gfx::kWidth / 2, gfx::kHeight / 2 - kFontUi.height / 2, T("One moment", "请稍候"), look::kMuted); return; }
        Show();
    }
    void Show() { if (!game_) return; game_->Anew(); game_->Draw(); game_->Spread(); }

    bool Playing() const { return game_ != nullptr; }
    void Watch() { if (game_) game_->Auto(); }

    void Report() {
        const int64_t now = esp_timer_get_time(); const double n = std::max<uint32_t>(1, pictures_), s = std::max<int64_t>(1, now - since_) / 1e6;
        std::printf("HC games state=%s page=%s kinds=%d fps=%.1f step_ms=%.2f step_most=%.1f draw_ms=%.1f draw_most=%.1f send_ms=%.1f gaps=%u readings=%.0f late=%u saves=%u save_ms=%u free=%u largest=%u lowest=%u ui_stack=%u mix_stack=%u motion_stack=%u\n",
                    game_ ? game_->Paused() ? "pause" : "run" : "-", game_ ? game_->Where() : "", game_ ? game_->Score() : 0, pictures_ / s, step_us_ / 1000.0 / n, step_most_ / 1000.0, draw_us_ / 1000.0 / n, draw_most_ / 1000.0, send_us_ / 1000.0 / n,
                    static_cast<unsigned>(room ? room->gaps.load() : 0), room ? room->readings.exchange(0) / s : 0.0, static_cast<unsigned>(room ? room->late.exchange(0) : 0), static_cast<unsigned>(card.saves), static_cast<unsigned>(card.save_ms),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                    static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)), static_cast<unsigned>(Left(room ? room->mix.load() : nullptr)), static_cast<unsigned>(Left(room ? room->motion.load() : nullptr)));
        Count();
    }
    // How long this processor takes for a million instructions, for a picture of the game, and for sending one. The shortest of three, since the radio and the clock interrupt.
    void Speed() {
        int64_t loop = 1 << 30, add = 1 << 30, paint = 1 << 30, send = 1 << 30; uint32_t cycles = ~0u; volatile float keep = 0;
        for (int k = 0; k < 3; ++k) {
            int64_t t = esp_timer_get_time(); const uint32_t c = esp_cpu_get_cycle_count(); uint32_t n = 500000; asm volatile("1: addi %0, %0, -1\n bnez %0, 1b" : "+r"(n)); cycles = std::min(cycles, esp_cpu_get_cycle_count() - c); loop = std::min(loop, esp_timer_get_time() - t);
            t = esp_timer_get_time(); float f = 0.1f + k; for (int i = 0; i < 10000; ++i) f = f * 0.999f + 0.37f; keep = f; add = std::min(add, esp_timer_get_time() - t);
            if (game_) { game_->Anew(); t = esp_timer_get_time(); const games::Pen& p = game_->Draw(); int64_t u = esp_timer_get_time(); paint = std::min(paint, u - t); Send(p); send = std::min(send, esp_timer_get_time() - u); }
        }
        (void)keep;
        std::printf("HC games speed million_ms=%.2f cycles=%u float_us=%.2f", loop / 1000.0, static_cast<unsigned>(cycles), add / 10000.0);      // float: one multiplication and one addition
        if (game_) std::printf(" page=%s picture_ms=%.1f send_ms=%.1f\n", game_->Where(), paint / 1000.0, send / 1000.0); else std::printf("\n");
        Count();
    }

private:
    static unsigned Left(TaskHandle_t t) { return t ? uxTaskGetStackHighWaterMark(t) : 0; }
    void Count() { since_ = esp_timer_get_time(); pictures_ = 0; step_us_ = draw_us_ = send_us_ = step_most_ = draw_most_ = 0; }
    // A handshake with the network needs the memory the game wants: it is waited for, and no new one begins while the page is open (card.cc).
    bool Try() {
        if (by_ui_ && !asked_) { by_ui_ = false; asked_ = true; return true; }      // first the words, then the work
        const int64_t waited = esp_timer_get_time() - since_open_; if (anode::Busy() && waited < 20000000) { by_ui_ = false; return false; }
        if (!Open()) { Close(); ui::Pop(); ui::Toast(T("Not enough memory now", "现在内存不够"), true); return false; }
        std::printf("HC games open free=%u largest=%u\n", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
        by_ui_ = false; Count(); return false;
    }
    bool Open() {
        const size_t free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        std::printf("HC games before free=%u largest=%u\n", static_cast<unsigned>(free), static_cast<unsigned>(largest)); free_before_ = free;
        if (static_cast<int>(free) < games::Pocket::Need() + static_cast<int>(sizeof(Room) + sizeof(Fingers)) + kTasks + kSpeaker + kSpare || static_cast<int>(largest) < games::Pocket::Largest() + 1024) return false;
        if (!(room = new (std::nothrow) Room) || !(fingers_ = new (std::nothrow) Fingers) || !(game_ = games::Pocket::Open(esp_random(), gfx::Framebuffer()))) return false;
        const uint8_t* sounds = nullptr; uint32_t size = 0; if (game_->Sounds(&sounds, &size)) room->mixer.Open(sounds, size);
        TaskHandle_t t = nullptr;
        if (hw::AudioHold(true) == ESP_OK && xTaskCreate(MixTask, "game_mix", 3072, nullptr, 8, &t) == pdPASS) room->mix.store(t); else return false;
        if (xTaskCreate(MotionTask, "game_motion", 2560, nullptr, 7, &t) == pdPASS) room->motion.store(t);      // without it the keys are left
        return true;
    }
    void Close() {
        if (game_) { game_->Rest(card); }
        if (room) {
            room->end.store(true); room->mixer.Stop(); for (int i = 0; i < 300 && (room->mix.load() || room->motion.load()); ++i) { if (TaskHandle_t t = room->mix.load()) xTaskNotifyGive(t); vTaskDelay(pdMS_TO_TICKS(10)); }
            vTaskDelay(pdMS_TO_TICKS(20));      // the idle task gives their stacks back
            hw::AudioHold(false);
        }
        const bool had = game_; delete game_; game_ = nullptr; delete fingers_; fingers_ = nullptr; if (room && (room->mix.load() || room->motion.load())) ESP_LOGE("games", "a task did not end"); else delete room;      // rather lost than taken from under it
        room = nullptr; store::Release(); hw::LedsOff();
        if (had) std::printf("HC games closed free=%u before=%u\n", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), static_cast<unsigned>(free_before_));
    }
    void Send(const games::Pen& p) {
        if (gfx::Stream([](void* from, int row, int, uint16_t* to) { games::Pocket::Row(*static_cast<const games::Pen*>(from), row / 2, to, true); games::Pocket::Row(*static_cast<const games::Pen*>(from), row / 2 + 1, to + 2 * gfx::kWidth, true); }, const_cast<games::Pen*>(&p), 4) != ESP_OK) sent_at_ = 0;
        ui::PanelTaken();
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
    bool open_ = false, by_ui_ = false, asked_ = false; uint8_t shown_[6] = {}; size_t free_before_ = 0;
    int64_t since_open_ = 0, sent_at_ = 0, lamps_at_ = 0, since_ = 0, step_us_ = 0, draw_us_ = 0, send_us_ = 0, step_most_ = 0, draw_most_ = 0; uint32_t pictures_ = 0;
};
PocketPage page;
}  // namespace

ui::Page* Page() { return &page; }
bool IsArcadePage(const ui::Page* p) { return p == &page; }
bool WantsKeys() { return ui::TopPage() == &page; }
bool WantsWheel() { return false; }
void Turn(int) {}
bool Playing() { return page.Playing(); }
void Show() { if (ui::TopPage() == &page) page.Show(); }

void Command(const char* a) {
    while (*a == ' ') ++a;
    power::Touch();
    if (!std::strncmp(a, "open", 4)) { if (!ui::Contains(&page)) ui::Push(&page); return; }
    if (!std::strncmp(a, "speed", 5)) { page.Speed(); return; }
    if (!std::strncmp(a, "watch", 5)) { page.Watch(); std::printf("HC games watch ok=%d\n", page.Playing()); return; }
    if (!std::strncmp(a, "key ", 4)) {      // key <name> [down|up]
        static constexpr const char* kNames[8] = {"left", "right", "up", "down", "a", "b", "select", "start"}; char name[8] = "", how[6] = ""; std::sscanf(a + 4, "%7s %5s", name, how);
        for (int k = 0; k < 8; ++k) if (!std::strcmp(name, kNames[k]) && WantsKeys()) { if (std::strcmp(how, "up")) page.Press(k, true); if (std::strcmp(how, "down")) page.Press(k, false); }
        return;
    }
    page.Report();
}
}  // namespace arcade_page
#endif
