// See gs_emu.h. The local memory layouts (page / block / column tables) are the GS's, as in the
// GS User's Manual ch. 8 (the tables as OpenGOAL's common/texture/texture_conversion.h has them:
// Copyright (c) the OpenGOAL team, ISC license, third_party/989snd/LICENSE).
#include <runtime/vu/vu1.h>
#include <runtime/gs/gs_emu.h>

#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <atomic>
#include <immintrin.h>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <cmath>
#include <cstring>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace rac3::gs {

namespace {
// (M24) bytes appended to a vector by resize and memcpy: vector<uint8_t>::insert of a pointer range compiles to a byte loop here
// (GCC 15, -O2), a tenth of the game thread's time on level 1 in the stream captures and the journal
[[maybe_unused]] inline void append_bytes(std::vector<uint8_t>& v, const uint8_t* b, const uint8_t* e) {
    const size_t at = v.size(), n = static_cast<size_t>(e - b);
    v.resize(at + n);
    if (n != 0) std::memcpy(v.data() + at, b, n);
}
constexpr uint32_t VRAM = 4 * 1024 * 1024;
// (M37, testing) a check mode's count, its summary on stderr at exit ("[tag] at exit: n checked, m differ")
struct CheckTally {
    const char* tag;
    uint64_t checks = 0, bad = 0;
    explicit CheckTally(const char* t) : tag(t) {}
    ~CheckTally() {
        if (checks != 0) std::fprintf(stderr, "[%s] at exit: %llu checked, %llu differ\n", tag, static_cast<unsigned long long>(checks), static_cast<unsigned long long>(bad));
    }
};

const uint8_t BLOCK32[4][8] = {{0, 1, 4, 5, 16, 17, 20, 21}, {2, 3, 6, 7, 18, 19, 22, 23}, {8, 9, 12, 13, 24, 25, 28, 29}, {10, 11, 14, 15, 26, 27, 30, 31}};
const uint8_t COL32[2][8] = {{0, 1, 4, 5, 8, 9, 12, 13}, {2, 3, 6, 7, 10, 11, 14, 15}};
const uint8_t BLOCK16[8][4] = {{0, 2, 8, 10}, {1, 3, 9, 11}, {4, 6, 12, 14}, {5, 7, 13, 15}, {16, 18, 24, 26}, {17, 19, 25, 27}, {20, 22, 28, 30}, {21, 23, 29, 31}};
const uint8_t BLOCK16S[8][4] = {{0, 2, 16, 18}, {1, 3, 17, 19}, {8, 10, 24, 26}, {9, 11, 25, 27}, {4, 6, 20, 22}, {5, 7, 21, 23}, {12, 14, 28, 30}, {13, 15, 29, 31}};
const uint8_t PIX16[8][16] = {
    {0, 2, 8, 10, 16, 18, 24, 26, 1, 3, 9, 11, 17, 19, 25, 27},         {4, 6, 12, 14, 20, 22, 28, 30, 5, 7, 13, 15, 21, 23, 29, 31},
    {32, 34, 40, 42, 48, 50, 56, 58, 33, 35, 41, 43, 49, 51, 57, 59},   {36, 38, 44, 46, 52, 54, 60, 62, 37, 39, 45, 47, 53, 55, 61, 63},
    {64, 66, 72, 74, 80, 82, 88, 90, 65, 67, 73, 75, 81, 83, 89, 91},   {68, 70, 76, 78, 84, 86, 92, 94, 69, 71, 77, 79, 85, 87, 93, 95},
    {96, 98, 104, 106, 112, 114, 120, 122, 97, 99, 105, 107, 113, 115, 121, 123},
    {100, 102, 108, 110, 116, 118, 124, 126, 101, 103, 109, 111, 117, 119, 125, 127}};
const uint8_t PIX8[16][16] = {
    {0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54},
    {8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62},
    {33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23},
    {41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31},
    {96, 100, 112, 116, 64, 68, 80, 84, 98, 102, 114, 118, 66, 70, 82, 86},
    {104, 108, 120, 124, 72, 76, 88, 92, 106, 110, 122, 126, 74, 78, 90, 94},
    {65, 69, 81, 85, 97, 101, 113, 117, 67, 71, 83, 87, 99, 103, 115, 119},
    {73, 77, 89, 93, 105, 109, 121, 125, 75, 79, 91, 95, 107, 111, 123, 127},
    {128, 132, 144, 148, 160, 164, 176, 180, 130, 134, 146, 150, 162, 166, 178, 182},
    {136, 140, 152, 156, 168, 172, 184, 188, 138, 142, 154, 158, 170, 174, 186, 190},
    {161, 165, 177, 181, 129, 133, 145, 149, 163, 167, 179, 183, 131, 135, 147, 151},
    {169, 173, 185, 189, 137, 141, 153, 157, 171, 175, 187, 191, 139, 143, 155, 159},
    {224, 228, 240, 244, 192, 196, 208, 212, 226, 230, 242, 246, 194, 198, 210, 214},
    {232, 236, 248, 252, 200, 204, 216, 220, 234, 238, 250, 254, 202, 206, 218, 222},
    {193, 197, 209, 213, 225, 229, 241, 245, 195, 199, 211, 215, 227, 231, 243, 247},
    {201, 205, 217, 221, 233, 237, 249, 253, 203, 207, 219, 223, 235, 239, 251, 255}};
const uint16_t PIX4[16][32] = {
    {0, 8, 32, 40, 64, 72, 96, 104, 2, 10, 34, 42, 66, 74, 98, 106, 4, 12, 36, 44, 68, 76, 100, 108, 6, 14, 38, 46, 70, 78, 102, 110},
    {16, 24, 48, 56, 80, 88, 112, 120, 18, 26, 50, 58, 82, 90, 114, 122, 20, 28, 52, 60, 84, 92, 116, 124, 22, 30, 54, 62, 86, 94, 118, 126},
    {65, 73, 97, 105, 1, 9, 33, 41, 67, 75, 99, 107, 3, 11, 35, 43, 69, 77, 101, 109, 5, 13, 37, 45, 71, 79, 103, 111, 7, 15, 39, 47},
    {81, 89, 113, 121, 17, 25, 49, 57, 83, 91, 115, 123, 19, 27, 51, 59, 85, 93, 117, 125, 21, 29, 53, 61, 87, 95, 119, 127, 23, 31, 55, 63},
    {192, 200, 224, 232, 128, 136, 160, 168, 194, 202, 226, 234, 130, 138, 162, 170, 196, 204, 228, 236, 132, 140, 164, 172, 198, 206, 230, 238, 134, 142, 166, 174},
    {208, 216, 240, 248, 144, 152, 176, 184, 210, 218, 242, 250, 146, 154, 178, 186, 212, 220, 244, 252, 148, 156, 180, 188, 214, 222, 246, 254, 150, 158, 182, 190},
    {129, 137, 161, 169, 193, 201, 225, 233, 131, 139, 163, 171, 195, 203, 227, 235, 133, 141, 165, 173, 197, 205, 229, 237, 135, 143, 167, 175, 199, 207, 231, 239},
    {145, 153, 177, 185, 209, 217, 241, 249, 147, 155, 179, 187, 211, 219, 243, 251, 149, 157, 181, 189, 213, 221, 245, 253, 151, 159, 183, 191, 215, 223, 247, 255},
    {256, 264, 288, 296, 320, 328, 352, 360, 258, 266, 290, 298, 322, 330, 354, 362, 260, 268, 292, 300, 324, 332, 356, 364, 262, 270, 294, 302, 326, 334, 358, 366},
    {272, 280, 304, 312, 336, 344, 368, 376, 274, 282, 306, 314, 338, 346, 370, 378, 276, 284, 308, 316, 340, 348, 372, 380, 278, 286, 310, 318, 342, 350, 374, 382},
    {321, 329, 353, 361, 257, 265, 289, 297, 323, 331, 355, 363, 259, 267, 291, 299, 325, 333, 357, 365, 261, 269, 293, 301, 327, 335, 359, 367, 263, 271, 295, 303},
    {337, 345, 369, 377, 273, 281, 305, 313, 339, 347, 371, 379, 275, 283, 307, 315, 341, 349, 373, 381, 277, 285, 309, 317, 343, 351, 375, 383, 279, 287, 311, 319},
    {448, 456, 480, 488, 384, 392, 416, 424, 450, 458, 482, 490, 386, 394, 418, 426, 452, 460, 484, 492, 388, 396, 420, 428, 454, 462, 486, 494, 390, 398, 422, 430},
    {464, 472, 496, 504, 400, 408, 432, 440, 466, 474, 498, 506, 402, 410, 434, 442, 468, 476, 500, 508, 404, 412, 436, 444, 470, 478, 502, 510, 406, 414, 438, 446},
    {385, 393, 417, 425, 449, 457, 481, 489, 387, 395, 419, 427, 451, 459, 483, 491, 389, 397, 421, 429, 453, 461, 485, 493, 391, 399, 423, 431, 455, 463, 487, 495},
    {401, 409, 433, 441, 465, 473, 497, 505, 403, 411, 435, 443, 467, 475, 499, 507, 405, 413, 437, 445, 469, 477, 501, 509, 407, 415, 439, 447, 471, 479, 503, 511}};

uint64_t r64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
uint32_t r32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
float f32(uint32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
uint32_t bits(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

enum Psm : uint32_t { CT32 = 0, CT24 = 1, CT16 = 2, CT16S = 0xa, T8 = 0x13, T4 = 0x14, T8H = 0x1b, T4HL = 0x24, T4HH = 0x2c };
}  // namespace

Gs::Gs() : vram_(VRAM) {}

Gs& gs_global() {
    static Gs gs;
    return gs;
}

uint32_t Gs::addr32(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    static const std::array<uint32_t, 64 * 32> in_page = [] {
        std::array<uint32_t, 64 * 32> t{};
        for (uint32_t py = 0; py < 32; ++py) {
            for (uint32_t px = 0; px < 64; ++px) {
                const uint32_t block = BLOCK32[py / 8][px / 8];
                const uint32_t bx = px % 8, by = py % 8;
                const uint32_t pix = (by / 2) * 16 + COL32[by % 2][bx];
                t[py * 64 + px] = (block * 64 + pix) * 4;
            }
        }
        return t;
    }();
    const uint32_t ppr = std::max(1u, bw);
    const uint32_t page = (x >> 6) + (y >> 5) * ppr;
    return (bp * 256 + page * 8192 + in_page[((y & 31) << 6) | (x & 63)]) & (VRAM - 1);
}
uint32_t Gs::addr16(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, bool s) {
    const uint32_t ppr = std::max(1u, bw);
    const uint32_t page = x / 64 + (y / 64) * ppr;
    const uint32_t px = x % 64, py = y % 64;
    const uint32_t block = s ? BLOCK16S[py / 8][px / 16] : BLOCK16[py / 8][px / 16];
    const uint32_t pix = PIX16[py % 8][px % 16];
    return ((bp * 128 + page * 4096 + block * 128 + pix) * 2) & (VRAM - 1);
}
uint32_t Gs::addr8(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    const uint32_t ppr = std::max(1u, bw / 2);
    const uint32_t page = x / 128 + (y / 64) * ppr;
    const uint32_t px = x % 128, py = y % 64;
    const uint32_t block = BLOCK32[py / 16][px / 16];
    const uint32_t pix = PIX8[py % 16][px % 16];
    return (bp * 256 + page * 8192 + block * 256 + pix) & (VRAM - 1);
}
uint32_t Gs::addr4(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    const uint32_t ppr = std::max(1u, bw / 2);
    const uint32_t page = x / 128 + (y / 128) * ppr;
    const uint32_t px = x % 128, py = y % 128;
    const uint32_t block = BLOCK16[py / 16][px / 32];
    const uint32_t pix = PIX4[py % 16][px % 32];
    return (bp * 512 + page * 16384 + block * 512 + pix) & (VRAM * 2 - 1);
}

namespace {
// orig: (none)
// (host) the addresses' offsets inside a page (bytes; PSMT4: half bytes), per format, as addr32 / 16 / 8 / 4 give them for
// page 0: a whole texture decoded, or an upload written, adds them to its pages' bases a row at a time
struct PageTables {
    uint32_t ct32[32 * 64];
    uint32_t ct16[64 * 64], ct16s[64 * 64];
    uint32_t t8[64 * 128];
    uint32_t t4[128 * 128];
};
const PageTables& page_tables() {
    static const PageTables* t = [] {
        auto* p = new PageTables;
        for (uint32_t y = 0; y < 32; ++y)
            for (uint32_t x = 0; x < 64; ++x) p->ct32[y * 64 + x] = Gs::addr32(0, 1, x, y);
        for (uint32_t y = 0; y < 64; ++y)
            for (uint32_t x = 0; x < 64; ++x) {
                p->ct16[y * 64 + x] = Gs::addr16(0, 1, x, y, false);
                p->ct16s[y * 64 + x] = Gs::addr16(0, 1, x, y, true);
            }
        for (uint32_t y = 0; y < 64; ++y)
            for (uint32_t x = 0; x < 128; ++x) p->t8[y * 128 + x] = Gs::addr8(0, 1, x, y);
        for (uint32_t y = 0; y < 128; ++y)
            for (uint32_t x = 0; x < 128; ++x) p->t4[y * 128 + x] = Gs::addr4(0, 1, x, y);
        return p;
    }();
    return *t;
}
// orig: (none)
// (host) a CT16 / CT16S colour as texel() makes it: RGBA, the alpha from TEXA
inline uint32_t c16_rgba(uint32_t v, uint32_t ta0, uint32_t ta1, uint32_t aem) {
    const uint32_t r = (v & 0x1f) << 3, g = ((v >> 5) & 0x1f) << 3, b = ((v >> 10) & 0x1f) << 3;
    uint32_t a = (v & 0x8000) ? ta1 : ta0;
    if (aem && (v & 0x7fff) == 0 && !(v & 0x8000)) a = 0;
    return r | (g << 8) | (b << 16) | (a << 24);
}
// orig: (none)
// (host, M37) a T8 upload's row: 16 pixels from a multiple of 16 lie in one block's row, which is a fixed 16 of the 64 bytes of one of
// the block's four columns (PIX8: rows 4c .. 4c + 3 interleaved in column c). Per row of a block and quarter of its column: which of the
// 16 pixels goes to each byte (a byte shuffle's control; 0x80 none) and the bytes they take (the blend's mask)
struct T8Shuffle {
    alignas(16) uint8_t sel[16][4][16];
    alignas(16) uint8_t msk[16][4][16];
};
const T8Shuffle& t8_shuffle() {
    static const T8Shuffle t = [] {
        T8Shuffle s{};
        for (int r = 0; r < 16; ++r)
            for (int q = 0; q < 4; ++q)
                for (int b = 0; b < 16; ++b) {
                    s.sel[r][q][b] = 0x80;
                    s.msk[r][q][b] = 0;
                }
        for (int r = 0; r < 16; ++r)
            for (int j = 0; j < 16; ++j) {
                const int o = PIX8[r][j] - (r >> 2) * 64;  // (its byte in the column's 64)
                s.sel[r][o >> 4][o & 15] = static_cast<uint8_t>(j);
                s.msk[r][o >> 4][o & 15] = 0xff;
            }
        return s;
    }();
    return t;
}
// orig: (none)
// (host, M37) upload_rows' T8 pixels of one row's run (run pixels from x0 = sx + xx, their bytes p): a block row's 16 at a time with
// byte shuffles (SSSE3 / SSE4.1: the CPU's, t8_simd), the others a pixel at a time; the memory, [lo, hi) and the count of changed
// pixels as the pixel by pixel loop leaves them
__attribute__((target("ssse3,sse4.1"))) void t8_run_simd(uint8_t* m, uint32_t base, uint32_t y, uint32_t x0, const uint8_t* p, uint32_t run,
                                                         const uint32_t* row, uint32_t& lo, uint32_t& hi, uint64_t& nchg) {
    const T8Shuffle& sh = t8_shuffle();
    const uint32_t r = y & 15;
    uint32_t k = 0;
    while (k < run) {
        const uint32_t x = (x0 + k) % 2048;
        if ((x & 15) == 0 && run - k >= 16) {
            const uint32_t a0 = (base + (x >> 7) * 8192 + (row[x & 127] & ~255u) + (r >> 2) * 64) & (VRAM - 1);  // (the column's 64 bytes)
            uint8_t* line = m + a0;
            const __m128i src = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + k));
            uint64_t chg = 0;
            for (int q = 0; q < 4; ++q) {
                const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(line + q * 16));
                const __m128i n = _mm_shuffle_epi8(src, _mm_load_si128(reinterpret_cast<const __m128i*>(sh.sel[r][q])));
                const __m128i x2 = _mm_blendv_epi8(d, n, _mm_load_si128(reinterpret_cast<const __m128i*>(sh.msk[r][q])));
                const uint32_t ne = ~static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(d, x2))) & 0xffffu;
                if (ne != 0) {
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(line + q * 16), x2);
                    chg |= static_cast<uint64_t>(ne) << (q * 16);
                }
            }
            if (chg != 0) {
                lo = std::min(lo, a0 + static_cast<uint32_t>(__builtin_ctzll(chg)));
                hi = std::max(hi, a0 + 64 - static_cast<uint32_t>(__builtin_clzll(chg)));
                nchg += static_cast<uint64_t>(__builtin_popcountll(chg));
            }
            k += 16;
            continue;
        }
        const uint32_t a = (base + (x >> 7) * 8192 + row[x & 127]) & (VRAM - 1);
        if (m[a] != p[k]) {
            m[a] = p[k];
            lo = std::min(lo, a), hi = std::max(hi, a + 1);
            ++nchg;
        }
        ++k;
    }
}
// (M37) RAC3_PERF_UPLOAD_T8: 1 (default) T8 uploads by t8_run_simd where the CPU has SSE4.1, 0 a pixel at a time (as before), 2 (testing)
// both from the same memory, compared (memory, [lo, hi), counts: [gs uploadt8] at the first difference and at exit)
int upload_t8_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_UPLOAD_T8");
        const int v = e == nullptr ? 1 : std::atoi(e);
        return v != 0 && !(__builtin_cpu_supports("ssse3") && __builtin_cpu_supports("sse4.1")) ? 0 : v;
    }();
    return m;
}

