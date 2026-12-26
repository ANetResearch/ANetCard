// The page behind the code of a certificate: the same painter as in the card (src/angler), on a larger sheet. Compiled to WebAssembly by web/build.sh; nothing of it is in the
// firmware. The page gives it the text behind the "#"; it checks it, draws, and hands back pixels. Nothing is sent anywhere.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../src/angler/app.h"
#include "../src/angler/cert.h"
#include "../src/angler/mark.h"
#include "../src/angler/model.h"
#include "games/fine.h"

extern "C" { const uint8_t* games_pack = nullptr; uint32_t games_pack_size = 0; }
namespace games::tide {
namespace {
constexpr int kUnit = 4;                                                 // pixels of the page to one of the picture: 1080 x 1440 is 270 x 360
struct Read { const uint8_t* b; int n, i = 0; bool bad = false; int Get() { if (i >= n) { bad = true; return 0; } return b[i++]; } uint32_t Num() { uint32_t v = 0; for (int s = 0; s < 35; s += 7) { const int c = Get(); v |= static_cast<uint32_t>(c & 127) << s; if (c < 128) return v; } bad = true; return 0; } };
struct Sheet_ { bool ok = false, zh = false, card = false, model = false; ModelLook shape; Cert cert; int kinds = 0, landed = 0, date = 0, fish = -1, mm10 = 0, form = 0, rank = 0, water = 0, hour = 18, sky = 0; uint32_t seed = 0; } sheet;
int Fit(int fish, int n, int high) { while (n > 14 && FishHeight(fish, n) > high) n -= 2; return n; }
App* app = nullptr; uint32_t* image = nullptr;

bool Take(const char* t) {      // undoes CertAddress and CardAddress
    static uint8_t b[96]; int n = 0, bits = 0; uint32_t v = 0; for (; *t; ++t) { const char c = *t; const int k = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '-' ? 62 : c == '_' ? 63 : -1; if (k < 0) break; v = v << 6 | static_cast<uint32_t>(k); bits += 6; if (bits >= 8) { bits -= 8; if (n >= 96) return false; b[n++] = static_cast<uint8_t>(v >> bits); } }
    if (n < 10) return false; uint16_t c = 0x7a31; for (int i = 0; i < n - 2; ++i) { c = static_cast<uint16_t>(c ^ b[i] << 8); for (int k = 0; k < 8; ++k) c = static_cast<uint16_t>(c & 0x8000 ? c << 1 ^ 0x1021 : c << 1); } if ((b[n - 2] << 8 | b[n - 1]) != c) return false;
    Read r{b, n - 2}; Sheet_ s; const int head = r.Get(); if (head >> 4 != 1 || (head & 7) > 2) return false; s.zh = head >> 3 & 1; s.card = head & 7; s.model = (head & 7) == 2; World& w = app->w; w.s.pen[0] = static_cast<uint8_t>(r.Get()); w.s.pen[1] = static_cast<uint8_t>(r.Get()); if (w.s.pen[0] >= PenWords() || w.s.pen[1] >= PenWords()) return false;
    if (s.model) { Model m; m.fish = static_cast<uint16_t>(r.Num() - 1); m.mm10 = static_cast<uint16_t>(r.Num()); m.look = static_cast<uint8_t>(r.Get()); m.state = static_cast<uint8_t>(r.Get()); if (!IsAnimal(m.fish) || !m.mm10) return false; s.fish = m.fish; s.mm10 = m.mm10; s.shape = LookOf(m); s.rank = s.shape.stuff >= suBronze ? 1 : 0; }
    else if (s.card) { s.fish = static_cast<int>(r.Num()) - 1; s.mm10 = static_cast<int>(r.Num()); const int f = r.Get(); s.form = f >> 4; s.rank = f & 15; s.water = r.Get(); const int h = r.Get(); s.hour = h >> 3; s.sky = h & 7; if (!IsAnimal(s.fish) || s.water >= kWaterCount || s.hour > 23) return false; }
    else { s.cert.row = r.Get(); s.cert.what = static_cast<int>(r.Num()) - 1; s.cert.value = static_cast<int>(r.Num()); s.cert.mm10 = static_cast<int>(r.Num()); s.kinds = static_cast<int>(r.Num()); s.landed = static_cast<int>(r.Num()); if (s.cert.row >= CertRows()) return false; const int k = CertAt(s.cert.row).key, most = k == ckFamily ? static_cast<int>(nKinEn) : k == ckWater ? kWaterCount : kMostFish; if (s.cert.what >= most) return false; s.fish = k == ckFamily || k == ckWater ? -1 : s.cert.what; s.mm10 = s.cert.mm10; if (s.fish >= 0 && !IsAnimal(s.fish)) return false; }
    uint8_t name[2] = {}; if (IsUnknown(s.fish)) name[0] = static_cast<uint8_t>(r.Get()), name[1] = static_cast<uint8_t>(r.Get()), s.seed = static_cast<uint32_t>(r.Get()) << 16, s.seed |= static_cast<uint32_t>(r.Get()) << 24;
    s.date = static_cast<int>(r.Num()); s.seed |= static_cast<uint32_t>(r.Get()); s.seed |= static_cast<uint32_t>(r.Get()) << 8; if (r.bad || r.i != r.n) return false; w.s.seed = s.seed; if (IsUnknown(s.fish)) { std::memcpy(w.s.names[s.fish - kFirstUnknown], name, 2); MakeUnknown(w.s.seed, w.s.names); } s.ok = true; app->zh = s.zh; sheet = s; return true;
}
void Day(int since, bool zh, char* b, int size) {      // a date from the days since 2026-01-01
    if (since <= 0) { b[0] = 0; return; } int z = since + 20454 + 719468; const int era = z / 146097, doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9, y = yoe + era * 400 + (m <= 2);
    static constexpr const char* k[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"}; if (zh) std::snprintf(b, size, "%d 年 %d 月 %d 日", y, m, d); else std::snprintf(b, size, "%d %s %d", d, k[m - 1], y);
}
struct Tone { uint32_t paper, ink, faint, metal, light; };
constexpr Tone kTones[kCertGrades] = {{0xe8dcc2, 0x4a3a36, 0x8d7c68, 0xa8906c, 0xc9b594}, {0xf1e7d2, 0x2f4256, 0x75828e, 0x41586a, 0x8aa0b0}, {0xf1e7d2, 0x4a2f28, 0x957868, 0xb06a44, 0xe0a47c}, {0xecebe6, 0x2f3340, 0x7d8290, 0x8a94a6, 0xd6dce6}, {0xf6ecd0, 0x4a3420, 0x94794c, 0xc2923c, 0xf4d48a}, {0x181a2c, 0xf6e6c0, 0x9f98b0, 0xdda54c, 0xffe9b0}};

// A window onto a water, wider and deeper than the one of the card: two pictures side by side, and below them only depth.
void Window(Pen& p, int x, int y, int w, int h, int place, int minute, int sky, int surf) {
    static Pen t(kViewW, kViewH); const Air a = AirAt(minute, sky, place); for (int part = 0; part * kViewW < w; ++part) {
        const int cam = 20 + part * kViewW; t.Clear(); Heaven(t, a, surf, 5, 3, minute, part * kViewW * 12);      // (its sun moves a twelfth as fast as the shore: so there is only one)
        Backdrop(t, a, place, cam, surf, 5); UnderWater(t, a, place, cam, surf, 3, 5); Skin(t, a, place, cam, surf, 5);
        for (int j = 0; j < h; ++j) for (int i = 0; i < kViewW && part * kViewW + i < w; ++i) { const uint32_t c = j < kViewH ? t.data[j * kViewW + i] & 0xffffff : Tint(t.data[(kViewH - 1) * kViewW + i] & 0xffffff, a.deep, Sat((j - kViewH) / 26.0f)); p.Dot(x + part * kViewW + i, y + j, c); }
    }
}
void Frame(Pen& p, int x, int y, int w, int h, const Tone& k, int grade) { p.Box(x - 1, y - 1, w + 2, h + 2, k.metal); p.Box(x - 3, y - 3, w + 6, h + 6, k.light); if (grade >= cgSilver) { p.Box(x - 5, y - 5, w + 10, h + 10, k.metal); for (int q = 0; q < 4; ++q) { const int cx = q & 1 ? x + w + 3 : x - 5, cy = q & 2 ? y + h + 3 : y - 5; p.Rect(cx, cy, 3, 3, k.light); p.Dot(cx + 1, cy + 1, k.metal); } } }

// What the certificate is about, in its window.
void Scene(Pen& p, int x, int y, int w, int h, const Sheet_& s, int grade) {
    const int key = s.card ? -1 : CertAt(s.cert.row).key; const uint32_t d = Dice(static_cast<int>(s.seed & 0xffff), 77 + s.cert.row); int place = s.card ? s.water : key == ckWater ? s.cert.what : key == ckLamps ? 11 : key == ckOld ? std::clamp(s.cert.value, 0, kPlaces - 1) : key == ckWorld ? kPlaces + static_cast<int>(d % (kWaterCount - kPlaces)) : static_cast<int>(d % kPlaces);
    static constexpr int kHours[] = {17 * 60 + 50, 7 * 60, 6 * 60 + 5, 18 * 60 + 30, 12 * 60, 21 * 60}; const int minute = s.card ? s.hour * 60 + 30 : key == ckLamps || grade == cgLamp ? 21 * 60 + 40 : kHours[d >> 8 & 3]; const bool animal = IsAnimal(s.fish); const int surf = key == ckFamily || key == ckWater ? 18 : animal ? std::min(34, h / 3) : std::min(56, h * 3 / 5); Window(p, x, y, w, h, place, minute, s.card ? s.sky : kClear, surf); const Air a = AirAt(minute, s.card ? s.sky : kClear, place);
    static Pen t(400, 200); auto put = [&](int X, int Y) { for (int j = 0; j < t.h; ++j) for (int i = 0; i < t.w; ++i) if (const uint32_t c = t.data[j * t.w + i]; c && X + i >= x && X + i < x + w && Y + j >= y && Y + j < y + h) p.Dot(X + i, Y + j, c & 0xffffff); }; t.Clear();
    auto fish = [&](int f, int cx, int cy, int n, int form, int face) { Dress q; q.form = form; q.t = 0.5f; q.swim = 0.5f; q.face = face; DrawFish(t, f, cx, cy, n, q); };
    if (s.model) {      // on a bench, in the light of one lamp
        for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) { const fl u = (i - w * 0.5f) / (w * 0.62f), v = (j - h * 0.45f) / (h * 0.75f); p.Dot(x + i, y + j, j > h - 26 ? Tint(0x7a5a44, 0x2b2028, Sat(u * u + (j - h + 26) * 0.02f)) : Tint(0x6b5248, 0x1c1820, Sat(R((u * u + v * v) * 9) / 9.0f))); } p.Rect(x, y + h - 27, w, 1, 0xa9795a);
        int n = 112; while (n > 14 && FishHeight(s.fish, n) > std::min(70, h - 60)) n -= 2; DrawModel(p, s.fish, n, s.shape, x + w / 2, y + h - 18, 0.35f, 0.5f); return;
    }
    if (animal) { int n = std::clamp(PixelsFor(s.mm10 * 0.1f, 400) * 8 / 5, w * 5 / 12, w * 5 / 6); n = Fit(s.fish, n, (h - surf) * 9 / 10); fish(s.fish, w / 2, surf + (h - surf) / 2, n, s.form, 1); put(x, y); return; }
    if (key == ckFamily || key == ckWater) {      // up to six of them, in their order in the book
        int all[64], n = 0; for (int i = 0; i < kFishCount && n < 64; ++i) if (kFish[i].rare != kLegend && (key == ckFamily ? kFish[i].kin == s.cert.what : app->w.Lives(i, s.cert.what))) all[n++] = i; const int show = std::min(n, 6), top = surf + 4, high = h - top - 3; for (int i = 0; i < show; ++i) { const int f = all[i * n / show], cx = w * (2 * (i % 3) + 1) / 6, cy = top + high * (i / 3 * 2 + 1) / (show > 3 ? 4 : 2); fish(f, cx, cy, Fit(f, w / 3 - 8, show > 3 ? high / 2 - 3 : high - 6), 0, i & 1 ? -1 : 1); } put(x, y); return;
    }
    // else the hero in its boat, and below it, half in the dark, some of those who live there
    int all[64], n = 0; for (int i = 0; i < kFishCount && n < 64; ++i) if (kFish[i].rare < 2 && app->w.Lives(i, place)) all[n++] = i; const int deep = h - surf; if (n && deep > 24) for (int i = 0; i < 5; ++i) { const uint32_t q = Dice(i, static_cast<int>(d & 0xffff)); const int f = all[q % static_cast<uint32_t>(n)]; Dress o; o.t = 0.4f * i; o.swim = 0.5f; o.face = q >> 9 & 1 ? 1 : -1; o.edge = false; o.dark = 0.42f; o.veil = a.deep; DrawFish(t, f, w * (2 * i + 1) / 10, surf + 14 + static_cast<int>(q >> 12) % std::max(1, deep - 22), Fit(f, 26 + static_cast<int>(q >> 20) % 12, 14), o); }
    const int boat = key == ckWorld ? 5 : std::min<int>(5, grade), bx = w * 2 / 5; Boat(t, boat, bx, surf + 1, 0.5f, a, a.dark > 0.3f); Face f; f.pose = Pose::kStand; f.face = 1; if (key == ckEmpty) f.mouth = Mouth::kFlat; Smiley(t, bx + (boat ? 12 : 8), surf - (boat ? 9 : 4), f); put(x, y);
    if (key == ckLetters) for (int i = 0; i < 9; ++i) DrawStamp(p, static_cast<int>(Dice(i, d & 255) % 480), x + 12 + (i * 2 + 1) * (w - 40) / 18, y + surf + 5 + (i * 7) % 5 * std::max(1, (h - surf - 26) / 5), 16);
}
void Ground(Pen& p, const Tone& k, int grade, uint32_t seed) {      // the paper: what a bank note does, more of it for each grade
    const int W = p.w, H = p.h; p.Rect(0, 0, W, H, k.paper); const fl turn = (seed & 63) * 0.1f, cx = W / 2.0f, cy = H / 2.0f;
    if (grade >= cgSilver && grade != cgLamp) for (int ring = 0; ring < (grade >= cgGold ? 9 : 5); ++ring) for (int i = 0; i < 1600; ++i) { const fl q = i * kPiF / 800, r = (0.30f + ring * 0.085f) * H * (1 + 0.05f * std::sin(q * (9 + (seed >> 6 & 3)) + ring * 0.8f + turn)); p.Dot(R(cx + std::cos(q) * r), R(cy + std::sin(q) * r), Tint(k.paper, k.light, 0.42f)); }
    if (grade == cgGold) for (int i = 0; i < 48; ++i) if (i & 1) { const fl a = i * kPiF / 24; p.Line(cx + std::cos(a) * 60, cy + std::sin(a) * 60, cx + std::cos(a) * 300, cy + std::sin(a) * 300, Tint(k.paper, k.light, 0.35f)); }
    if (grade == cgLamp) for (int i = 0; i < W * H / 420; ++i) { const uint32_t h = Dice(i, static_cast<int>(seed & 0xfff)); p.Dot(static_cast<int>(h % static_cast<uint32_t>(W)), static_cast<int>((h >> 12) % static_cast<uint32_t>(H)), Tint(k.paper, k.light, 0.2f + 0.15f * (i % 5))); }
    const int waves = grade == cgPaper ? 0 : grade + 1; if (!waves) { p.Box(6, 6, W - 12, H - 12, k.metal); p.Box(8, 8, W - 16, H - 16, k.light); p.Box(9, 9, W - 18, H - 18, k.light); return; }
    for (int v = 0; v < waves; ++v) { const fl w = 0.40f - v * 0.045f, ph = turn + v * 1.7f, amp = 2.4f + 0.35f * waves; const uint32_t c = v & 1 ? k.light : k.metal; for (int x = 6; x < W - 6; ++x) { const int d = R(std::sin(x * w + ph) * amp); p.Dot(x, 10 + d, c); p.Dot(x, H - 11 - d, c); } for (int y = 10; y < H - 10; ++y) { const int d = R(std::sin(y * w + ph) * amp); p.Dot(10 + d, y, c); p.Dot(W - 11 - d, y, c); } }
    p.Box(17, 17, W - 34, H - 34, k.metal); if (grade >= cgCopper) p.Box(19, 19, W - 38, H - 38, k.light);
    if (grade >= cgCopper) for (int s = 0; s < 4; ++s) { const int x = s & 1 ? W - 14 : 13, y = s & 2 ? H - 14 : 13; Blob(p, x, y, 9, k.paper); for (int ring = 0; ring < (grade >= cgGold ? 3 : 2); ++ring) for (int i = 0; i < 160; ++i) { const fl a = i * kPiF / 80, r = 8.4f - ring * 2.6f + 1.5f * std::cos(a * (8 - ring * 2) + turn); p.Dot(R(x + std::cos(a) * r), R(y + std::sin(a) * r), ring & 1 ? k.light : k.metal); } p.Rect(x - 1, y - 1, 3, 3, k.metal); }
}
// Lines of about the same length: the narrowest width that needs no line more. Returns the row below.
int Even(Pen& p, const char* text, int cx, int y, int room, int step, uint32_t c, int most) {
    int l[8][2], n = std::min(most, LettersWrap(text, room, 1, l, 8)), w = room; while (w > 60 && LettersWrap(text, w - 4, 1, l, 8) <= n) w -= 4; n = std::min(most, LettersWrap(text, w, 1, l, 8));
    for (int i = 0; i < n; ++i) { char o[200]; int m = std::min<int>(sizeof o - 1, l[i][1] - l[i][0]); std::memcpy(o, text + l[i][0], m); while (m && o[m - 1] == ' ') --m; o[m] = 0; Say(p, o, cx, y + i * step, c, Align::kCenter); } return y + n * step;
}
int Big(Pen& p, const char* s, int x, int y, int room, uint32_t c, Align at, int most = 2) { const int k = most > 1 && LettersWidth(s, 2) <= room ? 2 : 1; Script o; o.ink = c; o.e = 0; o.align = at; Letters(p, s, x, y, k, o); return k; }

// A title of two lines rather than a small one. Returns how much lower it ends.
int Title(Pen& p, const char* s, int cx, int y, int room, uint32_t c) {
    int l[4][2]; if (LettersWidth(s, 2) <= room || LettersWrap(s, room, 2, l, 4) != 2) { Big(p, s, cx, y, room, c, Align::kCenter); return 0; } int w = room; while (w > 40 && LettersWrap(s, w - 6, 2, l, 4) == 2) w -= 6; LettersWrap(s, w, 2, l, 4);
    for (int i = 0; i < 2; ++i) { char o[80]; int m = std::min<int>(sizeof o - 1, l[i][1] - l[i][0]); std::memcpy(o, s + l[i][0], m); while (m && o[m - 1] == ' ') --m; o[m] = 0; Big(p, o, cx, y + i * 23, 999, c, Align::kCenter); } return 23;
}
void Paint(Pen& p, bool wide) {
    const Sheet_& s = sheet; const bool zh = s.zh; World& w = app->w; const int grade = s.card ? std::clamp(1 + (s.rank >= 1) + (IsUnknown(s.fish) || kFish[s.fish].rare >= 3) + (s.form > 0), 1, 4) : CertAt(s.cert.row).grade, W = p.w, H = p.h; const Tone& k = kTones[grade]; const uint32_t own = grade == cgLamp ? k.metal : 0x8d3751; char b[320];
    Ground(p, k, grade, s.seed); PenName(w, zh, b, sizeof b); char who[64]; std::snprintf(who, sizeof who, "%s", b); char day[40]; Day(s.date, zh, day, sizeof day); const char* title = s.card ? FishName(s.fish, zh) : CertTitle(s.cert.row, zh);
    char text[320]; if (s.card) { char l[24]; if (s.mm10 >= 1000) std::snprintf(l, sizeof l, zh ? "%d.%02d 米" : "%d.%02d m", s.mm10 / 1000, s.mm10 % 1000 / 10); else std::snprintf(l, sizeof l, zh ? "%d.%d 厘米" : "%d.%d cm", s.mm10 / 10, s.mm10 % 10); const char* at = WaterName(s.water, zh); if (zh) std::snprintf(text, sizeof text, "长 %s，在%s上钩。已经放进图鉴，也放在心上。", l, at); else std::snprintf(text, sizeof text, "%s long, met at %s%s. Entered in the log book, and remembered.", l, std::strncmp(at, "The ", 4) ? "" : "the ", std::strncmp(at, "The ", 4) ? at : at + 4);
        if (s.model) { const ModelLook& q = s.shape; if (zh) std::snprintf(text, sizeof text, "%s模型，%s，原物长 %s。照图鉴和照片制作，%s", StuffName(q.stuff, zh), BaseName(q.base, zh), l, q.flaw ? "这是第一稿，留着更好。" : "谁也没有为它躺着不动。"); else std::snprintf(text, sizeof text, "A model: %s, %s. The animal itself is %s long. Made from the log book and a photograph%s", StuffName(q.stuff, zh), BaseName(q.base, zh), l, q.flaw ? ". This is the first try; it was better to keep it." : ", so nobody had to hold still."); }
    }
    else CertText(w, s.cert, zh, text, sizeof text);
    char count[90]; if (zh) std::snprintf(count, sizeof count, "图鉴 %d 种，共钓起 %d 只", s.kinds, s.landed); else std::snprintf(count, sizeof count, "%d kinds in the book, %d landed in all", s.kinds, s.landed);
    const char* first = s.card ? (s.model ? zh ? "海上来信　模型" : "A model from Tidings" : zh ? "海上来信　明信片" : "A postcard from Tidings") : zh ? "兹证明" : "This is to certify that"; Near mark; mark.smile = 1;
    auto foot = [&](int l, int r, int y) { if (day[0]) Say(p, day, l, y, k.faint); Say(p, zh ? "海上来信" : "Tidings", r, y, k.faint, Align::kRight); }; auto dots = [&](int cx, int y, int half) { for (int q : {-1, 1}) { p.Rect(cx + q * half - 1, y - 1, 3, 3, k.metal); p.Rect(q > 0 ? cx + half + 5 : cx - half - 25, y, 21, 1, k.light); } };
    if (!wide) {
        const int cx = W / 2; DrawNear(p, cx, 49, 48, mark); const int low = Title(p, title, cx, 106, W - 50, k.ink); dots(cx, 116 + low, 8); int y = 133 + low;
        if (!s.card) { Say(p, first, cx, y, k.faint, Align::kCenter); y += 26; Big(p, who, cx, y, W - 60, own, Align::kCenter); y += 19; } y = Even(p, text, cx, y, W - 70, 15, k.ink, 5);
        if (s.card) { Big(p, who, cx, y + 14, W - 60, own, Align::kCenter); y += 26; } const int top = y - 2, bottom = H - (s.card ? 46 : 58), high = bottom - top; Frame(p, 30, top, W - 60, high, k, grade); Scene(p, 30, top, W - 60, high, s, grade); if (!s.card) Say(p, count, cx, H - 40, k.ink, Align::kCenter); foot(28, W - 28, H - 24);
    } else {
        const int left = 30, ww = 222, top = 30, high = H - (s.card ? 74 : 84); Frame(p, left, top, ww, high, k, grade); Scene(p, left, top, ww, high, s, grade); const int x = left + ww + 14, room = W - 26 - x, cx = x + room / 2; DrawNear(p, cx, 52, 44, mark); const int low = Title(p, title, cx, 106, room, k.ink); dots(cx, 116 + low, 8); int y = 133 + low; if (!s.card) Say(p, first, cx, y, k.faint, Align::kCenter), y += 22; Big(p, who, cx, y + 4, room, own, Align::kCenter); y += 22; Even(p, text, cx, y, room - 4, 14, k.ink, 6); if (!s.card) Say(p, count, left + ww / 2, H - 38 + 2, k.ink, Align::kCenter); foot(left, W - 28, H - 24);
    }
}
}  // namespace
}  // namespace games::tide

