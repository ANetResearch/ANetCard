#include "ctx.h"
#include "ctx_page.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <new>
#include <strings.h>

#include <esp_event.h>
#include <esp_heap_caps.h>
#include <esp_netif.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lwip/api.h>
#include <lwip/igmp.h>
#include <lwip/tcp.h>
#include <lwip/tcpip.h>
#include <lwip/udp.h>
#include <mbedtls/base64.h>
#include <nvs.h>

#include "app.h"
#include "hw.h"
#include "mind.h"
#include "power.h"

namespace ctx {
namespace {

#ifdef ANET_TEST_STORE
constexpr char kSpace[] = "ctxtest";
#else
constexpr char kSpace[] = "ctx";
#endif
constexpr int kNets = 4;

SemaphoreHandle_t lock = nullptr;
char name[24] = "ANet Card";
char host_name[16] = "anet-card";           // without .local
char print_[9] = "";
constexpr uint32_t kStack = 5632;           // of a question: 1.7 KB for the request, up to 2.6 for a write to the TF card below it
struct Meter { uint32_t cable, net, direct, slowest_ms, stack_left; } meter{0, 0, 0, 0, ~0u};
void Count(uint32_t* what, int64_t since) { ++*what; meter.slowest_ms = std::max(meter.slowest_ms, static_cast<uint32_t>((esp_timer_get_time() - since) / 1000)); meter.stack_left = std::min<uint32_t>(meter.stack_left, uxTaskGetStackHighWaterMark(nullptr)); }

bool Load(const char* key, void* data, size_t n) {
    nvs_handle_t h;
    if (nvs_open(kSpace, NVS_READONLY, &h) != ESP_OK) return false;
    size_t got = n;
    const bool ok = nvs_get_blob(h, key, data, &got) == ESP_OK && got == n;
    nvs_close(h);
    return ok;
}
bool Save(const char* key, const void* data, size_t n) {
    nvs_handle_t h;
    if (nvs_open(kSpace, NVS_READWRITE, &h) != ESP_OK) return false;
    const bool ok = nvs_set_blob(h, key, data, n) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    PagesChanged();
    return ok;
}

esp_timer_handle_t mark_timer = nullptr;        // takes the mark of the status bar away again

Host host = {
    [] { return hw::TimeValid() ? static_cast<uint32_t>(time(nullptr)) : 0u; },
    [] { return esp_timer_get_time() / 1000; },
    [](uint8_t* out, size_t n) { esp_fill_random(out, n); },
    [] { return mind::Borrow(); },
    [] { mind::Return(); },
    [] { mind::Changed(); },
    [] { ui::PostCommand("mindask"); ui::Wake(); },
    [] { if (power::ScreenOn()) { ui::PostCommand("ctxmark"); if (mark_timer) { esp_timer_stop(mark_timer); esp_timer_start_once(mark_timer, 3200000); } } },
    Load, Save,
    [](bool on) { if (on) xSemaphoreTakeRecursive(lock, portMAX_DELAY); else xSemaphoreGiveRecursive(lock); },
    name, false,
};

// ---- the networks the owner allowed ----------------------------------------------------------------------------------------------------------
char nets[kNets][33] = {};

}  // namespace
bool Here(char ssid[33]) { int rssi; return hw::NetLink(ssid, 33, &rssi); }
bool Allowed() {
    char ssid[33];
    if (!Here(ssid)) return false;
    for (const auto& n : nets) if (n[0] && std::strcmp(n, ssid) == 0) return true;
    return false;
}
namespace {
bool AnyNet() { for (const auto& n : nets) if (n[0]) return true; return false; }

// ---- the cable -------------------------------------------------------------------------------------------------------------------------------
class Lines : public Out {
public:
    bool Frame(const uint8_t* data, size_t n) override {
        const size_t size = 4 * ((n + 2) / 3) + 8;
        char* line = static_cast<char*>(std::malloc(size));
        size_t len = 0;
        bool ok = line && mbedtls_base64_encode(reinterpret_cast<unsigned char*>(line) + 4, size - 4, &len, data, n) == 0;
        if (ok) { std::memcpy(line, "\n@c ", 4); line[4 + len] = '\n'; line[5 + len] = 0; ok = std::fputs(line, stdout) >= 0; }
        std::free(line);
        return ok;
    }
};
struct Piece { size_t n; uint8_t data[kMostFrame + 8]; };
Piece* gathered = nullptr;
int next_part = 1;

// ---- the network -----------------------------------------------------------------------------------------------------------------------------
// A small server of its own instead of the one of the system: that one holds a task and 8 KB all the time, and a card in the pocket has not that much to
// spare. Here the network's task only notes that somebody is at the door; a task lives while there is something to answer.
netconn* door = nullptr;
std::atomic<int> at_door{0};
std::atomic<bool> working{false};

class Wire {
public:
    explicit Wire(netconn* c) : c_(c) {}
    bool Put(const void* p, size_t n) {
        const auto* b = static_cast<const char*>(p);
        while (ok && n) {
            size_t sent = 0;
            ok = netconn_write_partly(c_, b, n, NETCONN_COPY, &sent) == ERR_OK && sent;      // with a time limit it may take less than all
            b += sent; n -= sent;
        }
        return ok;
    }
    bool Text(const char* t) { return Put(t, std::strlen(t)); }
    void Head(int http, const char* type, bool parts) {
        char b[190];
        const char* const say = http == 200 ? "OK" : http == 202 ? "Accepted" : http == 401 ? "Unauthorized" : http == 403 ? "Forbidden" : http == 404 ? "Not Found" : http == 405 ? "Method Not Allowed" : http == 413 ? "Payload Too Large" : "Bad Request";
        std::snprintf(b, sizeof(b), "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nCache-Control: no-store\r\nConnection: close\r\n%s\r\n", http, say, type, parts ? "Transfer-Encoding: chunked\r\n" : "Content-Length: 0\r\n");
        Text(b);
    }
    // One part of an answer in parts; b has 8 free bytes before and 2 after the n that count.
    bool Part(char* b, size_t n) {
        char h[9];
        const int k = std::snprintf(h, sizeof(h), "%x\r\n", static_cast<unsigned>(n));
        std::memcpy(b + 8 - k, h, k);
        std::memcpy(b + 8 + n, "\r\n", 2);
        return Put(b + 8 - k, k + n + 2);
    }
    bool ok = true;
private:
    netconn* c_;
};

class Chunks : public Out {
public:
    explicit Chunks(Wire& w) : w_(w) {}
    bool Frame(const uint8_t* data, size_t n) override {
        char* b = static_cast<char*>(std::malloc(n + 12));
        if (!b) return false;
        b[8] = n; b[9] = n >> 8;
        std::memcpy(b + 10, data, n);
        const bool ok = w_.Part(b, n + 2);
        std::free(b);
        return ok;
    }
private:
    Wire& w_;
};

class Body : public Sink {
public:
    explicit Body(Wire& w) : w_(w) { b_ = static_cast<char*>(std::malloc(kSize + 10)); }
    ~Body() override { if (parts_) { if (n_ && b_) w_.Part(b_, n_); w_.Text("0\r\n\r\n"); } std::free(b_); }
    void Status(int http) override { parts_ = http != 202; w_.Head(http, "application/json", parts_); }
    bool Write(const char* t, size_t n) override {
        if (!b_) return false;
        while (n) {
            const size_t k = std::min(n, kSize - n_);
            std::memcpy(b_ + 8 + n_, t, k);
            n_ += k; t += k; n -= k;
            if (n_ == kSize) { if (!w_.Part(b_, n_)) return false; n_ = 0; }
        }
        return true;
    }
private:
    static constexpr size_t kSize = 700;
    Wire& w_;
    char* b_;
    size_t n_ = 0;
    bool parts_ = false;
};

void Attend(netconn* c) {
    constexpr size_t kHead = 1000;
    const int64_t t0 = esp_timer_get_time();
    netconn_set_recvtimeout(c, 5000);
    netconn_set_sendtimeout(c, 6000);
    Wire w(c);
    char* b = Allowed() ? static_cast<char*>(std::malloc(kHead + kMostFrame + 1)) : nullptr;
    if (!b) return w.Head(403, "text/plain", false);
    size_t n = 0, head = 0;
    Http h{};
    int wrong = 0;
    while (!wrong && (!head || n < head + h.length)) {
        netbuf* in = nullptr;
        if (netconn_recv(c, &in) != ERR_OK || !in) { wrong = 400; break; }
        const size_t k = netbuf_len(in), room = (head ? head + h.length : kHead + kMostFrame) - n;
        if (k > room) wrong = 413; else { netbuf_copy(in, b + n, k); n += k; }
        netbuf_delete(in);
        b[n] = 0;
        if (wrong || head) continue;
        char* const end = std::strstr(b, "\r\n\r\n");
        if (!end) { if (n > kHead) wrong = 413; continue; }
        head = end + 4 - b;
        const char kept = b[head];
        b[head] = 0;
        if (!ReadHttp(b, &h)) wrong = 400;
        else if (!h.kind) wrong = 405;
        else if (h.origin) wrong = 403;             // a page in a browser: turned away before it costs time
        else if (!h.length || static_cast<size_t>(h.length) > kMostFrame) wrong = 413;
        b[head] = kept;
    }
    if (wrong) w.Head(wrong, "text/plain", false);
    else if (h.kind == 'c') {
        w.Head(200, "application/octet-stream", true);
        Chunks out(w);
        Take(reinterpret_cast<uint8_t*>(b) + head, h.length, false, out);
        w.Text("0\r\n\r\n");
        Count(&meter.net, t0);
    } else {
        char ip[16] = "", local[24];
        hw::NetIp(ip, sizeof(ip));
        std::snprintf(local, sizeof(local), "%s.local", host_name);
        h.head.own[0] = ip; h.head.own[1] = local;
        b[head + h.length] = 0;
#ifdef CTX_DIRECT
        { Body out(w); Direct(h.head, b + head, h.length, out); }
#else
        { Body out(w); out.Status(404); }
#endif
        Count(&meter.direct, t0);
    }
    std::free(b);
}

void Work(void*) {
    while (true) {
        netconn* c = nullptr;
        while (door && at_door.load() > 0) {
            --at_door;
            if (netconn_accept(door, &c) != ERR_OK) continue;
            Attend(c);
            netconn_close(c);
            netconn_delete(c);
        }
        // A program that asks one thing often asks another: a moment longer is cheaper than a new task.
        for (int i = 0; i < 40 && at_door.load() <= 0; ++i) vTaskDelay(pdMS_TO_TICKS(50));
        if (at_door.load() > 0) continue;
        working = false;
        if (at_door.load() <= 0 || working.exchange(true)) break;
    }
    vTaskDelete(nullptr);
}

void Knock(netconn* c, netconn_evt e, u16_t) {
    if (c != door || e != NETCONN_EVT_RCVPLUS) return;
    ++at_door;
    if (!working.exchange(true) && xTaskCreate(Work, "ctxweb", kStack, nullptr, 4, nullptr) != pdPASS) working = false;   // no room now: the next one who knocks tries again
}

// ---- how the card is found (RFC 6762, the part a single service needs), in the network's own task without a socket --------------------------------
udp_pcb* mdns = nullptr;
constexpr char kService[] = "_anet-context._tcp.local";

int PutName(uint8_t* p, const char* dotted) {
    int n = 0;
    while (*dotted) {
        const char* dot = std::strchr(dotted, '.');
        const int k = dot ? static_cast<int>(dot - dotted) : static_cast<int>(std::strlen(dotted));
        p[n++] = k;
        std::memcpy(p + n, dotted, k);
        n += k;
        dotted += k + (dot ? 1 : 0);
    }
    p[n++] = 0;
    return n;
}
// Compares a name in a packet with a dotted one; returns the place behind it, 0 when the packet is broken.
int ReadName(const uint8_t* b, int size, int at, const char* want, bool* same) {
    *same = true;
    int end = 0;
    for (int hops = 0; at < size && hops < 12;) {
        const int n = b[at];
        if (n >= 192) { if (at + 1 >= size) return 0; if (!end) end = at + 2; at = (n & 63) << 8 | b[at + 1]; ++hops; continue; }
        ++at;
        if (!n) { *same = *same && !*want; return end ? end : at; }
        if (at + n > size) return 0;
        if (*same && strncasecmp(reinterpret_cast<const char*>(b + at), want, n) == 0 && (want[n] == '.' || !want[n])) want += n + (want[n] == '.');
        else *same = false;
        at += n;
    }
    return 0;
}
void OnQuery(void*, udp_pcb* pcb, pbuf* p, const ip_addr_t* from, u16_t port) {
    static uint8_t in[256], out[300];
    const int size = pbuf_copy_partial(p, in, sizeof(in), 0);
    pbuf_free(p);
    if (size < 12 || in[2] & 0x80 || !Allowed()) return;
    char full[48], local[24];
    std::snprintf(local, sizeof(local), "%s.local", host_name);
    std::snprintf(full, sizeof(full), "%s.%s", host_name, kService);
    int at = 12;
    bool service = false, address = false, alone = port != 5353;
    for (int q = in[4] << 8 | in[5]; q > 0; --q) {
        bool a, b, c;
        const int next = ReadName(in, size, at, kService, &a);
        if (!next || next + 4 > size) break;
        ReadName(in, size, at, local, &b);
        ReadName(in, size, at, full, &c);
        const int type = in[next] << 8 | in[next + 1];
        service |= (a && (type == 12 || type == 255)) || (c && (type == 33 || type == 16 || type == 255));
        address |= b && (type == 1 || type == 28 || type == 255);
        alone |= (in[next + 2] & 0x80) != 0;
        at = next + 4;
    }
    esp_netif_ip_info_t ip;
    esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if ((!service && !address) || !sta || esp_netif_get_ip_info(sta, &ip) != ESP_OK || !ip.ip.addr) return;
    int n = 12, count = 0;
    std::memset(out, 0, 12);
    if (port != 5353) { out[0] = in[0]; out[1] = in[1]; }
    out[2] = 0x84;
    const auto head = [&](const char* who, int type, bool mine) { n += PutName(out + n, who); out[n++] = 0; out[n++] = type; out[n++] = mine && port == 5353 ? 0x80 : 0; out[n++] = 1; out[n++] = 0; out[n++] = 0; out[n++] = 0; out[n++] = port == 5353 ? 120 : 10; ++count; };
    if (service) {
        head(kService, 12, false);
        { const int k = PutName(out + n + 2, full); out[n] = k >> 8; out[n + 1] = k; n += 2 + k; }
        head(full, 33, true);
        { const int k = 6 + PutName(out + n + 8, local); std::memset(out + n, 0, 8); out[n + 1] = k; out[n + 6] = kPort >> 8; out[n + 7] = kPort & 255; n += 2 + k; }
        head(full, 16, true);
        { char t[16]; const int k = std::snprintf(t, sizeof(t), "k=%s", print_); out[n] = 0; out[n + 1] = 5 + k; out[n + 2] = 3; std::memcpy(out + n + 3, "v=1", 3); out[n + 6] = k; std::memcpy(out + n + 7, t, k); n += 7 + k; }
    }
    head(local, 1, true);
    out[n++] = 0; out[n++] = 4;
    std::memcpy(out + n, &ip.ip.addr, 4);
    n += 4;
    // There is no other address: whoever asks for the longer one as well (macOS does) would wait five seconds for it.
    head(local, 47, true);
    { const int k = PutName(out + n + 2, local); out[n] = 0; out[n + 1] = k + 3; out[n + 2 + k] = 0; out[n + 3 + k] = 1; out[n + 4 + k] = 0x40; n += 5 + k; }
    out[7] = count;
    pbuf* r = pbuf_alloc(PBUF_TRANSPORT, n, PBUF_RAM);
    if (!r) return;
    pbuf_take(r, out, n);
    ip_addr_t group;
    IP_ADDR4(&group, 224, 0, 0, 251);
    udp_sendto(pcb, r, alone ? from : &group, alone ? port : 5353);
    pbuf_free(r);
}

void Listen(void*) {
    esp_netif_ip_info_t ip;
    esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!mdns) {
        mdns = udp_new_ip_type(IPADDR_TYPE_V4);
        if (!mdns) return;
        ip_set_option(mdns, SOF_REUSEADDR);
        if (udp_bind(mdns, IP4_ADDR_ANY, 5353) != ERR_OK) { udp_remove(mdns); mdns = nullptr; return; }
        mdns->mcast_ttl = 255;
        mdns->ttl = 255;
        udp_recv(mdns, OnQuery, nullptr);
    }
    if (sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK && ip.ip.addr) {
        ip4_addr_t me, group;
        me.addr = ip.ip.addr;
        IP4_ADDR(&group, 224, 0, 0, 251);
        igmp_leavegroup(&me, &group);
        igmp_joingroup(&me, &group);
    }
}
void Deaf(void*) { if (mdns) { udp_remove(mdns); mdns = nullptr; } }

// Open while a network is allowed at all; every request looks whether it is this one.
void Serve(bool on) {
    if (on && !door) {
        const unsigned before = heap_caps_get_free_size(MALLOC_CAP_8BIT);
        netconn* d = netconn_new_with_callback(NETCONN_TCP, Knock);
        if (!d) return;
        ip_set_option(d->pcb.tcp, SOF_REUSEADDR);
        door = d;
        if (netconn_bind(d, IP4_ADDR_ANY, kPort) != ERR_OK || netconn_listen_with_backlog(d, 3) != ERR_OK) { door = nullptr; netconn_delete(d); std::printf("HC ctx server failed\n"); return; }
        std::printf("HC ctx server on port=%u heap before=%u after=%u\n", kPort, before, static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_8BIT)));
    } else if (!on && door) {
        netconn* d = door;
        door = nullptr;
        while (working.load()) vTaskDelay(pdMS_TO_TICKS(50));
        at_door = 0;
        netconn_delete(d);
    }
    tcpip_callback(on ? Listen : Deaf, nullptr);
}
std::atomic<bool> settling{false};
}  // namespace
void Settle() {
    if (settling.exchange(true)) return;
    if (xTaskCreate([](void*) { settling = false; Serve(AnyNet() && GetSettings().on); if (hw::NetConnected()) esp_wifi_set_ps(Allowed() ? WIFI_PS_MIN_MODEM : WIFI_PS_MAX_MODEM); vTaskDelete(nullptr); }, "ctxnet", 3072, nullptr, 3, nullptr) != pdPASS) settling = false;
}

