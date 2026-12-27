// Nearby: card to card over ESP-NOW; see nearby.h.
#include "nearby.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <new>

#include <unistd.h>

#include <esp_now.h>
#include <esp_pm.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <freertos/timers.h>
#include <nvs.h>

#include "anode.h"
#include "app.h"
#include "hw.h"
#include "monocypher.h"
#include "passing.h"
#include "power.h"
#include "social.h"
#include "ultra.h"
#include "voice.h"

namespace nearby {
namespace {

// ------------------------------------------------------------- frames ----
// Header (clear, authenticated as associated data): 'A' 'N', version, type,
// the sender's card id (four characters). Encrypted frames follow it with a
// 24-byte nonce, the 16-byte tag and the ciphertext.
constexpr uint8_t kVersion = 1;
enum Type : uint8_t {
    kHello = 1,   // clear: X25519 key, bump age, session
    kIntro = 2,   // session key: the identity line
    kPing = 3,    // link key: is the friend there?
    kPong = 4,
    kMsg = 5,     // link key: a message (text; the size of its voice clip)
    kData = 6,    // link key: a piece of the voice clip
    kAck = 7,     // link key: next expected offset, or done
    kCtl = 8,     // session key: the pairing sequence's coordination
};
constexpr size_t kHead = 8;
constexpr size_t kSealed = kHead + 24 + 16;   // header, nonce, tag
constexpr size_t kMaxFrame = 1024;             // ESP-NOW v2 carries up to 1470
constexpr size_t kChunk = kMaxFrame - kSealed - 8;
constexpr uint32_t kWindow = 4;                // voice pieces in flight
constexpr uint8_t kBroadcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

// Tap detection.
constexpr int kTouchRssi = -32;            // only cards touching reach this
constexpr int kBumpRssi = -62;             // a shared bump counts at this signal or better
constexpr int kPairRssi = -88;             // pairing mode (A+B held on both): the same room; the code
                                           // and the sound step confirm the cards are together
constexpr int64_t kBumpMatchUs = 300000;   // both bumps within this
constexpr int64_t kBumpFreshUs = 1500000;
constexpr int64_t kTouchHoldUs = 1000000;
constexpr float kBumpJerkG = 0.45f;        // change between 10 ms samples

constexpr int64_t kIdleExitUs = 15 * 1000000LL;
constexpr char kNamespace[] = "nearby";

struct Meta {
    uint8_t mac[6];
    int8_t rssi;
    uint8_t channel;
};

struct Link {
    uint8_t mac[6];
    uint8_t key[32];
    uint8_t channel;
    uint8_t reserved;
    char aid[72];
};

// ----------------------------------------------------------- state ----

SemaphoreHandle_t sent_signal = nullptr;
std::atomic<int> sent_status{0};   // 1 delivered (MAC ack), 2 failed
bool ready = false;
char my_card[8] = "";
esp_pm_lock_handle_t awake = nullptr;

// Received frames: Meta followed by the frame, each a heap copy (the ESP-NOW
// callback runs on the Wi-Fi task, whose stack cannot hold a frame).
QueueHandle_t rx = nullptr;
// Work buffers of the radio task, on the heap while it runs.
struct Work {
    uint8_t open[kMaxFrame];    // decrypted payloads
    uint8_t seal[kMaxFrame];    // frames being sent
    uint8_t out[kMaxFrame];     // the payload of an outgoing message
};
Work* work = nullptr;
std::atomic<bool> accepting{false};
std::atomic<int> in_callback{0};
std::atomic<bool> running{false};
std::atomic<bool> start_pending{false};
std::atomic<bool> exchange_waiting{false};   // an exchange waits for a hub cycle to end
int64_t last_activity = 0;

// Outgoing messages offered for direct delivery.
constexpr int kOutbox = 2;
store::Message outbox[kOutbox];
std::atomic<int> outbox_count{0};
SemaphoreHandle_t outbox_lock = nullptr;
char claimed[kOutbox + 1][24];

// The transfer this card is receiving.
struct Incoming {
    bool active = false;
    char card[8] = "";
    uint32_t tag = 0;   // hash of the message id
    store::Message m{};
    uint32_t size = 0, next = 0;
    FILE* file = nullptr;
    char* buffer = nullptr;   // 4 KB stdio buffer: whole flash sectors per write
    int64_t at = 0;
} in;
uint32_t done_tags[4];
int done_next = 0;

// What a waiting sender looks for.
std::atomic<uint32_t> ack_tag{0};
std::atomic<uint32_t> ack_next{0};
std::atomic<bool> ack_done{false};
std::atomic<bool> ack_seen{false};
std::atomic<bool> ack_gap{false};
std::atomic<bool> pong_seen{false};

// Tap.
struct Candidate {
    bool used = false;
    uint8_t mac[6];
    char card[8];
    uint8_t pub[32];
    uint32_t session;
    float rssi = -100.0f;
    int64_t seen = 0;
    int64_t touch_since = 0;
    int64_t bump_at = 0;   // local time of the peer's last bump, 0 none
    uint8_t channel;
    uint8_t mode = 0;      // 0 tap, 1 pairing
    int hellos = 0;
};
struct Tap {
    std::atomic<bool> active{false};
    bool pairing = false;   // pairing mode (A+B) instead of a tap
    const char* mine = nullptr;
    uint8_t sk[32], pub[32];
    uint32_t session = 0;
    Candidate peers[4];
    int chosen = -1;
    uint8_t key[32];
    bool have_theirs = false;
    std::atomic<bool> they_have_mine{false};
    int64_t done_at = 0;
    Exchange result{};
    std::atomic<bool> finished{false};
    int64_t bump_at = 0;
    float last_a[3] = {0, 0, 0};
    bool have_a = false;
    int64_t next_hello = 0, next_hop = 0, next_intro = 0;
    int hop = 0;
    // The confirmed link of the last exchange.
    Link link{};
    char link_card[8] = "";
} tap;
std::atomic<bool> forced_bump{false};

// After a pairing exchange: the session's control messages.
std::atomic<bool> session{false};
std::atomic<int64_t> session_touch{0};   // the last control call; a session ends 30 s after it
constexpr int64_t kSessionIdleUs = 30000000;
struct Ctl {
    uint8_t n;
    uint8_t data[32];
};
Ctl ctl_in[4];
int ctl_in_count = 0;
Ctl ctl_out;
std::atomic<bool> ctl_out_pending{false};
std::atomic<int> ctl_out_result{0};   // 1 sent, 2 failed
portMUX_TYPE ctl_mux = portMUX_INITIALIZER_UNLOCKED;

// ------------------------------------------------------------ helpers ----

uint32_t Tag(const char* id) {
    uint32_t h = 2166136261u;
    for (const char* p = id; *p; ++p) h = (h ^ static_cast<uint8_t>(*p)) * 16777619u;
    return h ? h : 1;
}

uint8_t Channel() {
    uint8_t primary = 1;
    wifi_second_chan_t second;
    if (esp_wifi_get_channel(&primary, &second) != ESP_OK) return 1;
    return primary;
}

// Without a network the card may move to another channel.
bool CanHop() { return !hw::NetConnected() && !hw::NetApActive(); }

void SetChannel(uint8_t ch) {
    if (!CanHop() || ch < 1 || ch > 13 || ch == Channel()) return;
    esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
}

void LinkKey(const char* card, char* out) { std::snprintf(out, 16, "l%.8s", card); }

bool LoadLink(const char* card, Link* out) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return false;
    char key[16];
    LinkKey(card, key);
    size_t n = sizeof(*out);
    const bool ok = nvs_get_blob(h, key, out, &n) == ESP_OK && n == sizeof(*out);
    nvs_close(h);
    return ok;
}

void SaveLink(const char* card, const Link& link) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    char key[16];
    LinkKey(card, key);
    nvs_set_blob(h, key, &link, sizeof(link));
    nvs_commit(h);
    nvs_close(h);
}

