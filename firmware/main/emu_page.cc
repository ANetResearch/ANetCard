#include "emu_page.h"

#include "sdkconfig.h"
#if CONFIG_CARTRIDGES

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/stream_buffer.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>
#include <nvs.h>

#include "anode.h"
#include "cart.h"
#include "fx.h"
#include "hw.h"
#include "i18n.h"
#include "island.h"
#include "look.h"
#include "pager.h"
#include "power.h"
#include "readfont.h"

void ProfStart(int); void ProfShow();
namespace emu_page {
namespace {

using gfx::Color;
using ui::Rect;

constexpr char kDir[] = "/sdcard/ANETCARD/PLAY";      // moments, last pictures and unpacked games; saves lie beside the games
constexpr int kSlots = 3;
#if CONFIG_ANETCARD_BOARD_SZPI
constexpr bool kHasWheel = false;
#else
constexpr bool kHasWheel = true;
#endif

struct Game { char path[232]; uint32_t size; };
enum Kind : uint8_t { kGb, kGbc, kGba, kZip };
Kind KindOf(const char* path) {
    const char* dot = std::strrchr(path, '.');
    if (!dot) return kGb;
    return !strcasecmp(dot, ".gba") ? kGba : !strcasecmp(dot, ".gbc") ? kGbc : !strcasecmp(dot, ".zip") ? kZip : kGb;
}
bool IsGame(const char* name) {
    const char* dot = std::strrchr(name, '.');
    if (!dot || name[0] == '.') return false;
    for (const char* e : {".gba", ".gb", ".gbc", ".zip"}) if (!strcasecmp(dot, e)) return true;
    return false;
}
// "Adventure Island II_ Aliens in Paradise (U) [!].gb" -> "Adventure Island II: Aliens in Paradise"
void TitleOf(const char* path, char* out, size_t room) {
    const char* name = std::strrchr(path, '/');
    name = name ? name + 1 : path;
    const char* end = std::strrchr(name, '.');
    if (!end) end = name + std::strlen(name);
    for (const char* mark : {" (", " ["}) if (const char* p = std::strstr(name, mark)) if (p > name && p < end) end = p;
    size_t n = 0;
    for (const char* p = name; p < end && n + 1 < room; ++p) out[n++] = *p == '_' ? (p[1] == ' ' ? ':' : ' ') : *p;
    out[n] = 0;
}
uint32_t Hash(const char* s) { uint32_t h = 2166136261u; for (; *s; ++s) h = (h ^ static_cast<uint8_t>(*s)) * 16777619u; return h; }
void FileOf(const char* game, const char* ending, char* out, size_t room) { std::snprintf(out, room, "%s/%08lx.%s", kDir, static_cast<unsigned long>(Hash(game)), ending); }

// ---- the picture on the panel ----
// 0: as it is; 1: as large as the height allows; 2: wide
struct View {
    int w = 240, h = 160, x = 40, y = 6, dw = 240, dh = 160;
    bool plain = true;
    uint8_t from[320], weight[320];
    void Set(int width, int height, int mode) {
        w = width; h = height;
        dh = mode ? gfx::kHeight : h;
        dw = mode == 0 ? w : mode == 1 ? (w * gfx::kHeight + h / 2) / h : (w == 240 ? 320 : 240);
        dw &= ~1;
        plain = mode == 0;
        x = (gfx::kWidth - dw) / 2; y = (gfx::kHeight - dh) / 2;
        for (int i = 0; i < dw; ++i) {
            const int at = std::max(0, ((2 * i + 1) * w * 32 / dw - 32) / 2);      // the middle of a pixel, in 1/32
            from[i] = std::min(at >> 5, w - 1); weight[i] = from[i] == w - 1 ? 0 : at & 31;
        }
    }
    static uint32_t Wide(uint32_t c) { return (c | c << 16) & 0x07E0F81F; }
    static uint32_t Mix(uint32_t a, uint32_t b, uint32_t t) { return ((a * (32 - t) + b * t) >> 5) & 0x07E0F81F; }
    void Row(const Color* picture, int row, Color* out) const {
        if (plain) { std::memcpy(out, picture + row * w, w * sizeof(Color)); return; }
        const int at = std::max(0, ((2 * row + 1) * h * 32 / dh - 32) / 2), r = std::min(at >> 5, h - 1), t = r == h - 1 ? 0 : at & 31;
        const Color *a = picture + r * w, *b = t ? a + w : a;
        uint32_t line[241];
        if (t) for (int i = 0; i < w; ++i) line[i] = Mix(Wide(a[i]), Wide(b[i]), t);
        else for (int i = 0; i < w; ++i) line[i] = Wide(a[i]);
        line[w] = line[w - 1];
        for (int i = 0; i < dw; ++i) {
            const uint32_t* p = line + from[i];
            const uint32_t c = weight[i] ? Mix(p[0], p[1], weight[i]) : p[0];
            out[i] = static_cast<Color>(c | c >> 16);
        }
    }
};
View view;

// ---- what the tasks share ----
enum class State : uint8_t { kOff, kOpening, kPlaying, kFailed };
std::atomic<State> state{State::kOff};
std::atomic<uint32_t> keys{0}, taps{0};      // of the game; a tap is held for some pictures
std::atomic<int> tap_left{0};
std::atomic<bool> speaking{false}, paused{false}, resting{true}, above{false}, fresh{false};
enum class Wish : uint8_t { kNone, kKeep, kBack, kReset, kQuit };
std::atomic<Wish> wish{Wish::kNone};
std::atomic<int> done{0};                    // of the wish: 1 good, -1 not
std::atomic<int> progress{0};                // of unpacking, per cent
std::atomic<int> slot{0};
std::atomic<const Color*> shown{nullptr};
Cart* cart = nullptr;                        // belongs to the engine; the page looks at it only while it rests
CartResult result = kCartOk;
Game game;
char remote[160];                            // developer: an address instead of a file
bool resumed = false;

TaskHandle_t engine = nullptr, show = nullptr, speaker = nullptr;
SemaphoreHandle_t show_idle = nullptr;
StreamBufferHandle_t sound = nullptr;
struct { std::atomic<uint32_t> frames, drawn, sent, late, emu_us, wait_us, send_us, worst_us, gaps; } count;
std::atomic<uint32_t> laps[6];      // prof: start, network, frame, show, sound, save and sleep
struct { std::atomic<uint32_t> made, played, lost, low{~0u}, high; std::atomic<float> stretch; } heard;      // of the sound: samples, the least and the most that waited
int64_t count_at = 0;

// The panel is served beside the game, in strips: one task (core 0) scales a strip into the memory it is sent from, the other one starts the
// transfer, on the core of the interface (see gfx.cc). While a strip is on its way, the next one is computed.
struct Strip { Color* to; int y, rows; };
QueueHandle_t strips = nullptr;
SemaphoreHandle_t strip_done = nullptr;
void ScaleTask(void*) {
    Strip s;
    while (true) {
        xQueueReceive(strips, &s, portMAX_DELAY);
        const Color* p = shown.load();
        for (int i = 0; i < s.rows; ++i) view.Row(p, s.y + i, s.to + i * view.dw);
        auto* d = reinterpret_cast<uint32_t*>(s.to);
        for (int i = s.rows * view.dw / 2; i > 0; --i, ++d) { const uint32_t v = *d; *d = (v >> 8 & 0x00FF00FF) | (v << 8 & 0xFF00FF00); }
        xSemaphoreGive(strip_done);
    }
}
void ShowTask(void*) {
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const int64_t t0 = esp_timer_get_time();
        if (shown.load() && hw::DisplayBegin(view.x, view.y, view.dw, view.dh) == ESP_OK) {
            const int most = hw::kDisplayRoom / 2 / view.dw;
            for (int y = 0; y < view.dh; y += most) {
                const Strip s{static_cast<Color*>(hw::DisplayRoom()), y, std::min(most, view.dh - y)};
                if (!s.to) break;
                xQueueSend(strips, &s, portMAX_DELAY);
                xSemaphoreTake(strip_done, portMAX_DELAY);
                if (hw::DisplayRoomSend(s.rows * view.dw * 2) != ESP_OK) break;
            }
            hw::DisplayEnd();
            count.sent.fetch_add(1);
        }
        count.send_us.fetch_add(esp_timer_get_time() - t0);
        xSemaphoreGive(show_idle);
    }
}

void SpeakerTask(void*) {
    static int16_t block[240];
    bool on = false;
    size_t have = 0;
    uint32_t missed = 0;
    while (true) {
        have += xStreamBufferReceive(sound, reinterpret_cast<uint8_t*>(block) + have, sizeof(block) - have, on ? pdMS_TO_TICKS(150) : portMAX_DELAY);
        if (have < sizeof(block)) {
            if (!on || xStreamBufferBytesAvailable(sound)) continue;
            if (state.load() == State::kPlaying && !paused.load()) count.gaps.fetch_add(1);      // the game was too slow: this is heard
            // Nothing comes any more (a pause, the end): what is left sounds, then the amplifier rests. Without a stop the last piece repeats for ever.
            std::memset(reinterpret_cast<uint8_t*>(block) + have, 0, sizeof(block) - have);
            if (have) hw::AudioPlayStream(block, 240);
            hw::AudioPlayStop();
            on = false;
            speaking.store(false);
            have = 0;
            continue;
        }
        have = 0;
        if (on) count.gaps.fetch_add(hw::AudioUnderruns() - missed);
        on = true;
        speaking.store(true);
        if (hw::AudioPlayStream(block, 240) != ESP_OK) vTaskDelay(pdMS_TO_TICKS(15)); else heard.played.fetch_add(240);
        missed = hw::AudioUnderruns();
    }
}

void Rumble(void*, bool on) { if (on && fx::Haptics()) hw::MotorPulse(90); }
void Tilt(void*, float* x, float* y, float* turn) {
    static int64_t at = 0;
    static float v[3];
    const int64_t now = esp_timer_get_time();
    hw::ImuSample s;
    if (now - at > 8000 && hw::ImuRead(&s) == ESP_OK) { at = now; v[0] = std::clamp(s.ax, -1.0f, 1.0f); v[1] = std::clamp(-s.ay, -1.0f, 1.0f); v[2] = std::clamp(s.gz / 500.0f, -1.0f, 1.0f); }
    *x = v[0]; *y = v[1]; *turn = v[2];
}

#if CONFIG_ANETCARD_BOARD_SZPI
esp_http_client_handle_t client = nullptr;
bool Fetch(void*, uint32_t at, void* to, size_t n) {
    for (int attempt = 0; attempt < 4; ++attempt) {
        char range[48];
        std::snprintf(range, sizeof(range), "bytes=%lu-%lu", static_cast<unsigned long>(at), static_cast<unsigned long>(at + n - 1));
        esp_http_client_set_header(client, "Range", range);
        size_t got = 0;
        if (esp_http_client_open(client, 0) == ESP_OK && esp_http_client_fetch_headers(client) >= 0 && esp_http_client_get_status_code(client) == 206) {
            for (int k; got < n && (k = esp_http_client_read(client, static_cast<char*>(to) + got, n - got)) > 0;) got += k;
        }
        if (got == n) return true;
        esp_http_client_close(client);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    std::printf("HC emu http failed at=%lu\n", static_cast<unsigned long>(at));
    return false;
}
uint32_t remote_size = 0;
uint32_t RemoteSize() {
    esp_http_client_config_t c{};
    c.url = remote; c.timeout_ms = 5000; c.keep_alive_enable = true; c.buffer_size = 4096;
    c.event_handler = [](esp_http_client_event_t* e) {
        if (e->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key, "X-Size")) remote_size = std::strtoul(e->header_value, nullptr, 10);
        return ESP_OK;
    };
    remote_size = 0;
    client = esp_http_client_init(&c);
    esp_wifi_set_ps(WIFI_PS_NONE);
    char b;
    return Fetch(nullptr, 0, &b, 1) ? remote_size : 0;
}
// A moment beside the game (ruby.gba.sta), so that every measurement begins at the same place
void RemoteMoment() {
    char at[168];
    char b;
    std::snprintf(at, sizeof(at), "%s.sta", remote);
    esp_http_client_set_url(client, at);
    remote_size = 0;
    if (Fetch(nullptr, 0, &b, 1) && remote_size > 1000) {
        const uint32_t n = remote_size;
        if (void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM)) {
            resumed = Fetch(nullptr, 0, p, n) && CartGoBackTo(cart, p, n);
            heap_caps_free(p);
        }
    }
    esp_http_client_close(client);
    esp_http_client_set_url(client, remote);
}
#endif