void AllowHere(bool on) {
    char ssid[33];
    if (!Here(ssid)) return;
    int free = -1;
    for (int i = 0; i < kNets; ++i) {
        if (std::strcmp(nets[i], ssid) == 0) { if (!on) nets[i][0] = 0; free = -2; }
        else if (!nets[i][0] && free == -1) free = i;
    }
    if (on && free != -2) { if (free < 0) free = 0; std::snprintf(nets[free], 33, "%s", ssid); }
    Save("nets", nets, sizeof(nets));
    Settle();
}

void Start() {
    lock = xSemaphoreCreateRecursiveMutex();
    std::snprintf(name, sizeof(name), "ANet Card %s", app::DeviceId());
    std::snprintf(host_name, sizeof(host_name), "anet-%s", app::DeviceId());
    for (char* p = host_name; *p; ++p) *p = std::tolower(static_cast<unsigned char>(*p));
    host.test = mind::TestImage();
    Init(&host);
    Fingerprint(print_);
    { const esp_timer_create_args_t t = {.callback = [](void*) { ui::PostCommand("ctxmark"); }, .arg = nullptr, .dispatch_method = ESP_TIMER_TASK, .name = "ctxmark", .skip_unhandled_events = true}; esp_timer_create(&t, &mark_timer); }
    if (!Load("nets", nets, sizeof(nets))) std::memset(nets, 0, sizeof(nets));
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, [](void*, esp_event_base_t, int32_t, void*) { PagesChanged(); if (AnyNet()) Settle(); }, nullptr);
    if (AnyNet() && hw::NetConnected()) Settle();
}

