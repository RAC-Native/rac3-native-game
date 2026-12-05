// The boot ELF's loader (docs/reversing/loader_stub.md). The decompressor is hand-scheduled assembly; its port keeps
// the original's registers as variable names, so that each step can be read against the listing.
#include <game/loader/loader.h>

#include <game/port_stubs.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_memory.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace rac3 {

namespace {

constexpr uint32_t D9_CHCR = 0x1000d400u;  // toSPR DMA (channel 9): +0x10 MADR, +0x20 QWC, +0x80 SADR

// (M52, RAC3_PERF_WAD_FAST) the decompressor's bytes through the memory's own pointers where its accessors would take them (level
// 23's mission at frame 8166 decompresses a 2.78 MB WAD inside one game frame: ~20 ms of a ~50, per byte a call of ee_is_valid_addr and
// ee_read / ee_write): the same bytes read and written in the same order. =0: every byte through the accessors as before
uint64_t g_wad_fast_n = 0, g_wad_slow_n = 0;  // (M52, testing: RAC3_WAD_LOG) bytes copied by the pointers / by the accessors
bool wad_fast() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_WAD_FAST");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
bool g_wf = false;  // (wad_fast(), taken at each decompression's start: the loops' test)
// a byte of EE memory as the EE's lbu reads it: RAM or the scratchpad (past the scratchpad's end, 0: the read of the
// trailing-literal step can reach 2 bytes past the second half)
uint8_t lbu_slow(uint32_t a) { return ee_is_valid_addr(a, 1) ? ee_read<uint8_t>(a) : 0; }
[[gnu::always_inline]] inline uint8_t lbu(uint32_t a) {
    // (M52: ee_read's own inline cases, where ee_is_valid_addr holds - the scratchpad (the input), RAM 1 .. g_read_last -; the rest as
    // before)
    if (g_wf) {
        if (a - SPR_BASE < static_cast<uint32_t>(SPR_SIZE) && ee_detail::g_spr != nullptr) return ee_detail::g_spr[a - SPR_BASE];
        if (a - 1u < ee_detail::g_read_last) return ee_detail::g_ram[a];
    }
    return lbu_slow(a);
}
void sb(uint32_t a, uint32_t v) { ee_write<uint8_t>(a, static_cast<uint8_t>(v)); }
uint32_t lw(uint32_t a) { return ee_read<uint32_t>(a); }
// (M52) `n` bytes at `a` writable as ee_write's inline case writes them (RAM 1 .. g_fast_last: no journal, no watch); readable as
// ee_read's (RAM 1 .. g_read_last)
[[gnu::always_inline]] inline bool ram_w(uint32_t a, uint32_t n) { return n != 0 && a - 1u < ee_detail::g_fast_last && a + n - 2u < ee_detail::g_fast_last && a + n - 1u > a - 1u; }
[[gnu::always_inline]] inline bool ram_r(uint32_t a, uint32_t n) { return n != 0 && a - 1u < ee_detail::g_read_last && a + n - 2u < ee_detail::g_read_last && a + n - 1u > a - 1u; }
void copy_bytes_slow(uint32_t dst, uint32_t src, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i) sb(dst + i, lbu(src + i));
    g_wad_slow_n += n;
}
// (M52) `n` bytes copied one at a time from `src` up to `dst` (the decompressor's loops: lbu then sb, an overlap seeing its own bytes)
[[gnu::always_inline]] inline void copy_bytes(uint32_t dst, uint32_t src, uint32_t n) {
    if (g_wf && ram_w(dst, n)) {
        uint8_t* d = ee_detail::g_ram + dst;
        if (src - SPR_BASE < static_cast<uint32_t>(SPR_SIZE) && src - SPR_BASE + n <= static_cast<uint32_t>(SPR_SIZE) && ee_detail::g_spr != nullptr) {
            std::memcpy(d, ee_detail::g_spr + (src - SPR_BASE), n);  // (the scratchpad's input into RAM: never the same bytes)
            g_wad_fast_n += n;
            return;
        }
        if (ram_r(src, n)) {
            const uint8_t* q = ee_detail::g_ram + src;
            if (src < dst && dst - src >= n) std::memcpy(d, q, n);  // (the source ends before the destination begins: no byte read is one written here)
            else
                for (uint32_t i = 0; i < n; ++i) d[i] = q[i];
            g_wad_fast_n += n;
            return;
        }
    }
    copy_bytes_slow(dst, src, n);
}

// orig: 0x00800430 — starts one 8 KB toSPR transfer from t3 into the scratchpad half t6, and flips t6 to the other half
void stub_spr_dma_kick(uint32_t& t6, uint32_t t3) {
    hw_write32(D9_CHCR + 0x80, t6);
    hw_write32(D9_CHCR + 0x20, 0x200);
    t6 ^= 0x2000;
    hw_write32(D9_CHCR + 0x10, t3);
    hw_write32(D9_CHCR, 0x100);
}