// ---- the engine: opens, plays and closes ----
bool WriteWhole(const char* path, const void* data, size_t n) {      // the old file stays until the new one is complete
    char part[260];
    std::snprintf(part, sizeof(part), "%s~", path);
    FILE* f = std::fopen(part, "wb");
    if (!f) return false;
    bool ok = std::fwrite(data, 1, n, f) == n;
    ok = !std::fclose(f) && ok;
    if (!ok) { unlink(part); return false; }
    unlink(path);
    return !std::rename(part, path);
}
void SavePath(char* out, size_t room) {
    const char* dot = std::strrchr(game.path, '.');
    std::snprintf(out, room, "%.*s.sav", static_cast<int>(dot ? dot - game.path : std::strlen(game.path)), game.path);
}
int64_t save_since = 0;      // a game writes its save in many steps: it goes to the card half a second after the last
// The write happens beside the game: on the other core, with a copy.
struct Job { void* data; size_t size; };
std::atomic<bool> writing{false}, write_failed{false};
void WriteTask(void* p) {
    auto* job = static_cast<Job*>(p);
    char path[260];
    SavePath(path, sizeof(path));
    if (!WriteWhole(path, job->data, job->size)) write_failed.store(true);
    std::printf("HC emu saved bytes=%u ok=%d\n", static_cast<unsigned>(job->size), !write_failed.load());
    std::free(job->data);
    delete job;
    writing.store(false);
    vTaskDeleteWithCaps(nullptr);
}
void Save(bool now) {
    if (CartSaveDue(cart)) save_since = esp_timer_get_time();
    if (!save_since || remote[0] || (!now && esp_timer_get_time() - save_since < 500000) || writing.load()) {
        if (!now || !save_since || remote[0]) return;
        while (writing.load()) vTaskDelay(pdMS_TO_TICKS(5));
    }
    save_since = 0;
    auto* job = new (std::nothrow) Job{};
    if (!job) return;
    job->size = CartSaveCopy(cart, &job->data);
    if (!job->data || !job->size) { std::free(job->data); delete job; return; }
    writing.store(true);
    if (xTaskCreatePinnedToCoreWithCaps(WriteTask, "emu_save", 6144, job, 3, nullptr, 0, MALLOC_CAP_SPIRAM) != pdPASS) { std::free(job->data); delete job; writing.store(false); write_failed.store(true); }
    if (now) while (writing.load()) vTaskDelay(pdMS_TO_TICKS(5));
}
void SlotPath(int i, char* out, size_t room) { char e[8]; std::snprintf(e, sizeof(e), i < 0 ? "sta" : "st%d", i + 1); FileOf(game.path, e, out, room); }
void Leave() {      // everything that is to be found again next time
    Save(true);
    if (remote[0]) return;
    char path[64];
    mkdir("/sdcard/ANETCARD", 0775); mkdir(kDir, 0775);
    SlotPath(-1, path, sizeof(path));
    CartKeep(cart, path);
    if (const Color* p = shown.load()) {      // the last picture at half its size, for the list
        const int w = view.w / 2, h = view.h / 2;
        if (auto* small = static_cast<Color*>(heap_caps_malloc(w * h * 2 + 4, MALLOC_CAP_SPIRAM))) {
            small[0] = w; small[1] = h;
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
                const Color* q = p + 2 * y * view.w + 2 * x;
                const uint32_t c = ((View::Wide(q[0]) + View::Wide(q[1]) + View::Wide(q[view.w]) + View::Wide(q[view.w + 1])) >> 2) & 0x07E0F81F;
                small[2 + y * w + x] = static_cast<Color>(c | c >> 16);
            }
            FileOf(game.path, "pic", path, sizeof(path));
            WriteWhole(path, small, w * h * 2 + 4);
            heap_caps_free(small);
        }
    }
}
void Unpacked(void*, size_t at, size_t all) { progress.store(static_cast<int>(at * 100ull / all)); }