// Each question gets a task of its own for as long as it takes: the console's stack is small.
void Line(const char* text) {
    int part = 1, of = 1;
    if (*text != ' ') { char* end; part = std::strtol(text, &end, 10); of = *end == '/' ? std::strtol(end + 1, &end, 10) : 1; text = end; }
    while (*text == ' ') ++text;
    if (part == 1) { std::free(gathered); gathered = static_cast<Piece*>(std::malloc(sizeof(Piece))); if (gathered) gathered->n = 0; next_part = 1; }
    size_t got = 0;
    const bool ok = gathered && part == next_part && mbedtls_base64_decode(gathered->data + gathered->n, sizeof(gathered->data) - gathered->n, &got, reinterpret_cast<const unsigned char*>(text), std::strcspn(text, "\r\n ")) == 0;
    if (ok) { gathered->n += got; ++next_part; }
    if (ok && part < of) return;
    Piece* whole = ok ? gathered : nullptr;
    if (!ok) std::free(gathered);
    gathered = nullptr;
    Lines out;
    const uint8_t no[2] = {0xEE, static_cast<uint8_t>(ok || gathered ? 5 : 3)};
    if (!whole) { out.Frame(no, 2); return; }
    if (xTaskCreate([](void* p) { auto* w = static_cast<Piece*>(p); const int64_t t0 = esp_timer_get_time(); { Lines o; Take(w->data, w->n, true, o); } std::free(w); Count(&meter.cable, t0); vTaskDelete(nullptr); }, "ctx", kStack, whole, 4, nullptr) != pdPASS) {
        std::free(whole);
        out.Frame(no, 2);
    }
}

