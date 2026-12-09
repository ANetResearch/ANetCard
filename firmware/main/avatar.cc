#include "avatar.h"

#include <cstdlib>
#include <cstring>

#include "avatar_data.h"

namespace avatar {

#ifdef AVATAR_PROFILE
Profile g_profile;
#define AVATAR_COUNT(field, n) (g_profile.field += static_cast<uint32_t>(n))
#else
#define AVATAR_COUNT(field, n) ((void)0)
#endif

namespace {

namespace d = avatar::data;

// Rasterizer. Coordinates are fixed point: Q8 pixels for vertices, Q16 for the
// running x of an edge. Each pixel row is sampled by kSub sub-scanlines (one,
// through the cell centre, in the pixel style); a span between two crossings
// adds its exact horizontal coverage to a difference row (acc), which a prefix
// sum turns into 8-bit alpha. Shapes are processed in horizontal strips of at
// most kMaskBytes of alpha; opaque runs go to gfx::Fill and the rest to gfx::Mask.
constexpr int kSub = 4;
constexpr int kMaskBytes = 1536;   // one strip of alpha: at least 10 rows of the widest canvas
constexpr int kMaxRows = 63;       // rows per strip (sub-scanline indices fit in a byte)
#ifndef AVATAR_MAX_EDGES
#define AVATAR_MAX_EDGES 96        // the host test lowers it to exercise the fallbacks
#endif
constexpr int kMaxEdges = AVATAR_MAX_EDGES;  // edges in one strip; more halves the strip, then goes row by row
constexpr int kMaxCrossings = 96;  // crossings of one sample line (extra ones are dropped)
constexpr int kMinFillRun = 6;     // opaque runs at least this long are filled, not blended
constexpr int kPixelCells = 46;    // the pixel style has at least this many cells across
constexpr int kPixelVariant = 32;  // and uses the shape variants of this size
constexpr uint32_t kBlinkPeriodMs = 4200;
constexpr uint32_t kBlinkMs = 180;

enum Style { kStandard = 0, kOutline = 1, kPixelStyle = 2 };

struct Edge {
    int32_t x;   // Q16, relative to the strip's left pixel, at the next active sample
    int32_t dx;  // per sample
    uint8_t s0;  // active samples of the strip: [s0, s1)
    uint8_t s1;
    int8_t dir;
};

// Working state: 1152 + 384 + 304 + 1536 + 128 = 3504 bytes, allocated on the
// first Draw() and returned by Release() (the card's RAM is short; only a few
// pages show avatars).
struct Scratch {
    Edge edges[kMaxEdges];
    int32_t crossings[kMaxCrossings];
    int16_t acc[kMaxSize + 2];
    uint8_t mask[kMaskBytes];
    uint8_t row_lo[kMaxRows + 1];   // per strip row: alpha is meaningful in [row_lo, row_hi)
    uint8_t row_hi[kMaxRows + 1];
};
Scratch* scratch = nullptr;
Edge* edges = nullptr;
int32_t* crossings = nullptr;
int16_t* acc = nullptr;
uint8_t* mask = nullptr;
uint8_t* row_lo = nullptr;
uint8_t* row_hi = nullptr;

bool Acquire() {
    if (scratch) return true;
    scratch = static_cast<Scratch*>(std::malloc(sizeof(Scratch)));
    if (!scratch) return false;
    edges = scratch->edges;
    crossings = scratch->crossings;
    acc = scratch->acc;
    mask = scratch->mask;
    row_lo = scratch->row_lo;
    row_hi = scratch->row_hi;
    return true;
}

struct View {
    int n;          // logical canvas size, pixels
    int32_t k;      // pixels per vertex unit, Q20
    int x, y;       // page position of the logical canvas
    int cell;       // screen pixels per logical pixel (pixel style), else 1
    int shift;      // log2 of the sample spacing in Q8 rows: 6 (4 per row) or 8 (1 per row)
    int32_t blink;  // eye height, Q8 (256 = open)
};

inline int32_t ToX(const View& v, int32_t vx) { return ((vx - d::kViewX) * v.k) >> 12; }
inline int32_t ToY(const View& v, int32_t vy) { return ((vy - d::kViewY) * v.k) >> 12; }

// Calls fn(x0, y0, x1, y1, dir) for every non-horizontal edge of a shape, in Q8
// pixels with y0 < y1; dir is +1 for edges that run down. fn returns false to stop.
template <typename Fn>
bool ForEachEdge(const d::Shape& s, const View& v, Fn&& fn) {
    const int16_t* p = d::kVerts + s.data;
    const bool blink = (s.flags & d::kBlink) && v.blink != 256;
    const int32_t cy = (s.y0 + s.y1) / 2;
    auto load_y = [&](int32_t vy) { return ToY(v, blink ? cy + (((vy - cy) * v.blink) >> 8) : vy); };
    for (int c = 0; c < s.contours; ++c) {
        const int count = *p++;
        const int16_t* q = p;
        p += 2 * count;
        AVATAR_COUNT(vertices, count);
        int32_t xa = ToX(v, q[2 * count - 2]);
        int32_t ya = load_y(q[2 * count - 1]);
        for (int i = 0; i < count; ++i) {
            const int32_t xb = ToX(v, q[2 * i]);
            const int32_t yb = load_y(q[2 * i + 1]);
            if (ya < yb) {
                if (!fn(xa, ya, xb, yb, 1)) return false;
            } else if (ya > yb) {
                if (!fn(xb, yb, xa, ya, -1)) return false;
            }
            xa = xb;
            ya = yb;
        }
    }
    return true;
}

// Sample g lies at y = (g << shift) + half a spacing (Q8). Index of the first
// sample at or below y.
inline int FirstSample(const View& v, int32_t y) { return (y + (1 << (v.shift - 1)) - 1) >> v.shift; }

// Collects the edges that cross the samples of rows [row, row + rows).
// Returns their number, or -1 when there are more than kMaxEdges.
int BuildEdges(const d::Shape& s, const View& v, int row, int rows, int px0) {
    const int per_row = v.shift == 6 ? kSub : 1;
    const int g0 = row * per_row;
    const int g1 = (row + rows) * per_row;
    const int32_t left = static_cast<int32_t>(px0) << 16;
    const int32_t half = 1 << (v.shift - 1);
    int n = 0;
    const bool ok = ForEachEdge(s, v, [&](int32_t x0, int32_t y0, int32_t x1, int32_t y1, int dir) {
        int gs = FirstSample(v, y0);
        int ge = FirstSample(v, y1);
        if (gs < g0) gs = g0;
        if (ge > g1) ge = g1;
        if (gs >= ge) return true;
        if (n == kMaxEdges) return false;
        Edge& e = edges[n++];
        // Slope per 64 Q8 units of y; |x1 - x0| << 14 stays below 2^31 for any canvas.
        const int32_t dy = (gs << v.shift) + half - y0;
        if (v.shift == 6) {
            const int32_t slope = ((x1 - x0) << 14) / (y1 - y0);
            e.x = (x0 << 8) + ((dy * slope) >> 6) - left;
            e.dx = slope;
        } else {
            // One sample per row (pixel style): full precision, so that a cell decided by a
            // coverage near one half does not depend on where its strip starts.
            const int64_t run = static_cast<int64_t>(x1 - x0) << 8;
            e.x = (x0 << 8) + static_cast<int32_t>(run * dy / (y1 - y0)) - left;
            e.dx = static_cast<int32_t>((run << v.shift) / (y1 - y0));
        }
        e.s0 = static_cast<uint8_t>(gs - g0);
        e.s1 = static_cast<uint8_t>(ge - g0);
        e.dir = static_cast<int8_t>(dir);
        return true;
    });
    AVATAR_COUNT(edges, n);
    return ok ? n : -1;
}

// Adds the spans of one sample line (crossings[0, count): x in Q8 times two plus
// an up bit) to acc with weight wt, the nonzero winding rule deciding inside.
// Widens [lo, hi), the range of acc entries touched.
void Spans(int count, int w, int wt, int& lo, int& hi) {
    for (int i = 1; i < count; ++i) {
        const int32_t c = crossings[i];
        int j = i;
        for (; j > 0 && crossings[j - 1] > c; --j) crossings[j] = crossings[j - 1];
        crossings[j] = c;
    }
    AVATAR_COUNT(crossings, count);
    const int32_t right = static_cast<int32_t>(w) << 8;
    int wind = 0;
    int32_t start = 0;
    for (int i = 0; i < count; ++i) {
        const int32_t x = crossings[i] >> 1;
        const int prev = wind;
        wind += (crossings[i] & 1) ? 1 : -1;
        if (prev == 0) {
            start = x;
            continue;
        }
        if (wind != 0) continue;
        const int32_t xa = start < 0 ? 0 : start;
        const int32_t xb = x > right ? right : x;
        if (xb <= xa) continue;
        const int ia = xa >> 8;
        const int ib = xb >> 8;
        if (ia == ib) {
            const int c = ((xb - xa) * wt) >> 8;
            acc[ia] += c;
            acc[ia + 1] -= c;
        } else {
            const int c1 = ((256 - (xa & 255)) * wt) >> 8;
            const int c2 = ((xb & 255) * wt) >> 8;
            acc[ia] += c1;
            acc[ia + 1] += wt - c1;
            acc[ib] += c2 - wt;
            acc[ib + 1] -= c2;
        }
        if (ia < lo) lo = ia;
        if (ib + 2 > hi) hi = ib + 2;
        AVATAR_COUNT(spans, 1);
    }
}

// Prefix sum of acc[lo, hi) into strip row r, then clears those entries. Sums
// stay within 0..255: every sample line adds at most its weight to a pixel.
void Resolve(int r, int w, int lo, int hi) {
    uint8_t* out = mask + r * w;
    const int end = hi < w ? hi : w;
    int sum = 0;
    for (int i = lo; i < end; ++i) {
        sum += acc[i];
        out[i] = static_cast<uint8_t>(sum);
    }
    for (int i = lo; i < hi; ++i) acc[i] = 0;
    row_lo[r] = static_cast<uint8_t>(lo < end ? lo : 0);
    row_hi[r] = static_cast<uint8_t>(lo < end ? end : 0);
    AVATAR_COUNT(pixels, end > lo ? end - lo : 0);
}

// Weight of sample s of a row: with four, three of 64 and one of 63, so full
// coverage is 255.
inline int Weight(int per_row, int s) { return per_row == 1 ? 255 : s == kSub - 1 ? 63 : 64; }

// Rows [0, rows) of the strip from the edge list.
void ScanStrip(const View& v, int count, int rows, int w) {
    // Edges in order of their first sample, so that each sample line visits only
    // the edges that have started, from the first one that has not ended.
    for (int i = 1; i < count; ++i) {
        const Edge e = edges[i];
        int j = i;
        for (; j > 0 && edges[j - 1].s0 > e.s0; --j) edges[j] = edges[j - 1];
        edges[j] = e;
    }
    const int per_row = v.shift == 6 ? kSub : 1;
    int first = 0;
    for (int r = 0; r < rows; ++r) {
        int lo = w + 2;
        int hi = 0;
        for (int s = 0; s < per_row; ++s) {
            const int sample = r * per_row + s;
            int n = 0;
            while (first < count && edges[first].s1 <= sample) ++first;
            int i = first;
            for (; i < count && edges[i].s0 <= sample; ++i) {
                Edge& e = edges[i];
                if (sample >= e.s1) continue;
                crossings[n++] = ((e.x >> 8) * 2) | (e.dir > 0 ? 1 : 0);
                e.x += e.dx;
            }
            AVATAR_COUNT(edge_tests, i - first);
            if (n > 1) Spans(n, w, Weight(per_row, s), lo, hi);
        }
        Resolve(r, w, lo, hi);
    }
}

// One row computed straight from the vertex data, for rows with too many edges
// (fine detail at the smallest sizes).
void ScanRowDirect(const d::Shape& s, const View& v, int row, int px0, int w) {
    const int per_row = v.shift == 6 ? kSub : 1;
    int lo = w + 2;
    int hi = 0;
    for (int sub = 0; sub < per_row; ++sub) {
        const int32_t ys = ((row * per_row + sub) << v.shift) + (1 << (v.shift - 1));
        int n = 0;
        ForEachEdge(s, v, [&](int32_t x0, int32_t y0, int32_t x1, int32_t y1, int dir) {
            if (ys < y0 || ys >= y1) return true;
            const int32_t x = x0 + static_cast<int32_t>(static_cast<int64_t>(ys - y0) * (x1 - x0) / (y1 - y0)) -
                              (static_cast<int32_t>(px0) << 8);
            crossings[n++] = x * 2 | (dir > 0 ? 1 : 0);
            return n < kMaxCrossings;
        });
        if (n > 1) Spans(n, w, Weight(per_row, sub), lo, hi);
    }
    Resolve(0, w, lo, hi);
    AVATAR_COUNT(direct_rows, 1);
}

// One run of nonzero alpha: opaque stretches of kMinFillRun or more are filled,
// the rest blended.
void EmitRun(int x, int y, const uint8_t* a, int n, gfx::Color color) {
    int done = 0;
    for (int i = 0; i < n;) {
        if (a[i] != 255) {
            ++i;
            continue;
        }
        int k = i;
        while (k < n && a[k] == 255) ++k;
        if (k - i >= kMinFillRun) {
            if (i > done) gfx::Mask(x + done, y, i - done, 1, a + done, color);
            gfx::Fill(x + i, y, k - i, 1, color);
            AVATAR_COUNT(mask_pixels, i - done);
            done = k;
        }
        i = k;
    }
    if (n > done) gfx::Mask(x + done, y, n - done, 1, a + done, color);
    AVATAR_COUNT(mask_pixels, n - done);
}

// Hands strip rows [row, row + rows) to the framebuffer.
void Emit(const View& v, int px0, int row, int w, int rows, gfx::Color color) {
    const bool pixel = v.shift == 8;
    // Pixel style: half coverage of the centre line (255 / 2, rounded down) fills the cell.
    const uint8_t threshold = pixel ? 127 : 1;
    for (int r = 0; r < rows; ++r) {
        const uint8_t* line = mask + r * w;
        const int hi = row_hi[r];
        for (int i = row_lo[r]; i < hi;) {
            if (line[i] < threshold) {
                ++i;
                continue;
            }
            const int start = i;
            while (i < hi && line[i] >= threshold) ++i;
            if (pixel) {
                gfx::Fill(v.x + (px0 + start) * v.cell, v.y + (row + r) * v.cell, (i - start) * v.cell, v.cell, color);
            } else {
                EmitRun(v.x + px0 + start, v.y + row + r, line + start, i - start, color);
            }
        }
    }
}

void FillShape(const d::Shape& s, const View& v, gfx::Color color) {
    int px0 = ToX(v, s.x0) >> 8;
    int px1 = (ToX(v, s.x1) + 255) >> 8;
    int py0 = ToY(v, s.y0) >> 8;
    int py1 = (ToY(v, s.y1) + 255) >> 8;
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > v.n) px1 = v.n;
    if (py1 > v.n) py1 = v.n;
    const int w = px1 - px0;
    if (w <= 0 || py1 <= py0) return;
    AVATAR_COUNT(shapes, 1);
    const int max_rows = kMaskBytes / w < kMaxRows ? kMaskBytes / w : kMaxRows;
    for (int row = py0; row < py1;) {
        int rows = py1 - row < max_rows ? py1 - row : max_rows;
        int count;
        while ((count = BuildEdges(s, v, row, rows, px0)) < 0 && rows > 1) rows = (rows + 1) / 2;
        if (count < 0) {
            ScanRowDirect(s, v, row, px0, w);
            rows = 1;
        } else {
            ScanStrip(v, count, rows, w);
        }
        Emit(v, px0, row, w, rows, color);
        AVATAR_COUNT(strips, 1);
        row += rows;
    }
}

// Eye height for the idle blink: open, except for kBlinkMs every period.
int32_t BlinkScale(uint32_t t) {
    const uint32_t p = t % kBlinkPeriodMs;
    if (p >= kBlinkMs) return 256;
    const uint32_t half = kBlinkMs / 2;
    const uint32_t dist = p < half ? half - p : p - half;
    return static_cast<int32_t>(26 + 230 * dist / half);
}

constexpr char kDigits[] = "0123456789abcdefghjkmnpqrstvwxyz";

int DigitValue(char c) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (c == 'i' || c == 'l') return 1;
    if (c == 'o') return 0;
    for (int i = 0; i < 32; ++i) {
        if (kDigits[i] == c) return i;
    }
    return -1;
}

