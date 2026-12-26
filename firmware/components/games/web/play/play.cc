// The whole of "Tidings" for a browser: the same sources as in the card, compiled to WebAssembly by build.sh. This file stands where main/arcade_page.cc stands on the card: it
// hands the game the keys and the readings of the motion sensor, and hands the page pixels, samples, pulses and what is to be saved. The page is index.html.
#include <cstring>
#include <memory>

#include "../../src/angler/app.h"
#include "games/fine.h"
#include "games/keep.h"
#include "games/sound.h"

#define PAGE(name) __attribute__((import_module("page"), import_name(#name)))
extern "C" {
const uint8_t* games_pack = nullptr; uint32_t games_pack_size = 0;
PAGE(rumble) void page_rumble(int ms);
PAGE(load) int page_load(const char* name, void* to, int most);
PAGE(save) int page_save(const char* name, const void* data, int n);
PAGE(clock) int page_clock();                                       // minutes since 1970, as the clock on the wall shows them
PAGE(chinese) int page_chinese();
PAGE(picture) void page_picture(const uint8_t* png, int n);
}
namespace {
using namespace games;
Mixer mixer; Motion swing[64]; int swings = 0; Hands hands; uint32_t shown[320 * 172]; float lamp[6]; int16_t samples[4096]; Sink::Picture kept = Sink::Picture::kNone;

struct Page final : Sink, HandSource {
    void Sound(const char* name, int n) override { Tone t[2]; const int count = Resolve(name, n, 1, t); for (int i = 0; i < count; ++i) if (const Pcm* p = Take(t[i])) mixer.Start(p, t[i].loud, t[i].lean); }
    void Rumble(int ms) override { page_rumble(ms); }
    void Hold(float hz, float level, float noise) override { mixer.Hold(hz, level, noise); }
    int Load(const char* name, void* data, int most) override { return page_load(name, data, most); }
    bool Save(const char* name, const void* data, int n) override { return page_save(name, data, n); }
    bool Chinese() override { return page_chinese(); }
    Clock Outside() override { const int m = page_clock(); return {true, m / 1440, m % 1440}; }
    void KeepPicture(const char*, const Pen& p) override {
        struct Bytes { uint8_t* d; int n, room; } b{nullptr, 0, 0};
        WritePng(p, [](void* to, const uint8_t* d, int n) { Bytes& q = *static_cast<Bytes*>(to); if (q.n + n > q.room) q.d = static_cast<uint8_t*>(std::realloc(q.d, q.room = (q.n + n) * 2)); std::memcpy(q.d + q.n, d, n); q.n += n; }, &b);
        page_picture(b.d, b.n); std::free(b.d); kept = Picture::kKept;
    }
    Picture PictureState() override { return kept; }
    // What was pressed for a shorter time than a step is held for one step at least; the wheel and the sensor are read once.
    Hands Next() override { Hands h = hands; h.motion = swing; h.motions = swings; hands.wheel = 0; swings = 0; return h; }
} page;
std::unique_ptr<Game> game;
}  // namespace

#define OUT(name) __attribute__((export_name(#name)))
extern "C" {
OUT(room) void* room(int n) { return std::malloc(n); }
OUT(begin) int begin(const uint8_t* pack, int n, uint32_t seed) { games_pack = pack; games_pack_size = n; if (!tide::OpenContent()) return 0; game.reset(BeginTidings(seed, 0)); return 1; }
// keys: bits left, right, up, down, a, b, select
OUT(keys) void keys(int bits) { hands.left = bits & 1; hands.right = bits & 2; hands.up = bits & 4; hands.down = bits & 8; hands.a = bits & 16; hands.b = bits & 32; hands.select = bits & 64; }
OUT(turn) void turn(int notches) { hands.wheel += notches; }
OUT(motion) void motion(float ax, float ay, float az, float gx, float gy, float gz, float dt) { if (swings < 64) swing[swings++] = {ax, ay, az, gx, gy, gz, dt}; }
OUT(run) void run(double dt) { game->Run(dt, page, page); }
OUT(draw) const uint32_t* draw() {
    const Pen& p = game->Draw(); static uint32_t row[320]; for (int y = 0; y < 172; ++y) { DisplayRow(p, y, row); uint32_t* to = shown + y * 320; for (int x = 0; x < 320; ++x) { const uint32_t c = row[x]; to[x] = 0xff000000 | (c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff); } } return shown;
}
OUT(lamps) const float* lamps() { for (int i = 0; i < 6; ++i) lamp[i] = static_cast<float>(game->lamps[i]); return lamp; }
OUT(mix) const int16_t* mix(int n) { std::memset(samples, 0, sizeof samples); mixer.Mix(samples, n > 4096 ? 4096 : n); return samples; }
OUT(rest) void rest() { if (game) game->Rest(page); }
OUT(score) int score() { return game ? game->Score() : 0; }
}
