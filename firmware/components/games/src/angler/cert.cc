#include "cert.h"
#include "label.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "app.h"
#include "mark.h"

namespace games::tide {
namespace {
const CertRow* rows = nullptr; int count = -1;
void Open() { if (count >= 0) return; count = 0; const Pack::Block b = Content("certs"); if (b.size % sizeof(CertRow)) return; rows = reinterpret_cast<const CertRow*>(b.data); count = static_cast<int>(b.size / sizeof(CertRow)); }
}  // namespace
int CertRows() { Open(); return count; }
const CertRow& CertAt(int row) { return rows[row]; }
const char* CertTitle(int row, bool zh) { return Text(xCert + row * 4 + zh); }
Cert* CertDesk() { static Cert* desk = static_cast<Cert*>(std::calloc(kMostCerts, sizeof(Cert))); return desk; }
int CertBit(const Cert& c) { const int k = CertAt(c.row).key; return k == ckFamily ? 64 + c.what : k == ckWater ? 112 + c.what : k == ckOld ? 176 + c.value : c.row; }

int CertsOf(const World& w, Cert* to, int most) {
    const Saved& s = w.s; int n = 0; auto add = [&](int row, int what, int value, int mm10) { if (n < most) to[n++] = {row, what, value, mm10}; };
    // one pass over all animals, for everything that asks about them
    static uint8_t met[64], all[64]; std::memset(met, 0, sizeof met); std::memset(all, 0, sizeof all); int olds = 0, longest = -1, beyond = -1, named = 0, last = -1, turtles = 0; fl over = 0;
    for (int i = 0; i < kFishCount; ++i) { const Species& f = kFish[i]; if (f.rare == kLegend) { olds += s.count[i] > 0; } else { ++all[f.kin & 63]; met[f.kin & 63] += s.count[i] > 0; } if (!s.count[i]) continue; if (f.kin == famTurtle) turtles += s.count[i]; if (longest < 0 || s.best[i] > s.best[longest]) longest = i; if (const fl q = s.best[i] / (f.to * 10.0f + 1); f.rare != kLegend && q > 1.0f && q > over) over = q, beyond = i; }
    for (int i = kFirstUnknown; i < kMostFish; ++i) if (s.count[i]) { ++named; if (last < 0 || s.first[i] >= s.first[last]) last = i; }
    int lamps = 0; for (uint64_t q = s.lights; q; q &= q - 1) ++lamps;
    for (int r = 0; r < CertRows(); ++r) {
        const CertRow& c = CertAt(r); const int from = c.from; auto plain = [&](int v) { if (v >= from) add(r, -1, from, 0); };
        switch (c.key) {
            case ckBoxes: plain(LabelsOf(s)); break; case ckGilts: plain(LabelsOf(s, true)); break;
            case ckLanded: plain(static_cast<int>(s.landed)); break; case ckKinds: plain(w.Kinds()); break; case ckOlds: plain(olds); break; case ckLamps: plain(lamps); break; case ckEmpty: plain(s.empties); break; case ckTurtles: plain(turtles); break;
            case ckFar: plain(s.farthest / 10); break; case ckWorld: plain(static_cast<int>(s.sailed / 1000)); break; case ckLetters: plain(static_cast<int>(s.letters)); break; case ckYears: plain(s.day / (4 * kSeasonDays)); break; case ckGuests: plain(static_cast<int>(s.visitors)); break; case ckFree: plain(static_cast<int>(s.freed)); break;
            case ckBoot: { if (s.finds[0] && s.finds[kFindCount - 1]) add(r, -1, 2, 0); break; }      // the first of the found things is the left one, the last the right one
            case ckFamily: for (int k = 0; k < nKinEn; ++k) if (all[k] > 1 && met[k] == all[k]) add(r, k, all[k], 0); break;
            case ckWater: for (int k = 0; k < kWaterCount; ++k) if ((k < kPlaces || s.visited >> k & 1)) { int of = 0; if (const int have = w.Known(k, &of); of && have == of) add(r, k, of, 0); } break;
            case ckOld: for (int k = 0; k < kPlaces; ++k) if (const int i = w.LegendOf(k); i >= 0 && s.count[i]) add(r, i, k, s.best[i]); break;
            case ckSize: if (longest >= 0 && s.best[longest] >= from) add(r, longest, from, s.best[longest]); break;
            case ckBeyond: if (beyond >= 0) add(r, beyond, 1, s.best[beyond]); break;
            case ckUnknown: if (named >= from) add(r, from == 1 ? last : -1, from, from == 1 ? s.best[last] : 0); break;
            default: break;
        }
    }
    return n;
}
int World::Certify() {
    Cert* all = CertDesk(); if (!all) return -1; const int n = CertsOf(*this, all, kMostCerts); int best = -1, told = 0;
    for (int i = 0; i < n; ++i) { const int b = CertBit(all[i]); if (s.certs[b >> 3] >> (b & 7) & 1) continue; s.certs[b >> 3] |= static_cast<uint8_t>(1 << (b & 7)); if (told++ < 2) Tell(Told::kCert, all[i].row); if (best < 0 || CertAt(all[i].row).grade > CertAt(best).grade) best = all[i].row; }
    return best;
}
namespace {
void Metres(int mm10, bool zh, char* b, int size) { if (mm10 >= 1000) std::snprintf(b, size, zh ? "%d.%02d 米" : "%d.%02d m", mm10 / 1000, mm10 % 1000 / 10); else std::snprintf(b, size, zh ? "%d.%d 厘米" : "%d.%d cm", mm10 / 10, mm10 % 10); }
const char* What(const Cert& c, bool zh) { const int k = CertAt(c.row).key; return c.what < 0 ? "" : k == ckFamily ? Text((zh ? xKinZh : xKinEn) + c.what) : k == ckWater ? WaterName(c.what, zh) : FishName(c.what, zh); }
int World1000(const World& w, const Cert& c) { return CertAt(c.row).key == ckWorld ? std::max(c.value, static_cast<int>(w.s.sailed / 1000)) : c.value; }
}  // namespace
void CertText(const World& w, const Cert& c, bool zh, char* out, int size) {
    int n = 0; auto add = [&](const char* s) { while (*s && n < size - 1) out[n++] = *s++; };
    for (const char* t = Text(xCert + c.row * 4 + 2 + zh); *t && n < size - 1;) {
        if (*t != '{') { out[n++] = *t++; continue; } char b[40]; const char k = t[1]; while (*t && *t != '}') ++t; if (*t) ++t;
        if (k == 'w') { add(What(c, zh)); continue; } if (k == 's') Metres(c.mm10, zh, b, sizeof b); else std::snprintf(b, sizeof b, "%d", k == 'k' ? w.Kinds() : k == 'l' ? static_cast<int>(w.s.landed) : World1000(w, c)); add(b);
    }
    out[n] = 0;
}
int PenWords() { return nPen / 4; }
const char* PenWord(int which, int i, bool zh) { return Text(xPen + (which * PenWords() + i % PenWords()) * 2 + zh); }
void PenName(const World& w, bool zh, char* out, int size) { std::snprintf(out, size, zh ? "%s%s" : "%s %s", PenWord(0, w.s.pen[0], zh), PenWord(1, w.s.pen[1], zh)); }

// ---- the address ----
namespace {
struct Bytes { uint8_t b[64]; int n = 0; void Put(int v) { if (n < 60) b[n++] = static_cast<uint8_t>(v); } void Num(uint32_t v) { while (v > 127) Put(static_cast<int>(v & 127) | 128), v >>= 7; Put(static_cast<int>(v)); } };
int Address(const World& w, Bytes& q, char* out, int size) {      // the date, the seed and the check follow in every kind
    constexpr int kFrom = 20454;                                        // 2026-01-01, in days since 1970
    q.Num(w.outside > kFrom ? static_cast<uint32_t>(w.outside - kFrom) : 0); q.Put(static_cast<int>(w.s.seed & 255)); q.Put(static_cast<int>(w.s.seed >> 8 & 255));
    uint16_t c = 0x7a31; for (int i = 0; i < q.n; ++i) { c = static_cast<uint16_t>(c ^ q.b[i] << 8); for (int k = 0; k < 8; ++k) c = static_cast<uint16_t>(c & 0x8000 ? c << 1 ^ 0x1021 : c << 1); } q.Put(c >> 8); q.Put(c & 255);
    static constexpr char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"; int n = std::snprintf(out, size, "%s", kCertBase); uint32_t v = 0; int bits = 0;
    for (int i = 0; i < q.n; ++i) { v = v << 8 | q.b[i]; bits += 8; while (bits >= 6 && n < size - 2) bits -= 6, out[n++] = k[v >> bits & 63]; } if (bits && n < size - 1) out[n++] = k[v << (6 - bits) & 63]; out[n] = 0; return n;
}
// An animal that stands in no book: the name it has been given, and the rest of the seed, from which it can be drawn again.
void Strange(const World& w, int fish, Bytes* q) { const uint8_t* k = w.s.names[fish - kFirstUnknown]; q->Put(k[0]); q->Put(k[1]); q->Put(static_cast<int>(w.s.seed >> 16 & 255)); q->Put(static_cast<int>(w.s.seed >> 24)); }
}  // namespace
int CertAddress(const World& w, const Cert& c, bool zh, char* out, int size) {
    Bytes q; q.Put(1 << 4 | zh << 3 | 0); q.Put(w.s.pen[0]); q.Put(w.s.pen[1]); q.Put(c.row); q.Num(static_cast<uint32_t>(c.what + 1)); q.Num(static_cast<uint32_t>(World1000(w, c))); q.Num(static_cast<uint32_t>(c.mm10)); q.Num(static_cast<uint32_t>(w.Kinds())); q.Num(w.s.landed);
    if (IsUnknown(c.what)) Strange(w, c.what, &q);
    return Address(w, q, out, size);
}
int CardAddress(const World& w, int fish, int mm10, int form, int water, int minute, int sky, bool zh, char* out, int size) {
    Bytes q; q.Put(1 << 4 | zh << 3 | 1); q.Put(w.s.pen[0]); q.Put(w.s.pen[1]); q.Num(static_cast<uint32_t>(fish + 1)); q.Num(static_cast<uint32_t>(mm10)); q.Put(form << 4 | w.Rank(fish, mm10)); q.Put(water); q.Put((minute / 60 % 24) << 3 | sky);
    if (IsUnknown(fish)) Strange(w, fish, &q);
    return Address(w, q, out, size);
}

int ModelAddress(const World& w, const Model& m, bool zh, char* out, int size) {
    Bytes q; q.Put(1 << 4 | zh << 3 | 2); q.Put(w.s.pen[0]); q.Put(w.s.pen[1]); q.Num(static_cast<uint32_t>(m.fish + 1)); q.Num(m.mm10); q.Put(m.look); q.Put(m.state); if (IsUnknown(m.fish)) Strange(w, m.fish, &q); return Address(w, q, out, size);
}

// ---- the code: a square of light and dark that telephones read (ISO/IEC 18004, written from the standard's rules) ----
namespace {
struct Size { int data, check, blocks; };                                // bytes of data in a block, of correction in a block, blocks
constexpr Size kSizes[] = {{80, 20, 1}, {108, 26, 1}, {68, 18, 2}};      // versions 4, 5, 6 with correction L
uint8_t Times(int a, int b) { int r = 0; for (; b; b >>= 1, a = a << 1 ^ (a & 128 ? 0x11d : 0)) if (b & 1) r ^= a; return static_cast<uint8_t>(r); }
bool Masked(int m, int x, int y) { switch (m) { case 0: return (x + y) % 2 == 0; case 1: return y % 2 == 0; case 2: return x % 3 == 0; case 3: return (x + y) % 3 == 0; case 4: return (x / 3 + y / 2) % 2 == 0; case 5: return x * y % 2 + x * y % 3 == 0; case 6: return (x * y % 2 + x * y % 3) % 2 == 0; default: return ((x + y) % 2 + x * y % 3) % 2 == 0; } }
}  // namespace
bool MakeCode(const char* text, Code* to) {
    const int len = static_cast<int>(std::strlen(text)); int v = 0; while (v < 3 && len > kSizes[v].data * kSizes[v].blocks - 2) ++v; if (v == 3) return false; const Size& z = kSizes[v]; const int n = 33 + v * 4, all = z.data * z.blocks;
    static uint8_t data[140], line[180], what[41 * 41]; std::memset(data, 0, sizeof data); std::memset(what, 0, sizeof what);      // what: 1 dark, 2 fixed
    // the text in bytes: four bits for the kind, eight for the length, then the letters; the rest is filled up
    data[0] = static_cast<uint8_t>(0x40 | len >> 4); data[1] = static_cast<uint8_t>(len << 4); for (int i = 0; i < len; ++i) data[1 + i] |= static_cast<uint8_t>(text[i]) >> 4, data[2 + i] = static_cast<uint8_t>(text[i] << 4); for (int i = len + 2, k = 0; i < all; ++i, ++k) data[i] = k & 1 ? 0x11 : 0xec;
    uint8_t gen[27] = {1}; for (int i = 0, root = 1; i < z.check; ++i, root = Times(root, 2)) for (int j = i + 1; j >= 0; --j) gen[j] = static_cast<uint8_t>((j <= i ? Times(gen[j], root) : 0) ^ (j ? gen[j - 1] : 0));      // lowest power first
    int m = 0; for (int i = 0; i < z.data; ++i) for (int b = 0; b < z.blocks; ++b) line[m++] = data[b * z.data + i];
    static uint8_t rest[2][27]; for (int b = 0; b < z.blocks; ++b) { uint8_t* r = rest[b]; std::memset(r, 0, 27); for (int i = 0; i < z.data; ++i) { const uint8_t f = data[b * z.data + i] ^ r[0]; for (int j = 0; j < z.check; ++j) r[j] = static_cast<uint8_t>((j + 1 < z.check ? r[j + 1] : 0) ^ Times(gen[z.check - 1 - j], f)); } }
    for (int i = 0; i < z.check; ++i) for (int b = 0; b < z.blocks; ++b) line[m++] = rest[b][i];
    auto set = [&](int x, int y, bool dark) { if (x >= 0 && y >= 0 && x < n && y < n) what[y * n + x] = static_cast<uint8_t>(2 | dark); };
    auto eye = [&](int cx, int cy, int reach) { for (int y = -reach; y <= reach; ++y) for (int x = -reach; x <= reach; ++x) { const int d = std::max(std::abs(x), std::abs(y)); set(cx + x, cy + y, reach == 4 ? d != 2 && d != 4 : d != 1); } };
    for (int i = 0; i < n; ++i) set(6, i, !(i & 1)), set(i, 6, !(i & 1)); eye(3, 3, 4); eye(n - 4, 3, 4); eye(3, n - 4, 4); eye(n - 7, n - 7, 2); for (int i = 0; i < 9; ++i) { if (i != 6) set(8, i, false), set(i, 8, false); if (i < 8) set(n - 1 - i, 8, false), set(8, n - 1 - i, false); } set(8, n - 8, true);
    int i = 0; for (int right = n - 1, up = 1; right > 0; right -= 2, up ^= 1) { if (right == 6) --right; for (int k = 0; k < n; ++k) { const int y = up ? n - 1 - k : k; for (int d = 0; d < 2; ++d) { uint8_t& c = what[y * n + right - d]; if (c & 2) continue; c = i < m * 8 ? line[i >> 3] >> (7 - (i & 7)) & 1 : 0; ++i; } } }
    auto dark = [&](int mask, int x, int y) { const uint8_t c = what[y * n + x]; return ((c & 1) != 0) != (!(c & 2) && Masked(mask, x, y)); };
    int best = 0, least = 1 << 30;      // the mask that leaves the calmest picture: long runs, blocks and an unequal share of dark count against it
    for (int k = 0; k < 8; ++k) { int bad = 0, black = 0; for (int y = 0; y < n; ++y) for (int way = 0; way < 2; ++way) { int run = 0; bool was = false; for (int x = 0; x < n; ++x) { const bool d = way ? dark(k, y, x) : dark(k, x, y); if (!way) black += d; run = x && d == was ? run + 1 : 1; was = d; if (run == 5) bad += 3; else if (run > 5) ++bad; if (!way && x && y && d == dark(k, x - 1, y) && d == dark(k, x, y - 1) && d == dark(k, x - 1, y - 1)) bad += 3; } } bad += std::abs(black * 20 - n * n * 10) / (n * n) * 10; if (bad < least) least = bad, best = k; }
    int f = (1 << 3 | best) << 10, r = f; for (int k = 14; k >= 10; --k) if (r >> k & 1) r ^= 0x537 << (k - 10); f = (f | r) ^ 0x5412;      // correction L is "01"
    for (int k = 0; k < 15; ++k) { const bool d = f >> k & 1; if (k < 6) set(8, k, d); else if (k < 8) set(8, k + 1, d); else if (k == 8) set(7, 8, d); else set(14 - k, 8, d); if (k < 8) set(n - 1 - k, 8, d); else set(8, n - 15 + k, d); } set(8, n - 8, true);
    *to = Code{}; to->n = static_cast<uint8_t>(n); for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) if (dark(best, x, y)) to->bits[(y * n + x) >> 3] |= static_cast<uint8_t>(1 << ((y * n + x) & 7)); return true;
}
void DrawCode(Pen& p, const Code& c, int x, int y) { const int m = std::min(8, (86 - c.n * 2) / 2); p.Rect(x - m, y - m, c.n * 2 + 2 * m, c.n * 2 + 2 * m, 0xffffff); for (int j = 0; j < c.n; ++j) for (int i = 0; i < c.n; ++i) if (c.At(i, j)) p.Rect(x + i * 2, y + j * 2, 2, 2, 0x000000); }