void DrawImpl(const Code& code, int x, int y, int size, gfx::Color background, bool animate, uint32_t time_ms) {
    if (size < kMinSize) size = kMinSize;
    if (size > kMaxSize) size = kMaxSize;
    gfx::Fill(x, y, size, size, background);
    if (!Acquire()) return;   // out of memory: the background square only

    const int palette = code.v[1] < d::kPaletteCount ? code.v[1] : 0;
    const int style = code.v[2] < d::kStyleCount ? code.v[2] : static_cast<int>(kStandard);
    const uint16_t* colors = d::kPalettes[palette];

    View v{};
    int eff = size;
    if (style == kPixelStyle) {
        v.cell = size / kPixelCells > 0 ? size / kPixelCells : 1;
        v.n = size / v.cell;
        const int off = (size - v.n * v.cell) / 2;
        v.x = x + off;
        v.y = y + off;
        v.shift = 8;
        eff = kPixelVariant;
    } else {
        v.cell = 1;
        v.n = size;
        v.x = x;
        v.y = y;
        v.shift = 6;
    }
    v.k = ((static_cast<int32_t>(v.n) << 20) + d::kViewSize / 2) / d::kViewSize;
    v.blink = 256;
    if (animate) {
        // A per-avatar phase, so that a list of contacts does not blink in step.
        uint32_t phase = 0;
        for (uint8_t b : code.v) phase = phase * 31 + b;
        v.blink = BlinkScale(time_ms + phase * 97);
    }

    struct Range {
        const d::Shape* p;
        const d::Shape* end;
    };
    Range sources[5] = {{d::kShapes, d::kShapes + d::kBaseShapes}, {}, {}, {}, {}};
    for (int i = 0; i < 4; ++i) {
        const uint8_t value = code.v[3 + i];
        if (value == 0 || value >= d::kCategorySize[i]) continue;
        const d::Item& item = d::kItems[d::kCategoryFirst[i] + value];
        sources[1 + i] = {d::kShapes + item.shape, d::kShapes + item.shape + item.count};
    }
    const uint8_t edge_role = style == kOutline ? d::kFace : d::kEdge;
    bool drawn = false;  // until something is drawn, a shape in the background colour changes nothing
    for (int layer = 0; layer < d::kLayerCount; ++layer) {
        for (Range& r : sources) {
            for (; r.p < r.end && r.p->layer == layer; ++r.p) {
                const d::Shape& s = *r.p;
                if (eff < s.min_px || eff >= s.max_px) continue;
                uint8_t role;
                if (style == kOutline) {
                    role = s.orole;
                } else {
                    if (!(s.flags & (style == kPixelStyle ? d::kPixel : d::kStd))) continue;
                    role = s.role;
                }
                if (role == d::kHidden) continue;
                if (style == kOutline && role == d::kEdge) role = d::kFace;
                if ((s.flags & d::kSkipSame) && colors[role] == colors[edge_role]) continue;
                if (!drawn && colors[role] == background) continue;
                FillShape(s, v, colors[role]);
                drawn = true;
            }
        }
    }
}

}  // namespace

