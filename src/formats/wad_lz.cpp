// The WAD LZ77 stream: see wad_lz.h.
#include "wad_lz.h"

#include <cstring>

namespace rac3::formats {

bool is_wad_lz(const std::uint8_t* b, std::size_t n) { return n >= 16 && std::memcmp(b, "WAD", 3) == 0; }

bool wad_lz_decompress(const std::uint8_t* b, std::size_t n, std::vector<std::uint8_t>& out) {
    if (!is_wad_lz(b, n)) return false;
    std::uint32_t total;
    std::memcpy(&total, b + 3, 4);
    if (total < 16 || total > n) return false;
    const std::uint8_t* s = b + 16;
    const std::size_t end = total - 16;
    std::size_t p = 0;
    out.clear();
    out.reserve(total * 2);
    auto lit = [&](std::size_t k) {
        if (end - p < k) return false;
        out.insert(out.end(), s + p, s + p + k);
        p += k;
        return true;
    };
    auto copy = [&](std::size_t disp, std::size_t len) {
        if (disp == 0 || disp > out.size()) return false;
        const std::size_t src = out.size() - disp;
        for (std::size_t i = 0; i < len; ++i) out.push_back(out[src + i]);  // (overlapping: a run)
        return true;
    };
    auto next = [&](std::uint8_t& v) {
        if (p >= end) return false;
        v = s[p++];
        return true;
    };
    while (p < end) {
        std::uint8_t flag = s[p++];
        if (flag < 0x10) {
            std::size_t k = flag + 3u;
            if (flag == 0) {
                std::uint8_t e;
                if (!next(e)) return false;
                k = e + 18u;
            }
            if (!lit(k)) return false;
            continue;
        }
        std::size_t len, disp;
        std::uint8_t little;
        if (flag < 0x20) {
            std::size_t ml = flag & 7u;
            std::uint8_t e, b0, b1;
            if (ml == 0) {
                if (!next(e)) return false;
                ml = e + 7u;
            }
            if (!next(b0) || !next(b1)) return false;
            const std::size_t a = (flag >> 3) & 1u;
            const std::size_t far = b1 * 0x40u + (b0 >> 2);
            if (a == 0 && far == 0) {
                if (ml != 1) {  // a pad packet: on to the next 0x1000 boundary
                    p = (p + 0xfff) & ~static_cast<std::size_t>(0xfff);
                    continue;
                }
                if (!lit(b0 & 3u)) return false;
                continue;
            }
            disp = 0x4000u * (a + 1) + far;
            len = ml + 2;
            little = b0;
        } else if (flag < 0x40) {
            std::size_t ml = flag & 0x1fu;
            std::uint8_t e, b1, b2;
            if (ml == 0) {
                if (!next(e)) return false;
                ml = e + 0x1fu;
            }
            if (!next(b1) || !next(b2)) return false;
            len = ml + 2;
            disp = b2 * 0x40u + (b1 >> 2) + 1;
            little = b1;
        } else {
            std::uint8_t b1;
            if (!next(b1)) return false;
            len = (flag >> 5) + 1u;
            disp = b1 * 8u + ((flag >> 2) & 7u) + 1;
            little = flag;
        }
        if (!copy(disp, len) || !lit(little & 3u)) return false;
    }
    return true;
}

}  // namespace rac3::formats