void ForgetLink(const char* card) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    char key[16];
    LinkKey(card, key);
    nvs_erase_key(h, key);
    nvs_commit(h);
    nvs_close(h);
}

// The card id of a contact, "" when it is not one.
bool CardOf(const char* aid, char* card, size_t size) {
    const int i = store::FindContact(aid);
    store::Contact c{};
    if (i < 0 || !store::ContactAt(i, &c) || !c.card[0]) return false;
    std::snprintf(card, size, "%s", c.card);
    return true;
}

void EnsurePeer(const uint8_t mac[6]) {
    if (esp_now_is_peer_exist(mac)) return;
    esp_now_peer_info_t peer{};
    std::memcpy(peer.peer_addr, mac, 6);
    peer.channel = 0;   // the current one
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    if (esp_now_add_peer(&peer) == ESP_ERR_ESPNOW_FULL) {
        // Twenty at most: the oldest unicast peers make room.
        esp_now_peer_info_t p{};
        if (esp_now_fetch_peer(true, &p) == ESP_OK && std::memcmp(p.peer_addr, kBroadcast, 6) != 0) esp_now_del_peer(p.peer_addr);
        esp_now_add_peer(&peer);
    }
    if (std::memcmp(mac, kBroadcast, 6) != 0) {
        // Friends within a room: 12 Mbps OFDM (a 1 KB frame in under 1 ms
        // instead of 8 ms at the default 1 Mbps). Hellos keep the default for range.
        esp_now_rate_config_t rate{};
        rate.phymode = WIFI_PHY_MODE_11G;
        rate.rate = WIFI_PHY_RATE_12M;
        esp_now_set_peer_rate_config(mac, &rate);
    }
}

// Sends one frame; unicast waits for the radio's acknowledgement.
bool Transmit(const uint8_t mac[6], const uint8_t* frame, size_t n) {
    EnsurePeer(mac);
    xSemaphoreTake(sent_signal, 0);
    sent_status = 0;
    if (esp_now_send(mac, frame, n) != ESP_OK) return false;
    if (xSemaphoreTake(sent_signal, pdMS_TO_TICKS(60)) != pdTRUE) return false;
    return sent_status.load() == 1 || std::memcmp(mac, kBroadcast, 6) == 0;
}

void Header(uint8_t* f, uint8_t type) {
    f[0] = 'A';
    f[1] = 'N';
    f[2] = kVersion;
    f[3] = type;
    std::memcpy(f + 4, my_card, 4);
}

// frame = header | nonce | tag | ciphertext; returns the frame length.
size_t Seal(uint8_t* frame, uint8_t type, const uint8_t key[32], const uint8_t* plain, size_t n) {
    Header(frame, type);
    uint8_t* nonce = frame + kHead;
    esp_fill_random(nonce, 24);
    crypto_aead_lock(frame + kSealed, frame + kHead + 24, key, nonce, frame, kHead, plain, n);
    return kSealed + n;
}

bool Open(const uint8_t* frame, size_t n, const uint8_t key[32], uint8_t* plain, size_t* plain_n) {
    if (n < kSealed) return false;
    *plain_n = n - kSealed;
    return crypto_aead_unlock(plain, frame + kHead + 24, key, frame + kHead, frame, kHead, frame + kSealed, *plain_n) == 0;
}

bool SendSealed(const uint8_t mac[6], uint8_t type, const uint8_t key[32], const uint8_t* plain, size_t n) {
    uint8_t* frame = work->seal;
    if (n + kSealed > kMaxFrame) return false;
    const size_t len = Seal(frame, type, key, plain, n);
    return Transmit(mac, frame, len);
}

void Put32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, 4); }
uint32_t Get32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

// --------------------------------------------------------- radio task ----

void OnSent(const esp_now_send_info_t*, esp_now_send_status_t status) {
    sent_status = status == ESP_NOW_SEND_SUCCESS ? 1 : 2;
    if (sent_signal) xSemaphoreGive(sent_signal);
}

void Start();

void StartDeferred(void*, uint32_t) {
    // A peer's frame while a hub cycle holds its TLS buffers: starting now
    // could leave neither enough memory. The peer resends; the next frame
    // after the cycle starts the task.
    if (anode::Busy() && esp_get_free_heap_size() < 24 * 1024) {
        start_pending = false;
        return;
    }
    Start();
}

std::atomic<unsigned> hellos{0}; // calls of passing cards heard, repeats counted once