using namespace games; using namespace games::tide;
#define EXPORT(n) __attribute__((export_name(#n)))
extern "C" {
EXPORT(room) void* room(int n) { return std::malloc(static_cast<size_t>(n)); }
EXPORT(begin) int begin(uint8_t* pack, int n) { games_pack = pack; games_pack_size = static_cast<uint32_t>(n); if (!OpenContent()) return 0; app = new App(1); return 1; }
EXPORT(take) int take(const char* text) { return Take(text) ? (sheet.zh ? 2 : 1) : 0; }
// Draws; returns the pixels, four bytes each (red, green, blue, 255).
EXPORT(paint) uint32_t* paint(int wide) {
    const int W = wide ? 480 : 270, H = wide ? 270 : 360; static Fine fine; fine.Clear(); fine.unit = kUnit; Pen p(W, H); p.fine = &fine; Paint(p, wide); std::free(image); image = static_cast<uint32_t*>(std::malloc(static_cast<size_t>(W) * H * kUnit * kUnit * 4)); if (!image) return nullptr;
    for (int y = 0; y < H * kUnit; ++y) { uint32_t* r = image + static_cast<size_t>(y) * W * kUnit; DisplayRow(p, y, r); for (int x = 0; x < W * kUnit; ++x) r[x] = 0xff000000u | (r[x] & 0xff) << 16 | (r[x] & 0xff00) | (r[x] >> 16 & 0xff); } return image;
}
}
