// The card's access point, captive DNS and web page; see portal.h.
#include "portal.h"

#include <algorithm>
#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_netif.h>
#include <esp_http_server.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_vfs_fat.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lwip/pbuf.h>
#include <lwip/sockets.h>
#include <lwip/tcpip.h>
#include <lwip/udp.h>
#include <sys/stat.h>

#include "hw.h"
#include "i18n.h"
#include "json.h"
#include "qr.h"
#include "diag.h"
#include "rec.h"
#include "store.h"

extern const uint8_t kIndexStart[] asm("_binary_index_html_gz_start");
extern const uint8_t kIndexEnd[] asm("_binary_index_html_gz_end");
extern const uint8_t kQrJsStart[] asm("_binary_qr_js_gz_start");
extern const uint8_t kQrJsEnd[] asm("_binary_qr_js_gz_end");

namespace portal {
namespace {

constexpr const char* kHost = hw::kApHost;

SemaphoreHandle_t lock = nullptr;
Status status{};
Info info{};
httpd_handle_t server = nullptr;
TaskHandle_t join_task = nullptr;
char join_ssid[33];
char join_password[65];
bool storage_mounted = false;
std::atomic<bool> lan_access{false};
std::atomic<bool> pending{false};   // see SetPending

struct Guard {
    Guard() { xSemaphoreTake(lock, portMAX_DELAY); }
    ~Guard() { xSemaphoreGive(lock); }
};

void Touch() {
    Guard g;
    ++status.requests;
    status.last_request_us = esp_timer_get_time();
}

// A response that could not be sent: the connection is reset rather than
// closed, so its buffers are freed now instead of after minutes of
// retransmissions (they are what the next page needs).
void Abort(httpd_req_t* req) {
    const linger hard{1, 0};
    setsockopt(httpd_req_to_sockfd(req), SOL_SOCKET, SO_LINGER, &hard, sizeof(hard));
}

// ------------------------------------------------------------------ dns ----

// Answers every A query with the card's address, and other types with no
// records, so that phones look for the page on the card. Runs as a raw lwIP
// UDP callback in the TCP/IP thread: no task of its own (its stack was 3 KB of
// the little heap the access point leaves).
int DnsAnswer(uint8_t* buf, int n, int cap) {
    if (n < 12 || (buf[2] & 0x80) || ((buf[4] << 8) | buf[5]) < 1) return 0;
    int p = 12;
    while (p < n && buf[p] != 0) {
        if (buf[p] & 0xC0) return 0;
        p += buf[p] + 1;
    }
    if (p + 5 > n) return 0;
    const uint16_t qtype = static_cast<uint16_t>((buf[p + 1] << 8) | buf[p + 2]);
    int len = p + 5;   // header and the first question
    buf[2] = static_cast<uint8_t>(0x84 | (buf[2] & 0x01));   // response, authoritative, RD copied
    buf[3] = 0x80;                                            // recursion available, no error
    buf[4] = 0;
    buf[5] = 1;
    buf[6] = 0;
    buf[7] = 0;
    std::memset(buf + 8, 0, 4);
    if (qtype == 1 && len + 16 <= cap) {
        const uint8_t answer[16] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 10, 0, 4,
                                    hw::kApIp[0], hw::kApIp[1], hw::kApIp[2], hw::kApIp[3]};
        std::memcpy(buf + len, answer, sizeof(answer));
        len += sizeof(answer);
        buf[7] = 1;
    }
    return len;
}

udp_pcb* dns_pcb = nullptr;

void DnsRecv(void*, udp_pcb* pcb, pbuf* p, const ip_addr_t* addr, u16_t port) {
    static uint8_t buf[300];   // only the TCP/IP thread runs this; its stack is small
    const int n = pbuf_copy_partial(p, buf, sizeof(buf), 0);
    pbuf_free(p);
    const int len = DnsAnswer(buf, n, sizeof(buf));
    if (len <= 0) return;
    pbuf* out = pbuf_alloc(PBUF_TRANSPORT, static_cast<u16_t>(len), PBUF_RAM);
    if (!out) return;
    pbuf_take(out, buf, static_cast<u16_t>(len));
    udp_sendto(pcb, out, addr, port);
    pbuf_free(out);
}

struct DnsCall {
    bool start;
    bool ok;
    SemaphoreHandle_t done;
};

void DnsInThread(void* arg) {
    auto* call = static_cast<DnsCall*>(arg);
    if (call->start && !dns_pcb) {
        dns_pcb = udp_new_ip_type(IPADDR_TYPE_ANY);
        if (dns_pcb && udp_bind(dns_pcb, IP_ANY_TYPE, 53) == ERR_OK) {
            udp_recv(dns_pcb, DnsRecv, nullptr);
        } else if (dns_pcb) {
            udp_remove(dns_pcb);
            dns_pcb = nullptr;
        }
    } else if (!call->start && dns_pcb) {
        udp_remove(dns_pcb);
        dns_pcb = nullptr;
    }
    call->ok = !call->start || dns_pcb != nullptr;
    xSemaphoreGive(call->done);
}

bool DnsControl(bool start) {
    DnsCall call{start, false, xSemaphoreCreateBinary()};
    if (!call.done) return false;
    if (tcpip_callback(DnsInThread, &call) == ERR_OK) xSemaphoreTake(call.done, pdMS_TO_TICKS(2000));
    vSemaphoreDelete(call.done);
    if (!call.ok) std::printf("HC portal dns bind failed\n");
    return call.ok;
}

// --------------------------------------------------------------- output ----

// A chunked response with a small buffer, for JSON of any length.
class Out {
public:
    explicit Out(httpd_req_t* req) : req_(req) {}
    void Raw(const char* s, size_t n) {
        while (n && !failed_) {
            const size_t take = std::min(n, sizeof(buf_) - used_);
            std::memcpy(buf_ + used_, s, take);
            used_ += take;
            s += take;
            n -= take;
            if (used_ == sizeof(buf_)) Flush();
        }
    }
    void Raw(const char* s) { Raw(s, std::strlen(s)); }
    // The inside of a JSON string (no quotes).
    void Escaped(const char* s) {
        for (; *s; ++s) {
            const unsigned char c = static_cast<unsigned char>(*s);
            if (c == '"' || c == '\\') {
                const char e[2] = {'\\', static_cast<char>(c)};
                Raw(e, 2);
            } else if (c == '\n') {
                Raw("\\n", 2);
            } else if (c < 0x20) {
                char e[8];
                std::snprintf(e, sizeof(e), "\\u%04x", c);
                Raw(e, 6);
            } else {
                Raw(s, 1);
            }
        }
    }
    void Str(const char* s) {
        Raw("\"", 1);
        Escaped(s);
        Raw("\"", 1);
    }
    void Key(const char* key) {
        Str(key);
        Raw(":", 1);
    }
    void Num(long long v) {
        char t[24];
        std::snprintf(t, sizeof(t), "%lld", v);
        Raw(t);
    }
    esp_err_t End() {
        Flush();
        if (failed_) return ESP_FAIL;
        return httpd_resp_send_chunk(req_, nullptr, 0);
    }

private:
    void Flush() {
        if (used_ && !failed_) failed_ = httpd_resp_send_chunk(req_, buf_, used_) != ESP_OK;
        used_ = 0;
    }
    httpd_req_t* req_;
    char buf_[768];
    size_t used_ = 0;
    bool failed_ = false;
};

void JsonHeaders(httpd_req_t* req, const char* code = "200 OK") {
    httpd_resp_set_status(req, code);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
}

esp_err_t Error(httpd_req_t* req, const char* code, const char* error, const char* message) {
    JsonHeaders(req, code);
    Out out(req);
    out.Raw("{");
    out.Key("error");
    out.Str(error);
    out.Raw(",");
    out.Key("message");
    out.Str(message);
    out.Raw("}");
    return out.End();
}

const char* JoinName(Join join) {
    switch (join) {
        case Join::kConnecting: return "connecting";
        case Join::kConnected: return "connected";
        case Join::kFailed: return "failed";
        default: return "idle";
    }
}

void SavedList(Out& out) {
    char ssids[hw::kMaxNetworks][33];
    const int n = hw::NetSavedNetworks(ssids, hw::kMaxNetworks);
    out.Raw("[");
    for (int i = 0; i < n; ++i) {
        if (i) out.Raw(",");
        out.Str(ssids[i]);
    }
    out.Raw("]");
}

// ------------------------------------------------------------------ api ----

esp_err_t ApiInfo(httpd_req_t* req) {
    const Status st = Get();
    JsonHeaders(req);
    Out out(req);
    out.Raw("{");
    out.Key("card");
    out.Str(info.device_id ? info.device_id() : "");
    out.Raw(",");
    out.Key("name");
    out.Str(info.display_name ? info.display_name() : "ANet Card");
    out.Raw(",");
    out.Key("version");
    out.Str(esp_app_get_description()->version);
    out.Raw(",");
    out.Key("lang");
    out.Str(i18n::Zh() ? "zh" : "en");
    out.Raw(",");
    out.Key("battery");
    out.Num(info.battery_percent ? info.battery_percent() : -1);
    out.Raw(",\"charging\":false,");
    out.Key("mode");
    out.Str(st.mode == Mode::kSetup ? "setup" : "files");
    out.Raw(",");
    out.Key("link");
    char ssid[33];
    int rssi = 0;
    char ip[16] = "";
    if (hw::NetLink(ssid, sizeof(ssid), &rssi)) {
        hw::NetIp(ip, sizeof(ip));
        out.Raw("{");
        out.Key("ssid");
        out.Str(ssid);
        out.Raw(",");
        out.Key("rssi");
        out.Num(rssi);
        out.Raw(",");
        out.Key("ip");
        out.Str(ip);
        out.Raw("}");
    } else {
        out.Raw("null");
    }
    out.Raw(",");
    out.Key("saved");
    SavedList(out);
    out.Raw(",");
    out.Key("tf");
    uint64_t total = 0, free_bytes = 0;
    if (storage_mounted && esp_vfs_fat_info(hw::kStorageRoot, &total, &free_bytes) == ESP_OK) {
        out.Raw("{\"present\":true,");
        out.Key("total_mb");
        out.Num(static_cast<long long>(total >> 20));
        out.Raw(",");
        out.Key("free_mb");
        out.Num(static_cast<long long>(free_bytes >> 20));
        out.Raw("}");
    } else {
        out.Raw("{\"present\":false,\"total_mb\":0,\"free_mb\":0}");
    }
    out.Raw("}");
    return out.End();
}

esp_err_t ApiScan(httpd_req_t* req) {
    if (Get().join == Join::kConnecting) {
        return Error(req, "503 Service Unavailable", "busy",
                     T("The card is connecting to a network. Please wait.", "卡片正在连接网络，请稍候。"));
    }
    hw::WifiAp aps[20];
    int found = 0;
    const esp_err_t result = hw::NetScan(aps, 20, &found);
    if (result != ESP_OK) {
        return Error(req, "503 Service Unavailable", "busy",
                     T("Networks cannot be scanned now. Try again later.", "暂时无法扫描网络，请稍后重试。"));
    }
    const int n = std::min(found, 20);
    // One entry per name, the strongest; hidden networks omitted.
    bool keep[20];
    for (int i = 0; i < n; ++i) {
        keep[i] = aps[i].ssid[0] != '\0';
        for (int j = 0; j < n && keep[i]; ++j) {
            if (j != i && std::strcmp(aps[i].ssid, aps[j].ssid) == 0 &&
                (aps[j].rssi > aps[i].rssi || (aps[j].rssi == aps[i].rssi && j < i))) {
                keep[i] = false;
            }
        }
    }
    int order[20];
    int m = 0;
    for (int i = 0; i < n; ++i) {
        if (keep[i]) order[m++] = i;
    }
    std::sort(order, order + m, [&](int a, int b) { return aps[a].rssi > aps[b].rssi; });
    JsonHeaders(req);
    Out out(req);
    out.Raw("{\"networks\":[");
    for (int k = 0; k < m; ++k) {
        const hw::WifiAp& ap = aps[order[k]];
        if (k) out.Raw(",");
        out.Raw("{");
        out.Key("ssid");
        out.Str(ap.ssid);
        out.Raw(",");
        out.Key("rssi");
        out.Num(ap.rssi);
        out.Raw(",");
        out.Key("secure");
        out.Raw(ap.secure ? "true" : "false");
        out.Raw(",");
        out.Key("channel");
        out.Num(ap.channel);
        out.Raw("}");
    }
    out.Raw("]}");
    return out.End();
}

esp_err_t ApiWifiStatus(httpd_req_t* req) {
    const Status st = Get();
    char ip[16] = "";
    hw::NetIp(ip, sizeof(ip));
    JsonHeaders(req);
    Out out(req);
    out.Raw("{");
    out.Key("state");
    out.Str(JoinName(st.join));
    out.Raw(",");
    out.Key("ssid");
    out.Str(st.join_ssid);
    out.Raw(",");
    out.Key("reason");
    out.Str(st.reason);
    out.Raw(",");
    out.Key("ip");
    out.Str(st.join == Join::kConnected ? ip : "");
    out.Raw("}");
    return out.End();
}

void JoinTask(void*) {
    const char* reason = "";
    const esp_err_t result = hw::NetJoin(join_ssid, join_password, 25000, &reason);
    std::memset(join_password, 0, sizeof(join_password));
    {
        Guard g;
        status.join = result == ESP_OK ? Join::kConnected : Join::kFailed;
        std::snprintf(status.reason, sizeof(status.reason), "%s", reason);
        if (result == ESP_OK) status.joined_at_us = esp_timer_get_time();
    }
    join_task = nullptr;
    vTaskDelete(nullptr);
}

esp_err_t ReadBody(httpd_req_t* req, char* body, size_t size) {
    if (req->content_len == 0 || req->content_len >= size) return ESP_ERR_INVALID_SIZE;
    size_t got = 0;
    while (got < req->content_len) {
        const int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) return ESP_FAIL;
        got += static_cast<size_t>(n);
    }
    body[got] = '\0';
    return ESP_OK;
}

