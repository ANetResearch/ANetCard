#include "art.h"

namespace games::quiet_ {
namespace {
constexpr char kLetterRows[][14] = {
    ".bbbbbbbbbbb.",
    "bbwwwwwwwwwbb",
    "bwbbwwwwwbbwb",
    "bwwwbbwbbwwwb",
    "bwwwwwbwwwwwb",
    "bwwwwwwwwwwwb",
    "blllllllllllb",
    ".bbbbbbbbbbb."};
constexpr char kLeanRows[][14] = {
    ".........bbb.",
    "....bbbbbwwbb",
    ".bbbwwwwwwbwb",
    "bbwwwwwwwbwwb",
    "bwbbwwwwbwwwb",
    "bwwwbbwbwwwwb",
    "bwwwwwbwwlllb",
    "bwwwlllllbbb.",
    "blllbbbbb....",
    ".bbb........."};
constexpr char kBellRows[][12] = {
    "....bbb....",
    "...bwwwb...",
    "..bwwwwwb..",
    ".bwwwwwwlb.",
    ".bwwwwwwlb.",
    ".bwwwwwwlb.",
    ".bwwwwwwlb.",
    "bwwwwwwwwlb",
    "bbbbbbbbbbb",
    "...bwwwb...",
    "....bbb...."};
constexpr char kDayRows[][12] = {
    ".bbbbbbbbb.",
    "bbwbbbbbwbb",
    "bbbbbbbbbbb",
    "bwwwwwwwwwb",
    "bwwwwwwwwwb",
    "bwwwwwwwwwb",
    "bwwwwwwwwwb",
    "bwwwwwwwwwb",
    "bwwwwwwwwwb",
    "blllllllllb",
    ".bbbbbbbbb."};
constexpr char kTalkRows[][16] = {
    "..bbbbbbbbbbb..",
    ".bwwwwwwwwwwwb.",
    "bwwwwwwwwwwwwwb",
    "bwwwwwwwwwwwwwb",
    "bwwwwwwwwwwwwwb",
    "bwwwwwwwwwwwwwb",
    "bwwwwwwwwwwwwwb",
    ".blwwwwwwwwwlb.",
    "..bbbwwbbbbbb..",
    "....bwb........",
    "....bb........."};
constexpr char kWordRows[][10] = {
    ".bbbbbbb.",
    "bwwwwwwwb",
    "bwggggwwb",
    "bwwwwwwwb",
    ".bbbbbbb."};
constexpr char kHandRows[][11] = {
    "...bbbbbbb",
    "..bwwwwwww",
    ".bwwwwwwww",
    ".bwwwbbbbb",
    ".bwwb.....",
    "..bb......"};
constexpr char kPhoneRows[][11] = {
    ".....bbb..",
    "....bwwbbb",
    "...bwwwwww",
    "...bwwwbbb",
    "..bwwwbwwb",
    "..bwwwbwbr",
    ".bwwwwbwwb",
    ".bwwwwwbbb",
    ".bllllllll",
    ".bbbbbbbbb"};
constexpr char kBoxRows[][12] = {
    "..........b",
    "........bbw",
    "......bbwww",
    "....bbwwwww",
    "..bbwwwwwww",
    ".bbllllllll",
    "bwbblllllll",
    "bwwwbblllll",
    "bwwwwwbblll",
    "bwwwwwwwbbl",
    "bwwwwwwbbwb",
    "bwwwwbbwwww",
    "bwwbbwwwwww",
    "bbbwwwwwwww",
    ".bbbbbbbbbb"};
constexpr char kClockRows[][16] = {
    "..bbb.....bbb..",
    ".bwwwb.b.bwwwb.",
    "bwwwbbbbbbbwwwb",
    "bwwbwwwwwwwbwwb",
    ".bbwwwwbwwwwbb.",
    "..bwwwwbwwwwb..",
    ".bwwwwwbwwwwwb.",
    ".bwwwwwrbbbwwb.",
    ".bwwwwwwwwwwwb.",
    ".bwwwwwwwwwwwb.",
    "..bwwwwwwwwwb..",
    "..bblwwwwwlbb..",
    "..bbbbbbbbbbb..",
    "..bb.......bb.."};
constexpr char kMouseRows[][10] = {
    "..kkkkk..",
    ".krrkwwk.",
    "krrrkwwwk",
    "krrrkwwwk",
    "kkkkkkkkk",
    "kwwwwwwwk",
    "kwwwwwwwk",
    "kwwwwwwwk",
    ".kwwwwwk.",
    "..kkkkk.."};
constexpr char kSitRows[][11] = {
    ".....w.w..",
    "....wkwkw.",
    "....wkkkw.",
    "...wkkfkfw",
    "...wkkkkkw",
    "..wkkkkkw.",
    "..wkkkkkw.",
    ".wkkkkkkw.",
    ".wkkkkkkw.",
    ".wkkkkkkkw",
    "..wwwwwww."};
constexpr char kLoafRows[][11] = {
    "......k.k.",
    "......kkk.",
    ".kkkkkkfkf",
    "kkkkkkkkkk",
    "kkkkkkkkk.",
    "kkkkkkkk.."};
constexpr char kWalkRows[][15] = {
    "k.........k.k.",
    "k.........kkk.",
    "k........kkfkf",
    "kk.kkkkkkkkkkk",
    ".kkkkkkkkkkkk.",
    "..kkkkkkkkkk..",
    "..kk.k..k.kk..",
    "..k..k..k..k.."};
constexpr char kStepRows[][15] = {
    "..........k.k.",
    "k.........kkk.",
    "k........kkfkf",
    "kk.kkkkkkkkkkk",
    ".kkkkkkkkkkkk.",
    "..kkkkkkkkkk..",
    "...kkk...kkk..",
    "...k.k...k.k.."};

template <int W, int H> struct Pic { uint8_t px[W * H] = {}; constexpr operator Sprite() const { return {W, H, px}; } };
constexpr uint8_t Place(char c) { return static_cast<uint8_t>(std::string_view("wbrgkfcdpl").find(c) + 1); }      // '.': npos + 1 = 0
template <size_t H, size_t N> constexpr auto Cut(const char (&rows)[H][N], bool back = false) {
    constexpr int w = N - 1; Pic<w, H> o;
    for (size_t j = 0; j < H; ++j) for (int i = 0; i < w; ++i) o.px[j * w + i] = Place(rows[j][back ? w - 1 - i : i]);
    return o;
}
// what is the same on both sides is written down to its middle column
template <size_t H, size_t N> constexpr auto Whole(const char (&rows)[H][N]) {
    constexpr int n = N - 1, w = 2 * n - 1; Pic<w, H> o;
    for (size_t j = 0; j < H; ++j) for (int i = 0; i < w; ++i) o.px[j * w + i] = Place(rows[j][i < n ? i : w - 1 - i]);
    return o;
}
// leaning to one side: the columns (or, up, the rows) move by whole pixels. K: how many over the whole length
template <int K, bool Up, int W, int H> constexpr auto Lean(const Pic<W, H>& s) {
    constexpr int n = K < 0 ? -K : K, w = W + (Up ? n : 0), h = H + (Up ? 0 : n); Pic<w, h> o;
    for (int j = 0; j < H; ++j) for (int i = 0; i < W; ++i) { const int m = Up ? H - 1 - j : i, l = Up ? H : W, d = m * (n + 1) / l, q = K > 0 ? d : n - d; o.px[(Up ? j : j + q) * w + (Up ? i + q : i)] = s.px[j * W + i]; }
    return o;
}
constexpr auto kLetterL = Cut(kLeanRows), kLetterR = Cut(kLeanRows, true); constexpr auto kLetterM = Cut(kLetterRows);
constexpr auto kBellM = Cut(kBellRows); constexpr auto kBellL = Lean<-2, true>(kBellM), kBellR = Lean<2, true>(kBellM);
constexpr auto kDayM = Cut(kDayRows); constexpr auto kDayL = Lean<-2, false>(kDayM), kDayR = Lean<2, false>(kDayM);
constexpr auto kTalk = Cut(kTalkRows); constexpr auto kWord = Cut(kWordRows); constexpr auto kHand = Whole(kHandRows); constexpr auto kPhone = Whole(kPhoneRows);
constexpr auto kBox = Whole(kBoxRows); constexpr auto kClock = Cut(kClockRows); constexpr auto kMouse = Cut(kMouseRows); constexpr auto kSit = Cut(kSitRows);
constexpr auto kWalk = Cut(kWalkRows), kStep2 = Cut(kStepRows); constexpr auto kLoafPx = Cut(kLoafRows);

constexpr const char* kThree[] = {"####.##.##.####", ".#.##..#..#.###", "###..#####..###", "###..#.##..####", "#.##.####..#..#", "####..###..####", "####..####.####", "###..#..#..#..#", "####.#####.####", "####.####..####"};
constexpr char kNine[] = ".###.#...##...#.####....#...#..##..", kBigThree[] = "####.....#....#.###.....#....#####.";
// how much of a drawing stands, by a pattern of sixteen: for things that come and go without half tones
constexpr uint8_t kGrain[] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
}  // namespace

namespace pic {
constexpr Sprite letter[3] = {kLetterL, kLetterM, kLetterR}, bell[3] = {kBellL, kBellM, kBellR}, day[3] = {kDayL, kDayM, kDayR};
constexpr Sprite talk = kTalk, word = kWord, hand = kHand, phone = kPhone, box = kBox, clock = kClock, mouse = kMouse, sit = kSit, walk[2] = {kWalk, kStep2}, loaf = kLoafPx;
}

void Dots(Pen& p, const char* s, int w, num x, num y, uint32_t c) { for (int j = 0; s[j]; ++j) if (s[j] == '#') p.Dot(x + j % w, y + j / w, c); }
void Figures(Pen& p, int n, int x, int y, uint32_t c) {
    if (n > 9) { Dots(p, kThree[n / 10 % 10], 3, x - 3, y, c); Dots(p, kThree[n % 10], 3, x + 1, y, c); } else Dots(p, kThree[n], 3, x - 1, y, c);
}
void Large(Pen& p, int n, int x, int y, uint32_t c) { Dots(p, n == 9 ? kNine : kBigThree, 5, x, y, c); }

void Badge(Pen& p, int n, int x, int y, num r, const Colors& c) {
    p.Disc(x, y, r + 1, c[1]); p.Disc(x, y, r, c[3]);
    if (r > 6) Large(p, n, x - 2, y - 3, c[1]); else Figures(p, n, x, y - 2, c[1]);
}

void Stamp(Pen& p, const Sprite& s, num ax, num ay, const Colors& c, bool flip, num a) {
    const int x = Round(ax), y = Round(ay), most = a >= 1 ? 16 : Ceil(a * 16);      // grain < a * 16
    for (int j = 0; j < s.h; ++j) {
        if (y + j < 0 || y + j >= p.h) continue;
        const uint8_t *row = s.px + j * s.w, *grain = kGrain + ((y + j) & 3) * 4; uint32_t* to = p.data + (y + j) * p.w;
        for (int i = std::max(0, -x), e = std::min<int>(s.w, p.w - x); i < e; ++i) if (const int k = row[flip ? s.w - 1 - i : i]; k && grain[(x + i) & 3] < most) to[x + i] = c[k] | kInk;
    }
}

void Little(Pen& p, int x, int y, int w, int h, int lx, int ly, Look eyes, Lips mouth, num tail, uint32_t line) {
    constexpr uint32_t INK = 0x100f12, WHITE = 0xffffff;
    const int x0 = x - (w >> 1), y0 = y - (h >> 1), b = y0 + h - 1;
    for (int j = 0; j < h; ++j) {
        const int k = std::min(j, h - 1 - j), n = k == 0 ? 2 : k == 1 ? 1 : 0;
        if (k == 0) { p.Rect(x0 + n, y0 + j, w - 2 * n, 1, line); continue; }
        p.Rect(x0 + n, y0 + j, w - 2 * n, 1, INK); p.Dot(x0 + n, y0 + j, line); p.Dot(x0 + w - 1 - n, y0 + j, line);
    }
    // the point hangs from an open place in the lower edge
    p.Rect(x - 1, b, 3, 1, INK); p.Dot(x - 2, b, line); p.Dot(x + 2, b, line);
    const int t = Round(tail);
    p.Rect(x - 1, b + 1, 3, 1, line); p.Dot(x, b + 1, INK);
    if (t == 2 || t == -2) { p.Dot(x + t / 2, b + 1, INK); p.Dot(x + t, b + 1, line); }
    p.Dot(x + t, b + 2, line);
    const int fx = x + lx, fy = y0 + std::max(2, Round((h - 5) / 2.0)) + ly, m = fy + 4;
    for (int s : {-1, 1}) {
        const int ex = s < 0 ? fx - 3 : fx + 2;
        switch (eyes) {
            case Look::kShut: p.Rect(ex, fy + 2, 2, 1, WHITE); break;
            case Look::kHalf: p.Rect(ex, fy + 1, 2, 2, WHITE); break;
            case Look::kTight: { const int o = s < 0 ? ex : ex + 1, i = s < 0 ? ex + 1 : ex; p.Dot(o, fy, WHITE); p.Dot(i, fy + 1, WHITE); p.Dot(o, fy + 2, WHITE); break; }
            case Look::kWide: p.Rect(ex, fy - 1, 2, 4, WHITE); break;
            case Look::kOpen: p.Rect(ex, fy, 2, 3, WHITE); break;
        }
    }
    switch (mouth) {
        case Lips::kOpen: p.Rect(fx - 3, m, 7, 1, WHITE); p.Rect(fx - 2, m + 1, 5, 1, WHITE); break;
        case Lips::kFlat: p.Rect(fx - 2, m + 1, 5, 1, WHITE); break;
        case Lips::kO: p.Rect(fx - 1, m, 3, 2, WHITE); break;
        case Lips::kWave: for (int i = -2; i < 3; ++i) p.Dot(fx + i, m + (i & 1 ? 0 : 1), WHITE); break;
        case Lips::kSmile: p.Dot(fx - 3, m, WHITE); p.Dot(fx + 3, m, WHITE); p.Rect(fx - 2, m + 1, 5, 1, WHITE); break;
    }
}

}  // namespace games::quiet_