void OnReceive(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
    if (len < static_cast<int>(kHead) || len > static_cast<int>(kMaxFrame) || data[0] != 'A' || data[1] != 'N' ||
        data[2] != kVersion) {
        return;
    }
    if (data[3] >= 12) {      // not of a tap or a transfer
        if (data[3] == 12) { static int64_t last = 0; const int64_t now = esp_timer_get_time(); if (now - last > 1000000) ++hellos; last = now; }
        passing::Heard(info->src_addr, info->rx_ctrl->rssi, static_cast<uint8_t>(info->rx_ctrl->channel), data, len);
        return;
    }
    ++in_callback;
    if (accepting.load() && rx) {
        auto* item = static_cast<uint8_t*>(std::malloc(sizeof(Meta) + 2 + len));
        if (item) {
            Meta meta{};
            std::memcpy(meta.mac, info->src_addr, 6);
            meta.rssi = static_cast<int8_t>(info->rx_ctrl->rssi);
            meta.channel = static_cast<uint8_t>(info->rx_ctrl->channel);
            const uint16_t n = static_cast<uint16_t>(len);
            std::memcpy(item, &n, 2);
            std::memcpy(item + 2, &meta, sizeof(meta));
            std::memcpy(item + 2 + sizeof(meta), data, len);
            if (xQueueSend(rx, &item, 0) != pdTRUE) std::free(item);
        }
    } else if (!running.load() && data[3] != kHello && !start_pending.exchange(true)) {
        // A friend's frame while the task is stopped: start it; the sender repeats.
        xTimerPendFunctionCall(StartDeferred, nullptr, 0, 0);
    }
    --in_callback;
}

// ----------------------------------------------------------- receiving ----

void Reply(const uint8_t mac[6], const Link& link, uint32_t tag, uint32_t next, uint8_t status) {
    uint8_t p[9];
    Put32(p, tag);
    Put32(p + 4, next);
    p[8] = status;   // 0 continue, 1 done, 2 refused
    SendSealed(mac, kAck, link.key, p, sizeof(p));
}

void FinishIncoming() {
    if (in.file) {
        std::fclose(in.file);
        in.file = nullptr;
        store::Pin(false);
    }
    std::free(in.buffer);
    in.buffer = nullptr;
    in.active = false;
}

void DeliverIncoming() {
    social::Received(in.m);
    done_tags[done_next] = in.tag;
    done_next = (done_next + 1) % 4;
    std::printf("HC nearby received id=%s kind=%u from=%s bytes=%lu\n", in.m.id, static_cast<unsigned>(in.m.kind), in.card,
                static_cast<unsigned long>(in.size));
}

void OnMsg(const Meta& meta, const char* card, const Link& link, const uint8_t* p, size_t n) {
    // kind u8, at u32, voice_ms u16, size u32, id[24], ref[24], text (rest)
    if (n < 1 + 4 + 2 + 4 + 24 + 24) return;
    char id[24];
    std::memcpy(id, p + 11, 24);
    id[23] = '\0';
    const uint32_t tag = Tag(id);
    for (uint32_t t : done_tags) {
        if (t == tag) {
            Reply(meta.mac, link, tag, 0, 1);   // the last acknowledgement was lost
            return;
        }
    }
    if (in.active && in.tag != tag) {
        if (esp_timer_get_time() - in.at < 3000000) {
            Reply(meta.mac, link, tag, 0, 2);   // one transfer at a time
            return;
        }
        char path[48];
        store::VoicePath(in.m.id, path, sizeof(path));
        const bool partial = in.file != nullptr;
        FinishIncoming();
        if (partial) unlink(path);
    }
    if (!in.active) {
        in = Incoming{};
        in.active = true;
        std::snprintf(in.card, sizeof(in.card), "%s", card);
        in.tag = tag;
        store::Message& m = in.m;
        std::snprintf(m.id, sizeof(m.id), "%s", id);
        std::memcpy(m.ref, p + 35, 24);
        m.ref[23] = '\0';
        std::snprintf(m.peer, sizeof(m.peer), "%s", link.aid);
        m.kind = static_cast<store::Kind>(p[0]);
        m.at = Get32(p + 1);
        std::memcpy(&m.voice_ms, p + 5, 2);
        m.dir = store::Dir::kIn;
        m.state = store::State::kReceived;
        const size_t text = std::min(n - 59, sizeof(m.text) - 1);
        std::memcpy(m.text, p + 59, text);
        m.text[text] = '\0';
        in.size = Get32(p + 7);
        if (in.size) {
            char path[48];
            store::VoicePath(m.id, path, sizeof(path));
            store::Pin(true);
            in.file = std::fopen(path, "wb");
            in.buffer = static_cast<char*>(std::malloc(4096));
            if (in.file && in.buffer) setvbuf(in.file, in.buffer, _IOFBF, 4096);
            if (!in.file) {
                store::Pin(false);
                in.active = false;
                Reply(meta.mac, link, tag, 0, 2);
                return;
            }
        }
    }
    in.at = esp_timer_get_time();
    if (in.size == 0) {
        DeliverIncoming();
        FinishIncoming();
        Reply(meta.mac, link, tag, 0, 1);
        return;
    }
    Reply(meta.mac, link, tag, in.next, 0);
}

void OnData(const Meta& meta, const Link& link, const uint8_t* p, size_t n) {
    if (n < 8) return;
    const uint32_t tag = Get32(p), offset = Get32(p + 4);
    if (!in.active || in.tag != tag) {
        for (uint32_t t : done_tags) {
            if (t == tag) {
                Reply(meta.mac, link, tag, 0, 1);
                return;
            }
        }
        Reply(meta.mac, link, tag, 0, 2);
        return;
    }
    in.at = esp_timer_get_time();
    const size_t bytes = n - 8;
    if (offset > in.next) {
        Reply(meta.mac, link, tag, in.next, 3);   // a piece went missing: from here again
        return;
    }
    if (offset == in.next && in.next + bytes <= in.size) {
        if (std::fwrite(p + 8, 1, bytes, in.file) != bytes) {
            Reply(meta.mac, link, tag, in.next, 2);
            FinishIncoming();
            return;
        }
        in.next += bytes;
    }
    if (in.next >= in.size) {
        FinishIncoming();
        DeliverIncoming();
        Reply(meta.mac, link, tag, in.next, 1);
        return;
    }
    Reply(meta.mac, link, tag, in.next, 0);
}

// ----------------------------------------------------------------- tap ----

void DeriveKey(const Candidate& c, uint8_t key[32], int* code) {
    uint8_t shared[32];
    crypto_x25519(shared, tap.sk, c.pub);
    // key = BLAKE2b(context, shared | lower key | higher key)
    uint8_t msg[96];
    std::memcpy(msg, shared, 32);
    const bool mine_first = std::memcmp(tap.pub, c.pub, 32) < 0;
    std::memcpy(msg + 32, mine_first ? tap.pub : c.pub, 32);
    std::memcpy(msg + 64, mine_first ? c.pub : tap.pub, 32);
    static constexpr char kContext[] = "anet-card nearby link 1";
    crypto_blake2b_keyed(key, 32, reinterpret_cast<const uint8_t*>(kContext), sizeof(kContext) - 1, msg, sizeof(msg));
    uint8_t c4[8];
    static constexpr char kCode[] = "anet-card nearby code 1";
    crypto_blake2b_keyed(c4, sizeof(c4), reinterpret_cast<const uint8_t*>(kCode), sizeof(kCode) - 1, msg, sizeof(msg));
    *code = static_cast<int>(Get32(c4) % 10000u);
    crypto_wipe(shared, sizeof(shared));
    crypto_wipe(msg, sizeof(msg));
}

