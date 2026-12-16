// The EE's registers and instructions as the generated code runs them (tools/codegen/mips2cpp.py: a function of the
// game transliterated instruction by instruction, docs/architecture.md "The generated code"): the 128-bit GPRs, the
// loads and stores on EE memory (hardware registers through runtime/kernel/ee_hw.h), the MMI (parallel) operations,
// the FPU's PS2 rules, the R5900's division results, and the EE stack frames. Hand-written; the generators emit calls
// to these helpers only. Brought from rac1-native-game (src/game/ovl/ee_regs.h, ovl_common.h) without the VU0 macro
// mode and the COP2 transfers (nothing generated here uses them yet).
#ifndef RAC3_GAME_LIB_EE_REGS_H
#define RAC3_GAME_LIB_EE_REGS_H

#include <game/common.h>
#include <runtime/ee/ee_interpreter.h>
#include <runtime/ee/ps2_fpu.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu_cop2.h>
#include <runtime/vu/vu_interpreter.h>
#include <runtime/vu/vu_native_fast.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <emmintrin.h>

namespace rac3::eer {

// orig: (helper) a 128-bit GPR (lo: the 64 bits the ordinary instructions use; hi: the upper half the MMI ops and lq / sq
// reach)
struct Q128 {
    uint64_t lo = 0, hi = 0;
    uint32_t w() const { return static_cast<uint32_t>(lo); }
};
// orig: (helper) a 32-bit result as the register holds it (sign-extended to 64 bits, the upper half kept)
inline void set32(Q128& d, uint32_t v) { d.lo = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(v))); }
// orig: (helper) BLTZ / BGEZ: the register's sign (of its 64 bits)
inline bool neg(const Q128& r) { return static_cast<int64_t>(r.lo) < 0; }

// The result of a generated helper in the uniform ABI (tools/codegen/mkall.py): what its callers can read back.
// v0 whole (64 bits): a 32-bit result is kept sign-extended, as the caller's 64-bit compares (bltz, blez, slt) read it
struct TrRet {
    uint64_t v0;
    float f0;
};

