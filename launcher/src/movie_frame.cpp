// movie_frame.cpp -- see movie_frame.h. Our own code, MIT licensed.
//
// PlayStation movies ("STR", bitstream version 2) are still pictures, coded much
// like a JPEG with the code table of MPEG-1 video: macroblocks of 16 x 16 pixels,
// column by column, each Cr, Cb and four Y blocks of 8 x 8 frequencies.
#include "movie_frame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace ct2 {
namespace {

constexpr std::size_t kSector = 2048, kHeader = 32;

std::uint32_t u16(const std::uint8_t* p) { return std::uint32_t(p[0] | p[1] << 8); }
std::uint32_t u32(const std::uint8_t* p) { return u16(p) | u16(p + 2) << 16; }

// MPEG-1 table B.14: {code, length}, for each run of zeros the levels 1, 2, 3...
struct Code { std::uint8_t code, length; };
const Code kCodes[] = {
    {3, 2}, {4, 4}, {5, 5}, {6, 7}, {38, 8}, {33, 8}, {10, 10}, {29, 12}, {24, 12}, {19, 12}, {16, 12}, {26, 13},
    {25, 13}, {24, 13}, {23, 13}, {31, 14}, {30, 14}, {29, 14}, {28, 14}, {27, 14}, {26, 14}, {25, 14}, {24, 14},
    {23, 14}, {22, 14}, {21, 14}, {20, 14}, {19, 14}, {18, 14}, {17, 14}, {16, 14}, {24, 15}, {23, 15}, {22, 15},
    {21, 15}, {20, 15}, {19, 15}, {18, 15}, {17, 15}, {16, 15},                                             // run 0
    {3, 3}, {6, 6}, {37, 8}, {12, 10}, {27, 12}, {22, 13}, {21, 13}, {31, 15}, {30, 15}, {29, 15}, {28, 15},
    {27, 15}, {26, 15}, {25, 15}, {19, 16}, {18, 16}, {17, 16}, {16, 16},                                   // run 1
    {5, 4}, {4, 7}, {11, 10}, {20, 12}, {20, 13}, {7, 5}, {36, 8}, {28, 12}, {19, 13}, {6, 5}, {15, 10}, {18, 12},
    {7, 6}, {9, 10}, {18, 13}, {5, 6}, {30, 12}, {20, 16}, {4, 6}, {21, 12}, {7, 7}, {17, 12}, {5, 7}, {17, 13},
    {39, 8}, {16, 13}, {35, 8}, {26, 16}, {34, 8}, {25, 16}, {32, 8}, {24, 16}, {14, 10}, {23, 16}, {13, 10},
    {22, 16}, {8, 10}, {21, 16}, {31, 12}, {26, 12}, {25, 12}, {23, 12}, {22, 12}, {31, 13}, {30, 13}, {29, 13},
    {28, 13}, {27, 13}, {31, 16}, {30, 16}, {29, 16}, {28, 16}, {27, 16},
};
const std::uint8_t kLevels[32] = {40, 18, 5, 4, 3, 3, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};

const std::uint8_t kQuant[64] = {
    2,  16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
    22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83,
};
const std::uint8_t kZigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

struct Entry { std::uint8_t length = 0, run = 0, level = 0; };     // length 0: no such code

const std::vector<Entry>& table() {
    static const std::vector<Entry> t = [] {
        std::vector<Entry> all(1 << 16);
        const Code* c = kCodes;
        for (int run = 0; run < 32; ++run)
            for (int level = 1; level <= kLevels[run]; ++level, ++c) {
                const int rest = 16 - c->length;
                std::fill_n(all.begin() + (c->code << rest), std::size_t(1) << rest,
                            Entry{c->length, std::uint8_t(run), std::uint8_t(level)});
            }
        return all;
    }();
    return t;
}

// Little-endian 16-bit words, the highest bit of each first. Zeros after the end.
class Bits {
public:
    Bits(const std::uint8_t* p, std::size_t n) : p_(p), end_(n * 8) {}
    std::uint32_t peek() const {                // the next 32
        std::uint64_t v = 0;
        for (std::size_t at = pos_ / 16 * 2, i = 0; i < 3; ++i, at += 2)
            v = v << 16 | (at + 2 <= end_ / 8 ? u16(p_ + at) : 0u);
        return std::uint32_t(v >> (16 - pos_ % 16));
    }
    void skip(std::size_t n) { pos_ += n; }
    bool over() const { return pos_ > end_; }
private:
    const std::uint8_t* p_;
    std::size_t pos_ = 0, end_;
};

int signed10(std::uint32_t v) { return int(v & 0x3ff) - ((v & 0x200) ? 0x400 : 0); }

bool block(Bits& bits, int scale, float out[64]) {
    float f[64] = {};
    f[0] = float(signed10(bits.peek() >> 22) * kQuant[0]);
    bits.skip(10);
    for (int k = 0;;) {
        const std::uint32_t v = bits.peek();
        if (bits.over()) return false;
        if (v >> 30 == 2) { bits.skip(2); break; }          // end of block
        int level;
        if (v >> 26 == 1) {                                 // written out: 6 bits of run, 10 of level
            const std::uint32_t e = v >> 10 & 0xffff;
            bits.skip(22);
            k += int(e >> 10) + 1;
            level = signed10(e);
        } else {
            const Entry& e = table()[v >> 16];
            if (!e.length) return false;
            k += e.run + 1;
            level = v >> (31 - e.length) & 1 ? -e.level : e.level;
            bits.skip(std::size_t(e.length) + 1);
        }
        if (k > 63) return false;
        f[kZigzag[k]] = float(level * kQuant[kZigzag[k]] * scale) / 8.f;
    }
    static const std::array<float, 64> wave = [] {
        std::array<float, 64> w{};
        for (int x = 0; x < 8; ++x)
            for (int u = 0; u < 8; ++u)
                w[std::size_t(x * 8 + u)] = float(std::cos((2 * x + 1) * u * 3.14159265358979 / 16) * (u ? 0.5 : std::sqrt(0.125)));
        return w;
    }();
    float half[64];
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            float s = 0;
            for (int u = 0; u < 8; ++u) s += f[y * 8 + u] * wave[std::size_t(x * 8 + u)];
            half[y * 8 + x] = s;
        }
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            float s = 0;
            for (int v = 0; v < 8; ++v) s += half[v * 8 + x] * wave[std::size_t(y * 8 + v)];
            out[y * 8 + x] = s;
        }
    return true;
}

}  // namespace