void OnHello(const Meta& meta, const uint8_t* f, size_t n) {
    if (!tap.active.load() || n < kHead + 32 + 2 + 4 + 1) return;
    const int64_t now = esp_timer_get_time();
    char card[8] = "";
    std::memcpy(card, f + 4, 4);
    Candidate* c = nullptr;
    for (Candidate& p : tap.peers) {
        if (p.used && std::memcmp(p.mac, meta.mac, 6) == 0) c = &p;
    }
    if (!c) {
        for (Candidate& p : tap.peers) {
            if (!p.used || now - p.seen > 3000000) {
                p = Candidate{};
                p.used = true;
                std::memcpy(p.mac, meta.mac, 6);
                c = &p;
                break;
            }
        }
    }
    if (!c) return;
    const uint32_t session = Get32(f + kHead + 34);
    if (c->session != session) {
        // A new hello session (the other card restarted): forget what was agreed.
        if (tap.chosen == static_cast<int>(c - tap.peers)) {
            tap.chosen = -1;
            tap.have_theirs = false;
            tap.they_have_mine = false;
        }
        c->session = session;
        c->touch_since = 0;
        c->rssi = meta.rssi;
    }
    std::snprintf(c->card, sizeof(c->card), "%s", card);
    std::memcpy(c->pub, f + kHead, 32);
    c->mode = f[kHead + 38];
    ++c->hellos;
    c->rssi = 0.7f * c->rssi + 0.3f * meta.rssi;
    c->seen = now;
    c->channel = meta.channel;
    uint16_t ago;
    std::memcpy(&ago, f + kHead + 32, 2);
    if (ago != 0xffff) c->bump_at = now - static_cast<int64_t>(ago) * 1000;
    if (c->rssi >= kTouchRssi) {
        if (!c->touch_since) c->touch_since = now;
    } else {
        c->touch_since = 0;
    }
}

void SendIntro(const Candidate& c) {
    // got (u8) | the identity line
    uint8_t p[1 + 176];
    p[0] = tap.have_theirs ? 1 : 0;
    const size_t n = std::min(std::strlen(tap.mine), sizeof(p) - 1);
    std::memcpy(p + 1, tap.mine, n);
    SendSealed(c.mac, kIntro, tap.key, p, 1 + n);
}

void OnIntro(const Meta& meta, const uint8_t* f, size_t n) {
    if (!tap.active.load()) return;
    if (tap.chosen < 0) {
        // The other card saw the tap first: follow it when its hellos are strong here too.
        for (int i = 0; i < 4; ++i) {
            Candidate& c = tap.peers[i];
            if (c.used && std::memcmp(c.mac, meta.mac, 6) == 0 && c.mode == (tap.pairing ? 1 : 0) &&
                c.rssi >= (tap.pairing ? kPairRssi : kBumpRssi)) {
                tap.chosen = i;
                DeriveKey(c, tap.key, &tap.result.code);
                std::printf("HC nearby tap card=%s rssi=%.0f channel=%u (followed)\n", c.card, c.rssi, c.channel);
            }
        }
        if (tap.chosen < 0) return;
    }
    Candidate& c = tap.peers[tap.chosen];
    if (std::memcmp(c.mac, meta.mac, 6) != 0) return;
    uint8_t* p = work->open;
    size_t pn = 0;
    if (!Open(f, n, tap.key, p, &pn) || pn < 1) return;
    if (p[0]) tap.they_have_mine = true;
    if (!tap.have_theirs) {
        const size_t len = std::min(pn - 1, sizeof(tap.result.line) - 1);
        std::memcpy(tap.result.line, p + 1, len);
        tap.result.line[len] = '\0';
        std::snprintf(tap.result.card, sizeof(tap.result.card), "%s", c.card);
        tap.have_theirs = true;
        tap.done_at = esp_timer_get_time();
    }
    if (!p[0]) SendIntro(c);   // they still need ours
}

bool Tapped(const Candidate& c, int64_t now) {
    if (now - c.seen > 600000) return false;
    if (c.mode != (tap.pairing ? 1 : 0)) return false;   // the other card does something else
    if (tap.pairing) return c.hellos >= 3 && c.rssi >= kPairRssi;
    if (c.touch_since && now - c.touch_since >= kTouchHoldUs) return true;
    return tap.bump_at && c.bump_at && now - tap.bump_at < kBumpFreshUs && now - c.bump_at < kBumpFreshUs &&
           std::llabs(tap.bump_at - c.bump_at) <= kBumpMatchUs && c.rssi >= kBumpRssi;
}