inline float u2f(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
inline uint32_t f2u(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }

// orig: (helper) loads / stores on EE memory; a hardware register's address (the EE's 0x1000xxxx, the GS's privileged
// 0x1200xxxx, or their kseg1 0xb000xxxx / 0xb200xxxx) goes to runtime/kernel/ee_hw.h, as the interpreter's does
inline bool is_hw(uint32_t a) {
    const uint32_t p = (a & 0x1fffffffu) >> 16;
    return ((a >> 29) == 0 || (a >> 29) == 5) && (p == 0x1000u || p == 0x1200u);
}
// The RAM's inline path of runtime/kernel/ee_memory.h (ee_ram_ptr_read / ee_ram_ptr_write: 1 .. 64 MB - 1, the writes
// only while no journal is on) is taken first, inline: an address there is never a hardware register's, so the order of
// the tests changes nothing, and the common access skips is_hw. Every other address (the scratchpad, the hardware
// registers, the mirrors) goes to the access's out-of-line form, which tests them in ee_read / ee_write's order. (An
// aligned access of up to 16 bytes that starts in the RAM, or the scratchpad, ends there.)
#define EE_ACC_SLOW __attribute__((noinline))
// orig: (helper) a read of the RAM's inline path, false for any other address
template <class T>
inline bool ram_rd(uint32_t a, T& v) {
    if (a - 1u >= ee_detail::g_read_last) return false;
    std::memcpy(&v, ee_detail::g_ram + a, sizeof(T));
    return true;
}
// orig: (helper) a write of the RAM's inline path, false for any other address (or a journal on)
template <class T>
inline bool ram_wr(uint32_t a, const T& v) {
    if (a - 1u >= ee_detail::g_fast_last) return false;
    std::memcpy(ee_detail::g_ram + a, &v, sizeof(T));
    return true;
}
// orig: (helper) the accesses' forms for the other addresses: the scratchpad first (ee_ram_ptr_read / _write's next
// path; never a hardware register), then the hardware registers, then ee_read / ee_write
inline uint8_t* spr_at(uint32_t a) {
    return a - SPR_BASE < static_cast<uint32_t>(SPR_SIZE) && ee_detail::g_spr != nullptr ? ee_detail::g_spr + (a - SPR_BASE) : nullptr;
}
template <class T>
EE_ACC_SLOW inline T rd_slow(uint32_t a) {
    T v;
    if (const uint8_t* p = spr_at(a)) std::memcpy(&v, p, sizeof(T));
    else v = ee_read<T>(a);
    return v;
}
template <class T>
EE_ACC_SLOW inline void wr_slow(uint32_t a, T v) {
    if (uint8_t* p = spr_at(a)) std::memcpy(p, &v, sizeof(T));
    else ee_write<T>(a, v);
}
EE_ACC_SLOW inline uint32_t lw_slow(uint32_t a) {
    if (const uint8_t* p = spr_at(a)) {
        uint32_t v;
        std::memcpy(&v, p, 4);
        return v;
    }
    return is_hw(a) ? hw_read32(a) : ee_read<uint32_t>(a);
}
EE_ACC_SLOW inline uint64_t ld_slow(uint32_t a) {
    if (const uint8_t* p = spr_at(a)) {
        uint64_t v;
        std::memcpy(&v, p, 8);
        return v;
    }
    return is_hw(a) ? hw_read64(a) : ee_read<uint64_t>(a);
}
// orig: (none) a jump through a register, inside a ported function, to an address outside its table: said on stderr, the first 32
EE_ACC_SLOW inline void jump_outside(uint32_t pc, uint32_t target) {
    static int n = 0;
    if (n++ < 32) std::fprintf(stderr, "[ee] TODO_PORT: the jump at 0x%08x to 0x%08x is outside its table\n", pc, target);
}
EE_ACC_SLOW inline void sw_slow(uint32_t a, uint32_t v) {
    if (uint8_t* p = spr_at(a)) std::memcpy(p, &v, 4);
    else if (is_hw(a)) hw_write32(a, v);
    else ee_write<uint32_t>(a, v);
}
EE_ACC_SLOW inline void sd_slow(uint32_t a, uint64_t v) {
    if (uint8_t* p = spr_at(a)) std::memcpy(p, &v, 8);
    else if (is_hw(a)) hw_write64(a, v);
    else ee_write<uint64_t>(a, v);
}
EE_ACC_SLOW inline Q128 lq_slow(uint32_t a) {
    Q128 r;
    if (const uint8_t* p = spr_at(a & ~15u)) {
        std::memcpy(&r, p, 16);
        return r;
    }
    r.lo = ee_read<uint64_t>(a & ~15u);
    r.hi = ee_read<uint64_t>((a & ~15u) + 8);
    return r;
}
EE_ACC_SLOW inline void sq_slow(uint32_t a, const Q128& v) {
    if (uint8_t* p = spr_at(a & ~15u)) {
        std::memcpy(p, &v, 16);
        return;
    }
    if (is_hw(a) && hw_write128(a, v.lo, v.hi)) return;  // (a FIFO: VIF0 / VIF1 / GIF)
    ee_write<uint64_t>(a & ~15u, v.lo);
    ee_write<uint64_t>((a & ~15u) + 8, v.hi);
}
inline uint32_t lw_(uint32_t a) {
    uint32_t v;
    return ram_rd(a, v) ? v : lw_slow(a);
}
inline uint32_t lbu_(uint32_t a) {
    uint8_t v;
    return ram_rd(a, v) ? v : rd_slow<uint8_t>(a);
}
inline uint32_t lhu_(uint32_t a) {
    uint16_t v;
    return ram_rd(a, v) ? v : rd_slow<uint16_t>(a);
}
inline uint64_t ld_(uint32_t a) {
    uint64_t v;
    return ram_rd(a, v) ? v : ld_slow(a);
}
inline void sw_(uint32_t a, uint32_t v) {
    if (!ram_wr(a, v)) sw_slow(a, v);
}
inline void sh_(uint32_t a, uint32_t v) {
    const uint16_t h = static_cast<uint16_t>(v);
    if (!ram_wr(a, h)) wr_slow<uint16_t>(a, h);
}
inline void sb_(uint32_t a, uint32_t v) {
    const uint8_t b = static_cast<uint8_t>(v);
    if (!ram_wr(a, b)) wr_slow<uint8_t>(a, b);
}
inline void sd_(uint32_t a, uint64_t v) {
    if (!ram_wr(a, v)) sd_slow(a, v);
}
// orig: (helper) LQ / SQ: the address's low 4 bits are ignored
inline Q128 lq(uint32_t a) {
    Q128 r;
    return ram_rd(a & ~15u, r) ? r : lq_slow(a);
}
inline void sq(uint32_t a, const Q128& v) {
    if (!ram_wr(a & ~15u, v)) sq_slow(a, v);
}
// orig: (helper) SDL / SDR (little-endian: the doubleword's high / low part at an unaligned address)
inline void sdl(uint32_t a, const Q128& r) {
    const uint32_t s = (a & 7) * 8;
    uint64_t m = ee_read<uint64_t>(a & ~7u);
    m = (s == 56) ? r.lo : ((m & ~(~0ull >> (56 - s))) | (r.lo >> (56 - s)));
    ee_write<uint64_t>(a & ~7u, m);
}
inline void sdr(uint32_t a, const Q128& r) {
    const uint32_t s = (a & 7) * 8;
    uint64_t m = ee_read<uint64_t>(a & ~7u);
    m = (s == 0) ? r.lo : ((m & ((1ull << s) - 1)) | (r.lo << s));
    ee_write<uint64_t>(a & ~7u, m);
}
// orig: (helper) LDL / LDR (little-endian): the bytes up to / from an unaligned address of its doubleword into the
// high / low part of the register, the rest kept
// orig: (helper) LWL / LWR / SWL / SWR, the unaligned word halves (little-endian), as the oracle's interpreter has them
// (runtime/ee/ee_interpreter.cpp): the loaded word sign-extended to 64 bits in both
inline void lwl_(Q128& r, uint32_t a) {
    const uint32_t sh = (a & 3) * 8, mem = ee_read<uint32_t>(a & ~3u);
    const uint32_t v = sh == 24 ? mem : ((r.w() & ((1u << (24 - sh)) - 1)) | (mem << (24 - sh)));
    set32(r, v);
}
inline void lwr_(Q128& r, uint32_t a) {
    const uint32_t sh = (a & 3) * 8, mem = ee_read<uint32_t>(a & ~3u);
    const uint32_t v = sh == 0 ? mem : ((r.w() & ~(~0u >> sh)) | (mem >> sh));
    set32(r, v);
}
inline void swl_(uint32_t a, uint32_t v) {
    const uint32_t sh = (a & 3) * 8;
    uint32_t mem = ee_read<uint32_t>(a & ~3u);
    mem = sh == 24 ? v : ((mem & ~(~0u >> (24 - sh))) | (v >> (24 - sh)));
    ee_write<uint32_t>(a & ~3u, mem);
}
inline void swr_(uint32_t a, uint32_t v) {
    const uint32_t sh = (a & 3) * 8;
    uint32_t mem = ee_read<uint32_t>(a & ~3u);
    mem = sh == 0 ? v : ((mem & ((1u << sh) - 1)) | (v << sh));
    ee_write<uint32_t>(a & ~3u, mem);
}
// orig: (helper) PLZCW: per word of the low 64 bits, the leading bits equal to the sign, less one
inline uint64_t plzcw_(uint64_t v) {
    auto cnt = [](uint32_t x) {
        uint32_t n = 0;
        const uint32_t sgn = x >> 31;
        for (int i = 30; i >= 0 && ((x >> i) & 1) == sgn; --i) ++n;
        return n;
    };
    return (static_cast<uint64_t>(cnt(static_cast<uint32_t>(v >> 32))) << 32) | cnt(static_cast<uint32_t>(v));
}

inline void ldl_(Q128& r, uint32_t a) {
    const uint32_t k = (a & 7) + 1;
    const uint64_t m = ee_read<uint64_t>(a & ~7u) << ((8 - k) * 8);
    const uint64_t keep = k == 8 ? 0 : (~0ull >> (k * 8));
    r.lo = (r.lo & keep) | m;
}
inline void ldr_(Q128& r, uint32_t a) {
    const uint32_t n = 8 - (a & 7);
    const uint64_t m = ee_read<uint64_t>(a & ~7u) >> ((a & 7) * 8);
    const uint64_t keep = n == 8 ? 0 : (~0ull << (n * 8));
    r.lo = (r.lo & keep) | m;
}

// orig: (helper) the MMI lanes
inline uint32_t wd(const Q128& v, int i) { return static_cast<uint32_t>((i < 2 ? v.lo : v.hi) >> ((i & 1) * 32)); }
inline uint16_t hw(const Q128& v, int i) { return static_cast<uint16_t>((i < 4 ? v.lo : v.hi) >> ((i & 3) * 16)); }
inline uint8_t by(const Q128& v, int i) { return static_cast<uint8_t>((i < 8 ? v.lo : v.hi) >> ((i & 7) * 8)); }
inline Q128 mkw(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    Q128 r;
    r.lo = (static_cast<uint64_t>(b) << 32) | a;
    r.hi = (static_cast<uint64_t>(d) << 32) | c;
    return r;
}
inline Q128 mkh(const uint16_t h[8]) {
    Q128 r;
    for (int i = 0; i < 8; ++i) (i < 4 ? r.lo : r.hi) |= static_cast<uint64_t>(h[i]) << ((i & 3) * 16);
    return r;
}
inline Q128 mkb(const uint8_t b[16]) {
    Q128 r;
    for (int i = 0; i < 16; ++i) (i < 8 ? r.lo : r.hi) |= static_cast<uint64_t>(b[i]) << ((i & 7) * 8);
    return r;
}
// orig: (helper) a GPR as an SSE2 register and back (the MMI ops on bytes and halfwords: the same lanes, the same
// integer results as the lane-by-lane forms)
inline __m128i xq(const Q128& v) {
    __m128i x;
    std::memcpy(&x, &v, 16);
    return x;
}
inline Q128 qx(__m128i x) {
    Q128 r;
    std::memcpy(&r, &x, 16);
    return r;
}
// orig: (helper) PADDW / PSUBW: the four words added / subtracted (wrapping)
inline Q128 paddw(const Q128& s, const Q128& t) { return mkw(wd(s, 0) + wd(t, 0), wd(s, 1) + wd(t, 1), wd(s, 2) + wd(t, 2), wd(s, 3) + wd(t, 3)); }
inline Q128 psubw(const Q128& s, const Q128& t) { return mkw(wd(s, 0) - wd(t, 0), wd(s, 1) - wd(t, 1), wd(s, 2) - wd(t, 2), wd(s, 3) - wd(t, 3)); }
// orig: (helper) PADDH / PSUBH: the eight halfwords added / subtracted (wrapping)
inline Q128 paddh(const Q128& s, const Q128& t) { return qx(_mm_add_epi16(xq(s), xq(t))); }
inline Q128 psubh(const Q128& s, const Q128& t) { return qx(_mm_sub_epi16(xq(s), xq(t))); }
// orig: (helper) PCEQW: each word, all ones where equal
inline Q128 pceqw(const Q128& s, const Q128& t) {
    return mkw(wd(s, 0) == wd(t, 0) ? ~0u : 0u, wd(s, 1) == wd(t, 1) ? ~0u : 0u, wd(s, 2) == wd(t, 2) ? ~0u : 0u, wd(s, 3) == wd(t, 3) ? ~0u : 0u);
}
// orig: (helper) PSUBSB: the sixteen bytes subtracted, saturated to -128..127
inline Q128 psubsb(const Q128& s, const Q128& t) { return qx(_mm_subs_epi8(xq(s), xq(t))); }
// orig: (helper) PADDB / PSUBB: the sixteen bytes added / subtracted (wrapping)
inline Q128 paddb(const Q128& s, const Q128& t) { return qx(_mm_add_epi8(xq(s), xq(t))); }
inline Q128 psubb(const Q128& s, const Q128& t) { return qx(_mm_sub_epi8(xq(s), xq(t))); }
// orig: (helper) PAND / POR / PXOR / PNOR: the 128 bits
inline Q128 pand(const Q128& s, const Q128& t) {
    Q128 r;
    r.lo = s.lo & t.lo;
    r.hi = s.hi & t.hi;
    return r;
}
inline Q128 por(const Q128& s, const Q128& t) {
    Q128 r;
    r.lo = s.lo | t.lo;
    r.hi = s.hi | t.hi;
    return r;
}
inline Q128 pxor(const Q128& s, const Q128& t) {
    Q128 r;
    r.lo = s.lo ^ t.lo;
    r.hi = s.hi ^ t.hi;
    return r;
}
inline Q128 pnor(const Q128& s, const Q128& t) {
    Q128 r;
    r.lo = ~(s.lo | t.lo);
    r.hi = ~(s.hi | t.hi);
    return r;
}
// orig: (helper) PEXTLB / PEXTUB: the low / high 8 bytes of t and s interleaved
inline Q128 pextlb(const Q128& s, const Q128& t) { return qx(_mm_unpacklo_epi8(xq(t), xq(s))); }
inline Q128 pextub(const Q128& s, const Q128& t) { return qx(_mm_unpackhi_epi8(xq(t), xq(s))); }
// orig: (helper) PEXTLH / PEXTUH: the low / high 4 halfwords interleaved
inline Q128 pextlh(const Q128& s, const Q128& t) { return qx(_mm_unpacklo_epi16(xq(t), xq(s))); }
inline Q128 pextuh(const Q128& s, const Q128& t) { return qx(_mm_unpackhi_epi16(xq(t), xq(s))); }
// orig: (helper) PEXTLW / PEXTUW
inline Q128 pextlw(const Q128& s, const Q128& t) { return mkw(wd(t, 0), wd(s, 0), wd(t, 1), wd(s, 1)); }
inline Q128 pextuw(const Q128& s, const Q128& t) { return mkw(wd(t, 2), wd(s, 2), wd(t, 3), wd(s, 3)); }
// orig: (helper) PPACW: the even words of t, then of s
inline Q128 ppacw(const Q128& s, const Q128& t) { return mkw(wd(t, 0), wd(t, 2), wd(s, 0), wd(s, 2)); }
// orig: (helper) PPACH / PPACB: the even halfwords / bytes of t, then of s
inline Q128 ppach(const Q128& s, const Q128& t) {
    const __m128i a = _mm_srai_epi32(_mm_slli_epi32(xq(t), 16), 16), b = _mm_srai_epi32(_mm_slli_epi32(xq(s), 16), 16);
    return qx(_mm_packs_epi32(a, b));
}
inline Q128 ppacb(const Q128& s, const Q128& t) {
    const __m128i m = _mm_set1_epi16(0x00ff);
    return qx(_mm_packus_epi16(_mm_and_si128(xq(t), m), _mm_and_si128(xq(s), m)));
}
// orig: (helper) PMAXW / PMINW (signed words)
inline Q128 pmaxw(const Q128& s, const Q128& t) {
    uint32_t r[4];
    for (int i = 0; i < 4; ++i) r[i] = static_cast<uint32_t>(std::max(static_cast<int32_t>(wd(s, i)), static_cast<int32_t>(wd(t, i))));
    return mkw(r[0], r[1], r[2], r[3]);
}
inline Q128 pminw(const Q128& s, const Q128& t) {
    uint32_t r[4];
    for (int i = 0; i < 4; ++i) r[i] = static_cast<uint32_t>(std::min(static_cast<int32_t>(wd(s, i)), static_cast<int32_t>(wd(t, i))));
    return mkw(r[0], r[1], r[2], r[3]);
}
// orig: (helper) PCPYLD / PCPYUD: the low / high doublewords of s and t; PCPYH: halfwords 0 and 4 spread
inline Q128 pcpyld(const Q128& s, const Q128& t) {
    Q128 r;
    r.lo = t.lo;
    r.hi = s.lo;
    return r;
}
inline Q128 pcpyud(const Q128& s, const Q128& t) {
    Q128 r;
    r.lo = s.hi;
    r.hi = t.hi;
    return r;
}
inline Q128 pcpyh(const Q128& t) { return qx(_mm_shufflehi_epi16(_mm_shufflelo_epi16(xq(t), 0), 0)); }
// orig: (helper) PSLLW / PSRLW / PSRAW (words), PSLLH / PSRLH / PSRAH (halfwords)
inline Q128 psllw(const Q128& t, int n) { return mkw(wd(t, 0) << n, wd(t, 1) << n, wd(t, 2) << n, wd(t, 3) << n); }
inline Q128 psrlw(const Q128& t, int n) { return mkw(wd(t, 0) >> n, wd(t, 1) >> n, wd(t, 2) >> n, wd(t, 3) >> n); }
inline Q128 psraw(const Q128& t, int n) {
    uint32_t r[4];
    for (int i = 0; i < 4; ++i) r[i] = static_cast<uint32_t>(static_cast<int32_t>(wd(t, i)) >> n);
    return mkw(r[0], r[1], r[2], r[3]);
}
// (a halfword shift of 16 or more: 0, or the sign, as the halfwords' C++ shifts give)
inline Q128 psllh(const Q128& t, int n) { return qx(_mm_sll_epi16(xq(t), _mm_cvtsi32_si128(n))); }
inline Q128 psrlh(const Q128& t, int n) { return qx(_mm_srl_epi16(xq(t), _mm_cvtsi32_si128(n))); }
inline Q128 psrah(const Q128& t, int n) { return qx(_mm_sra_epi16(xq(t), _mm_cvtsi32_si128(n))); }
// orig: (helper) PROT3W: the three low words rotated (w1, w2, w0), w3 kept; PEXCH: halfwords 1 and 2 of each doubleword
// exchanged
inline Q128 prot3w(const Q128& t) { return mkw(wd(t, 1), wd(t, 2), wd(t, 0), wd(t, 3)); }
inline Q128 pexch(const Q128& t) { return qx(_mm_shufflehi_epi16(_mm_shufflelo_epi16(xq(t), 0xd8), 0xd8)); }

// orig: (helper) R5900 DIV quotient (LO): x / 0 gives -1 (x >= 0) or 1, INT_MIN / -1 gives INT_MIN; no trap
inline int32_t ee_div(int32_t a, int32_t b) {
    return b == 0 ? (a >= 0 ? -1 : 1) : (b == -1 ? static_cast<int32_t>(0u - static_cast<uint32_t>(a)) : a / b);
}
// orig: (helper) R5900 DIV remainder (HI): x / 0 leaves HI = x, INT_MIN / -1 gives 0
inline int32_t ee_rem(int32_t a, int32_t b) { return b == 0 ? a : (b == -1 ? 0 : a % b); }
// orig: (helper) MULT rd, rs, rt (the R5900's three-operand form): LO / HI and rd
inline void mult3(Q128& d, const Q128& s, const Q128& t, Q128& lo, Q128& hi) {
    const int64_t p = static_cast<int64_t>(static_cast<int32_t>(s.w())) * static_cast<int32_t>(t.w());
    set32(lo, static_cast<uint32_t>(p));
    set32(hi, static_cast<uint32_t>(static_cast<uint64_t>(p) >> 32));
    d.lo = lo.lo;
}

// Floating point: the generated code runs with the host FPU rounding toward zero, the EE's mode (runtime/ee/ps2_fpu.h),
// so fpu_add / fpu_sub / fpu_mul round as the PS2 does; outside the normal range the PS2 rules apply (denormal results
// flush to 0, overflow clamps to +-FLT_MAX, no Inf / NaN). Divisions round to nearest (fpu_div, decision 11).
// orig: (helper) an EE FPU operand: exponent 255 is an ordinary number (up to 2^129), denormals read as signed zero
inline double fpu_in(float f) {
    const uint32_t u = f2u(f);
    const uint32_t m = u & 0x7fffffffu;
    if (__builtin_expect(m >= 0x7f800000u || (m - 1u < 0x007fffffu), 0)) {
        if (m >= 0x7f800000u) {
            const double v = std::ldexp(1.0 + static_cast<double>(u & 0x7fffffu) / 8388608.0, 128);
            return (u >> 31) != 0 ? -v : v;
        }
        return (u >> 31) != 0 ? -0.0 : 0.0;
    }
    return static_cast<double>(f);
}
// orig: (helper) an EE FPU result: beyond the range clamps to +-FLT_MAX, denormals flush
inline float fpu_out(double r) {
    if (__builtin_expect(std::fabs(r) > static_cast<double>(FLT_MAX), 0)) return std::signbit(r) ? -FLT_MAX : FLT_MAX;
    const float f = static_cast<float>(r);
    const uint32_t u = f2u(f), m = u & 0x7fffffffu;
    if (__builtin_expect(m >= 0x7f800000u || (m - 1u < 0x007fffffu), 0)) return u2f((u & 0x80000000u) | (m >= 0x7f800000u ? 0x7f7fffffu : 0u));
    return f;
}
// orig: (helper) DIV.S (rounded to nearest): x / 0 gives +-FLT_MAX
inline float fpu_div(float s, float t) {
    const double a = fpu_in(s), b = fpu_in(t);
    if (b == 0.0) return (std::signbit(a) != std::signbit(b)) ? -FLT_MAX : FLT_MAX;
    return fpu_out(ps2fpu::div_nearest(a, b));
}
// orig: (helper) MUL.S / ADD.S / SUB.S with the PS2's operand and result rules
inline float fpu_mul(float s, float t) { return fpu_out(fpu_in(s) * fpu_in(t)); }
inline float fpu_add(float s, float t) { return fpu_out(fpu_in(s) + fpu_in(t)); }
inline float fpu_sub(float s, float t) { return fpu_out(fpu_in(s) - fpu_in(t)); }
// orig: (helper) SQRT.S: the square root of the magnitude (a negative operand sets a flag, no trap)
inline float fpu_sqrt(float f) { return fpu_out(std::sqrt(std::fabs(fpu_in(f)))); }
// orig: (helper) CVT.W.S: truncated toward zero, saturating
inline float cvt_w(float f) {
    const uint32_t u = f2u(f);
    if ((u & 0x7f800000u) >= 0x4f000000u) return u2f((u & 0x80000000u) != 0 ? 0x80000000u : 0x7fffffffu);
    return u2f(static_cast<uint32_t>(static_cast<int32_t>(f)));
}

// orig: (helper) the SA register (QFSRV's shift), one for the game's thread
inline uint64_t& sa_reg() {
    static uint64_t sa = 0;
    return sa;
}
// orig: (helper) an ALU / MMI instruction the generator does not write out, run by the R5900 interpreter's own code on
// the registers it names (runtime/ee/ee_interpreter.h, ee_exec_alu): the oracle's semantics by construction
inline void alu_(uint32_t insn, const Q128& rs, const Q128& rt, Q128& rd, Q128& lo, Q128& hi) {
    u128 d{rd.lo, rd.hi}, l{lo.lo, lo.hi}, h{hi.lo, hi.hi};
    ee_exec_alu(insn, u128{rs.lo, rs.hi}, u128{rt.lo, rt.hi}, d, l, h, sa_reg());
    if (((insn >> 11) & 31) != 0) {
        rd.lo = d.lo;
        rd.hi = d.hi;
    }
    lo.lo = l.lo;
    lo.hi = l.hi;
    hi.lo = h.lo;
    hi.hi = h.hi;
}

// orig: (helper) the registers the generated functions hand over beyond the uniform ABI's (tools/codegen/regflow.py): a
// hand-written routine's registers kept across a call or passed in other registers, as the EE's one register file has them
inline Q128 g_xr[32];

// orig: (helper) COP2 in macro mode (VU0): one instruction on the game's VU0 (runtime/vu/vu0.h), by the VU interpreter's
// own routine, as the oracle's R5900 interpreter runs it (execute_cop2_instruction): the same results by construction.
// `rt_index` / `rt` the instruction's GPR (QMFC2 / QMTC2 / CFC2 / CTC2 move it). (The generated code calls cop2_k below,
// this with the instruction decoded when it is compiled; this one decodes it at run time.)
inline void cop2_(uint32_t insn, int rt_index, Q128& rt) {
    // a program still running: the EE waits for it to end, except for the transfers (rs 1 QMFC2, 2 CFC2, 5 QMTC2,
    // 6 CTC2): without the interlock bit (bit 0) they see or set its registers as they are while it runs, with it they
    // wait for its next M bit; after a CTC2 or QMTC2 the program goes on (VU0's code that the EE feeds: 0x3d58b8's vcallms 0)
    const uint32_t rs = (insn >> 21) & 31;
    const bool moves = (insn >> 26) == 0x12 && (rs == 1 || rs == 2 || rs == 5 || rs == 6);
    const bool transfer = moves && (insn & 1) == 0;
    if (vu0::running() && moves && !transfer) vu0::run_to_mbit();  // (the interlock: up to the program's M bit)
    else if (vu0::running() && !transfer) vu0::drain();
    if (moves && ((insn >> 11) & 31) == 27 && (rs == 2 || rs == 6)) {  // CMSAR0 (VCALLMSR's start): the EE's side of VU0
        if (rs == 6) vu0::global().cmsar0 = rt.w() & 0xffff;
        else rt = mkw(vu0::global().cmsar0, 0, 0, 0);
        return;
    }
    u128 g[32] = {};
    g[rt_index] = u128{rt.lo, rt.hi};
    execute_cop2_instruction(vu0::global().st, insn, g, true);
    if (rt_index != 0) {
        rt.lo = g[rt_index].lo;
        rt.hi = g[rt_index].hi;
    }
    if (moves && (rs == 5 || rs == 6) && vu0::running()) vu0::run_until_blocked();
}
// The FMAC operations (ADD / SUB / MUL / MADD / MSUB and their bc / i / q forms, to a VF register or to ACC), the most
// frequent, are done on the four lanes at once (runtime/vu/vu_native_fast.h, the fast VU ports' helpers): the same
// operands (clamped), the same single-precision operations in the same order on each lane, the same results (clamped
// through the MAC flags) and the same MAC / status flags as the routine's lane-by-lane perform_binary_op, then vf0 / vi0
// put back as the routine does after every operation. The other operations run through the routine itself (cop2_opk).
// orig: (helper) the FMAC class of an operation word: 1 add, 2 sub, 3 mul, 4 madd, 5 msub; 0 for any other operation
constexpr int fmac_class(uint32_t w) {
    const uint32_t fn = w & 63;
    const uint32_t op = (fn & 0x3c) == 0x3c ? ((w & 3) | ((w >> 4) & 0x7c)) : fn;
    if (op < 16) return 1 + static_cast<int>(op >> 2) + ((op >> 2) >= 2 ? 1 : 0);  // add, sub, madd, msub (bc)
    if (op >= 24 && op <= 28) return 3;                                              // mul bc, mulq
    switch (op) {
    case 30: case 42: return 3;           // muli, mul
    case 32: case 34: case 40: return 1;  // addq, addi, add
    case 36: case 38: case 44: return 2;  // subq, subi, sub
    case 33: case 35: case 41: return 4;  // maddq, maddi, madd
    case 37: case 39: case 45: return 5;  // msubq, msubi, msub
    default: return 0;
    }
}
// orig: (helper) the second operand of an FMAC operation word: 0..3 ft's lane (bc), 4 ft, 5 Q, 6 I
constexpr int fmac_operand(uint32_t w) {
    const uint32_t fn = w & 63;
    const uint32_t op = (fn & 0x3c) == 0x3c ? ((w & 3) | ((w >> 4) & 0x7c)) : fn;
    if (op < 16 || (op >= 24 && op <= 27)) return static_cast<int>(op & 3);
    if (op == 28 || op == 32 || op == 33 || op == 36 || op == 37) return 5;
    if (op == 30 || op == 34 || op == 35 || op == 38 || op == 39) return 6;
    return 4;
}
// orig: (helper) an FMAC operation of class CLS (fmac_class), second operand B (fmac_operand), to ACC or to vf[fd]; fs /
// ft / fd the registers, m the lanes written (bit l: lane l, x = 0)
template <int CLS, int B, bool TO_ACC>
__attribute__((noinline)) void cop2_fmac(uint32_t fs, uint32_t ft, uint32_t fd, uint32_t m) {
    using namespace vun;
    VUState& st = vu0::global().st;
    const I4 s = cop4(ld4(st.vf[fs]));
    I4 b;
    if constexpr (B < 4) b = VUN_BC(cop4(ld4(st.vf[ft])), B);
    else if constexpr (B == 4) b = cop4(ld4(st.vf[ft]));
    else if constexpr (B == 5) b = vq(st.q);
    else b = vq(st.i);
    I4 r;
    if constexpr (CLS == 1) r = vadd(s, b);
    else if constexpr (CLS == 2) r = vsub(s, b);
    else if constexpr (CLS == 3) r = vmul(s, b);
    else if constexpr (CLS == 4) r = vadd(cop4(ld4(st.acc)), vmul(s, b));
    else r = vsub(cop4(ld4(st.acc)), vmul(s, b));
    r = fin_m(st, r, m);
    VUVector& d = TO_ACC ? st.acc : st.vf[fd];
    const I4 k = _mm_set_epi32(-static_cast<int>((m >> 3) & 1), -static_cast<int>((m >> 2) & 1), -static_cast<int>((m >> 1) & 1), -static_cast<int>(m & 1));
    st4(d, _mm_or_si128(_mm_and_si128(k, r), _mm_andnot_si128(k, ld4(d))));
    st.vf[0].f[0] = 0.0f;  // (vf00 and vi00, as the routine leaves them)
    st.vf[0].f[1] = 0.0f;
    st.vf[0].f[2] = 0.0f;
    st.vf[0].f[3] = 1.0f;
    st.vi[0] = 0;
}
// orig: (helper) the bits of an operation word that name the operation (the opcode and bit 25, the function, and for a
// SPECIAL2 operation its index's bits 6..10); the rest are its registers and lanes
constexpr uint32_t cop2_kmask(uint32_t w) { return (w & 0x3c) == 0x3c ? 0xfe0007ffu : 0xfe00003fu; }
// orig: (helper) any other operation: the routine with the operation's bits K known when it is compiled (one function per
// operation, whatever its registers), `fields` the word's other bits
template <uint32_t K>
__attribute__((noinline)) void cop2_opk(uint32_t fields) {
    vu_cop2::cop2_execute(vu0::global().st, K | (fields & ~cop2_kmask(K)), nullptr, true);
}
// orig: (helper) the VU0 operation of the instruction W (not a transfer: no GPR)
template <uint32_t W>
inline __attribute__((always_inline)) void cop2_op() {
    if constexpr ((W >> 25) == ((0x12u << 1) | 1u) && fmac_class(W) != 0) {
        constexpr uint32_t fn = W & 63;
        constexpr uint32_t m = ((W >> 24) & 1) | (((W >> 23) & 1) << 1) | (((W >> 22) & 1) << 2) | (((W >> 21) & 1) << 3);
        cop2_fmac<fmac_class(W), fmac_operand(W), (fn & 0x3c) == 0x3c>((W >> 11) & 31, (W >> 16) & 31, (W >> 6) & 31, m);
    } else {
        cop2_opk<W & cop2_kmask(W)>(W & ~cop2_kmask(W));
    }
}
// orig: (helper) cop2_ for an instruction W known when the code is compiled (tools/codegen/mips2cpp.py emits this one):
// the same steps, a transfer inlined on its GPR (runtime/vu/vu_cop2.h: the routine with only its code left), an operation
// through cop2_op
template <uint32_t W>
inline __attribute__((always_inline)) void cop2_k(Q128& rt) {
    constexpr uint32_t rs = (W >> 21) & 31;
    constexpr int rt_index = static_cast<int>((W >> 16) & 31);
    constexpr bool moves = (W >> 26) == 0x12 && (rs == 1 || rs == 2 || rs == 5 || rs == 6);
    constexpr bool transfer = moves && (W & 1) == 0;
    if constexpr (moves && !transfer) {
        if (vu0::running()) vu0::run_to_mbit();
    } else if constexpr (!transfer) {
        if (vu0::running()) vu0::drain();
    }
    if constexpr (moves && ((W >> 11) & 31) == 27 && (rs == 2 || rs == 6)) {  // CMSAR0
        if constexpr (rs == 6) vu0::global().cmsar0 = rt.w() & 0xffff;
        else rt = mkw(vu0::global().cmsar0, 0, 0, 0);
        return;
    } else if constexpr (!moves) {
        (void)rt;
        cop2_op<W>();
    } else {
        u128 g[32];  // (only g[rt_index] is read or written)
        g[rt_index] = u128{rt.lo, rt.hi};
        vu_cop2::cop2_execute(vu0::global().st, W, g, true);
        if constexpr (rt_index != 0) {
            rt.lo = g[rt_index].lo;
            rt.hi = g[rt_index].hi;
        }
        if constexpr (moves && (rs == 5 || rs == 6)) {
            if (vu0::running()) vu0::run_until_blocked();
        }
    }
}
// orig: (helper) VCALLMS / VCALLMSR: the VU0 micro program at `addr` starts, and runs until it ends or waits on the EE
// (runtime/vu/vu0.h: a backward jump that finds its registers unchanged); the EE's next COP2 operations meet it
inline void vcallms_(uint32_t addr) { vu0::call(addr); }
// orig: (helper) LQC2 / SQC2: a VU0 VF register from / to EE memory (the address's low 4 bits ignored)
EE_ACC_SLOW inline void lqc2_slow(VUVector& v, uint32_t a) {
    if (const uint8_t* p = spr_at(a & ~15u)) std::memcpy(v.u, p, 16);
    else
        for (int k = 0; k < 4; ++k) v.u[k] = ee_read<uint32_t>((a & ~15u) + 4u * static_cast<uint32_t>(k));
}
EE_ACC_SLOW inline void sqc2_slow(uint32_t a, const VUVector& v) {
    if (uint8_t* p = spr_at(a & ~15u)) std::memcpy(p, v.u, 16);
    else
        for (int k = 0; k < 4; ++k) ee_write<uint32_t>((a & ~15u) + 4u * static_cast<uint32_t>(k), v.u[k]);
}
inline void lqc2_(int vf, uint32_t a) {
    if (vf == 0) return;
    auto& v = vu0::global().st.vf[static_cast<size_t>(vf)];
    if (!ram_rd(a & ~15u, v.u)) lqc2_slow(v, a);
}
inline void sqc2_(uint32_t a, int vf) {
    const auto& v = vu0::global().st.vf[static_cast<size_t>(vf)];
    if (!ram_wr(a & ~15u, v.u)) sqc2_slow(a, v);
}

// (a generated function's stack frame, its prologue's addiu sp,sp,-N, is a block of the EE stack src/game/common.h keeps:
// ee_stack_alloc / ee_stack_free, the same stack the hand-written ports use)

}  // namespace rac3::eer

#endif