void Open() {
    CartOptions o{};
    if (hw::AudioHold(true) != ESP_OK) std::printf("HC emu no sound\n");      // before the game takes the memory
    const size_t free_now = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    o.pages = std::clamp(static_cast<int>((free_now > 1200 * 1024 ? free_now - 1200 * 1024 : 0) / 32800), 8, 96);
    o.sound_rate = hw::kAudioSampleRate;
    o.painter_core = 0; o.painter_priority = 5;
    o.rumble = Rumble;
    o.tilt = Tilt;
    const char* path = game.path;
    char save[260], loose[64];
#if CONFIG_ANETCARD_BOARD_SZPI
    if (remote[0]) {
        o.size = RemoteSize();
        o.read = Fetch;
        path = remote;
        if (!o.size) { result = kCartNoFile; return; }
    }
#endif
    if (!remote[0] && KindOf(path) == kZip) { FileOf(path, "gba", loose, sizeof(loose)); SavePath(save, sizeof(save)); o.save = save; }
    result = CartOpen(path, &o, &cart);
    if (result == kCartUnpack) {      // once; the next time the unpacked file is there
        mkdir("/sdcard/ANETCARD", 0775); mkdir(kDir, 0775);
        struct stat st{};
        if (stat(loose, &st) != 0 && !CartUnpack(path, loose, Unpacked, nullptr)) { result = kCartNoFile; return; }
        result = CartOpen(loose, &o, &cart);
    }
    if (result != kCartOk) return;
    resumed = false;
    if (!remote[0]) {
        char at[64];
        SlotPath(-1, at, sizeof(at));
        struct stat st{};
        if (stat(at, &st) == 0) {
            resumed = CartGoBack(cart, at);
            if (!resumed) CartReset(cart);
        }
    }
#if CONFIG_ANETCARD_BOARD_SZPI
    else RemoteMoment();
#endif
}

void Show(bool wait) {
    const uint16_t* p = CartPicture(cart, wait);
    if (!p) return;
    if (above.load()) { shown.store(p); fresh.store(true); return; }
    if (xSemaphoreTake(show_idle, wait ? pdMS_TO_TICKS(60) : 0) != pdTRUE) return;
    shown.store(p);
    xTaskNotifyGive(show);
}