void TapStep(int64_t now) {
    // Bumps: the change of acceleration between 10 ms samples.
    float a[3];
    if (!tap.pairing && hw::ImuReadAccel(&a[0], &a[1], &a[2]) == ESP_OK) {
        if (tap.have_a) {
            const float dx = a[0] - tap.last_a[0], dy = a[1] - tap.last_a[1], dz = a[2] - tap.last_a[2];
            if (std::sqrt(dx * dx + dy * dy + dz * dz) > kBumpJerkG && now - tap.bump_at > 300000) {
                tap.bump_at = now;
                std::printf("HC nearby bump\n");
            }
        }
        std::memcpy(tap.last_a, a, sizeof(a));
        tap.have_a = true;
    }
    if (forced_bump.exchange(false)) tap.bump_at = now;

    // Without a network: half the time on channel 1, otherwise across all
    // channels, so two cards without Wi-Fi meet at once and a card on Wi-Fi
    // is found within a few seconds.
    if (tap.chosen < 0 && CanHop() && now >= tap.next_hop) {
        tap.next_hop = now + 120000;
        ++tap.hop;
        SetChannel(tap.hop % 2 ? 1 : static_cast<uint8_t>(2 + (tap.hop / 2) % 12));
    }
    if (now >= tap.next_hello) {
        tap.next_hello = now + 100000;
        uint8_t f[kHead + 32 + 2 + 4 + 1];
        Header(f, kHello);
        std::memcpy(f + kHead, tap.pub, 32);
        const int64_t ago = tap.bump_at ? (now - tap.bump_at) / 1000 : 0xffff;
        const uint16_t a16 = static_cast<uint16_t>(std::min<int64_t>(ago, 0xfffe));
        const uint16_t none = 0xffff;
        std::memcpy(f + kHead + 32, tap.bump_at ? &a16 : &none, 2);
        Put32(f + kHead + 34, tap.session);
        f[kHead + 38] = tap.pairing ? 1 : 0;
        Transmit(kBroadcast, f, sizeof(f));
    }

    if (tap.chosen < 0) {
        int best = -1;
        for (int i = 0; i < 4; ++i) {
            const Candidate& c = tap.peers[i];
            if (!c.used || !Tapped(c, now)) continue;
            if (best < 0 || c.rssi > tap.peers[best].rssi) best = i;
        }
        if (best >= 0) {
            Candidate& c = tap.peers[best];
            tap.chosen = best;
            DeriveKey(c, tap.key, &tap.result.code);
            SetChannel(c.channel);
            std::printf("HC nearby tap card=%s rssi=%.0f channel=%u\n", c.card, c.rssi, c.channel);
        }
    }
    if (tap.chosen >= 0 && !tap.finished.load()) {
        Candidate& c = tap.peers[tap.chosen];
        if (!tap.they_have_mine && now >= tap.next_intro) {
            tap.next_intro = now + 150000;
            SendIntro(c);
        }
        // Done when both have the other's line (or ours went out a second ago).
        if (tap.have_theirs && (tap.they_have_mine || now - tap.done_at > 1000000)) {
            std::memcpy(tap.link.mac, c.mac, 6);
            std::memcpy(tap.link.key, tap.key, 32);
            tap.link.channel = c.channel;
            std::snprintf(tap.link_card, sizeof(tap.link_card), "%s", c.card);
            tap.finished = true;
        }
    }
}

// ------------------------------------------------------------- dispatch ----

void Dispatch(const uint8_t* buf, size_t n) {
    if (n < sizeof(Meta) + kHead) return;
    Meta meta;
    std::memcpy(&meta, buf, sizeof(meta));
    const uint8_t* f = buf + sizeof(meta);
    n -= sizeof(meta);
    last_activity = esp_timer_get_time();
    const uint8_t type = f[3];
    if (type == kHello) {
        OnHello(meta, f, n);
        return;
    }
    if (type == kIntro) {
        OnIntro(meta, f, n);
        return;
    }
    if (type == kCtl) {
        if (!session.load() || std::memcmp(meta.mac, tap.link.mac, 6) != 0) return;
        uint8_t* p = work->open;
        size_t pn = 0;
        if (!Open(f, n, tap.link.key, p, &pn) || pn > sizeof(Ctl::data)) return;
        portENTER_CRITICAL(&ctl_mux);
        if (ctl_in_count < 4) {
            ctl_in[ctl_in_count].n = static_cast<uint8_t>(pn);
            std::memcpy(ctl_in[ctl_in_count].data, p, pn);
            ++ctl_in_count;
        }
        portEXIT_CRITICAL(&ctl_mux);
        return;
    }
    char card[8] = "";
    std::memcpy(card, f + 4, 4);
    Link link{};
    if (!LoadLink(card, &link) || std::memcmp(link.mac, meta.mac, 6) != 0) return;   // not a friend of this card
    uint8_t* p = work->open;
    size_t pn = 0;
    if (!Open(f, n, link.key, p, &pn)) return;
    if (link.channel != meta.channel) {
        link.channel = meta.channel;
        SaveLink(card, link);
    }
    switch (type) {
        case kPing: SendSealed(meta.mac, kPong, link.key, nullptr, 0); break;
        case kPong: pong_seen = true; break;
        case kMsg: OnMsg(meta, card, link, p, pn); break;
        case kData: OnData(meta, link, p, pn); break;
        case kAck:
            if (pn >= 9 && Get32(p) == ack_tag.load()) {
                ack_next = Get32(p + 4);
                ack_done = p[8] == 1;
                if (p[8] == 2) ack_next = 0xffffffffu;   // refused
                if (p[8] == 3) ack_gap = true;
                ack_seen = true;
            }
            break;
        default: break;
    }
}

// Handles incoming frames for up to `ms`; returns after the first one.
void Pump(uint32_t ms) {
    uint8_t* item = nullptr;
    if (xQueueReceive(rx, &item, pdMS_TO_TICKS(ms)) != pdTRUE || !item) return;
    uint16_t n;
    std::memcpy(&n, item, 2);
    Dispatch(item + 2, sizeof(Meta) + n);
    std::free(item);
}

template <typename F>
bool WaitFor(F done, uint32_t ms) {
    const int64_t until = esp_timer_get_time() + static_cast<int64_t>(ms) * 1000;
    while (!done()) {
        const int64_t left = until - esp_timer_get_time();
        if (left <= 0) return false;
        Pump(static_cast<uint32_t>(std::max<int64_t>(1, std::min<int64_t>(left / 1000, 20))));
    }
    return true;
}

// ------------------------------------------------------------- sending ----

// Finds the friend: on the current channel, and without a network on its
// last channel and then on every channel.
bool Reach(const char* card, Link& link) {
    const auto ping = [&](int ms) {
        const int64_t until = esp_timer_get_time() + ms * 1000LL;
        do {
            pong_seen = false;
            // Without the radio's acknowledgement nobody listened: ask again at once, or the short window of a dark card passes between two questions.
            if (!SendSealed(link.mac, kPing, link.key, nullptr, 0)) { vTaskDelay(1); continue; }
            if (WaitFor([] { return pong_seen.load(); }, 40)) return true;
        } while (esp_timer_get_time() < until);
        return false;
    };
    // A dark friend listens for kListenMs in every kListenEveryMs only.
    if (CanHop()) SetChannel(link.channel);
    if (ping(2 * kListenEveryMs + 200)) return true;
    if (!CanHop()) return false;
    for (int round = 0; round < 2; ++round) {
        for (uint8_t ch = 1; ch <= 13; ++ch) {
            if (ch == link.channel && round == 0) continue;
            SetChannel(ch);
            if (ping(80)) {
                link.channel = ch;
                SaveLink(card, link);
                return true;
            }
        }
    }
    SetChannel(link.channel);
    return false;
}