void Console(const char* args) {
    while (*args == ' ') ++args;
    if (mind::TestImage()) {
        char c[kCode + 1], t[27];
        if (!std::strncmp(args, "lan ", 4)) AllowHere(!std::strcmp(args + 4, "on"));
        else if (!std::strncmp(args, "direct ", 7)) { SetDirect(!std::strcmp(args + 7, "on")); Token(t); std::printf("HC ctx token=%s\n", t); }
        else if (!std::strcmp(args, "code")) { NewCode(c); std::printf("HC ctx code=%s\n", c); }
        else if (!std::strcmp(args, "page")) ui::Push(Page());
        else if (!std::strcmp(args, "where")) std::printf("HC ctx where=%s\n", ui::TopPage() ? ui::TopPage()->Name() : "home");
        else if (!std::strncmp(args, "focus ", 6) && IsPage(ui::TopPage())) { ui::TopPage()->focus = std::clamp(std::atoi(args + 6), 0, std::max(0, ui::TopPage()->FocusCount() - 1)); ui::RequestFullRedraw(); }
        else if (!std::strncmp(args, "usb ", 4)) SetUsb(static_cast<Usb>(std::clamp(std::atoi(args + 4), 0, 2)));
        else if (!std::strcmp(args, "on") || !std::strcmp(args, "off")) { SetOn(args[1] == 'n'); Settle(); }
        else if (!std::strcmp(args, "forget")) for (int i = 0; i < kComputers; ++i) Remove(i);
    }
    Computer* p = static_cast<Computer*>(std::calloc(kComputers, sizeof(Computer)));
    int at[kComputers];
    const int n = p ? Computers(p, kComputers, at) : 0;
    std::free(p);
    std::printf("HC ctx computers=%d on=%d usb=%d lan=%d server=%d mdns=%d direct=%d cable=%lu net=%lu http=%lu slowest_ms=%lu stack_left=%lu heap_free=%u lowest=%u\n", n, GetSettings().on, static_cast<int>(GetSettings().usb), Allowed(), door != nullptr, mdns != nullptr, DirectOn(),
                static_cast<unsigned long>(meter.cable), static_cast<unsigned long>(meter.net), static_cast<unsigned long>(meter.direct), static_cast<unsigned long>(meter.slowest_ms), static_cast<unsigned long>(meter.stack_left),
                static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_8BIT)), static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT)));
    meter.slowest_ms = 0;
}

bool OnNet() { return door && Allowed(); }
}  // namespace ctx
