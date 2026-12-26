#include "arcade_page.h"
#include "blelink.h"

#include "sdkconfig.h"
#if !CONFIG_IDF_TARGET_ESP32C6

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <sys/stat.h>
#include <unistd.h>

#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>
#include <nvs.h>

#include "anode.h"
#include "fx.h"
#include "games/arcade.h"
#include "games/fine.h"
#include "games/keep.h"
#include "games/sound.h"
#include "hw.h"
#include "i18n.h"
#include "power.h"
#include "store.h"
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

// ---- the motion sensor, reading by reading ----
// A swing of the card is over in a tenth of a second: too fast for one reading a picture. A task on the other core reads the sensor two hundred
// times a second while a game asks for it; the interface takes the readings away before each move.
std::atomic<bool> sample{false};
TaskHandle_t motion_task = nullptr;
constexpr uint32_t kRing = 64;
games::Motion ring[kRing];
std::atomic<uint32_t> ring_in{0}, ring_out{0};
void MotionTask(void*) {
    int64_t last = 0;
    TickType_t wake = xTaskGetTickCount();
    while (true) {
        if (!sample.load()) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); last = 0; wake = xTaskGetTickCount(); continue; }
        hw::ImuSample s;
        if (hw::ImuRead(&s) == ESP_OK) {
            const int64_t now = esp_timer_get_time();
            const uint32_t i = ring_in.load(std::memory_order_relaxed);
            if (i - ring_out.load() < kRing) {
                ring[i % kRing] = {s.ax, s.ay, s.az, s.gx, s.gy, s.gz, last ? std::min(0.1f, (now - last) / 1e6f) : 0.005f, (hw::InputKeysDown() & hw::kKeyActA) != 0};
                ring_in.store(i + 1, std::memory_order_release);
                last = now;
            }
        }
        if (xTaskGetTickCount() - wake > pdMS_TO_TICKS(50)) wake = xTaskGetTickCount();      // held up: go on from here
        xTaskDelayUntil(&wake, pdMS_TO_TICKS(5));
    }
}

// ---- what a game keeps ----
// Saved games are files of the card's own storage (/store/g; NVS is too small, and /store/a is emptied when the node is forgotten); pictures go to
// the memory card. A task writes them, since both take tens of milliseconds and more. What waits is replaced by what is newer under the same name.
constexpr char kSaves[] = "/store/g";
struct Blob { char name[16] = ""; uint8_t* data = nullptr; int n = 0; };
Blob waiting[4];
games::Pen* picture = nullptr;
char picture_name[16];
std::atomic<games::Sink::Picture> picture_state{games::Sink::Picture::kNone};
SemaphoreHandle_t desk = nullptr;      // guards the above
TaskHandle_t desk_task = nullptr;
std::atomic<int> to_write{0};