// orig: (none)
// (host) `count` pixels of an upload in format PSM (CT32, CT16 / CT16S, T8, T4) from the transfer's position (xx, xy) of its
// w x h area at (sx, sy): write_pixel's result for each, a row's run at a time; the bytes that changed widen [lo, hi). `simd`: T8's
// rows by t8_run_simd (M37)
template <uint32_t PSM>
void upload_rows(uint8_t* m, uint32_t dbp, uint32_t dbw, uint32_t sx, uint32_t sy, uint32_t w, uint32_t h, const uint8_t* p, uint32_t count,
                 uint32_t& xx, uint32_t& xy, uint32_t& lo, uint32_t& hi, uint64_t& npx, uint64_t& nchg, bool simd = false) {
    const PageTables& t = page_tables();
    const uint32_t ppr = PSM == T8 || PSM == T4 ? std::max(1u, dbw / 2) : std::max(1u, dbw);
    uint32_t i = 0;
    while (i < count && xy < h) {
        const uint32_t run = std::min(count - i, w - xx);
        const uint32_t y = (sy + xy) % 2048;
        const uint32_t* row;
        uint32_t base;
        if (PSM == CT32) row = &t.ct32[(y & 31) << 6], base = dbp * 256 + (y >> 5) * ppr * 8192;
        else if (PSM == CT16) row = &t.ct16[(y & 63) << 6], base = dbp * 256 + (y >> 6) * ppr * 8192;
        else if (PSM == CT16S) row = &t.ct16s[(y & 63) << 6], base = dbp * 256 + (y >> 6) * ppr * 8192;
        else if (PSM == T8) row = &t.t8[(y & 63) << 7], base = dbp * 256 + (y >> 6) * ppr * 8192;
        else row = &t.t4[(y & 127) << 7], base = dbp * 512 + (y >> 7) * ppr * 16384;
        if (PSM == T8 && simd) {
            t8_run_simd(m, base, y, sx + xx, p + i, run, row, lo, hi, nchg);
            i += run;
        } else
        for (uint32_t k = 0; k < run; ++k, ++i) {
            const uint32_t x = (sx + xx + k) % 2048;
            if (PSM == CT32) {
                const uint32_t a = (base + (x >> 6) * 8192 + row[x & 63]) & (VRAM - 1);
                const uint32_t v = r32(p + i * 4);
                if (r32(m + a) != v) {
                    std::memcpy(m + a, &v, 4);
                    lo = std::min(lo, a), hi = std::max(hi, a + 4);
                    ++nchg;
                }
            } else if (PSM == CT16 || PSM == CT16S) {
                const uint32_t a = (base + (x >> 6) * 8192 + row[x & 63]) & (VRAM - 1);
                if (m[a] != p[i * 2] || m[a + 1] != p[i * 2 + 1]) {
                    m[a] = p[i * 2];
                    m[a + 1] = p[i * 2 + 1];
                    lo = std::min(lo, a), hi = std::max(hi, a + 2);
                    ++nchg;
                }
            } else if (PSM == T8) {
                const uint32_t a = (base + (x >> 7) * 8192 + row[x & 127]) & (VRAM - 1);
                if (m[a] != p[i]) {
                    m[a] = p[i];
                    lo = std::min(lo, a), hi = std::max(hi, a + 1);
                    ++nchg;
                }
            } else {
                const uint32_t a = (base + (x >> 7) * 16384 + row[x & 127]) & (VRAM * 2 - 1);
                const uint32_t v = (p[i >> 1] >> ((i & 1) * 4)) & 0xf;
                uint8_t& b = m[a >> 1];
                const uint8_t nb = (a & 1) ? static_cast<uint8_t>((b & 0x0f) | (v << 4)) : static_cast<uint8_t>((b & 0xf0) | v);
                if (nb != b) {
                    b = nb;
                    lo = std::min(lo, a >> 1), hi = std::max(hi, (a >> 1) + 1);
                    ++nchg;
                }
            }
        }
        npx += run;
        xx += run;
        if (xx == w) {
            xx = 0;
            ++xy;
        }
    }
}
}  // namespace

uint32_t Gs::read_pixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const {
    // (the bytes read, for the texture decodes' validity: whole words at most, inside a block)
    auto note = [this](uint32_t a, uint32_t n) {
        if (rd_track_) {
            rd_lo_[rd_slot_] = std::min(rd_lo_[rd_slot_], a);
            rd_hi_[rd_slot_] = std::max(rd_hi_[rd_slot_], a + n);
            rd_blocks_[a >> 14] |= 1ull << ((a >> 8) & 63);
        }
    };
    switch (psm) {
    case CT32: { const uint32_t a = addr32(bp, bw, x, y); note(a, 4); return r32(&vram_[a]); }
    case CT24: { const uint32_t a = addr32(bp, bw, x, y); note(a, 4); return r32(&vram_[a]) & 0xffffff; }
    case CT16:
    case CT16S: {
        const uint32_t a = addr16(bp, bw, x, y, psm == CT16S);
        note(a, 2);
        return vram_[a] | (vram_[a + 1] << 8);
    }
    case T8: { const uint32_t a = addr8(bp, bw, x, y); note(a, 1); return vram_[a]; }
    case T4: {
        const uint32_t a = addr4(bp, bw, x, y);
        note(a >> 1, 1);
        return (vram_[a >> 1] >> ((a & 1) * 4)) & 0xf;
    }
    case T8H: { const uint32_t a = addr32(bp, bw, x, y) + 3; note(a, 1); return vram_[a]; }
    case T4HL: { const uint32_t a = addr32(bp, bw, x, y) + 3; note(a, 1); return vram_[a] & 0xf; }
    case T4HH: { const uint32_t a = addr32(bp, bw, x, y) + 3; note(a, 1); return vram_[a] >> 4; }
    default: { const uint32_t a = addr32(bp, bw, x, y); note(a, 4); return r32(&vram_[a]); }
    }
}

// A write that changed bytes [a, a + n) of the local memory: logged (a run of changes in a transfer is one entry).
void Gs::note_change(uint32_t a, uint32_t n) {
    ++chg_;  // (M37: the pages' last change, for the IMAGE transfers' skip)
    for (uint32_t g = a >> 13, e = std::min<uint32_t>((a + std::max(n, 1u) - 1) >> 13, 511); g <= e; ++g) page_chg_[g] = chg_;
    if (!wr_open_ || wr_log_.empty()) {
        if (wr_log_.size() >= 8192) {  // (the oldest half forgotten: the snapshots before it are decoded again)
            wr_floor_ = wr_log_[wr_log_.size() / 2 - 1].seq;
            wr_log_.erase(wr_log_.begin(), wr_log_.begin() + static_cast<long>(wr_log_.size() / 2));
        }
        wr_log_.push_back({++wr_seq_, a, a + n});
        wr_open_ = true;
        ++gen_;
        return;
    }
    WrRange& r = wr_log_.back();
    r.lo = std::min(r.lo, a);
    r.hi = std::max(r.hi, a + n);
}

// true when a change since the snapshot touched the memory it read
bool Gs::snap_stale(const TexSnap& s) const {
    if (s.seq < wr_floor_) return true;
    for (size_t i = wr_log_.size(); i-- > 0;) {
        const WrRange& r = wr_log_[i];
        if (r.seq <= s.seq) break;
        for (int k = 0; k < 2; ++k)
            if (r.lo < s.rd_hi[k] && r.hi > s.rd_lo[k]) return true;
    }
    return false;
}

void Gs::write_pixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v) {
    // the bytes a write of this format touches (a, n), compared before and after: a write of what is
    // there is no change (the snapshots of textures stay valid)
    if (psm == CT32) {
        const uint32_t a0 = addr32(bp, bw, x, y);
        const uint32_t old = r32(&vram_[a0]);
        if (old != v) {
            std::memcpy(&vram_[a0], &v, 4);
            note_change(a0, 4);
            if (vundo_on_) vundo_.push_back({a0, 4, old});
        }
        return;
    }
    uint32_t a0 = 0, n0 = 0;
    switch (psm) {
    case CT24: a0 = addr32(bp, bw, x, y); n0 = 3; break;
    case CT16: case CT16S: a0 = addr16(bp, bw, x, y, psm == CT16S); n0 = 2; break;
    case T8: a0 = addr8(bp, bw, x, y); n0 = 1; break;
    case T4: a0 = addr4(bp, bw, x, y) >> 1; n0 = 1; break;
    case T8H: case T4HL: case T4HH: a0 = addr32(bp, bw, x, y) + 3; n0 = 1; break;
    default: break;
    }
    uint8_t before[4] = {0, 0, 0, 0};
    if (n0 != 0) std::memcpy(before, &vram_[a0], n0);
    write_pixel_raw(psm, bp, bw, x, y, v);
    if (n0 != 0 && std::memcmp(before, &vram_[a0], n0) != 0) {
        note_change(a0, n0);
        if (vundo_on_) {  // (the substitute's uploads, put back before the real range)
            uint32_t w = 0;
            std::memcpy(&w, before, 4);
            vundo_.push_back({a0, n0, w});
        }
    }
}

void Gs::write_ct32_rect(uint32_t bp, uint32_t bw, uint32_t w, uint32_t h, const uint32_t* px) {
    uint32_t lo = 0xffffffffu, hi = 0;
    for (uint32_t y = 0; y < h; ++y) {
        const uint32_t* row = px + static_cast<size_t>(y) * w;
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t a = addr32(bp, bw, x, y);
            if (r32(&vram_[a]) != row[x]) {
                std::memcpy(&vram_[a], &row[x], 4);
                if (a < lo) lo = a;
                if (a + 4 > hi) hi = a + 4;
            }
        }
    }
    if (hi > lo) {
        wr_open_ = false;
        note_change(lo, hi - lo);
        wr_open_ = false;
    }
}