esp_err_t ApiWifiJoin(httpd_req_t* req) {
    char body[320];
    if (ReadBody(req, body, sizeof(body)) != ESP_OK) {
        return Error(req, "400 Bad Request", "bad_request",
                     T("Malformed request.", "请求格式不正确。"));
    }
    const json::Value doc = json::Parse(body, std::strlen(body));
    char ssid[33] = "";
    char password[65] = "";
    const bool ok = doc.Get("ssid").Str(ssid, sizeof(ssid)) && doc.Get("password").Str(password, sizeof(password));
    std::memset(body, 0, sizeof(body));
    const size_t plen = std::strlen(password);
    if (!ok || !ssid[0] || (plen > 0 && plen < 8) || plen > 63) {
        std::memset(password, 0, sizeof(password));
        return Error(req, "400 Bad Request", "bad_request",
                     T("Invalid network name or password. A password has 8 to 63 characters; an open network has none.",
                       "网络名称或密码格式不正确：密码为 8 至 63 个字符，开放网络留空。"));
    }
    if (join_task) {
        std::memset(password, 0, sizeof(password));
        return Error(req, "409 Conflict", "busy",
                     T("The card is connecting to a network. Please wait.", "卡片正在连接网络，请稍候。"));
    }
    {
        Guard g;
        status.join = Join::kConnecting;
        std::snprintf(status.join_ssid, sizeof(status.join_ssid), "%s", ssid);
        status.reason[0] = '\0';
    }
    std::snprintf(join_ssid, sizeof(join_ssid), "%s", ssid);
    std::snprintf(join_password, sizeof(join_password), "%s", password);
    std::memset(password, 0, sizeof(password));
    if (xTaskCreate(JoinTask, "portal_join", 4096, nullptr, 4, &join_task) != pdPASS) {
        std::memset(join_password, 0, sizeof(join_password));
        Guard g;
        status.join = Join::kFailed;
        std::snprintf(status.reason, sizeof(status.reason), "timeout");
        return Error(req, "503 Service Unavailable", "no_memory",
                     T("The card is low on memory. Try again later.", "卡片内存不足，请稍后重试。"));
    }
    JsonHeaders(req, "202 Accepted");
    return httpd_resp_sendstr(req, "{\"state\":\"connecting\"}");
}