// ---- the paper ----
namespace {
struct Look1 { uint32_t paper, ink, faint, metal, light; };
constexpr Look1 kLooks[kCertGrades] = {{0xe8dcc2, 0x4a3a36, 0x9b8b76, 0xa8906c, 0xc9b594}, {0xf1e7d2, 0x2f4256, 0x8794a0, 0x41586a, 0x8aa0b0}, {0xf1e7d2, 0x4a2f28, 0xa58a78, 0xb06a44, 0xe0a47c}, {0xecebe6, 0x2f3340, 0x8e93a0, 0x8a94a6, 0xd6dce6}, {0xf6ecd0, 0x4a3420, 0xa88f62, 0xc2923c, 0xf4d48a}, {0x181a2c, 0xf6e6c0, 0x8f88a0, 0xdda54c, 0xffe9b0}};
}  // namespace
void DrawCert(Pen& p, App& g, const Cert& c, fl t) {
    const int grade = CertAt(c.row).grade; const Look1& k = kLooks[grade]; const bool zh = g.zh; char b[260]; p.Rect(0, 0, 160, 86, k.paper); const fl turn = (g.w.s.seed & 63) * 0.1f;
    if (grade == cgLamp) { for (int i = 0; i < 26; ++i) { const uint32_t h = Dice(i, 7); p.Dot(static_cast<int>(h % 150) + 5, static_cast<int>(h >> 9) % 60 + 6, Tint(k.paper, k.light, 0.25f + 0.3f * (i & 1))); } for (int side : {-1, 1}) for (int i = 0; i < 74; ++i) { const int h = i / 6 + 1; p.Rect(80 + side * i, 12 - h / 2, 1, h, Tint(k.paper, kWarm, 0.16f * (1 - i / 80.0f))); } }
    if (grade == cgGold) for (int i = 0; i < 40; ++i) { const fl a = i * kPiF / 20 + std::sin(t * 0.3f) * 0.1f; if (i & 1) p.Line(80 + std::cos(a) * 26, 43 + std::sin(a) * 18, 80 + std::cos(a) * 110, 43 + std::sin(a) * 80, Tint(k.paper, k.light, 0.22f)); }
    // the border: a waved line more for each grade, with a gleam that wanders
    const int waves = grade == cgPaper ? 0 : std::min(4, static_cast<int>(grade)); auto metal = [&](int i) { const fl q = std::sin(i * 0.05f - t * 1.6f); return Tint(k.metal, k.light, q > 0.8f ? (q - 0.8f) * 4 : 0.0f); };
    if (!waves) { p.Box(3, 3, 154, 80, k.metal); p.Box(5, 5, 150, 76, k.light); } for (int v = 0; v < waves; ++v) { const fl w = 0.42f - v * 0.07f, ph = turn + v * 1.7f; for (int x = 3; x < 157; ++x) { const int d = R(std::sin(x * w + ph) * 1.9f); p.Dot(x, 5 + d, metal(x)); p.Dot(x, 80 - d, metal(x + 60)); } for (int y = 5; y < 81; ++y) { const int d = R(std::sin(y * w + ph) * 1.9f); p.Dot(5 + d, y, metal(y + 30)); p.Dot(154 - d, y, metal(y + 90)); } } if (waves) p.Box(9, 9, 142, 68, Tint(k.paper, k.metal, 0.6f));
    if (waves >= 2) for (int s = 0; s < 4; ++s) { const int x = s & 1 ? 154 : 5, y = s & 2 ? 80 : 5; for (int i = 0; i < 24; ++i) { const fl a = i * kPiF / 12, r = 3.6f + 1.4f * std::cos(a * 4 + turn); p.Dot(R(x + std::cos(a) * r), R(y + std::sin(a) * r), metal(i * 6)); } p.Rect(x - 1, y - 1, 3, 3, k.light); }
    const char* title = CertTitle(c.row, zh); const int tw = LettersWidth(title); Say(p, title, 80, 22, k.ink, Align::kCenter); if (tw < 120) for (int s : {-1, 1}) { p.Rect(80 + s * (tw / 2 + 7) - 1, 16, 3, 3, k.metal); p.Dot(80 + s * (tw / 2 + 11), 17, k.metal); }
    PenName(g.w, zh, b, sizeof b); Say(p, b, 80, 35, grade == cgLamp ? k.metal : kBerryC, Align::kCenter); const int nw = LettersWidth(b); p.Rect(80 - nw / 2 - 4, 37, nw + 8, 1, k.light);
    CertText(g.w, c, zh, b, sizeof b); static Pen none(1, 1); const int more = SayWrap(none, b, 15, 49, 112, 3, 0, 0, 11) - 3; SayWrap(p, b, 15, 49, 112, 3, k.ink, more > 0 && static_cast<int>(t / 3) % 2 ? more : 0, 11);      // a long name makes a fourth line: then the text turns by itself
    // the mark of the house as a seal, and above it the animal it is about
    DrawNear(p, 138, 60, 22, Near{}); if (const int f = CertAt(c.row).key == ckFamily || CertAt(c.row).key == ckWater ? -1 : c.what; IsAnimal(f)) { Dress d; d.plate = true; d.edge = false; DrawFish(p, f, 138, 40, 17, d); }
}