void Gs::write_pixel_raw(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v) {
    switch (psm) {
    case CT32: {
        const uint32_t a = addr32(bp, bw, x, y);
        std::memcpy(&vram_[a], &v, 4);
        break;
    }
    case CT24: {
        const uint32_t a = addr32(bp, bw, x, y);
        vram_[a] = v & 0xff;
        vram_[a + 1] = (v >> 8) & 0xff;
        vram_[a + 2] = (v >> 16) & 0xff;
        break;
    }
    case CT16:
    case CT16S: {
        const uint32_t a = addr16(bp, bw, x, y, psm == CT16S);
        vram_[a] = v & 0xff;
        vram_[a + 1] = (v >> 8) & 0xff;
        break;
    }
    case T8: vram_[addr8(bp, bw, x, y)] = v & 0xff; break;
    case T4: {
        const uint32_t a = addr4(bp, bw, x, y);
        uint8_t& b = vram_[a >> 1];
        b = (a & 1) ? static_cast<uint8_t>((b & 0x0f) | ((v & 0xf) << 4)) : static_cast<uint8_t>((b & 0xf0) | (v & 0xf));
        break;
    }
    case T8H: vram_[addr32(bp, bw, x, y) + 3] = v & 0xff; break;
    case T4HL: {
        uint8_t& b = vram_[addr32(bp, bw, x, y) + 3];
        b = static_cast<uint8_t>((b & 0xf0) | (v & 0xf));
        break;
    }
    case T4HH: {
        uint8_t& b = vram_[addr32(bp, bw, x, y) + 3];
        b = static_cast<uint8_t>((b & 0x0f) | ((v & 0xf) << 4));
        break;
    }
    default: break;
    }
}

uint32_t Gs::texel(uint64_t tex0, uint64_t texa, int x, int y) const {
    const uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6), psm = bits(tex0, 20, 6);
    const uint32_t ta0 = bits(texa, 0, 8), aem = bits(texa, 15, 1), ta1 = bits(texa, 32, 8);
    const uint32_t raw = read_pixel(psm, tbp, tbw, static_cast<uint32_t>(x), static_cast<uint32_t>(y));
    switch (psm) {
    case CT32: return raw;
    case CT24: {
        const uint32_t a = (aem && raw == 0) ? 0 : ta0;
        return raw | (a << 24);
    }
    case CT16:
    case CT16S: return c16_rgba(raw, ta0, ta1, aem);
    default: break;
    }
    return clut_entry(tex0, texa, raw);
}

// an indexed texel's colour: its index `raw` looked up in the CLUT (CSM1) from cbp
uint32_t Gs::clut_entry(uint64_t tex0, uint64_t texa, uint32_t raw) const {
    const uint32_t psm = bits(tex0, 20, 6);
    const uint32_t cbp = bits(tex0, 37, 14), cpsm = bits(tex0, 51, 4), csa = bits(tex0, 56, 5);
    const uint32_t ta0 = bits(texa, 0, 8), aem = bits(texa, 15, 1), ta1 = bits(texa, 32, 8);
    const bool eight = psm == T8 || psm == T8H;
    uint32_t cx, cy;
    if (eight) {
        const uint32_t j = (raw & 0xe7) | ((raw & 0x08) << 1) | ((raw & 0x10) >> 1);
        cx = j & 0xf;
        cy = j >> 4;
    } else {
        cx = raw & 7;
        cy = raw >> 3;
        (void)csa;
    }
    rd_slot_ = 1;  // (the CLUT's bytes are a range of their own)
    const uint32_t entry = cpsm == CT32 ? read_pixel(CT32, cbp, 1, cx, cy) : c16_rgba(read_pixel(cpsm == CT16S ? CT16S : CT16, cbp, 1, cx, cy), ta0, ta1, aem);
    rd_slot_ = 0;
    return entry;
}

// orig: (none)
// (host) texel() for every texel of `img` (its size TEX0's), the bytes read noted as texel() notes them (rd_track_): the
// addresses a row at a time from the page tables, an indexed texture's CLUT entries read once each
void Gs::decode_texture(uint64_t tex0, uint64_t texa, TexImage& img) const {
    const uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6), psm = bits(tex0, 20, 6);
    const uint32_t ta0 = bits(texa, 0, 8), aem = bits(texa, 15, 1), ta1 = bits(texa, 32, 8);
    const uint32_t w = static_cast<uint32_t>(img.w), h = static_cast<uint32_t>(img.h);
    uint32_t* out = img.px.data();
    const uint8_t* m = vram_.data();
    const PageTables& t = page_tables();
    const uint32_t ppr = std::max(1u, tbw), ppr8 = std::max(1u, tbw / 2);
    uint32_t lo = rd_lo_[0], hi = rd_hi_[0];
    auto note = [&](uint32_t a, uint32_t n) {
        lo = std::min(lo, a);
        hi = std::max(hi, a + n);
        rd_blocks_[a >> 14] |= 1ull << ((a >> 8) & 63);
    };
    bool indexed = false;
    switch (psm) {
    case CT32: case CT24: case T8H: case T4HL: case T4HH:
        for (uint32_t y = 0; y < h; ++y) {
            const uint32_t* row = &t.ct32[(y & 31) * 64];
            const uint32_t base = tbp * 256 + (y >> 5) * ppr * 8192;
            uint32_t* o = out + static_cast<size_t>(y) * w;
            for (uint32_t x = 0; x < w; ++x) {
                const uint32_t a = (base + (x >> 6) * 8192 + row[x & 63]) & (VRAM - 1);
                if (psm == CT32) {
                    note(a, 4);
                    o[x] = r32(m + a);
                } else if (psm == CT24) {
                    note(a, 4);
                    const uint32_t raw = r32(m + a) & 0xffffff;
                    o[x] = raw | (((aem && raw == 0) ? 0 : ta0) << 24);
                } else {
                    note(a + 3, 1);
                    o[x] = psm == T8H ? m[a + 3] : psm == T4HL ? (m[a + 3] & 0xfu) : static_cast<uint32_t>(m[a + 3] >> 4);
                }
            }
        }
        indexed = psm != CT32 && psm != CT24;
        break;
    case CT16: case CT16S: {
        const uint32_t* tab = psm == CT16S ? t.ct16s : t.ct16;
        for (uint32_t y = 0; y < h; ++y) {
            const uint32_t* row = &tab[(y & 63) * 64];
            const uint32_t base = tbp * 256 + (y >> 6) * ppr * 8192;
            uint32_t* o = out + static_cast<size_t>(y) * w;
            for (uint32_t x = 0; x < w; ++x) {
                const uint32_t a = (base + (x >> 6) * 8192 + row[x & 63]) & (VRAM - 1);
                note(a, 2);
                o[x] = c16_rgba(m[a] | (m[a + 1] << 8), ta0, ta1, aem);
            }
        }
        break;
    }
    case T8:
        for (uint32_t y = 0; y < h; ++y) {
            const uint32_t* row = &t.t8[(y & 63) * 128];
            const uint32_t base = tbp * 256 + (y >> 6) * ppr8 * 8192;
            uint32_t* o = out + static_cast<size_t>(y) * w;
            for (uint32_t x = 0; x < w; ++x) {
                const uint32_t a = (base + (x >> 7) * 8192 + row[x & 127]) & (VRAM - 1);
                note(a, 1);
                o[x] = m[a];
            }
        }
        indexed = true;
        break;
    case T4:
        for (uint32_t y = 0; y < h; ++y) {
            const uint32_t* row = &t.t4[(y & 127) * 128];
            const uint32_t base = tbp * 512 + (y >> 7) * ppr8 * 16384;
            uint32_t* o = out + static_cast<size_t>(y) * w;
            for (uint32_t x = 0; x < w; ++x) {
                const uint32_t a = (base + (x >> 7) * 16384 + row[x & 127]) & (VRAM * 2 - 1);
                note(a >> 1, 1);
                o[x] = (m[a >> 1] >> ((a & 1) * 4)) & 0xf;
            }
        }
        indexed = true;
        break;
    default:  // (the other formats: texel() as it is)
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x) out[static_cast<size_t>(y) * w + x] = texel(tex0, texa, static_cast<int>(x), static_cast<int>(y));
        return;
    }
    rd_lo_[0] = lo;
    rd_hi_[0] = hi;
    if (!indexed) return;
    // the indices to colours: each index used looked up once (its CLUT bytes noted as texel() notes them)
    uint32_t pal[256];
    bool used[256] = {};
    const size_t n = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < n; ++i) used[out[i]] = true;
    for (uint32_t k = 0; k < 256; ++k)
        if (used[k]) pal[k] = clut_entry(tex0, texa, k);
    for (size_t i = 0; i < n; ++i) out[i] = pal[out[i]];
}

// orig: (none)
// (host) the blocks the decode just made read (rd_blocks_, cleared here) and their bytes kept in the snapshot
void Gs::snap_keep(TexSnap& s) const {
    s.runs.clear();
    s.bytes.clear();
    constexpr uint32_t kWords = sizeof rd_blocks_ / sizeof rd_blocks_[0];
    for (uint32_t i = 0; i < kWords; ++i) {
        uint64_t b = rd_blocks_[i];
        if (b == 0) continue;
        rd_blocks_[i] = 0;
        while (b != 0) {
            const uint32_t blk = i * 64 + static_cast<uint32_t>(__builtin_ctzll(b));
            b &= b - 1;
            if (!s.runs.empty() && s.runs.back().first + s.runs.back().second == blk) ++s.runs.back().second;
            else s.runs.push_back({blk, 1});
        }
    }
    for (const auto& r : s.runs) s.bytes.insert(s.bytes.end(), vram_.begin() + r.first * 256, vram_.begin() + (r.first + r.second) * 256);
}

// orig: (none)
// (host) true when the blocks the snapshot's decode read hold the bytes they held then: a decode now makes the same image
bool Gs::snap_same(const TexSnap& s) const {
    if (s.runs.empty()) return false;
    size_t o = 0;
    for (const auto& r : s.runs) {
        const size_t n = static_cast<size_t>(r.second) * 256;
        if (std::memcmp(vram_.data() + static_cast<size_t>(r.first) * 256, s.bytes.data() + o, n) != 0) return false;
        o += n;
    }
    return true;
}

namespace {
// (M36) RAC3_PERF_SNAP_LOG: 1 (default) snap_changed compares only the blocks the log's changes touched; 0 every block (as before);
// 2 (testing) both, the blocks found compared ([gs snaplog] at the first difference and every 2000 checks)
int snap_log_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_SNAP_LOG");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
}  // namespace

// orig: (none)
// (host) the snapshot's blocks whose bytes are not those it kept (block number, offset in `bytes`), in order. `logged`: only the blocks
// that the changes logged after s.bseq touched (every other block holds the bytes kept: each change of the memory is logged); false
// when the log does not reach back that far
bool Gs::snap_diff(const TexSnap& s, bool logged, std::vector<std::pair<uint32_t, size_t>>& out) const {
    out.clear();
    static thread_local std::vector<std::pair<uint32_t, uint32_t>> rg;  // (the changes' blocks, [first, end), merged)
    rg.clear();
    if (logged) {
        if (s.bseq < wr_floor_) return false;
        for (size_t i = wr_log_.size(); i-- > 0;) {
            const WrRange& r = wr_log_[i];
            if (r.seq <= s.bseq) break;
            if (r.hi > r.lo) rg.push_back({r.lo >> 8, (r.hi + 255) >> 8});
            if (rg.size() > 4096) return false;
        }
        std::sort(rg.begin(), rg.end());
        size_t k = 0;
        for (size_t i = 0; i < rg.size(); ++i) {
            if (k != 0 && rg[i].first <= rg[k - 1].second) rg[k - 1].second = std::max(rg[k - 1].second, rg[i].second);
            else rg[k++] = rg[i];
        }
        rg.resize(k);
    }
    size_t o = 0, j = 0;
    for (const auto& r : s.runs) {
        const uint32_t end = r.first + r.second;
        for (uint32_t b = r.first; b < end; ++b, o += 256) {
            if (logged) {
                while (j < rg.size() && rg[j].second <= b) ++j;
                if (j == rg.size()) return true;  // (the runs are in address order: no change at or past this block)
                if (b < rg[j].first) {  // (to the next change's first block)
                    const uint32_t to = std::min(end, rg[j].first);
                    o += static_cast<size_t>(to - b - 1) * 256;
                    b = to - 1;
                    continue;
                }
            }
            if (std::memcmp(vram_.data() + static_cast<size_t>(b) * 256, s.bytes.data() + o, 256) != 0) out.push_back({b, o});
        }
    }
    return true;
}

// orig: (none)
// (host) the snapshot's blocks whose bytes are not those it kept: marked in rd_blocks_, their bytes kept now; returns how many
uint32_t Gs::snap_changed(TexSnap& s) const {
    static thread_local std::vector<std::pair<uint32_t, size_t>> d, d2;
    const int mode = snap_log_mode();
    if (mode == 0 || !snap_diff(s, true, d)) snap_diff(s, false, d);
    else if (mode == 2) {
        static uint64_t checks = 0, bad = 0;
        snap_diff(s, false, d2);
        ++checks;
        if (d != d2 && bad++ == 0) std::fprintf(stderr, "[gs snaplog] the log's blocks (%zu) differ from every block's compare (%zu)\n", d.size(), d2.size());
        if (checks % 2000 == 0) std::fprintf(stderr, "[gs snaplog] %llu checks, %llu differ\n", static_cast<unsigned long long>(checks), static_cast<unsigned long long>(bad));
        d.swap(d2);
    }
    for (const auto& [b, o] : d) {
        std::memcpy(s.bytes.data() + o, vram_.data() + static_cast<size_t>(b) * 256, 256);
        rd_blocks_[b >> 6] |= 1ull << (b & 63);
    }
    return static_cast<uint32_t>(d.size());
}