// Decodes %XX and + in a query value.
void UrlDecode(const char* in, char* out, size_t size) {
    size_t o = 0;
    for (; *in && o + 1 < size; ++in) {
        if (*in == '%' && in[1] && in[2]) {
            const char hex[3] = {in[1], in[2], 0};
            out[o++] = static_cast<char>(std::strtol(hex, nullptr, 16));
            in += 2;
        } else {
            out[o++] = *in == '+' ? ' ' : *in;
        }
    }
    out[o] = '\0';
}

esp_err_t ApiWifiForget(httpd_req_t* req) {
    char query[128];
    char raw[100];
    char ssid[33];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "ssid", raw, sizeof(raw)) != ESP_OK) {
        return Error(req, "400 Bad Request", "bad_request", T("Network name missing.", "缺少网络名称。"));
    }
    UrlDecode(raw, ssid, sizeof(ssid));
    if (hw::NetForget(ssid) != ESP_OK) {
        return Error(req, "404 Not Found", "not_found",
                     T("Network not found.", "未找到该网络。"));
    }
    JsonHeaders(req);
    Out out(req);
    out.Raw("{\"saved\":");
    SavedList(out);
    out.Raw("}");
    return out.End();
}

void ItemJson(Out& out, const rec::Item& item) {
    out.Key("id");
    out.Str(item.id);
    out.Raw(",");
    out.Key("started");
    out.Num(item.started);
    out.Raw(",");
    out.Key("duration_s");
    out.Num(item.duration_s);
    out.Raw(",");
    out.Key("bytes");
    out.Num(item.bytes);
    out.Raw(",");
    out.Key("status");
    out.Str(rec::StateName(item.state));
    out.Raw(",");
    out.Key("title");
    out.Str(item.title);
    out.Raw(",");
    out.Key("summary");
    out.Str(item.summary);
}