bool SendOne(const store::Message& m) {
    char card[8];
    Link link{};
    if (!CardOf(m.peer, card, sizeof(card)) || !LoadLink(card, &link)) return false;
    const int64_t t0 = esp_timer_get_time();
    if (!Reach(card, link)) {
        std::printf("HC nearby unreachable card=%s channel=%u\n", card, link.channel);
        return false;
    }
    char path[48] = "";
    uint32_t size = 0;
    FILE* f = nullptr;
    if (m.kind == store::Kind::kVoice) {
        store::VoicePath(m.id, path, sizeof(path));
        store::Pin(true);
        f = std::fopen(path, "rb");
        if (f) {
            std::fseek(f, 0, SEEK_END);
            size = static_cast<uint32_t>(std::ftell(f));
        } else {
            store::Pin(false);
        }
    }
    auto done = [&](bool ok) {
        if (f) {
            std::fclose(f);
            store::Pin(false);
        }
        return ok;
    };
    // The message.
    uint8_t* p = work->out;
    p[0] = static_cast<uint8_t>(m.kind);
    Put32(p + 1, m.at);
    std::memcpy(p + 5, &m.voice_ms, 2);
    Put32(p + 7, size);
    std::memset(p + 11, 0, 48);
    std::memcpy(p + 11, m.id, std::min(std::strlen(m.id), size_t{23}));
    std::memcpy(p + 35, m.ref, std::min(std::strlen(m.ref), size_t{23}));
    const size_t text = std::strlen(m.text);
    std::memcpy(p + 59, m.text, text);
    const uint32_t tag = Tag(m.id);
    ack_tag = tag;
    ack_gap = false;
    bool got = false;
    for (int i = 0; i < 6 && !got; ++i) {
        ack_seen = false;
        ack_done = false;
        SendSealed(link.mac, kMsg, link.key, p, 59 + text);
        got = WaitFor([] { return ack_seen.load(); }, 250);
    }
    if (!got || ack_next.load() == 0xffffffffu) return done(false);
    // The voice clip: up to kWindow pieces in flight; the friend acknowledges
    // each with the next offset it needs and reports a gap, which resends
    // from there.
    uint32_t next_send = ack_next.load(), acked = ack_next.load();
    int stalls = 0;
    while (!ack_done.load()) {
        if (acked == 0xffffffffu || acked > size || stalls > 8 || !f) return done(false);
        while (next_send < size && next_send - acked < kWindow * kChunk) {
            Put32(p, tag);
            Put32(p + 4, next_send);
            std::fseek(f, next_send, SEEK_SET);
            const size_t n = std::fread(p + 8, 1, std::min<size_t>(kChunk, size - next_send), f);
            if (!n) return done(false);
            SendSealed(link.mac, kData, link.key, p, 8 + n);
            next_send += n;
        }
        ack_seen = false;
        if (!WaitFor([] { return ack_seen.load(); }, 250)) {
            ++stalls;
            next_send = acked;   // nothing came back: the window again
            continue;
        }
        const uint32_t next = ack_next.load();
        if (next == 0xffffffffu) return done(false);
        if (next > acked) {
            acked = next;
            stalls = 0;
        }
        if (ack_gap.exchange(false)) next_send = acked;
    }
    social::Receipt(m.peer, m.id, store::State::kDelivered);
    std::printf("HC nearby sent id=%s kind=%u card=%s bytes=%lu ms=%lld channel=%u\n", m.id, static_cast<unsigned>(m.kind),
                card, static_cast<unsigned long>(size), (esp_timer_get_time() - t0) / 1000, Channel());
    return done(true);
}

void Claim(const char* id, bool on) {
    xSemaphoreTake(outbox_lock, portMAX_DELAY);
    for (auto& c : claimed) {
        if (on && !c[0]) {
            std::snprintf(c, sizeof(c), "%s", id);
            break;
        }
        if (!on && std::strcmp(c, id) == 0) c[0] = '\0';
    }
    xSemaphoreGive(outbox_lock);
}

void Task(void*) {
    esp_pm_lock_acquire(awake);
    voice::UpdateWifiPower();
    last_activity = esp_timer_get_time();
    while (true) {
        const int64_t now = esp_timer_get_time();
        if (tap.active.load()) {
            TapStep(now);
            Pump(10);
            last_activity = now;
            continue;
        }
        if (session.load() && now - session_touch.load() > kSessionIdleUs) {
            session = false;   // the page that wanted it has gone
            std::printf("HC nearby session expired\n");
        }
        if (session.load()) {
            if (ctl_out_pending.load()) {
                bool ok = false;
                for (int i = 0; i < 3 && !ok; ++i) ok = SendSealed(tap.link.mac, kCtl, tap.link.key, ctl_out.data, ctl_out.n);
                ctl_out_result = ok ? 1 : 2;
                ctl_out_pending = false;
            }
            Pump(10);
            last_activity = now;
            continue;
        }
        store::Message m{};
        bool have = false;
        xSemaphoreTake(outbox_lock, portMAX_DELAY);
        if (outbox_count.load() > 0) {
            m = outbox[0];
            std::memmove(outbox, outbox + 1, sizeof(outbox[0]) * (kOutbox - 1));
            --outbox_count;
            have = true;
        }
        xSemaphoreGive(outbox_lock);
        if (have) {
            const bool ok = SendOne(m);
            Claim(m.id, false);
            if (!ok) anode::Kick();   // the relay takes it
            last_activity = esp_timer_get_time();
            continue;
        }
        if (in.active && now - in.at > 5000000) {
            char path[48];
            store::VoicePath(in.m.id, path, sizeof(path));
            FinishIncoming();
            unlink(path);
            std::printf("HC nearby transfer abandoned\n");
        }
        if (!in.active && now - last_activity > kIdleExitUs) break;
        Pump(50);
    }
    // Stop: no callback is inside the buffer when it goes.
    accepting = false;
    while (in_callback.load()) vTaskDelay(1);
    for (uint8_t* item = nullptr; xQueueReceive(rx, &item, 0) == pdTRUE;) std::free(item);
    vQueueDelete(rx);
    rx = nullptr;
    delete work;
    work = nullptr;
    running = false;
    Listen(power::ScreenOn());
    voice::UpdateWifiPower();
    esp_pm_lock_release(awake);
    vTaskDelete(nullptr);
}

void Start() {
    start_pending = false;
    if (!ready || running.exchange(true)) return;
    rx = xQueueCreate(8, sizeof(uint8_t*));
    work = new (std::nothrow) Work;
    if (!rx || !work || xTaskCreate(Task, "nearby", 4096, nullptr, 4, nullptr) != pdPASS) {
        if (rx) vQueueDelete(rx);
        rx = nullptr;
        delete work;
        work = nullptr;
        running = false;
        std::printf("HC nearby no memory\n");
        return;
    }
    accepting = true;
    nearby::Listen(true);
}

}  // namespace

