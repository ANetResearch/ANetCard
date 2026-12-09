// Wake on the local network; see wake.h.
#include "wake.h"

#include <atomic>
#include <cstdio>
#include <cstring>

#include <esp_netif.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <lwip/inet.h>
#include <lwip/pbuf.h>
#include <lwip/tcpip.h>
#include <lwip/udp.h>

#include "anet.h"
#include "anode.h"
#include "app.h"
#include "ui.h"

namespace wake {
namespace {

constexpr int64_t kMinGapUs = 2 * 1000000LL;
constexpr int kHurryS = 30;   // a few quick polls, in case the message reaches the hub a moment later
constexpr int kSeen = 8;
constexpr size_t kMaxDatagram = 160;

std::atomic<uint32_t> accepted{0}, refused{0};
char seen[kSeen][65];
int seen_next = 0;
int64_t last_us = -kMinGapUs;

// One datagram waits for the UI task (the network thread's stack is small).
portMUX_TYPE slot_lock = portMUX_INITIALIZER_UNLOCKED;
char slot[kMaxDatagram];
uint32_t slot_from = 0;
bool slot_full = false;

bool Seen(const char* nonce) {
    for (const auto& s : seen) {
        if (std::strcmp(s, nonce) == 0) return true;
    }
    std::snprintf(seen[seen_next], sizeof(seen[0]), "%s", nonce);
    seen_next = (seen_next + 1) % kSeen;
    return false;
}

bool IsHex(const char* s, size_t min, size_t max) {
    const size_t n = std::strlen(s);
    if (n < min || n > max) return false;
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

// Checks one datagram; returns the reason it was refused, "" for a repeat of
// one already taken (the gateway sends each nudge twice), or nullptr.
const char* Check(char* text) {
    char* save = nullptr;
    const char* magic = strtok_r(text, " \r\n", &save);
    const char* verb = strtok_r(nullptr, " \r\n", &save);
    const char* card = strtok_r(nullptr, " \r\n", &save);
    const char* ts = strtok_r(nullptr, " \r\n", &save);
    const char* nonce = strtok_r(nullptr, " \r\n", &save);
    const char* mac = strtok_r(nullptr, " \r\n", &save);
    if (!magic || !verb || !card || !ts || !nonce || !mac) return "format";
    if (std::strcmp(magic, "ANET1") != 0 || std::strcmp(verb, "NUDGE") != 0) return "format";
    if (strcasecmp(card, app::DeviceId()) != 0) return "card";
    if (!IsHex(nonce, 16, 64) || !IsHex(mac, 64, 64)) return "format";
    const char* why = anet::VerifyNudge(card, ts, nonce, mac);
    if (why) return why;
    if (Seen(nonce)) return "";
    const int64_t now = esp_timer_get_time();
    if (now - last_us < kMinGapUs) return "rate";
    last_us = now;
    return nullptr;
}

// lwIP's thread: copy, hand over, return.
void OnDatagram(void*, udp_pcb*, pbuf* p, const ip_addr_t* addr, u16_t) {
    char buf[kMaxDatagram];
    const u16_t n = pbuf_copy_partial(p, buf, sizeof(buf) - 1, 0);
    pbuf_free(p);
    if (n < 16) return;
    buf[n] = '\0';
    bool post = false;
    taskENTER_CRITICAL(&slot_lock);
    if (!slot_full) {
        std::memcpy(slot, buf, n + 1);
        slot_from = addr && IP_IS_V4(addr) ? ip4_addr_get_u32(ip_2_ip4(addr)) : 0;
        slot_full = true;
        post = true;
    }
    taskEXIT_CRITICAL(&slot_lock);
    if (post) {
        ui::PostCommand("wake");
        ui::Wake();
    }
}

void Bind(void*) {
    udp_pcb* pcb = udp_new_ip_type(IPADDR_TYPE_V4);
    if (!pcb) {
        std::printf("HC wake listen failed why=memory\n");
        return;
    }
    if (udp_bind(pcb, IP4_ADDR_ANY, kPort) != ERR_OK) {
        udp_remove(pcb);
        std::printf("HC wake listen failed why=bind\n");
        return;
    }
    udp_recv(pcb, OnDatagram, nullptr);
    std::printf("HC wake listening port=%u\n", kPort);
}

}  // namespace

void Init() {
    // lwIP runs once the station interface exists (hw::NetInit); a pcb bound
    // to any address survives reconnections.
    if (!esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")) {
        std::printf("HC wake listen failed why=no_network\n");
        return;
    }
    tcpip_callback(Bind, nullptr);
}

void Process() {
    char text[kMaxDatagram];
    uint32_t from = 0;
    taskENTER_CRITICAL(&slot_lock);
    const bool full = slot_full;
    if (full) {
        std::memcpy(text, slot, sizeof(text));
        from = slot_from;
        slot_full = false;
    }
    taskEXIT_CRITICAL(&slot_lock);
    if (!full) return;
    char ip[16];
    ip4_addr_t a;
    ip4_addr_set_u32(&a, from);
    ip4addr_ntoa_r(&a, ip, sizeof(ip));
    const char* why = Check(text);
    if (why && !why[0]) return;   // the second copy of a nudge already taken
    if (why) {
        ++refused;
        std::printf("HC wake refused why=%s from=%s\n", why, ip);
        return;
    }
    ++accepted;
    std::printf("HC wake nudge from=%s\n", ip);
    anode::Kick(200);
    anode::Hurry(kHurryS);
}

Stats Get() { return {accepted.load(), refused.load()}; }

}  // namespace wake
