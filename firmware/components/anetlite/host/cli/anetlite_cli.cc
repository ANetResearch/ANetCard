// anetlite command-line client: drives an anetlite::Node against a live
// hub from a host (macOS or Linux, libcurl). State (including private keys)
// lives in one directory, mode 0700, files mode 0600; nothing secret is
// printed.
//
//   anetlite-cli --state DIR init
//   anetlite-cli --state DIR register
//   anetlite-cli --state DIR info
//   anetlite-cli --state DIR keys [--force]
//   anetlite-cli --state DIR resolve AID
//   anetlite-cli --state DIR allow AID | disallow AID
//   anetlite-cli --state DIR call AID CAPABILITY ARGS_JSON [--file PATH:MIME[:NAME]] [--wait SECONDS]
//   anetlite-cli --state DIR serve [--seconds N]
//   anetlite-cli --state DIR poll
//   anetlite-cli pow-bench [ATTEMPTS]
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "anetlite/anetlite.h"
#include "transport_curl.h"

using namespace anetlite;

namespace {

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

uint64_t now_us() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::string stamp() {
    char b[32];
    time_t t = time(nullptr);
    strftime(b, sizeof b, "%H:%M:%S", localtime(&t));
    return b;
}

class FileStorage : public Storage {
public:
    explicit FileStorage(std::string dir) : dir_(std::move(dir)) { mkdir(dir_.c_str(), 0700); }
    int get(const char* key, uint8_t* buf, size_t cap) override {
        std::string p = dir_ + "/" + key;
        int fd = open(p.c_str(), O_RDONLY);
        if (fd < 0) return -1;
        struct stat st;
        fstat(fd, &st);
        int n = static_cast<int>(st.st_size);
        if (buf && static_cast<size_t>(n) <= cap) {
            ssize_t r = read(fd, buf, n);
            if (r != n) n = -1;
        }
        close(fd);
        return n;
    }
    bool set(const char* key, const uint8_t* data, size_t n) override {
        std::string p = dir_ + "/" + key, tmp = p + ".tmp";
        int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd < 0) return false;
        bool ok = write(fd, data, n) == static_cast<ssize_t>(n);
        ok = fsync(fd) == 0 && ok;
        close(fd);
        return ok && rename(tmp.c_str(), p.c_str()) == 0;
    }
    bool erase(const char* key) override {
        std::string p = dir_ + "/" + key;
        return unlink(p.c_str()) == 0;
    }

private:
    std::string dir_;
};

class SysClock : public Clock {
public:
    uint64_t now_ms() override { return ::now_ms(); }
};

class SysRandom : public Random {
public:
    void fill(uint8_t* p, size_t n) override {
        int fd = open("/dev/urandom", O_RDONLY);
        size_t got = 0;
        while (fd >= 0 && got < n) {
            ssize_t r = read(fd, p + got, n - got);
            if (r <= 0) break;
            got += static_cast<size_t>(r);
        }
        if (fd >= 0) close(fd);
        if (got != n) abort();
    }
};

class FileSource : public ByteSource {
public:
    explicit FileSource(const std::string& path) {
        fd_ = open(path.c_str(), O_RDONLY);
        if (fd_ >= 0) {
            struct stat st;
            fstat(fd_, &st);
            size_ = static_cast<uint64_t>(st.st_size);
        }
    }
    ~FileSource() override {
        if (fd_ >= 0) close(fd_);
    }
    bool ok() const { return fd_ >= 0; }
    uint64_t size() const override { return size_; }
    bool read(uint64_t off, uint8_t* buf, size_t n) override {
        reads_ += n;
        return pread(fd_, buf, n, static_cast<off_t>(off)) == static_cast<ssize_t>(n);
    }
    uint64_t reads_ = 0;

private:
    int fd_ = -1;
    uint64_t size_ = 0;
};

class FileSink : public ByteSink {
public:
    FileSink(std::string path) : path_(std::move(path)) { fd_ = open(path_.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600); }
    bool write(const uint8_t* p, size_t n) override { return fd_ >= 0 && ::write(fd_, p, n) == static_cast<ssize_t>(n); }
    void close(bool commit) override {
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
        if (!commit) unlink(path_.c_str());
        else printf("%s sink stored %s\n", stamp().c_str(), path_.c_str());
        delete this;
    }

private:
    std::string path_;
    int fd_ = -1;
};

class FileSinks : public SinkProvider {
public:
    explicit FileSinks(std::string dir) : dir_(std::move(dir)) { mkdir(dir_.c_str(), 0700); }
    ByteSink* open(const SinkInfo& i) override {
        char name[256];
        snprintf(name, sizeof name, "%s/%s-%s-%d.bin", dir_.c_str(), i.task, i.field, ++n_);
        printf("%s sink open task=%s field=%s name=%s mime=%s size=%llu\n", stamp().c_str(), i.task, i.field, i.name,
               i.mime, static_cast<unsigned long long>(i.size));
        return new FileSink(name);
    }

private:
    std::string dir_;
    int n_ = 0;
};