esp_err_t ApiRecordings(httpd_req_t* req) {
    if (!storage_mounted) return Error(req, "404 Not Found", "no_tf", T("No TF card detected.", "未检测到 TF 卡。"));
    constexpr int kMax = 40;
    auto* items = static_cast<rec::Item*>(std::calloc(kMax, sizeof(rec::Item)));
    if (!items) {
        return Error(req, "503 Service Unavailable", "no_memory",
                     T("The card is low on memory. Try again later.", "卡片内存不足，请稍后重试。"));
    }
    const int n = rec::List(items, kMax);
    JsonHeaders(req);
    Out out(req);
    out.Raw("{\"items\":[");
    for (int i = 0; i < n; ++i) {
        out.Raw(i ? ",{" : "{");
        ItemJson(out, items[i]);
        out.Raw("}");
    }
    out.Raw("]}");
    std::free(items);
    return out.End();
}

esp_err_t ApiRecording(httpd_req_t* req, const char* id) {
    rec::Item item{};
    if (!storage_mounted || !rec::Load(id, &item)) {
        return Error(req, "404 Not Found", "not_found",
                     T("Recording not found.", "未找到该录音。"));
    }
    JsonHeaders(req);
    Out out(req);
    out.Raw("{");
    ItemJson(out, item);
    out.Raw(",");
    out.Key("todos");
    char* todos = static_cast<char*>(std::malloc(1024));
    out.Raw(todos && rec::Todos(id, todos, 1024) ? todos : "[]");
    std::free(todos);
    out.Raw(",");
    out.Key("marks");
    uint32_t marks[64];
    const int nm = rec::Marks(id, marks, 64);
    out.Raw("[");
    for (int i = 0; i < nm; ++i) {
        if (i) out.Raw(",");
        out.Num(marks[i] / 1000);
    }
    out.Raw("],");
    out.Key("transcript");
    out.Raw("\"");
    rec::Transcript(
        id,
        [](uint32_t, const char* text, void* arg) {
            Out* o = static_cast<Out*>(arg);
            o->Escaped(text);
            o->Escaped("\n");
            return true;
        },
        &out);
    out.Raw("\"}");
    return out.End();
}

// Sends a file with Content-Length and Range support (audio players seek).
esp_err_t SendFile(httpd_req_t* req, const char* path, const char* type, const char* download_name) {
    struct stat st {};
    FILE* f = stat(path, &st) == 0 ? std::fopen(path, "rb") : nullptr;
    if (!f) return Error(req, "404 Not Found", "not_found", T("File not found.", "文件不存在。"));
    const long long size = st.st_size;
    long long first = 0, last = size - 1;
    bool partial = false;
    char range[48];
    if (httpd_req_get_hdr_value_str(req, "Range", range, sizeof(range)) == ESP_OK && std::strncmp(range, "bytes=", 6) == 0) {
        char* dash = nullptr;
        const char* spec = range + 6;
        if (*spec == '-') {   // the last N bytes
            const long long n = std::strtoll(spec + 1, nullptr, 10);
            first = std::max(0LL, size - n);
        } else {
            first = std::strtoll(spec, &dash, 10);
            if (dash && *dash == '-' && dash[1]) last = std::min(size - 1, std::strtoll(dash + 1, nullptr, 10));
        }
        if (first < 0 || first >= size || last < first) {
            std::fclose(f);
            char head[160];
            const int n = std::snprintf(head, sizeof(head),
                                        "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */%lld\r\n"
                                        "Content-Length: 0\r\n\r\n",
                                        size);
            httpd_send(req, head, n);
            return ESP_OK;
        }
        partial = true;
    }
    const long long length = size > 0 ? last - first + 1 : 0;
    char head[400];
    int n = std::snprintf(head, sizeof(head),
                          "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %lld\r\nAccept-Ranges: bytes\r\n"
                          "Cache-Control: no-store\r\nConnection: close\r\n",
                          partial ? "206 Partial Content" : "200 OK", type, length);
    if (partial) n += std::snprintf(head + n, sizeof(head) - n, "Content-Range: bytes %lld-%lld/%lld\r\n", first, last, size);
    if (download_name) {
        n += std::snprintf(head + n, sizeof(head) - n, "Content-Disposition: inline; filename=\"%s\"\r\n", download_name);
    }
    n += std::snprintf(head + n, sizeof(head) - n, "\r\n");
    if (httpd_send(req, head, n) != n) {
        std::fclose(f);
        return ESP_FAIL;
    }
    constexpr size_t kChunk = 4096;
    char* buf = static_cast<char*>(std::malloc(kChunk));
    if (!buf) {
        std::fclose(f);
        return ESP_FAIL;
    }
    std::fseek(f, static_cast<long>(first), SEEK_SET);
    long long left = length;
    esp_err_t result = ESP_OK;
    while (left > 0) {
        const size_t want = static_cast<size_t>(std::min<long long>(left, kChunk));
        const size_t got = std::fread(buf, 1, want, f);
        if (got == 0) {
            result = ESP_FAIL;
            break;
        }
        size_t sent = 0;
        while (sent < got) {
            const int w = httpd_send(req, buf + sent, got - sent);
            if (w <= 0) {
                result = ESP_FAIL;
                break;
            }
            sent += static_cast<size_t>(w);
        }
        if (result != ESP_OK) {
            Abort(req);
            break;
        }
        left -= static_cast<long long>(got);
        Touch();   // a long download keeps the portal open
    }
    std::free(buf);
    std::fclose(f);
    return result;
}