void EngineTask(void*) {
    int16_t* pcm = static_cast<int16_t*>(heap_caps_malloc(1200 * sizeof(int16_t), MALLOC_CAP_SPIRAM));
    while (true) {
        if (state.load() == State::kOff || state.load() == State::kFailed) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); if (state.load() != State::kOpening) continue; }
        Open();
        std::printf("HC emu open result=%d title=%s advance=%d resumed=%d psram=%u internal=%u\n", result, cart ? CartTitle(cart) : "", cart && CartAdvance(cart), resumed,
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
        if (result != kCartOk) { hw::AudioHold(false); cart = nullptr; state.store(State::kFailed); continue; }
        int w, h;
        CartSize(cart, &w, &h);
        nvs_handle_t n;
        uint8_t mode = 0;
        if (nvs_open("emu", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, CartAdvance(cart) ? "view_gba" : "view_gb", &mode); nvs_close(n); }
        view.Set(w, h, mode % 3);
        const double period = CartPeriodUs(cart);
        double next = esp_timer_get_time();
        float lean = 1;
        int skipped = 0, busy = 0;
        count_at = esp_timer_get_time();
        resting.store(false);
        state.store(State::kPlaying);
        bool open = true;
        int64_t mark = esp_timer_get_time();
        const auto lap = [&](int k) { const int64_t t = esp_timer_get_time(); const uint32_t d = t - mark; mark = t; if (d > laps[k].load()) laps[k].store(d); };
        while (open) {
            lap(5);
            const Wish w = wish.exchange(Wish::kNone);
            if (w != Wish::kNone) {
                char at[64];
                SlotPath(slot.load(), at, sizeof(at));
                bool ok = true;
                switch (w) {
                    case Wish::kKeep: mkdir("/sdcard/ANETCARD", 0775); mkdir(kDir, 0775); ok = !remote[0] && CartKeep(cart, at); break;
                    case Wish::kBack: ok = !remote[0] && CartGoBack(cart, at); break;
                    case Wish::kReset: CartReset(cart); break;
                    default: open = false; break;
                }
                done.store(ok ? 1 : -1);
                if (!open) break;
                next = esp_timer_get_time();
            }
            if (paused.load()) {
                if (!resting.exchange(true)) { Save(true); if (!power::ScreenOn()) Leave(); }
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
                next = esp_timer_get_time();
                continue;
            }
            resting.store(false);
            // The network works below the display on this core: see arcade_page.cc
            // It gets its time while there is sound in store, never at the cost of the sound.
            lap(0);
            const size_t stored = xStreamBufferBytesAvailable(sound) / 2;
            if (anode::Busy() && stored > 700) vTaskDelay(pdMS_TO_TICKS(2));
            lap(1);
            int64_t now = esp_timer_get_time();
            const double behind = (now - next) / period;
            // The sound comes before the picture: with less than 20 ms of it left, nothing is drawn and nothing waited for.
            const bool hungry = speaking.load() && stored < 320;
            bool draw = (behind < 0.6 && !hungry) || skipped >= (hungry ? 5 : 3);
            skipped = draw ? 0 : skipped + 1;
            if (behind > 5) { next = now; count.late.fetch_add(1); }
            if (draw && CartNext(cart) == shown.load()) {      // still on its way to the panel
                if (xSemaphoreTake(show_idle, pdMS_TO_TICKS(8)) == pdTRUE) xSemaphoreGive(show_idle); else draw = false;      // the next one, then
                count.wait_us.fetch_add(esp_timer_get_time() - now);
                now = esp_timer_get_time();
            }
            uint32_t k = keys.load();
            if (tap_left.load() > 0) { k |= taps.load(); if (tap_left.fetch_sub(1) == 1) taps.store(0); }
            CartFrame(cart, k, draw);
            const int64_t took = esp_timer_get_time() - now;
            count.frames.fetch_add(1); count.emu_us.fetch_add(took);
            if (took > count.worst_us.load()) count.worst_us.store(took);
            if (draw) count.drawn.fetch_add(1);
            lap(2);
            Show(false);
            lap(3);
            // A little more or less sound than time has passed keeps the store at 60 ms; a game that runs slowly stretches it.
            const float fill = xStreamBufferBytesAvailable(sound) / 2 / 900.0f;
            lean = std::clamp(lean + (1 - fill) * 0.012f, 0.97f, 1.6f);
            const float stretch = std::clamp(lean + (1 - fill) * 0.02f, 0.95f, 1.65f);
            heard.stretch.store(stretch);
            CartSoundRate(cart, static_cast<int>(hw::kAudioSampleRate * stretch));
            const int made = CartSound(cart, pcm, 1200);
            if (made > 0) {
                const uint32_t waits = xStreamBufferBytesAvailable(sound) / 2, went = xStreamBufferSend(sound, pcm, made * 2, 0) / 2;
                heard.made.fetch_add(made); heard.lost.fetch_add(made - went);
                if (waits < heard.low.load()) heard.low.store(waits);
                if (waits + went > heard.high.load()) heard.high.store(waits + went);
            }
            lap(4);
            Save(false);
            next += period;
            now = esp_timer_get_time();
            // What lies below the game on this core (console, network, the idle task) must not starve when it is never early.
            if (next > now + 1000) { vTaskDelay(pdMS_TO_TICKS(static_cast<uint32_t>((next - now) / 1000))); busy = 0; }
            else if (++busy >= 6) { vTaskDelay(1); busy = 0; }
        }
        xSemaphoreTake(show_idle, portMAX_DELAY);      // nobody reads the picture any more
        Leave();
        shown.store(nullptr);
        xSemaphoreGive(show_idle);
        CartClose(cart);
        cart = nullptr;
        hw::AudioHold(false);
#if CONFIG_ANETCARD_BOARD_SZPI
        if (client) { esp_http_client_cleanup(client); client = nullptr; }
#endif
        resting.store(true);
        state.store(State::kOff);
        std::printf("HC emu closed psram=%u internal=%u\n", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    }
}
bool Begin() {
    if (engine) return true;
    show_idle = xSemaphoreCreateBinary();
    sound = xStreamBufferCreateWithCaps(6000, 480, MALLOC_CAP_SPIRAM);
    strips = xQueueCreate(2, sizeof(Strip));
    strip_done = xSemaphoreCreateBinary();
    if (!show_idle || !sound || !strips || !strip_done) return false;
    xSemaphoreGive(show_idle);
    xTaskCreatePinnedToCore(ShowTask, "emu_show", 3072, nullptr, 6, &show, 1);
    xTaskCreatePinnedToCore(ScaleTask, "emu_scale", 3072, nullptr, 6, nullptr, 0);
    xTaskCreatePinnedToCoreWithCaps(SpeakerTask, "emu_sound", 6144, nullptr, 9, &speaker, 0, MALLOC_CAP_SPIRAM);
    xTaskCreatePinnedToCore(EngineTask, "emu", 8192, nullptr, 4, &engine, 1);
    return show && speaker && engine;
}

// ---- the page a game is played on ----
class PlayPage final : public ui::Page {
public:
    const char* Name() const override { return "cartridge"; }
    Color Background() const override { return gfx::kBlack; }
    bool CursorVisible() const override { return false; }
    bool FadeTransition() const override { return true; }
    bool CanGoBack() const override { return false; }
    // Someone who watches a story for five minutes presses no key.
    uint32_t IdleTimeoutMs() const override { return state.load() == State::kPlaying && !menu_ ? 300000 : 60000; }

    void Enter() override {
        if (state.load() != State::kOff) return;      // back from a page above
        menu_ = false; closing_ = false; was_over_ = true; clean_ = 0; held_ = 0; chord_ = false; focus_ = 0; note_[0] = 0; clock_ = lit_ = 0;
        keys.store(0); taps.store(0); tap_left.store(0); paused.store(false); wish.store(Wish::kNone); progress.store(0); write_failed.store(false);
       
        above.store(true);
        nvs_handle_t n;
        uint8_t v = 0;
        if (nvs_open("emu", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "wheel", &v); nvs_close(n); }
        wheel_ = v;
        mounted_ = hw::StorageMount() == ESP_OK;
        if (!Begin()) { result = kCartNoMemory; state.store(State::kFailed); return; }
        state.store(State::kOpening);
        xTaskNotifyGive(engine);
    }
    void Leave() override { if (state.load() == State::kPlaying) OpenMenu(); }
    void Removed() override {
        if (mounted_) hw::StorageUnmount();
        mounted_ = false;
        remote[0] = 0;
        if (state.load() == State::kFailed) state.store(State::kOff);
       
    }