// orig: (none)
// (host) a CT32 texture's texels in the blocks marked in rd_blocks_ decoded again (an 8 x 8 tile of texels is in one block);
// returns how many
size_t Gs::redecode_ct32(uint64_t tex0, TexImage& img) const {
    const uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6);
    const uint32_t w = static_cast<uint32_t>(img.w), h = static_cast<uint32_t>(img.h), ppr = std::max(1u, tbw);
    const uint32_t* tab = page_tables().ct32;
    const uint8_t* m = vram_.data();
    size_t n = 0;
    for (uint32_t y0 = 0; y0 < h; y0 += 8)
        for (uint32_t x0 = 0; x0 < w; x0 += 8) {
            const uint32_t a0 = (tbp * 256 + ((x0 >> 6) + (y0 >> 5) * ppr) * 8192 + tab[((y0 & 31) << 6) | (x0 & 63)]) & (VRAM - 1);
            if ((rd_blocks_[a0 >> 14] >> ((a0 >> 8) & 63) & 1) == 0) continue;
            for (uint32_t y = y0; y < std::min(y0 + 8, h); ++y)
                for (uint32_t x = x0; x < std::min(x0 + 8, w); ++x) {
                    const uint32_t a = (tbp * 256 + ((x >> 6) + (y >> 5) * ppr) * 8192 + tab[((y & 31) << 6) | (x & 63)]) & (VRAM - 1);
                    img.px[static_cast<size_t>(y) * w + x] = r32(m + a);
                    ++n;
                }
        }
    return n;
}

std::shared_ptr<const TexImage> Gs::texture_at_kick(uint64_t tex0, uint64_t texa) {
    static const bool verify = std::getenv("RAC3_TEX_VERIFY") != nullptr;
    find_kept_ = false;
    std::shared_ptr<const TexImage> img = texture_find(tex0, texa);
    if (verify && !find_kept_) {  // testing (RAC3_TEX_VERIFY): the image (decoded now or kept) compared with texel()'s, texel by texel
        static uint64_t s_checked = 0, s_bad = 0;
        ++s_checked;
        bool same = img->w == 1 << std::min(10u, bits(tex0, 26, 4)) && img->h == 1 << std::min(10u, bits(tex0, 30, 4));
        for (int y = 0; same && y < img->h; ++y)
            for (int x = 0; same && x < img->w; ++x) same = img->px[static_cast<size_t>(y) * img->w + x] == texel(tex0, texa, x, y);
        if (!same)
            std::fprintf(stderr, "[gs verify] texture %016llx %016llx differs (%llu so far)\n", static_cast<unsigned long long>(tex0), static_cast<unsigned long long>(texa), static_cast<unsigned long long>(++s_bad));
        if (s_checked % 5000 == 0) std::fprintf(stderr, "[gs verify] %llu textures checked, %llu differ\n", static_cast<unsigned long long>(s_checked), static_cast<unsigned long long>(s_bad));
    }
    return img;
}

std::shared_ptr<const TexImage> Gs::texture_find(uint64_t tex0, uint64_t texa) {
    ++tex_stats_.lookups;
    TexSnap& s = tex_snaps_[{tex0 & 0x1fffffffffffffffull, texa}];  // CLD not part of the image
    if (s.img != nullptr) {
        if (s.gen == gen_) {
            find_kept_ = true;  // (testing: RAC3_TEX_VERIFY checks the others)
            return s.img;
        }
        // the memory it read as it was (not changed since, or its blocks' bytes those it read): the same image
        const bool ct32 = bits(tex0, 20, 6) == CT32;
        if (!snap_stale(s) || (!ct32 && snap_same(s))) {
            s.gen = gen_;
            wr_open_ = false;  // (a change from here on is later than the snapshot)
            s.seq = wr_seq_;
            return s.img;
        }
        // (host) CT32 (the large ones: a frame read as a texture, which spans the whole memory): the image again from the
        // blocks whose bytes changed only, the rest the snapshot's (a texel's colour is its word's)
        if (ct32 && !s.runs.empty()) {
            const uint32_t changed = snap_changed(s);
            if (changed != 0) {
                ++tex_stats_.decodes;
                ++tex_stats_.remakes;
                s.img = ct32_remake(tex0, s);
                for (const auto& r : s.runs)  // (rd_blocks_ cleared)
                    for (uint32_t b = r.first; b < r.first + r.second; ++b) rd_blocks_[b >> 6] = 0;
            }
            s.gen = gen_;
            wr_open_ = false;
            s.seq = wr_seq_;
            s.bseq = wr_seq_;  // (M36: every block's bytes the memory's now)
            return s.img;
        }
    }
    auto img = std::make_shared<TexImage>();
    img->id = ++tex_ids_;
    img->w = 1 << std::min(10u, bits(tex0, 26, 4));
    img->h = 1 << std::min(10u, bits(tex0, 30, 4));
    img->px.resize(static_cast<size_t>(img->w) * img->h);
    ++tex_stats_.decodes;
    tex_stats_.texels += img->px.size();
    rd_track_ = true;
    for (int k = 0; k < 2; ++k) {
        rd_lo_[k] = 0xffffffffu;
        rd_hi_[k] = 0;
    }
    decode_texture(tex0, texa, *img);
    rd_track_ = false;
    for (int k = 0; k < 2; ++k) {
        s.rd_lo[k] = rd_lo_[k];
        s.rd_hi[k] = rd_hi_[k];
    }
    snap_keep(s);
    s.gen = gen_;
    wr_open_ = false;
    s.seq = wr_seq_;
    s.bseq = wr_seq_;  // (M36)
    s.img = img;
    s.own = img;  // (M37: a decode starts the kept images again)
    s.spares.clear();
    return img;
}

namespace {
// (M37) RAC3_PERF_TEX_RECYCLE: 1 (default) a CT32 snapshot's image made again in one of its earlier images no primitive holds any more
// (the blocks changed since that one taken again), 0 a copy of the whole image with the changed blocks taken again (as before), 2
// (testing) both, compared ([gs texrecycle] at the first difference and every 2000 remakes)
int tex_recycle_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_TEX_RECYCLE");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
}  // namespace

// orig: (none)
// (host, M37) a CT32 snapshot's next image: its image with the blocks marked in rd_blocks_ (snap_changed's) decoded again. Made in a
// kept earlier image no one else holds (its blocks changed since marked too: the rest hold what the memory holds, as in the image),
// else a copy of the image; the image it replaces kept for later
std::shared_ptr<const TexImage> Gs::ct32_remake(uint64_t tex0, TexSnap& s) {
    constexpr size_t kSpares = 8, kSpareBlocks = 1u << 15;
    const int mode = tex_recycle_mode();
    // the blocks this remake takes again (snap_changed's, marked in rd_blocks_): every kept image's from now on
    static thread_local std::vector<uint32_t> now;
    now.clear();
    if (mode != 0)
        for (const auto& r : s.runs)
            for (uint32_t b = r.first; b < r.first + r.second; ++b)
                if (rd_blocks_[b >> 6] >> (b & 63) & 1) now.push_back(b);
    std::shared_ptr<TexImage> ref;  // (check mode: the copy as before)
    if (mode == 2) {
        ref = std::make_shared<TexImage>(*s.img);
        redecode_ct32(tex0, *ref);
    }
    std::shared_ptr<TexImage> img;
    if (mode != 0 && s.own != nullptr && s.own.get() == s.img.get()) {
        for (size_t i = 0; i < s.spares.size(); ++i)
            if (s.spares[i].img.use_count() == 1) {  // (only the snapshot holds it: the primitives that sampled it are gone)
                std::atomic_thread_fence(std::memory_order_acquire);  // (their threads' last reads of it before the writes here)
                img = std::move(s.spares[i].img);
                for (const uint32_t b : s.spares[i].blocks) rd_blocks_[b >> 6] |= 1ull << (b & 63);
                s.spares.erase(s.spares.begin() + static_cast<long>(i));
                break;
            }
    }
    if (img != nullptr) {
        ++tex_stats_.recycled;
    } else {
        img = std::make_shared<TexImage>(*s.img);
        tex_stats_.copied += img->px.size();
    }
    img->id = ++tex_ids_;
    tex_stats_.texels += redecode_ct32(tex0, *img);
    if (ref != nullptr) {
        static CheckTally tally("gs texrecycle");
        ++tally.checks;
        if ((ref->w != img->w || ref->h != img->h || ref->px != img->px) && tally.bad++ == 0)
            std::fprintf(stderr, "[gs texrecycle] a remade image differs from the copy (tex0 %016llx)\n", static_cast<unsigned long long>(tex0));
        if (tally.checks % 2000 == 0) std::fprintf(stderr, "[gs texrecycle] %llu remakes checked, %llu differ\n", static_cast<unsigned long long>(tally.checks), static_cast<unsigned long long>(tally.bad));
    }
    if (mode != 0) {
        // (the kept images' changed blocks: this remake's added; the image replaced kept with this remake's; the oldest dropped)
        for (auto it = s.spares.begin(); it != s.spares.end();) {
            it->blocks.insert(it->blocks.end(), now.begin(), now.end());
            if (it->blocks.size() > kSpareBlocks) it = s.spares.erase(it);
            else ++it;
        }
        if (s.own != nullptr && s.own.get() == s.img.get()) {
            if (s.spares.size() >= kSpares) s.spares.erase(s.spares.begin());
            s.spares.push_back({std::move(s.own), now});
        }
        s.own = img;
    } else {
        s.own.reset();
    }
    return img;
}

void Gs::vertex_kick(const Vertex& vin, bool draw) {
    const uint64_t prim = bits(regs_[0x1a], 0, 1) ? regs_[0x00] : (regs_[0x1b] & ~7ull) | (regs_[0x00] & 7);
    const int ctx = bits(prim, 9, 1);
    const uint64_t off = regs_[0x18 + ctx];
    Vertex v = vin;
    v.x = (v.x - static_cast<float>(bits(off, 0, 16))) / 16.0f;
    v.y = (v.y - static_cast<float>(bits(off, 32, 16))) / 16.0f;
    queue_.push_back(v);
    const int type = bits(regs_[0x00], 0, 3);
    int need = 0, assembled = 0;
    switch (type) {
    case 0: need = 1; assembled = 0; break;
    case 1: case 2: need = 2; assembled = 1; break;
    case 3: case 4: case 5: need = 3; assembled = 3; break;
    case 6: need = 2; assembled = 6; break;
    default: queue_.clear(); return;
    }
    if (static_cast<int>(queue_.size()) < need) return;
    if (draw && type != 0 && !no_prims_ && gif_dry_ != nullptr) {  // (host, a `gif` dry span: the host draws it; its texture's picture now)
        ++dry_gif_kicks_;
        if (bits(prim, 4, 1) != 0) dry_picture(*gif_dry_, regs_[0x06 + ctx]);
        draw = false;
    }
    if (draw && type != 0 && !no_prims_) {
        if (scr_prim_ >= 0) screen_picture();  // (the frame's picture put back before this primitive)
        Primitive& p = prims_.emplace_back();  // (M37: made in its place in the list, not moved there)
        p.type = assembled;
        DrawState& s = p.st;
        s.prim = prim;
        s.tex0 = regs_[0x06 + ctx];
        s.clamp = regs_[0x08 + ctx];
        s.tex1 = regs_[0x14 + ctx];
        s.miptbp1 = regs_[0x34 + ctx];
        s.alpha = regs_[0x42 + ctx];
        s.test = regs_[0x47 + ctx];
        s.scissor = regs_[0x40 + ctx];
        s.fba = regs_[0x4a + ctx];
        s.frame = regs_[0x4c + ctx];
        s.zbuf = regs_[0x4e + ctx];
        s.texa = regs_[0x3b];
        s.colclamp = regs_[0x46];
        s.pabe = regs_[0x49];
        s.fogcol = regs_[0x3d];
        s.dthe = regs_[0x45];
        s.xyoffset = off;
        p.v.assign(queue_.end() - need, queue_.end());
        if (bits(prim, 4, 1) != 0) {
            // mipmapping (TEX1 MXL > 0, MMIN *_MIPMAP_*): the GS picks the level per pixel from
            // its LOD (LCM 0: log2(1 / |Q|) << L + K, Q interpolated; LCM 1: K), rounded, clamped
            // to MXL; level n's base / width from MIPTBP1 (levels 1..3), its size halved n times.
            // All the levels are read at the kick (mip_lo 0, mip_n MXL); the draw picks per pixel. (Before, only the levels the
            // primitive's vertices span, the pixels' level clamped to them: a triangle's drawing state then depended on its
            // vertices' Q, and so did where the drawing's runs of one state end, which the AFAIL split's two passes see; the MRP's
            // batches, gs_emu.h HostBatch, bind all the levels too)
            const uint32_t mxl = std::min(bits(s.tex1, 2, 3), 3u);
            const bool mipmapped = mxl != 0 && !bits(prim, 8, 1) && bits(s.tex1, 6, 3) >= 2;
            // (the last primitive's textures when nothing they depend on changed: texture_at_kick would return the same pictures)
            TexMemo& tm = tex_memo_;
            if (tm.valid && tm.gen == gen_ && tm.tex0 == s.tex0 && tm.texa == s.texa && tm.mxl == (mipmapped ? mxl : 0u) && (!mipmapped || tm.miptbp1 == s.miptbp1)) {
                p.tex = tm.tex;
                for (uint32_t l = 0; l < tm.mxl; ++l) {
                    p.mip_tex0[l] = tm.mip_tex0[l];
                    p.mip_tex[l] = tm.mip_tex[l];
                }
                p.mip_n = static_cast<int>(tm.mxl);
            } else if (mipmapped) {
                for (uint32_t l = 1; l <= mxl; ++l) {
                    const uint32_t lv = l - 1;
                    const uint64_t tbp = bits(s.miptbp1, static_cast<int>(20 * lv), 14), tbw = bits(s.miptbp1, static_cast<int>(20 * lv + 14), 6);
                    const uint64_t tw = bits(s.tex0, 26, 4), th = bits(s.tex0, 30, 4);
                    const uint64_t ntw = tw > lv + 1 ? tw - lv - 1 : 0, nth = th > lv + 1 ? th - lv - 1 : 0;
                    p.mip_tex0[lv] = (s.tex0 & ~((0x3fffull) | (0x3full << 14) | (0xfull << 26) | (0xfull << 30))) | tbp | (tbw << 14) | (ntw << 26) | (nth << 30);
                    p.mip_tex[lv] = texture_at_kick(p.mip_tex0[lv], s.texa);
                }
                p.mip_lo = 0;
                p.mip_n = static_cast<int>(mxl);
            }
            if (!p.tex) {
                p.tex = texture_at_kick(s.tex0, s.texa);
                tm.valid = true;
                tm.gen = gen_;
                tm.tex0 = s.tex0;
                tm.texa = s.texa;
                tm.miptbp1 = s.miptbp1;
                tm.mxl = static_cast<uint32_t>(p.mip_n);
                tm.tex = p.tex;
                for (int l = 0; l < p.mip_n; ++l) {
                    tm.mip_tex0[l] = p.mip_tex0[l];
                    tm.mip_tex[l] = p.mip_tex[l];
                }
            }
        }
        if (!bits(prim, 3, 1))  // flat: the last vertex's colour
            for (Vertex& w : p.v) { w.r = p.v.back().r; w.g = p.v.back().g; w.b = p.v.back().b; w.a = p.v.back().a; }
        p.vu = vu_kick_;
        p.vu_start = vu_kick_ ? vu1::g_last_start : 0;
        p.moby = moby_kick_;
        // a substituted range: both kept, marked (the drawing takes the projected 3D from the substitute, the 2D from the
        // real range: gs_draw.cpp)
        p.sub = sub_wide_ ? 1 : sub_drop_ ? 2 : 0;
        p.wide = sub_wide_;
        if (sub_drop_) ++sub_dropped_;
        p.fx = fx_now_;
        p.fx_id = fx_id_;
        p.twin = twin_kicks_ ? 2 : 0;
        p.hud = hud_now_;
        p.hud_id = hud_id_;
        if (hud_id_ != 0) hud_log(p);
    }
    switch (type) {
    case 2: queue_.erase(queue_.begin(), queue_.end() - 1); break;
    case 4: queue_.erase(queue_.begin()); break;
    case 5: queue_.erase(queue_.begin() + 1); break;
    default: queue_.clear(); break;
    }
}

