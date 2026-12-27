// The context server of the card on a computer: the card's own code (ctx_core.cc) behind a pseudo terminal instead of the cable and a small HTTP server.
//   sim <folder> <port>      prints "tty <path>"; the owner's keys are lines on standard input:
//   yes once|day|always · no · code · direct on|off · token · on · off · usb 0|1|2 (ask, all, off) · private <computer> 0|1 · remove <computer> · hand <text> · later <ms> · who · uses · quit
#include <arpa/inet.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <pty.h>
#include <random>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <termios.h>
#include <thread>
#include <time.h>
#include <unistd.h>
#include "../../../firmware/main/ctx_core.h"
// The TF card: a folder. "tf out" takes it away, "tf in" puts it back.
#include <fcntl.h>
#include "mind_tf.h"
static std::string dir; static long later = 0; static bool answered = true; extern ctx::Host host; static std::recursive_mutex state, store; static mind::Vault vault; static std::mt19937_64 rng{std::random_device{}()};
struct Slot : mind::Disk {
    bool in = false; std::string path;
    static int Fd(void* f) { return static_cast<int>(reinterpret_cast<intptr_t>(f)) - 1; }
    void* Open(const char* n, bool make) override { const int fd = in ? open((path + "/" + n).c_str(), O_RDWR | (make ? O_CREAT : 0), 0600) : -1; return fd < 0 ? nullptr : reinterpret_cast<void*>(static_cast<intptr_t>(fd + 1)); }
    bool Read(void* f, uint32_t at, void* to, size_t n) override { return in && pread(Fd(f), to, n, at) == static_cast<ssize_t>(n); }
    bool Write(void* f, uint32_t at, const void* from, size_t n) override { return in && pwrite(Fd(f), from, n, at) == static_cast<ssize_t>(n); }
    bool Flush(void*) override { return in; }
    void Close(void* f) override { close(Fd(f)); }
    void Remove(const char* n) override { if (in) unlink((path + "/" + n).c_str()); }
};
static Slot slot; static mind::Archive archive; static void Rand(uint8_t* p, size_t n);
static void Tf(const uint8_t key[32]) {
    if (vault.Attached() && !archive.Damaged()) { while (archive.Tend()) {} return; }
    vault.Detach(); archive.Close(); if (!slot.in) return;
    slot.path = dir + "/tf"; mkdir(slot.path.c_str(), 0700); const auto r = archive.Open(&slot, key, Rand);
    if (r == mind::Archive::Found::kOk || (r == mind::Archive::Found::kNone && archive.Create(&slot, key, Rand))) vault.Attach(&archive);
}
static void Rand(uint8_t* p, size_t n) { while (n--) *p++ = rng(); }
static int B64(const char* s, uint8_t* out, int cap) { static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; int n = 0, bits = 0; unsigned v = 0; for (; *s && *s != '=' && *s > ' '; ++s) { const char* p = std::strchr(k, *s); if (!p) return -1; v = v << 6 | (p - k); if ((bits += 6) >= 8) { if (n >= cap) return -1; out[n++] = v >> (bits -= 8); } } return n; }
static std::string To64(const uint8_t* p, size_t n) { static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; std::string r; for (size_t i = 0; i < n; i += 3) { unsigned v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0); r += k[v >> 18]; r += k[v >> 12 & 63]; r += i + 1 < n ? k[v >> 6 & 63] : '='; r += i + 2 < n ? k[v & 63] : '='; } return r; }
ctx::Host host{[]() -> uint32_t { return time(nullptr) + later / 1000; }, []() -> int64_t { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000 + later; }, Rand,
    []() -> mind::Vault* { store.lock(); static const uint8_t key[32] = {1}; if (!vault.Ready()) vault.Open((dir + "/mind.log").c_str(), key, Rand); Tf(key); return vault.Ready() ? &vault : nullptr; }, [] { store.unlock(); }, [] {}, [] { static ctx::Wish last; static int64_t at = -100000; ctx::Wish w; if (!ctx::Waiting(&w) || (!std::memcmp(&w, &last, sizeof w) && !answered && host.ms() - at < 60000)) return; last = w; at = host.ms(); answered = false; std::printf("ask %d|%s|%s|%s|%04d\n", int(w.need), w.computer, w.app, w.reason, w.number); std::fflush(stdout); }, [] {},
    [](const char* name, void* p, size_t n) { FILE* f = std::fopen((dir + "/" + name).c_str(), "rb"); if (!f) return false; const bool ok = std::fread(p, 1, n + 1 > n ? n : n, f) == n; std::fclose(f); return ok; }, [](const char* name, const void* p, size_t n) { FILE* f = std::fopen((dir + "/" + name).c_str(), "wb"); if (!f) return false; std::fwrite(p, 1, n, f); std::fclose(f); return true; }, [](bool on) { if (on) state.lock(); else state.unlock(); }, "ANet Card TEST", false};