// orig: 0x00800450 — waits while the toSPR transfer runs (CHCR.STR)
void stub_spr_dma_wait() {
    while ((hw_read32(D9_CHCR) & 0x100u) != 0) {
    }
}

}  // namespace

// orig: 0x00800160
uint32_t stub_wad_decompress(uint32_t a0, uint32_t a1) {
    g_wf = wad_fast();  // (M52)
    static const bool wad_log = std::getenv("RAC3_WAD_LOG") != nullptr;  // (M52, testing: each decompression's size and time, the bytes copied each way)
    const auto log_t0 = std::chrono::steady_clock::now();
    const uint64_t log_f0 = g_wad_fast_n, log_s0 = g_wad_slow_n;
    // (0x800160 keeps ra in the upper half of ra, and writes 0 to vf0, the VU0 register that always reads (0, 0, 0, 1):
    // nothing to port)
    uint32_t a3 = static_cast<uint32_t>(ee_read<uint16_t>(a0)) ^ 0x4157u;
    uint32_t t0 = static_cast<uint32_t>(lbu(a0 + 2)) ^ 0x44u;
    if (a3 != t0) {  // not "WAD": teq zero,zero (0x800478), the kernel's trap handler
        std::fprintf(stderr, "[loader] 0x%08x: not a WAD stream (trap at 0x800478)\n", a0);
        throw std::runtime_error("loader: trap at 0x800478");
    }
    uint32_t t1 = lw(a0 + 3);  // ldl / ldr a3,3(a0); sllv t1,a3,zero: the total size, unaligned
    uint32_t t3 = a0 + 0x10;
    uint32_t t5 = a1;
    uint32_t t6 = 0;
    uint32_t t7 = 0x70000000u;
    stub_spr_dma_kick(t6, t3);  // the first 8 KB into half 0
    t3 += 0x2000;
    stub_spr_dma_wait();
    uint32_t t2 = 0x80000000u;
    stub_spr_dma_kick(t6, t3);  // the next 8 KB into half 1
    t3 += 0x2000;
    t1 -= 0x10;
    if (!(0x1fffu < t1)) t2 = t7 + t1;  // the end of the input once it is in the current block
    int32_t v0;
    uint32_t t4;

    // the first byte (0x8001d8): above 0x11, a literal run of b - 0x11 bytes
    v0 = static_cast<int32_t>(lbu(t7)) - 0x11;
    if (v0 > 0) {
        t7 += 1;
        copy_bytes(t5, t7, static_cast<uint32_t>(v0));  // (M52: the loop's v0 bytes, one at a time; t7, t5 and v0 as it leaves them)
        t7 += static_cast<uint32_t>(v0);
        t5 += static_cast<uint32_t>(v0);
        v0 = 0;
        goto state_b;
    }

state_a:  // 0x800218: after a match without trailing literals, a block switch, or at the start
    {
        const bool more = t7 < t2;
        v0 = lbu(t7);
        t7 += 1;
        if (!more) goto done;
    }
    if (static_cast<uint32_t>(v0) >= 0x10) goto dispatch;
    a3 = lbu(t7);
    if (v0 == 0) {  // a long literal run: 3 + (n + 0xf) bytes
        t7 += 1;
        v0 = static_cast<int32_t>(a3) + 0xf;
    }
    {  // a literal run: 3 + v0 bytes (0x800248)
        const uint32_t a2 = lbu(t7), b1 = lbu(t7 + 1), b2 = lbu(t7 + 2);
        t7 += 3;
        sb(t5, a2);
        sb(t5 + 1, b1);
        sb(t5 + 2, b2);
        t5 += 3;
        {  // (M52: the loop's max(v0, 1) bytes, one at a time; t7, t5 and v0 as it leaves them)
            const uint32_t n = v0 > 0 ? static_cast<uint32_t>(v0) : 1u;
            copy_bytes(t5, t7, n);
            t7 += n;
            t5 += n;
            v0 = v0 > 0 ? 0 : v0 - 1;
        }
    }

state_b:  // 0x800288: after literals, only a match may follow
    {
        const bool more = t7 < t2;
        v0 = lbu(t7);
        t7 += 1;
        if (!more) goto done;
    }

dispatch:  // 0x800298
    if (v0 >= 0x40) goto short_match;
    if (v0 >= 0x20) goto match;
    if (v0 >= 0x10) goto far_match;
    // 0x00..0x0f after literals: teq zero,zero (0x8002b8), the kernel's trap handler. Not modelled: the code runs on
    // into the short match, as it does in the R5900 interpreter
    std::fprintf(stderr, "[loader] trap at 0x8002b8 (a literal run after literals)\n");

short_match:  // 0x8002c0: 0x40..0xff, length 3..8, distance 1..0x800
    t0 = (static_cast<uint32_t>(v0) >> 2) & 7;
    t4 = t5 - 1;
    {
        const uint32_t a2 = lbu(t7);
        t4 -= t0;
        t7 += 1;
        t4 -= a2 << 3;
    }
    v0 = static_cast<int32_t>(static_cast<uint32_t>(v0) >> 5) - 1;
    goto copy;

match:  // 0x8002f0: 0x20..0x3f, distance 1..0x4000
    v0 &= 0x1f;
    a3 = lbu(t7);
    if (v0 == 0) {
        t7 += 1;
        v0 = static_cast<int32_t>(a3) + 0x1f;
    }
    a3 = lbu(t7);
    t0 = lbu(t7 + 1);
    t7 += 2;
    t4 = t5 - 1;
    a3 = (a3 >> 2) + (t0 << 6);
    t4 -= a3;
    goto copy;

far_match:  // 0x800330: 0x10..0x1f, distance 0x4000..0xbfff, or the no-op / block switch tokens
    a3 = static_cast<uint32_t>(v0) & 8;
    t4 = t5;
    v0 &= 7;
    a3 <<= 11;
    t4 -= a3;
    if (v0 == 0) {
        v0 = static_cast<int32_t>(lbu(t7)) + 7;
        t7 += 1;
    }
    a3 = lbu(t7);
    t0 = lbu(t7 + 1);
    t7 += 2;
    a3 = (a3 >> 2) + (t0 << 6);
    t4 -= a3;
    {
        const bool distance_zero = t4 == t5;
        t4 -= 0x4000;
        if (!distance_zero) goto copy;
    }
    t4 = t5;
    if (v0 == 1) goto trailing;  // 11 00 00: no copy, only the trailing literals
    // the block switch (0x800388): the half just read refilled with the next 8 KB, the reader at the other half
    t7 = 0x70000000u;
    stub_spr_dma_wait();
    t1 -= 0x2000;
    stub_spr_dma_kick(t6, t3);
    t3 += 0x2000;
    t7 += t6;
    t2 = 0x80000000u;
    if (0x1fffu < t1) goto state_a;
    t2 = t7 + t1;
    goto state_a;

copy:  // 0x8003b8: 2 bytes, then max(v0, 1) more, from t4 (overlapping allowed)
    {  // (M52: the 2 + max(v0, 1) bytes one at a time, each read after the one before it written; t4, t5 and v0 as the loop leaves
       // them - a3 and t0, the bytes it read last, are written before they are read again on every path from here)
        const uint32_t n = 2u + (v0 > 0 ? static_cast<uint32_t>(v0) : 1u);
        copy_bytes(t5, t4, n);
        t4 += n;
        t5 += n;
        v0 = v0 > 0 ? 0 : v0 - 1;
    }

trailing:  // 0x8003f0: the low 2 bits of the byte two back: 0..3 literals after the match
    {
        const uint32_t n = lbu(t7 - 2) & 3u;
        const uint32_t a2 = lbu(t7), b1 = lbu(t7 + 1), b2 = lbu(t7 + 2);
        if (n == 0) goto state_a;
        sb(t5, a2);
        sb(t5 + 1, b1);
        sb(t5 + 2, b2);
        t5 += n;
        t7 += n;
        goto state_b;
    }

done:  // 0x800420
    if (wad_log)
        std::fprintf(stderr, "[wad] %08x -> %08x: %u bytes in %.3f ms (%llu copied through the memory's pointers, %llu through the accessors)\n", a0, a1, t5 - a1,
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - log_t0).count(), static_cast<unsigned long long>(g_wad_fast_n - log_f0),
                     static_cast<unsigned long long>(g_wad_slow_n - log_s0));
    return t5 - a1;
}

