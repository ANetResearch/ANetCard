// Host test of the smiley animation player (firmware/main/uianim.cc,
// unchanged) against the real uianim pack and against damaged packs.
//
// The pack is "mapped" the way the flash cache maps it on the card, except
// that the mapping ends at an inaccessible page right after the pack: any
// read past the pack faults, as a read of an unmapped flash page does on the
// card ("Cache error / Cache access error"). Each case runs in a child
// process, so a fault is reported as a failed case, not as a crash of the
// test.
//
//   uianim_test <uianim.bin>
//
// Cases:
//   decode     every frame of every animation, through Update and Progress,
//              equals an independent reference decoder
//   boundary   for every loop and "in" + loop state at each size, a single
//              update to every microsecond within 3 ms of the loop's end
//              shows a frame inside the animation; the update that crashed
//              0.6.0 (3999.99976 ms into the 4000 ms, 120-frame idle loop)
//   random     two million updates per size with the UI's frame times and
//              random state changes: the frame always lies inside its
//              animation, and sampled pictures equal the reference
//   damaged    entries with offsets past their end, out of order, without
//              frames or duration, misaligned or reaching past the pack are
//              skipped; RLE data and rectangle headers cut short by the end
//              of a frame are decoded without reading past it
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include "esp_partition.h"
#include "gfx.h"
#include "uianim.h"

namespace {

using Bytes = std::vector<uint8_t>;

int checks = 0;
int failures = 0;

#define CHECK(cond)                                                                   \
    do {                                                                              \
        ++checks;                                                                     \
        if (!(cond)) {                                                                \
            ++failures;                                                               \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                             \
    } while (0)

// ------------------------------------------------------------ partition ----

constexpr uint32_t kPartitionSize = 0xC0000;
Bytes partition_image;   // the partition's content: the pack, then erased flash
esp_partition_t partition_info;

uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t U32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }

void SetPack(const Bytes& pack) {
    partition_image.assign(kPartitionSize, 0xFF);
    std::copy(pack.begin(), pack.end(), partition_image.begin());
}

// Last frame picture handed to gfx::BlitIndexed (Player::Draw).
Bytes drawn;
int drawn_side = 0;

}  // namespace

const esp_partition_t* esp_partition_find_first(esp_partition_type_t, esp_partition_subtype_t subtype,
                                                const char* label) {
    if (subtype != 0x41 || std::strcmp(label, "uianim") != 0 || partition_image.empty()) return nullptr;
    partition_info.type = ESP_PARTITION_TYPE_DATA;
    partition_info.subtype = 0x41;
    partition_info.address = 0xB60000;
    partition_info.size = kPartitionSize;
    std::snprintf(partition_info.label, sizeof(partition_info.label), "uianim");
    return &partition_info;
}

esp_err_t esp_partition_read(const esp_partition_t*, size_t src_offset, void* dst, size_t size) {
    if (src_offset > partition_image.size() || size > partition_image.size() - src_offset) return ESP_FAIL;
    std::memcpy(dst, partition_image.data() + src_offset, size);
    return ESP_OK;
}