Code Default() { return Code{{kVersion, 0, 0, 0, 0, 0, 0, 0}}; }

void Release() {
    std::free(scratch);
    scratch = nullptr;
    edges = nullptr;
    crossings = nullptr;
    acc = nullptr;
    mask = nullptr;
    row_lo = nullptr;
    row_hi = nullptr;
}

bool operator==(const Code& a, const Code& b) { return std::memcmp(a.v, b.v, sizeof(a.v)) == 0; }

int Encode(const Code& code, char out[kCodeChars]) {
    uint64_t bits = 0;
    for (int i = 1; i < 8; ++i) bits = (bits << 8) | code.v[i];
    bits <<= 4;  // 60 bits, 12 digits
    int n = 0;
    out[n++] = 'a';
    out[n++] = kDigits[code.v[0] & 31];
    out[n++] = '-';
    int digits = 12;
    while (digits > 0 && ((bits >> (5 * (12 - digits))) & 31) == 0) --digits;
    for (int i = 0; i < digits; ++i) out[n++] = kDigits[(bits >> (5 * (11 - i))) & 31];
    out[n] = '\0';
    return n;
}

bool Decode(const char* text, Code* code, int length) {
    if (text == nullptr || code == nullptr) return false;
    int n = 0;
    while (n < length && text[n] != '\0') ++n;
    if (n < 3 || n > 15 || (text[0] != 'a' && text[0] != 'A') || text[2] != '-') return false;
    const int version = DigitValue(text[1]);
    if (version <= 0) return false;
    uint64_t bits = 0;
    for (int i = 0; i < 12; ++i) {
        int digit = 0;
        if (3 + i < n) {
            digit = DigitValue(text[3 + i]);
            if (digit < 0) return false;
        }
        bits = (bits << 5) | static_cast<uint64_t>(digit);
    }
    bits >>= 4;
    Code c{};
    c.v[0] = static_cast<uint8_t>(version);
    for (int i = 1; i < 8; ++i) c.v[i] = static_cast<uint8_t>(bits >> (8 * (7 - i)));
    *code = c;
    return true;
}