// orig: 0x00800488
uint32_t stub_unpack() {
    // the buffer: the end of the stub's .bss, as its own lui / addiu at 0x800498 build it (SCUS_973.53: 0x8bc700; the
    // multiplayer's I5BOOTN.ELF, the same stub: 0x8c5f00)
    const uint32_t lo = lw(0x0080049cu) & 0xffffu;
    uint32_t p = ((lw(0x00800498u) & 0xffffu) << 16) + lo - ((lo & 0x8000u) << 1);
    uint32_t entry = 0;
    stub_wad_decompress(0x00806080u, p);
    for (;;) {
        // a record: dest, size, the section's type (not read), entry; then size bytes
        const uint32_t hdr = p;
        p += 0x10;
        uint32_t src = p;
        uint32_t dest = lw(hdr);
        if (entry == 0) {
            entry = lw(hdr + 0xc);
        } else if (entry != lw(hdr + 0xc)) {
            break;  // (the first record whose entry differs: past the last one)
        }
        if ((lw(hdr + 4) & 7) == 0 && (src & 7) == 0 && (dest & 7) == 0) {
            const uint32_t end = dest + lw(hdr + 4);
            for (uint32_t s = src, d = dest; d != end; s += 8, d += 8) ee_write<uint64_t>(d, ee_read<uint64_t>(s));
        } else {
            // words from dest to dest + size inclusive (sltu v0,v1,v0 at 0x800600): one more than size
            const uint32_t end = dest + lw(hdr + 4);
            for (; !(end < dest); src += 4, dest += 4) ee_write<uint32_t>(dest, lw(src));
        }
        p += lw(hdr + 4);
    }
    return entry;
}

}  // namespace rac3