// ---------------------------------------------------------------- pages ----

// Only phones on the card's own access point may use the page: the station
// side (the home network) must not reach recordings or settings.
bool FromAccessPoint(httpd_req_t* req) {
    if (lan_access.load()) return true;
    sockaddr_in6 peer{};
    socklen_t len = sizeof(peer);
    if (getpeername(httpd_req_to_sockfd(req), reinterpret_cast<sockaddr*>(&peer), &len) != 0) return false;
    uint32_t ip = 0;
    if (peer.sin6_family == AF_INET) {
        ip = ntohl(reinterpret_cast<sockaddr_in*>(&peer)->sin_addr.s_addr);
    } else if (peer.sin6_family == AF_INET6) {
        // IPv4-mapped address (::ffff:a.b.c.d).
        const uint8_t* a = reinterpret_cast<const uint8_t*>(&peer.sin6_addr);
        ip = (uint32_t{a[12]} << 24) | (uint32_t{a[13]} << 16) | (uint32_t{a[14]} << 8) | a[15];
    }
    const uint32_t net = (uint32_t{hw::kApIp[0]} << 24) | (uint32_t{hw::kApIp[1]} << 16) | (uint32_t{hw::kApIp[2]} << 8);
    return (ip & 0xFFFFFF00u) == net;   // the access point's /24
}

bool HostIsCard(httpd_req_t* req) {
    char host[64] = "";
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK) return true;
    char* colon = std::strchr(host, ':');
    if (colon) *colon = '\0';
    char ip[16] = "";
    if (lan_access.load() && hw::NetIp(ip, sizeof(ip)) && std::strcmp(host, ip) == 0) return true;
    return std::strcmp(host, kHost) == 0 || std::strcmp(host, "anet.card") == 0;
}

esp_err_t Redirect(httpd_req_t* req) {
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", kUrl);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, nullptr, 0);
}

// The operating systems' connectivity probes, answered as success.
bool ProbeSuccess(httpd_req_t* req, const char* path) {
    if (std::strcmp(path, "/generate_204") == 0 || std::strcmp(path, "/gen_204") == 0) {
        httpd_resp_set_status(req, "204 No Content");
        httpd_resp_send(req, nullptr, 0);
        return true;
    }
    if (std::strcmp(path, "/hotspot-detect.html") == 0 || std::strcmp(path, "/library/test/success.html") == 0) {
        httpd_resp_set_type(req, "text/html");
        httpd_resp_sendstr(req, "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>");
        return true;
    }
    if (std::strcmp(path, "/connecttest.txt") == 0) {
        httpd_resp_set_type(req, "text/plain");
        httpd_resp_sendstr(req, "Microsoft Connect Test");
        return true;
    }
    if (std::strcmp(path, "/ncsi.txt") == 0) {
        httpd_resp_set_type(req, "text/plain");
        httpd_resp_sendstr(req, "Microsoft NCSI");
        return true;
    }
    if (std::strcmp(path, "/success.txt") == 0) {
        httpd_resp_set_type(req, "text/plain");
        httpd_resp_sendstr(req, "success\n");
        return true;
    }
    return false;
}


void LogStall(const char* what) {
    std::printf("HC portal stall %s alloc_failures=%lu heap_free=%u dma_free=%u\n", what,
                static_cast<unsigned long>(diag::AllocFailures()), heap_caps_get_free_size(MALLOC_CAP_8BIT),
                heap_caps_get_free_size(MALLOC_CAP_DMA));
}