struct Tty : ctx::Out { int fd; bool Frame(const uint8_t* p, size_t n) override { const std::string s = "log line\r\n@c " + To64(p, n) + "\r\n"; return write(fd, s.data(), s.size()) == ssize_t(s.size()); } };
struct Http : ctx::Out { int fd; bool Frame(const uint8_t* p, size_t n) override { char h[24]; std::string s; const int k = std::snprintf(h, sizeof h, "%zx\r\n", n + 2); s.append(h, k); s += char(n); s += char(n >> 8); s.append(reinterpret_cast<const char*>(p), n); s += "\r\n"; return send(fd, s.data(), s.size(), MSG_NOSIGNAL) > 0; } };
struct Plain : ctx::Sink { int http = 0; std::string b; void Status(int h) override { http = h; } bool Write(const char* t, size_t n) override { b.append(t, n); return true; } };
static void Serve(int fd) {
    std::string in; char b[2048]; ssize_t n; size_t end;
    while ((end = in.find("\r\n\r\n")) == in.npos && (n = recv(fd, b, sizeof b, 0)) > 0) in.append(b, n);
    if (end == in.npos) { close(fd); return; }
    std::string head = in.substr(0, end + 4), body = in.substr(end + 4); ctx::Http h; Plain o;
    if (!ctx::ReadHttp(head.data(), &h)) o.http = 400; else if (!h.kind) o.http = 405; else if (h.origin) o.http = 403; else if (h.length <= 0 || h.length > long(ctx::kMostFrame)) o.http = 413;
    while (!o.http && body.size() < size_t(h.length) && (n = recv(fd, b, sizeof b, 0)) > 0) body.append(b, n);
    if (!o.http && h.kind == 'c') { const char* k = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"; send(fd, k, std::strlen(k), MSG_NOSIGNAL); Http p; p.fd = fd; ctx::Take(reinterpret_cast<uint8_t*>(body.data()), body.size(), false, p); send(fd, "0\r\n\r\n", 5, MSG_NOSIGNAL); close(fd); return; }
    if (!o.http) { h.head.own[0] = "127.0.0.1"; h.head.own[1] = "anet-test.local"; ctx::Direct(h.head, body.c_str(), body.size(), o); }
    const std::string r = "HTTP/1.1 " + std::to_string(o.http) + " X\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(o.b.size()) + "\r\nConnection: close\r\n\r\n" + o.b; send(fd, r.data(), r.size(), MSG_NOSIGNAL); close(fd);
}
int main(int, char** argv) {
    dir = argv[1]; mkdir(dir.c_str(), 0700); ctx::Init(&host); slot.in = std::getenv("CTX_TF") != nullptr;
    int master, slave; char name[64]; termios raw; cfmakeraw(&raw); openpty(&master, &slave, name, &raw, nullptr); std::printf("tty %s\n", name); std::fflush(stdout);
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one); sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(std::atoi(argv[2])); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) || listen(s, 8)) return 1;
    std::thread([s] { while (true) { const int fd = accept(s, nullptr, nullptr); if (fd >= 0) std::thread(Serve, fd).detach(); } }).detach();
    std::thread([master] { std::string line; static uint8_t f[ctx::kMostFrame + 600]; static int have = 0; char b[512]; while (true) { const ssize_t n = read(master, b, sizeof b); if (n <= 0) { usleep(1000); continue; } for (ssize_t i = 0; i < n; ++i) { if (b[i] != '\n') { line += b[i]; continue; } int k = 1, of = 1; if (line.compare(0, 2, "@C") == 0) { const char* p = line.c_str() + 2; if (*p != ' ') std::sscanf(p, "%d/%d", &k, &of); p = std::strchr(p, ' '); if (k == 1) have = 0; const int got = p ? B64(p + 1, f + have, int(sizeof f) - have) : -1; if (got >= 0) { have += got; if (k == of) { Tty o; o.fd = master; ctx::Take(f, have, true, o); have = 0; } } } line.clear(); } } }).detach();
    char l[200];
    while (std::fgets(l, sizeof l, stdin)) {
        char w[4][40] = {}; std::sscanf(l, "%39s %39s %39s", w[0], w[1], w[2]); const std::string c = w[0];
        if (c == "yes" || c == "no") answered = true;
        if (c == "yes") { const std::string t = w[1]; ctx::Answer(true, t == "day" ? ctx::Term::kDay : t == "once" ? ctx::Term::kOnce : ctx::Term::kAlways); }
        else if (c == "no") ctx::Answer(false, ctx::Term::kOnce); else if (c == "code") { char k[17]; ctx::NewCode(k); std::printf("code %s\n", k); } else if (c == "direct") ctx::SetDirect(!std::strcmp(w[1], "on")); else if (c == "token") { char k[27]; ctx::Token(k); std::printf("token %s\n", k); }
        else if (c == "on" || c == "off") ctx::SetOn(c == "on"); else if (c == "usb") ctx::SetUsb(ctx::Usb(std::atoi(w[1]))); else if (c == "private") ctx::SetPrivate(std::atoi(w[1]), w[2][0] == '1');
        else if (c == "tf") { std::lock_guard<std::recursive_mutex> g(store); slot.in = !std::strncmp(l + 3, "in", 2); }
        else if (c == "hand") { mind::Memory m{}; std::snprintf(m.text, sizeof m.text, "%s", std::string(l + 5, std::strcspn(l + 5, "\n")).c_str()); std::snprintf(m.source, sizeof m.source, "hand"); m.at = host.now(); if (mind::Vault* v = host.hold()) v->Add(&m); host.drop(); std::printf("hand %u\n", unsigned(m.id)); }
        else if (c == "remove") ctx::Remove(std::atoi(w[1])); else if (c == "later") later += std::atol(w[1]); else if (c == "quit") break;
        else if (c == "uses") { ctx::Use u[ctx::kUses]; const int n = ctx::Uses(u, ctx::kUses); for (int i = 0; i < n; ++i) std::printf("use %s|%s|%c|%d|%d\n", u[i].computer, u[i].app, u[i].what, u[i].times, u[i].many); }
        else if (c == "who") { ctx::Computer p[ctx::kComputers]; int at[ctx::kComputers]; const int n = ctx::Computers(p, ctx::kComputers, at); std::printf("who %d reading=%d", n, ctx::Reading()); for (int i = 0; i < n; ++i) std::printf(" %d:%s(%d %d)", at[i], p[i].name, int(p[i].term), p[i].flags); std::printf("\n"); }
        std::printf("ok\n"); std::fflush(stdout);
    }
    _exit(0);
}
