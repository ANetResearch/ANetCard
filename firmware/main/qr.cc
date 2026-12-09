// QR Code encoder; see qr.h. Single-threaded: the working grid is static and
// only the UI task encodes.
#include "qr.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>

namespace qr {
namespace {

enum Ecl { kL = 0, kM = 1 };

// Indexed by [ecl][version]; versions 1..10.
constexpr int8_t kEccPerBlock[2][kMaxVersion + 1] = {
    {-1, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18},
    {-1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26},
};
constexpr int8_t kBlocks[2][kMaxVersion + 1] = {
    {-1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4},
    {-1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5},
};
constexpr int kFormatEcl[2] = {1, 0};   // format bits for L and M

// Scratch for one encoding, on the heap only while Encode runs (6.9 KB the
// card needs for TLS the rest of the time).
struct Scratch {
    uint8_t grid[kMaxSize * kMaxSize];       // 1 = dark
    uint8_t function[kMaxSize * kMaxSize];   // 1 = function pattern
    uint8_t codewords[400];
};
uint8_t* grid = nullptr;
uint8_t* function = nullptr;
uint8_t* codewords = nullptr;
int size = 0;

int RawModules(int version) {
    int result = (16 * version + 128) * version + 64;
    if (version >= 2) {
        const int align = version / 7 + 2;
        result -= (25 * align - 10) * align - 55;
        if (version >= 7) result -= 36;
    }
    return result;
}

int DataCodewords(int version, Ecl ecl) {
    return RawModules(version) / 8 - kEccPerBlock[ecl][version] * kBlocks[ecl][version];
}

void SetFunction(int x, int y, bool dark) {
    grid[y * size + x] = dark;
    function[y * size + x] = 1;
}

uint8_t Mul(uint8_t x, uint8_t y) {
    int z = 0;
    for (int i = 7; i >= 0; --i) {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1) * x;
    }
    return static_cast<uint8_t>(z);
}

void Divisor(int degree, uint8_t* result) {
    std::memset(result, 0, degree);
    result[degree - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            result[j] = Mul(result[j], root);
            if (j + 1 < degree) result[j] ^= result[j + 1];
        }
        root = Mul(root, 0x02);
    }
}

void Remainder(const uint8_t* data, int len, const uint8_t* divisor, int degree, uint8_t* result) {
    std::memset(result, 0, degree);
    for (int i = 0; i < len; ++i) {
        const uint8_t factor = data[i] ^ result[0];
        std::memmove(result, result + 1, degree - 1);
        result[degree - 1] = 0;
        for (int j = 0; j < degree; ++j) result[j] ^= Mul(divisor[j], factor);
    }
}

void DrawFinder(int cx, int cy) {
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            const int dist = std::max(std::abs(dx), std::abs(dy));
            const int x = cx + dx, y = cy + dy;
            if (x >= 0 && x < size && y >= 0 && y < size) SetFunction(x, y, dist != 2 && dist != 4);
        }
    }
}

void DrawAlignment(int cx, int cy) {
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) SetFunction(cx + dx, cy + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
    }
}

int AlignmentPositions(int version, uint8_t* out) {
    if (version == 1) return 0;
    const int count = version / 7 + 2;
    const int step = (version * 4 + count * 2 + 1) / (count * 2 - 2) * 2;
    for (int i = count - 1, pos = version * 4 + 10; i >= 1; --i, pos -= step) out[i] = static_cast<uint8_t>(pos);
    out[0] = 6;
    return count;
}

void DrawFormat(Ecl ecl, int mask) {
    const int data = kFormatEcl[ecl] << 3 | mask;
    int rem = data;
    for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    const int bits = (data << 10 | rem) ^ 0x5412;
    auto bit = [&](int i) { return ((bits >> i) & 1) != 0; };
    for (int i = 0; i <= 5; ++i) SetFunction(8, i, bit(i));
    SetFunction(8, 7, bit(6));
    SetFunction(8, 8, bit(7));
    SetFunction(7, 8, bit(8));
    for (int i = 9; i < 15; ++i) SetFunction(14 - i, 8, bit(i));
    for (int i = 0; i < 8; ++i) SetFunction(size - 1 - i, 8, bit(i));
    for (int i = 8; i < 15; ++i) SetFunction(8, size - 15 + i, bit(i));
    SetFunction(8, size - 8, true);
}