    bool HandleKey(const hw::KeyEvent& e) override {
        const State s = state.load();
        if (s == State::kFailed) { if (e.pressed) ui::Pop(); return true; }
        if (s != State::kPlaying || closing_) return true;
        if (menu_) { if (e.pressed) MenuKey(e.key); return true; }
        static constexpr struct { uint32_t key, bit; } kMap[] = {{hw::kKeyLeft, kCartLeft}, {hw::kKeyRight, kCartRight}, {hw::kKeyUp, kCartUp}, {hw::kKeyDown, kCartDown},
                                                                 {hw::kKeyActA, kCartA}, {hw::kKeyActB, kCartB}, {hw::kKeyPwrA, kCartStart}, {hw::kKeyPwrB, kCartSelect}};
        uint32_t bit = 0;
        for (const auto& m : kMap) if (m.key == e.key) bit = m.bit;
        held_ = e.pressed ? held_ | bit : held_ & ~bit;
        if ((held_ & (kCartStart | kCartSelect)) == (kCartStart | kCartSelect)) { OpenMenu(); return true; }
        // SELECT with left or right is L or R; SELECT alone counts when it is let go, if nothing was pressed with it.
        if (bit == kCartSelect) {
            if (e.pressed) chord_ = false; else if (!chord_) Tap(kCartSelect);
        } else if (e.pressed && (held_ & kCartSelect)) chord_ = true;
        uint32_t k = held_ & ~kCartSelect;
        if (held_ & kCartSelect) {
            if (k & kCartLeft) k = (k & ~kCartLeft) | kCartL;
            if (k & kCartRight) k = (k & ~kCartRight) | kCartR;
            if (k & (kCartA | kCartB | kCartUp | kCartDown)) k |= kCartSelect;
        }
        keys.store(k);
        return true;
    }
    static void Tap(uint32_t bit) { taps.fetch_or(bit); tap_left.store(5); }
    void Wheel(int notches) { Tap(notches < 0 ? kCartL : kCartR); }
    bool wheel() const { return wheel_ && !menu_; }

    bool Update(float dt) override {
        clock_ += dt;
        const State s = state.load();
        if (closing_) {
            if (s == State::kOff) { closing_ = false; ui::Pop(); return true; }
            if (clock_ - lit_ < 0.04f) return false;
            lit_ = clock_;
            return true;
        }
        if (s == State::kOpening) { if (clock_ - lit_ < 0.04f) return false; lit_ = clock_; return true; }      // the engine works below the interface
        if (s != State::kPlaying) { const bool first = s != last_; last_ = s; return first; }
        if (last_ != s) { last_ = s; if (resumed) ui::Toast(T("Continued", "接着上次")); }
        const bool pressed = hw::WheelPressed();
        if (pressed && !pushed_) { if (menu_) CloseMenu(); else OpenMenu(); }
        pushed_ = pressed;
        if (!power::ScreenOn() && !menu_) OpenMenu();
        if (const int d = done.exchange(0)) {
            if (d > 0 && asked_ != Wish::kKeep) { CloseMenu(); return true; }
            if (d > 0) filled_[slot.load()] = true;
            std::snprintf(note_, sizeof(note_), "%s", d > 0 ? T("Saved", "已保存") : asked_ == Wish::kKeep ? T("Not saved", "保存未成功") : T("No state here", "此处无进度"));
            note_until_ = clock_ + 1.6f;
            return true;
        }
        if (note_[0] && clock_ > note_until_) { note_[0] = 0; return true; }
        if (write_failed.exchange(false)) ui::Toast(T("Save not written", "存档写入失败"), true);
        // The game sends its pictures to the panel by itself, except while something else lies over them.
        const bool over = menu_ || ui::Above() || island::Expanded();
        if (!over && was_over_) { was_over_ = false; clean_ = 2; return true; }      // once more everything, without what lay there
        if (clean_ && !over) { if (--clean_ == 0) above.store(false); return true; }
        was_over_ |= over;
        if (over) { above.store(true); return menu_ ? moving_ > clock_ : fresh.exchange(false); }
        return false;
    }

    void Draw() override {
        const State s = state.load();
        if (s == State::kFailed) { Failed(); return; }
        const Color* p = shown.load();
        if (s != State::kPlaying || !p) { Opening(); return; }
        Color line[gfx::kWidth];
        for (int y = 0; y < view.dh; ++y) { view.Row(p, y, line); gfx::Blit(view.x, view.y + y, view.dw, 1, line); }
        if (menu_) Menu();
    }