int Count(Category category) {
    switch (category) {
        case Category::kPalette: return d::kPaletteCount;
        case Category::kStyle: return d::kStyleCount;
        default: break;
    }
    const int i = static_cast<int>(category) - static_cast<int>(Category::kHat);
    return i >= 0 && i < 4 ? d::kCategorySize[i] : 0;
}

const char* Name(Category category, int index) {
    if (index < 0 || index >= Count(category)) index = 0;
    switch (category) {
        case Category::kPalette: return d::kPaletteNames[index];
        case Category::kStyle: return d::kStyleNames[index];
        default: break;
    }
    const int i = static_cast<int>(category) - static_cast<int>(Category::kHat);
    if (i < 0 || i >= 4) return "";
    return d::kItemNames[d::kCategoryFirst[i] + index];
}

const char* CategoryName(Category category) {
    const int i = static_cast<int>(category);
    return i >= 0 && i < kCategoryCount ? d::kCategoryNames[i] : "";
}

uint8_t Get(const Code& code, Category category) {
    const int i = static_cast<int>(category);
    return i >= 0 && i < kCategoryCount ? code.v[1 + i] : 0;
}

void Set(Code* code, Category category, uint8_t value) {
    const int i = static_cast<int>(category);
    if (code != nullptr && i >= 0 && i < kCategoryCount) code->v[1 + i] = value;
}

void Draw(const Code& code, int x, int y, int size, gfx::Color background) {
    DrawImpl(code, x, y, size, background, false, 0);
}

void Draw(const Code& code, int x, int y, int size, gfx::Color background, uint32_t time_ms) {
    DrawImpl(code, x, y, size, background, true, time_ms);
}

}  // namespace avatar