esp_err_t SendGz(httpd_req_t* req, const uint8_t* start, const uint8_t* end, const char* type) {
    httpd_resp_set_type(req, type);
    httpd_resp_set_hdr(req, "Content-Security-Policy",
                       "script-src 'self' 'unsafe-inline'; "
                       "img-src 'self' blob: data:; media-src 'self'; connect-src 'self'");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    const int64_t t0 = esp_timer_get_time();
    const esp_err_t result = httpd_resp_send(req, reinterpret_cast<const char*>(start), end - start);
    if (result != ESP_OK) {
        Abort(req);
        LogStall("page");
    }
    std::printf("HC portal sent bytes=%u ms=%lld result=%s heap_free=%u largest=%u\n", static_cast<unsigned>(end - start),
                (esp_timer_get_time() - t0) / 1000, esp_err_to_name(result), heap_caps_get_free_size(MALLOC_CAP_8BIT),
                heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    return result;
}

// The path without the query.
void PathOf(httpd_req_t* req, char* out, size_t size) {
    std::snprintf(out, size, "%s", req->uri);
    char* q = std::strchr(out, '?');
    if (q) *q = '\0';
}

esp_err_t OnGetImpl(httpd_req_t* req) {
    if (!FromAccessPoint(req)) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, nullptr);
        return ESP_OK;
    }
    Touch();
    char path[96];
    PathOf(req, path, sizeof(path));
    const Mode mode = Get().mode;
    if (!HostIsCard(req)) {
        if (mode == Mode::kFiles && ProbeSuccess(req, path)) return ESP_OK;
        if (mode == Mode::kSetup) return Redirect(req);
        httpd_resp_send_404(req);
        return ESP_OK;
    }
    if (std::strcmp(path, "/") == 0 || std::strcmp(path, "/index.html") == 0) {
        // The page reads the interface language from this cookie before its first request.
        httpd_resp_set_hdr(req, "Set-Cookie", i18n::Zh() ? "lang=zh; Path=/" : "lang=en; Path=/");
        return SendGz(req, kIndexStart, kIndexEnd, "text/html; charset=utf-8");
    }
    if (std::strcmp(path, "/qr.js") == 0) return SendGz(req, kQrJsStart, kQrJsEnd, "application/javascript");
    if (std::strcmp(path, "/api/info") == 0) return ApiInfo(req);
    if (std::strcmp(path, "/api/scan") == 0) return ApiScan(req);
    if (std::strcmp(path, "/api/wifi") == 0) return ApiWifiStatus(req);
    if (std::strcmp(path, "/api/recordings") == 0) return ApiRecordings(req);
    if (std::strncmp(path, "/api/recordings/", 16) == 0) {
        const char* id = path + 16;
        if (!rec::ValidId(id)) return Error(req, "404 Not Found", "not_found", T("Recording not found.", "未找到该录音。"));
        return ApiRecording(req, id);
    }
    if (std::strncmp(path, "/rec/", 5) == 0 && std::strlen(path) == 5 + 7 + 4) {
        char id[8];
        std::memcpy(id, path + 5, 7);
        id[7] = '\0';
        const char* ext = path + 12;
        if (!rec::ValidId(id) || !storage_mounted) {
            return Error(req, "404 Not Found", "not_found",
                         T("File not found.", "文件不存在。"));
        }
        char file[48];
        char name[40];
        const char* card = info.device_id ? info.device_id() : "card";
        if (strcasecmp(ext, ".wav") == 0) {
            rec::PathOf(id, "WAV", file, sizeof(file));
            std::snprintf(name, sizeof(name), "%s-%s.wav", card, id);
            return SendFile(req, file, "audio/wav", name);
        }
        if (strcasecmp(ext, ".txt") == 0) {
            rec::PathOf(id, "TXT", file, sizeof(file));
            std::snprintf(name, sizeof(name), "%s-%s.txt", card, id);
            return SendFile(req, file, "text/plain; charset=utf-8", name);
        }
    }
    if (ProbeSuccess(req, path)) return ESP_OK;   // probes sent to the address itself
    if (mode == Mode::kSetup) return Redirect(req);
    httpd_resp_send_404(req);
    return ESP_OK;
}

esp_err_t OnPostImpl(httpd_req_t* req) {
    if (!FromAccessPoint(req)) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, nullptr);
        return ESP_OK;
    }
    Touch();
    char path[96];
    PathOf(req, path, sizeof(path));
    if (std::strcmp(path, "/api/wifi") == 0) return ApiWifiJoin(req);
    if (std::strcmp(path, "/api/done") == 0) {
        {
            Guard g;
            status.done = true;
        }
        JsonHeaders(req);
        return httpd_resp_sendstr(req, "{}");
    }
    return Error(req, "404 Not Found", "not_found", T("Unknown endpoint.", "接口不存在。"));
}

esp_err_t OnDeleteImpl(httpd_req_t* req) {
    if (!FromAccessPoint(req)) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, nullptr);
        return ESP_OK;
    }
    Touch();
    char path[96];
    PathOf(req, path, sizeof(path));
    if (std::strcmp(path, "/api/wifi") == 0) return ApiWifiForget(req);
    if (std::strncmp(path, "/api/recordings/", 16) == 0) {
        const char* id = path + 16;
        if (!rec::ValidId(id) || !storage_mounted || !rec::Delete(id)) {
            return Error(req, "404 Not Found", "not_found", T("Recording not found.", "未找到该录音。"));
        }
        JsonHeaders(req);
        return httpd_resp_sendstr(req, "{}");
    }
    return Error(req, "404 Not Found", "not_found", T("Unknown endpoint.", "接口不存在。"));
}

// Every response closes its connection. Phones keep idle connections open and
// open several at once; each holds receive and send buffers, and on a card
// with about 30 KB free while the access point runs they exhausted the heap
// (pages stopped half way). With four sockets and no keep-alive the server
// stays within a few kilobytes.
template <esp_err_t (*Impl)(httpd_req_t*)>
esp_err_t Closing(httpd_req_t* req) {
    httpd_resp_set_hdr(req, "Connection", "close");
    char host[48] = "";
    httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host));
    std::printf("HC portal req method=%d host=%s uri=%.60s heap_free=%u\n", req->method, host, req->uri,
                heap_caps_get_free_size(MALLOC_CAP_8BIT));
    const esp_err_t result = Impl(req);
    httpd_sess_trigger_close(req->handle, httpd_req_to_sockfd(req));
    static UBaseType_t low = ~0u;
    const UBaseType_t hwm = uxTaskGetStackHighWaterMark(nullptr);
    if (hwm < low) {
        low = hwm;
        std::printf("HC portal httpd stack_left=%u\n", static_cast<unsigned>(hwm));
    }
    return result;
}

esp_err_t OnGet(httpd_req_t* req) { return Closing<OnGetImpl>(req); }
esp_err_t OnPost(httpd_req_t* req) { return Closing<OnPostImpl>(req); }
esp_err_t OnDelete(httpd_req_t* req) { return Closing<OnDeleteImpl>(req); }

}  // namespace

void SetInfo(const Info& value) { info = value; }

void SetPending(bool value) { pending = value; }
bool NetworkBusy() { return info.network_busy && info.network_busy(); }
bool Busy() { return pending.load() || Active(); }

