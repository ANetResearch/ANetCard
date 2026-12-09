// Host test for firmware/main/avatar.cc, built against the real gfx.h and a
// framebuffer stub (gfx_stub.cc).
//
//   avatar_test MANIFEST OUT_DIR
//
// MANIFEST is build/avatar/manifest.txt from tools/make_avatar.py: one
// "<tag> <code>" per line. Every code is rendered at 140 and 32 px to
// OUT_DIR/<tag>-<size>.ppm for tools/avatar_host/compare.py. The test also
// checks the text code (round trips, tolerance, rejection), unknown values,
// origin and clip handling and the blink, and estimates the device cost from
// operation counts. Exit status 1 on any failure.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "avatar.h"
#include "gfx.h"

namespace gfx_stats {
extern uint64_t mask_zero, mask_full, mask_partial, fill_pixels, mask_calls, fill_calls;
}

namespace {

int failures = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);               \
            ++failures;                                                                \
        }                                                                              \
    } while (0)

std::vector<gfx::Color> Snapshot(int x, int y, int w, int h) {
    std::vector<gfx::Color> out;
    const gfx::Color* fb = gfx::Framebuffer();
    for (int r = 0; r < h; ++r) {
        for (int c = 0; c < w; ++c) out.push_back(fb[(y + r) * gfx::kWidth + x + c]);
    }
    return out;
}

std::vector<gfx::Color> Render(const avatar::Code& code, int size, int x = 0, int y = 0) {
    gfx::ResetView();
    gfx::Clear(gfx::kBlack);
    avatar::Draw(code, x, y, size, gfx::kBlack);
    return Snapshot(x, y, size, size);
}

void WritePpm(const std::string& path, const std::vector<gfx::Color>& px, int size) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        std::printf("cannot write %s\n", path.c_str());
        ++failures;
        return;
    }
    std::fprintf(f, "P6\n%d %d\n255\n", size, size);
    for (gfx::Color c : px) {
        const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        const unsigned char rgb[3] = {static_cast<unsigned char>((r << 3) | (r >> 2)),
                                      static_cast<unsigned char>((g << 2) | (g >> 4)),
                                      static_cast<unsigned char>((b << 3) | (b >> 2))};
        std::fwrite(rgb, 1, 3, f);
    }
    std::fclose(f);
}

std::string Enc(const avatar::Code& c) {
    char buf[avatar::kCodeChars];
    const int n = avatar::Encode(c, buf);
    CHECK(n == static_cast<int>(std::strlen(buf)) && n <= 15);
    return buf;
}