// The page with the code: what to do with it, and what is in it, before anybody scans it.
void DrawCodePage(Pen& p, App& g, const Code& code, const char* keep) {
    const bool zh = g.zh;
    p.Rect(0, 0, 160, 86, 0xffffff); const int x = 6; DrawCode(p, code, x, (86 - code.n * 2) / 2); const int X = x + code.n * 2 + 8, W = 158 - X; SayWrap(p, keep ? g.T("Scan it to send it.", "用手机扫一扫，寄出去。") : g.T("Scan it to keep the picture.", "用手机扫一扫，保存图片。"), X, 13, W, 3, kPaperInk, 0, 12); int y = keep ? 40 : zh ? 50 : 52; p.Rect(X, y - 11, W - 4, 1, kPaper2);
    Say(p, g.T("In it:", "里面有："), X, y, kFaint); SayWrap(p, g.T("pen name, date, numbers", "笔名、日期和这些数字"), X, y + 12, W, 2, kFaint, 0, 11);
    if (keep) Tag(p, Mark::kA, keep, 146, 73, false, true, kPaperInk, 0);
}
// ---- its page: the paper, then the code, then the name on it ----
namespace {
class CertPage final : public Page {
public:
    explicit CertPage(App& a) : Page(a) {}
    void Enter() override { t_ = 0; all_ = CertDesk(); n_ = all_ ? CertsOf(g.w, all_, kMostCerts) : 0; at_ = std::clamp(g.arg, 0, std::max(0, n_ - 1)); phase_ = 0; g.Sound("paper"); if (!n_) g.Go(pgBook, -1); }
    void Step(const Keys& k) override {
        t_ += kDt; Saved& s = g.w.s; if (!n_) return;
        if (phase_ == 0) { const int was = at_; if (k.right || k.wheel > 0) at_ = (at_ + 1) % n_; if (k.left || k.wheel < 0) at_ = (at_ + n_ - 1) % n_; if (at_ != was) t_ = 0, g.Sound("page"), g.Feel(fPage); if (k.a && t_ > 0.2f) { Print(); phase_ = 1; t_ = 0; g.Sound("stamp"); g.Feel(fThud); } if (k.select) phase_ = 2, t_ = 0, g.Sound("page"); if (k.b) { g.Sound("page"); g.Go(pgBook, -1); } return; }
        if (phase_ == 1) { if ((k.a || k.b) && t_ > 0.3f) phase_ = 0, t_ = 1, g.Sound("page"); return; }
        const int d = (k.down || k.wheel > 0) - (k.up || k.wheel < 0), of = PenWords(); if (k.left || k.right) word_ ^= 1, g.Sound("tick"); if (d) s.pen[word_] = static_cast<uint8_t>((s.pen[word_] + of + d) % of), g.Sound("wheel", 4), g.Dirty(); if ((k.a || k.b) && t_ > 0.2f) phase_ = 0, t_ = 1, g.Sound("place"), g.Feel(fPeck);
    }
    void Draw(Pen& p) override {
        if (!n_) return; const bool zh = g.zh; char b[80];
        if (phase_ == 1) {
            DrawCodePage(p, g, code_, nullptr); return;
        }
        if (phase_ == 2) {
            p.Rect(0, 0, 160, 86, kPaper); Say(p, g.T("The name on your certificates", "证书上的笔名"), 80, 16, kFaint, Align::kCenter); const Saved& s = g.w.s; const char* a = PenWord(0, s.pen[0], zh); const char* c = PenWord(1, s.pen[1], zh); const int gap = zh ? 0 : 6, w1 = LettersWidth(a), w2 = LettersWidth(c), x = 80 - (w1 + gap + w2) / 2;
            Say(p, a, x, 48, kPaperInk); Say(p, c, x + w1 + gap, 48, kPaperInk); const int u = word_ ? x + w1 + gap : x, w = word_ ? w2 : w1; p.Rect(u, 51, w, 1, kBerryC); for (int i = 0; i < 3; ++i) p.Rect(u + w / 2 - i, 32 + i, 2 * i + 1, 1, kBerryC), p.Rect(u + w / 2 - i, 57 - i, 2 * i + 1, 1, kBerryC); Say(p, g.T("Only this name is ever passed on", "只有这个名字会写进二维码"), 80, 74, kFaint, Align::kCenter); return;
        }
        DrawCert(p, g, all_[at_], g.t); if (t_ < 3) { const char* s = g.T("Keep", "保存"); const int w = LettersWidth(s); p.Rect(154 - w - 16, 70, w + 16, 14, kGlass); Tag(p, Mark::kA, s, 142, 72, false, true, kCardWhite, 0); std::snprintf(b, sizeof b, "%d/%d", at_ + 1, n_); p.Rect(5, 74, TinyWidth(b) + 6, 9, kGlass); Tiny(p, b, 8, 76, kPale); }
    }
    Keys Play() override { Keys k; if (t_ > 0.7f) { if (phase_ == 1) k.a = true, ++seen_; else if (seen_ > 1) k.b = true, seen_ = 0; else if (phase_ == 2) k.a = true; else g.Pick(2) ? k.a = true : k.right = true; } return k; }
private:
    void Print() { char b[200]; CertAddress(g.w, all_[at_], g.zh, b, sizeof b); if (!MakeCode(b, &code_)) code_ = Code{}; g.Dirty(); }
    Cert* all_ = nullptr; Code code_; int n_ = 0, at_ = 0, phase_ = 0, word_ = 0, seen_ = 0; fl t_ = 0;
};
}  // namespace
Page* NewCert(App& a) { return new CertPage(a); }
}  // namespace games::tide
