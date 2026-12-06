#include "pair.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <fcntl.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>
#include <nvs.h>

#include "anet.h"
#include "app.h"
#include "fx.h"
#include "hw.h"
#include "macpair.h"

namespace pair {
namespace {

constexpr char kNamespace[] = "anetcard";
constexpr uint16_t kPort = 47210;
constexpr uint16_t kGatewayPort = 47211;     // ANet Local discovery
constexpr int64_t kMacModeUs = 125LL * 1000000;
constexpr int64_t kModeUs = 30LL * 1000000;     // pairing mode lasts 30 s
constexpr int64_t kAnnounceUs = 400000;
constexpr int kMaxPeers = 4;

int sock = -1;
Phase phase = Phase::kOff;
int64_t mode_until = 0;
int64_t last_announce = 0;
int64_t done_at = 0;
bool probed = false;   // the configured gateway was asked once in this pairing
uint32_t nonce = 0;
char peer[8] = "";
uint32_t peer_nonce = 0;
bool peer_confirmed = false;
char peer_aid[64] = "";      // from the peer's confirmation (cards with an ANet identity)
char peer_name[40] = "";
Identity identity = nullptr;
PairedHandler paired_handler = nullptr;
bool self_confirmed = false;
int code = 0;
char peers[kMaxPeers][8] = {};
int peer_count = 0;
PingHandler ping_handler = nullptr;

bool Open() {
    if (sock >= 0) return true;
    if (!hw::NetConnected()) return false;
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) return false;
    int yes = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kPort);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(sock);
        sock = -1;
        return false;
    }
    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
    std::printf("HC pair socket open port=%u heap_free=%u heap_largest=%u\n", kPort,
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    return true;
}

void Send(const char* text, uint16_t port = kPort) {
    if (!Open()) return;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    sendto(sock, text, std::strlen(text), 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
}

void Save() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    char list[kMaxPeers * 8] = "";
    for (int i = 0; i < peer_count; ++i) {
        if (i) std::strcat(list, ",");
        std::strcat(list, peers[i]);
    }
    nvs_set_str(h, "peers", list);
    nvs_commit(h);
    nvs_close(h);
}

void Remember(const char* id) {
    for (int i = 0; i < peer_count; ++i) {
        if (std::strcmp(peers[i], id) == 0) return;
    }
    if (peer_count == kMaxPeers) {
        std::memmove(peers, peers + 1, sizeof(peers[0]) * (kMaxPeers - 1));
        --peer_count;
    }
    std::snprintf(peers[peer_count++], sizeof(peers[0]), "%s", id);
    Save();
}

// Both cards derive the same code from both random numbers, ordered by id.
int Code(const char* self, uint32_t self_nonce, const char* other, uint32_t other_nonce) {
    const bool first = std::strcmp(self, other) < 0;
    const uint32_t a = first ? self_nonce : other_nonce;
    const uint32_t b = first ? other_nonce : self_nonce;
    uint32_t h = 2166136261u;
    for (uint32_t v : {a, b}) {
        for (int i = 0; i < 4; ++i) {
            h ^= (v >> (8 * i)) & 0xFF;
            h *= 16777619u;
        }
    }
    return 1000 + static_cast<int>(h % 9000);
}

// "ANET1 OK <from> <nonce> <to> [<aid> [<name>]]": older cards read the first four fields.
void OkMessage(char* msg, size_t size) {
    const char* aid = identity ? identity(nullptr) : "";
    char name[40] = "";
    if (identity) identity(name);
    std::snprintf(msg, size, "ANET1 OK %s %lu %s %s %s", app::DeviceId(), static_cast<unsigned long>(nonce), peer,
                  aid[0] ? aid : "-", name);
}

void Finish(Phase result) {
    phase = result;
    done_at = esp_timer_get_time();
    if (result == Phase::kPaired) {
        Remember(peer);
        fx::Play(fx::Cue::kPaired);
        if (paired_handler) paired_handler(peer, peer_aid, peer_name);
    } else {
        fx::Play(fx::Cue::kError);
    }
    std::printf("HC pair %s peer=%s code=%d\n", result == Phase::kPaired ? "paired" : "failed", peer, code);
}

// "ANET1 GW <port> <open> <id> <name>": an ANet Local gateway answered.
void HandleGateway(const char* msg, uint32_t ip) {
    unsigned port = 0;
    int open = 0;
    char id[16] = "", name[40] = "";
    if (std::sscanf(msg, "ANET1 GW %u %d %15s %39[^\n]", &port, &open, id, name) < 3 || port == 0 || port > 65535) return;
    if (open && phase == Phase::kSearching) {
        if (macpair::Begin(ip, static_cast<uint16_t>(port), id, name[0] ? name : "Mac")) {
            phase = Phase::kMac;
            mode_until = esp_timer_get_time() + kMacModeUs;
            fx::Play(fx::Cue::kPairFound);
        }
        return;
    }
    macpair::OnRediscovered(ip, static_cast<uint16_t>(port), id);
}