// orig: (none) (testing, RAC3_HUD_LOG=1: src/render/hud_wide.h) the box of each HUD element's primitives, as its primitives come
void Gs::hud_log(const Primitive& p) {
    static const bool on = std::getenv("RAC3_HUD_LOG") != nullptr && std::atoi(std::getenv("RAC3_HUD_LOG")) != 0;
    if (!on || p.v.empty()) return;
    static uint32_t id = 0, n = 0;
    static float x0, x1, y0, y1;
    static int fbp = 0;
    if (p.hud_id != id) {
        if (id != 0) std::fprintf(stderr, "[hud-gs] #%u: %u prims, x %.1f..%.1f y %.1f..%.1f, fbp %d\n", id, n, x0, x1, y0, y1, fbp);
        id = p.hud_id;
        n = 0;
        x0 = y0 = 1e9f;
        x1 = y1 = -1e9f;
        fbp = static_cast<int>(bits(p.st.frame, 0, 9));
    }
    ++n;
    for (const Vertex& q : p.v) {
        x0 = std::min(x0, q.x);
        x1 = std::max(x1, q.x);
        y0 = std::min(y0, q.y);
        y1 = std::max(y1, q.y);
    }
}

void Gs::add_host_batch(std::shared_ptr<const HostBatch> b, bool twin) {
    if (scr_prim_ >= 0) screen_picture();  // (the frame's picture put back before it, as before a kicked primitive)
    Primitive p;
    p.type = 9;
    if (!b->groups.empty()) p.st = b->groups.front().st;
    p.vu = true;
    p.vu_start = vu1::g_last_start;
    p.moby = moby_kick_;
    p.sub = sub_wide_ ? 1 : sub_drop_ ? 2 : 0;
    p.wide = sub_wide_;
    p.fx = fx_now_;
    p.fx_id = fx_id_;
    p.batch = std::move(b);
    p.twin = twin ? 1 : 0;
    prims_.push_back(std::move(p));
}

bool Gs::host_group(const uint64_t* r, HostBatch::Group& g) {
    // (vertex_kick's drawing state, for the registers given)
    const uint64_t prim = bits(r[0x1a], 0, 1) ? r[0x00] : (r[0x1b] & ~7ull) | (r[0x00] & 7);
    const int ctx = bits(prim, 9, 1);
    g = HostBatch::Group{};
    DrawState& s = g.st;
    s.prim = prim;
    s.tex0 = r[0x06 + ctx];
    s.clamp = r[0x08 + ctx];
    s.tex1 = r[0x14 + ctx];
    s.miptbp1 = r[0x34 + ctx];
    s.alpha = r[0x42 + ctx];
    s.test = r[0x47 + ctx];
    s.scissor = r[0x40 + ctx];
    s.fba = r[0x4a + ctx];
    s.frame = r[0x4c + ctx];
    s.zbuf = r[0x4e + ctx];
    s.texa = r[0x3b];
    s.colclamp = r[0x46];
    s.pabe = r[0x49];
    s.fogcol = r[0x3d];
    s.dthe = r[0x45];
    s.xyoffset = r[0x18 + ctx];
    g.flat = bits(prim, 3, 1) == 0;
    if (bits(prim, 4, 1) == 0) return true;
    if (bits(prim, 8, 1) != 0) return false;  // (FST)
    const uint32_t mxl = std::min(bits(s.tex1, 2, 3), 3u);
    if (mxl != 0 && bits(s.tex1, 6, 3) >= 2) {
        for (uint32_t l = 1; l <= mxl; ++l) {
            const uint32_t lv = l - 1;
            const uint64_t tbp = bits(s.miptbp1, static_cast<int>(20 * lv), 14), tbw = bits(s.miptbp1, static_cast<int>(20 * lv + 14), 6);
            const uint64_t tw = bits(s.tex0, 26, 4), th = bits(s.tex0, 30, 4);
            const uint64_t ntw = tw > lv + 1 ? tw - lv - 1 : 0, nth = th > lv + 1 ? th - lv - 1 : 0;
            g.mip_tex0[lv] = (s.tex0 & ~((0x3fffull) | (0x3full << 14) | (0xfull << 26) | (0xfull << 30))) | tbp | (tbw << 14) | (ntw << 26) | (nth << 30);
            g.mip_tex[lv] = texture_at_kick(g.mip_tex0[lv], s.texa);
        }
        g.mip_n = static_cast<int>(mxl);
    }
    g.tex = texture_at_kick(s.tex0, s.texa);
    return true;
}

void Gs::write_reg(uint32_t reg, uint64_t v) {
    reg &= 0x7f;
    regs_[reg] = v;
    switch (reg) {
    case 0x00: queue_.clear(); break;  // PRIM
    case 0x01:
        cur_.r = bits(v, 0, 8); cur_.g = bits(v, 8, 8); cur_.b = bits(v, 16, 8); cur_.a = bits(v, 24, 8);
        cur_.q = f32(bits(v, 32, 32));
        break;
    case 0x02: cur_.s = f32(bits(v, 0, 32)); cur_.t = f32(bits(v, 32, 32)); break;
    case 0x03: cur_.u = bits(v, 0, 14) / 16.0f; cur_.v = bits(v, 16, 14) / 16.0f; break;
    case 0x0a: cur_.fog = bits(v, 56, 8); break;
    case 0x04: case 0x0c: {  // XYZF2 / XYZF3
        Vertex k = cur_;
        k.x = static_cast<float>(bits(v, 0, 16)); k.y = static_cast<float>(bits(v, 16, 16)); k.z = bits(v, 32, 24); k.fog = bits(v, 56, 8);
        vertex_kick(k, reg == 0x04);
        break;
    }
    case 0x05: case 0x0d: {  // XYZ2 / XYZ3
        Vertex k = cur_;
        k.x = static_cast<float>(bits(v, 0, 16)); k.y = static_cast<float>(bits(v, 16, 16)); k.z = bits(v, 32, 32);
        vertex_kick(k, reg == 0x05);
        break;
    }
    case 0x53:  // TRXDIR: host -> local
        if (bits(v, 0, 2) == 0) {
            xfer_ = true; xx_ = 0; xy_ = 0; xpend_.clear(); wr_open_ = false;
            if (scr_bw_ != 0 || pic_bw_ != 0) screen_transfer(bits(regs_[0x50], 32, 14));
        }
        else {
            xfer_ = false;
            if (bits(v, 0, 2) == 1) ++store_seq_;  // local -> host (gs_store.h)
        }
        break;
    case 0x61: hw_gs_finish(); break;  // FINISH: the drawing before it is done at once here (CSR's FINISH, ee_hw.h)
    default: break;
    }
}

void Gs::image_data(const uint8_t* p, uint32_t n) {
    static const bool verify = std::getenv("RAC3_TEX_VERIFY") != nullptr;
    if (!verify) {
        if (!image_data_fast(p, n)) image_data_pixels(p, n);
        return;
    }
    // testing (RAC3_TEX_VERIFY): the fast path's memory, log and transfer state compared with the pixel by pixel path's
    const std::vector<uint8_t> mem0 = vram_;
    const std::vector<WrRange> log0 = wr_log_;
    const uint64_t seq0 = wr_seq_, floor0 = wr_floor_, gen0 = gen_;
    const bool open0 = wr_open_, xfer0 = xfer_;
    const uint32_t xx0 = xx_, xy0 = xy_;
    const TexStats st0 = tex_stats_;
    if (!image_data_fast(p, n)) {
        image_data_pixels(p, n);
        return;
    }
    const std::vector<uint8_t> mem1 = vram_;
    const std::vector<WrRange> log1 = wr_log_;
    const uint64_t seq1 = wr_seq_, floor1 = wr_floor_, gen1 = gen_;
    const bool open1 = wr_open_, xfer1 = xfer_;
    const uint32_t xx1 = xx_, xy1 = xy_;
    vram_ = mem0, wr_log_ = log0, wr_seq_ = seq0, wr_floor_ = floor0, gen_ = gen0, wr_open_ = open0, xfer_ = xfer0, xx_ = xx0, xy_ = xy0;
    tex_stats_ = st0;
    image_data_pixels(p, n);
    bool same_log = log1.size() == wr_log_.size();
    for (size_t i = 0; same_log && i < log1.size(); ++i)
        same_log = log1[i].seq == wr_log_[i].seq && log1[i].lo == wr_log_[i].lo && log1[i].hi == wr_log_[i].hi;
    static uint64_t s_checked = 0, s_bad = 0;
    ++s_checked;
    if (mem1 != vram_ || !same_log || seq1 != wr_seq_ || floor1 != wr_floor_ || gen1 != gen_ || open1 != wr_open_ || xfer1 != xfer_ || xx1 != xx_ || xy1 != xy_)
        std::fprintf(stderr, "[gs verify] upload %llu differs (psm %02x, %llu so far)\n", static_cast<unsigned long long>(s_checked), bits(regs_[0x50], 56, 6), static_cast<unsigned long long>(++s_bad));
    if (s_checked % 5000 == 0) std::fprintf(stderr, "[gs verify] %llu uploads checked, %llu differ\n", static_cast<unsigned long long>(s_checked), static_cast<unsigned long long>(s_bad));
}

namespace {
// (M37) RAC3_PERF_UPLOAD_SKIP: 1 (default) an IMAGE transfer's piece that ran before with the same registers, position and bytes, the
// memory it wrote not changed since, skipped (the memory holds its bytes: it would change nothing); 0 every piece written (as before);
// 2 (testing) every piece written, the skipped ones checked to change nothing ([gs upskip] at the first that did, and every 20000)
int upload_skip_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_UPLOAD_SKIP");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
}  // namespace

// orig: (none)
// (host, M37) the bytes of the memory an upload's rows y0 .. y1 of its area (all its columns) may write: the GS pages they touch, as
// [a0, a1); false where the area or the pages wrap (x or y past 2047, the memory's end)
static bool upload_bytes(uint32_t dbp, uint32_t dbw, uint32_t dpsm, uint32_t sx, uint32_t sy, uint32_t w, uint32_t y0, uint32_t y1, uint32_t& a0, uint32_t& a1) {
    const bool four = dpsm == T4, eight = dpsm == T8;
    const uint32_t pw = four || eight ? 128 : 64, ph = four ? 128 : dpsm == CT32 ? 32 : 64;
    const uint32_t ppr = four || eight ? std::max(1u, dbw / 2) : std::max(1u, dbw);
    if (y1 < y0 || sx + w > 2048 || sy + y1 >= 2048) return false;
    const uint32_t g0 = sx / pw + (sy + y0) / ph * ppr, g1 = (sx + w - 1) / pw + (sy + y1) / ph * ppr;
    const uint64_t b0 = static_cast<uint64_t>(dbp) * 256 + static_cast<uint64_t>(g0) * 8192, b1 = static_cast<uint64_t>(dbp) * 256 + (static_cast<uint64_t>(g1) + 1) * 8192;
    if (b1 > VRAM) return false;
    a0 = static_cast<uint32_t>(b0);
    a1 = static_cast<uint32_t>(b1);
    return true;
}

// orig: (none)
// (host, M37) the piece `k` ran before, its bytes `p` the same, and nothing changed the pages it wrote since: the memory holds them
bool Gs::upload_skipped(const uint8_t* p, uint32_t n, const UpKey& k) {
    const auto it = up_runs_.find(k);
    if (it == up_runs_.end()) return false;
    const UpRun& r = it->second;
    for (uint32_t g = r.pg_lo; g <= r.pg_hi; ++g)
        if (page_chg_[g] > r.chg) return false;
    return std::memcmp(r.src.get(), p, n) == 0;
}