struct Pending {
    std::string task, cap, args, from;
};

class CliHandler : public Handler {
public:
    std::vector<Pending> calls;
    std::string want_task;
    bool got_result = false;
    const char* on_call(const CallIn& c) override {
        printf("%s call from=%s task=%s capability=%s args=%.*s files=%d\n", stamp().c_str(), c.from, c.task,
               c.capability, static_cast<int>(c.args_len > 400 ? 400 : c.args_len), c.args, c.n_files);
        for (int i = 0; i < c.n_files; ++i)
            printf("%s   file name=%s mime=%s size=%llu cid=%s %s\n", stamp().c_str(), c.files[i].name, c.files[i].mime,
                   static_cast<unsigned long long>(c.files[i].size), c.files[i].cid,
                   c.files[i].in_sink ? "in_sink" : "inline");
        if (strcmp(c.capability, "message.send/1") != 0 && strcmp(c.capability, "task.request/1") != 0) {
            printf("%s refuse task=%s reason=capability_not_public\n", stamp().c_str(), c.task);
            return "capability_not_public";
        }
        calls.push_back(Pending{c.task, c.capability, std::string(c.args, c.args_len), c.from});
        return nullptr;
    }
    void on_message(const MessageIn& m) override {
        printf("%s message from=%s task=%s kind=%s text=%.*s\n", stamp().c_str(), m.from, m.task, m.kind,
               static_cast<int>(m.text_len > 400 ? 400 : m.text_len), m.text);
    }
    void on_status(const StatusIn& s) override {
        printf("%s status from=%s task=%s state=%s text=%s\n", stamp().c_str(), s.from, s.task, s.state, s.text);
    }
    void on_dropped(uint64_t id, const char* reason) override {
        printf("%s dropped mailbox_id=%llu reason=%s\n", stamp().c_str(), static_cast<unsigned long long>(id), reason);
    }
    void on_result(const ResultIn& r) override {
        printf("%s result from=%s task=%s capability=%s done=%d receipt_verified=%d deliverable_len=%zu%s\n",
               stamp().c_str(), r.from, r.task, r.capability, r.done ? 1 : 0, r.receipt_verified ? 1 : 0,
               r.deliverable_len, r.deliverable_in_sink ? " (in sink)" : "");
        if (r.deliverable)
            printf("%s   deliverable=%.*s\n", stamp().c_str(),
                   static_cast<int>(r.deliverable_len > 3000 ? 3000 : r.deliverable_len),
                   reinterpret_cast<const char*>(r.deliverable));
        if (r.metadata && r.metadata[0]) printf("%s   metadata=%s\n", stamp().c_str(), r.metadata);
        if (want_task == r.task) got_result = true;
    }
};

class Progress : public PowProgress {
public:
    uint64_t t0 = now_ms(), last = 0;
    bool step(uint64_t tried, uint64_t expected) override {
        uint64_t n = now_ms();
        if (n - last > 5000) {
            last = n;
            double sec = (n - t0) / 1000.0;
            printf("%s pow tried=%llu expected=%llu rate=%.0f/s\n", stamp().c_str(),
                   static_cast<unsigned long long>(tried), static_cast<unsigned long long>(expected),
                   sec > 0 ? tried / sec : 0.0);
            fflush(stdout);
        }
        return true;
    }
};

void print_status(const char* what, const Status& s) {
    printf("%s %s: %s", stamp().c_str(), what, err_name(s.err));
    if (s.http) printf(" http=%d", s.http);
    if (s.reason[0]) printf(" reason=%s", s.reason);
    if (s.retry_after_s) printf(" retry_after=%u", s.retry_after_s);
    printf("\n");
    fflush(stdout);
}

std::string json_escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (static_cast<unsigned char>(c) < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += c;
    }
    return o;
}

// The provider side of message.send/1 and task.request/1 between cards.
void answer_calls(Node& node, CliHandler& h) {
    for (auto& c : h.calls) {
        std::string state = c.cap == "message.send/1" ? "{\"state\":\"delivered\"}" : "{\"answer\":\"acknowledged\"}";
        std::string deliverable = "{\"capability\":\"" + c.cap + "\",\"status\":\"ok\",\"verifiable\":false," +
                                  "\"evidence\":{\"observed_state\":\"" + json_escape(state) + "\"}}";
        Status s = node.respond_result(c.task.c_str(), true, deliverable.c_str(), "{\"anet.state\":\"completed\"}");
        printf("%s respond task=%s capability=%s deliverable=%s\n", stamp().c_str(), c.task.c_str(), c.cap.c_str(),
               deliverable.c_str());
        print_status("respond_result", s);
    }
    h.calls.clear();
}