void TestCodes() {
    const avatar::Code def = avatar::Default();
    CHECK(Enc(def) == "a1-");
    avatar::Code c{};
    CHECK(avatar::Decode("a1-", &c) && c == def);
    CHECK(avatar::Decode("A1-", &c) && c == def);

    std::mt19937 rng(7);
    for (int i = 0; i < 20000; ++i) {
        avatar::Code a{};
        a.v[0] = avatar::kVersion;
        for (int k = 1; k < 8; ++k) a.v[k] = static_cast<uint8_t>(rng() % (i % 3 == 0 ? 256 : 16));
        const std::string s = Enc(a);
        avatar::Code b{};
        CHECK(avatar::Decode(s.c_str(), &b) && b == a);
        // Allowed characters only: URL and JSON safe.
        for (char ch : s) CHECK((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || ch == '-');
        if (failures > 20) return;
    }
    // Tolerant reading: upper case, i/l as 1, o as 0, and an explicit length.
    avatar::Code x{}, y{};
    CHECK(avatar::Decode("a1-0g04", &x));
    CHECK(avatar::Decode("A1-OG04", &y) && x == y);
    CHECK(avatar::Decode("a1-0g04 and more text", &y, 7) && x == y);
    CHECK(avatar::Decode("a1-1", &x) && avatar::Decode("a1-l", &y) && x == y && avatar::Decode("a1-I", &y) && x == y);
    // Rejected: wrong prefix, version 0, characters outside the alphabet, too long.
    const char* bad[] = {"", "a", "a1", "b1-", "a1_0", "a0-", "a1-u", "a1-0000000000000", "a1-0g!4", "a1- 0"};
    for (const char* s : bad) {
        avatar::Code keep = avatar::Default();
        keep.v[3] = 5;
        avatar::Code before = keep;
        CHECK(!avatar::Decode(s, &keep));
        CHECK(keep == before);
    }
    CHECK(!avatar::Decode(nullptr, &x));
    // A newer version keeps its fields.
    CHECK(avatar::Decode("a2-0g", &x) && x.v[0] == 2 && Enc(x) == "a2-0g");
}

void TestCatalogue() {
    using avatar::Category;
    const Category all[] = {Category::kPalette, Category::kStyle, Category::kHat,
                            Category::kEyewear, Category::kFace,  Category::kNeck};
    const char* cats[] = {"配色", "风格", "头饰", "眼镜", "面部", "颈部"};
    for (int i = 0; i < 6; ++i) {
        CHECK(std::strcmp(avatar::CategoryName(all[i]), cats[i]) == 0);
        CHECK(avatar::Count(all[i]) >= 2);
        for (int k = 0; k < avatar::Count(all[i]); ++k) CHECK(avatar::Name(all[i], k) && avatar::Name(all[i], k)[0]);
        CHECK(std::strcmp(avatar::Name(all[i], 250), avatar::Name(all[i], 0)) == 0);
        CHECK(std::strcmp(avatar::Name(all[i], -1), avatar::Name(all[i], 0)) == 0);
    }
    for (int i = 2; i < 6; ++i) CHECK(std::strcmp(avatar::Name(all[i], 0), "无") == 0);
    avatar::Code c = avatar::Default();
    avatar::Set(&c, Category::kNeck, 3);
    CHECK(avatar::Get(c, Category::kNeck) == 3 && c.v[6] == 3);
    std::printf("catalogue:");
    for (int i = 0; i < 6; ++i) std::printf(" %s %d", avatar::CategoryName(all[i]), avatar::Count(all[i]));
    std::printf("\n");
}

void TestUnknownValues() {
    const avatar::Code base = avatar::Default();
    const auto plain = Render(base, 64);
    for (int field = 1; field < 7; ++field) {
        for (int value : {avatar::Count(static_cast<avatar::Category>(field - 1)), 99, 255}) {
            avatar::Code c = base;
            c.v[field] = static_cast<uint8_t>(value);
            CHECK(Render(c, 64) == plain);
        }
    }
    avatar::Code spare = base;
    spare.v[7] = 200;
    CHECK(Render(spare, 64) == plain);
}

void TestViewAndBlink(const avatar::Code& code) {
    // Origin: drawing at (0, 0) with the origin moved equals drawing at the offset.
    gfx::ResetView();
    gfx::Clear(gfx::kBlack);
    avatar::Draw(code, 40, 10, 140, gfx::kBlack);
    const auto direct = Snapshot(40, 10, 140, 140);
    gfx::Clear(gfx::kBlack);
    gfx::SetOrigin(40, 10);
    avatar::Draw(code, 0, 0, 140, gfx::kBlack);
    gfx::ResetView();
    CHECK(Snapshot(40, 10, 140, 140) == direct);
    // Clip: nothing outside, partly off-screen positions are safe.
    gfx::Clear(gfx::kBlack);
    gfx::SetClip({50, 20, 60, 60});
    avatar::Draw(code, 40, 10, 140, gfx::kWhite);
    gfx::ResetView();
    const auto all = Snapshot(0, 0, gfx::kWidth, gfx::kHeight);
    bool outside = false;
    for (int y = 0; y < gfx::kHeight; ++y) {
        for (int x = 0; x < gfx::kWidth; ++x) {
            const bool in = x >= 50 && x < 110 && y >= 20 && y < 80;
            if (!in && all[y * gfx::kWidth + x] != gfx::kBlack) outside = true;
        }
    }
    CHECK(!outside);
    for (int x : {-100, -60, 250, 300}) avatar::Draw(code, x, x / 3, 150, gfx::kBlack);
    // Sizes are clamped and every size renders.
    for (int s = 10; s <= 170; ++s) avatar::Draw(code, 0, 0, s, gfx::kBlack);
    // Blink: some instant differs from the still image, most do not.
    const auto still = Render(code, 100);
    int closed = 0;
    for (uint32_t t = 0; t < 4200; t += 10) {
        gfx::Clear(gfx::kBlack);
        avatar::Draw(code, 0, 0, 100, gfx::kBlack, t);
        if (Snapshot(0, 0, 100, 100) != still) ++closed;
    }
    std::printf("blink: %d of 420 instants differ from the still image\n", closed);
    CHECK(closed > 0 && closed < 40);
}

struct Entry {
    std::string tag, code;
};

std::vector<Entry> ReadManifest(const char* path) {
    std::vector<Entry> out;
    FILE* f = std::fopen(path, "r");
    if (!f) return out;
    char tag[256], code[64];
    while (std::fscanf(f, "%255s %63s", tag, code) == 2) out.push_back({tag, code});
    std::fclose(f);
    return out;
}

// Device cost model: cycles per counted operation on the 160 MHz RISC-V core.
// The coefficients are instruction counts of the inner loops in the RV32 build
// (riscv32-esp-elf-g++ -O2; e.g. Resolve is 6 instructions per pixel, gfx::Mask
// 6 per skipped pixel, about 17 per opaque one and 50 per blended one), and the
// total carries a 1.3 margin for taken branches, load-use and divider stalls.
double Cycles(const avatar::Profile& p) {
    using namespace gfx_stats;
    const double c = p.shapes * 300.0    // shape setup, bounds, palette lookup
                     + p.strips * 150.0  // strip setup
                     + p.vertices * 14.0 // vertex load and transform, per strip
                     + p.edges * 60.0    // slope division and first x
                     + p.edge_tests * 5.0  // active-edge test per sample line
                     + p.crossings * 12.0  // crossing store, x step, insertion sort
                     + p.spans * 30.0      // span coverage into the difference row
                     + p.pixels * 9.0      // prefix sum, clearing, run scan
                     + mask_zero * 6.0 + mask_full * 17.0 + mask_partial * 50.0 + mask_calls * 45.0
                     + fill_pixels * 1.5 + fill_calls * 70.0;
    return c * 1.3;
}

void ResetCounts() {
    avatar::g_profile = {};
    gfx_stats::mask_zero = gfx_stats::mask_full = gfx_stats::mask_partial = gfx_stats::fill_pixels = 0;
    gfx_stats::mask_calls = gfx_stats::fill_calls = 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: %s MANIFEST OUT_DIR\n", argv[0]);
        return 2;
    }
    TestCodes();
    TestCatalogue();
    TestUnknownValues();

    const std::vector<Entry> entries = ReadManifest(argv[1]);
    CHECK(!entries.empty());
    double worst_ms = 0, sum_ms = 0, host_us = 0;
    std::string worst_tag;
    int count = 0;
    avatar::Code busiest = avatar::Default();
    for (const Entry& e : entries) {
        avatar::Code code{};
        CHECK(avatar::Decode(e.code.c_str(), &code));
        CHECK(Enc(code) == e.code);
        for (int size : {140, 32}) {
            ResetCounts();
            const auto px = Render(code, size);
            WritePpm(std::string(argv[2]) + "/" + e.tag + "-" + std::to_string(size) + ".ppm", px, size);
            if (size != 140) continue;
            const double ms = Cycles(avatar::g_profile) / 160e3;
            sum_ms += ms;
            ++count;
            if (ms > worst_ms) {
                worst_ms = ms;
                worst_tag = e.tag;
                busiest = code;
            }
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 20; ++i) avatar::Draw(code, 0, 0, 140, gfx::kBlack);
            host_us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 20;
        }
    }
    TestViewAndBlink(busiest);
    // Estimated device time at the sizes the firmware uses (list rows, celebration, editor).
    for (int size : {34, 64, 120, 140}) {
        double sum = 0, worst = 0;
        std::string name;
        for (const Entry& e : entries) {
            avatar::Code code{};
            avatar::Decode(e.code.c_str(), &code);
            ResetCounts();
            Render(code, size);
            const double ms = Cycles(avatar::g_profile) / 160e3;
            sum += ms;
            if (ms > worst) {
                worst = ms;
                name = e.tag;
            }
        }
        if (!entries.empty())
            std::printf("estimated device time at %3d px: mean %.2f ms, worst %.2f ms (%s)\n", size,
                        sum / entries.size(), worst, name.c_str());
    }
    if (count) {
        ResetCounts();
        Render(busiest, 140);
        const avatar::Profile& p = avatar::g_profile;
        std::printf("rendered %zu codes at 140 and 32 px\n", entries.size());
        std::printf("estimated device time at 140 px: mean %.2f ms, worst %.2f ms (%s); host %.0f us mean\n",
                    sum_ms / count, worst_ms, worst_tag.c_str(), host_us / count);
        std::printf("worst case counts: %u shapes, %u strips, %u vertices, %u edges, %u edge tests, %u crossings, "
                    "%u spans, %u strip pixels, %u direct rows; Mask %llu calls, %llu zero, %llu full, %llu partial; "
                    "Fill %llu calls, %llu px\n",
                    p.shapes, p.strips, p.vertices, p.edges, p.edge_tests, p.crossings, p.spans, p.pixels, p.direct_rows,
                    static_cast<unsigned long long>(gfx_stats::mask_calls),
                    static_cast<unsigned long long>(gfx_stats::mask_zero),
                    static_cast<unsigned long long>(gfx_stats::mask_full),
                    static_cast<unsigned long long>(gfx_stats::mask_partial),
                    static_cast<unsigned long long>(gfx_stats::fill_calls),
                    static_cast<unsigned long long>(gfx_stats::fill_pixels));
    }
    std::printf(failures ? "FAILED: %d checks\n" : "all checks passed\n", failures);
    return failures ? 1 : 0;
}