// orig: (none)
// (host) image_data for the common formats (CT32, CT16 / CT16S, T8, T4) outside a substitute's walk: write_pixel's result for
// each pixel, the addresses from the page tables and the change noted once (the bytes that changed, [lo, hi), merge into the
// transfer's open entry as write_pixel's notes of them one by one would). False: another format, image_data_pixels' work.
bool Gs::image_data_fast(const uint8_t* p, uint32_t n) {
    if (!xfer_) return true;
    const uint64_t bb = regs_[0x50], pos = regs_[0x51], rg = regs_[0x52];
    const uint32_t dbp = bits(bb, 32, 14), dbw = bits(bb, 48, 6), dpsm = bits(bb, 56, 6);
    const uint32_t sx = bits(pos, 32, 11), sy = bits(pos, 48, 11);
    const uint32_t w = bits(rg, 0, 12), h = bits(rg, 32, 12);
    if (w == 0 || h == 0) return true;
    if (vundo_on_ || !(dpsm == CT32 || dpsm == CT16 || dpsm == CT16S || dpsm == T8 || dpsm == T4)) return false;
    // (M37) the piece as it ran last: skipped when the memory holds its bytes already
    const int skip = upload_skip_mode();
    const UpKey key{bb, pos, rg, xx_, xy_, n};
    bool hit = false;
    if (skip != 0 && n != 0) {
        hit = upload_skipped(p, n, key);
        if (hit && skip == 1) {
            const UpRun& r = up_runs_.find(key)->second;
            xx_ = r.xx;
            xy_ = r.xy;
            tex_stats_.upload_px += r.npx;
            tex_stats_.upload_skip += r.npx;
            if (xy_ >= h) xfer_ = false;
            return true;
        }
    }
    const uint32_t xx0 = xx_, xy0 = xy_;
    uint32_t lo = 0xffffffffu, hi = 0;
    uint64_t& npx = tex_stats_.upload_px;
    const uint64_t npx0 = npx;
    uint64_t nchg = 0;
    const int t8 = dpsm == T8 ? upload_t8_mode() : 0;
    if (t8 == 2) {  // (check mode: the pixel by pixel loop from the same memory first, kept, the memory put back)
        static CheckTally tally("gs uploadt8");
        uint32_t a0 = 0, a1 = VRAM;  // (the bytes the piece may write: those kept and compared)
        const uint64_t last = static_cast<uint64_t>(xx_) + n - 1;
        if (!upload_bytes(dbp, dbw, dpsm, sx, sy, w, xy_, static_cast<uint32_t>(std::min<uint64_t>(h - 1, xy_ + last / w)), a0, a1)) a0 = 0, a1 = VRAM;
        const std::vector<uint8_t> mem0(vram_.begin() + a0, vram_.begin() + a1);
        uint32_t lo1 = 0xffffffffu, hi1 = 0, xx1 = xx_, xy1 = xy_;
        uint64_t npx1 = 0, nchg1 = 0;
        upload_rows<T8>(vram_.data(), dbp, dbw, sx, sy, w, h, p, n, xx1, xy1, lo1, hi1, npx1, nchg1, false);
        const std::vector<uint8_t> mem1(vram_.begin() + a0, vram_.begin() + a1);
        std::copy(mem0.begin(), mem0.end(), vram_.begin() + a0);
        upload_rows<T8>(vram_.data(), dbp, dbw, sx, sy, w, h, p, n, xx_, xy_, lo, hi, npx, nchg, true);
        ++tally.checks;
        const bool out = (hi1 > lo1 && (lo1 < a0 || hi1 > a1)) || (hi > lo && (lo < a0 || hi > a1));  // (a write outside the bytes kept)
        if ((out || !std::equal(mem1.begin(), mem1.end(), vram_.begin() + a0) || lo1 != lo || hi1 != hi || xx1 != xx_ || xy1 != xy_ || npx1 != npx - npx0 || nchg1 != nchg) && tally.bad++ == 0)
            std::fprintf(stderr, "[gs uploadt8] a T8 piece differs from the pixel by pixel loop (%u bytes)\n", n);
    } else {
        switch (dpsm) {
        case CT32: upload_rows<CT32>(vram_.data(), dbp, dbw, sx, sy, w, h, p, n / 4, xx_, xy_, lo, hi, npx, nchg); break;
        case CT16: upload_rows<CT16>(vram_.data(), dbp, dbw, sx, sy, w, h, p, n / 2, xx_, xy_, lo, hi, npx, nchg); break;
        case CT16S: upload_rows<CT16S>(vram_.data(), dbp, dbw, sx, sy, w, h, p, n / 2, xx_, xy_, lo, hi, npx, nchg); break;
        case T8: upload_rows<T8>(vram_.data(), dbp, dbw, sx, sy, w, h, p, n, xx_, xy_, lo, hi, npx, nchg, t8 == 1); break;
        default: upload_rows<T4>(vram_.data(), dbp, dbw, sx, sy, w, h, p, n * 2, xx_, xy_, lo, hi, npx, nchg); break;
        }
    }
    tex_stats_.upload_chg += nchg;
    if (hi > lo) note_change(lo, hi - lo);
    if (hit) {  // (check mode: a piece the skip would have taken changed nothing and ended where it ended before)
        static CheckTally tally("gs upskip");
        const UpRun& r = up_runs_.find(key)->second;
        ++tally.checks;
        if ((hi > lo || xx_ != r.xx || xy_ != r.xy || npx - npx0 != r.npx) && tally.bad++ == 0)
            std::fprintf(stderr, "[gs upskip] a skipped piece changed the memory (psm %02x, %u bytes)\n", dpsm, n);
        if (tally.checks % 20000 == 0) std::fprintf(stderr, "[gs upskip] %llu checks, %llu differ\n", static_cast<unsigned long long>(tally.checks), static_cast<unsigned long long>(tally.bad));
    }
    uint32_t a0 = 0, a1 = 0;
    if (skip != 0 && n != 0 && (xy_ > xy0 || xx_ > xx0) && upload_bytes(dbp, dbw, dpsm, sx, sy, w, xy0, xx_ == 0 ? xy_ - 1 : xy_, a0, a1)) {
        UpRun& r = up_runs_[key];  // (the piece kept: the GS pages it may have written, as 8 KB pages of the memory)
        if (!r.src) {
            r.src.reset(new uint8_t[n]);
            up_bytes_ += n;
        }
        std::memcpy(r.src.get(), p, n);
        r.chg = chg_;
        r.pg_lo = a0 >> 13;
        r.pg_hi = (a1 - 1) >> 13;
        r.xx = xx_;
        r.xy = xy_;
        r.npx = npx - npx0;
        if (up_bytes_ > (64u << 20)) {  // (the pieces kept forgotten, from time to time)
            up_runs_.clear();
            up_bytes_ = 0;
        }
    }
    if (xy_ >= h) xfer_ = false;
    return true;
}

void Gs::image_data_pixels(const uint8_t* p, uint32_t n) {
    if (!xfer_) return;
    const uint64_t bb = regs_[0x50], pos = regs_[0x51], rg = regs_[0x52];
    const uint32_t dbp = bits(bb, 32, 14), dbw = bits(bb, 48, 6), dpsm = bits(bb, 56, 6);
    const uint32_t sx = bits(pos, 32, 11), sy = bits(pos, 48, 11);
    const uint32_t w = bits(rg, 0, 12), h = bits(rg, 32, 12);
    if (w == 0 || h == 0) return;
    auto put = [&](uint32_t v) {
        if (xy_ >= h) return;
        ++tex_stats_.upload_px;
        write_pixel(dpsm, dbp, dbw, (sx + xx_) % 2048, (sy + xy_) % 2048, v);
        if (++xx_ == w) { xx_ = 0; ++xy_; }
    };
    if (dpsm == CT32) { for (uint32_t i = 0; i + 4 <= n; i += 4) put(r32(p + i)); }
    else if (dpsm == CT16 || dpsm == CT16S) { for (uint32_t i = 0; i + 2 <= n; i += 2) put(p[i] | (p[i + 1] << 8)); }
    else if (dpsm == T8 || dpsm == T8H) { for (uint32_t i = 0; i < n; ++i) put(p[i]); }
    else if (dpsm == T4 || dpsm == T4HL || dpsm == T4HH) { for (uint32_t i = 0; i < n; ++i) { put(p[i] & 0xf); put(p[i] >> 4); } }
    else if (dpsm == CT24) {
        append_bytes(xpend_, p, p + n);
        size_t i = 0;
        for (; i + 3 <= xpend_.size(); i += 3) put(xpend_[i] | (xpend_[i + 1] << 8) | (xpend_[i + 2] << 16));
        xpend_.erase(xpend_.begin(), xpend_.begin() + static_cast<long>(i));
    }
    if (xy_ >= h) xfer_ = false;
}

void Gs::packed(const uint8_t* q, uint32_t d) {
    const uint32_t w0 = r32(q), w1 = r32(q + 4), w2 = r32(q + 8), w3 = r32(q + 12);
    switch (d) {
    case 0x0: write_reg(0x00, w0 & 0x7ff); break;
    case 0x1:
        cur_.r = w0 & 0xff; cur_.g = w1 & 0xff; cur_.b = w2 & 0xff; cur_.a = w3 & 0xff;
        regs_[0x01] = (w0 & 0xff) | ((w1 & 0xff) << 8) | ((w2 & 0xff) << 16) | (static_cast<uint64_t>(w3 & 0xff) << 24);
        break;
    case 0x2: cur_.s = f32(w0); cur_.t = f32(w1); cur_.q = f32(w2); break;
    case 0x3: cur_.u = (w0 & 0x3fff) / 16.0f; cur_.v = (w1 & 0x3fff) / 16.0f; break;
    case 0x4: case 0xc: {
        Vertex k = cur_;
        k.x = static_cast<float>(w0 & 0xffff); k.y = static_cast<float>(w1 & 0xffff); k.z = (w2 >> 4) & 0xffffff; k.fog = (w3 >> 4) & 0xff;
        vertex_kick(k, d == 0x4 && !((w3 >> 15) & 1));
        break;
    }
    case 0x5: case 0xd: {
        Vertex k = cur_;
        k.x = static_cast<float>(w0 & 0xffff); k.y = static_cast<float>(w1 & 0xffff); k.z = w2;
        vertex_kick(k, d == 0x5 && !((w3 >> 15) & 1));
        break;
    }
    case 0xa: cur_.fog = (w3 >> 4) & 0xff; break;
    case 0xe: write_reg(q[8], r64(q)); break;
    case 0xf: break;
    default: write_reg(d, r64(q)); break;  // TEX0 / CLAMP: the register's own layout
    }
}

// GIF data, a quadword at a time: a tag and its data may arrive in separate transfers (an
// IMAGE tag in a CNT, its pixels in the next REF), so the tag in progress is kept.
void Gs::gif(const uint8_t* p, uint32_t qwc) {
    for (uint32_t i = 0; i < qwc; ++i) {
        const uint8_t* q = p + i * 16;
        if (tag_left_ == 0) {
            const uint64_t lo = r64(q), hi = r64(q + 8);
            const uint32_t nloop = bits(lo, 0, 15);
            tag_flg_ = bits(lo, 58, 2);
            tag_nreg_ = bits(lo, 60, 4);
            if (tag_nreg_ == 0) tag_nreg_ = 16;
            tag_regs_ = hi;
            tag_reg_ = 0;
            if (tag_flg_ == 0 && bits(lo, 46, 1)) write_reg(0x00, bits(lo, 47, 11));
            // the data's size: PACKED nloop x nreg quadwords, REGLIST nloop x nreg double words, IMAGE nloop quadwords
            tag_left_ = tag_flg_ == 0 ? nloop * tag_nreg_ : tag_flg_ == 1 ? nloop * tag_nreg_ : nloop;
            continue;
        }
        if (tag_flg_ == 0) {
            packed(q, bits(tag_regs_, static_cast<int>(4 * tag_reg_), 4));
            tag_reg_ = (tag_reg_ + 1) % tag_nreg_;
            --tag_left_;
        } else if (tag_flg_ == 1) {
            for (int h = 0; h < 2 && tag_left_ != 0; ++h) {
                const uint32_t d = bits(tag_regs_, static_cast<int>(4 * tag_reg_), 4);
                if (d != 0xe && d != 0xf) write_reg(d, r64(q + 8 * h));
                tag_reg_ = (tag_reg_ + 1) % tag_nreg_;
                --tag_left_;
            }
        } else {
            const uint32_t take = std::min(tag_left_, qwc - i);
            image_data(q, take * 16);
            tag_left_ -= take;
            i += take - 1;
        }
    }
}

// orig: (none) (host) the VIF code being taken is in a `gif` dry span (set_stream_dry)
bool Gs::in_gif_span() const {
    return !dry_spans_.empty() && vif1_at_ >= 0 && dry_at_ < dry_spans_.size() && dry_spans_[dry_at_].gif &&
           dry_spans_[dry_at_].first <= static_cast<uint32_t>(vif1_at_) && static_cast<uint32_t>(vif1_at_) < dry_spans_[dry_at_].end;
}

// orig: (none) (host) a `gif` dry span's texture: its picture now, recorded in its mark unless it is the last recorded for that TEX0
void Gs::dry_picture(WorldMark& m, uint64_t tex0) {
    std::shared_ptr<const TexImage> img = texture_at_kick(tex0, regs_[0x3b]);
    for (size_t i = m.textures.size(); i-- > 0;)
        if (m.textures[i].first == tex0) {
            if (m.textures[i].second == img || (m.textures[i].second && img && m.textures[i].second->id == img->id)) return;
            ++dry_tex_changed_;
            break;
        }
    m.textures.emplace_back(tex0, std::move(img));
}

void Gs::vif1_stream(const uint8_t* p, uint32_t bytes) {
    struct ClearDry {  // (the dry spans last for one call; the HUD's spans too)
        Gs& g;
        ~ClearDry() {
            g.dry_spans_.clear();
            g.dry_at_ = 0;
            g.hud_spans_.clear();
            g.hud_at_ = 0;
        }
    } clear_dry{*this};
    if (vif1_pending_.empty()) {  // (the usual case: a whole transfer, nothing pending)
        vif1_base_ = 0;
        const uint32_t stop = vif_stream(p, bytes, false, 0);
        if (stop < bytes) {
            vif1_pending_.assign(p + (stop & ~15u), p + bytes);
            vif1_from_ = stop & 15u;
        }
        return;
    }
    vif1_base_ = static_cast<int64_t>(vif1_pending_.size());
    append_bytes(vif1_pending_, p, p + bytes);
    const uint32_t n = static_cast<uint32_t>(vif1_pending_.size());
    const uint32_t stop = vif_stream(vif1_pending_.data(), n, false, vif1_from_);
    if (stop >= n) {
        vif1_pending_.clear();
        vif1_from_ = 0;
    } else {
        vif1_pending_.erase(vif1_pending_.begin(), vif1_pending_.begin() + (stop & ~15u));
        vif1_from_ = stop & 15u;
    }
}