void SetLanAccess(bool on) { lan_access = on; }

esp_err_t Start(Mode mode) {
    if (!lock) lock = xSemaphoreCreateMutex();
    if (Active()) {
        if (Get().mode == mode) return ESP_OK;
        Stop();
    }
    const char* id = info.device_id ? info.device_id() : "0000";
    Status fresh{};
    fresh.mode = mode;
    std::snprintf(fresh.ssid, sizeof(fresh.ssid), "ANET-CARD-%s", id);
    std::snprintf(fresh.password, sizeof(fresh.password), "%08" PRIu32, esp_random() % 100000000u);
    // Keep the station where it is; scans for other networks would move the
    // radio off the phone's channel.
    hw::NetAutoConnect(false);
    auto heap = [] { return static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_8BIT)); };
    const unsigned h0 = heap();
    store::Release();   // the /store volume's buffers (about 8 KB) until a page needs it
    const unsigned h1 = heap();
    esp_err_t result = hw::NetApStart(fresh.ssid, fresh.password, mode == Mode::kSetup ? kUrl : nullptr);
    const unsigned h2 = heap();
    if (result != ESP_OK) {
        hw::NetAutoConnect(true);
        return result;
    }
    // Recordings need the TF card; Wi-Fi setup does not (the FAT volume costs heap).
    storage_mounted = mode == Mode::kFiles && hw::StorageMount() == ESP_OK;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;
    config.stack_size = 6144;
    // The access point leaves about 14 KB of DMA-capable RAM, and the Wi-Fi
    // driver's transmit buffers must come from it: when they could not be
    // allocated, frames were dropped and pages stalled half way. The 16 KB LP
    // (RTC) RAM is otherwise unused, so the server's stack lives there.
    config.task_caps = MALLOC_CAP_RTCRAM | MALLOC_CAP_8BIT;
    config.max_open_sockets = 2;   // responses close their connections (see Closing); LRU purges stale ones
    config.backlog_conn = 2;       // each waiting request holds a 1.6 KB receive buffer
    config.lru_purge_enable = true;
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.max_uri_handlers = 4;
    config.recv_wait_timeout = 5;
    config.send_wait_timeout = 8;   // a stalled phone gives its buffers back sooner
    config.task_priority = 4;
    result = httpd_start(&server, &config);
    if (result != ESP_OK) {   // no LP RAM: the ordinary internal RAM
        config.task_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
        result = httpd_start(&server, &config);
    }
    if (result != ESP_OK) {
        if (storage_mounted) hw::StorageUnmount();
        storage_mounted = false;
        hw::NetApStop();
        hw::NetAutoConnect(true);
        return result;
    }
    const httpd_uri_t handlers[] = {
        {"/*", HTTP_GET, OnGet, nullptr},
        {"/*", HTTP_POST, OnPost, nullptr},
        {"/*", HTTP_DELETE, OnDelete, nullptr},
    };
    for (const httpd_uri_t& h : handlers) httpd_register_uri_handler(server, &h);
    const unsigned h3 = heap();
    DnsControl(true);
    fresh.active = true;
    fresh.last_request_us = esp_timer_get_time();
    {
        Guard g;
        status = fresh;
    }
    std::printf("HC portal start mode=%s ssid=%s tf=%d heap before=%u store_released=%u ap=%u httpd=%u dns=%u\n",
                mode == Mode::kSetup ? "setup" : "files", fresh.ssid, storage_mounted, h0, h1, h2, h3, heap());
    return ESP_OK;
}

void Stop() {
    if (!lock || !Active()) return;
    if (server) {
        httpd_stop(server);
        server = nullptr;
    }
    DnsControl(false);
    if (storage_mounted) hw::StorageUnmount();
    storage_mounted = false;
    hw::NetApStop();
    hw::NetAutoConnect(true);
    {
        Guard g;
        status.active = false;
        status.stations = 0;
        std::memset(status.password, 0, sizeof(status.password));
    }
    std::printf("HC portal stop\n");
}

bool Active() {
    if (!lock) return false;
    Guard g;
    return status.active;
}

Status Get() {
    if (!lock) return Status{};
    Status copy;
    {
        Guard g;
        copy = status;
    }
    copy.stations = copy.active ? hw::NetApStations() : 0;
    return copy;
}

void WifiQr(char* out, size_t size) {
    const Status st = Get();
    std::snprintf(out, size, "WIFI:T:WPA;S:%s;P:%s;;", st.ssid, st.password);
}

// ---------------------------------------------------------------- probe ----