void Handle(const char* msg, uint32_t ip) {
    if (std::strncmp(msg, "ANET1 GW ", 9) == 0) {
        HandleGateway(msg, ip);
        return;
    }
    char kind[8] = "", from[8] = "", to[8] = "";
    unsigned long n = 0;
    if (std::sscanf(msg, "ANET1 %7s %7s %lu %7s", kind, from, &n, to) < 2) return;
    if (std::strcmp(from, app::DeviceId()) == 0) return;   // our own broadcast
    if (std::strcmp(kind, "PING") == 0) {
        if (std::strcmp(to, app::DeviceId()) != 0) return;
        bool known = false;
        for (int i = 0; i < peer_count; ++i) known |= std::strcmp(peers[i], from) == 0;
        std::printf("HC pair ping from=%s known=%d\n", from, known);
        if (known && ping_handler) ping_handler(from);
        return;
    }
    if (phase == Phase::kOff || phase == Phase::kPaired || phase == Phase::kFailed) return;
    if (std::strcmp(kind, "PAIR") == 0) {
        if (phase == Phase::kSearching) {
            std::snprintf(peer, sizeof(peer), "%s", from);
            peer_nonce = static_cast<uint32_t>(n);
            code = Code(app::DeviceId(), nonce, peer, peer_nonce);
            phase = Phase::kFound;
            fx::Play(fx::Cue::kPairFound);
            std::printf("HC pair found peer=%s code=%d\n", peer, code);
        } else if (std::strcmp(from, peer) != 0) {
            // A third card in pairing mode: ambiguous, start over.
            std::printf("HC pair ambiguous other=%s\n", from);
        }
    } else if (std::strcmp(kind, "OK") == 0 && std::strcmp(from, peer) == 0 && std::strcmp(to, app::DeviceId()) == 0) {
        char aid[64] = "";
        int consumed = 0;
        std::sscanf(msg, "ANET1 %*7s %*7s %*u %*7s %63s %n", aid, &consumed);
        // A CIDv1 (dag-cbor, sha2-256) in base32 is 59 characters; anything else is not an identity.
        std::snprintf(peer_aid, sizeof(peer_aid), "%s", std::strncmp(aid, "bafy", 4) == 0 && std::strlen(aid) == 59 ? aid : "");
        std::snprintf(peer_name, sizeof(peer_name), "%s", consumed > 0 ? msg + consumed : "");
        peer_confirmed = true;
        if (self_confirmed) Finish(Phase::kPaired);
    }
}

}  // namespace

void Init() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
        char list[kMaxPeers * 8 + 4] = "";
        size_t len = sizeof(list);
        if (nvs_get_str(h, "peers", list, &len) == ESP_OK) {
            for (char* p = std::strtok(list, ","); p && peer_count < kMaxPeers; p = std::strtok(nullptr, ",")) {
                std::snprintf(peers[peer_count++], sizeof(peers[0]), "%s", p);
            }
        }
        nvs_close(h);
    }
}