namespace {
uint16_t dark_every = kListenEveryMs, dark_window = kListenMs;      // a bench image can try others
}  // namespace

void Listen(bool on) {
    if (!ready || passing::On()) return;                             // that one keeps the same windows, with the screen on as well
    const bool all = on || running.load();
    esp_wifi_connectionless_module_set_wake_interval(all ? 0 : dark_every);
    esp_now_set_wake_window(all ? 65535 : dark_window);
}

void Init() {
    if (ready) return;
    sent_signal = xSemaphoreCreateBinary();
    outbox_lock = xSemaphoreCreateMutex();
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "nearby", &awake);
    if (esp_now_init() != ESP_OK) {
        std::printf("HC nearby init failed\n");
        return;
    }
    esp_now_register_send_cb(OnSent);
    esp_now_register_recv_cb(OnReceive);
    std::snprintf(my_card, sizeof(my_card), "%.4s", app::DeviceId());
    uint32_t version = 0;
    esp_now_get_version(&version);
    ready = true;
    std::printf("HC nearby ready card=%s espnow_v=%lu heap_free=%lu\n", my_card, static_cast<unsigned long>(version),
                static_cast<unsigned long>(esp_get_free_heap_size()));
}

namespace {
esp_err_t RunExchange(const char* mine, Exchange* out, uint32_t timeout_ms, const std::atomic_bool& cancel, bool pairing) {
    if (!ready) return ESP_ERR_INVALID_STATE;
    // A hub cycle already under way peaks near 30 KB; the radio task and the
    // pairing steps need about 20 KB more. Let it finish first (it does not
    // start another while Busy() is true).
    exchange_waiting = true;   // and no new cycle starts meanwhile
    const int64_t wait_until = esp_timer_get_time() + 15000000;
    while (anode::Busy() && !cancel.load() && esp_timer_get_time() < wait_until) vTaskDelay(pdMS_TO_TICKS(100));

    session = false;
    tap.pairing = pairing;
    tap.mine = mine;
    for (Candidate& c : tap.peers) c = Candidate{};
    tap.chosen = -1;
    tap.have_theirs = false;
    tap.they_have_mine = false;
    tap.finished = false;
    tap.next_hello = tap.next_hop = tap.next_intro = 0;
    tap.bump_at = 0;
    tap.have_a = false;
    tap.result = Exchange{};
    esp_fill_random(tap.sk, 32);
    crypto_x25519_public_key(tap.pub, tap.sk);
    tap.session = esp_random();
    tap.active = true;
    Start();
    exchange_waiting = false;
    voice::UpdateWifiPower();
    const int64_t until = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    while (!tap.finished.load() && !cancel.load() && esp_timer_get_time() < until) vTaskDelay(pdMS_TO_TICKS(50));
    // The other card may still want our line: answer for a moment longer.
    if (tap.finished.load()) {
        const int64_t linger = esp_timer_get_time() + 800000;
        while (!tap.they_have_mine && !cancel.load() && esp_timer_get_time() < linger) vTaskDelay(pdMS_TO_TICKS(50));
    }
    tap.active = false;
    crypto_wipe(tap.sk, sizeof(tap.sk));
    voice::UpdateWifiPower();
    if (tap.finished.load()) {
        *out = tap.result;
        // Control messages follow (the pairing sequence, the sound check).
        portENTER_CRITICAL(&ctl_mux);
        ctl_in_count = 0;
        portEXIT_CRITICAL(&ctl_mux);
        session_touch = esp_timer_get_time();
        session = true;
        Start();
        return ESP_OK;
    }
    return cancel.load() ? ESP_ERR_INVALID_STATE : ESP_ERR_TIMEOUT;
}
}  // namespace

esp_err_t TapExchange(const char* mine, Exchange* out, uint32_t timeout_ms, const std::atomic_bool& cancel) {
    return RunExchange(mine, out, timeout_ms, cancel, false);
}

esp_err_t PairExchange(const char* mine, Exchange* out, uint32_t timeout_ms, const std::atomic_bool& cancel) {
    return RunExchange(mine, out, timeout_ms, cancel, true);
}

bool SendControl(const uint8_t* data, size_t n) {
    if (!session.load() || n > sizeof(Ctl::data)) return false;
    session_touch = esp_timer_get_time();
    while (ctl_out_pending.load()) vTaskDelay(pdMS_TO_TICKS(5));
    ctl_out.n = static_cast<uint8_t>(n);
    std::memcpy(ctl_out.data, data, n);
    ctl_out_result = 0;
    ctl_out_pending = true;
    Start();
    for (int i = 0; i < 100 && ctl_out_pending.load(); ++i) vTaskDelay(pdMS_TO_TICKS(5));
    return ctl_out_result.load() == 1;
}