namespace {

struct ProbeArgs {
    char ssid[33];
    char password[65];
};

struct FetchResult {
    esp_err_t err;
    int status;
    int bytes;
    int ms;
    char location[64];
    char body[96];   // the start of the body (API answers)
};

esp_err_t ProbeEvent(esp_http_client_event_t* e) {
    if (e->event_id == HTTP_EVENT_ON_HEADER && e->user_data && strcasecmp(e->header_key, "Location") == 0) {
        std::snprintf(static_cast<FetchResult*>(e->user_data)->location, sizeof(FetchResult::location), "%s",
                      e->header_value);
    }
    return ESP_OK;
}

// GET, or POST of a JSON body when `json` is given.
FetchResult Fetch(const char* url, const char* json = nullptr) {
    FetchResult r{};
    esp_http_client_config_t c{};
    c.url = url;
    c.timeout_ms = 10000;
    c.disable_auto_redirect = true;
    c.event_handler = ProbeEvent;
    c.user_data = &r;
    c.buffer_size = 1024;
    c.method = json ? HTTP_METHOD_POST : HTTP_METHOD_GET;
    const int64_t t0 = esp_timer_get_time();
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) {
        r.err = ESP_ERR_NO_MEM;
        return r;
    }
    const int length = json ? static_cast<int>(std::strlen(json)) : 0;
    if (json) esp_http_client_set_header(h, "Content-Type", "application/json");
    r.err = esp_http_client_open(h, length);
    if (r.err == ESP_OK && json && esp_http_client_write(h, json, length) != length) r.err = ESP_FAIL;
    if (r.err == ESP_OK) {
        esp_http_client_fetch_headers(h);
        r.status = esp_http_client_get_status_code(h);
        char buf[512];
        int n;
        while ((n = esp_http_client_read(h, buf, sizeof(buf))) > 0) {
            if (r.bytes < static_cast<int>(sizeof(r.body)) - 1) {
                const int keep = std::min(n, static_cast<int>(sizeof(r.body)) - 1 - r.bytes);
                std::memcpy(r.body + r.bytes, buf, keep);
            }
            r.bytes += n;
        }
        if (n < 0) r.err = ESP_FAIL;
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    r.ms = static_cast<int>((esp_timer_get_time() - t0) / 1000);
    return r;
}

void PrintFetch(const char* step, const FetchResult& r, bool show_body = false) {
    std::printf("HC probe step=%s status=%d bytes=%d ms=%d err=%s location=%s heap_free=%u%s%s\n", step, r.status,
                r.bytes, r.ms, esp_err_to_name(r.err), r.location[0] ? r.location : "-",
                heap_caps_get_free_size(MALLOC_CAP_8BIT), show_body ? " body=" : "", show_body ? r.body : "");
}

SemaphoreHandle_t probe_done = nullptr;

char probe_base[24] = "";   // "http://<gateway>"

void ParallelTask(void* arg) {
    const int index = reinterpret_cast<intptr_t>(arg);
    char step[16], url[48];
    std::snprintf(step, sizeof(step), "parallel%d", index);
    std::snprintf(url, sizeof(url), "%s%s", probe_base, index % 2 ? "/api/info" : "/");
    PrintFetch(step, Fetch(url));
    xSemaphoreGive(probe_done);
    vTaskDelete(nullptr);
}

void ProbeTask(void* arg) {
    auto* a = static_cast<ProbeArgs*>(arg);
    const char* reason = "";
    const esp_err_t joined = hw::NetJoin(a->ssid, a->password, 20000, &reason, false);
    std::memset(a->password, 0, sizeof(a->password));
    esp_netif_ip_info_t info{};
    esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), &info);
    std::snprintf(probe_base, sizeof(probe_base), "http://" IPSTR, IP2STR(&info.gw));
    std::printf("HC probe join ssid=%s result=%s reason=%s ip=" IPSTR " gateway=" IPSTR "\n", a->ssid,
                esp_err_to_name(joined), reason, IP2STR(&info.ip), IP2STR(&info.gw));
    if (joined == ESP_OK) {
        char url[64];
        // What phones fetch first: their captive-portal checks.
        PrintFetch("apple", Fetch("http://captive.apple.com/hotspot-detect.html"));
        PrintFetch("android", Fetch("http://connectivitycheck.gstatic.com/generate_204"));
        static const struct {
            const char* step;
            const char* path;
        } kSteps[] = {
            {"page", "/"}, {"info", "/api/info"}, {"scan", "/api/scan"}, {"wifi", "/api/wifi"}, {"qrjs", "/qr.js"},
        };
        for (const auto& st : kSteps) {
            std::snprintf(url, sizeof(url), "%s%s", probe_base, st.path);
            PrintFetch(st.step, Fetch(url));
        }
        // Two at once, as a browser opens them.
        if (!probe_done) probe_done = xSemaphoreCreateCounting(2, 0);
        int started = 0;
        for (intptr_t i = 0; i < 2; ++i) {
            if (xTaskCreate(ParallelTask, "probe_par", 4096, reinterpret_cast<void*>(i), 4, nullptr) == pdPASS) ++started;
        }
        for (int i = 0; i < started; ++i) xSemaphoreTake(probe_done, pdMS_TO_TICKS(30000));
        // A network that does not exist: the card reports the failure and
        // keeps its access point (the phone may lose it while the card scans).
        std::snprintf(url, sizeof(url), "%s/api/wifi", probe_base);
        PrintFetch("join_missing", Fetch(url, "{\"ssid\":\"ANET-PROBE-MISSING\",\"password\":\"probe-test-only\"}"), true);
        const int64_t until = esp_timer_get_time() + 45000000;
        FetchResult r{};
        do {
            vTaskDelay(pdMS_TO_TICKS(1500));
            r = Fetch(url);
        } while (esp_timer_get_time() < until && (r.err != ESP_OK || std::strstr(r.body, "\"connecting\"")));
        PrintFetch("join_result", r, true);
        std::snprintf(url, sizeof(url), "%s/", probe_base);
        PrintFetch("page_after", Fetch(url));
    }
    std::printf("HC probe done\n");
    std::free(a);
    hw::NetReturnToSaved();
    vTaskDelete(nullptr);
}

}  // namespace

void Probe(const char* ssid, const char* password) {
    auto* a = static_cast<ProbeArgs*>(std::calloc(1, sizeof(ProbeArgs)));
    if (!a) return;
    std::snprintf(a->ssid, sizeof(a->ssid), "%s", ssid);
    std::snprintf(a->password, sizeof(a->password), "%s", password);
    // The hub cycle can hold most of the heap for a few seconds: retry.
    for (int i = 0; i < 40; ++i) {
        if (xTaskCreate(ProbeTask, "portal_probe", 6144, a, 4, nullptr) == pdPASS) return;
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    std::printf("HC probe start failed heap_free=%u\n", heap_caps_get_free_size(MALLOC_CAP_8BIT));
    std::free(a);
}

}  // namespace portal