    void OpenMenu() {
        if (menu_) return;
        menu_ = true; focus_ = 0; held_ = 0; note_[0] = 0; keys.store(0); paused.store(true); above.store(true); was_over_ = true;
        moving_ = clock_ + 0.4f;
       
        LookAtSlots();
    }
    void CloseMenu() {
        if (!menu_) return;
        menu_ = false; paused.store(false);
        if (engine) xTaskNotifyGive(engine);
    }
    void Quit() {
        if (state.load() != State::kPlaying || closing_) return;
        closing_ = true; menu_ = false;
        Ask(Wish::kQuit);
    }
    void Ask(Wish w) { asked_ = w; done.store(0); wish.store(w); if (engine) xTaskNotifyGive(engine); }

private:
    enum Item { kGoOn, kKeepIt, kFetch, kSize, kWheelIs, kAgain, kExit, kItems };
    static constexpr int kRows = kHasWheel ? kItems : kItems - 1;
    static int ItemOf(int row) { return !kHasWheel && row >= kWheelIs ? row + 1 : row; }
    void MenuKey(uint32_t key) {
        moving_ = clock_ + 0.4f;
        const int step = key == hw::kKeyLeft ? -1 : key == hw::kKeyRight ? 1 : 0;
        switch (key) {
            case hw::kKeyUp: focus_ = (focus_ + kRows - 1) % kRows; return;
            case hw::kKeyDown: focus_ = (focus_ + 1) % kRows; return;
            case hw::kKeyActB: case hw::kKeyPwrB: CloseMenu(); return;
            case hw::kKeyActA: case hw::kKeyPwrA: break;
            default: if (!step) return;
        }
        const int item = ItemOf(focus_);
        switch (item) {
            case kGoOn: if (!step) CloseMenu(); break;
            case kKeepIt: case kFetch:
                if (step) slot.store((slot.load() + kSlots + step) % kSlots);
                else { Ask(item == kKeepIt ? Wish::kKeep : Wish::kBack); }
                break;
            case kSize: {
                mode_ = (mode_ + 3 + (step ? step : 1)) % 3;
                view.Set(view.w, view.h, mode_);
                Remember(view.w == 240 ? "view_gba" : "view_gb", mode_);
                break;
            }
            case kWheelIs: wheel_ = !wheel_; Remember("wheel", wheel_); break;
            case kAgain: if (!step) Ask(Wish::kReset); break;
            case kExit: if (!step) Quit(); break;
            default: break;
        }
    }
    static void Remember(const char* key, uint8_t v) { nvs_handle_t n; if (nvs_open("emu", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, key, v); nvs_commit(n); nvs_close(n); } }
    void LookAtSlots() {
        mode_ = view.plain ? 0 : view.dw == (view.w == 240 ? 320 : 240) ? 2 : 1;
        for (int i = 0; i < kSlots; ++i) { char at[64]; struct stat st{}; SlotPath(i, at, sizeof(at)); filled_[i] = mounted_ && stat(at, &st) == 0; }
    }
    void Menu() {
        gfx::Dim(150);
        constexpr int kX = 74, kW = 172, kRow = 21, kY = (gfx::kHeight - kRow * kRows - 2) / 2;
        gfx::RoundFill(kX, kY, kW, kRow * kRows + 2, 8, gfx::kGray950);
        gfx::RoundOutline(kX, kY, kW, kRow * kRows + 2, 8, look::kBorder);
        const char* const names[kItems] = {T("Continue", "继续"), T("Save state", "保存进度"), T("Load state", "读取进度"), T("Picture", "画面"), T("Wheel", "滚轮"), T("Start over", "重新开始"), T("Quit", "退出")};
        static const char* const sizes_zh[] = {"原始", "放大", "铺满"};
        static const char* const sizes_en[] = {"Original", "Large", "Wide"};
        for (int row = 0; row < kRows; ++row) {
            const int i = ItemOf(row), y = kY + 1 + row * kRow;
            const bool on = row == focus_;
            if (on) gfx::RoundFill(kX + 3, y + 1, kW - 6, kRow - 2, 5, look::kFg);
            char value[32] = "";
            if (i == kSize) std::snprintf(value, sizeof(value), "%s", T(sizes_en[mode_], sizes_zh[mode_]));
            if (i == kWheelIs) std::snprintf(value, sizeof(value), "%s", wheel_ ? "L / R" : T("Volume", "音量"));
            gfx::Text(kFontUi, kX + 12, y + 2, names[i], on ? gfx::kBlack : look::kFg);
            if (i == kKeepIt || i == kFetch) {
                const Color c = on ? gfx::kBlack : look::kMuted;
                for (int k = 0; k < kSlots; ++k) {      // three places: a ring is free, a disc is taken, the chosen one is underlined
                    const int cx = kX + kW - 14 - (kSlots - 1 - k) * 14, cy = y + kRow / 2 - 1;
                    if (filled_[k]) gfx::Disc(cx, cy, 3, c); else gfx::Ring(cx, cy, 3, c);
                    if (k == slot.load()) gfx::Fill(cx - 4, cy + 6, 9, 2, on ? gfx::kRed500 : c);
                }
            } else if (value[0]) gfx::TextRight(kFontUi, kX + kW - 12, y + 2, value, on ? gfx::kBlack : look::kMuted);
        }
        if (note_[0]) {
            const int w = gfx::TextWidth(kFontUi, note_) + 24;
            gfx::RoundFill(160 - w / 2, 140, w, 24, 8, look::kFg);
            gfx::TextCentered(kFontUi, 160, 143, note_, gfx::kBlack);
        }
    }
    void Opening() {
        char title[96];
        TitleOf(remote[0] ? remote : game.path, title, sizeof(title));
        gfx::TextCentered(kFontUi, 160, 66, closing_ ? T("Saving", "正在保存") : title, look::kFg);
        const int p = progress.load();
        gfx::Fill(100, 100, 120, 2, gfx::kGray800);
        if (p > 0 && p < 100) {
            gfx::Fill(100, 100, 120 * p / 100, 2, look::kFg);
            gfx::TextCentered(kFontSmall, 160, 110, T("Unpacking, only the first time", "首次运行，正在解压"), look::kMuted);
        } else {      // a light that goes back and forth
            const float k = 0.5f - 0.5f * std::cos(clock_ * 3.4f);
            gfx::Fill(100 + static_cast<int>(k * 90), 100, 30, 2, look::kFg);
        }
    }
    void Failed() {
        const char* what = result == kCartNoFile ? T("The game cannot be read", "无法读取该游戏") : result == kCartNoMemory ? T("Not enough memory", "内存不足") : T("Not a game this card knows", "无法识别该文件");
        gfx::TextCentered(kFontUi, 160, 66, what, look::kFg);
        gfx::TextCentered(kFontSmall, 160, 94, T("Any key goes back", "按任意键返回"), look::kMuted);
    }

    bool menu_ = false, closing_ = false, mounted_ = false, wheel_ = false, pushed_ = false, chord_ = false, was_over_ = false, filled_[kSlots] = {};
    int focus_ = 0, mode_ = 0, clean_ = 0;
    uint32_t held_ = 0;
    float clock_ = 0, note_until_ = 0, moving_ = 0, lit_ = 0;
    char note_[40] = "";
    Wish asked_ = Wish::kNone;
    State last_ = State::kOff;
};
PlayPage play;

