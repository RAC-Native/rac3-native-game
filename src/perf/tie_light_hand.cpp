// The ties' lighting 0x4b3368 ported by hand (M55, docs/performance.md "M55"; see tie_light.h). Hand-written VU0 / MMI code in the
// game, kept here in its control flow and its register use: the EE's registers as the routine leaves them (128 bits: its caller
// reads them back through the exchange; the caller's s0..s8, sp and ra in their upper halves while it runs), its memory accesses in
// the same order. The VU0 macro operations of the per-tie set-ups (its matrices, its lights) on the copy of VU0's registers
// (src/perf/vu0l_ops.h, by their instruction words: the same operation by construction), written back before each micro program;
// the vertex loops' transfers (QMTC2 / QMFC2 without the interlock) on VU0's own registers, as the routine's (cop2_k's way when a
// program is still running), and the micro programs 0x58 / 0x84 / 0xb0 started as the generated code starts them (vu0::call). The
// MMI operations the generated code hands to the interpreter (PEXT5, PADDUW, PADDUB, PMAXH, PMINH) as the interpreter's own lanes.
// The scratchpad's transfers (D9 toSPR, D8 fromSPR) are done at their kick by the DMAC (runtime/kernel/ee_hw.cpp dma_spr); the
// routine's waits on CHCR (its helper 0x4b4458, called as the generated code calls it: the exchange's at / v0 / ra as it leaves
// them) read the register as it does.
//
// The routine, as its code reads:
//  - toSPR the two lists (*(0x1e0f78) bytes from 0x242c80 to the scratchpad's 0x1000, *(0x1e0f70) from 0x241880 to 0x800, each
//    waited on), the normals' table (0x80 qw from 0x2bf5a0 to 0x3800); the two lists merged in order to the scratchpad's 0
//    (0x4000-ended; the second's bit 15 dropped); the ties' table, its lights' and colours' pointers (*(0x1e0f54 / 5c / 64)) and the
//    classes' table 0x23c580 to 0xf80..0xf8c; the matrices (64 of 64 bytes, 0x1f17c0) to 0x800, the point lights (8 of 32, 0x1f1bc0)
//    to 0xc00;
//  - per tie (32 bytes at *(0xf80) + 32 * index; 0xffff at +0x14 skips it): its class *(0x23c580 + 4 * +0x1d); the class's
//    vertices (+0x34, (+0x38 + 1) / 2 qw) to the scratchpad's 0x1000 when the class is not the last one's; +0x1e bit 0 cleared;
//    +0x18's low nibble its matrix (the high byte non-zero: a blend of two, the second by +0x18's next nibble, the weight its high
//    byte); its lights (64 bytes at *(0xf84) + 64 * index) turned into the tie's frame;
//  - its vertices, four a turn: the normals' bytes through the table, the colours from the tie's stream (*(class +0x30) + (index -
//    class +0x20) * class +0x3a: a word of ambient and shift, then two words of 5551 per two vertices) widened (PEXT5), shifted,
//    the ambient added (PADDUB), as floats 65536 + c (PADDUW of 0x47800000); micro programs 0x58 / 0x84 by turns, their results
//    packed to the scratchpad's 0x2000;
//  - +0x1a's nibbles (0xffff: none, 0xf the end): the point lights (32 bytes at 0xc00), each tested against the tie's sphere, then
//    each vertex by micro program 0xb0, its colour added (PMAXH 0 / PMINH 255);
//  - the class's chunks (+0x2a by +0x1f, from +0x34): each chunk's table to the scratchpad's 0x3000 (toSPR), the shared vertices'
//    colours copied or averaged from their neighbours' (pairs, three and four), the chunk's colours (from 0x2800) back to RAM at
//    the tie's +0x14 * 16 + *(0xf8c) on (fromSPR, waited on).
// Host code (no address of the game: the level's addresses through the level map, src/perf/tie_light.cpp checks the code).
#include <perf/tie_light.h>

#include <game/level_map.h>
#include <perf/world_hand.h>
#include <runtime/vu/vu0.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac3::tie_light_hand {

bool (*g_keep)(uint32_t inst, uint32_t tie, uint32_t cls, uint32_t slot) = nullptr;
Paths g_paths;

namespace {

using eer::neg;
using eer::Q128;
using eer::set32;
using world_hand::LBU;
using world_hand::LD;
using world_hand::LHU;
using world_hand::LQ;
using world_hand::LW;
using world_hand::SB;
using world_hand::SH;
using world_hand::SQ;
using world_hand::SW;
namespace v = vu0s;

vu0l::LState S;  // the copy of VU0's registers in the set-ups (the game's thread only)

#define V(word, r) vu0l::op<word>(S, r)
[[gnu::always_inline]] inline void LQC(int r, uint32_t a) { vu0l::lqc2(S, r, a); }

inline uint32_t sx16(uint32_t h) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(h))); }

// ---- the transfers of the vertex loops on VU0's own registers (the copy written back): cop2_k's when a program runs ----
template <uint32_t W>
[[gnu::always_inline]] inline void qmtc2(Q128& rt) {  // QMTC2 rt -> vf<fs>
    if (vu0::running()) {
        eer::cop2_k<W>(rt);
        return;
    }
    constexpr int fs = static_cast<int>((W >> 11) & 31);
    static_assert(fs != 0);
    std::memcpy(&vu0::global().st.vf[fs], &rt, 16);
}
template <uint32_t W>
[[gnu::always_inline]] inline void qmfc2(Q128& rt) {  // QMFC2 rt <- vf<fs>
    if (vu0::running()) {
        eer::cop2_k<W>(rt);
        return;
    }
    constexpr int fs = static_cast<int>((W >> 11) & 31);
    std::memcpy(static_cast<void*>(&rt), &vu0::global().st.vf[fs], 16);
}
// QMTC2 zero -> vf0 (the routine's waits for VU0: nothing unless a program is still running)
[[gnu::always_inline]] inline void sync0() {
    if (vu0::running()) {
        Q128 z{};
        eer::cop2_k<0x48a00000u>(z);
    }
}

// ---- the MMI operations the generated code hands to ee_exec_alu (runtime/ee/ee_interpreter.cpp's lanes) ----
inline Q128 pext5(const Q128& t) {  // PEXT5 rd, rt
    uint32_t w[4];
    std::memcpy(w, &t, 16);
    for (uint32_t& x : w) x = ((x & 0x1fu) << 3) | ((x & 0x3e0u) << 6) | ((x & 0x7c00u) << 9) | ((x & 0x8000u) << 16);
    Q128 r;
    std::memcpy(static_cast<void*>(&r), w, 16);
    return r;
}
inline Q128 padduw(const Q128& s, const Q128& t) {  // PADDUW rd, rs, rt
    const __m128i a = v::from_gpr(s), b = v::from_gpr(t);
    const __m128i sum = _mm_add_epi32(a, b);
    const __m128i bias = _mm_set1_epi32(static_cast<int>(0x80000000u));
    const __m128i over = _mm_cmpgt_epi32(_mm_xor_si128(a, bias), _mm_xor_si128(sum, bias));  // (a > a + b unsigned: a carry)
    return v::to_gpr(_mm_or_si128(sum, over));
}
inline Q128 paddub(const Q128& s, const Q128& t) { return v::to_gpr(_mm_adds_epu8(v::from_gpr(s), v::from_gpr(t))); }  // PADDUB
inline Q128 pmaxh(const Q128& s, const Q128& t) { return v::to_gpr(_mm_max_epi16(v::from_gpr(s), v::from_gpr(t))); }
inline Q128 pminh(const Q128& s, const Q128& t) { return v::to_gpr(_mm_min_epi16(v::from_gpr(s), v::from_gpr(t))); }

using eer::paddh;
using eer::pcpyh;
using eer::pcpyld;
using eer::pcpyud;
using eer::pextlb;
using eer::pextlh;
using eer::pextlw;
using eer::pextub;
using eer::pextuh;
using eer::ppacb;
using eer::ppach;
using eer::ppacw;
using eer::psllw;
using eer::psraw;
using eer::psrlh;

