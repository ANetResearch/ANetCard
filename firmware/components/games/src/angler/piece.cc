#include "piece.h"

#include "app.h"

namespace games::tide {
namespace {
constexpr PieceRow kRows[kPieceSets] = {
    {"The 7.40 ferry", "七点四十分的渡轮", 24, 8, 12, 0, "Where ships lie, and along the coast.", "沉船那里有，沿岸也有一些。", "All there. She is only late.", "都齐了，她只是晚点了。"},
    {"Sextant", "六分仪", 4, 2, 18, 24, "Somewhere abroad.", "在远方的某处水域。", "Voyages cost a fifth less.", "航行的费用减去五分之一。"},
    {"Barometer", "气压计", 4, 2, 18, 28, "Somewhere abroad.", "在远方的某处水域。", "It shows tomorrow's sky.", "它知道明天的天气。"},
    {"Ship's clock", "船钟", 4, 2, 18, 32, "Somewhere abroad.", "在远方的某处水域。", "The day is a little longer.", "一天变长了一点。"},
    {"Compass", "罗盘", 4, 2, 18, 36, "Somewhere abroad.", "在远方的某处水域。", "Pieces turn up sooner.", "残片会来得更勤。"},
    {"Spyglass", "望远镜", 4, 2, 18, 40, "Somewhere abroad.", "在远方的某处水域。", "Signs stay for longer.", "记号停留得更久。"},
    {"Chart: the blue hole", "海图：蓝洞", 9, 3, 17, 44, "From warm shallow water.", "来自温暖的浅海。", "The way is open.", "航路开放了。"},
    {"Chart: the salt well", "海图：盐井", 9, 3, 17, 53, "From open water.", "来自开阔的海面。", "The way is open.", "航路开放了。"},
    {"Chart: the whale fall", "海图：鲸落", 9, 3, 17, 62, "From cold water.", "来自寒冷的海。", "The way is open.", "航路开放了。"},
    {"Chart: the calm", "海图：无风带", 9, 3, 17, 71, "From blue water.", "来自深蓝的海面。", "The way is open.", "航路开放了。"}};
static_assert(kRows[psCalm].first + kRows[psCalm].parts == kPieces);
bool At(int home, int what) { return home >> what & 1; }
}  // namespace
const PieceRow& PieceAt(int set) { return kRows[set]; }
int PieceSetOf(int piece) { int k = kPieceSets - 1; while (k && piece < kRows[k].first) --k; return k; }
bool HasPiece(const Saved& s, int i) { return s.pieces[i >> 3] >> (i & 7) & 1; }
int PiecesOf(const Saved& s, int set) { int n = 0; for (int i = 0; i < kRows[set].parts; ++i) n += HasPiece(s, kRows[set].first + i); return n; }
int PiecesAll(const Saved& s) { int n = 0; for (int i = 0; i < kPieces; ++i) n += HasPiece(s, i); return n; }
bool GivePiece(Saved* s, int i) { const bool is = !HasPiece(*s, i); s->pieces[i >> 3] |= static_cast<uint8_t>(1u << (i & 7)); s->piece_dry = 0; return is; }
int NextPiece(const Saved& s, int set, uint32_t seed) { const PieceRow& r = kRows[set]; const int have = PiecesOf(s, set); if (have >= r.parts) return -1; int k = static_cast<int>(seed % static_cast<uint32_t>(r.parts - have)); for (int i = 0; i < r.parts; ++i) if (!HasPiece(s, r.first + i) && !k--) return r.first + i; return -1; }
int PieceIn(const Saved& s, int water, uint32_t seed) {
    const int home = kWaters[water].homes; uint8_t of[8]; int n = 0; auto may = [&](int set, bool is) { if (is && n < 8 && !Whole(s, set)) of[n++] = static_cast<uint8_t>(set); };
    may(psFerry, At(home, kFerry) || (water < kPlaces && (seed >> 20 & 1) && (At(home, kPier) || At(home, kKelp) || At(home, kReef) || At(home, kBlueWater) || At(home, kMangrove))));      // the current has carried some of it along the coast
    if (water >= kPlaces) {      // abroad: each water keeps one of the instruments, and the charts come one after the other
        may(psSextant + water % 5, true); int c = psHole; while (c < psCalm && Whole(s, c)) ++c;
        may(c, c == psHole ? At(home, kReef) || At(home, kMangrove) || At(home, kPier) : c == psWell ? At(home, kPier) || At(home, kBlueWater) || At(home, kTrench) : c == psFall ? At(home, kIceEdge) || At(home, kKelp) : At(home, kBlueWater) || At(home, kTrench));
        may(c, n > 1);      // where a chart can lie, it is what one finds most
    }
    return n ? NextPiece(s, of[seed % static_cast<uint32_t>(n)], seed >> 8) : -1;
}
fl PieceChance(const Saved& s) { const fl need = (42 + 1.3f * PiecesAll(s)) * (Whole(s, psCompass) ? 0.75f : 1); return s.piece_dry < need * 0.5f ? 0 : 1.6f / need; }
int DeepOf(int water) { return water < 0 || kWaters[water].route < kDeepRoute ? -1 : kWaters[water].route - kDeepRoute; }

// ---- the pictures: every one is painted whole, and then only the parts one has are kept ----
namespace {
constexpr uint32_t kInk2 = 0x4a3f4c, kBrass = 0xb98238, kBrass2 = 0xe0b468, kSteel = 0x7d8794;
void Ferry(Pen& p, int x, int y) {      // 96 x 36
    p.Rect(x, y, 96, 36, 0xc9d2d2); p.Rect(x, y + 28, 96, 8, 0x5b7f8a); for (int i = 0; i < 12; ++i) p.Rect(x + i * 8 + (i & 1) * 3, y + 29 + i % 3 * 2, 4, 1, 0x86a5aa);
    for (int j = 0; j < 9; ++j) p.Rect(x + 6 + j, y + 21 + j, 85 - j * 2 + (j < 3 ? 2 - j : 0), 1, j < 2 ? 0xefe6d4 : j > 6 ? 0x6b3140 : 0x3c4654);      // the hull
    p.Rect(x + 14, y + 13, 66, 8, 0xefe6d4); p.Rect(x + 14, y + 13, 66, 1, 0xb8a88e); for (int i = 0; i < 9; ++i) p.Rect(x + 18 + i * 7, y + 16, 3, 3, i == 5 ? kWarm : 0x54606c); p.Rect(x + 22, y + 7, 46, 6, 0xe2d6c2); p.Rect(x + 22, y + 7, 46, 1, 0xb8a88e); for (int i = 0; i < 6; ++i) p.Rect(x + 26 + i * 7, y + 9, 4, 2, 0x54606c);
    p.Rect(x + 60, y + 2, 10, 5, 0xefe6d4); p.Rect(x + 61, y + 4, 8, 2, 0x54606c); p.Rect(x + 36, y, 8, 7, 0x8d5a4c); p.Rect(x + 36, y, 8, 2, 0x2b2430); p.Rect(x + 36, y + 3, 8, 1, 0xefe6d4); p.Line(x + 84, y + 4, x + 84, y + 20, kInk2); p.Line(x + 84, y + 4, x + 70, y + 7, 0x9b8d86); p.Line(x + 84, y + 4, x + 91, y + 20, 0x9b8d86); p.Rect(x + 80, y + 5, 4, 2, 0xc49a58);
    p.Rect(x + 6, y + 14, 1, 7, kInk2); p.Rect(x + 2, y + 14, 4, 3, 0xc49a58); for (int i = 0; i < 4; ++i) p.Rect(x + 8 + i * 2, y + 24, 1, 1, 0xefe6d4);
}
void Tool(Pen& p, int k, int x, int y) {      // 36 x 36
    const fl cx = x + 18, cy = y + 18; p.Rect(x, y, 36, 36, 0xe7dcc8);
    switch (k) {
        case psSextant: Hoop(p, cx, y + 8, 22, kBrass, 0.72f, 2.42f); Hoop(p, cx, y + 8, 21, kBrass2, 0.72f, 2.42f); Hoop(p, cx, y + 8, 20, kBrass, 0.72f, 2.42f); p.Line(cx, y + 5, x + 4, y + 26, kInk2, 2); p.Line(cx, y + 5, x + 32, y + 26, kInk2, 2); p.Line(cx, y + 5, x + 22, y + 31, kBrass, 2); p.Rect(x + 8, y + 14, 14, 3, kInk2); p.Rect(x + 6, y + 13, 3, 5, kBrass); p.Rect(x + 25, y + 12, 4, 6, 0x8fb0b8); Blob(p, cx, y + 5, 2.5f, kBrass2); break;
        case psGlass: Blob(p, cx, cy, 15.5f, 0x6b4230); Blob(p, cx, cy, 13.4f, kBrass); Blob(p, cx, cy, 11.6f, 0xf4ead8); for (int i = 0; i < 11; ++i) { const fl a = 2.3f + i * 0.47f; p.Line(cx + std::cos(a) * 8.5f, cy + std::sin(a) * 8.5f, cx + std::cos(a) * 10.5f, cy + std::sin(a) * 10.5f, kInk2); } p.Line(cx, cy, cx + 6, cy - 6, kBerryC, 1); p.Line(cx, cy, cx - 3, cy + 3, kInk2); Blob(p, cx, cy, 1.6f, kInk2); break;
        case psClock: p.Rect(x + 3, y + 30, 30, 4, 0x6b4230); Blob(p, cx, y + 16, 14.5f, kBrass); Blob(p, cx, y + 16, 12.2f, 0xf4ead8); for (int i = 0; i < 12; ++i) { const fl a = i * kPiF / 6; p.Rect(R(cx + std::cos(a) * 10 - 0.5f), R(y + 16 + std::sin(a) * 10 - 0.5f), 1, i % 3 ? 1 : 2, kInk2); } p.Line(cx, y + 16, cx - 6, y + 20, kInk2, 1); p.Line(cx, y + 16, cx - 5, y + 11, kInk2); Blob(p, cx, y + 16, 1.4f, kBerryC); break;      // twenty to eight
        case psCompass: p.Rect(x + 3, y + 3, 30, 30, 0x6b4230); p.Rect(x + 5, y + 5, 26, 26, 0x865741); Blob(p, cx, cy, 11.8f, kBrass2); Blob(p, cx, cy, 10.4f, 0xf4ead8); for (int j = -8; j <= 8; ++j) { const int w = (9 - std::abs(j)) / 4; p.Rect(R(cx) - w + j / 3, R(cy) + j, 2 * w + 1, 1, j < 0 ? kBerryC : kSteel); } for (int i = 0; i < 4; ++i) p.Rect(R(cx + (i == 0 ? 8 : i == 2 ? -9 : 0)), R(cy + (i == 1 ? 8 : i == 3 ? -9 : 0)), 1, 1, kInk2); break;
        default: for (int i = 0; i < 28; ++i) { const int w = i < 9 ? 3 : i < 19 ? 4 : 5; const uint32_t c = i == 8 || i == 9 || i == 18 || i == 19 || i > 25 ? kBrass2 : i < 9 ? kBrass : 0x6b4230; p.Rect(x + 4 + i, y + 28 - i * 3 / 4 - w, 1, 2 * w, c); p.Dot(x + 4 + i, y + 28 - i * 3 / 4 - w + 1, Tint(c, 0xffffff, 0.3f)); } p.Rect(x + 32, y + 3, 1, 10, 0x8fb0b8); break;
    }
}
void Chart(Pen& p, int k, int x, int y) {      // 51 x 51: soundings as lines of equal depth, drawn by the sum behind them
    const int d = k - psHole; static constexpr uint32_t shallow[4] = {0xd6e2da, 0xe4dcc4, 0xd3dce0, 0xe9e2d2}, deep[4] = {0x5a86a0, 0x9fb09c, 0x7c93a6, 0xcfd4cc};
    for (int j = 0; j < 51; ++j) for (int i = 0; i < 51; ++i) {
        const fl u = i - 25, v = j - 25, q = 2.2f * std::sin(i * 0.21f + d) + 1.8f * std::sin(j * 0.27f + i * 0.09f + d * 2); fl h; switch (d) { case 0: h = 27 - std::sqrt(u * u + v * v) + q * 0.5f; h = h > 14 ? 14 + (h - 14) * 2.4f : h * 0.9f; break; case 1: h = 20 - std::sqrt(u * u * 0.4f + (v + u * 0.4f) * (v + u * 0.4f) * 1.5f) + q * 1.4f; break; case 2: h = 15 + v * 0.5f + q * 1.5f; break; default: h = 14 + q * 0.25f; break; }
        const fl w = std::max(0.0f, h) / 5, f = w - std::floor(w); p.Dot(x + i, y + j, f < 0.16f && h > 0 && d < 3 ? Tint(deep[d], kInk2, 0.35f) : Tint(shallow[d], deep[d], Sat(std::floor(w) / 7)));
    }
    for (int i = 10; i < 51; i += 15) p.Rect(x + i, y, 1, 51, 0xc2b7a2), p.Rect(x, y + i, 51, 1, 0xc2b7a2);
    if (d == 2) { for (int i = 0; i < 6; ++i) Hoop(p, x + 16 + i * 4, y + 28, 4 + (i < 3 ? i : 5 - i), kInk2, 3.3f, 5.6f); p.Line(x + 12, y + 24, x + 40, y + 26, kInk2); } if (d == 3) { Hoop(p, x + 25, y + 25, 12, kInk2, 0, 6.3f); for (int i = 0; i < 4; ++i) p.Line(x + 25, y + 25, x + 25 + (i == 0 ? 9 : i == 2 ? -9 : 0), y + 25 + (i == 1 ? 9 : i == 3 ? -9 : 0), 0x9b8d86); }
    const int a = d == 1 ? 21 : 25, b = d == 2 ? 33 : 25; for (int i = -3; i <= 3; ++i) p.Rect(x + a + i, y + b + i, 2, 1, kBerryC), p.Rect(x + a + i, y + b - i, 2, 1, kBerryC); p.Box(x, y, 51, 51, 0x9b8d86);
}
void Picture(Pen& p, int set, int x, int y) { if (set == psFerry) Ferry(p, x, y); else if (set < psHole) Tool(p, set, x, y); else Chart(p, set, x, y); }
}  // namespace
void DrawSet(Pen& p, int set, const Saved& s, int x, int y, int fresh, fl q) {
    const PieceRow& r = kRows[set]; const int n = r.parts, w = r.across * r.tile, h = n / r.across * r.tile, t = r.tile; Picture(p, set, x, y);
    for (int i = 0; i < n; ++i) {
        const int a = x + i % r.across * t, b = y + i / r.across * t, piece = r.first + i; const bool is = HasPiece(s, piece) && !(piece == fresh && q < 1);
        if (!is) { p.Rect(a, b, t, t, kPaper2); for (int k = 0; k < t; k += 3) p.Dot(a + k, b, 0xb5a68c), p.Dot(a, b + k, 0xb5a68c); if ((i + set) % 3 == 1) p.Rect(a + t / 2, b + t / 2, 1, 1, 0xc9b9a0); }
        else { const auto on = [&](int k) { return k >= 0 && k < n && HasPiece(s, r.first + k); }; if (i % r.across && !on(i - 1)) p.Rect(a, b, 1, t, 0x9b8d86); if (i >= r.across && !on(i - r.across)) p.Rect(a, b, t, 1, 0x9b8d86); }      // torn where the next one is missing
        if (piece == fresh) { const fl o = Sat(q * 1.4f - 0.4f); if (q >= 1) continue; const int e = R((1 - o) * 14); p.Rect(a - 1, b - 1 - e, t + 2, t + 2, kPaperInk); p.Rect(a, b - e, t, t, Tint(0xffffff, kWarm, o)); }
    }
    p.Box(x - 1, y - 1, w + 2, h + 2, 0xb5a68c);
}
void DrawPiece(Pen& p, int piece, int x, int y) {      // on the hook one sees only what sort of thing it is
    const int set = PieceSetOf(piece); if (set == psFerry) { p.Rect(x - 8, y - 5, 16, 10, kCardInk); p.Rect(x - 7, y - 4, 14, 8, 0xd8ccb4); p.Rect(x - 7, y + 2, 14, 2, 0x3c4654); p.Rect(x - 3, y - 2, 4, 3, 0x54606c); p.Rect(x + 5, y - 4, 2, 3, kCardInk); }
    else if (set < psHole) { Blob(p, x, y, 6.4f, kCardInk); Blob(p, x, y, 5.2f, kBrass); Blob(p, x, y, 3, 0xf4ead8); p.Rect(x + 1, y - 7, 7, 6, kCardInk); p.Line(x, y, x - 2, y - 2, kInk2); }
    else { for (int j = -7; j <= 7; ++j) p.Rect(x - 8 + (j * 5 & 3) / 2, y + j, 16 - (j * 7 & 3) / 2, 1, std::abs(j) == 7 ? kCardInk : 0xe9e2d2); p.Rect(x - 5, y - 3, 8, 1, 0x7c93a6); p.Rect(x - 4, y, 9, 1, 0x7c93a6); p.Rect(x - 5, y + 3, 7, 1, 0x7c93a6); p.Rect(x + 3, y + 3, 2, 2, kBerryC); }
}
}  // namespace games::tide