int usage() {
    fprintf(stderr,
            "usage: anetlite-cli --state DIR [--hub URL] [-v] COMMAND ...\n"
            "commands: init | register | info | keys [--force] | resolve AID | allow AID | disallow AID |\n"
            "          call AID CAPABILITY ARGS_JSON [--file PATH:MIME[:NAME]]... [--wait SECONDS] |\n"
            "          delivery TASK | serve [--seconds N] | poll | pow-bench [ATTEMPTS]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    std::string state, hub = "https://hub.agentnetwork.org.cn";
    bool verbose = false;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--state" && i + 1 < argc) state = argv[++i];
        else if (a == "--hub" && i + 1 < argc) hub = argv[++i];
        else if (a == "-v") verbose = true;
        else args.push_back(a);
    }
    if (args.empty()) return usage();
    if (args[0] == "pow-bench") {
        uint64_t n = args.size() > 1 ? strtoull(args[1].c_str(), nullptr, 10) : 4000000;
        double r = pow_measure_rate(n, now_us);
        printf("pow-bench attempts=%llu rate=%.0f/s expected_22bit_s=%.1f\n", static_cast<unsigned long long>(n), r,
               r > 0 ? pow_expected_attempts(22) / r : 0.0);
        return 0;
    }
    if (state.empty()) return usage();
    mkdir(state.c_str(), 0700);
    chmod(state.c_str(), 0700);
    anetlite_cli::CurlTransport tr(hub);
    tr.verbose = verbose;
    FileStorage st(state);
    SysClock clk;
    SysRandom rnd;
    CliHandler h;
    FileSinks sinks(state + "/inbox");
    NodeOptions opt;
    opt.name = "anetlite test";
    Node node(tr, st, clk, rnd, h, &sinks, opt);
    Status s = node.begin();
    const std::string& cmd = args[0];
    if (cmd == "init") {
        if (s.ok()) {
            printf("identity exists aid=%s\n", node.aid());
            return 0;
        }
        s = node.create_identity();
        print_status("create_identity", s);
        if (s.ok()) printf("aid=%s\n", node.aid());
        return s.ok() ? 0 : 1;
    }
    if (!s.ok()) {
        print_status("begin", s);
        return 1;
    }
    int rc = 0;
    if (cmd == "info") {
        uint64_t age = node.notice_age_ms();
        printf("aid=%s\nhub=%s\nregistered=%d\nnotice_age_ms=%lld\n", node.aid(), node.hub_aid(), node.registered() ? 1 : 0,
               age == UINT64_MAX ? -1LL : static_cast<long long>(age));
    } else if (cmd == "register") {
        s = node.sync_hub();
        print_status("sync_hub", s);
        if (!s.ok()) return 1;
        printf("hub=%s\n", node.hub_aid());
        bool open = false;
        if (!node.registered()) {
            s = node.register_check(&open);
            print_status("register_check", s);
            printf("check_only open=%d\n", open ? 1 : 0);
            if (!s.ok() || !open) return 1;
        }
        Progress p;
        uint64_t t0 = now_ms();
        s = node.register_node(&p);
        print_status("register_node", s);
        printf("registered=%d aid=%s seconds=%.1f notice_age_ms=%lld\n", node.registered() ? 1 : 0, node.aid(),
               (now_ms() - t0) / 1000.0, static_cast<long long>(node.notice_age_ms()));
        rc = s.ok() ? 0 : 1;
    } else if (cmd == "keys") {
        bool force = args.size() > 1 && args[1] == "--force";
        s = node.maintain_keys(force);
        print_status("maintain_keys", s);
        rc = s.ok() ? 0 : 1;
    } else if (cmd == "resolve" && args.size() > 1) {
        s = node.resolve(args[1].c_str());
        print_status("resolve", s);
        rc = s.ok() ? 0 : 1;
    } else if (cmd == "allow" && args.size() > 1) {
        rc = node.allow(args[1].c_str()) ? 0 : 1;
        printf("allow %s: %s\n", args[1].c_str(), rc ? "failed" : "ok");
    } else if (cmd == "disallow" && args.size() > 1) {
        rc = node.disallow(args[1].c_str()) ? 0 : 1;
        printf("disallow %s: %s\n", args[1].c_str(), rc ? "failed" : "ok");
    } else if (cmd == "poll") {
        int handled = 0;
        bool more = false;
        s = node.poll(&handled, &more);
        print_status("poll", s);
        printf("handled=%d more=%d\n", handled, more ? 1 : 0);
        answer_calls(node, h);
    } else if (cmd == "call" && args.size() > 3) {
        std::vector<std::unique_ptr<FileSource>> srcs;
        std::vector<std::string> names, mimes;
        int wait = 120;
        for (size_t i = 4; i < args.size(); ++i) {
            if (args[i] == "--wait" && i + 1 < args.size()) wait = atoi(args[++i].c_str());
            else if (args[i] == "--file" && i + 1 < args.size()) {
                std::string spec = args[++i];
                size_t c1 = spec.find(':');
                size_t c2 = c1 == std::string::npos ? std::string::npos : spec.find(':', c1 + 1);
                std::string path = spec.substr(0, c1);
                std::string mime = c1 == std::string::npos ? "application/octet-stream"
                                                           : spec.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1);
                std::string name = c2 == std::string::npos ? path.substr(path.find_last_of('/') + 1) : spec.substr(c2 + 1);
                srcs.emplace_back(new FileSource(path));
                if (!srcs.back()->ok()) {
                    fprintf(stderr, "cannot open %s\n", path.c_str());
                    return 1;
                }
                names.push_back(name);
                mimes.push_back(mime);
            }
        }
        std::vector<FileOut> files;
        for (size_t i = 0; i < srcs.size(); ++i) files.push_back(FileOut{names[i].c_str(), mimes[i].c_str(), srcs[i].get()});
        char task[kTaskIdMax] = {0};
        uint64_t t0 = now_ms();
        s = node.call(args[1].c_str(), args[2].c_str(), args[3].c_str(), files.data(), static_cast<int>(files.size()), task);
        print_status("call", s);
        if (!s.ok()) return 1;
        uint64_t total = 0;
        for (auto& f : srcs) total += f->size();
        printf("%s call sent task=%s to=%s capability=%s files=%zu file_bytes=%llu send_ms=%llu http_sent=%llu\n",
               stamp().c_str(), task, args[1].c_str(), args[2].c_str(), files.size(), static_cast<unsigned long long>(total),
               static_cast<unsigned long long>(now_ms() - t0), tr.sent_bytes);
        for (size_t i = 0; i < srcs.size(); ++i)
            printf("%s   source %s read %llu bytes (%.1f passes)\n", stamp().c_str(), names[i].c_str(),
                   static_cast<unsigned long long>(srcs[i]->reads_),
                   srcs[i]->size() ? static_cast<double>(srcs[i]->reads_) / srcs[i]->size() : 0.0);
        h.want_task = task;
        uint64_t deadline = now_ms() + static_cast<uint64_t>(wait) * 1000;
        uint64_t next_check = now_ms() + 8000;
        bool refused = false;
        while (!h.got_result && !refused && now_ms() < deadline) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            int handled = 0;
            bool more = false;
            s = node.poll(&handled, &more);
            if (!s.ok() || handled) print_status("poll", s);
            answer_calls(node, h);
            if (!h.got_result && now_ms() >= next_check) {
                // A refused call is reported only through the delivery status.
                next_check = now_ms() + 10000;
                DeliveryInfo di;
                Status ds = node.delivery(task, &di);
                static const char* names[] = {"queued", "processed", "refused", "unknown"};
                if (!ds.ok()) print_status("delivery", ds);
                else printf("%s delivery task=%s state=%s%s%s\n", stamp().c_str(), task, names[static_cast<int>(di.state)],
                            di.reason[0] ? " reason=" : "", di.reason);
                fflush(stdout);
                refused = ds.ok() && di.state == Delivery::Refused;
            }
        }
        printf("%s %s after %.1f s\n", stamp().c_str(), h.got_result ? "result received" : "no result",
               (now_ms() - t0) / 1000.0);
        rc = h.got_result ? 0 : 3;
    } else if (cmd == "delivery" && args.size() > 1) {
        DeliveryInfo di;
        s = node.delivery(args[1].c_str(), &di);
        print_status("delivery", s);
        static const char* names[] = {"queued", "processed", "refused", "unknown"};
        if (s.ok()) printf("state=%s reason=%s retry_after=%u\n", names[static_cast<int>(di.state)], di.reason, di.retry_after_s);
        rc = s.ok() ? 0 : 1;
    } else if (cmd == "serve") {
        int seconds = 300;
        if (args.size() > 2 && args[1] == "--seconds") seconds = atoi(args[2].c_str());
        uint64_t deadline = now_ms() + static_cast<uint64_t>(seconds) * 1000;
        printf("%s serving aid=%s for %d s\n", stamp().c_str(), node.aid(), seconds);
        fflush(stdout);
        while (now_ms() < deadline) {
            int handled = 0;
            bool more = false;
            s = node.poll(&handled, &more);
            if (!s.ok() || handled) print_status("poll", s);
            answer_calls(node, h);
            fflush(stdout);
            if (!more) std::this_thread::sleep_for(std::chrono::seconds(2));
        }
    } else {
        return usage();
    }
    if (verbose) fprintf(stderr, "requests=%d sent=%llu received=%llu\n", tr.requests, tr.sent_bytes, tr.received_bytes);
    return rc;
}