uint32_t Gs::vif_stream(const uint8_t* p, uint32_t n, bool, uint32_t from) {
    uint32_t i = from;
    while (i + 4 <= n) {
        const uint32_t at = i;
        vif1_at_ = static_cast<int64_t>(at) >= vif1_base_ ? static_cast<int64_t>(at) - vif1_base_ : -1;
        const uint32_t code = r32(p + i);
        i += 4;
        const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
        static const bool vif_trace = std::getenv("RAC3_VIF_TRACE") != nullptr;  // testing: the VIF1 codes
        if (vif_trace) std::fprintf(stderr, "[VIF1] %08x\n", code);
        static const bool mark_trace = std::getenv("RAC3_VU1_TRACE") != nullptr;  // testing: the passes' MARKs in the VU1 trace
        if (mark_trace && cmd == 0x07) std::fprintf(stderr, "[VU1] MARK %04x\n", imm);
        if (dry_) return n;  // (host, a skipped tag: its VIF codes and data are not processed)
        // (host, set_stream_dry: a world pass's piece of the stream: its VU1 side not run, the world renderer's place marked)
        if (!dry_spans_.empty() && vif1_at_ >= 0) {
            const uint32_t o = static_cast<uint32_t>(vif1_at_);
            while (dry_at_ < dry_spans_.size() && dry_spans_[dry_at_].end <= o) ++dry_at_;
            if (dry_at_ < dry_spans_.size() && dry_spans_[dry_at_].first <= o) {
                DrySpan& ds = dry_spans_[dry_at_];
                if (ds.mark != 0) {
                    if (scr_prim_ >= 0) screen_picture();
                    auto wm = std::make_shared<WorldMark>();
                    std::copy(regs_, regs_ + 0x80, wm->regs);
                    wm->pass = ds.mark;
                    dry_mark_ = ds.dbuf || ds.gif ? wm : nullptr;
                    Primitive pm;
                    pm.type = 10;
                    pm.fx_id = ds.mark;
                    pm.batch = std::move(wm);
                    prims_.push_back(std::move(pm));
                    ds.mark = 0;
                }
                if (cmd != 0x50 && cmd != 0x51 && !ds.gif) {
                    vu1::Vu1& vu = vu1::vu1_global();
                    const uint32_t nb = vu1::vif_data_bytes(vu, code);
                    if (nb != 0 && i + nb > n) return at;  // (its data not all here yet)
                    if (cmd == 0x14 || cmd == 0x15 || cmd == 0x17 || cmd == 0x4a || cmd >= 0x60) {
                        dry_bytes_ += 4 + nb;
                        if (ds.dbuf && dry_mark_ && (cmd & 0x6f) == 0x6c) {  // (V4-32: the texture prims' A+D among them; their TEX0s' pictures now)
                            for (uint32_t q = 0; q + 16 <= nb; q += 16) {
                                uint32_t w[4];
                                std::memcpy(w, p + i + q, 16);
                                if (w[3] != 0 || (w[2] != 0x06 && w[2] != 0x07)) continue;
                                const uint64_t t0 = static_cast<uint64_t>(w[0]) | static_cast<uint64_t>(w[1]) << 32;
                                bool have = false;
                                for (const auto& [x, img] : dry_mark_->textures) have = have || x == t0;
                                if (!have) dry_mark_->textures.emplace_back(t0, texture_at_kick(t0, regs_[0x3b]));
                            }
                        }
                        if (cmd == 0x14 || cmd == 0x15) vu.next_pc = imm;  // (MSCNT's place, as vif1_command keeps it)
                        if (ds.dbuf && (cmd == 0x14 || cmd == 0x15 || cmd == 0x17)) {  // (the double buffer turned, vu1.cpp start_program's)
                            vu.top = vu.tops;
                            vu.itop = vu.itops;
                            vu.dbf = !vu.dbf;
                            vu.tops = (vu.base + (vu.dbf ? vu.ofst : 0)) & 0x3ff;
                            vu.st.xtop = vu.top;
                        }
                    } else {
                        vu1::vif1_command(vu, code, p + i, nullptr);
                    }
                    i += nb;
                    continue;
                }
            }
        }
        if (cmd == 0x50 || cmd == 0x51) {  // DIRECT / DIRECTHL: GIF data (qwords)
            const uint32_t q = imm == 0 ? 65536 : imm;
            i = (i + 15) & ~15u;
            if (i + q * 16 > n) return at;  // (its data not all here yet)
            // (host, a `gif` dry span's: its primitives the host's, set_stream_dry)
            if (in_gif_span() && dry_mark_) gif_dry_ = dry_mark_.get();
            // (host, a HUD element's packet: its primitives marked with its side, set_stream_hud)
            if (!hud_spans_.empty() && vif1_at_ >= 0) {
                const uint32_t o = static_cast<uint32_t>(vif1_at_);
                while (hud_at_ < hud_spans_.size() && hud_spans_[hud_at_].end <= o) ++hud_at_;
                if (hud_at_ < hud_spans_.size() && hud_spans_[hud_at_].first <= o) {
                    hud_now_ = hud_spans_[hud_at_].side;
                    hud_id_ = hud_spans_[hud_at_].id;
                }
            }
            gif(p + i, q);
            gif_dry_ = nullptr;
            hud_now_ = 0;
            hud_id_ = 0;
            i += q * 16;
        } else {  // the VU1 side (cycle, masks, UNPACK, MPG, double buffer, program starts)
            vu1::Vu1& vu = vu1::vu1_global();
            const uint32_t nb = vu1::vif_data_bytes(vu, code);
            if (nb != 0 && i + nb > n) return at;  // (its data not all here yet)
            // (host, a `gif` dry span's program: run, its kicks' primitives the host's, their pictures recorded)
            WorldMark* const kick_dry = in_gif_span() ? dry_mark_.get() : nullptr;
            vu1::vif1_command(vu, code, p + i, [this, kick_dry](const uint8_t* d, uint32_t q) {
                vu_kick_ = true;
                gif_dry_ = kick_dry;
                gif(d, q);
                gif_dry_ = nullptr;
                vu_kick_ = false;
            });
            i += nb;
        }
        // NOP, MSKPATH3, MARK, FLUSH*: nothing to do
    }
    return n;
}

void Gs::add_chain_substitute(uint32_t first, uint32_t end, std::vector<uint8_t> chain) {
    Sub u;
    u.first = first & 0x01fffff0u;
    u.end = end & 0x01fffff0u;
    u.chain = std::move(chain);
    if (u.chain.empty() || u.first == 0 || static_cast<int>(subs_.size()) >= kMaxSubs) return;
    subs_.push_back(std::move(u));
}
uint32_t Gs::sub_size_of(int k) const {
    if (k < 0 || k >= static_cast<int>(subs_.size())) return 0;
    const Sub& u = subs_[static_cast<size_t>(k)];
    return u.replay_size != 0xffffffffu ? u.replay_size : static_cast<uint32_t>(u.chain.size());
}
// (host) EE memory, or substitute k's bytes for an address that carries kSubFlag (and k)
const uint8_t* Gs::sub_mem(uint32_t a) const {
    if ((a & kSubFlag) == 0) return static_cast<const uint8_t*>(ee_ram_ptr_read(a));
    const size_t k = (a >> kSubShift) & 7u;
    if (k >= subs_.size()) return nullptr;
    const Sub& u = subs_[k];
    const uint32_t o = (a & 0x01ffffffu) - u.first;
    return o < u.chain.size() ? u.chain.data() + o : nullptr;
}

// (host) see gs_emu.h
void Gs::set_chain_fx(std::vector<FxRange> ranges, bool external) {
    std::sort(ranges.begin(), ranges.end(), [](const FxRange& a, const FxRange& b) { return a.sub != b.sub ? a.sub < b.sub : a.first < b.first; });
    fx_ranges_ = std::move(ranges);
    fx_external_ = external && !fx_ranges_.empty();
}
// (the range holding the tag at `addr`, by a binary search: a frame has hundreds of them, one per effect quad)
const Gs::FxRange* Gs::fx_tag(uint32_t addr, uint8_t sub) const {
    auto it = std::upper_bound(fx_ranges_.begin(), fx_ranges_.end(), std::make_pair(sub, addr), [](const std::pair<uint8_t, uint32_t>& k, const FxRange& r) {
        return k.first != r.sub ? k.first < r.sub : k.second < r.first;
    });
    if (it == fx_ranges_.begin()) return nullptr;
    --it;
    return it->sub == sub && addr >= it->first && addr <= it->last ? &*it : nullptr;
}

void Gs::set_chain_skips(std::vector<SkipRange> ranges) {
    std::sort(ranges.begin(), ranges.end(), [](const SkipRange& a, const SkipRange& b) { return a.first < b.first; });
    skip_ranges_ = std::move(ranges);
    skip_started_.assign(skip_ranges_.size(), false);
}

// (host) whether the tag at `addr` is in a skip range (the last range starting at or before it)
bool Gs::tag_skipped(uint32_t addr, size_t* range) const {
    if (skip_ranges_.empty()) return false;
    auto it = std::upper_bound(skip_ranges_.begin(), skip_ranges_.end(), addr, [](uint32_t a, const SkipRange& r) { return a < r.first; });
    while (it != skip_ranges_.begin()) {
        --it;
        if (addr <= it->last) {
            if (range != nullptr) *range = static_cast<size_t>(it - skip_ranges_.begin());
            return true;
        }
        if (addr - it->first > 0x100000u) break;  // (ranges are short: no need to look further back)
    }
    return false;
}

// The chain walked (its DMA tags followed) by `mem` (the tag's or the data's EE address and length -> the bytes, nullptr: none).
template <class Mem>
void Gs::chain_walk(uint32_t tag, uint32_t end, Mem&& mem) {
    struct ClearSkips {  // (host) the skip ranges last for one chain
        Gs& g;
        ~ClearSkips() {
            g.skip_ranges_.clear();
            g.fx_ranges_.clear();
            g.fx_now_ = 0;
        }
    } clear_skips{*this};
    struct ClearSub {  // (host) the substitutes last for one chain
        Gs& g;
        ~ClearSub() {
            g.subs_.clear();
            g.sub_wide_ = g.sub_drop_ = g.vundo_on_ = false;
        }
    } clear_sub{*this};
    std::vector<uint32_t> stack;
    std::vector<uint8_t> buf;
    uint32_t addr = tag & 0x01fffff0u;
    // inside substitute `cur`: an address in [first, first + size) is the substitute's (kSubFlag)
    bool in_sub = false;
    int cur = -1;
    uint32_t sub_lo = 0, sub_hi = 0;
    uint32_t done = 0;  // (the substitutes walked)
    auto sub_addr = [&](uint32_t a) { return in_sub && a >= sub_lo && a < sub_hi ? sub_flagged(a, cur) : a; };
    vu1::Vu1 vu_saved;
    struct GsSaved {  // the GS / VIF / GIF state the substitute's walk changes (its uploads into the local memory: vundo_)
        uint64_t regs[0x80];
        Vertex cur;
        std::vector<Vertex> queue;
        bool xfer;
        uint32_t xx, xy;
        std::vector<uint8_t> xpend;
        uint32_t tag_left, tag_flg, tag_nreg, tag_reg;
        uint64_t tag_regs;
        uint32_t cl, wl;
    };
    std::unique_ptr<GsSaved> gs_saved;
    for (int guard = 0; guard < 200000; ++guard) {
        if (!in_sub && !sub_drop_)  // a substitute first, from the real range's first tag
            for (int k = 0; k < static_cast<int>(subs_.size()); ++k)
                if ((done >> k & 1u) == 0 && addr == subs_[static_cast<size_t>(k)].first) {
                    cur = k;
                    sub_lo = subs_[static_cast<size_t>(k)].first;
                    sub_hi = sub_lo + sub_size_of(k);
                    break;
                }
        if (cur >= 0 && !in_sub && !sub_drop_ && (done >> cur & 1u) == 0 && addr == sub_lo) {
            vu_saved = vu1::vu1_global();
            vundo_.clear();
            vundo_on_ = true;
            gs_saved.reset(new GsSaved{{}, cur_, queue_, xfer_, xx_, xy_, xpend_, tag_left_, tag_flg_, tag_nreg_, tag_reg_, tag_regs_, vif_cl_, vif_wl_});
            std::memcpy(gs_saved->regs, regs_, sizeof regs_);
            in_sub = sub_wide_ = true;
            sub_prims0_ = prims_.size();
            sub_dropped_ = 0;
            stack.clear();
        }
        if (in_sub && addr == sub_hi) {  // its end: the state put back, the real range walked (its primitives marked sub 2)
            vu1::vu1_global() = vu_saved;
            vundo_on_ = false;  // (the local memory as before the substitute: the real range's textures are its own)
            for (auto it = vundo_.rbegin(); it != vundo_.rend(); ++it) {
                std::memcpy(&vram_[it->a], &it->before, it->n);
                note_change(it->a, it->n);
            }
            vundo_.clear();
            const GsSaved& g = *gs_saved;
            std::memcpy(regs_, g.regs, sizeof regs_);
            cur_ = g.cur;
            queue_ = g.queue;
            xfer_ = g.xfer;
            xx_ = g.xx;
            xy_ = g.xy;
            xpend_ = g.xpend;
            tag_left_ = g.tag_left;
            tag_flg_ = g.tag_flg;
            tag_nreg_ = g.tag_nreg;
            tag_reg_ = g.tag_reg;
            tag_regs_ = g.tag_regs;
            vif_cl_ = g.cl;
            vif_wl_ = g.wl;
            in_sub = sub_wide_ = false;
            sub_drop_ = true;
            addr = sub_lo;
            stack.clear();
        }
        if (sub_drop_ && addr == subs_[static_cast<size_t>(cur)].end) {
            sub_drop_ = false;
            done |= 1u << cur;
            static const bool trace = std::getenv("RAC3_SUB_TRACE") != nullptr;  // (testing)
            if (trace) std::fprintf(stderr, "[sub] %d %08x..%08x: substitute + real %zu prims, real %llu\n", cur, sub_lo, subs_[static_cast<size_t>(cur)].end, prims_.size() - sub_prims0_, static_cast<unsigned long long>(sub_dropped_));
            cur = -1;
        }
        if (end != 0 && !in_sub && addr == (end & 0x01fffff0u)) return;  // (the substitute may reach past the real chain's end)
        const uint8_t* t = mem(sub_addr(addr), 16u);
        if (t == nullptr) return;
        const uint64_t lo = r64(t);
        const uint32_t qwc = bits(lo, 0, 16), id = bits(lo, 28, 3);
        const uint32_t a = bits(lo, 32, 31) & 0x01fffff0u;
        uint32_t data = addr + 16, next = addr + 16 + qwc * 16;
        bool stop = false;
        switch (id) {
        case 0: data = a; stop = true; break;               // REFE
        case 1: break;                                      // CNT
        case 2: next = a; break;                            // NEXT
        case 3: case 4: data = a; next = addr + 16; break;  // REF / REFS
        case 5: stack.push_back(next); next = a; break;     // CALL
        case 6:                                             // RET
            if (stack.empty()) stop = true;
            else { next = stack.back(); stack.pop_back(); }
            break;
        case 7: stop = true; break;  // END
        }
        static const bool vif_trace = std::getenv("RAC3_VIF_TRACE") != nullptr;
        if (vif_trace) std::fprintf(stderr, "[DMA] tag @%08x id %u qwc %u data %08x\n", addr, id, qwc, data);
        static const bool vu1_trace = std::getenv("RAC3_VU1_TRACE") != nullptr;  // testing: where in the chain the VU1 events are
        if (vu1_trace) std::fprintf(stderr, "[VU1] tag @%08x data %08x qwc %u\n", addr, data, qwc);
        // the tag's VIF codes (its upper 64 bits, stream offsets 8 and 12; its lower half, not
        // sent to the VIF, as two NOPs) then its data from the next quadword, one stream
        size_t k = 0;
        dry_ = !in_sub && tag_skipped(addr, &k);  // (the skip ranges are the real chain's)
        {  // (the MRP's effects)
            const FxRange* fr = fx_ranges_.empty() ? nullptr : fx_tag(addr, in_sub ? static_cast<uint8_t>(cur + 1) : 0);
            fx_now_ = fr != nullptr ? fr->kind : 0;
            fx_id_ = fr != nullptr ? fr->id : 0;
        }
        if (fx_now_ != 0 && fx_mark_ == SIZE_MAX) fx_mark_ = prims_.size();
        if (dry_) {
            ++skipped_tags_;
            if (!skip_started_[k]) {  // the range's VU1 program starts, once
                skip_started_[k] = true;
                if (skip_ranges_[k].moby && moby_mark_ == SIZE_MAX) moby_mark_ = prims_.size();
                if (skip_ranges_[k].host_3d != 0) {  // the host's 3D in the primitives' order, with context 1's state now
                    if (scr_prim_ >= 0) screen_picture();
                    Primitive p;
                    p.type = 8;
                    DrawState& s = p.st;
                    s.prim = regs_[0x00];
                    s.alpha = regs_[0x42];
                    s.test = regs_[0x47];
                    s.scissor = regs_[0x40];
                    s.fba = regs_[0x4a];
                    s.frame = regs_[0x4c];
                    s.zbuf = regs_[0x4e];
                    s.xyoffset = regs_[0x18];
                    p.fx_id = skip_ranges_[k].host_3d;
                    prims_.push_back(std::move(p));
                }
                vu1::Vu1& vu = vu1::vu1_global();
                for (uint16_t m : skip_ranges_[k].mscals)
                    vu1::vif1_command(vu, 0x14000000u | m, nullptr, [this](const uint8_t* d, uint32_t q) {
                        vu_kick_ = true;
                        gif(d, q);
                        vu_kick_ = false;
                    });
            }
        }
        buf.assign(16, 0);
        std::memcpy(buf.data() + 8, t + 8, 8);
        if (qwc != 0 && !dry_) {  // (a skipped tag's data is not read: vif_stream stops at its first code)
            const uint8_t* d = mem(sub_addr(data), qwc * 16);
            if (d != nullptr) append_bytes(buf, d, d + qwc * 16);
        }
        vif1_base_ = INT64_MAX;  // (vif1_code_at: not a sink's stream)
        vif_stream(buf.data(), static_cast<uint32_t>(buf.size()), true);
        dry_ = false;
        if (stop) return;
        addr = next;
    }
}

