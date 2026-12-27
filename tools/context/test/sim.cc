// The context server of the card on a computer: the card's own code (ctx_core.cc) behind a pseudo terminal instead of the cable and a small HTTP server.
//   sim <folder> <port>      prints "tty <path>"; the owner's keys are lines on standard input:
//   yes once|hour|day|always [private] · no · code · direct on|off · token · back <computer> · remove <computer> · later <ms> · who · quit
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
static std::string dir; static long later = 0; static std::recursive_mutex state, store; static mind::Vault vault; static std::mt19937_64 rng{std::random_device{}()};
static void Rand(uint8_t* p, size_t n) { while (n--) *p++ = rng(); }
static int B64(const char* s, uint8_t* out, int cap) { static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; int n = 0, bits = 0; unsigned v = 0; for (; *s && *s != '=' && *s > ' '; ++s) { const char* p = std::strchr(k, *s); if (!p) return -1; v = v << 6 | (p - k); if ((bits += 6) >= 8) { if (n >= cap) return -1; out[n++] = v >> (bits -= 8); } } return n; }
static std::string To64(const uint8_t* p, size_t n) { static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; std::string r; for (size_t i = 0; i < n; i += 3) { unsigned v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0); r += k[v >> 18]; r += k[v >> 12 & 63]; r += i + 1 < n ? k[v >> 6 & 63] : '='; r += i + 2 < n ? k[v & 63] : '='; } return r; }
static ctx::Host host{[]() -> uint32_t { return time(nullptr) + later / 1000; }, []() -> int64_t { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000 + later; }, Rand,
    []() -> mind::Vault* { store.lock(); static const uint8_t key[32] = {1}; if (!vault.Ready()) vault.Open((dir + "/mind.log").c_str(), key, Rand); return vault.Ready() ? &vault : nullptr; }, [] { store.unlock(); }, [] {}, [] { ctx::Wish w; if (ctx::Waiting(&w)) std::printf("ask %d|%s|%s|%s|%04d\n", int(w.need), w.computer, w.app, w.reason, w.number); std::fflush(stdout); },
    [](const char* name, void* p, size_t n) { FILE* f = std::fopen((dir + "/" + name).c_str(), "rb"); if (!f) return false; const bool ok = std::fread(p, 1, n + 1 > n ? n : n, f) == n; std::fclose(f); return ok; }, [](const char* name, const void* p, size_t n) { FILE* f = std::fopen((dir + "/" + name).c_str(), "wb"); if (!f) return false; std::fwrite(p, 1, n, f); std::fclose(f); return true; }, [](bool on) { if (on) state.lock(); else state.unlock(); }, "ANet Card TEST", false};