void Poll(int64_t now) {
    if (sock < 0) {
        static int64_t retry = 0;
        if (now - retry < 2000000) return;
        retry = now;
        if (!Open()) return;
    }
    char buffer[200];
    for (int i = 0; i < 8; ++i) {
        sockaddr_in from{};
        socklen_t from_len = sizeof(from);
        const int got = recvfrom(sock, buffer, sizeof(buffer) - 1, 0, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (got <= 0) break;
        buffer[got] = '\0';
        Handle(buffer, from.sin_addr.s_addr);
    }
    // The Mac this card is connected to did not answer: ask where it is now.
    if (macpair::WantRediscovery(now)) {
        char msg[40];
        std::snprintf(msg, sizeof(msg), "ANET1 GW? %s", app::DeviceId());
        Send(msg, kGatewayPort);
        std::printf("HC macpair rediscover\n");
    }
    if (phase == Phase::kOff) return;
    // The gateway this card already uses may be pairing even when its
    // discovery answer does not arrive (macOS asks the user before an app
    // may answer on the local network): ask it directly once, quietly.
    if (phase == Phase::kSearching && !probed && now - (mode_until - kModeUs) > 1500000) {
        probed = true;
        unsigned port = 0;
        char host[32] = "";
        in_addr a{};
        if (std::sscanf(anet::Url(), "http://%31[^:/]:%u", host, &port) == 2 && inet_aton(host, &a)) {
            macpair::Begin(a.s_addr, static_cast<uint16_t>(port), "", "", true);
        }
    }
    if (phase == Phase::kSearching) {
        const macpair::State ms = macpair::Get().state;
        if (ms == macpair::State::kLinking || ms == macpair::State::kCode) {
            phase = Phase::kMac;
            mode_until = now + kMacModeUs;
            fx::Play(fx::Cue::kPairFound);
        }
    }
    if (phase == Phase::kMac) {
        const macpair::Status m = macpair::Get();
        if (m.state == macpair::State::kDone) {
            phase = Phase::kMacDone;
            done_at = now;
            fx::Play(fx::Cue::kPaired);
        } else if (m.state == macpair::State::kFailed || now > mode_until) {
            if (m.state != macpair::State::kFailed) macpair::Cancel();
            phase = Phase::kFailed;
            done_at = now;
            fx::Play(fx::Cue::kError);
        }
        return;
    }
    if (phase == Phase::kMacDone) {
        if (now - done_at > 4000000) {
            phase = Phase::kOff;
            macpair::Reset();
        }
        return;
    }
    if (phase == Phase::kPaired || phase == Phase::kFailed) {
        if (now - done_at > 3000000) {
            phase = Phase::kOff;
            macpair::Reset();
            return;
        }
        // The other card may still wait for our confirmation.
        if (phase == Phase::kFailed || now - last_announce < kAnnounceUs) return;
        last_announce = now;
        char msg[160];
        OkMessage(msg, sizeof(msg));
        Send(msg);
        return;
    }
    if (now > mode_until) {
        Finish(Phase::kFailed);
        return;
    }
    if (now - last_announce > kAnnounceUs) {
        last_announce = now;
        char msg[160];
        std::snprintf(msg, sizeof(msg), "ANET1 PAIR %s %lu", app::DeviceId(), static_cast<unsigned long>(nonce));
        Send(msg);
        if (phase == Phase::kSearching) {
            std::snprintf(msg, sizeof(msg), "ANET1 GW? %s", app::DeviceId());
            Send(msg, kGatewayPort);
        }
        if (self_confirmed) {
            OkMessage(msg, sizeof(msg));
            Send(msg);
        }
    }
}

void Start() {
    nonce = esp_random();
    phase = Phase::kSearching;
    peer[0] = '\0';
    peer_confirmed = self_confirmed = false;
    code = 0;
    mode_until = esp_timer_get_time() + kModeUs;
    last_announce = 0;
    probed = false;
    Open();
    fx::Play(fx::Cue::kPairStart);
    std::printf("HC pair start id=%s\n", app::DeviceId());
}

void Confirm() {
    if (phase != Phase::kFound) return;
    self_confirmed = true;
    phase = Phase::kWaiting;
    char msg[160];
    OkMessage(msg, sizeof(msg));
    Send(msg);
    last_announce = esp_timer_get_time();
    if (peer_confirmed) Finish(Phase::kPaired);
}

void Cancel() {
    if (phase != Phase::kOff) std::printf("HC pair cancel\n");
    if (phase == Phase::kMac) macpair::Cancel();
    phase = Phase::kOff;
}

Status Get() {
    Status s{};
    s.phase = phase;
    std::snprintf(s.peer, sizeof(s.peer), "%s", peer);
    s.code = code;
    const int64_t left = mode_until - esp_timer_get_time();
    s.remaining_ms = left > 0 ? static_cast<uint32_t>(left / 1000) : 0;
    return s;
}

bool Active() { return phase != Phase::kOff; }

int PeerCount() { return peer_count; }
const char* Peer(int index) { return index >= 0 && index < peer_count ? peers[index] : ""; }

void Forget(int index) {
    if (index < 0 || index >= peer_count) return;
    for (int i = index; i + 1 < peer_count; ++i) std::memcpy(peers[i], peers[i + 1], sizeof(peers[0]));
    --peer_count;
    Save();
}

bool Ping(int index) {
    if (index < 0 || index >= peer_count || !Open()) return false;
    char msg[64];
    std::snprintf(msg, sizeof(msg), "ANET1 PING %s 0 %s", app::DeviceId(), peers[index]);
    // Broadcast twice: one datagram may be lost while the other card dozes.
    Send(msg);
    Send(msg);
    std::printf("HC pair ping to=%s\n", peers[index]);
    return true;
}

void SetIdentity(Identity fn) { identity = fn; }
void SetPairedHandler(PairedHandler handler) { paired_handler = handler; }

void SetPingHandler(PingHandler handler) { ping_handler = handler; }

}  // namespace pair