bool movie_frame(const std::vector<std::uint8_t>& sectors, std::uint32_t number, Picture& out) {
    std::vector<std::uint8_t> data;
    std::uint32_t next = 0, count = 1;
    int w = 0, h = 0;
    for (std::size_t at = 0; at + kSector <= sectors.size() && next < count; at += kSector) {
        const std::uint8_t* s = sectors.data() + at;
        if (u32(s) != 0x80010160u || u32(s + 8) != number || u16(s + 4) != next) continue;
        if (!next) {
            count = u16(s + 6);
            w = int(u16(s + 16));
            h = int(u16(s + 18));
        }
        data.insert(data.end(), s + kHeader, s + kSector);
        ++next;
    }
    if (!next || next < count || w < 16 || h < 16 || w > 640 || h > 512 || w % 16 || h % 16) return false;
    const int scale = int(u16(data.data() + 4));
    if (u16(data.data() + 2) != 0x3800 || u16(data.data() + 6) != 2) return false;
    Bits bits(data.data() + 8, data.size() - 8);
    std::vector<std::uint8_t> rgb(std::size_t(w) * std::size_t(h) * 3);
    for (int mx = 0; mx < w; mx += 16)
        for (int my = 0; my < h; my += 16) {
            float b[6][64];
            for (auto& one : b)
                if (!block(bits, scale, one)) return false;
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x) {
                    const int c = y / 2 * 8 + x / 2;
                    const float cr = b[0][c], cb = b[1][c];
                    const float l = b[2 + y / 8 * 2 + x / 8][y % 8 * 8 + x % 8] + 128.f;
                    const float v[3] = {l + 1.402f * cr, l - 0.3437f * cb - 0.7143f * cr, l + 1.772f * cb};
                    std::uint8_t* p = rgb.data() + (std::size_t(my + y) * std::size_t(w) + std::size_t(mx + x)) * 3;
                    for (int i = 0; i < 3; ++i) p[i] = std::uint8_t(std::clamp(v[i] + 0.5f, 0.f, 255.f));
                }
        }
    out.w = w;
    out.h = h;
    out.rgb = std::move(rgb);
    return true;
}

}  // namespace ct2