struct Tty : ctx::Out { int fd; bool Frame(const uint8_t* p, size_t n) override { const std::string s = "log line\r\n@c " + To64(p, n) + "\r\n"; return write(fd, s.data(), s.size()) == ssize_t(s.size()); } };
struct Http : ctx::Out { int fd; bool Frame(const uint8_t* p, size_t n) override { char h[24]; std::string s; const int k = std::snprintf(h, sizeof h, "%zx\r\n", n + 2); s.append(h, k); s += char(n); s += char(n >> 8); s.append(reinterpret_cast<const char*>(p), n); s += "\r\n"; return send(fd, s.data(), s.size(), MSG_NOSIGNAL) > 0; } };
struct Plain : ctx::Sink { int http = 0; std::string b; void Status(int h) override { http = h; } bool Write(const char* t, size_t n) override { b.append(t, n); return true; } };
static void Serve(int fd) {
    std::string in; char b[2048]; ssize_t n; size_t end;
    while ((end = in.find("\r\n\r\n")) == in.npos && (n = recv(fd, b, sizeof b, 0)) > 0) in.append(b, n);
    if (end == in.npos) { close(fd); return; }
    auto head = [&](const char* k) { std::string low = in.substr(0, end + 2), w = std::string("\r\n") + k + ":"; for (char& c : low) c = std::tolower(c); size_t i = low.find(w); if (i == low.npos) return std::string(); i += w.size(); while (in[i] == ' ') ++i; return in.substr(i, in.find("\r\n", i) - i); };
    const size_t want = std::strtoul(head("content-length").c_str(), nullptr, 10); std::string body = in.substr(end + 4);
    while (body.size() < want && (n = recv(fd, b, sizeof b, 0)) > 0) body.append(b, n);
    if (in.compare(0, 9, "POST /ctx") == 0) { const char* h = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"; send(fd, h, std::strlen(h), MSG_NOSIGNAL); Http o; o.fd = fd; std::string f = body; ctx::Take(reinterpret_cast<uint8_t*>(f.data()), f.size(), false, o); send(fd, "0\r\n\r\n", 5, MSG_NOSIGNAL); }
    else { Plain o; if (in.compare(0, 9, "POST /mcp") == 0) { const std::string a = head("authorization"), ho = head("host"), og = head("origin"), ct = head("content-type"), v = head("mcp-protocol-version"), me = head("mcp-method"), na = head("mcp-name"), ua = head("user-agent"); ctx::Head h{ho.c_str(), og.c_str(), ct.c_str(), a.compare(0, 7, "Bearer ") ? "" : a.c_str() + 7, v.c_str(), me.c_str(), na.c_str(), ua.c_str(), {"127.0.0.1", "anet-test.local", nullptr}}; ctx::Direct(h, body.c_str(), body.size(), o); } else o.http = 405;
        const std::string r = "HTTP/1.1 " + std::to_string(o.http) + " X\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(o.b.size()) + "\r\nConnection: close\r\n\r\n" + o.b; send(fd, r.data(), r.size(), MSG_NOSIGNAL); }
    close(fd);
}
int main(int, char** argv) {
    dir = argv[1]; mkdir(dir.c_str(), 0700); ctx::Init(&host);
    int master, slave; char name[64]; termios raw; cfmakeraw(&raw); openpty(&master, &slave, name, &raw, nullptr); std::printf("tty %s\n", name); std::fflush(stdout);
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one); sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(std::atoi(argv[2])); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) || listen(s, 8)) return 1;
    std::thread([s] { while (true) { const int fd = accept(s, nullptr, nullptr); if (fd >= 0) std::thread(Serve, fd).detach(); } }).detach();
    std::thread([master] { std::string line; static uint8_t f[ctx::kMostFrame + 600]; static int have = 0; char b[512]; while (true) { const ssize_t n = read(master, b, sizeof b); if (n <= 0) { usleep(1000); continue; } for (ssize_t i = 0; i < n; ++i) { if (b[i] != '\n') { line += b[i]; continue; } int k = 1, of = 1; if (line.compare(0, 2, "@C") == 0) { const char* p = line.c_str() + 2; if (*p != ' ') std::sscanf(p, "%d/%d", &k, &of); p = std::strchr(p, ' '); if (k == 1) have = 0; const int got = p ? B64(p + 1, f + have, int(sizeof f) - have) : -1; if (got >= 0) { have += got; if (k == of) { Tty o; o.fd = master; ctx::Take(f, have, true, o); have = 0; } } } line.clear(); } } }).detach();
    char l[200];
    while (std::fgets(l, sizeof l, stdin)) {
        char w[4][40] = {}; std::sscanf(l, "%39s %39s %39s", w[0], w[1], w[2]); const std::string c = w[0];
        if (c == "yes") { const std::string t = w[1]; ctx::Answer(true, t == "hour" ? ctx::Term::kHour : t == "day" ? ctx::Term::kDay : t == "always" ? ctx::Term::kAlways : ctx::Term::kOnce, !std::strcmp(w[2], "private")); }
        else if (c == "no") ctx::Answer(false, ctx::Term::kOnce, false); else if (c == "code") { char k[17]; ctx::NewCode(k); std::printf("code %s\n", k); } else if (c == "direct") ctx::SetDirect(!std::strcmp(w[1], "on")); else if (c == "token") { char k[27]; ctx::Token(k); std::printf("token %s\n", k); }
        else if (c == "back") ctx::TakeBack(std::atoi(w[1])); else if (c == "remove") ctx::Remove(std::atoi(w[1])); else if (c == "later") later += std::atol(w[1]); else if (c == "quit") break;
        else if (c == "who") { ctx::Computer p[6]; int at[6]; const int n = ctx::Computers(p, 6, at); std::printf("who %d standing=%d reading=%d", n, ctx::Standing(), ctx::Reading()); for (int i = 0; i < n; ++i) { ctx::Grant g[12]; std::printf(" %d:%s", at[i], p[i].name); const int m = ctx::Grants(at[i], g, 12); for (int q = 0; q < m; ++q) std::printf("(%s %d %d %d)", g[q].app, int(g[q].term), int(g[q].most), g[q].write); } std::printf("\n"); }
        std::printf("ok\n"); std::fflush(stdout);
    }
    _exit(0);
}