void Gs::vif1_chain(uint32_t tag, uint32_t end) {
    chain_walk(tag, end, [this](uint32_t a, uint32_t) { return sub_mem(a); });
    if (scr_prim_ >= 0) screen_picture();
}

// an IMAGE transfer into the local memory at block `dbp` begins: into the frame (or the host's picture area, a render
// target's: set_picture_area), a type-7 primitive (one for transfers in a row)
void Gs::screen_transfer(uint32_t dbp) {
    auto in = [dbp](uint32_t bp, uint32_t bw, uint32_t h) { return bw != 0 && dbp >= bp && dbp < bp + bw * 64 * h * 4 / 256; };
    if (scr_prim_ >= 0) return;
    if (in(scr_bp_, scr_bw_, scr_h_)) area_bp_ = scr_bp_, area_bw_ = scr_bw_, area_h_ = scr_h_;
    else if (in(pic_bp_, pic_bw_, pic_h_)) area_bp_ = pic_bp_, area_bw_ = pic_bw_, area_h_ = pic_h_;
    else return;
    Primitive p;
    p.type = 7;
    p.v.resize(2);
    p.v[1].x = static_cast<float>(area_bw_ * 64);
    p.v[1].y = static_cast<float>(area_h_);
    p.st.frame = (area_bp_ / 32) | (static_cast<uint64_t>(area_bw_) << 16);
    scr_prim_ = static_cast<long>(prims_.size());
    prims_.push_back(std::move(p));
}

// the type-7 primitive's picture: the area's memory now
void Gs::screen_picture() {
    const uint32_t w = area_bw_ * 64, h = area_h_;
    const uint32_t lo = area_bp_ * 256, hi = lo + w * h * 4;
    if (scr_snap_ != nullptr && scr_snap_bp_ == area_bp_ && scr_snap_bw_ == area_bw_ && scr_snap_h_ == area_h_ && scr_seq_ >= wr_floor_) {
        bool stale = false;
        for (size_t i = wr_log_.size(); i-- > 0;) {
            const WrRange& r = wr_log_[i];
            if (r.seq <= scr_seq_) break;
            if (r.lo < hi && r.hi > lo) { stale = true; break; }
        }
        if (!stale) {
            prims_[static_cast<size_t>(scr_prim_)].tex = scr_snap_;
            scr_prim_ = -1;
            return;
        }
    }
    auto img = std::make_shared<TexImage>();
    img->id = ++tex_ids_;
    img->w = static_cast<int>(w);
    img->h = static_cast<int>(h);
    img->px.resize(static_cast<size_t>(w) * h);
    for (uint32_t y = 0; y < h; ++y) {
        uint32_t* row = img->px.data() + static_cast<size_t>(y) * w;
        for (uint32_t x = 0; x < w; ++x) row[x] = r32(&vram_[addr32(area_bp_, area_bw_, x, y)]);
    }
    wr_open_ = false;
    scr_seq_ = wr_seq_;
    scr_snap_bp_ = area_bp_;
    scr_snap_bw_ = area_bw_;
    scr_snap_h_ = area_h_;
    scr_snap_ = img;
    prims_[static_cast<size_t>(scr_prim_)].tex = std::move(img);
    scr_prim_ = -1;
}

// the tags and the data a vif1_chain(tag, end) would read, in its order (the skipped tags' data not)
void Gs::capture_chain(uint32_t tag, uint32_t end, ChainCapture& c) const {
    c.tag = tag;
    c.end = end;
    c.size = 0;
    c.spans.clear();
    c.subs.clear();
    for (int k = 0; k < static_cast<int>(subs_.size()); ++k) c.subs.push_back({subs_[static_cast<size_t>(k)].first, subs_[static_cast<size_t>(k)].end, sub_size_of(k)});
    auto take = [&c, this](uint32_t a, uint32_t len) -> const uint8_t* {
        const uint8_t* src = sub_mem(a);
        const size_t at = c.size;
        c.spans.push_back({a, static_cast<uint32_t>(at), src == nullptr ? 0xffffffffu : len});
        if (src == nullptr) return nullptr;
        if (at + len > c.cap) {
            const size_t ncap = std::max<size_t>(at + len, c.cap * 2 + 65536);
            std::unique_ptr<uint8_t[]> nb(new uint8_t[ncap]);
            if (at != 0) std::memcpy(nb.get(), c.bytes.get(), at);
            c.bytes = std::move(nb);
            c.cap = ncap;
        }
        std::memcpy(c.bytes.get() + at, src, len);
        c.size = at + len;
        return c.bytes.get() + at;
    };
    std::vector<uint32_t> stack;
    uint32_t addr = tag & 0x01fffff0u;
    // the substitute walked as chain_walk walks it (the same addresses asked for, in the same order)
    bool in_sub = false, drop = false;
    int cur = -1;
    uint32_t sub_lo = 0, sub_hi = 0, done = 0;
    auto sub_addr = [&](uint32_t a) { return in_sub && a >= sub_lo && a < sub_hi ? sub_flagged(a, cur) : a; };
    for (int guard = 0; guard < 200000; ++guard) {
        if (!in_sub && !drop)
            for (int k = 0; k < static_cast<int>(subs_.size()); ++k)
                if ((done >> k & 1u) == 0 && addr == subs_[static_cast<size_t>(k)].first) {
                    cur = k;
                    sub_lo = subs_[static_cast<size_t>(k)].first;
                    sub_hi = sub_lo + sub_size_of(k);
                    in_sub = true;
                    stack.clear();
                    break;
                }
        if (in_sub && addr == sub_hi) {
            in_sub = false;
            drop = true;
            addr = sub_lo;
            stack.clear();
        }
        if (drop && addr == subs_[static_cast<size_t>(cur)].end) {
            drop = false;
            done |= 1u << cur;
            cur = -1;
        }
        if (end != 0 && !in_sub && addr == (end & 0x01fffff0u)) return;  // (the substitute may reach past the real chain's end)
        const uint8_t* t = take(sub_addr(addr), 16u);
        if (t == nullptr) return;
        const uint64_t lo = r64(t);
        const uint32_t qwc = bits(lo, 0, 16), id = bits(lo, 28, 3);
        const uint32_t a = bits(lo, 32, 31) & 0x01fffff0u;
        uint32_t data = addr + 16, next = addr + 16 + qwc * 16;
        bool stop = false;
        switch (id) {
        case 0: data = a; stop = true; break;
        case 1: break;
        case 2: next = a; break;
        case 3: case 4: data = a; next = addr + 16; break;
        case 5: stack.push_back(next); next = a; break;
        case 6:
            if (stack.empty()) stop = true;
            else { next = stack.back(); stack.pop_back(); }
            break;
        case 7: stop = true; break;
        }
        if (qwc != 0 && (in_sub || !tag_skipped(addr, nullptr))) take(sub_addr(data), qwc * 16);
        if (stop) return;
        addr = next;
    }
}

// vif1_chain on a capture (any thread: no EE memory read)
void Gs::vif1_chain(const ChainCapture& c) {
    size_t at = 0;
    subs_.clear();  // (the substitutes' addresses as the capture saw them; their bytes are in the capture)
    for (const auto& u : c.subs) {
        Sub v;
        v.first = u[0];
        v.end = u[1];
        v.replay_size = u[2];
        subs_.push_back(std::move(v));
    }
    chain_walk(c.tag, c.end, [&c, &at](uint32_t a, uint32_t) -> const uint8_t* {
        if (at < c.spans.size() && c.spans[at][0] == a) {
            const auto& sp = c.spans[at++];
            return sp[2] == 0xffffffffu ? nullptr : c.bytes.get() + sp[1];
        }
        return static_cast<const uint8_t*>(ee_ram_ptr_read(a));  // (never: the capture follows the same tags)
    });
    if (scr_prim_ >= 0) screen_picture();
}

namespace {
StoreImageHook g_store_image_hook = nullptr;
}  // namespace

void set_store_image_hook(StoreImageHook hook) { g_store_image_hook = hook; }
StoreImageHook store_image_hook() { return g_store_image_hook; }

namespace {
// the chain's run on a worker thread
struct ChainWorker {
    std::mutex m;
    std::condition_variable cv;
    std::thread th;
    bool job = false, busy = false, quit = false;
    const Gs::ChainCapture* cap = nullptr;
    std::exception_ptr error;
    void loop() {
        std::unique_lock<std::mutex> lk(m);
        for (;;) {
            cv.wait(lk, [this] { return job || quit; });
            if (quit) return;
            job = false;
            lk.unlock();
            try {
                gs_global().vif1_chain(*cap);
            } catch (...) {
                error = std::current_exception();
            }
            lk.lock();
            busy = false;
            cv.notify_all();
        }
    }
    ~ChainWorker() {
        {
            std::lock_guard<std::mutex> lk(m);
            quit = true;
        }
        cv.notify_all();
        if (th.joinable()) th.join();
    }
} g_chain_worker;
}  // namespace

void chain_start_async(const Gs::ChainCapture& c) {
    ChainWorker& w = g_chain_worker;
    chain_join();
    std::lock_guard<std::mutex> lk(w.m);
    if (!w.th.joinable()) w.th = std::thread([&w] { w.loop(); });
    w.cap = &c;
    w.error = nullptr;
    w.busy = true;
    w.job = true;
    w.cv.notify_all();
}

namespace {
void (*g_join_hook)() = nullptr;
}  // namespace

// orig: (none)
void set_join_hook(void (*hook)()) { g_join_hook = hook; }

void chain_join() {
    if (g_join_hook != nullptr) g_join_hook();
    ChainWorker& w = g_chain_worker;
    std::unique_lock<std::mutex> lk(w.m);
    w.cv.wait(lk, [&w] { return !w.busy; });
    if (w.error) {
        std::exception_ptr e = w.error;
        w.error = nullptr;
        std::rethrow_exception(e);
    }
}

}  // namespace rac3::gs