void Start(const Game& g) {
    if (ui::Contains(&play) || state.load() != State::kOff) return;
    game = g;
    remote[0] = 0;
    nvs_handle_t n;
    if (nvs_open("emu", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u32(n, "last", Hash(g.path)); nvs_commit(n); nvs_close(n); }
    ui::Push(&play);
}

// ---- the list ----
class ListPage final : public ui::Page {
public:
    const char* Name() const override { return "cartridges"; }
    Color Background() const override { return gfx::kBlack; }
    void Enter() override { Load(); }
    void Removed() override {
        heap_caps_free(games_); games_ = nullptr;
        heap_caps_free(picture_); picture_ = nullptr;
        count_ = 0; pictured_ = -1;
    }
    bool Update(float dt) override {
        clock_ += dt;
        bool changed = false;
        if (focus < first_) first_ = focus;
        if (focus >= first_ + kVisible) first_ = focus - kVisible + 1;
        first_ = std::clamp(first_, 0, std::max(0, count_ - kVisible));
        if (first_ != drawn_) { drawn_ = first_; changed = true; }
        if (focus != wanted_) { wanted_ = focus; still_ = 0; } else still_ += dt;
        if (pictured_ != focus && still_ > 0.12f) { Picture(); changed = true; }      // not while someone runs through the list
        return changed;
    }
    void Draw() override {
        char meta[24];
        std::snprintf(meta, sizeof(meta), T("%d games", "%d 个游戏"), count_);
        pager::DrawHeader(T("Cartridges", "卡带"), tf_ ? meta : T("No TF card", "未检测到 TF 卡"), tf_ ? pager::Tone::kNeutral : pager::Tone::kError, clock_, false);
        pager::DrawAccent(pager::Tone::kNeutral, clock_);
        if (!count_) {
            gfx::TextWrap(kFontUi, 16, 58, 288, tf_ ? T("Copy .gb, .gbc, .gba or .zip files to the TF card.", "将 .gb、.gbc、.gba 或 .zip 游戏文件复制到 TF 卡。")
                                                    : T("Insert a TF card with your games.", "请插入存有游戏文件的 TF 卡。"), look::kMuted, 3, 24);
            return;
        }
        for (int i = first_; i < std::min(count_, first_ + kVisible); ++i) {
            const Rect r = Row(i);
            char title[96];
            TitleOf(games_[i].path, title, sizeof(title));
            gfx::TextFit(readfont::Get(), r.x + 8, r.y + 3, title, r.w - 14, gfx::kWhite);
        }
        if (count_ > kVisible) {
            const int h = 126, k = std::max(12, h * kVisible / count_);
            gfx::Fill(184, 40 + (h - k) * first_ / (count_ - kVisible), 2, k, gfx::kGray700);
        }
        Side();
    }
    int FocusCount() const override { return count_; }
    Rect FocusRect(int i) const override { return Row(i); }
    int FocusRadius(int) const override { return 8; }
    void Activate(int i) override { if (i >= 0 && i < count_) Start(games_[i]); }
    void Print() { Load(); for (int i = 0; i < count_; ++i) std::printf("HC emu game %d %s %lu\n", i, games_[i].path, static_cast<unsigned long>(games_[i].size)); }

private:
    static constexpr int kVisible = 4, kMost = 200, kRowH = 30;
    Rect Row(int i) const { return {6, pager::kBodyY + 1 + (i - first_) * (kRowH + 2), 174, kRowH}; }
    void Load() {
        if (!games_) games_ = static_cast<Game*>(heap_caps_calloc(kMost, sizeof(Game), MALLOC_CAP_SPIRAM));
        if (!picture_) picture_ = static_cast<Color*>(heap_caps_malloc(120 * 80 * 2, MALLOC_CAP_SPIRAM));
        count_ = 0; pictured_ = -1;
        tf_ = hw::StorageMount() == ESP_OK;
        if (tf_) {
            char path[232] = "/sdcard";
            if (games_) Scan(path, 0);
            hw::StorageUnmount();
        }
        std::qsort(games_, count_, sizeof(Game), [](const void* a, const void* b) {
            const char *x = std::strrchr(static_cast<const Game*>(a)->path, '/'), *y = std::strrchr(static_cast<const Game*>(b)->path, '/');
            return strcasecmp(x, y);
        });
        uint32_t last = 0;
        nvs_handle_t n;
        if (nvs_open("emu", NVS_READONLY, &n) == ESP_OK) { nvs_get_u32(n, "last", &last); nvs_close(n); }
        for (int i = 0; i < count_; ++i) if (Hash(games_[i].path) == last) focus = i;
        focus = std::clamp(focus, 0, std::max(0, count_ - 1));
    }
    void Scan(char* path, int depth) {
        DIR* d = opendir(path);
        if (!d) return;
        const size_t n = std::strlen(path);
        while (dirent* e = readdir(d)) {
            if (count_ >= kMost) break;
            if (e->d_name[0] == '.' || n + 1 + std::strlen(e->d_name) >= sizeof(Game::path) - 1) continue;
            std::snprintf(path + n, sizeof(Game::path) - n, "/%s", e->d_name);
            if (e->d_type == DT_DIR) {
                if (depth < 3 && strcasecmp(e->d_name, "ANETCARD") && strcasecmp(e->d_name, "System Volume Information")) Scan(path, depth + 1);
            } else if (IsGame(e->d_name)) {
                struct stat st{};
                if (stat(path, &st) == 0 && st.st_size >= 336) { std::snprintf(games_[count_].path, sizeof(Game::path), "%s", path); games_[count_++].size = st.st_size; }
            }
            path[n] = 0;
        }
        path[n] = 0;
        closedir(d);
    }
    void Picture() {
        pictured_ = focus; pw_ = ph_ = 0;
        if (!picture_ || focus >= count_ || hw::StorageMount() != ESP_OK) return;
        char at[64];
        FileOf(games_[focus].path, "pic", at, sizeof(at));
        if (FILE* f = std::fopen(at, "rb")) {
            uint16_t size[2];
            if (std::fread(size, 2, 2, f) == 2 && size[0] <= 120 && size[1] <= 80 && std::fread(picture_, 2, size[0] * size[1], f) == static_cast<size_t>(size[0]) * size[1]) { pw_ = size[0]; ph_ = size[1]; }
            std::fclose(f);
        }
        hw::StorageUnmount();
    }
    // The last picture of the chosen game; before it has been played, its cartridge.
    void Side() {
        constexpr int kX = 194, kY = 40;
        const Game& g = games_[focus];
        const Kind kind = KindOf(g.path);
        static const char* const names[] = {"GB", "GBC", "GBA", "ZIP"};
        if (pictured_ == focus && pw_) {
            gfx::Blit(kX + (120 - pw_) / 2, kY + (80 - ph_) / 2, pw_, ph_, picture_);
        } else {
            static const Color shells[] = {gfx::Rgb(0xB4, 0xB1, 0xB6), gfx::Rgb(0x6C, 0x62, 0x86), gfx::Rgb(0x4A, 0x4D, 0x55), gfx::Rgb(0xC9, 0xB4, 0x8E)};
            const bool wide = kind == kGba;
            const int w = wide ? 92 : 66, h = wide ? 54 : 76, x = kX + 60 - w / 2, y = kY + 42 - h / 2;
            gfx::RoundFill(x, y, w, h, 5, shells[kind]);
            for (int i = 0; i < 4; ++i) gfx::Fill(x + 10, y + 4 + i * 3, w - 20, 1, gfx::kGray600);
            gfx::RoundFill(x + 8, y + 19, w - 16, h - 27, 3, gfx::Rgb(0xF2, 0xEC, 0xE2));
            gfx::TextCentered(kFontTitle, x + w / 2, y + 19 + (h - 27) / 2 - 11, names[kind], gfx::kGray800);
        }
        char text[40];
        std::snprintf(text, sizeof(text), g.size >= 1u << 20 ? "%s · %.1f MB" : "%s · %.0f KB", names[kind], g.size >= 1u << 20 ? g.size / 1048576.0 : g.size / 1024.0);
        gfx::TextCentered(kFontSmall, kX + 60, 126, text, look::kMuted);
        gfx::TextCentered(kFontSmall, kX + 60, 146, pw_ && pictured_ == focus ? T("A Continue", "A 继续") : T("A Play", "A 开始"), gfx::kGray300);
    }

    Game* games_ = nullptr;
    Color* picture_ = nullptr;
    int count_ = 0, first_ = 0, drawn_ = -1, pictured_ = -1, wanted_ = -1, pw_ = 0, ph_ = 0;
    bool tf_ = false;
    float clock_ = 0, still_ = 0;
};
ListPage list;

void Report() {
    const int64_t now = esp_timer_get_time();
    const double s = std::max<double>(1, now - count_at) / 1e6;
    const uint32_t n = std::max<uint32_t>(1, count.frames.exchange(0)), d = count.drawn.exchange(0), sent = count.sent.exchange(0);
    static const char* const names[] = {"off", "opening", "playing", "failed"};
    char ways[96];
    const unsigned gaps = count.gaps.exchange(0);
    CartTranslated(ways, sizeof(ways));
    std::printf("HC emu laps"); for (auto& l : laps) std::printf(" %.1f", l.exchange(0) / 1000.0); std::printf("\n");
    std::printf("HC emu state=%s paused=%d speaking=%d fps=%.1f drawn=%.1f sent=%.1f emu_ms=%.2f worst_ms=%.1f wait_ms=%.2f send_ms=%.2f over=%d%d%d%d stack=%u,%u,%u late=%u gaps=%u sound=%u pages=%d view=%dx%d psram=%u internal=%u ways=%s\n"
                "HC emu sound made=%.0f played=%.0f lost=%u gaps=%u low=%u high=%u stretch=%.3f\n",
                names[static_cast<int>(state.load())], paused.load(), speaking.load(), n / s, d / s, sent / s, count.emu_us.exchange(0) / 1000.0 / n, count.worst_us.exchange(0) / 1000.0, count.wait_us.exchange(0) / 1000.0 / n,
                count.send_us.exchange(0) / 1000.0 / std::max<uint32_t>(1, sent), above.load(), ui::Above(), island::Expanded(), static_cast<int>(island::Current()),
                engine ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(engine)) : 0, show ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(show)) : 0, speaker ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(speaker)) : 0, static_cast<unsigned>(count.late.exchange(0)), gaps,
                static_cast<unsigned>(sound ? xStreamBufferBytesAvailable(sound) / 2 : 0), cart ? CartPagesRead(cart) : 0, view.dw, view.dh,
                static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), ways,
                heard.made.exchange(0) / s, heard.played.exchange(0) / s, static_cast<unsigned>(heard.lost.exchange(0)), gaps, static_cast<unsigned>(heard.low.exchange(~0u)), static_cast<unsigned>(heard.high.exchange(0)), static_cast<double>(heard.stretch.load()));
    count_at = now;
}

}  // namespace

