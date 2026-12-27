#include "passing.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <esp_heap_caps.h>
#include <esp_now.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#include "assets/icons.h"
#include "avatar.h"
#include "fx.h"
#include "gfx.h"
#include "hero.h"
#include "i18n.h"
#include "look.h"
#include "monocypher.h"
#include "nearby.h"
#include "power.h"
#include "social.h"
#include "store.h"
#include "ui.h"

namespace passing {
namespace {

// ------------------------------------------------------------- frames ----
// hello  'A' 'N' 1 12 | id 8 | key 32 | avatar 8 | greeting 1 | name (to the end, at most 23 bytes)
// wave   'A' 'N' 1 13 | from 8 | to 8 | key 32 | nonce 24 | tag 16 | sealed: got 1, half 32, identity line
constexpr uint8_t kHelloType = 12, kWaveType = 13;
constexpr size_t kHello = 4 + 8 + 32 + 8 + 1;
constexpr size_t kWaveHead = 4 + 8 + 8 + 32, kWave = kWaveHead + 24 + 16, kLine = 176, kLongest = kWave + 33 + kLine;
constexpr int kNearRssi = -84;                    // the same room or street corner, not the next house

// The radio of a listening card opens for kWindowMs in every kIntervalMs; a hello is repeated for longer than one interval.
constexpr uint16_t kIntervalMs = nearby::kListenEveryMs, kWindowMs = nearby::kListenMs;
constexpr int kRepeats = 27, kRepeatMs = 20;
constexpr int64_t kEveryUs = 30 * 1000000LL, kEveryOpenUs = 4 * 1000000LL;      // between hellos; while the page is open
constexpr int64_t kKeyUs = 15 * 60 * 1000000LL;

constexpr int kPeople = 16;
constexpr uint8_t kIWaved = 1, kTheyWaved = 2, kFriend = 4;
struct Person {
    uint8_t id[8];
    uint8_t avatar[8];
    char name[24];
    uint32_t last;        // Unix seconds; 0 when the clock was not set
    uint16_t times;       // meetings: a new one after half an hour apart
    uint8_t greeting, flags;
    uint8_t mine[32], theirs[32];      // the halves of the link key
    char line[kLine];     // the identity line, once they waved
};
// Everything lives on the heap while it is on (about 5 KB), and on the store.
struct State {
    Person people[kPeople];
    int n;
    // of the last hello of each: where a wave goes
    struct { uint8_t mac[6], key[32], channel; int64_t at, waved_at; bool got; } near[kPeople];
    uint8_t sk[32], pk[32];
    int64_t key_at, next, dirty_at, friends_at;
    int friends_with;
    uint8_t hello[kHello + 24];
    size_t hello_n;
};
State* st = nullptr;
bool on = false, page_open = false;
uint8_t my_id[8];
uint8_t greeting = 0;
esp_timer_handle_t burst = nullptr;
std::atomic<int> left{0};

// From the Wi-Fi task: a few frames wait here for the UI task.
struct Item { uint8_t mac[6]; int8_t rssi; uint8_t channel; uint16_t n; uint8_t frame[kLongest]; };
constexpr int kItems = 3;
Item* items = nullptr;
std::atomic<uint32_t> put{0}, taken{0};

constexpr hero::Word kGreetings[] = {{"Hello", "你好"}, {"Lovely weather", "天气真好"}, {"Going fishing", "正要去钓鱼"}, {"Coffee?", "喝咖啡吗"},
                                     {"Just looking around", "随便走走"}, {"First time here", "第一次来这里"}, {"See you again", "下次再见"}};
constexpr int kGreetingCount = sizeof(kGreetings) / sizeof(kGreetings[0]);

uint32_t Now() { const time_t t = time(nullptr); return t > 1600000000 ? static_cast<uint32_t>(t) : 0; }

// Names come from strangers: whole UTF-8 characters, no control characters.
void CleanName(char* out, size_t size, const uint8_t* in, size_t n) {
    size_t o = 0;
    for (size_t i = 0; i < n && in[i];) {
        const uint8_t c = in[i];
        const size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        bool good = len && i + len <= n && c >= 0x20 && c != 0x7F;
        for (size_t k = 1; good && k < len; ++k) good = (in[i + k] & 0xC0) == 0x80;
        if (!good) { ++i; continue; }
        if (o + len >= size) break;
        std::memcpy(out + o, in + i, len);
        o += len;
        i += len;
    }
    out[o] = '\0';
}

// ------------------------------------------------------------- keeping ----

void Load() {
    const int n = store::BlobGet("passing", reinterpret_cast<uint8_t*>(st->people), sizeof(st->people));
    st->n = n > 0 && n % sizeof(Person) == 0 ? static_cast<int>(n / sizeof(Person)) : 0;
    for (int i = 0; i < st->n; ++i) { st->people[i].name[sizeof(Person::name) - 1] = '\0'; st->people[i].line[kLine - 1] = '\0'; }
}
void Keep(int64_t now) {
    if (!st->dirty_at || now < st->dirty_at) return;
    st->dirty_at = store::BlobSet("passing", reinterpret_cast<const uint8_t*>(st->people), st->n * sizeof(Person)) ? 0 : now + 60 * 1000000LL;
}
void Dirty(int64_t in_us) { const int64_t at = esp_timer_get_time() + in_us; if (!st->dirty_at || at < st->dirty_at) st->dirty_at = at; }

void Remove(int i) {
    for (; i + 1 < st->n; ++i) { st->people[i] = st->people[i + 1]; st->near[i] = st->near[i + 1]; }
    --st->n;
    Dirty(0);
}

// The entry of `id`, a new one when `make`: in place of the one seen longest ago with whom nothing was begun.
int Find(const uint8_t id[8], bool make) {
    for (int i = 0; i < st->n; ++i) if (!std::memcmp(st->people[i].id, id, 8)) return i;
    if (!make) return -1;
    if (st->n == kPeople) {
        int old = -1;
        for (int i = 0; i < st->n; ++i) if (!(st->people[i].flags & (kIWaved | kTheyWaved)) && (old < 0 || st->people[i].last < st->people[old].last)) old = i;
        for (int i = 0; old < 0 && i < st->n; ++i) if (st->people[i].flags & kFriend) old = i;      // friends are in the list of friends
        if (old < 0) return -1;
        Remove(old);
    }
    const int i = st->n++;
    st->people[i] = Person{};
    st->near[i] = {};
    std::memcpy(st->people[i].id, id, 8);
    esp_fill_random(st->people[i].mine, 32);
    return i;
}

// ------------------------------------------------------------- sending ----

void Send(const uint8_t mac[6], const uint8_t* frame, size_t n) {
    if (!nearby::RadioFree()) return;      // a tap or a transfer has the radio; the next hello comes soon
    if (!esp_now_is_peer_exist(mac)) {
        esp_now_peer_info_t peer{};
        std::memcpy(peer.peer_addr, mac, 6);
        peer.ifidx = WIFI_IF_STA;
        if (esp_now_add_peer(&peer) != ESP_OK) return;
    }
    esp_now_send(mac, frame, n);
}
constexpr uint8_t kAll[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

void Repeat(void*) {
    if (left.load() <= 0 || !st) { esp_timer_stop(burst); return; }
    --left;
    Send(kAll, st->hello, st->hello_n);
}

void Hello(int64_t now) {
    if (!st->key_at || now - st->key_at > kKeyUs) {
        st->key_at = now;
        esp_fill_random(st->sk, 32);
        crypto_x25519_public_key(st->pk, st->sk);
    }
    uint8_t* f = st->hello;
    f[0] = 'A'; f[1] = 'N'; f[2] = 1; f[3] = kHelloType;
    std::memcpy(f + 4, my_id, 8);
    std::memcpy(f + 12, st->pk, 32);
    avatar::Code code{};
    char name[24];
    social::Me(name, sizeof(name), &code);
    std::memcpy(f + 44, code.v, 8);
    f[52] = greeting;
    const size_t n = std::strlen(name);
    std::memcpy(f + kHello, name, n);
    st->hello_n = kHello + n;
    if (left.exchange(kRepeats) <= 0) esp_timer_start_periodic(burst, kRepeatMs * 1000);
}

void SharedKey(uint8_t key[32], const uint8_t other[32]) {
    uint8_t msg[96];
    crypto_x25519(msg, st->sk, other);
    const bool first = std::memcmp(st->pk, other, 32) < 0;
    std::memcpy(msg + 32, first ? st->pk : other, 32);
    std::memcpy(msg + 64, first ? other : st->pk, 32);
    static constexpr char kContext[] = "anet-card passing wave 1";
    crypto_blake2b_keyed(key, 32, reinterpret_cast<const uint8_t*>(kContext), sizeof(kContext) - 1, msg, sizeof(msg));
    crypto_wipe(msg, sizeof(msg));
}

void Wave(int i) {
    Person& p = st->people[i];
    auto& near = st->near[i];
    uint8_t frame[kLongest], plain[33 + kLine], key[32];
    plain[0] = (p.flags & kTheyWaved) ? 1 : 0;
    std::memcpy(plain + 1, p.mine, 32);
    social::MyLine(reinterpret_cast<char*>(plain + 33), kLine);
    const size_t n = 33 + std::strlen(reinterpret_cast<char*>(plain + 33));
    uint8_t* f = frame;
    f[0] = 'A'; f[1] = 'N'; f[2] = 1; f[3] = kWaveType;
    std::memcpy(f + 4, my_id, 8);
    std::memcpy(f + 12, p.id, 8);
    std::memcpy(f + 20, st->pk, 32);
    SharedKey(key, near.key);
    esp_fill_random(f + kWaveHead, 24);
    crypto_aead_lock(f + kWave, f + kWaveHead + 24, key, f + kWaveHead, f, kWaveHead, plain, n);
    crypto_wipe(key, sizeof(key));
    for (int k = 0; k < 3; ++k) Send(near.mac, frame, kWave + n);      // the other radio is awake: it has just spoken
    near.waved_at = esp_timer_get_time();
}

// ----------------------------------------------------------- receiving ----

void BecomeFriends(int i) {
    Person& p = st->people[i];
    uint8_t both[64], key[32];
    const bool first = std::memcmp(p.mine, p.theirs, 32) < 0;
    std::memcpy(both, first ? p.mine : p.theirs, 32);
    std::memcpy(both + 32, first ? p.theirs : p.mine, 32);
    static constexpr char kContext[] = "anet-card passing link 1";
    crypto_blake2b_keyed(key, 32, reinterpret_cast<const uint8_t*>(kContext), sizeof(kContext) - 1, both, sizeof(both));
    if (social::AddPassing(p.line, st->near[i].mac, key, st->near[i].channel)) {
        p.flags |= kFriend;
        std::printf("HC passing friends n=%d\n", i);
    }
    crypto_wipe(key, sizeof(key));
    crypto_wipe(both, sizeof(both));
    Dirty(0);
}

void OnHello(const Item& it) {
    if (it.n < kHello || it.n > kHello + 23 || it.rssi < kNearRssi) return;
    const uint8_t* f = it.frame;
    if (!std::memcmp(f + 4, my_id, 8)) return;
    const int64_t now = esp_timer_get_time();
    const int i = Find(f + 4, true);
    if (i < 0) return;
    Person& p = st->people[i];
    auto& near = st->near[i];
    char name[sizeof(p.name)];
    CleanName(name, sizeof(name), f + kHello, it.n - kHello);
    if (!name[0]) std::snprintf(name, sizeof(name), "%s", T("A card", "一张小卡"));
    const uint8_t said = f[52] < kGreetingCount ? f[52] : 0;
    if (std::strcmp(name, p.name) || std::memcmp(p.avatar, f + 44, 8) || said != p.greeting) {
        std::snprintf(p.name, sizeof(p.name), "%s", name);
        std::memcpy(p.avatar, f + 44, 8);
        p.greeting = said;
        Dirty(5000000);
    }
    const uint32_t clock = Now();
    const bool again = near.at ? now - near.at > 1800 * 1000000LL : !p.last || !clock || clock - p.last > 1800;
    if (again) {
        ++p.times;
        Dirty(5000000);
        std::printf("HC passing met n=%d times=%u rssi=%d channel=%u\n", i, p.times, it.rssi, it.channel);
        if (power::ScreenOn() && !(p.flags & kFriend)) {
            char text[64];
            std::snprintf(text, sizeof(text), T("%s is passing by", "%s 路过"), p.name);
            ui::Toast(text);
        }
    }
    if (clock && clock - p.last > 60) { p.last = clock; Dirty(60 * 1000000LL); }
    std::memcpy(near.mac, it.mac, 6);
    std::memcpy(near.key, f + 12, 32);
    near.channel = it.channel;
    near.at = now;
    if ((p.flags & kIWaved) && !near.got && now - near.waved_at > 1000000) Wave(i);
    if ((p.flags & (kIWaved | kTheyWaved | kFriend)) == (kIWaved | kTheyWaved)) BecomeFriends(i);
    ui::Wake();
}

void OnWave(const Item& it) {
    if (it.n < kWave + 33 || it.n > kLongest || std::memcmp(it.frame + 12, my_id, 8)) return;
    const uint8_t* f = it.frame;
    uint8_t key[32], plain[33 + kLine];
    const size_t n = it.n - kWave;
    SharedKey(key, f + 20);
    const bool good = crypto_aead_unlock(plain, f + kWaveHead + 24, key, f + kWaveHead, f, kWaveHead, f + kWave, n) == 0;
    crypto_wipe(key, sizeof(key));
    if (!good) return;
    const int i = Find(f + 4, false);      // whoever waves has said hello before
    if (i < 0) return;
    Person& p = st->people[i];
    auto& near = st->near[i];
    std::memcpy(near.mac, it.mac, 6);
    std::memcpy(near.key, f + 20, 32);
    near.channel = it.channel;
    near.at = esp_timer_get_time();
    near.got = plain[0] == 1;
    const bool known = p.flags & kTheyWaved;
    if (!known) {      // the first counts; what follows only says whether ours has arrived
        std::memcpy(p.theirs, plain + 1, 32);
        const size_t line = std::min(n - 33, kLine - 1);
        std::memcpy(p.line, plain + 33, line);
        p.line[line] = '\0';
        p.flags |= kTheyWaved;
        Dirty(0);
        std::printf("HC passing waved n=%d\n", i);
        if (!(p.flags & kIWaved)) {
            fx::Play(fx::Cue::kNotice);
            char text[64];
            std::snprintf(text, sizeof(text), T("%s waves to you", "%s 向你挥手"), p.name);
            ui::Toast(text);
        }
    }
    if ((p.flags & kIWaved) && !near.got && near.at - near.waved_at > 300000) Wave(i);
    if ((p.flags & kIWaved) && !(p.flags & kFriend)) {
        st->friends_at = near.at + 1500000;      // first both know: the first message then finds its key
        st->friends_with = i;
    }
    ui::Wake();
}

void Radio(bool open) {
    if (!open) return nearby::Listen(power::ScreenOn());
    esp_wifi_connectionless_module_set_wake_interval(kIntervalMs);
    esp_now_set_wake_window(kWindowMs);
}

bool Open() {
    if (st) return true;
    st = static_cast<State*>(heap_caps_calloc(1, sizeof(State), MALLOC_CAP_8BIT));
    items = static_cast<Item*>(heap_caps_calloc(kItems, sizeof(Item), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!st || !items) {
        heap_caps_free(st);
        heap_caps_free(items);
        st = nullptr;
        items = nullptr;
        return false;
    }
    if (!burst) {
        const esp_timer_create_args_t args = {.callback = Repeat, .arg = nullptr, .dispatch_method = ESP_TIMER_TASK, .name = "passing", .skip_unhandled_events = true};
        esp_timer_create(&args, &burst);
    }
    Load();
    return true;
}

void Remember() {
    nvs_handle_t h;
    if (nvs_open("passing", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "on", on);
    nvs_set_u8(h, "say", greeting);
    nvs_set_blob(h, "id", my_id, sizeof(my_id));
    nvs_commit(h);
    nvs_close(h);
}

// ---------------------------------------------------------------- page ----

class PassingPage : public ui::Page {
public:
    const char* Name() const override { return "passing"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    void Enter() override { page_open = true; if (on) Open(); }
    void Removed() override { page_open = false; avatar::Release(); }
    int FocusCount() const override { return kActions + People(); }
    gfx::Rect FocusRect(int i) const override { return Row(i); }
    int FocusRadius(int) const override { return 9; }
    bool Update(float) override {
        const int visible = 3, was = first_;
        if (focus < first_) first_ = focus;
        if (focus >= first_ + visible) first_ = focus - visible + 1;
        first_ = std::clamp(first_, 0, std::max(0, FocusCount() - visible));
        const int64_t now = esp_timer_get_time();
        const bool tick = now - drawn_ > 1000000;      // who is near changes by itself
        if (tick) drawn_ = now;
        return tick || was != first_;
    }
    void Draw() override {
        char right[16] = "";
        if (on) std::snprintf(right, sizeof(right), "%d", People());
        look::Header(T("Passing by", "路过"), right);
        for (int i = first_; i < std::min(FocusCount(), first_ + 3); ++i) {
            const gfx::Rect r = Row(i);
            ui::DrawTile(r, gfx::kGray900, 9);
            if (i == 0) {
                gfx::Text(kFontUi, r.x + 12, r.y + 2, T("Meet cards nearby", "与路过的小卡相遇"), gfx::kWhite);
                gfx::TextFit(kFontSmall, r.x + 12, r.y + r.h - kFontSmall.height - 1, T("Shows your name and avatar", "对方会看到你的名字与头像"), r.w - 80, gfx::kGray500);
                gfx::TextRight(kFontUi, r.Right() - 12, r.y + 9, on ? T("On", "开") : T("Off", "关"), on ? gfx::kGreen500 : gfx::kGray500);
                continue;
            }
            if (i == 1) {
                gfx::Text(kFontUi, r.x + 12, r.y + 2, T("Your greeting", "你的招呼"), gfx::kWhite);
                gfx::TextFit(kFontSmall, r.x + 12, r.y + r.h - kFontSmall.height - 1, hero::Pick(kGreetings[greeting]), r.w - 40, gfx::kGray500);
                continue;
            }
            const int n = Nth(i - kActions);
            const Person& p = st->people[n];
            avatar::Code code{};
            std::memcpy(code.v, p.avatar, sizeof(code.v));
            avatar::Draw(code, r.x + 4, r.y + 2, r.h - 4, gfx::kGray900);
            gfx::TextFit(kFontUi, r.x + r.h + 8, r.y + 2, p.name, r.w - r.h - 96, gfx::kWhite);
            char text[64];
            if (p.times > 1) std::snprintf(text, sizeof(text), T("%s · met %u times", "%s · 遇见 %u 次"), hero::Pick(kGreetings[p.greeting]), p.times);
            else std::snprintf(text, sizeof(text), "%s", hero::Pick(kGreetings[p.greeting]));
            gfx::TextFit(kFontSmall, r.x + r.h + 8, r.y + r.h - kFontSmall.height - 1, text, r.w - r.h - 96, gfx::kGray500);
            const char* state = p.flags & kFriend ? T("Friend", "好友") : p.flags & kIWaved ? T("Waved", "已挥手") : p.flags & kTheyWaved ? T("Waves to you", "向你挥手") : "";
            gfx::TextRight(kFontSmall, r.Right() - 12, r.y + 4, state, p.flags & kTheyWaved && !(p.flags & kFriend) ? gfx::kGreen500 : gfx::kGray500);
            if (st->near[n].at && esp_timer_get_time() - st->near[n].at < 60 * 1000000LL) gfx::Disc(r.Right() - 16, r.y + r.h - 10, 4, gfx::kGreen500);
        }
        if (on && !People()) gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 142, T("Nobody has passed by yet", "还没有人路过"), gfx::kGray500);
    }
    void Activate(int i) override {
        if (i == 0) { SetOn(!on); if (on != !!st) ui::Toast(T("Not enough memory now", "此刻内存不足"), true); return; }
        if (i == 1) { greeting = (greeting + 1) % kGreetingCount; Remember(); return; }
        const int n = Nth(i - kActions);
        Person& p = st->people[n];
        if (p.flags & kFriend) { ui::Toast(T("Already friends", "已经是好友")); return; }
        if (p.flags & kIWaved) { ui::Toast(T("Waiting for their wave", "等待对方挥手")); return; }
        Waves(n);
        ui::Toast(p.flags & kFriend ? T("You are friends now", "你们成为好友了") : T("They see it the next time you are near", "下次靠近时对方会看到"));
    }
    static void Waves(int n) {
        Person& p = st->people[n];
        p.flags |= kIWaved;
        Dirty(0);
        fx::Play(fx::Cue::kDone);
        const bool near = st->near[n].at && esp_timer_get_time() - st->near[n].at < 10 * 1000000LL;
        if (near) Wave(n);
        else st->next = 0;
        if ((p.flags & kTheyWaved) && st->near[n].at) BecomeFriends(n);      // else when they are heard again: the link needs their address
    }
    // Those who waved first, then the latest.
    static int Nth(int k) {
        const auto before = [](int a, int b) {
            const auto rank = [](int i) { const Person& p = st->people[i]; return (p.flags & (kTheyWaved | kFriend)) == kTheyWaved ? 0 : p.flags & kFriend ? 2 : 1; };
            const int x = rank(a), y = rank(b);
            return x != y ? x < y : st->people[a].last != st->people[b].last ? st->people[a].last > st->people[b].last : a < b;
        };
        uint8_t order[kPeople] = {};
        for (int i = 0; i < st->n && i < kPeople; ++i) {
            int at = i;
            for (; at > 0 && before(i, order[at - 1]); --at) order[at] = order[at - 1];
            order[at] = static_cast<uint8_t>(i);
        }
        return order[k];
    }

private:
    static constexpr int kActions = 2;
    static int People() { return on && st ? st->n : 0; }
    gfx::Rect Row(int i) const { return {12, 40 + (i - first_) * 42, gfx::kWidth - 24, 38}; }
    int first_ = 0;
    int64_t drawn_ = 0;
};
PassingPage page;

}  // namespace

bool On() { return on; }

void SetOn(bool want) {
    if (want == on) return;
    if (want && !Open()) return;
    on = want;
    if (on) {
        st->next = 0;
    } else {
        left = 0;
        if (burst) esp_timer_stop(burst);
    }
    Radio(on);
    Remember();
    if (!on) {
        // The timer and the Wi-Fi task may still be inside: what they use goes with the next Poll.
        vTaskDelay(pdMS_TO_TICKS(40));
        Dirty(0);
        Keep(esp_timer_get_time());
        crypto_wipe(st->sk, sizeof(st->sk));
        State* s = st;
        Item* q = items;
        st = nullptr;
        items = nullptr;
        vTaskDelay(pdMS_TO_TICKS(20));
        heap_caps_free(s);
        heap_caps_free(q);
        put = taken = 0;
    }
}

int Waiting() {
    int n = 0;
    for (int i = 0; on && st && i < st->n; ++i) n += (st->people[i].flags & (kTheyWaved | kIWaved)) == kTheyWaved;
    return n;
}

void Init() {
    nvs_handle_t h;
    size_t n = sizeof(my_id);
    bool have = false;
    uint8_t want = 0;
    if (nvs_open("passing", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "on", &want);
        nvs_get_u8(h, "say", &greeting);
        have = nvs_get_blob(h, "id", my_id, &n) == ESP_OK && n == sizeof(my_id);
        nvs_close(h);
    }
    if (!have) esp_fill_random(my_id, sizeof(my_id));
    if (greeting >= kGreetingCount) greeting = 0;
    if (want) SetOn(true);
}

void Poll(int64_t now) {
    if (!on || !st) return;
    while (taken.load() != put.load()) {
        const Item& it = items[taken.load() % kItems];
        if (it.frame[3] == kHelloType) OnHello(it); else OnWave(it);
        ++taken;
    }
    if (now >= st->next) {
        st->next = now + (page_open ? kEveryOpenUs : kEveryUs) + esp_random() % 3000000;
        Hello(now);
    }
    if (st->friends_at && now >= st->friends_at) {
        st->friends_at = 0;
        const int i = st->friends_with;
        if (i < st->n && (st->people[i].flags & (kIWaved | kTheyWaved | kFriend)) == (kIWaved | kTheyWaved)) BecomeFriends(i);
    }
    Keep(now);
}

void Heard(const uint8_t mac[6], int rssi, uint8_t channel, const uint8_t* frame, size_t n) {
    Item* q = items;
    if (!on || !q || n < kHello || n > kLongest || (frame[3] != kHelloType && frame[3] != kWaveType)) return;
    if (put.load() - taken.load() >= kItems) return;
    // One hello is heard once: the repeats of a burst are the same frame.
    static uint8_t last[8];
    static int64_t last_at = 0;
    const int64_t now = esp_timer_get_time();
    if (frame[3] == kHelloType) {
        if (!std::memcmp(last, frame + 4, 8) && now - last_at < 1000000) return;
        std::memcpy(last, frame + 4, 8);
        last_at = now;
    }
    Item& it = q[put.load() % kItems];
    std::memcpy(it.mac, mac, 6);
    it.rssi = static_cast<int8_t>(rssi);
    it.channel = channel;
    it.n = static_cast<uint16_t>(n);
    std::memcpy(it.frame, frame, n);
    ++put;
}

ui::Page* Page() { return &page; }

void Console(const char* args) {
    char word[10] = "";
    int n = -1;
    std::sscanf(args ? args : "", "%9s %d", word, &n);
    if (!std::strcmp(word, "on")) SetOn(true);
    else if (!std::strcmp(word, "off")) SetOn(false);
    else if (!std::strcmp(word, "now") && st) st->next = 0;
    else if (!std::strcmp(word, "clear") && st) { st->n = 0; Dirty(0); }
    else if (!std::strcmp(word, "wave") && st && n >= 0 && n < st->n) PassingPage::Waves(n);
    else if (!std::strcmp(word, "forget") && st && n >= 0 && n < st->n) Remove(n);
    else if (!std::strcmp(word, "page")) { if (!ui::Contains(&page)) ui::Push(&page); }
    std::printf("HC passing on=%d people=%d id=%02x%02x greeting=%u heap_free=%u\n", on, st ? st->n : 0, my_id[0], my_id[1], greeting, static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    for (int i = 0; st && i < st->n; ++i) {
        const Person& p = st->people[i];
        std::printf("HC passing person n=%d id=%02x%02x times=%u flags=%u ago_s=%lld\n", i, p.id[0], p.id[1], p.times, p.flags, st->near[i].at ? (esp_timer_get_time() - st->near[i].at) / 1000000 : -1LL);
    }
}

}  // namespace passing