esp_err_t esp_partition_mmap(const esp_partition_t*, size_t offset, size_t size, esp_partition_mmap_memory_t,
                             const void** out_ptr, esp_partition_mmap_handle_t* out_handle) {
    if (offset > partition_image.size() || size > partition_image.size() - offset) return ESP_ERR_INVALID_SIZE;
    // The mapped bytes end where an inaccessible page begins (the start
    // stays 4-byte aligned, as flash pages are).
    const size_t page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    const size_t slack = (4 - size % 4) % 4;
    const size_t body = (size + slack + page - 1) / page * page;
    auto* region = static_cast<uint8_t*>(mmap(nullptr, body + page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (region == MAP_FAILED) return ESP_ERR_NO_MEM;
    uint8_t* start = region + body - size - slack;
    std::memcpy(start, partition_image.data() + offset, size);
    std::memset(start + size, 0xFF, slack);
    mprotect(region + body, page, PROT_NONE);
    *out_ptr = start;
    *out_handle = 1;
    return ESP_OK;
}

namespace gfx {
void BlitIndexed(int, int, int w, int h, const uint8_t* index, const Color*) {
    drawn.assign(index, index + w * h);
    drawn_side = w;
}
void BlitScaledIndexed(int, int, int, int, const uint8_t*, const Color*, int, int) {}
}  // namespace gfx

namespace {

// ------------------------------------------------------ reference decoder ----
// Written from the format (tools/make_uianim.py), checked with vectors.

struct RefAnim {
    std::string name;
    int side = 0, frames = 0, duration_ms = 0;
    bool keyframes = false;
    std::vector<Bytes> pictures;   // every frame as palette indices
};

std::vector<RefAnim> ReadPack(const Bytes& pack) {
    std::vector<RefAnim> out;
    const int count = U16(&pack.at(6));
    for (int i = 0; i < count; ++i) {
        const uint8_t* e = &pack.at(8 + 24 * i);
        const uint32_t offset = U32(e + 16);
        const uint8_t* a = &pack.at(offset);
        RefAnim r;
        r.name.assign(reinterpret_cast<const char*>(e), strnlen(reinterpret_cast<const char*>(e), 16));
        r.side = U16(a + 4);
        r.frames = U16(a + 8);
        r.duration_ms = U16(a + 10);
        r.keyframes = U16(a + 14) & 1;
        Bytes canvas(r.side * r.side, 0);
        for (int f = 0; f < r.frames; ++f) {
            if (r.keyframes) std::fill(canvas.begin(), canvas.end(), 0);
            const uint32_t from = U32(a + 532 + 4 * f), to = U32(a + 532 + 4 * (f + 1));
            Bytes rec(pack.begin() + offset + from, pack.begin() + offset + to);
            size_t q = 4;
            for (int rect = 0; rect < rec.at(3); ++rect) {
                const int rx = U16(&rec.at(q)), ry = U16(&rec.at(q + 2)), rw = U16(&rec.at(q + 4)), rh = U16(&rec.at(q + 6));
                q += 8;
                int done = 0;
                auto put = [&](uint8_t v) {
                    canvas.at((ry + done / rw) * r.side + rx + done % rw) = v;
                    ++done;
                };
                while (done < rw * rh) {
                    const uint8_t code = rec.at(q++);
                    if (code < 0x80) {
                        for (int k = 0; k <= code; ++k) put(rec.at(q++));
                    } else if (code < 0xC0) {
                        const uint8_t v = rec.at(q++);
                        for (int k = 0; k < code - 0x7F; ++k) put(v);
                    } else {
                        done += code - 0xBF;
                    }
                }
            }
            r.pictures.push_back(canvas);
        }
        out.push_back(r);
    }
    return out;
}

const RefAnim* RefFind(const std::vector<RefAnim>& ref, const std::string& name) {
    for (const RefAnim& r : ref) {
        if (r.name == name) return &r;
    }
    return nullptr;
}

Bytes Picture(const uianim::Player& player) {
    drawn.clear();
    player.Draw(0, 0);
    return drawn;
}

const char* const kSizes[] = {"lg", "md", "sm"};

// The states with a loop, and the states that play once and hold.
std::vector<std::string> States(const std::vector<RefAnim>& ref, const char* size, const char* part) {
    std::vector<std::string> out;
    const std::string prefix = std::string(size) + "_";
    for (const RefAnim& r : ref) {
        if (r.name.compare(0, prefix.size(), prefix) != 0) continue;
        const size_t cut = r.name.rfind('_');
        if (r.name.substr(cut + 1) != part) continue;
        out.push_back(r.name.substr(prefix.size(), cut - prefix.size()));
    }
    return out;
}

// ------------------------------------------------------------------ cases ----

void CaseDecode(const std::vector<RefAnim>& ref) {
    CHECK(uianim::Init() == ESP_OK);
    int frames = 0;
    for (const char* size : kSizes) {
        uianim::Player player(size);
        for (const RefAnim& r : ref) {
            if (r.name.compare(0, 3, std::string(size) + "_") != 0) continue;
            const size_t cut = r.name.rfind('_');
            const std::string state = r.name.substr(3, cut - 3), part = r.name.substr(cut + 1);
            CHECK(uianim::Size(uianim::Find(r.name.c_str())) == r.side);
            if (part == "p") {
                // Progress: forward, backward and every frame on its own.
                for (int f = 0; f < r.frames; ++f) {
                    player.Progress(state.c_str(), r.frames > 1 ? static_cast<float>(f) / (r.frames - 1) : 0.0f);
                    CHECK(player.Frame() == f && Picture(player) == r.pictures[f]);
                    ++frames;
                }
                for (int f = r.frames - 1; f >= 0; --f) {
                    player.Progress(state.c_str(), r.frames > 1 ? static_cast<float>(f) / (r.frames - 1) : 0.0f);
                    CHECK(player.Frame() == f && Picture(player) == r.pictures[f]);
                }
                player.Progress(state.c_str(), NAN);
                CHECK(player.Frame() == 0);
                player.Progress(state.c_str(), 7.0f);
                CHECK(player.Frame() == r.frames - 1);
                continue;
            }
            if (part == "loop" && RefFind(ref, std::string(size) + "_" + state + "_in")) {
                // Reached after the "in": played through below with it.
                continue;
            }
            // "in" (then the loop, if any) or a loop alone: frame k is shown
            // from k * duration / frames.
            player.Play(state.c_str(), true);
            const RefAnim* loop = part == "in" ? RefFind(ref, std::string(size) + "_" + state + "_loop") : nullptr;
            const uint32_t length = static_cast<uint32_t>(r.duration_ms) * 1000u;
            uint32_t clock = 0;
            for (int f = 0; f < r.frames; ++f) {
                const uint32_t at = static_cast<uint32_t>((static_cast<uint64_t>(f) * length + r.frames - 1) / r.frames);
                if (at > clock) player.Update((at - clock) / 1e6f);
                clock = std::max(clock, at);
                CHECK(player.Frame() == f && player.Frames() == r.frames && Picture(player) == r.pictures[f]);
                ++frames;
            }
            // The end of the animation: the loop's first frame, or the last
            // frame held, also after a long time.
            player.Update((length - clock) / 1e6f);
            if (loop) {
                CHECK(player.Frame() == 0 && player.Frames() == loop->frames && Picture(player) == loop->pictures[0]);
                const uint32_t loop_length = static_cast<uint32_t>(loop->duration_ms) * 1000u;
                uint32_t loop_clock = 0;
                for (int f = 1; f < loop->frames; ++f) {
                    const uint32_t at = static_cast<uint32_t>((static_cast<uint64_t>(f) * loop_length + loop->frames - 1) /
                                                              loop->frames);
                    player.Update((at - loop_clock) / 1e6f);
                    loop_clock = at;
                    CHECK(player.Frame() == f && Picture(player) == loop->pictures[f]);
                    ++frames;
                }
                player.Update((loop_length - loop_clock) / 1e6f);   // wraps to frame 0
                CHECK(player.Frame() == 0 && Picture(player) == loop->pictures[0]);
            } else if (part == "loop") {
                CHECK(player.Frame() == 0 && Picture(player) == r.pictures[0]);
            } else {
                CHECK(player.Frame() == r.frames - 1 && player.Settled());
                for (int k = 0; k < 100; ++k) player.Update(59.0f);   // 98 minutes: the clock stays bounded
                CHECK(player.Frame() == r.frames - 1 && player.Settled() && Picture(player) == r.pictures.back());
            }
        }
    }
    std::printf("decode: %d frames equal the reference\n", frames);
}

void CaseBoundary(const std::vector<RefAnim>& ref) {
    CHECK(uianim::Init() == ESP_OK);
    int updates = 0;
    for (const char* size : kSizes) {
        uianim::Player player(size);
        for (const std::string& state : States(ref, size, "loop")) {
            const RefAnim* in = RefFind(ref, std::string(size) + "_" + state + "_in");
            const RefAnim* loop = RefFind(ref, std::string(size) + "_" + state + "_loop");
            const uint32_t loop_us = static_cast<uint32_t>(loop->duration_ms) * 1000u;
            player.Play(state.c_str(), true);
            if (in) {
                for (int ms = 0; ms < in->duration_ms; ++ms) player.Update(0.001f);   // now at the loop's start
            }
            CHECK(player.Frames() == loop->frames && player.Frame() == 0);
            // 1 ms steps to 3 ms before the loop's end, then 1 us steps to
            // 3 ms after it: every clock value near the wrap.
            uint32_t clock = 0;
            for (; clock + 3000 < loop_us; clock += 1000) player.Update(0.001f);
            for (; clock <= loop_us + 3000; ++clock, player.Update(1e-6f)) {
                const int expect = static_cast<int>(static_cast<uint64_t>(clock % loop_us) * loop->frames / loop_us);
                CHECK(player.Frames() == loop->frames && player.Frame() == expect);
                ++updates;
            }
        }
    }
    // The update that crashed 0.6.0 on the lock page: the float clock reached
    // 3999.999756 ms, which divided by the 33.333332 ms period gives 120.0,
    // the frame after the last; the decoder then read offsets[121].
    uianim::Player face("lg");
    face.Play("idle", true);
    CHECK(face.Frames() == 120);
    face.Update(3.99999976f);
    CHECK(face.Frame() >= 0 && face.Frame() < 120);
    for (int k = 0; k < 119; ++k) face.Update(0.033333332f);
    face.Update(0.0333332f);
    CHECK(face.Frame() >= 0 && face.Frame() < 120);
    std::printf("boundary: %d clock values near the loop ends, and the 0.6.0 update, show frames inside the animations\n",
                updates);
}

void CaseRandom(const std::vector<RefAnim>& ref) {
    CHECK(uianim::Init() == ESP_OK);
    std::mt19937_64 rng(20261212);
    long sampled = 0, wraps = 0;
    for (const char* size : kSizes) {
        uianim::Player player(size);
        std::vector<std::string> states = States(ref, size, "loop");
        for (const std::string& s : States(ref, size, "in")) {
            if (std::find(states.begin(), states.end(), s) == states.end()) states.push_back(s);
        }
        player.Play("idle", true);
        int last = 0;
        for (long step = 0; step < 2000000; ++step) {
            if (rng() % 4000 == 0) player.Play(states[rng() % states.size()].c_str(), true);
            // The UI's frame time: microseconds since the last frame over
            // 1e6f, at most 50 ms; mostly short idle waits, some long frames.
            const int64_t us = rng() % 8 == 0 ? static_cast<int64_t>(rng() % 50001) : static_cast<int64_t>(rng() % 9000);
            const float dt = std::clamp(static_cast<float>(us) / 1e6f, 0.0f, 0.05f);
            player.Update(dt);
            const int frame = player.Frame();
            if (!(frame >= 0 && frame < player.Frames())) {
                CHECK(frame >= 0 && frame < player.Frames());
                break;
            }
            if (frame < last) ++wraps;
            last = frame;
            if (step % 9973 == 0) {
                // The picture equals the reference frame of the "in" or the
                // loop of the state shown (whichever has the frame count).
                const std::string base = std::string(size) + "_" + player.State();
                const Bytes picture = Picture(player);
                bool match = false;
                for (const char* part : {"_in", "_loop"}) {
                    const RefAnim* r = RefFind(ref, base + part);
                    if (r && r->frames == player.Frames() && r->pictures[frame] == picture) match = true;
                }
                CHECK(match);
                ++sampled;
            }
        }
    }
    std::printf("random: 6,000,000 updates inside the animations (%ld restarts), %ld pictures equal the reference\n", wraps,
                sampled);
}

// --------------------------------------------------------- damaged packs ----

// A pack of the given entries (name, blob), laid out as make_uianim.py does,
// with extra directory entries (name, offset, size) listed after them.
struct Listed {
    std::string name;
    uint32_t offset, size;
};
Bytes MakePack(const std::vector<std::pair<std::string, Bytes>>& entries, const std::vector<Listed>& extra = {}) {
    const size_t listed = entries.size() + extra.size();
    Bytes pack = {'A', 'N', 'B', 'P', 1, 0, static_cast<uint8_t>(listed), 0};
    auto list = [&](const std::string& name, uint32_t offset, uint32_t size) {
        uint8_t e[24] = {};
        std::memcpy(e, name.data(), std::min<size_t>(16, name.size()));
        for (int k = 0; k < 4; ++k) {
            e[16 + k] = static_cast<uint8_t>(offset >> (8 * k));
            e[20 + k] = static_cast<uint8_t>(size >> (8 * k));
        }
        pack.insert(pack.end(), e, e + 24);
    };
    const size_t pos = (8 + 24 * listed + 3) & ~size_t(3);
    Bytes body;
    for (const auto& [name, blob] : entries) {
        while ((pos + body.size()) % 4) body.push_back(0);
        list(name, static_cast<uint32_t>(pos + body.size()), static_cast<uint32_t>(blob.size()));
        body.insert(body.end(), blob.begin(), blob.end());
    }
    for (const Listed& e : extra) list(e.name, e.offset, e.size);
    pack.resize(pos, 0);
    pack.insert(pack.end(), body.begin(), body.end());
    return pack;
}

void Put16(Bytes& b, size_t at, uint32_t v) {
    b.at(at) = static_cast<uint8_t>(v);
    b.at(at + 1) = static_cast<uint8_t>(v >> 8);
}
void Put32(Bytes& b, size_t at, uint32_t v) {
    for (int k = 0; k < 4; ++k) b.at(at + k) = static_cast<uint8_t>(v >> (8 * k));
}

// An animation blob: side x side, the given frame records, 33 ms a frame.
Bytes MakeAnim(int side, const std::vector<Bytes>& records, bool keyframes = false) {
    const int frames = static_cast<int>(records.size());
    Bytes blob(532 + 4 * (frames + 1), 0);
    std::memcpy(blob.data(), "ANIM", 4);
    Put16(blob, 4, side);
    Put16(blob, 6, side);
    Put16(blob, 8, frames);
    Put16(blob, 10, frames * 33 + 1);
    Put16(blob, 12, 2);
    Put16(blob, 14, keyframes ? 1 : 0);
    uint32_t pos = static_cast<uint32_t>(blob.size());
    for (int f = 0; f < frames; ++f) {
        Put32(blob, 532 + 4 * f, pos);
        pos += static_cast<uint32_t>(records[f].size());
    }
    Put32(blob, 532 + 4 * frames, pos);
    for (const Bytes& r : records) blob.insert(blob.end(), r.begin(), r.end());
    return blob;
}

// One rectangle over the whole side, filled by a run of value 1.
Bytes FullFrame(int side) {
    Bytes r = {0, 0, 1, 1};
    const uint8_t rect[8] = {0, 0, 0, 0, static_cast<uint8_t>(side), 0, static_cast<uint8_t>(side), 0};
    r.insert(r.end(), rect, rect + 8);
    for (int left = side * side; left > 0; left -= 64) r.insert(r.end(), {0xBF, 1});
    return r;
}

void CaseDamaged() {
    const Bytes good = MakeAnim(28, {FullFrame(28), FullFrame(28)});
    std::vector<std::pair<std::string, Bytes>> entries;
    entries.emplace_back("sm_idle_loop", good);

    Bytes past_end = good;   // the last offset beyond the entry
    Put32(past_end, 532 + 8, static_cast<uint32_t>(past_end.size()) + 1);
    entries.emplace_back("sm_e1_loop", past_end);
    Bytes disorder = good;   // frame 1 starts before frame 0
    Put32(disorder, 532 + 4, 100);
    entries.emplace_back("sm_e2_loop", disorder);
    Bytes no_frames = good;
    Put16(no_frames, 8, 0);
    entries.emplace_back("sm_e3_loop", no_frames);
    Bytes no_time = good;
    Put16(no_time, 10, 0);
    entries.emplace_back("sm_e4_loop", no_time);
    Bytes many = good;   // more frames than the offsets table holds
    Put16(many, 8, 3);
    entries.emplace_back("sm_e5_loop", many);
    Bytes magic = good;
    magic[0] = 'X';
    entries.emplace_back("sm_e6_loop", magic);

    // The last entry ends at the end of the mapping: its frames are cut
    // short. Frame 0: a literal run of 128 values with 3 left; frame 1: a
    // run code without its value; frame 2: a rectangle header of 5 bytes.
    Bytes cut0 = {0, 0, 1, 1, 0, 0, 0, 0, 28, 0, 28, 0, 0x7F, 1, 2, 3};
    Bytes cut1 = {0, 0, 1, 1, 0, 0, 0, 0, 28, 0, 28, 0, 0xBF};
    Bytes cut2 = {0, 0, 1, 2, 0, 0, 0, 0, 1};
    entries.emplace_back("sm_cut_loop", MakeAnim(28, {cut0, cut1, cut2}));
    // Two entries the directory places badly: misaligned, and reaching past
    // the partition.
    const uint32_t directory_end = 8 + 24 * static_cast<uint32_t>(entries.size() + 2);
    SetPack(MakePack(entries, {{"sm_e7_loop", directory_end + 1, static_cast<uint32_t>(good.size())},
                               {"sm_e8_loop", 0x100, kPartitionSize}}));

    CHECK(uianim::Init() == ESP_OK);
    CHECK(uianim::Find("sm_idle_loop") != nullptr && uianim::Find("sm_cut_loop") != nullptr);
    for (const char* name : {"sm_e1_loop", "sm_e2_loop", "sm_e3_loop", "sm_e4_loop", "sm_e5_loop", "sm_e6_loop",
                             "sm_e7_loop", "sm_e8_loop"}) {
        CHECK(uianim::Find(name) == nullptr);
    }
    uianim::Player player("sm");
    player.Play("idle", true);
    player.Update(0.04f);
    CHECK(player.Frame() == 1 && Picture(player) == Bytes(28 * 28, 1));
    player.Play("cut", true);
    for (int k = 0; k < 400; ++k) {
        player.Update(0.005f);
        CHECK(player.Frame() >= 0 && player.Frame() < 3);
    }
    const Bytes picture = Picture(player);
    CHECK(picture.size() == 28 * 28);
    std::printf("damaged: 8 bad entries skipped; frames cut short decoded within the mapping\n");
}

// Runs a case in a child process: a fault is a failed case.
bool Run(const char* name, const std::function<void()>& body) {
    std::fflush(stdout);
    const pid_t child = fork();
    if (child == 0) {
        body();
        std::fflush(stdout);
        std::fprintf(stderr, "%s: %d checks, %d failures\n", name, checks, failures);
        _exit(failures ? 1 : 0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    if (WIFSIGNALED(status)) {
        std::printf("%s: FAILED, killed by signal %d (%s)\n", name, WTERMSIG(status), strsignal(WTERMSIG(status)));
        return false;
    }
    if (WEXITSTATUS(status) != 0) {
        std::printf("%s: FAILED\n", name);
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <uianim.bin>\n", argv[0]);
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    const Bytes pack((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (pack.size() < 8 || std::memcmp(pack.data(), "ANBP", 4) != 0) {
        std::fprintf(stderr, "%s: not a uianim pack\n", argv[1]);
        return 2;
    }
    const std::vector<RefAnim> ref = ReadPack(pack);
    std::printf("pack: %zu bytes, %zu animations\n", pack.size(), ref.size());
    int failed = 0;
    SetPack(pack);
    failed += !Run("decode", [&] { CaseDecode(ref); });
    failed += !Run("boundary", [&] { CaseBoundary(ref); });
    failed += !Run("random", [&] { CaseRandom(ref); });
    failed += !Run("damaged", [] { CaseDamaged(); });
    std::printf("uianim host test: %s\n", failed ? "FAILED" : "all cases passed");
    return failed ? 1 : 0;
}