ui::Page* Page() { return &list; }
bool IsEmuPage(const ui::Page* p) { return p == &list || p == &play; }
bool WantsKeys() { return ui::TopPage() == &play; }
bool Playing() { return state.load() == State::kPlaying && !paused.load(); }
bool WantsWheel() { return WantsKeys() && play.wheel(); }
void Turn(int notches) { play.Wheel(notches); }

void Command(const char* a) {
    while (*a == ' ') ++a;
    power::Touch();
    if (!std::strncmp(a, "list", 4)) { list.Print(); return; }
    if (!std::strncmp(a, "page", 4)) { if (!ui::Contains(&list)) ui::Push(&list, false); return; }
    if (!std::strncmp(a, "open ", 5)) {
        Game g{};
        std::snprintf(g.path, sizeof(g.path), "%s", a + 5);
        Start(g);
        return;
    }
#if CONFIG_ANETCARD_BOARD_SZPI
    if (!std::strncmp(a, "http ", 5)) {
        if (ui::Contains(&play) || state.load() != State::kOff) return;
        std::snprintf(remote, sizeof(remote), "%s", a + 5);
        std::snprintf(game.path, sizeof(game.path), "%s", a + 5);
        ui::Push(&play);
        return;
    }
#endif
    if (!std::strncmp(a, "prof", 4)) { if (std::isdigit(a[5])) ::ProfStart(a[5] - '0'); else ::ProfShow(); return; }
    if (!std::strncmp(a, "menu", 4)) { play.OpenMenu(); return; }
    if (!std::strncmp(a, "quit", 4)) { if (state.load() == State::kFailed && ui::TopPage() == &play) ui::Pop(); else play.Quit(); return; }
    if (!std::strncmp(a, "keep", 4)) { play.Ask(Wish::kKeep); return; }
    if (!std::strncmp(a, "back", 4)) { play.Ask(Wish::kBack); return; }
    if (!std::strncmp(a, "view ", 5)) { view.Set(view.w, view.h, std::atoi(a + 5) % 3); above.store(true); play.OpenMenu(); play.CloseMenu(); return; }
    if (!std::strncmp(a, "key ", 4)) {
        static constexpr struct { const char* name; uint32_t key; } kKeys[] = {{"left", hw::kKeyLeft}, {"right", hw::kKeyRight}, {"up", hw::kKeyUp}, {"down", hw::kKeyDown}, {"a", hw::kKeyActA}, {"b", hw::kKeyActB}, {"start", hw::kKeyPwrA}, {"select", hw::kKeyPwrB}};
        static constexpr uint32_t kBits[] = {kCartLeft, kCartRight, kCartUp, kCartDown, kCartA, kCartB, kCartStart, kCartSelect};
        char name[12] = "";
        size_t n = 0;
        for (a += 4; *a > ' ' && *a != '+' && *a != '-' && n + 1 < sizeof(name); ++a) name[n++] = *a;
        name[n] = 0;
        for (size_t i = 0; i < 8; ++i) if (!std::strcmp(name, kKeys[i].name)) {
            if (*a == '+' || *a == '-') play.HandleKey({kKeys[i].key, *a == '+', 0, true});
            else if (paused.load() || state.load() != State::kPlaying) { play.HandleKey({kKeys[i].key, true, 0, true}); play.HandleKey({kKeys[i].key, false, 60, true}); }
            else PlayPage::Tap(kBits[i]);
        }
        return;
    }
    Report();
}

}  // namespace emu_page

#else
namespace emu_page {
ui::Page* Page() { return nullptr; }
bool IsEmuPage(const ui::Page*) { return false; }
bool WantsKeys() { return false; }
bool Playing() { return false; }
bool WantsWheel() { return false; }
void Turn(int) {}
void Command(const char*) {}
}  // namespace emu_page
#endif