void DrawVersion(int version) {
    if (version < 7) return;
    int rem = version;
    for (int i = 0; i < 12; ++i) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
    const long bits = static_cast<long>(version) << 12 | rem;
    for (int i = 0; i < 18; ++i) {
        const bool dark = (bits >> i) & 1;
        const int a = size - 11 + i % 3, b = i / 3;
        SetFunction(a, b, dark);
        SetFunction(b, a, dark);
    }
}

void DrawFunctionPatterns(int version, Ecl ecl) {
    for (int i = 0; i < size; ++i) {
        SetFunction(6, i, i % 2 == 0);
        SetFunction(i, 6, i % 2 == 0);
    }
    DrawFinder(3, 3);
    DrawFinder(size - 4, 3);
    DrawFinder(3, size - 4);
    uint8_t pos[7];
    const int n = AlignmentPositions(version, pos);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0)) continue;
            DrawAlignment(pos[i], pos[j]);
        }
    }
    DrawFormat(ecl, 0);   // placeholder, redrawn with the chosen mask
    DrawVersion(version);
}

void DrawCodewords(const uint8_t* data, int len) {
    int i = 0;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < size; ++vert) {
            for (int j = 0; j < 2; ++j) {
                const int x = right - j;
                const bool upward = ((right + 1) & 2) == 0;
                const int y = upward ? size - 1 - vert : vert;
                if (!function[y * size + x] && i < len * 8) {
                    grid[y * size + x] = (data[i >> 3] >> (7 - (i & 7))) & 1;
                    ++i;
                }
            }
        }
    }
}

bool MaskBit(int mask, int x, int y) {
    switch (mask) {
        case 0: return (x + y) % 2 == 0;
        case 1: return y % 2 == 0;
        case 2: return x % 3 == 0;
        case 3: return (x + y) % 3 == 0;
        case 4: return (x / 3 + y / 2) % 2 == 0;
        case 5: return x * y % 2 + x * y % 3 == 0;
        case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
        default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

void ApplyMask(int mask) {
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            if (!function[y * size + x] && MaskBit(mask, x, y)) grid[y * size + x] ^= 1;
        }
    }
}

bool At(int x, int y) { return grid[y * size + x] != 0; }

// Penalty rules N1–N4 of the standard.
long Penalty() {
    long result = 0;
    for (int pass = 0; pass < 2; ++pass) {   // rows, then columns
        for (int a = 0; a < size; ++a) {
            int run = 0;
            bool color = false;
            uint16_t window = 0;   // last 11 modules
            for (int b = 0; b < size; ++b) {
                const bool dark = pass == 0 ? At(b, a) : At(a, b);
                if (b == 0 || dark != color) {
                    if (run >= 5) result += 3 + (run - 5);
                    color = dark;
                    run = 1;
                } else {
                    ++run;
                }
                window = static_cast<uint16_t>(((window << 1) | dark) & 0x7FF);
                // 1011101 with four light modules on one side (inside the symbol).
                if (b >= 10 && (window == 0x5D0 || window == 0x05D)) result += 40;
            }
            if (run >= 5) result += 3 + (run - 5);
        }
    }
    for (int y = 0; y + 1 < size; ++y) {
        for (int x = 0; x + 1 < size; ++x) {
            const bool c = At(x, y);
            if (c == At(x + 1, y) && c == At(x, y + 1) && c == At(x + 1, y + 1)) result += 3;
        }
    }
    int dark = 0;
    for (int i = 0; i < size * size; ++i) dark += grid[i];
    const int total = size * size;
    const int k = (std::abs(dark * 20 - total * 10) + total - 1) / total - 1;
    result += std::max(0, k) * 10;
    return result;
}

}  // namespace