// While a sector of the flash is erased, neither core can run what lies in the flash: a stall of some 50 ms. A record is therefore written over the old one of the same length,
// which leaves the table of the files alone, one sector at a time, with a rest of a few pictures after each. What is torn by a loss of power, the checksum finds (games/keep.h).
constexpr int kSector = 4096;
constexpr TickType_t kRestTicks = pdMS_TO_TICKS(80);
bool WriteBlob(const Blob& b) {
    store::Pin(true);
    bool ok = false;
    if (store::Available()) {
        char path[40];
        std::snprintf(path, sizeof(path), "%s/%s", kSaves, b.name);
        struct stat old;
        FILE* f = !stat(path, &old) && old.st_size == b.n ? std::fopen(path, "r+b") : nullptr;
        if (!f) f = std::fopen(path, "wb");
        if (!f) { mkdir(kSaves, 0775); f = std::fopen(path, "wb"); }
        if (f) {
            std::setvbuf(f, nullptr, _IONBF, 0); ok = true;
            for (int at = 0; at < b.n && ok; at += kSector) { const int n = std::min(kSector, b.n - at); ok = std::fwrite(b.data + at, 1, n, f) == static_cast<size_t>(n); vTaskDelay(kRestTicks); }
            ok = !fsync(fileno(f)) && ok; vTaskDelay(kRestTicks); ok = !std::fclose(f) && ok;
        }
    }
    store::Pin(false);
    return ok;
}
games::Sink::Picture WritePicture(const games::Pen& p) {
    using P = games::Sink::Picture;
    if (hw::StorageMount() != ESP_OK) return P::kNoCard;
    char path[64];
    std::snprintf(path, sizeof(path), "%s/ANETCARD", hw::kStorageRoot);
    mkdir(path, 0775);
    // never over an older one: another card, or a game begun anew, counts from one again
    int number = std::max(1, std::atoi(picture_name + 4));
    struct stat there;
    do std::snprintf(path, sizeof(path), "%s/ANETCARD/%.4s%04d.PNG", hw::kStorageRoot, picture_name, number++ % 10000); while (number < 9999 && !stat(path, &there));
    bool ok = false;
    if (FILE* f = std::fopen(path, "wb")) {
        const int n = games::WritePng(p, [](void* to, const uint8_t* d, int k) { std::fwrite(d, 1, k, static_cast<FILE*>(to)); }, f);
        ok = n > 0 && !std::ferror(f) && !std::fflush(f) && !fsync(fileno(f));
        ok = !std::fclose(f) && ok;
        if (!ok) unlink(path);
    }
    hw::StorageUnmount();
    return ok ? P::kKept : P::kNoCard;
}
void DeskTask(void*) {
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (bool more = true; more;) {
            more = false;
            Blob b;
            xSemaphoreTake(desk, portMAX_DELAY);
            for (Blob& w : waiting) if (w.data) { b = w; w = Blob{}; break; }
            games::Pen* p = b.data ? nullptr : picture;
            xSemaphoreGive(desk);
            if (b.data) {
                if (!WriteBlob(b)) { vTaskDelay(pdMS_TO_TICKS(1500)); if (!WriteBlob(b)) ESP_LOGW("games", "%s was not kept", b.name); }      // the other record of the pair is whole
                heap_caps_free(b.data); to_write.fetch_sub(1); more = true;
            } else if (p) {
                const auto state = WritePicture(*p);
                xSemaphoreTake(desk, portMAX_DELAY); delete picture; picture = nullptr; xSemaphoreGive(desk);
                picture_state.store(state); more = true;
            }
        }
    }
}
bool Desk() {      // made when the first game asks for it
    if (desk_task) return true;
    if (!desk) desk = xSemaphoreCreateMutex();
    return desk && xTaskCreatePinnedToCore(DeskTask, "game_desk", 5120, nullptr, 2, &desk_task, 0) == pdPASS;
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
    void Motions(bool on) override {
        if (on && !motion_task) xTaskCreatePinnedToCore(MotionTask, "game_motion", 3072, nullptr, 7, &motion_task, 0);
        sample.store(on && motion_task);
        if (on && motion_task) xTaskNotifyGive(motion_task);
    }
    // What has been read since the last time.
    int Take(games::Motion* out, int most) {
        const uint32_t in = ring_in.load(std::memory_order_acquire); uint32_t i = ring_out.load(std::memory_order_relaxed); int n = 0;
        for (; i != in && n < most; ++i) out[n++] = ring[i % kRing];
        ring_out.store(i); if (n) last_ = out[n - 1];
        return n;
    }
    int Load(const char* name, void* data, int most) override {
        for (int i = 0; i < 200 && to_write.load(); ++i) vTaskDelay(pdMS_TO_TICKS(10));      // what is still on its way to the memory
        int n = -1;
        store::Pin(true);
        if (store::Available()) {
            char path[40];
            std::snprintf(path, sizeof(path), "%s/%s", kSaves, name);
            if (FILE* f = std::fopen(path, "rb")) { n = static_cast<int>(std::fread(data, 1, most, f)); std::fclose(f); }
            else n = errno == ENOENT || errno == ENOTDIR ? 0 : -1;
        }
        store::Pin(false);
        return n;
    }
    bool Save(const char* name, const void* data, int n) override {
        if (!Desk() || std::strlen(name) >= sizeof(Blob::name)) return false;
        auto* copy = static_cast<uint8_t*>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM));
        if (!copy) return false;
        std::memcpy(copy, data, n);
        xSemaphoreTake(desk, portMAX_DELAY);
        Blob* to = nullptr;
        for (Blob& w : waiting) if (w.data && !std::strcmp(w.name, name)) { to = &w; break; }
        if (to) { heap_caps_free(to->data); to->data = copy; to->n = n; }
        else for (Blob& w : waiting) if (!w.data) { to = &w; std::strcpy(w.name, name); w.data = copy; w.n = n; to_write.fetch_add(1); break; }
        xSemaphoreGive(desk);
        if (!to) { heap_caps_free(copy); return false; }
        xTaskNotifyGive(desk_task);
        return true;
    }
    games::Clock Outside() override {
        if (!hw::TimeValid()) return {};
        const time_t now = time(nullptr);
        tm t{};
        localtime_r(&now, &t);
        // the number of the day where the card is, counted from 1970 (the calendar begins in March, so that the leap day is its last)
        const int y = t.tm_year + 1900 - (t.tm_mon < 2), m = (t.tm_mon + 10) % 12, era = y / 400, yoe = y - era * 400, doy = (153 * m + 2) / 5 + t.tm_mday - 1;
        return {true, era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468, t.tm_hour * 60 + t.tm_min};
    }
    void KeepPicture(const char* name, const games::Pen& p) override {
        if (!Desk() || picture_state.load() == games::Sink::Picture::kBusy) return;
        auto* copy = new games::Pen(p.w, p.h);
        std::memcpy(copy->data, p.data, static_cast<size_t>(p.w) * p.h * 4);
        xSemaphoreTake(desk, portMAX_DELAY);
        delete picture; picture = copy; std::snprintf(picture_name, sizeof(picture_name), "%s", name); picture_state.store(games::Sink::Picture::kBusy);
        xSemaphoreGive(desk);
        xTaskNotifyGive(desk_task);
    }
    games::Sink::Picture PictureState() override { return picture_state.load(); }
    void Wire(bool on) override { if (on) blelink::Start(nullptr); else blelink::Stop(); }
    int WireState() override { return blelink::Connected() ? 2 : blelink::Running() ? 1 : 0; }
    bool WireSend(const uint8_t* frame, int n) override { return blelink::Send(frame, static_cast<size_t>(n)); }
    int WireTake(uint8_t* frame, int most) override { return blelink::Take(frame, static_cast<size_t>(most)); }
    // How the card is held, against how it was held when the game began. A ball on the display would roll that way.
    void Feel() {
        if (!tilt_) return;
        hw::ImuSample s;
        if (sample.load()) { s.ax = last_.ax; s.ay = last_.ay; if (last_.dt <= 0) return; }      // the sensor is being read anyway
        else if (hw::ImuRead(&s) != ESP_OK) return;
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
    games::Motion last_{};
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
    uint32_t IdleTimeoutMs() const override { return !arcade_ || !arcade_->Playing() ? 60000 : arcade_->Endless() ? 300000 : 0; }      // a game without an end must not burn all night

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
        card.Motions(false);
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
        if (sample.load()) { static games::Motion m[48]; if (const int n = card.Take(m, 48)) arcade_->Swing(m, n); }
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
            const uint32_t* s = p.data + y * p.w; uint32_t whole = ~0u;
            auto* d = reinterpret_cast<uint32_t*>(line);
            for (int x = 0; x < p.w; ++x) { const uint32_t v = s[x]; whole &= v; const uint32_t c = (v >> 8 & 0xF800) | (v >> 5 & 0x07E0) | (v >> 3 & 0x001F); d[x] = c | c << 16; }
            if (p.fine && !(whole >> 24 & 1)) {      // something in this row is finer than the picture: both rows one by one
                static DRAM_ATTR uint32_t fine[gfx::kWidth];
                for (int k = 0; k < 2; ++k) { games::DisplayRow(p, y * 2 + k, fine); for (int x = 0; x < gfx::kWidth; ++x) { const uint32_t v = fine[x]; line[k * gfx::kWidth + x] = static_cast<gfx::Color>((v >> 8 & 0xF800) | (v >> 5 & 0x07E0) | (v >> 3 & 0x001F)); } }
                gfx::Blit(0, y * 2, gfx::kWidth, 2, line); continue;
            }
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
    static bool IsExtra(const char* id) { for (const char* k : {"stack", "boat", "lantern", "fish", "lights", "radio", "tidings", "remote"}) if (!std::strcmp(id, k)) return true; return false; }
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
bool Playing() { return false; }      // here the mail may come and go meanwhile
void Show() {}
bool WantsWheel() { return WantsKeys() && page.arcade() && page.arcade()->Running() && (page.arcade()->WantsWheel() || !std::strcmp(page.arcade()->Id(), "radio")); }
void Turn(int notches) { if (page.arcade()) page.arcade()->Turn(notches, Now()); }

void Command(const char* a) {
    while (*a == ' ') ++a;
    power::Touch();
    if (!std::strncmp(a, "open", 4) || (!std::strncmp(a, "watch ", 6) && !WantsKeys())) {
        if (!ui::Contains(&page)) ui::Push(&page, false);
    }
    if (!std::strncmp(a, "watch ", 6)) { std::printf("HC games watch %s ok=%d\n", a + 6, page.arcade() && page.arcade()->Watch(a + 6, Now())); return; }
    if (!std::strncmp(a, "jump ", 5)) {      // in builds with CONFIG_GAMES_JUMP, after "games watch tidings"
        const int64_t t = esp_timer_get_time();
        const bool ok = page.arcade() && page.arcade()->Jump(a + 5);
        std::printf("HC games jump %s ok=%d ms=%.2f\n", a + 5, ok, (esp_timer_get_time() - t) / 1000.0);
        return;
    }
    if (!std::strncmp(a, "key ", 4)) {
        static constexpr struct { const char* name; games::Button b; } kKeys[] = {{"left", games::Button::kLeft}, {"right", games::Button::kRight}, {"up", games::Button::kUp}, {"down", games::Button::kDown}, {"a", games::Button::kA}, {"b", games::Button::kB}, {"start", games::Button::kStart}, {"select", games::Button::kSelect}};
        for (const auto& k : kKeys) if (!std::strcmp(a + 4, k.name) && WantsKeys()) { page.Press(k.b, true); if (WantsKeys()) page.Press(k.b, false); }
        return;
    }
    page.Report();
}

}  // namespace arcade_page

#endif      // the ESP32-C6: pocket_page.cc