int ReceiveControl(uint8_t* out, size_t cap, uint32_t timeout_ms) {
    const int64_t until = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    session_touch = esp_timer_get_time();
    while (session.load()) {
        int n = -1;
        portENTER_CRITICAL(&ctl_mux);
        if (ctl_in_count > 0) {
            n = std::min<int>(ctl_in[0].n, static_cast<int>(cap));
            std::memcpy(out, ctl_in[0].data, n);
            std::memmove(ctl_in, ctl_in + 1, sizeof(Ctl) * (ctl_in_count - 1));
            --ctl_in_count;
        }
        portEXIT_CRITICAL(&ctl_mux);
        if (n >= 0) return n;
        if (esp_timer_get_time() >= until) return -1;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return -1;
}

void EndSession() { session = false; }

void Proof(const char* label, uint8_t* out, size_t n) {
    crypto_blake2b_keyed(out, n, tap.link.key, 32, reinterpret_cast<const uint8_t*>(label), std::strlen(label));
}

const char* PeerCard() { return tap.link_card; }

bool IsLeader() { return std::strcmp(my_card, tap.link_card) < 0; }

bool SoundCheck(const std::atomic_bool& cancel) {
    if (!tap.link_card[0]) return false;
    auto proof = [](const char* player, uint8_t out[4]) {
        char msg[16];
        const int n = std::snprintf(msg, sizeof(msg), "sound %.4s", player);
        crypto_blake2b_keyed(out, 4, tap.link.key, 32, reinterpret_cast<const uint8_t*>(msg), n);
    };
    uint8_t mine[4], theirs[4], heard[ultra::kMaxBytes];
    proof(my_card, mine);
    proof(tap.link_card, theirs);
    // The two cards finish the exchange up to a few seconds apart, so the
    // turns are agreed over the radio: the first card asks, the other
    // answers once it is listening, and each reports what it heard.
    enum : uint8_t { kGo = 0x51, kReady = 0x52, kHeard = 0x53 };
    auto send = [](uint8_t type, uint8_t arg) {
        const uint8_t m[2] = {type, arg};
        return SendControl(m, sizeof(m));
    };
    auto expect = [&cancel](uint8_t type, uint32_t ms, uint8_t* arg) {
        const int64_t until = esp_timer_get_time() + static_cast<int64_t>(ms) * 1000;
        while (!cancel.load() && esp_timer_get_time() < until) {
            uint8_t m[4];
            const int n = ReceiveControl(m, sizeof(m), 100);
            if (n >= 1 && m[0] == type) {
                if (arg) *arg = n >= 2 ? m[1] : 0;
                return true;
            }
        }
        return false;
    };
    auto listen = [&](uint32_t ms) {
        return !cancel.load() && ultra::Receive(heard, sizeof(heard), ms, &cancel) == 4 &&
               std::memcmp(heard, theirs, 4) == 0;
    };
    const bool first = std::strcmp(my_card, tap.link_card) < 0;
    bool heard_them = false;
    uint8_t they_heard = 0xff;   // unknown
    const int64_t t0 = esp_timer_get_time();
    if (first) {
        bool ready = false;
        for (int i = 0; i < 4 && !ready && !cancel.load(); ++i) {
            send(kGo, 0);
            ready = expect(kReady, 1500, nullptr);
        }
        if (ready) {
            vTaskDelay(pdMS_TO_TICKS(300));
            ultra::Send(mine, sizeof(mine));
            heard_them = listen(4000);
            send(kHeard, heard_them);
            expect(kHeard, 2000, &they_heard);
        }
    } else if (expect(kGo, 8000, nullptr)) {
        send(kReady, 0);
        heard_them = listen(3000);
        vTaskDelay(pdMS_TO_TICKS(300));
        if (!cancel.load()) ultra::Send(mine, sizeof(mine));
        expect(kHeard, 6000, &they_heard);
        send(kHeard, heard_them);
    }
    EndSession();
    hw::AudioSetRate(16000);
    hw::AudioPower(false);
    // Either direction proves it: only a card holding the agreed key, within
    // earshot, can play the proof.
    const bool ok = heard_them || they_heard == 1;
    std::printf("HC nearby sound check card=%s heard=%d they_heard=%d first=%d ms=%lld\n", tap.link_card, heard_them,
                they_heard == 0xff ? -1 : they_heard, first, (esp_timer_get_time() - t0) / 1000);
    return ok;
}

void KeepLink(const char* card, const char* aid) {
    if (!tap.link_card[0] || std::strcmp(card, tap.link_card) != 0) return;
    std::snprintf(tap.link.aid, sizeof(tap.link.aid), "%s", aid);
    SaveLink(card, tap.link);
    crypto_wipe(&tap.link, sizeof(tap.link));
    tap.link_card[0] = '\0';
    std::printf("HC nearby link kept card=%s\n", card);
}

bool HasLink(const char* aid) {
    char card[8];
    Link link{};
    return CardOf(aid, card, sizeof(card)) && LoadLink(card, &link);
}

bool Offer(const store::Message& m) {
    if (!ready || !HasLink(m.peer)) return false;
    xSemaphoreTake(outbox_lock, portMAX_DELAY);
    const bool room = outbox_count.load() < kOutbox;
    if (room) {
        outbox[outbox_count.load()] = m;
        ++outbox_count;
    }
    xSemaphoreGive(outbox_lock);
    if (!room) return false;
    Claim(m.id, true);
    Start();
    return true;
}

bool Claimed(const char* id) {
    if (!outbox_lock) return false;
    xSemaphoreTake(outbox_lock, portMAX_DELAY);
    bool found = false;
    for (const auto& c : claimed) found |= c[0] && std::strcmp(c, id) == 0;
    xSemaphoreGive(outbox_lock);
    return found;
}

bool Busy() { return running.load() || exchange_waiting.load(); }

bool RadioFree() { return ready && !running.load(); }

void StoreLink(const char* card, const uint8_t mac[6], const uint8_t key[32], uint8_t channel, const char* aid) {
    Link link{};
    std::memcpy(link.mac, mac, 6);
    std::memcpy(link.key, key, 32);
    link.channel = channel;
    std::snprintf(link.aid, sizeof(link.aid), "%s", aid);
    SaveLink(card, link);
    crypto_wipe(&link, sizeof(link));
}

void Console(const char* args) {
    char sub[12] = "", arg[16] = "";
    std::sscanf(args ? args : "", "%11s %15s", sub, arg);
    if (std::strcmp(sub, "bump") == 0) {
        forced_bump = true;
        std::printf("HC nearby bump forced\n");
        return;
    }
    if (std::strcmp(sub, "forget") == 0 && arg[0]) {
        ForgetLink(arg);
        std::printf("HC nearby forgot card=%s\n", arg);
        return;
    }
#ifdef ANET_TEST_BUILD
    if (std::strcmp(sub, "window") == 0) {
        int every = 0, window = 0;
        if (std::sscanf(arg, "%d,%d", &every, &window) == 2) { dark_every = every; dark_window = window; hellos = 0; Listen(power::ScreenOn()); }
        std::printf("HC nearby window every=%u ms=%u hellos=%u\n", dark_every, dark_window, hellos.load());
        return;
    }
#endif
    std::printf("HC nearby ready=%d card=%s running=%d tap=%d channel=%u connected=%d outbox=%d receiving=%d\n", ready, my_card,
                running.load(), tap.active.load(), Channel(), hw::NetConnected(), outbox_count.load(), in.active);
    for (int i = 0; i < store::ContactCount(); ++i) {
        store::Contact c{};
        Link link{};
        if (store::ContactAt(i, &c) && LoadLink(c.card, &link)) {
            std::printf("HC nearby link card=%s name=%s channel=%u mac=%02x:%02x:%02x:%02x:%02x:%02x\n", c.card, c.name, link.channel,
                        link.mac[0], link.mac[1], link.mac[2], link.mac[3], link.mac[4], link.mac[5]);
        }
    }
    for (const Candidate& c : tap.peers) {
        if (c.used) std::printf("HC nearby seen card=%s rssi=%.0f channel=%u\n", c.card, c.rssi, c.channel);
    }
}

}  // namespace nearby