static bool EncodeInto(const char* text, Code* out, int forced_mask) {
    out->size = 0;
    const int len = static_cast<int>(std::strlen(text));
    int version = 0;
    Ecl ecl = kM;
    for (Ecl e : {kM, kL}) {
        for (int v = 1; v <= kMaxVersion && !version; ++v) {
            const int bits = 4 + (v <= 9 ? 8 : 16) + 8 * len;
            if (bits <= DataCodewords(v, e) * 8) {
                version = v;
                ecl = e;
            }
        }
        if (version) break;
    }
    if (!version) return false;
    size = version * 4 + 17;

    // Data bits: byte mode, count, bytes, terminator, padding.
    const int capacity = DataCodewords(version, ecl);
    uint8_t data[300] = {};
    int bit = 0;
    auto put = [&](uint32_t value, int count) {
        for (int i = count - 1; i >= 0; --i, ++bit) {
            if ((value >> i) & 1) data[bit >> 3] |= static_cast<uint8_t>(0x80 >> (bit & 7));
        }
    };
    put(0x4, 4);
    put(static_cast<uint32_t>(len), version <= 9 ? 8 : 16);
    for (int i = 0; i < len; ++i) put(static_cast<uint8_t>(text[i]), 8);
    put(0, std::min(4, capacity * 8 - bit));
    put(0, (8 - bit % 8) % 8);
    for (uint8_t pad = 0xEC; bit < capacity * 8; pad ^= 0xEC ^ 0x11) put(pad, 8);

    // Blocks, error correction, interleaving.
    const int blocks = kBlocks[ecl][version];
    const int ecc_len = kEccPerBlock[ecl][version];
    const int raw = RawModules(version) / 8;
    const int short_blocks = blocks - raw % blocks;
    const int short_len = raw / blocks - ecc_len;   // data bytes in a short block
    uint8_t divisor[30];
    Divisor(ecc_len, divisor);
    uint8_t ecc[5][30];
    int starts[5];
    for (int i = 0, k = 0; i < blocks; ++i) {
        const int n = short_len + (i < short_blocks ? 0 : 1);
        starts[i] = k;
        Remainder(data + k, n, divisor, ecc_len, ecc[i]);
        k += n;
    }
    int w = 0;
    for (int i = 0; i <= short_len; ++i) {
        for (int j = 0; j < blocks; ++j) {
            if (i != short_len || j >= short_blocks) codewords[w++] = data[starts[j] + i];
        }
    }
    for (int i = 0; i < ecc_len; ++i) {
        for (int j = 0; j < blocks; ++j) codewords[w++] = ecc[j][i];
    }

    std::memset(grid, 0, kMaxSize * kMaxSize);
    std::memset(function, 0, kMaxSize * kMaxSize);
    DrawFunctionPatterns(version, ecl);
    DrawCodewords(codewords, w);
    int best = 0;
    long best_penalty = -1;
    for (int mask = 0; mask < 8; ++mask) {
        ApplyMask(mask);
        DrawFormat(ecl, mask);
        const long p = Penalty();
        if (best_penalty < 0 || p < best_penalty) {
            best_penalty = p;
            best = mask;
        }
        ApplyMask(mask);   // undo (XOR)
    }
    if (forced_mask >= 0 && forced_mask < 8) best = forced_mask;
    ApplyMask(best);
    DrawFormat(ecl, best);

    out->size = size;
    out->version = version;
    out->mask = best;
    std::memset(out->dark, 0, sizeof(out->dark));
    for (int i = 0; i < size * size; ++i) {
        if (grid[i]) out->dark[i >> 3] |= static_cast<uint8_t>(1 << (i & 7));
    }
    return true;
}

bool Encode(const char* text, Code* out, int forced_mask) {
    auto* scratch = new (std::nothrow) Scratch;
    if (!scratch) {
        out->size = 0;
        return false;
    }
    grid = scratch->grid;
    function = scratch->function;
    codewords = scratch->codewords;
    const bool ok = EncodeInto(text, out, forced_mask);
    grid = function = codewords = nullptr;
    delete scratch;
    return ok;
}

void EscapeWifi(const char* in, char* out, int size) {
    int o = 0;
    for (; *in && o < size - 2; ++in) {
        if (std::strchr("\\;,:\"", *in)) out[o++] = '\\';
        out[o++] = *in;
    }
    out[o] = '\0';
}

}  // namespace qr