eer::TrRet body(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in,
                float f0) {
    using eer::g_xr;
    Paths& P = g_paths;
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    a0.lo = a0_in; a1.lo = a1_in; a2.lo = a2_in; a3.lo = a3_in;
    t0.lo = t0_in; t1.lo = t1_in; t2.lo = t2_in; t3.lo = t3_in;
    at = g_xr[1]; v1 = g_xr[3]; t4 = g_xr[12]; t5 = g_xr[13]; t6 = g_xr[14]; t7 = g_xr[15];
    s0 = g_xr[16]; s1 = g_xr[17]; s2 = g_xr[18]; s3 = g_xr[19]; s4 = g_xr[20]; s5 = g_xr[21]; s6 = g_xr[22]; s7 = g_xr[23];
    t8 = g_xr[24]; t9 = g_xr[25]; sp = g_xr[29]; s8 = g_xr[30]; ra = g_xr[31];
    // (0x4b4458) the scratchpad channel's wait, called as the generated code calls it: the exchange's at / v0 / ra as it leaves them;
    // ra the scratchpad's base again
    auto wait = [&]() {
        g_xr[1] = at;
        g_xr[2] = v0;
        Q128 w = at;
        do {
            set32(w, LW(a0.w() - 0x2c00));
            w.lo = w.lo & 0x100;
        } while (w.lo != zero.lo);
        set32(ra, 0x70000000u);
        g_xr[1] = w;
        g_xr[31] = ra;
    };
    // the caller's s-registers, sp and ra to their upper halves; ra the scratchpad, a0 the DMAC's channels
    s0 = pcpyld(s0, zero); s1 = pcpyld(s1, zero); s2 = pcpyld(s2, zero); s3 = pcpyld(s3, zero); s4 = pcpyld(s4, zero);
    s5 = pcpyld(s5, zero); s6 = pcpyld(s6, zero); s7 = pcpyld(s7, zero); sp = pcpyld(sp, zero); s8 = pcpyld(s8, zero);
    ra = pcpyld(ra, zero);
    set32(ra, 0x70000000u);
    set32(a0, 0x10010000u);
    a1.lo = zero.lo | 0x100;
    // the first list to the scratchpad's 0x1000
    set32(v1, LW(LV(0x001e0f78u)));
    set32(v0, LV(0x00242c80u));
    set32(at, 0x70001000u);
    set32(v1, v1.w() + 0xe);
    SW(0x1000d480u, at.w());
    set32(v1, v1.w() >> 4);
    SW(0x1000d410u, v0.w());
    {
        const bool c = v1.lo == zero.lo;
        SW(0x1000d420u, v1.w());
        if (!c) {
            SW(a0.w() - 0x2c00, a1.w());
            wait();
        }
    }
    // (0x4b33d0) the second to 0x800
    set32(v1, LW(LV(0x001e0f70u)));
    set32(v0, LV(0x00241880u));
    set32(at, ra.w() + 0x800);
    set32(v1, v1.w() + 0xe);
    SW(a0.w() - 0x2b80, at.w());
    set32(v1, v1.w() >> 4);
    SW(a0.w() - 0x2bf0, v0.w());
    {
        const bool c = v1.lo == zero.lo;
        SW(a0.w() - 0x2be0, v1.w());
        if (!c) {
            SW(a0.w() - 0x2c00, a1.w());
            wait();
        }
    }
    // (0x4b3400) the normals' table to 0x3800 (waited on later); the lists' ends marked, merged to 0
    set32(at, ra.w() + 0x3800);
    set32(v0, LV(0x002bf5a0u));
    set32(v1, 0x80u);
    SW(a0.w() - 0x2b80, at.w());
    SW(a0.w() - 0x2bf0, v0.w());
    SW(a0.w() - 0x2be0, v1.w());
    SW(a0.w() - 0x2c00, a1.w());
    set32(at, ra.w() + 0x1000);
    set32(a0, LW(LV(0x001e0f78u)));
    set32(v0, ra.w() + 0x800);
    set32(a1, LW(LV(0x001e0f70u)));
    set32(v1, ra.w() + 0x0);
    set32(a2, 0x4000u);
    set32(a3, a0.w() + a1.w());
    set32(a0, a0.w() + at.w());
    bool empty;
    {
        empty = a3.lo == zero.lo;
        set32(a1, a1.w() + v0.w());
    }
    if (empty) {  // (0x4b4448) nothing listed: the table's transfer waited on
        ++P.empty;
        set32(a0, 0x10010000u);
        wait();
    } else {
        SH(a0.w(), a2.w());
        SH(a1.w(), a2.w());
        set32(a1, sx16(LHU(v0.w())));
        set32(v0, v0.w() + 0x2);
        set32(a0, sx16(LHU(at.w())));
        set32(at, at.w() + 0x2);
        a1.lo = a1.lo & 0x7fff;
        for (;;) {  // (0x4b3468) the merge
            bool c = a0.lo == a1.lo;
            set32(a2, a1.w() - a0.w());
            if (c) {  // (0x4b34a8) the same index in both: once
                SH(v1.w(), a0.w());
                set32(a2, 0x4000u);
                c = a0.lo == a2.lo;
                set32(v1, v1.w() + 0x2);
                if (c) break;
                a1.lo = LHU(v0.w());
                set32(v0, v0.w() + 0x2);
                a0.lo = LHU(at.w());
                set32(at, at.w() + 0x2);
                a1.lo = a1.lo & 0x7fff;
                continue;
            }
            if (neg(a2)) {  // (0x4b3490) the second's
                SH(v1.w(), a1.w());
                set32(v1, v1.w() + 0x2);
                a1.lo = LHU(v0.w());
                set32(v0, v0.w() + 0x2);
                a1.lo = a1.lo & 0x7fff;
                continue;
            }
            SH(v1.w(), a0.w());
            set32(v1, v1.w() + 0x2);
            a0.lo = LHU(at.w());
            set32(at, at.w() + 0x2);
        }
        // (0x4b34d0) the tables' pointers to 0xf80..; the normals' table waited on; the matrices and the point lights moved in
        set32(at, LW(LV(0x001e0f54u)));
        set32(v1, LV(0x0023c580u));
        set32(v0, LW(LV(0x001e0f5cu)));
        set32(a0, LW(LV(0x001e0f64u)));
        SW(ra.w() + 0xf80, at.w());
        SW(ra.w() + 0xf84, v0.w());
        SW(ra.w() + 0xf88, v1.w());
        SW(ra.w() + 0xf8c, a0.w());
        set32(a0, 0x10010000u);
        a1.lo = zero.lo | 0x100;
        wait();
        set32(at, ra.w() + 0x800);
        set32(v0, LV(0x001f17c0u));
        set32(v1, 0x10u);
        SW(a0.w() - 0x2b80, at.w());
        set32(v1, v1.w() << 6);
        set32(v1, v1.w() >> 4);
        SW(a0.w() - 0x2bf0, v0.w());
        SW(a0.w() - 0x2be0, v1.w());
        SW(a0.w() - 0x2c00, a1.w());
        wait();
        set32(at, ra.w() + 0xc00);
        set32(v0, LV(0x001f1bc0u));
        set32(v1, 0x8u);
        SW(a0.w() - 0x2b80, at.w());
        set32(v1, v1.w() << 5);
        set32(v1, v1.w() >> 4);
        SW(a0.w() - 0x2bf0, v0.w());
        SW(a0.w() - 0x2be0, v1.w());
        SW(a0.w() - 0x2c00, a1.w());
        wait();
        set32(s8, ra.w() + 0x0);
        set32(sp, static_cast<uint32_t>(-0x1));
        for (;;) {  // (0x4b3570) a tie
            t9.lo = LHU(s8.w());
            set32(s8, s8.w() + 0x2);
            set32(at, LW(ra.w() + 0xf80));
            set32(v0, 0x4000u);
            {
                const bool c = t9.lo == v0.lo;
                set32(t8, t9.w() << 5);
                if (c) break;
            }
            ++P.ties;
            set32(t8, t8.w() + at.w());
            set32(v0, LW(ra.w() + 0xf88));
            s7.lo = LBU(t8.w() + 0x1d);
            a0.lo = LHU(t8.w() + 0x14);
            a1.lo = zero.lo | 0xffff;
            s5.lo = LBU(t8.w() + 0x1f);
            set32(s7, s7.w() << 2);
            set32(v1, LW(ra.w() + 0xf8c));
            set32(s7, s7.w() + v0.w());
            set32(s7, LW(s7.w()));
            set32(s4, a0.w() << 4);
            {
                const bool c = a0.lo == a1.lo;
                set32(s4, s4.w() + v1.w());
                if (c) {
                    ++P.skipped;
                    continue;
                }
            }
            if (g_keep != nullptr && g_keep(t9.w(), t8.w(), s7.w(), s4.w())) continue;  // (its colours put in its slot by the host)
            set32(v0, LW(s7.w() + 0x20));
            v1.lo = LHU(s7.w() + 0x3a);
            set32(s0, LW(s7.w() + 0x30));
            set32(v0, t9.w() - v0.w());
            {
                const int64_t p = static_cast<int64_t>(static_cast<int32_t>(v0.w())) * static_cast<int32_t>(v1.w());
                set32(lo, static_cast<uint32_t>(p));
                set32(hi, static_cast<uint32_t>(static_cast<uint64_t>(p) >> 32));
            }
            v0.lo = lo.lo;
            set32(s0, s0.w() + v0.w());
            {
                const bool c = sp.lo == s7.lo;
                set32(a0, 0x10010000u);
                if (!c) {  // a class not the last one's: its vertices to the scratchpad's 0x1000
                    ++P.class_moves;
                    set32(v0, LW(s7.w() + 0x34));
                    a1.lo = zero.lo | 0x100;
                    s6.lo = LHU(s7.w() + 0x38);
                    set32(at, ra.w() + 0x1000);
                    SW(0x1000d480u, at.w());
                    set32(v1, s6.w() + 0x1);
                    SW(0x1000d410u, v0.w());
                    set32(v1, v1.w() >> 1);
                    SW(0x1000d420u, v1.w());
                    SW(0x1000d400u, a1.w());
                    at.lo = LHU(s7.w() + 0x3c);
                    at.lo = at.lo & 0x10;
                    {
                        const bool c2 = at.lo == zero.lo;
                        set32(at, 0x0u);
                        if (!c2) set32(at, LW(s7.w() + 0x4c));
                    }
                    SW(ra.w() + 0xf90, at.w());
                    wait();
                }
            }
            // (0x4b3640) the tie's flag; its matrix (or a blend of two)
            v0.lo = LBU(t8.w() + 0x1e);
            sp.lo = s7.lo + zero.lo;
            at.lo = LHU(t8.w() + 0x18);
            v1.lo = v0.lo & 0xfe;
            {
                const bool c = v0.lo == v1.lo;
                v0.lo = at.lo & 0xff00;
                if (!c) SB(t8.w() + 0x1e, v1.w());
            }
            v1.lo = at.lo & 0xf;
            set32(a1, ra.w() + 0x800);
            {
                const bool c = v0.lo != zero.lo;
                set32(v1, v1.w() << 6);
                if (c) {  // (0x4b3698) a blend
                    ++P.blend;
                    set32(v0, v0.w() >> 4);
                    V(0x4bc00283u, zero);  // ADDw.xyz vf10, vf0, vf0w
                    set32(v1, v1.w() + a1.w());
                    V(0x48a24800u, v0);  // QMTC2 v0 -> vf9
                    LQC(1, v1.w() + 0x10);
                    a0.lo = at.lo & 0xf0;
                    LQC(2, v1.w() + 0x30);
                    set32(a0, a0.w() << 2);
                    V(0x4b09493eu, t1);  // ITOF12.x vf9, vf9
                    LQC(3, v1.w() + 0x0);
                    LQC(4, v1.w() + 0x20);
                    V(0x4a290244u, t1);  // SUBx.w vf9, vf0, vf9x
                    set32(a0, a0.w() + a1.w());
                    LQC(5, a0.w() + 0x10);
                    LQC(6, a0.w() + 0x30);
                    LQC(7, a0.w() + 0x0);
                    LQC(8, a0.w() + 0x20);
                    V(0x4be9085bu, t1);  // MULw.xyzw vf1, vf1, vf9w
                    V(0x4be9109bu, t1);  // MULw.xyzw vf2, vf2, vf9w
                    V(0x4be918dbu, t1);  // MULw.xyzw vf3, vf3, vf9w
                    V(0x4be9211bu, t1);  // MULw.xyzw vf4, vf4, vf9w
                    V(0x4be9295bu, t1);  // MULw.xyzw vf5, vf5, vf9w
                    V(0x4be9319bu, t1);  // MULw.xyzw vf6, vf6, vf9w
                    V(0x4be939dbu, t1);  // MULw.xyzw vf7, vf7, vf9w
                    V(0x4be9421bu, t1);  // MULw.xyzw vf8, vf8, vf9w
                    V(0x4be50e28u, a1);  // ADD.xyzw vf24, vf1, vf5
                    V(0x4be61668u, a2);  // ADD.xyzw vf25, vf2, vf6
                    V(0x4be71ee8u, a3);  // ADD.xyzw vf27, vf3, vf7
                    V(0x4be82728u, t0);  // ADD.xyzw vf28, vf4, vf8
                    V(0x4bd8c06au, t8);  // MUL.xyz vf1, vf24, vf24
                    V(0x4b01083du, at);  // ADDAy.x ACC, vf1, vf1y
                    V(0x4b01504au, at);  // MADDz.x vf1, vf10, vf1z
                    V(0x4a0253beu, v0);  // RSQRT Q, vf10x, vf2x
                    V(0x4a0003bfu, zero);  // WAITQ
                    V(0x4bc0c61cu, zero);  // MULq.xyz vf24, vf24
                    V(0x4bd9c86au, t9);  // MUL.xyz vf1, vf25, vf25
                    V(0x4b01083du, at);  // ADDAy.x ACC, vf1, vf1y
                    V(0x4b01504au, at);  // MADDz.x vf1, vf10, vf1z
                    V(0x4a0253beu, v0);  // RSQRT Q, vf10x, vf2x
                    V(0x4a0003bfu, zero);  // WAITQ
                    V(0x4bc0ce5cu, zero);  // MULq.xyz vf25, vf25
                } else {
                    set32(v1, v1.w() + a1.w());
                    LQC(24, v1.w() + 0x10);
                    LQC(25, v1.w() + 0x30);
                    LQC(27, v1.w() + 0x0);
                    LQC(28, v1.w() + 0x20);
                }
            }
            // (0x4b3740) the tie's directional lights into its frame (vf24..vf26), the translation to vf30
            V(0x4b1b0783u, k1);  // ADDw.x vf30, vf0, vf27w
            set32(at, LW(ra.w() + 0xf84));
            V(0x4a9c0783u, gp);  // ADDw.y vf30, vf0, vf28w
            set32(v0, t9.w() << 6);
            V(0x4a2006c7u, zero);  // SUBw.w vf27, vf0, vf0w
            set32(at, at.w() + v0.w());
            V(0x4a200707u, zero);  // SUBw.w vf28, vf0, vf0w
            LQC(1, at.w() + 0x0);
            LQC(2, at.w() + 0x10);
            LQC(3, at.w() + 0x20);
            V(0x4bc1085bu, at);  // MULw.xyz vf1, vf1, vf1w
            V(0x4bc2109bu, v0);  // MULw.xyz vf2, vf2, vf2w
            V(0x4bc318dbu, v1);  // MULw.xyz vf3, vf3, vf3w
            V(0x4b01012cu, at);  // SUB.x vf4, vf0, vf1
            V(0x4a82016cu, v0);  // SUB.y vf5, vf0, vf2
            V(0x4a4301acu, v1);  // SUB.z vf6, vf0, vf3
            V(0x4b010145u, at);  // SUBy.x vf5, vf0, vf1y
            V(0x4b010186u, at);  // SUBz.x vf6, vf0, vf1z
            V(0x4a820104u, v0);  // SUBx.y vf4, vf0, vf2x
            V(0x4a820186u, v0);  // SUBz.y vf6, vf0, vf2z
            V(0x4a430104u, v1);  // SUBx.z vf4, vf0, vf3x
            V(0x4a430145u, v1);  // SUBy.z vf5, vf0, vf3y
            V(0x4bd821bcu, t8);  // MULAx.xyz ACC, vf4, vf24x
            V(0x4bd828bdu, t8);  // MADDAy.xyz ACC, vf5, vf24y
            V(0x4bd8304au, t8);  // MADDz.xyz vf1, vf6, vf24z
            V(0x4bd921bcu, t9);  // MULAx.xyz ACC, vf4, vf25x
            V(0x4bd928bdu, t9);  // MADDAy.xyz ACC, vf5, vf25y
            V(0x4bd9308au, t9);  // MADDz.xyz vf2, vf6, vf25z
            V(0x4b010600u, at);  // ADDx.x vf24, vf0, vf1x
            V(0x4b010641u, at);  // ADDy.x vf25, vf0, vf1y
            V(0x4b010682u, at);  // ADDz.x vf26, vf0, vf1z
            V(0x4a820600u, v0);  // ADDx.y vf24, vf0, vf2x
            V(0x4a820641u, v0);  // ADDy.y vf25, vf0, vf2y
            V(0x4a820682u, v0);  // ADDz.y vf26, vf0, vf2z
            V(0x4a60062cu, zero);  // SUB.zw vf24, vf0, vf0
            V(0x4a60066cu, zero);  // SUB.zw vf25, vf0, vf0
            V(0x4a6006acu, zero);  // SUB.zw vf26, vf0, vf0
            // the vertex loop's constants; the colours' stream: its first word (ambient, shift) and two colours
            set32(t4, 0x707u);
            set32(t5, 0x0e000e00u);
            set32(t6, 0x47800000u);
            t6 = pextlw(t6, t6);
            t6 = pextlw(t6, t6);
            set32(t7, 0x1u);
            set32(s1, ra.w() + 0x1000);
            set32(s2, ra.w() + 0x2000);
            set32(s3, s6.w() + 0x3);
            set32(s2, s2.w() - 0x10);
            set32(s3, s3.w() >> 2);
            set32(t3, LW(s0.w()));
            set32(s3, s3.w() << 4);
            set32(a0, LW(s0.w() + 0x4));
            set32(s3, s3.w() + s2.w());
            set32(a1, LW(s0.w() + 0x8));
            set32(t2, t3.w() >> 24);
            set32(t3, t3.w() << 8);
            set32(s0, s0.w() + 0xc);
            set32(t3, t3.w() >> 8);
            set32(a2, 0x80000000u);
            t3.lo = t3.lo | a2.lo;
            t3 = ppacw(t3, t3);
            t3 = ppacw(t3, t3);
            a0 = pextlh(zero, a0);
            a1 = pextlh(zero, a1);
            a0 = pext5(a0);
            a1 = pext5(a1);
            a0.lo = a0.lo >> (t2.lo & 63);
            a1.lo = a1.lo >> (t2.lo & 63);
            a0 = pcpyld(a1, a0);
            // (the vertex loops on VU0's own registers: the copy written back)
            S.out();
            sync0();
            a0 = paddub(a0, t3);
            for (;;) {  // (0x4b3880) four vertices into vf1..vf4 / vf9..vf12, micro program 0x58
                v0 = pextlb(zero, a0);
                sync0();
                a0 = pextub(zero, a0);
                sync0();
                a1.lo = LHU(s1.w() + 0x6);
                at = pextlh(zero, v0);
                a2.lo = LHU(s1.w() + 0xe);
                v0 = pextuh(zero, v0);
                a3.lo = LHU(s1.w() + 0x16);
                v1 = pextlh(zero, a0);
                t0.lo = LHU(s1.w() + 0x1e);
                a0 = pextuh(zero, a0);
                at = padduw(at, t6);
                sync0();
                qmtc2<0x48a14800u>(at);  // QMTC2 at -> vf9
                v0 = padduw(v0, t6);
                qmtc2<0x48a25000u>(v0);  // QMTC2 v0 -> vf10
                v1 = padduw(v1, t6);
                qmtc2<0x48a35800u>(v1);  // QMTC2 v1 -> vf11
                a0 = padduw(a0, t6);
                qmtc2<0x48a46000u>(a0);  // QMTC2 a0 -> vf12
                a1 = pextlb(t4, a1);
                a1 = pextlh(t5, a1);
                sync0();
                a1 = psllw(a1, 3);
                sync0();
                t1.lo = LD(a1.w());
                a1.lo = a1.lo >> 32;
                a1.lo = LD(a1.w());
                a2 = pextlb(t4, a2);
                a2 = pextlh(t5, a2);
                sync0();
                a1 = pcpyld(a1, t1);
                sync0();
                qmtc2<0x48a50800u>(a1);  // QMTC2 a1 -> vf1
                a2 = psllw(a2, 3);
                t1.lo = LD(a2.w());
                a2.lo = a2.lo >> 32;
                a2.lo = LD(a2.w());
                a3 = pextlb(t4, a3);
                a3 = pextlh(t5, a3);
                sync0();
                a2 = pcpyld(a2, t1);
                sync0();
                qmtc2<0x48a61000u>(a2);  // QMTC2 a2 -> vf2
                a3 = psllw(a3, 3);
                t1.lo = LD(a3.w());
                a3.lo = a3.lo >> 32;
                a3.lo = LD(a3.w());
                t0 = pextlb(t4, t0);
                t0 = pextlh(t5, t0);
                set32(a0, LW(s0.w()));
                a3 = pcpyld(a3, t1);
                set32(v1, LW(s0.w() + 0x4));
                qmtc2<0x48a71800u>(a3);  // QMTC2 a3 -> vf3
                t0 = psllw(t0, 3);
                t1.lo = LD(t0.w());
                a0 = pextlh(zero, a0);
                t0.lo = t0.lo >> 32;
                set32(s0, s0.w() + 0x8);
                t0.lo = LD(t0.w());
                v1 = pextlh(zero, v1);
                set32(s1, s1.w() + 0x20);
                set32(s2, s2.w() + 0x10);
                t0 = pcpyld(t0, t1);
                sync0();
                qmtc2<0x48a82000u>(t0);  // QMTC2 t0 -> vf4
                a0 = pext5(a0);
                P.vertices += 4;
                const bool first = t7.lo != zero.lo;
                eer::vcallms_(0x58);
                if (first) {  // (0x4b3b40) the first turn: nothing to take yet
                    set32(s2, s2.w() - 0x10);
                    v1 = pext5(v1);
                    a0.lo = a0.lo >> (t2.lo & 63);
                    v1.lo = v1.lo >> (t2.lo & 63);
                    a0 = pcpyld(v1, a0);
                    a0 = paddub(a0, t3);
                    set32(t7, 0x0u);
                } else {
                    qmfc2<0x48252800u>(a1);  // QMFC2 a1 <- vf5
                    v1 = pext5(v1);
                    qmfc2<0x48263000u>(a2);  // QMFC2 a2 <- vf6
                    a0.lo = a0.lo >> (t2.lo & 63);
                    v1.lo = v1.lo >> (t2.lo & 63);
                    qmfc2<0x48273800u>(a3);  // QMFC2 a3 <- vf7
                    a0 = pcpyld(v1, a0);
                    qmfc2<0x48284000u>(t0);  // QMFC2 t0 <- vf8
                    a1 = ppach(a2, a1);
                    a0 = paddub(a0, t3);
                    sync0();
                    a3 = ppach(t0, a3);
                    a1 = ppacb(a3, a1);
                    sync0();
                    const bool c = s2.lo == s3.lo;
                    SQ(s2.w(), a1);
                    if (c) break;
                }
                // (0x4b39e0) four vertices into vf5..vf8 / vf13..vf16, micro program 0x84
                v0 = pextlb(zero, a0);
                sync0();
                a0 = pextub(zero, a0);
                sync0();
                a1.lo = LHU(s1.w() + 0x6);
                at = pextlh(zero, v0);
                a2.lo = LHU(s1.w() + 0xe);
                v0 = pextuh(zero, v0);
                a3.lo = LHU(s1.w() + 0x16);
                v1 = pextlh(zero, a0);
                t0.lo = LHU(s1.w() + 0x1e);
                a0 = pextuh(zero, a0);
                at = padduw(at, t6);
                sync0();
                qmtc2<0x48a16800u>(at);  // QMTC2 at -> vf13
                v0 = padduw(v0, t6);
                qmtc2<0x48a27000u>(v0);  // QMTC2 v0 -> vf14
                v1 = padduw(v1, t6);
                qmtc2<0x48a37800u>(v1);  // QMTC2 v1 -> vf15
                a0 = padduw(a0, t6);
                qmtc2<0x48a48000u>(a0);  // QMTC2 a0 -> vf16
                a1 = pextlb(t4, a1);
                a1 = pextlh(t5, a1);
                sync0();
                a1 = psllw(a1, 3);
                sync0();
                t1.lo = LD(a1.w());
                a1.lo = a1.lo >> 32;
                a1.lo = LD(a1.w());
                a2 = pextlb(t4, a2);
                a2 = pextlh(t5, a2);
                sync0();
                a1 = pcpyld(a1, t1);
                sync0();
                qmtc2<0x48a52800u>(a1);  // QMTC2 a1 -> vf5
                a2 = psllw(a2, 3);
                t1.lo = LD(a2.w());
                a2.lo = a2.lo >> 32;
                a2.lo = LD(a2.w());
                a3 = pextlb(t4, a3);
                a3 = pextlh(t5, a3);
                sync0();
                a2 = pcpyld(a2, t1);
                sync0();
                qmtc2<0x48a63000u>(a2);  // QMTC2 a2 -> vf6
                a3 = psllw(a3, 3);
                t1.lo = LD(a3.w());
                a3.lo = a3.lo >> 32;
                a3.lo = LD(a3.w());
                t0 = pextlb(t4, t0);
                t0 = pextlh(t5, t0);
                set32(a0, LW(s0.w()));
                a3 = pcpyld(a3, t1);
                set32(v1, LW(s0.w() + 0x4));
                qmtc2<0x48a73800u>(a3);  // QMTC2 a3 -> vf7
                t0 = psllw(t0, 3);
                t1.lo = LD(t0.w());
                a0 = pextlh(zero, a0);
                t0.lo = t0.lo >> 32;
                set32(s0, s0.w() + 0x8);
                t0.lo = LD(t0.w());
                v1 = pextlh(zero, v1);
                set32(s1, s1.w() + 0x20);
                set32(s2, s2.w() + 0x10);
                t0 = pcpyld(t0, t1);
                sync0();
                qmtc2<0x48a84000u>(t0);  // QMTC2 t0 -> vf8
                a0 = pext5(a0);
                P.vertices += 4;
                eer::vcallms_(0x84);
                v1 = pext5(v1);
                qmfc2<0x48250800u>(a1);  // QMFC2 a1 <- vf1
                a0.lo = a0.lo >> (t2.lo & 63);
                qmfc2<0x48261000u>(a2);  // QMFC2 a2 <- vf2
                v1.lo = v1.lo >> (t2.lo & 63);
                qmfc2<0x48271800u>(a3);  // QMFC2 a3 <- vf3
                a0 = pcpyld(v1, a0);
                qmfc2<0x48282000u>(t0);  // QMFC2 t0 <- vf4
                a1 = ppach(a2, a1);
                a0 = paddub(a0, t3);
                sync0();
                a3 = ppach(t0, a3);
                a1 = ppacb(a3, a1);
                sync0();
                const bool c = s2.lo != s3.lo;
                SQ(s2.w(), a1);
                if (!c) break;
            }
            // (0x4b3b68) the point lights: +0x1a's nibbles
            t1.lo = LHU(t8.w() + 0x1a);
            at.lo = zero.lo | 0xffff;
            set32(at, zero.w() + at.w());
            if (at.lo != t1.lo) {
                ++P.lit;
                V(0x4bc00643u, zero);  // ADDw.xyz vf25, vf0, vf0w
                set32(v1, 0x3a800000u);
                V(0x48a3c000u, v1);  // QMTC2 v1 -> vf24
                set32(v0, 0x43000000u);
                v0 = pextlw(v0, v0);
                set32(at, LW(ra.w() + 0xf84));
                set32(v1, t9.w() << 6);
                t7.lo = zero.lo | 0xff;
                v0 = pextlw(v0, v0);
                set32(at, at.w() + v1.w());
                LQC(31, at.w() + 0x30);
                V(0x48a27800u, v0);  // QMTC2 v0 -> vf15
                s2.lo = zero.lo | 0x3;
                LQC(21, at.w() + 0x0);
                LQC(22, at.w() + 0x10);
                t7 = pcpyh(t7);
                LQC(23, at.w() + 0x20);
                V(0x4a38ffd8u, t8);  // MULx.w vf31, vf31, vf24x
                V(0x4bdfaf1bu, ra);  // MULw.xyz vf28, vf21, vf31w
                V(0x4bdfb75bu, ra);  // MULw.xyz vf29, vf22, vf31w
                V(0x4bdfbf9bu, ra);  // MULw.xyz vf30, vf23, vf31w
                V(0x4bd5ad5bu, s5);  // MULw.xyz vf21, vf21, vf21w
                V(0x4bd6b59bu, s6);  // MULw.xyz vf22, vf22, vf22w
                V(0x4bd7bddbu, s7);  // MULw.xyz vf23, vf23, vf23w
                for (;;) {  // (0x4b3be4) a light
                    a0.lo = t1.lo & 0xf;
                    at.lo = zero.lo | 0xf;
                    {
                        const bool c = a0.lo == at.lo;
                        set32(t1, static_cast<uint32_t>(static_cast<int32_t>(t1.w()) >> 4));
                        if (c) break;
                    }
                    ++P.lights;
                    set32(at, ra.w() + 0xc00);
                    set32(a0, a0.w() << 5);
                    set32(t3, at.w() + a0.w());
                    LQC(26, t3.w() + 0x10);
                    V(0x4a20d6abu, zero);  // MAX.w vf26, vf26, vf0
                    LQC(1, t8.w() + 0x0);
                    LQC(27, t3.w() + 0x0);
                    V(0x4bcfdeeau, t7);  // MUL.xyz vf27, vf27, vf15
                    set32(s1, ra.w() + 0x1000);
                    V(0x4bda08ecu, k0);  // SUB.xyz vf3, vf1, vf26
                    V(0x4a3a0928u, k0);  // ADD.w vf4, vf1, vf26
                    V(0x4bfa03bcu, k0);  // DIV Q, vf0w, vf26w
                    V(0x4bc318eau, v1);  // MUL.xyz vf3, vf3, vf3
                    V(0x4a24212au, a0);  // MUL.w vf4, vf4, vf4
                    s6.lo = LHU(s7.w() + 0x38);
                    V(0x4a83183cu, v1);  // ADDAx.y ACC, vf3, vf3x
                    set32(s3, ra.w() + 0x2000);
                    V(0x4a83c8beu, v1);  // MADDAz.y ACC, vf25, vf3z
                    V(0x4a84c8cfu, a0);  // MSUBw.y vf3, vf25, vf4w
                    V(0x48221800u, v0);  // QMFC2 v0 <- vf3
                    if (neg(v0)) {  // the light reaches the tie: its first three vertices set up, then a vertex a turn by 0xb0
                        V(0x4be00058u, zero);  // MULx.xyzw vf1, vf0, vf0x
                        set32(at, s6.w() << 2);
                        V(0x4be0dedcu, zero);  // MULq.xyzw vf27, vf27
                        set32(t6, s3.w() + at.w());
                        V(0x4a200e20u, zero);  // ADDq.w vf24, vf1
                        at.lo = LD(s1.w());
                        set32(s1, s1.w() + 0x8);
                        v0.lo = at.lo >> 48;
                        v0 = pextlb(t4, v0);
                        at = pextlh(at, zero);
                        v0 = pextlh(t5, v0);
                        v0 = psllw(v0, 3);
                        t0.lo = LD(v0.w());
                        v0.lo = v0.lo >> 32;
                        v0.lo = LD(v0.w());
                        v0 = pcpyld(v0, t0);
                        V(0x48a23000u, v0);  // QMTC2 v0 -> vf6
                        at = psraw(at, 16);
                        V(0x48a12800u, at);  // QMTC2 at -> vf5
                        V(0x4bc5293cu, a1);  // ITOF0.xyz vf5, vf5
                        V(0x4b86319au, a2);  // MULz.xy vf6, vf6, vf6z
                        V(0x4be5e1bcu, a1);  // MULAx.xyzw ACC, vf28, vf5x
                        V(0x4be5e8bdu, a1);  // MADDAy.xyzw ACC, vf29, vf5y
                        V(0x4be5f0beu, a1);  // MADDAz.xyzw ACC, vf30, vf5z
                        V(0x4be0f90bu, zero);  // MADDw.xyzw vf4, vf31, vf0w
                        V(0x4be689bcu, a2);  // MULAx.xyzw ACC, vf17, vf6x
                        V(0x4be690bdu, a2);  // MADDAy.xyzw ACC, vf18, vf6y
                        V(0x4be6988bu, a2);  // MADDw.xyzw vf2, vf19, vf6w
                        V(0x4bc4d16cu, a0);  // SUB.xyz vf5, vf26, vf4
                        V(0x4bc5292au, a1);  // MUL.xyz vf4, vf5, vf5
                        V(0x4b04203du, a0);  // ADDAy.x ACC, vf4, vf4y
                        V(0x4b04c90au, a0);  // MADDz.x vf4, vf25, vf4z
                        V(0x4a04cbbeu, a0);  // RSQRT Q, vf25x, vf4x
                        at.lo = LD(s1.w());
                        set32(s1, s1.w() + 0x8);
                        v0.lo = at.lo >> 48;
                        v0 = pextlb(t4, v0);
                        v0 = pextlh(t5, v0);
                        v0 = psllw(v0, 3);
                        t0.lo = LD(v0.w());
                        v0.lo = v0.lo >> 32;
                        v0.lo = LD(v0.w());
                        v0 = pcpyld(v0, t0);
                        at = pextlh(at, zero);
                        at = psraw(at, 16);
                        V(0x48a26000u, v0);  // QMTC2 v0 -> vf12
                        V(0x48a13800u, at);  // QMTC2 at -> vf7
                        V(0x4bc7393cu, a3);  // ITOF0.xyz vf7, vf7
                        V(0x4b8c631au, t4);  // MULz.xy vf12, vf12, vf12z
                        V(0x4be7e1bcu, a3);  // MULAx.xyzw ACC, vf28, vf7x
                        V(0x4be7e8bdu, a3);  // MADDAy.xyzw ACC, vf29, vf7y
                        V(0x4be7f0beu, a3);  // MADDAz.xyzw ACC, vf30, vf7z
                        V(0x4be0f8cbu, zero);  // MADDw.xyzw vf3, vf31, vf0w
                        V(0x4b00211cu, zero);  // MULq.x vf4, vf4
                        V(0x4be0295cu, zero);  // MULq.xyzw vf5, vf5
                        V(0x4a24d104u, a0);  // SUBx.w vf4, vf26, vf4x
                        V(0x4bc4da1bu, a0);  // MULw.xyz vf8, vf27, vf4w
                        V(0x4a24c19bu, a0);  // MULw.w vf6, vf24, vf4w
                        V(0x4bc2296au, v0);  // MUL.xyz vf5, vf5, vf2
                        V(0x4b05283du, a1);  // ADDAy.x ACC, vf5, vf5y
                        V(0x4b05c94au, a1);  // MADDz.x vf5, vf25, vf5z
                        V(0x4b062ac3u, a2);  // ADDw.x vf11, vf5, vf6w
                        V(0x4beca9bcu, t4);  // MULAx.xyzw ACC, vf21, vf12x
                        V(0x4becb0bdu, t4);  // MADDAy.xyzw ACC, vf22, vf12y
                        V(0x4becb90bu, t4);  // MADDw.xyzw vf4, vf23, vf12w
                        V(0x4bc3d2acu, v1);  // SUB.xyz vf10, vf26, vf3
                        V(0x4bca526au, t2);  // MUL.xyz vf9, vf10, vf10
                        at.lo = LD(s1.w());
                        set32(s1, s1.w() + 0x8);
                        v0.lo = at.lo >> 48;
                        v0 = pextlb(t4, v0);
                        v0 = pextlh(t5, v0);
                        v0 = psllw(v0, 3);
                        t0.lo = LD(v0.w());
                        v0.lo = v0.lo >> 32;
                        v0.lo = LD(v0.w());
                        v0 = pcpyld(v0, t0);
                        at = pextlh(at, zero);
                        at = psraw(at, 16);
                        V(0x4b09483du, t1);  // ADDAy.x ACC, vf9, vf9y
                        V(0x4b09ca4au, t1);  // MADDz.x vf9, vf25, vf9z
                        S.out();
                        for (;;) {  // (0x4b3dc0) a vertex: micro program 0xb0, its colour added
                            v1.lo = LD(s1.w());
                            qmtc2<0x48a23000u>(v0);  // QMTC2 v0 -> vf6
                            set32(s1, s1.w() + 0x8);
                            qmtc2<0x48a12800u>(at);  // QMTC2 at -> vf5
                            v0.lo = v1.lo >> 48;
                            ++P.light_vertices;
                            eer::vcallms_(0xb0);
                            v0 = pextlb(t4, v0);
                            sync0();
                            v0 = pextlh(t5, v0);
                            sync0();
                            v0 = psllw(v0, 3);
                            t0.lo = LD(v0.w());
                            v0.lo = v0.lo >> 32;
                            v0.lo = LD(v0.w());
                            at = pextlh(v1, zero);
                            v0 = pcpyld(v0, t0);
                            sync0();
                            at = psraw(at, 16);
                            set32(a0, LW(s3.w()));
                            a0 = pextlb(zero, a0);
                            sync0();
                            set32(a1, s3.w() + 0x0);
                            set32(s3, s3.w() + 0x4);
                            qmfc2<0x48230800u>(v1);  // QMFC2 v1 <- vf1
                            v1 = pmaxh(v1, zero);
                            sync0();
                            v1 = ppach(zero, v1);
                            sync0();
                            v1 = paddh(v1, a0);
                            sync0();
                            v1 = pminh(v1, t7);
                            sync0();
                            v1 = ppacb(zero, v1);
                            sync0();
                            const bool c = s3.lo != t6.lo;
                            SW(a1.w(), v1.w());
                            if (!c) break;
                        }
                    }
                    // (0x4b3e80)
                    const bool c = static_cast<int64_t>(s2.lo) > 0;
                    set32(s2, s2.w() - 0x1);
                    if (!c) break;
                }
            }
            // (0x4b3e88) the class's chunks: the shared vertices' colours, each chunk back to RAM
            S.out();
            set32(v1, LW(ra.w() + 0xf90));
            set32(s5, s5.w() << 1);
            set32(at, LW(s7.w() + 0x34));
            set32(s5, s5.w() + s7.w());
            {
                const bool c = v1.lo == zero.lo;
                s5.lo = LHU(s5.w() + 0x2a);
                if (!c) {
                    ++P.f90;
                    a0.lo = LBU(t8.w() + 0x1e);
                    a0.lo = a0.lo & 0x2;
                    const bool c2 = a0.lo == zero.lo;
                    SW(ra.w() + 0x27fc, v1.w());
                    if (!c2) {
                        ++P.f90_bytes;
                        a0.lo = LBU(t8.w() + 0x0);
                        a1.lo = LBU(t8.w() + 0x4);
                        a2.lo = LBU(t8.w() + 0x8);
                        set32(a0, a0.w() << 2);
                        SB(ra.w() + 0x27fc, a0.w());
                        set32(a1, a1.w() << 2);
                        SB(ra.w() + 0x27fd, a1.w());
                        set32(a2, a2.w() << 2);
                        SB(ra.w() + 0x27fe, a2.w());
                    }
                }
            }
            // (0x4b3ed8)
            set32(t5, ra.w() + 0x3000);
            set32(t6, ra.w() + 0x2800);
            set32(s5, s5.w() + at.w());
            set32(s0, ra.w() + 0xfe0);
            at = LQ(s5.w());
            v0 = LQ(s5.w() + 0x10);
            SQ(s0.w(), at);
            SQ(s0.w() + 0x10, v0);
            set32(s5, s5.w() + 0x20);
            for (;;) {  // (0x4b3f00) a chunk
                at.lo = LBU(s0.w());
                set32(s0, s0.w() + 0x1);
                set32(a0, 0x10010000u);
                a1.lo = zero.lo | 0x100;
                {
                    const bool c = at.lo == zero.lo;
                    set32(t5, ra.w() + 0x3000);
                    if (c) break;
                }
                ++P.chunks;
                SW(0x1000d480u, t5.w());
                SW(0x1000d410u, s5.w());
                SW(0x1000d420u, at.w());
                SW(0x1000d400u, a1.w());
                set32(at, at.w() << 4);
                set32(s5, s5.w() + at.w());
                wait();
                t7 = LQ(t5.w());
                set32(at, t5.w() + 0x10);
                set32(v1, ra.w() + 0x2800);
                v0.lo = t7.lo & 0xffff;
                {
                    const bool c = v0.lo == zero.lo;
                    set32(v0, v0.w() + at.w());
                    if (!c) {
                        for (;;) {  // (0x4b3f58) copies, two a turn
                            a0.lo = LHU(at.w());
                            set32(a2, at.w() + 0x4);
                            const bool c2 = a2.lo == v0.lo;
                            a1.lo = LHU(at.w() + 0x4);
                            if (c2) {  // (0x4b3fa0) the last one
                                ++P.tail_copy;
                                a2.lo = LHU(at.w() + 0x2);
                                set32(a0, a0.w() + ra.w());
                                set32(a0, LW(a0.w() + 0x2000));
                                set32(a2, a2.w() + v1.w());
                                SW(a2.w(), a0.w());
                                set32(at, at.w() + 0x4);
                                break;
                            }
                            a2.lo = LHU(at.w() + 0x2);
                            set32(a0, a0.w() + ra.w());
                            a3.lo = LHU(at.w() + 0x6);
                            set32(a1, a1.w() + ra.w());
                            set32(a0, LW(a0.w() + 0x2000));
                            set32(a2, a2.w() + v1.w());
                            set32(a1, LW(a1.w() + 0x2000));
                            set32(a3, a3.w() + v1.w());
                            SW(a2.w(), a0.w());
                            set32(at, at.w() + 0x8);
                            const bool c3 = at.lo != v0.lo;
                            SW(a3.w(), a1.w());
                            if (!c3) break;
                        }
                    }
                }
                // (0x4b3fb8) the averages of two
                set32(v0, t7.w() >> 16);
                {
                    const bool c = v0.lo == zero.lo;
                    set32(v0, v0.w() + at.w());
                    if (!c) {
                        for (;;) {  // (0x4b3fc8)
                            set32(a0, LW(at.w()));
                            set32(t2, at.w() + 0x4);
                            set32(a3, LW(at.w() + 0x4));
                            set32(at, at.w() + 0x8);
                            set32(a1, a0.w() >> 21);
                            set32(a2, a0.w() >> 12);
                            a1.lo = a1.lo & 0x7fc;
                            a2.lo = a2.lo & 0x7fc;
                            set32(a1, a1.w() + ra.w());
                            set32(a2, a2.w() + ra.w());
                            set32(t0, a3.w() >> 21);
                            set32(t1, a3.w() >> 12);
                            t0.lo = t0.lo & 0x7fc;
                            t1.lo = t1.lo & 0x7fc;
                            set32(a1, LW(a1.w() + 0x2000));
                            set32(t0, t0.w() + ra.w());
                            set32(a2, LW(a2.w() + 0x2000));
                            set32(t1, t1.w() + ra.w());
                            set32(t0, LW(t0.w() + 0x2000));
                            a1 = pextlb(zero, a1);
                            set32(t1, LW(t1.w() + 0x2000));
                            a2 = pextlb(zero, a2);
                            a1 = paddh(a1, a2);
                            sync0();
                            a1 = psrlh(a1, 1);
                            sync0();
                            const bool c2 = t2.lo == v0.lo;
                            a1 = ppacb(zero, a1);
                            if (c2) {  // (0x4b4088) the last one
                                ++P.tail_pairs;
                                a0.lo = a0.lo & 0x3ffc;
                                set32(a0, a0.w() + v1.w());
                                SW(a0.w(), a1.w());
                                set32(at, at.w() - 0x4);
                                break;
                            }
                            t0 = pextlb(zero, t0);
                            sync0();
                            t1 = pextlb(zero, t1);
                            sync0();
                            t0 = paddh(t0, t1);
                            sync0();
                            t0 = psrlh(t0, 1);
                            sync0();
                            t0 = ppacb(zero, t0);
                            sync0();
                            a0.lo = a0.lo & 0x3ffc;
                            a3.lo = a3.lo & 0x3ffc;
                            set32(a0, a0.w() + v1.w());
                            set32(a3, a3.w() + v1.w());
                            SW(a0.w(), a1.w());
                            const bool c3 = at.lo != v0.lo;
                            SW(a3.w(), t0.w());
                            if (!c3) break;
                        }
                    }
                }
                // (0x4b4098) one by three, the other once, by four
                v0.lo = t7.lo >> 32;
                v0.lo = v0.lo & 0xffff;
                {
                    const bool c = v0.lo == zero.lo;
                    set32(v0, v0.w() + at.w());
                    if (!c) {
                        for (;;) {  // (0x4b40a8)
                            set32(a0, LW(at.w()));
                            set32(t2, at.w() + 0x4);
                            set32(a3, LW(at.w() + 0x4));
                            set32(at, at.w() + 0x8);
                            set32(a1, a0.w() >> 12);
                            set32(a2, a0.w() >> 21);
                            a1.lo = a1.lo & 0x7fc;
                            a2.lo = a2.lo & 0x7fc;
                            set32(a1, a1.w() + ra.w());
                            set32(a2, a2.w() + ra.w());
                            set32(t0, a3.w() >> 12);
                            set32(t1, a3.w() >> 21);
                            t0.lo = t0.lo & 0x7fc;
                            t1.lo = t1.lo & 0x7fc;
                            set32(a1, LW(a1.w() + 0x2000));
                            set32(t0, t0.w() + ra.w());
                            set32(a2, LW(a2.w() + 0x2000));
                            set32(t1, t1.w() + ra.w());
                            set32(t0, LW(t0.w() + 0x2000));
                            a1 = pextlb(zero, a1);
                            set32(t1, LW(t1.w() + 0x2000));
                            a2 = pextlb(zero, a2);
                            a2 = paddh(a2, a1);
                            sync0();
                            a2 = paddh(a2, a1);
                            sync0();
                            a2 = paddh(a2, a1);
                            sync0();
                            a1 = psrlh(a2, 2);
                            sync0();
                            const bool c2 = t2.lo == v0.lo;
                            a1 = ppacb(zero, a1);
                            if (c2) {  // (0x4b4188) the last one
                                ++P.tail_quads;
                                a0.lo = a0.lo & 0x3ffc;
                                set32(a0, a0.w() + v1.w());
                                SW(a0.w(), a1.w());
                                set32(at, at.w() - 0x4);
                                break;
                            }
                            t0 = pextlb(zero, t0);
                            sync0();
                            t1 = pextlb(zero, t1);
                            sync0();
                            t1 = paddh(t1, t0);
                            sync0();
                            t1 = paddh(t1, t0);
                            sync0();
                            t1 = paddh(t1, t0);
                            sync0();
                            t0 = psrlh(t1, 2);
                            sync0();
                            t0 = ppacb(zero, t0);
                            sync0();
                            a0.lo = a0.lo & 0x3ffc;
                            a3.lo = a3.lo & 0x3ffc;
                            set32(a0, a0.w() + v1.w());
                            set32(a3, a3.w() + v1.w());
                            SW(a0.w(), a1.w());
                            const bool c3 = at.lo != v0.lo;
                            SW(a3.w(), t0.w());
                            if (!c3) break;
                        }
                    }
                }
                // (0x4b4198) one twice and two others, by four
                v0.lo = t7.lo >> 48;
                {
                    const bool c = v0.lo == zero.lo;
                    set32(v0, v0.w() + at.w());
                    if (!c) {
                        for (;;) {  // (0x4b41a8)
                            a1.lo = LHU(at.w());
                            set32(t4, at.w() + 0x8);
                            a2.lo = LHU(at.w() + 0x2);
                            a3.lo = LHU(at.w() + 0x4);
                            set32(a1, a1.w() + ra.w());
                            a0.lo = LHU(at.w() + 0x6);
                            set32(a2, a2.w() + ra.w());
                            t1.lo = LHU(t4.w());
                            set32(a3, a3.w() + ra.w());
                            t2.lo = LHU(t4.w() + 0x2);
                            set32(at, at.w() + 0x10);
                            t3.lo = LHU(t4.w() + 0x4);
                            set32(t1, t1.w() + ra.w());
                            t0.lo = LHU(t4.w() + 0x6);
                            set32(t2, t2.w() + ra.w());
                            set32(a1, LW(a1.w() + 0x2000));
                            set32(t3, t3.w() + ra.w());
                            set32(a2, LW(a2.w() + 0x2000));
                            set32(a0, a0.w() + v1.w());
                            set32(a3, LW(a3.w() + 0x2000));
                            a1 = pextlb(zero, a1);
                            const bool c2 = t4.lo == v0.lo;
                            a2 = pextlb(zero, a2);
                            if (c2) {  // (0x4b4290) the last one
                                ++P.tail_triples;
                                a3 = pextlb(zero, a3);
                                sync0();
                                a1 = paddh(a1, a1);
                                sync0();
                                a1 = paddh(a1, a2);
                                sync0();
                                a1 = paddh(a1, a3);
                                sync0();
                                a1 = psrlh(a1, 2);
                                sync0();
                                a1 = ppacb(zero, a1);
                                sync0();
                                SW(a0.w(), a1.w());
                                set32(at, at.w() - 0x8);
                                break;
                            }
                            set32(t1, LW(t1.w() + 0x2000));
                            a3 = pextlb(zero, a3);
                            set32(t2, LW(t2.w() + 0x2000));
                            a1 = paddh(a1, a1);
                            set32(t3, LW(t3.w() + 0x2000));
                            a1 = paddh(a1, a2);
                            a1 = paddh(a1, a3);
                            sync0();
                            a1 = psrlh(a1, 2);
                            sync0();
                            a1 = ppacb(zero, a1);
                            sync0();
                            t1 = pextlb(zero, t1);
                            sync0();
                            t2 = pextlb(zero, t2);
                            sync0();
                            t3 = pextlb(zero, t3);
                            sync0();
                            t1 = paddh(t1, t1);
                            sync0();
                            t1 = paddh(t1, t2);
                            sync0();
                            t1 = paddh(t1, t3);
                            sync0();
                            t1 = psrlh(t1, 2);
                            sync0();
                            t1 = ppacb(zero, t1);
                            sync0();
                            SW(a0.w(), a1.w());
                            set32(t0, t0.w() + v1.w());
                            const bool c3 = at.lo != v0.lo;
                            SW(t0.w(), t1.w());
                            if (!c3) break;
                        }
                    }
                }
                // (0x4b42c8) four others, by four
                t7 = pcpyud(t7, zero);
                sync0();
                v0.lo = t7.lo & 0xffff;
                {
                    const bool c = v0.lo == zero.lo;
                    set32(v0, v0.w() + at.w());
                    if (!c) {
                        for (;;) {  // (0x4b42e0)
                            set32(a1, LW(at.w()));
                            t0.lo = LHU(at.w() + 0x4);
                            a0.lo = LHU(at.w() + 0x6);
                            set32(a2, a1.w() >> 9);
                            set32(a3, a1.w() >> 18);
                            a1.lo = a1.lo & 0x7fc;
                            a2.lo = a2.lo & 0x7fc;
                            a3.lo = a3.lo & 0x7fc;
                            set32(a1, a1.w() + ra.w());
                            set32(a2, a2.w() + ra.w());
                            set32(a1, LW(a1.w() + 0x2000));
                            set32(a3, a3.w() + ra.w());
                            set32(a2, LW(a2.w() + 0x2000));
                            set32(t0, t0.w() + ra.w());
                            set32(a3, LW(a3.w() + 0x2000));
                            a1 = pextlb(zero, a1);
                            set32(t0, LW(t0.w() + 0x2000));
                            a2 = pextlb(zero, a2);
                            a3 = pextlb(zero, a3);
                            sync0();
                            t0 = pextlb(zero, t0);
                            sync0();
                            a1 = paddh(a1, a2);
                            sync0();
                            a1 = paddh(a1, a3);
                            sync0();
                            a1 = paddh(a1, t0);
                            sync0();
                            a1 = psrlh(a1, 2);
                            sync0();
                            a1 = ppacb(zero, a1);
                            sync0();
                            set32(a0, a0.w() + v1.w());
                            set32(at, at.w() + 0x8);
                            const bool c2 = at.lo != v0.lo;
                            SW(a0.w(), a1.w());
                            if (!c2) break;
                        }
                    }
                }
                // (0x4b4378) zeroed
                set32(v0, t7.w() >> 16);
                {
                    const bool c = v0.lo == zero.lo;
                    set32(v0, v0.w() + at.w());
                    if (!c) {
                        for (;;) {  // (0x4b4388)
                            a0.lo = LHU(at.w());
                            set32(a2, at.w() + 0x2);
                            a1.lo = LHU(at.w() + 0x2);
                            set32(at, at.w() + 0x4);
                            const bool c2 = a2.lo == v0.lo;
                            set32(a0, a0.w() + v1.w());
                            if (c2) {  // (0x4b43b8) the last one
                                ++P.tail_zero;
                                SW(a0.w(), zero.w());
                                set32(at, at.w() - 0x2);
                                break;
                            }
                            set32(a1, a1.w() + v1.w());
                            SW(a0.w(), zero.w());
                            const bool c3 = at.lo != v0.lo;
                            SW(a1.w(), zero.w());
                            if (!c3) break;
                        }
                    }
                }
                // (0x4b43c0) the chunk's colours back to RAM (fromSPR, waited on)
                set32(a0, 0x10010000u);
                a1.lo = zero.lo | 0x100;
                v0.lo = LHU(t5.w() + 0xc);
                SW(0x1000d080u, v1.w());
                SW(0x1000d010u, s4.w());
                SW(0x1000d020u, v0.w());
                SW(0x1000d000u, a1.w());
                set32(v0, v0.w() << 4);
                do {  // (0x4b43e8)
                    set32(at, LW(a0.w() - 0x3000));
                    at.lo = at.lo & 0x100;
                } while (at.lo != zero.lo);
                set32(s4, s4.w() + v0.w());
            }
        }
    }
    // (0x4b4418) the caller's registers back from their upper halves
    S.out();
    ra = pcpyud(ra, zero); s8 = pcpyud(s8, zero); sp = pcpyud(sp, zero); s7 = pcpyud(s7, zero); s6 = pcpyud(s6, zero);
    s5 = pcpyud(s5, zero); s4 = pcpyud(s4, zero); s3 = pcpyud(s3, zero); s2 = pcpyud(s2, zero); s1 = pcpyud(s1, zero);
    s0 = pcpyud(s0, zero);
    (void)k0; (void)k1; (void)gp; (void)hi;
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3;
    g_xr[12] = t4; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[16] = s0; g_xr[17] = s1; g_xr[18] = s2; g_xr[19] = s3; g_xr[20] = s4;
    g_xr[21] = s5; g_xr[22] = s6; g_xr[23] = s7; g_xr[24] = t8; g_xr[25] = t9; g_xr[29] = sp; g_xr[30] = s8; g_xr[31] = ra;
    return eer::TrRet{v0.lo, f0};
}

}  // namespace

eer::TrRet run(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0) {
    return body(a0, a1, a2, a3, t0, t1, t2, t3, f0);
}

}  // namespace rac3::tie_light_hand
