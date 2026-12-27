// The tfrag pass 0x4adbc0 and its cull 0x4adc98 ported by hand (M29a, docs/performance.md "M29a"; see world_cull.h). The cull is
// hand-written VU0 code in the game (rac1's world_tfrag_cull, native/1.0 src/game/ovl/world_cull_tfrag.cpp, whose organisation this
// follows); RAC3's is its own routine and is ported from RAC3's listing, as the shrub cull (world_shrub_hand.cpp): its control
// flow, the EE's registers as 128-bit values as it leaves them, its memory accesses in its order, every VU0 operation in its order.
// The per-tfrag loop runs VU0's registers on SIMD locals (vu0s.h); the clip test on the copy of VU0's registers by the instruction
// words (vu0l_ops.h).
//
// What the cull does (level 1's addresses, every one through the level's map). The tfrags (*(0x1e0f14) of them, 0x40 bytes each
// from *(0x1e0f10)) come into the scratchpad 32 at a time (0x1000 / 0x1800, double buffered, the next batch's transfer started
// while one is tested). A tfrag is tested by its bounding sphere (as the shrubs' bounds): one whose visibility byte (+0x3a) and
// its group's (0x3b00 + its +0x3b) have no bit in common is dropped; one outside is dropped; one on a frustum plane gets the clip
// test (its eight corners, from +0x38, by the clip matrix vf18..21: all outside one plane, dropped; else queued for clipping, 0x3d00,
// and, near enough, on the morph lists); one inside is put on the relight list (0x3000, ended by 0xffff), on the morph lists
// (0x3400 / 0x3780: its LOD data's addresses, when its depth is within its +0x3e) and its packet made by its LOD (its depth against
// the three distances 0x1e0f30: 4 quadwords for LOD 0 with the morph's, 3 for the others). Then the program's end; the morph lists
// sent to 0x23bd80; the clipped tfrags' program (0x107120), each tfrag's LOD 0 packet. The packet buffer is the scratchpad's 0x0000,
// double buffered by 0x800 (its flush at three quarters, 0x700 of the half), sent to the frame packet (*(0x1e10e8)) by fromSPR.
//
// Host code: the level-1 addresses below are the level map's names (src/game/level_map.h), no address is declared here.
#include <perf/world_cull.h>

#include <game/common.h>
#include <game/dispatch.h>
#include <game/lib/libkernel.h>
#include <game/level_map.h>
#include <perf/vu0l_ops.h>
#include <perf/vu0s.h>
#include <native/world_check.h>
#include <native/world_draw.h>
#include <perf/world_hand.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac3::world_hand {

const uint32_t kTfragAddrs[] = {0x001d9ec0u, 0x001d9ed0u, 0x001d9ee0u, 0x001d9ef0u, 0x001da320u, 0x001da330u, 0x001da340u, 0x001da350u,
                                0x001daac0u, 0x001e0f10u, 0x001e0f14u, 0x001e0f30u, 0x001e0f3cu, 0x001e0f40u, 0x001e10e8u, 0x001e2900u,
                                0x001e2910u, 0x001e2920u, 0x001e2940u, 0x001e2a00u, 0x001e2a10u, 0x001e2a20u, 0x001e2a30u, 0x001e2a40u,
                                0x001e7600u, 0x001e76a0u, 0x001e76b0u, 0x001e77e0u, 0x001e77f0u, 0x001e7800u, 0x001ea8c0u, 0x0023bd80u,
                                0x0023c180u, 0x002eeb40u, 0x0040be90u, 0x0040bde0u, 0x0040c5d0u, 0x0040c9b0u, 0x004ada10u, 0x004adbfcu,
                                0x004adc18u, 0x004adc34u, 0x004adc44u, 0x004adc54u, 0x004adc5cu, 0x004adc64u, 0x004adc6cu, 0x004adc80u,
                                0x004adc98u, 0x004c1ef0u};
const int kTfragAddrCount = sizeof kTfragAddrs / sizeof kTfragAddrs[0];
TrFn g_tfrag_callee[7] = {};
uint64_t g_tfrag_cull_generated = 0;

namespace {

using eer::neg;
using eer::Q128;
using eer::set32;

vu0l::LState S;  // the copy of VU0's registers while the cull runs (the game's thread only)

[[gnu::always_inline]] inline void LQC(int r, uint32_t a) { vu0l::lqc2(S, r, a); }
[[gnu::always_inline]] inline void SQC(uint32_t a, int r) { vu0l::sqc2(S, a, r); }
#define V(word, r) vu0l::op<word>(S, r)

constexpr uint32_t SPR = 0x70000000u;
// the scratchpad during the cull (the routine's own layout)
constexpr uint32_t RECORDS = SPR + 0x1000;      // the tfrags (two batches of 32 x 0x40)
constexpr uint32_t RELIGHT = SPR + 0x3000;      // the relight list (halfword indices), to 0x33fe
constexpr uint32_t MORPH = SPR + 0x3400;        // the morph lists: (address, count) pairs to 0x3778, their second at + 0x380
constexpr uint32_t GROUPS = SPR + 0x3b00;       // the visibility groups' bytes (0x80)
constexpr uint32_t CORNERS = SPR + 0x3be0;      // the clip test's eight corners (from 0x3c00, 0x10 apart)
constexpr uint32_t CLIP_QUEUE = SPR + 0x3d00;   // the tfrags to clip (their RAM addresses), to 0x3efc
constexpr uint32_t LODS = SPR + 0x3f00;         // the three LOD distances (0x1e0f30)
constexpr uint32_t TABLE = SPR + 0x3f10;        // the tfrags' table (for the relight list's index)
constexpr uint32_t SAVE = SPR + 0x3fa8;         // the s registers, sp, s8, ra (their low halves) while the cull runs
constexpr uint32_t D8 = 0x1000d000u, D9 = 0x1000d400u;  // the fromSPR / toSPR channels' registers

struct Cull {
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, sp, s8, ra;

    void wait_d8() {
        do {
            set32(v1, LW(a0.w()));
            v1.lo = v1.lo & 0x100;
        } while (v1.lo != zero.lo);
    }
    void kick_d8() {
        SW(a0.w() + 0x80, v0.w());
        set32(v0, s8.w() - at.w());
        SW(a0.w() + 0x10, v0.w());
        set32(v0, at.w() >> 4);
        SW(a0.w() + 0x20, v0.w());
        v0.lo = zero.lo | 0x100;
        SW(a0.w() + 0x0, v0.w());
    }
    void flush() {
        at.lo = sp.lo & 0x7ff;
        set32(a0, D8);
        set32(v0, sp.w() - at.w());
        wait_d8();
        kick_d8();
        set32(sp, sp.w() - at.w());
        sp.lo = sp.lo ^ 0x800;
    }
    // the channel's end waited for, a delay loop between the reads (0x4ae5b8 and its two others)
    void wait_d8_slow() {
        for (;;) {
            set32(v1, LW(a0.w() + 0x0));
            v1.lo = v1.lo & 0x100;
            const bool c = v1.lo == zero.lo;
            set32(v1, zero.w() + 0x10);
            if (c) return;
            do set32(v1, v1.w() + -0x1);
            while (v1.lo != zero.lo);
        }
    }
    void program(uint32_t prog) {
        SQ(sp.w() + 0x0, zero);
        set32(at, prog + 0x10);
        set32(v0, LW(prog));
        SW(sp.w() + 0x4, at.w());
        set32(at, 0x30000000u);
        SW(sp.w() + 0x0, at.w());
        set32(s8, s8.w() + 0x10);
        SH(sp.w() + 0x0, v0.w());
        set32(sp, sp.w() + 0x10);
    }
    // the program's setup (17 quadwords from 0x2eeb40)
    void setup_part() {
        set32(at, LV(0x002eeb40u));
        set32(v0, zero.w() + 0x11);
        do {
            v1 = LQ(at.w() + 0x0);
            set32(at, at.w() + 0x10);
            set32(v0, v0.w() + -0x1);
            set32(s8, s8.w() + 0x10);
            SQ(sp.w() + 0x0, v1);
            set32(sp, sp.w() + 0x10);
        } while (static_cast<int64_t>(v0.lo) > 0);
    }
    // the program's end (4 quadwords from 0x1d9ec0)
    void end_part() {
        set32(at, LV(0x001d9ec0u));
        v0 = LQ(LV(0x001d9ec0u));
        v1 = LQ(LV(0x001d9ed0u));
        a0 = LQ(LV(0x001d9ee0u));
        a1 = LQ(LV(0x001d9ef0u));
        SQ(sp.w() + 0x0, v0);
        SQ(sp.w() + 0x10, v1);
        SQ(sp.w() + 0x20, a0);
        SQ(sp.w() + 0x30, a1);
        set32(sp, sp.w() + 0x40);
        set32(s8, s8.w() + 0x40);
    }

    void setup();
    void tfrags();
    void finish();
};

// ---- 0x4adc98: the s registers saved, the first batch's transfer, the groups, the view's registers, the program's start ----
void Cull::setup() {
    set32(at, SPR);
    SD(SAVE + 0x50, ra.lo);
    SD(SAVE + 0x48, s8.lo);
    SD(SAVE + 0x40, sp.lo);
    SD(SAVE + 0x38, s7.lo);
    SD(SAVE + 0x30, s6.lo);
    SD(SAVE + 0x28, s5.lo);
    SD(SAVE + 0x20, s4.lo);
    SD(SAVE + 0x18, s3.lo);
    SD(SAVE + 0x10, s2.lo);
    SD(SAVE + 0x8, s1.lo);
    SD(SAVE + 0x0, s0.lo);
    set32(t8, LW(LV(0x001e0f10u)));
    set32(ra, SPR);
    set32(t9, LW(LV(0x001e0f14u)));
    SW(TABLE, t8.w());
    set32(at, D9);
    set32(v0, zero.w() + 0x1000);
    set32(s3, t8.w() + -0x40);
    SW(D9 + 0x80, v0.w());  // toSPR: SADR, QWC, MADR, CHCR (the transfer)
    set32(v0, zero.w() + 0x80);
    SW(D9 + 0x20, v0.w());
    v0.lo = zero.lo | 0x100;
    SW(D9 + 0x10, t8.w());
    set32(t8, t8.w() + 0x800);
    SW(D9 + 0x0, v0.w());
    set32(s5, zero.w() + 0x800);
    set32(s8, LW(LV(0x001e10e8u)));
    set32(sp, SPR);
    // (0x4add20) the visibility groups' bytes
    set32(v0, GROUPS);
    set32(at, LV(0x001ea8c0u));
    set32(v1, GROUPS + 0x80);
    do {
        a0 = LQ(at.w() + 0x0);
        a1 = LQ(at.w() + 0x10);
        SQ(v0.w() + 0x0, a0);
        set32(at, at.w() + 0x20);
        SQ(v0.w() + 0x10, a1);
        set32(v0, v0.w() + 0x20);
    } while (v0.lo != v1.lo);
    // the camera (vf28, x 1024), its rotation's rows (vf29..31); the clip matrix (vf18..21: rows of vf12..15, the translation from
    // the camera); the frustum's (vf22..27)
    set32(v0, 0x44800000u);
    set32(at, LV(0x001e2900u));
    V(0x48a20800u, v0);  // QMTC2 vf1, v0
    LQC(28, LV(0x001e2a40u));
    LQC(29, LV(0x001e2900u));
    LQC(30, LV(0x001e2910u));
    LQC(31, LV(0x001e2920u));
    V(0x4be1e718u, at);  // VMULx.xyzw vf28, vf28, vf1x
    LQC(12, LV(0x001e2a00u));
    LQC(13, LV(0x001e2a10u));
    LQC(14, LV(0x001e2a20u));
    LQC(15, LV(0x001e2a30u));
    V(0x4bdc006cu, zero);  // VSUB.xyz vf1, vf0, vf28
    V(0x4be0649bu, zero);  // VMULw.xyzw vf18, vf12, vf0w
    V(0x4be06cdbu, zero);  // VMULw.xyzw vf19, vf13, vf0w
    V(0x4be0751bu, zero);  // VMULw.xyzw vf20, vf14, vf0w
    V(0x4be161bcu, at);    // VMULAx.xyzw ACC, vf12, vf1x
    V(0x4be168bdu, at);    // VMADDAy.xyzw ACC, vf13, vf1y
    V(0x4be170beu, at);    // VMADDAz.xyzw ACC, vf14, vf1z
    V(0x4be07d4bu, zero);  // VMADDw.xyzw vf21, vf15, vf0w
    set32(at, LV(0x001e7600u));
    LQC(23, LV(0x001e76a0u));
    LQC(24, LV(0x001e76b0u));
    LQC(25, LV(0x001e77e0u));
    LQC(26, LV(0x001e77f0u));
    LQC(27, LV(0x001e7800u));
    LQC(22, LV(0x001daac0u));
    set32(at, LW(LV(0x001e0f40u)));
    V(0x48a10800u, at);  // QMTC2 vf1, at
    V(0x4a8105c0u, at);  // VADDx.y vf23, vf0, vf1x
    at = LQ(LV(0x001e0f30u));
    SQ(LODS, at);
    // the packet's templates
    t4 = LQ(LV(0x001da320u));
    t5 = LQ(LV(0x001da330u));
    t6 = LQ(LV(0x001da340u));
    t7 = LQ(LV(0x001da350u));
    program(0x00103670u);
    setup_part();
    set32(s0, RELIGHT);
    set32(s1, CLIP_QUEUE);
    set32(s2, MORPH);
}

// ---- 0x4ade50: the batches; 0x4adec0: a tfrag tested, queued, its packet made. The hot loop: the EE's registers in Q128
// locals, VU0's on SIMD locals (vu0s.h; the flags merged into the copy at the loop's end and around the clip test, which runs on
// the copy); the same statements in the same order ----
void Cull::tfrags() {
    using v::B;
    using v::X;
    using v::XY;
    using v::XYZ;
    using v::Y;
    Q128 at = this->at, v0 = this->v0, v1 = this->v1, a0 = this->a0, a1 = this->a1, a2 = this->a2, a3 = this->a3, t0 = this->t0, t1 = this->t1,
         t2 = this->t2, t3 = this->t3, s0 = this->s0, s1 = this->s1, s2 = this->s2, s3 = this->s3, s4 = this->s4, s5 = this->s5, s6 = this->s6,
         s7 = this->s7, t8 = this->t8, t9 = this->t9, sp = this->sp, s8 = this->s8;
    const Q128 t4 = this->t4, t5 = this->t5, t6 = this->t6, t7 = this->t7;
    Q128 zero{};  // (the zero register: the VU0 operations by word take a register)
    v::Fl f;
    const I4 k0 = v::ld(S, 0);
    I4 r1 = v::ld(S, 1), r2 = v::ld(S, 2), r3 = v::ld(S, 3), r4 = v::ld(S, 4), r5 = v::ld(S, 5), r6 = v::ld(S, 6), r7 = v::ld(S, 7), r8 = v::ld(S, 8),
       acc = vun::ld4(S.acc);
    const I4 r23 = v::ld(S, 23), C24 = v::C(v::ld(S, 24)), C26 = v::C(v::ld(S, 26)), C27 = v::C(v::ld(S, 27)), C28 = v::C(v::ld(S, 28)),
             C29 = v::C(v::ld(S, 29)), C30 = v::C(v::ld(S, 30)), C31 = v::C(v::ld(S, 31));
    // the VU0 locals into the copy (the clip test, the end) and back
    auto vu_out = [&]() __attribute__((always_inline)) {
        v::st(S, 1, r1);
        v::st(S, 2, r2);
        v::st(S, 3, r3);
        v::st(S, 4, r4);
        v::st(S, 5, r5);
        v::st(S, 6, r6);
        v::st(S, 7, r7);
        v::st(S, 8, r8);
        vun::st4(S.acc, acc);
        f.into(S);
    };
    auto vu_in = [&]() __attribute__((always_inline)) {
        r1 = v::ld(S, 1);
        r2 = v::ld(S, 2);
        r3 = v::ld(S, 3);
        r4 = v::ld(S, 4);
        r5 = v::ld(S, 5);
        r6 = v::ld(S, 6);
        r7 = v::ld(S, 7);
        r8 = v::ld(S, 8);
        acc = vun::ld4(S.acc);
    };
    auto flush_l = [&]() __attribute__((always_inline)) {
        at.lo = sp.lo & 0x7ff;
        set32(a0, D8);
        set32(v0, sp.w() - at.w());
        do {
            set32(v1, LW(a0.w()));
            v1.lo = v1.lo & 0x100;
        } while (v1.lo != zero.lo);
        SW(a0.w() + 0x80, v0.w());
        set32(v0, s8.w() - at.w());
        SW(a0.w() + 0x10, v0.w());
        set32(v0, at.w() >> 4);
        SW(a0.w() + 0x20, v0.w());
        v0.lo = zero.lo | 0x100;
        SW(a0.w() + 0x0, v0.w());
        set32(sp, sp.w() - at.w());
        sp.lo = sp.lo ^ 0x800;
    };
    // the relight list: a tfrag with lights (+0x35, or +0x36 not 0xffff), its index (0x4adfb8 / 0x4ae480)
    auto relight = [&]() __attribute__((always_inline)) {
        v1.lo = LBU(s4.w() + 0x35);
        a0.lo = LHU(s4.w() + 0x36);
        set32(a1, SPR + 0x33fe);
        bool on;
        {
            const bool c = v1.lo != zero.lo;
            v1.lo = zero.lo | 0xffff;
            on = c || v1.lo != a0.lo;
        }
        if (on) {
            const bool c = s0.lo == a1.lo;
            set32(v1, LW(TABLE));
            if (!c) {
                set32(v1, s3.w() - v1.w());
                set32(v1, v1.w() >> 6);
                SH(s0.w() + 0x0, v1.w());
                set32(s0, s0.w() + 0x2);
            }
        }
    };
    // the morph lists (its LOD 0's and LOD 1's data, a2 = its +0x3e less its depth)
    auto morph = [&]() __attribute__((always_inline)) {
        a3.lo = LHU(s4.w() + 0x2e);
        set32(t0, MORPH + 0x378);
        {
            const bool c = t0.lo == s2.lo;
            t0.lo = LHU(s4.w() + 0x2c);
            if (c) return;
        }
        set32(a3, a3.w() + t3.w());
        SW(s2.w() + 0x0, a3.w());
        SW(s2.w() + 0x4, t0.w());
        a3.lo = LHU(s4.w() + 0x1c);
        t0.lo = LBU(s4.w() + 0x28);
        set32(a3, a3.w() + t3.w());
        SW(s2.w() + 0x380, a3.w());
        SW(s2.w() + 0x384, t0.w());
        set32(s2, s2.w() + 0x8);
    };
    for (;;) {  // (0x4ade50) a batch
        if (t9.lo == zero.lo) break;
        s5.lo = s5.lo ^ 0x800;
        set32(s6, SPR + 0x1000);
        set32(v0, D9);
        do {
            set32(at, LW(v0.w() + 0x0));
            at.lo = at.lo & 0x100;
        } while (at.lo != zero.lo);
        set32(s6, s6.w() + s5.w());
        set32(at, zero.w() + 0x20);
        at = eer::pminw(at, t9);
        set32(t9, t9.w() - at.w());
        set32(at, at.w() << 6);
        {
            const bool c = t9.lo == zero.lo;
            set32(s7, s6.w() + at.w());
            if (!c) {  // the next batch into the other half
                v1.lo = s6.lo ^ 0x800;
                SW(v0.w() + 0x10, t8.w());
                SW(v0.w() + 0x80, v1.w());
                set32(v1, zero.w() + 0x80);
                SW(v0.w() + 0x20, v1.w());
                v1.lo = zero.lo | 0x100;
                SW(v0.w() + 0x0, v1.w());
                set32(t8, t8.w() + 0x800);
            }
        }
        for (;;) {  // (0x4adec0) a tfrag
            r1 = lqv(s6.w() + 0x0);  // LQC2 vf1
            {
                const bool c = s6.lo == s7.lo;
                set32(s4, s6.w() + 0x0);
                if (c) break;
            }
            subK<XYZ>(f, r2, v::C(r1), C28);  // VSUB.xyz vf2, vf1, vf28
            set32(s6, s6.w() + 0x40);
            addK<X>(f, r3, k0, BC<v::w>(r1));  // VADDw.x vf3, vf0, vf1w
            set32(s3, s3.w() + 0x40);
            subK<Y>(f, r3, k0, BC<v::w>(r1));  // VSUBw.y vf3, vf0, vf1w
            t2.lo = LHU(s4.w() + 0x3e);
            set32(t3, LW(s4.w() + 0x10));
            mulK<XYZ>(f, acc, C29, BC<v::x>(r2));  // VMULAx.xyz ACC, vf29, vf2x
            a2.lo = LBU(s4.w() + 0x3b);
            maddK<XYZ>(f, acc, acc, C30, BC<v::y>(r2));  // VMADDAy.xyz ACC, vf30, vf2y
            a3.lo = LBU(s4.w() + 0x3a);
            maddK<XYZ>(f, r2, acc, C31, BC<v::z>(r2));  // VMADDz.xyz vf2, vf31, vf2z
            set32(a2, a2.w() + SPR);
            a2.lo = LBU(a2.w() + 0x3b00);
            mulK<XY>(f, r8, C26, BC<v::w>(r1));       // VMULw.xy vf8, vf26, vf1w
            addK<XY>(f, r1, v::C(r3), BC<v::z>(r2));  // VADDz.xy vf1, vf3, vf2z
            a3.lo = a3.lo & a2.lo;
            {
                const bool c = a3.lo == zero.lo;
                mulK<XY>(f, r5, C24, BC<v::z>(r2));  // VMULz.xy vf5, vf24, vf2z
                if (c) continue;                     // not in a visible group
            }
            r2 = v::put<XY>(r2, vabs(r2));  // VABS.xy vf2, vf2
            v::sub<XY>(f, r3, r23, r1);      // VSUB.xy vf3, vf23, vf1
            v::sub<XY>(f, r6, r2, r8);       // VSUB.xy vf6, vf2, vf8
            v::add<XY>(f, r8, r2, r8);       // VADD.xy vf8, vf2, vf8
            subK<XY>(f, r4, v::C(r1), C27);  // VSUB.xy vf4, vf1, vf27
            at = v::to_gpr(r3);              // QMFC2 at, vf3
            set32(a2, 0x40000000u);
            v::sub<XY>(f, r7, r5, r6);  // VSUB.xy vf7, vf5, vf6
            a2.lo = a2.lo + a2.lo;
            v::sub<XY>(f, r8, r5, r8);  // VSUB.xy vf8, vf5, vf8
            v0.lo = at.lo << 32;
            {
                const bool c = neg(at);
                r1 = v::put<XY>(r1, ftoi<0>(r1));  // VFTOI0.xy vf1, vf1
                if (c) continue;                   // beyond its distance
            }
            {
                const bool c = !neg(v0);
                a0 = v::to_gpr(r4);  // QMFC2 a0, vf4
                if (c) continue;     // behind the camera
            }
            v0 = v::to_gpr(r7);  // QMFC2 v0, vf7
            v1 = v::to_gpr(r8);  // QMFC2 v1, vf8
            a0.lo = a0.lo ^ a2.lo;
            {
                const bool c = neg(v0);
                v0.lo = v0.lo << 32;
                if (c) continue;  // beside the view
            }
            {
                const bool c = neg(v0);
                v1.lo = v1.lo | a0.lo;
                if (c) continue;
            }
            bool clip;
            {
                const bool c = neg(v1);
                v1.lo = v1.lo << 32;
                clip = c;
            }
            if (!clip) {
                const bool c = neg(v1);
                at = v::to_gpr(r1);  // QMFC2 at, vf1
                clip = c;
            }
            if (clip) {  // (0x4ae2a0) on a frustum plane: its eight corners by the clip matrix (on the copy)
                vu_out();
                at.lo = LHU(s4.w() + 0x38);
                set32(v0, CORNERS);
                set32(at, at.w() + t3.w());
                set32(v1, zero.w() + 0x8);
                a0.lo = LD(at.w() + 0x0);
                a1.lo = LD(at.w() + 0x8);
                a0 = eer::pextlh(a0, zero);
                a1 = eer::pextlh(a1, zero);
                for (;;) {  // (0x4ae2c0) the corners (s16 x 1024) as floats
                    a0 = eer::psraw(a0, 10);
                    a1 = eer::psraw(a1, 10);
                    V(0x48a42000u, a0);  // QMTC2 vf4, a0
                    set32(at, at.w() + 0x10);
                    V(0x48a52800u, a1);  // QMTC2 vf5, a1
                    set32(v0, v0.w() + 0x20);
                    V(0x4bc4213cu, a0);  // VITOF0.xyz vf4, vf4
                    a0.lo = LD(at.w() + 0x0);
                    V(0x4bc5293cu, a1);  // VITOF0.xyz vf5, vf5
                    a1.lo = LD(at.w() + 0x8);
                    a0 = eer::pextlh(a0, zero);
                    a1 = eer::pextlh(a1, zero);
                    SQC(v0.w() + 0x0, 4);
                    set32(v1, v1.w() + -0x2);
                    const bool c = static_cast<int64_t>(v1.lo) > 0;
                    SQC(v0.w() + 0x10, 5);
                    if (!c) break;
                }
                LQC(5, SPR + 0x3c00);
                LQC(6, SPR + 0x3c10);
                LQC(7, SPR + 0x3c20);
                LQC(8, SPR + 0x3c30);
                V(0x4be591bcu, a1);    // VMULAx.xyzw ACC, vf18, vf5x
                V(0x4be598bdu, a1);    // VMADDAy.xyzw ACC, vf19, vf5y
                V(0x4be5a0beu, a1);    // VMADDAz.xyzw ACC, vf20, vf5z
                V(0x4be0a94bu, zero);  // VMADDw.xyzw vf5, vf21, vf0w
                V(0x4be691bcu, a2);    // VMULAx.xyzw ACC, vf18, vf6x
                V(0x4be698bdu, a2);    // VMADDAy.xyzw ACC, vf19, vf6y
                V(0x4be6a0beu, a2);    // VMADDAz.xyzw ACC, vf20, vf6z
                V(0x4be0a98bu, zero);  // VMADDw.xyzw vf6, vf21, vf0w
                V(0x4bc529ffu, a1);    // VCLIP.xyz vf5, vf5
                V(0x4be791bcu, a3);    // VMULAx.xyzw ACC, vf18, vf7x
                V(0x4be798bdu, a3);    // VMADDAy.xyzw ACC, vf19, vf7y
                V(0x4be7a0beu, a3);    // VMADDAz.xyzw ACC, vf20, vf7z
                V(0x4be0a9cbu, zero);  // VMADDw.xyzw vf7, vf21, vf0w
                V(0x4bc631ffu, a2);    // VCLIP.xyz vf6, vf6
                V(0x4be891bcu, t0);    // VMULAx.xyzw ACC, vf18, vf8x
                V(0x4be898bdu, t0);    // VMADDAy.xyzw ACC, vf19, vf8y
                V(0x4be8a0beu, t0);    // VMADDAz.xyzw ACC, vf20, vf8z
                V(0x4be0aa0bu, zero);  // VMADDw.xyzw vf8, vf21, vf0w
                V(0x4bc739ffu, a3);    // VCLIP.xyz vf7, vf7
                V(0x4b96296au, s6);    // VMUL.xy vf5, vf5, vf22
                V(0x4b9631aau, s6);    // VMUL.xy vf6, vf6, vf22
                V(0x4bc841ffu, t0);    // VCLIP.xyz vf8, vf8
                V(0x4b9639eau, s6);    // VMUL.xy vf7, vf7, vf22
                V(0x4b96422au, s6);    // VMUL.xy vf8, vf8, vf22
                LQC(10, SPR + 0x3c40);
                LQC(11, SPR + 0x3c50);
                V(0x48419000u, at);    // CFC2 at, vi18 (the clip flag)
                V(0x4bc529ffu, a1);    // VCLIP.xyz vf5, vf5
                V(0x4bc631ffu, a2);    // VCLIP.xyz vf6, vf6
                V(0x4bc739ffu, a3);    // VCLIP.xyz vf7, vf7
                V(0x4bc841ffu, t0);    // VCLIP.xyz vf8, vf8
                V(0x4bea91bcu, t2);    // VMULAx.xyzw ACC, vf18, vf10x
                V(0x4bea98bdu, t2);    // VMADDAy.xyzw ACC, vf19, vf10y
                V(0x4beaa0beu, t2);    // VMADDAz.xyzw ACC, vf20, vf10z
                V(0x4be0a94bu, zero);  // VMADDw.xyzw vf5, vf21, vf0w
                V(0x48439000u, v1);    // CFC2 v1, vi18
                LQC(7, SPR + 0x3c60);
                LQC(8, SPR + 0x3c70);
                V(0x4beb91bcu, t3);    // VMULAx.xyzw ACC, vf18, vf11x
                V(0x4beb98bdu, t3);    // VMADDAy.xyzw ACC, vf19, vf11y
                V(0x4beba0beu, t3);    // VMADDAz.xyzw ACC, vf20, vf11z
                V(0x4be0a98bu, zero);  // VMADDw.xyzw vf6, vf21, vf0w
                V(0x4bc529ffu, a1);    // VCLIP.xyz vf5, vf5
                V(0x4be791bcu, a3);    // VMULAx.xyzw ACC, vf18, vf7x
                V(0x4be798bdu, a3);    // VMADDAy.xyzw ACC, vf19, vf7y
                V(0x4be7a0beu, a3);    // VMADDAz.xyzw ACC, vf20, vf7z
                V(0x4be0a9cbu, zero);  // VMADDw.xyzw vf7, vf21, vf0w
                V(0x4bc631ffu, a2);    // VCLIP.xyz vf6, vf6
                V(0x4be891bcu, t0);    // VMULAx.xyzw ACC, vf18, vf8x
                V(0x4be898bdu, t0);    // VMADDAy.xyzw ACC, vf19, vf8y
                V(0x4be8a0beu, t0);    // VMADDAz.xyzw ACC, vf20, vf8z
                V(0x4be0aa0bu, zero);  // VMADDw.xyzw vf8, vf21, vf0w
                V(0x4bc739ffu, a3);    // VCLIP.xyz vf7, vf7
                V(0x4b96296au, s6);    // VMUL.xy vf5, vf5, vf22
                V(0x4b9631aau, s6);    // VMUL.xy vf6, vf6, vf22
                V(0x4bc841ffu, t0);    // VCLIP.xyz vf8, vf8
                V(0x4b9639eau, s6);    // VMUL.xy vf7, vf7, vf22
                set32(a1, at.w() >> 6);
                V(0x4b96422au, s6);  // VMUL.xy vf8, vf8, vf22
                set32(a2, at.w() >> 12);
                set32(a3, at.w() >> 18);
                at.lo = at.lo & a1.lo;
                a2.lo = a2.lo & a3.lo;
                V(0x48429000u, v0);  // CFC2 v0, vi18
                at.lo = at.lo & a2.lo;
                V(0x4bc529ffu, a1);  // VCLIP.xyz vf5, vf5
                V(0x4bc631ffu, a2);  // VCLIP.xyz vf6, vf6
                set32(a1, v0.w() >> 6);
                V(0x4bc739ffu, a3);  // VCLIP.xyz vf7, vf7
                set32(a2, v0.w() >> 12);
                V(0x4bc841ffu, t0);  // VCLIP.xyz vf8, vf8
                set32(a3, v0.w() >> 18);
                v0.lo = v0.lo & a1.lo;
                a2.lo = a2.lo & a3.lo;
                v0.lo = v0.lo & a2.lo;
                at.lo = at.lo & v0.lo;
                at.lo = at.lo & 0x3f;
                bool out;
                {
                    const bool c = at.lo != zero.lo;
                    V(0x48449000u, a0);  // CFC2 a0, vi18
                    out = c;             // all eight outside one plane
                }
                bool inside = false;
                if (!out) {
                    v1.lo = v1.lo | a0.lo;
                    const bool c = v1.lo == zero.lo;
                    V(0x48210800u, at);  // QMFC2 at, vf1
                    inside = c;          // none outside a plane: drawn as inside
                }
                vu_in();
                if (out) continue;
                if (!inside) {  // (0x4ae480) queued for clipping; near enough, on the morph lists
                    relight();
                    at = v::to_gpr(r1);  // QMFC2 at, vf1
                    set32(v0, CLIP_QUEUE + 0x1fc);
                    {
                        const bool c = v0.lo == s1.lo;
                        SW(s1.w() + 0x0, s3.w());
                        if (c) continue;
                    }
                    set32(s1, s1.w() + 0x4);
                    v0.lo = sra(at.lo, 32);
                    set32(a2, t2.w() - v0.w());
                    if (neg(a2)) continue;
                    morph();
                    continue;
                }
            }
            // (0x4adfb8) inside: the relight list; the morph lists; its LOD by its depth against the three distances
            relight();
            set32(v1, LW(LODS + 0x0));
            set32(a0, LW(LODS + 0x4));
            v0.lo = sra(at.lo, 32);
            set32(a1, LW(LODS + 0x8));
            set32(at, at.w() + zero.w());
            set32(a2, t2.w() - v0.w());
            t1.lo = LBU(s4.w() + 0x27);
            {
                const bool c = neg(a2);
                set32(a2, v1.w() - v0.w());
                if (!c) morph();
            }
            // (0x4ae058) the LOD (t2: the packet's last byte)
            int lod = 2;
            if (t1.lo == zero.lo) {
                const bool c1 = static_cast<int64_t>(a2.lo) <= 0;
                set32(a2, v1.w() - at.w());
                if (!c1) {
                    const bool c2 = static_cast<int64_t>(a2.lo) <= 0;
                    set32(a2, a0.w() - v0.w());
                    if (c2) {
                        set32(t2, zero.w() + 0x8);  // (0x4ae150)
                        lod = 1;
                    } else {
                        const bool c3 = static_cast<int64_t>(a2.lo) <= 0;
                        set32(a2, a0.w() - at.w());
                        if (c3) {
                            set32(t2, zero.w() + 0xa);  // (0x4ae148)
                            lod = 1;
                        } else {
                            const bool c4 = static_cast<int64_t>(a2.lo) <= 0;
                            set32(a2, a1.w() - v0.w());
                            if (c4) {
                                set32(t2, zero.w() + 0xe);  // (0x4ae0a0)
                            } else {
                                const bool c5 = static_cast<int64_t>(a2.lo) <= 0;
                                set32(a2, a1.w() - at.w());
                                if (c5 || static_cast<int64_t>(a2.lo) <= 0) set32(t2, zero.w() + 0x10);  // (0x4ae098)
                                else set32(t2, zero.w() + 0x14);
                            }
                            lod = 0;
                        }
                    }
                }
            }
            if (native::marker_only) continue;  // the morph and relight lists are complete for this chunk
            native::note(native::Pass::Ground, s3.w(), lod);
            if (lod == 0) {  // (0x4ae0a8) 4 quadwords: its LOD 0, the morph's
                v0.lo = LHU(s4.w() + 0x16);
                v1.lo = LBU(s4.w() + 0x20);
                a0.lo = LHU(s4.w() + 0x1e);
                a1.lo = LBU(s4.w() + 0x26);
                a2.lo = LBU(s4.w() + 0x2a);
                SQ(sp.w() + 0x0, t4);
                SB(sp.w() + 0x0, v1.w());
                set32(v0, v0.w() + t3.w());
                SW(sp.w() + 0x4, v0.w());
                v0.lo = LHU(s4.w() + 0x1a);
                v1.lo = LBU(s4.w() + 0x23);
                SQ(sp.w() + 0x10, t4);
                SB(sp.w() + 0x10, v1.w());
                set32(v0, v0.w() + t3.w());
                SW(sp.w() + 0x14, v0.w());
                SQ(sp.w() + 0x20, t5);
                set32(a1, a1.w() >> 2);
                SB(sp.w() + 0x20, a1.w());
                set32(a0, a0.w() + t3.w());
                SW(sp.w() + 0x24, a0.w());
                set32(a1, a1.w() << 2);
                SB(sp.w() + 0x2e, a1.w());
                SB(sp.w() + 0x2c, a2.w());
                SQ(sp.w() + 0x30, t7);
                set32(s8, s8.w() + 0x40);
                SB(sp.w() + 0x3c, t2.w());
                set32(sp, sp.w() + 0x40);
            } else if (lod == 1) {  // (0x4ae158) 3 quadwords: its LOD 1
                v0.lo = LHU(s4.w() + 0x16);
                v1.lo = LBU(s4.w() + 0x22);
                a0.lo = LHU(s4.w() + 0x1e);
                a1.lo = LBU(s4.w() + 0x25);
                a2.lo = LBU(s4.w() + 0x2a);
                SQ(sp.w() + 0x0, t4);
                SB(sp.w() + 0x0, v1.w());
                set32(v0, v0.w() + t3.w());
                SW(sp.w() + 0x4, v0.w());
                SQ(sp.w() + 0x10, t6);
                set32(a1, a1.w() >> 2);
                SB(sp.w() + 0x10, a1.w());
                set32(a0, a0.w() + t3.w());
                SW(sp.w() + 0x14, a0.w());
                set32(a1, a1.w() << 2);
                SB(sp.w() + 0x1e, a1.w());
                SB(sp.w() + 0x1c, a2.w());
                SQ(sp.w() + 0x20, t7);
                set32(s8, s8.w() + 0x30);
                SB(sp.w() + 0x2c, t2.w());
                set32(sp, sp.w() + 0x30);
            } else {  // (0x4ae1d8) 3 quadwords: its LOD 2
                v0.lo = LHU(s4.w() + 0x14);
                v1.lo = LBU(s4.w() + 0x21);
                a0.lo = LHU(s4.w() + 0x1e);
                a1.lo = LBU(s4.w() + 0x24);
                a2.lo = LBU(s4.w() + 0x2a);
                SQ(sp.w() + 0x0, t4);
                set32(t2, zero.w() + 0x6);
                SB(sp.w() + 0x0, v1.w());
                set32(v0, v0.w() + t3.w());
                SW(sp.w() + 0x4, v0.w());
                SQ(sp.w() + 0x10, t5);
                set32(a1, a1.w() >> 2);
                SB(sp.w() + 0x10, a1.w());
                set32(a0, a0.w() + t3.w());
                SW(sp.w() + 0x14, a0.w());
                set32(a1, a1.w() << 2);
                SB(sp.w() + 0x1e, a1.w());
                SB(sp.w() + 0x1c, a2.w());
                SQ(sp.w() + 0x20, t7);
                set32(s8, s8.w() + 0x30);
                SB(sp.w() + 0x2c, t2.w());
                set32(sp, sp.w() + 0x30);
            }
            at.lo = sp.lo & 0x700;
            set32(v0, zero.w() + 0x700);
            if (at.lo != v0.lo) continue;
            flush_l();
        }
    }
    vu_out();
    this->at = at;
    this->v0 = v0;
    this->v1 = v1;
    this->a0 = a0;
    this->a1 = a1;
    this->a2 = a2;
    this->a3 = a3;
    this->t0 = t0;
    this->t1 = t1;
    this->t2 = t2;
    this->t3 = t3;
    this->s0 = s0;
    this->s1 = s1;
    this->s2 = s2;
    this->s3 = s3;
    this->s4 = s4;
    this->s5 = s5;
    this->s6 = s6;
    this->s7 = s7;
    this->t8 = t8;
    this->t9 = t9;
    this->sp = sp;
    this->s8 = s8;
}

// ---- 0x4ae520: the program's end, out; the lists' ends; the morph lists sent (0x23bd80); the clipped tfrags' program, each its
// LOD 0 packet; the packet's cursor; the registers back ----
void Cull::finish() {
    end_part();
    flush();
    SW(s2.w() + 0x0, zero.w());
    SW(s2.w() + 0x380, zero.w());
    set32(at, zero.w() + -0x1);
    SH(s0.w() + 0x0, at.w());
    set32(a0, D8);
    wait_d8_slow();
    // (0x4ae5e8) fromSPR: the morph lists' second half (0x38 qw from 0x3780) to 0x23bd80
    set32(v0, LV(0x0023bd80u));
    SW(a0.w() + 0x10, v0.w());
    set32(v0, zero.w() + 0x3780);
    SW(a0.w() + 0x80, v0.w());
    set32(v0, zero.w() + 0x38);
    SW(a0.w() + 0x20, v0.w());
    v0.lo = zero.lo | 0x100;
    SW(a0.w() + 0x0, v0.w());
    wait_d8_slow();
    // (0x4ae640) the clipped tfrags
    set32(s0, CLIP_QUEUE);
    if (!native::marker_only && s0.lo != s1.lo) {
        program(0x00107120u);
        setup_part();
        for (;;) {  // (0x4ae6b0)
            {
                const bool c = s0.lo == s1.lo;
                set32(s4, LW(s0.w() + 0x0));
                if (c) break;
            }
            native::note(native::Pass::Ground, s4.w(), 0);  // the clipping program
            set32(s0, s0.w() + 0x4);
            set32(t2, zero.w() + 0x2);
            set32(t3, LW(s4.w() + 0x10));
            v0.lo = LHU(s4.w() + 0x16);
            v1.lo = LBU(s4.w() + 0x20);
            a0.lo = LHU(s4.w() + 0x1e);
            a1.lo = LBU(s4.w() + 0x26);
            a2.lo = LBU(s4.w() + 0x2a);
            SQ(sp.w() + 0x0, t4);
            SB(sp.w() + 0x0, v1.w());
            set32(v0, v0.w() + t3.w());
            SW(sp.w() + 0x4, v0.w());
            v0.lo = LHU(s4.w() + 0x1a);
            v1.lo = LBU(s4.w() + 0x23);
            SQ(sp.w() + 0x10, t4);
            SB(sp.w() + 0x10, v1.w());
            set32(v0, v0.w() + t3.w());
            SW(sp.w() + 0x14, v0.w());
            SQ(sp.w() + 0x20, t5);
            set32(a1, a1.w() >> 2);
            SB(sp.w() + 0x20, a1.w());
            set32(a0, a0.w() + t3.w());
            SW(sp.w() + 0x24, a0.w());
            set32(a1, a1.w() << 2);
            SB(sp.w() + 0x2e, a1.w());
            SB(sp.w() + 0x2c, a2.w());
            SQ(sp.w() + 0x30, t7);
            set32(s8, s8.w() + 0x40);
            SB(sp.w() + 0x3c, t2.w());
            set32(sp, sp.w() + 0x40);
            at.lo = sp.lo & 0x700;
            set32(v0, zero.w() + 0x700);
            if (at.lo != v0.lo) continue;
            flush();
        }
        // (0x4ae7a8) its end, out
        end_part();
        flush();
        set32(a0, D8);
        wait_d8_slow();
    }
    // (0x4ae860)
    SW(LV(0x001e10e8u), s8.w());
    set32(at, SPR);
    ra.lo = LD(SAVE + 0x50);
    s8.lo = LD(SAVE + 0x48);
    sp.lo = LD(SAVE + 0x40);
    s7.lo = LD(SAVE + 0x38);
    s6.lo = LD(SAVE + 0x30);
    s5.lo = LD(SAVE + 0x28);
    s4.lo = LD(SAVE + 0x20);
    s3.lo = LD(SAVE + 0x18);
    s2.lo = LD(SAVE + 0x10);
    s1.lo = LD(SAVE + 0x8);
    s0.lo = LD(SAVE + 0x0);
}

}  // namespace

// The pass 0x4adbc0: the packet cursor noted (0x1e0f3c) and moved past the pass's tag, the relight list's word (0x1d4bb0); the
// view's matrices on the stack (0x40c5d0, 0x40be90 with the camera 0x1e2a40 and -1024, 0x40c9b0 with 0x1e2940), two settings
// (0x4c1ef0 5 and 0x14d), the data cache flushed; the cull; the lighting (0x4ada10); the relight list back from the scratchpad
// (0x40bde0: 0x40 qw from 0x3000 to 0x23c180). Its callees as the level's generated functions, the registers as the generated pass
// hands them to its callees and back. The cull itself: the port, or (VU0 busy after the callees: a micro program running) the
// generated cull.
bool tfrag_pass(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0,
                float f12_in, float f13, float f14, float f15, float f16, float f17, float f18, float f19, eer::TrRet& out) {
    using eer::g_xr;
    for (const TrFn fn : g_tfrag_callee)
        if (fn == nullptr) return false;
    if (eer::spr_at(SPR) == nullptr) return false;
    S.in();
    const bool live = S.live;
    S.live = false;  // (nothing done on the copy: VU0's registers as they are)
    if (!live) return false;
    TrFn const c40c5d0 = g_tfrag_callee[0], c40be90 = g_tfrag_callee[1], c40c9b0 = g_tfrag_callee[2], c4c1ef0 = g_tfrag_callee[3],
               c4ada10 = g_tfrag_callee[4], c40bde0 = g_tfrag_callee[5], c4adc98 = g_tfrag_callee[6];
    Q128 zero, at = g_xr[1], v0, v1 = g_xr[3], a0, a1, a2, a3, t0, t1, t2, t3, t4 = g_xr[12], t5 = g_xr[13], t6 = g_xr[14], t7 = g_xr[15], s0,
               s1 = g_xr[17], s2 = g_xr[18], s3 = g_xr[19], s4 = g_xr[20], s5 = g_xr[21], s6 = g_xr[22], s7 = g_xr[23], t8 = g_xr[24], t9 = g_xr[25],
               sp, s8 = g_xr[30], ra;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    float fr0 = f0, f12 = f12_in;
    auto call = [&](TrFn fn) {
        const eer::TrRet r = fn(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr0, f12, f13, f14, f15, f16, f17, f18, f19);
        v0.lo = r.v0;
        fr0 = r.f0;
    };
    set32(sp, ee_stack_alloc(80) + 80);
    set32(v0, LW(LV(0x001e10e8u)));
    set32(sp, sp.w() + -0x50);
    set32(v1, LW(0x001d4bb4u));
    a0.lo = sp.lo + zero.lo;
    SW(LV(0x001e0f3cu), v0.w());
    set32(v0, v0.w() + 0x10);
    SD(sp.w() + 0x40, s0.lo);
    SD(sp.w() + 0x48, ra.lo);
    set32(at, 0x001d0000u);
    SW(0x001d4bb0u, v1.w());
    SW(LV(0x001e10e8u), v0.w());
    set32(ra, LV(0x004adbfcu));
    g_xr[2] = v0;
    call(c40c5d0);
    set32(at, 0xc4800000u);
    f12 = eer::u2f(at.w());
    set32(s0, LV(0x001e2a40u));
    set32(a0, sp.w() + 0x30);
    a1.lo = s0.lo + zero.lo;
    set32(ra, LV(0x004adc18u));
    g_xr[1] = at;
    g_xr[2] = v0;
    call(c40be90);
    set32(at, 0x3f800000u);
    fr0 = eer::u2f(at.w());
    a0.lo = sp.lo + zero.lo;
    a2.lo = sp.lo + zero.lo;
    set32(a1, LV(0x001e2940u));
    SW(sp.w() + 0x3c, eer::f2u(fr0));
    set32(ra, LV(0x004adc34u));
    g_xr[2] = v0;
    call(c40c9b0);
    a3 = g_xr[7];
    a1.lo = sp.lo + zero.lo;
    set32(a0, zero.w() + 0x5);
    set32(a2, zero.w() + 0x4);
    set32(ra, LV(0x004adc44u));
    g_xr[1] = at;
    g_xr[3] = v1;
    call(c4c1ef0);
    at = g_xr[1];
    v1 = g_xr[3];
    a3 = g_xr[7];
    a1.lo = sp.lo + zero.lo;
    set32(a2, zero.w() + 0x4);
    set32(a0, zero.w() + 0x14d);
    set32(ra, LV(0x004adc54u));
    g_xr[1] = at;
    g_xr[3] = v1;
    call(c4c1ef0);
    at = g_xr[1];
    a2 = g_xr[6];
    a3 = g_xr[7];
    a0.lo = zero.lo + zero.lo;
    set32(ra, LV(0x004adc5cu));
    set32(v0, static_cast<uint32_t>(sys_flush_cache(a0.w(), a1.w(), a2.w(), a3.w(), t0.w())));
    set32(ra, LV(0x004adc64u));
    g_xr[1] = at;
    g_xr[3] = v1;
    g_xr[12] = t4;
    g_xr[13] = t5;
    g_xr[14] = t6;
    g_xr[15] = t7;
    g_xr[16] = s0;
    g_xr[17] = s1;
    g_xr[18] = s2;
    g_xr[19] = s3;
    g_xr[20] = s4;
    g_xr[21] = s5;
    g_xr[22] = s6;
    g_xr[23] = s7;
    g_xr[24] = t8;
    g_xr[25] = t9;
    g_xr[29] = sp;
    g_xr[30] = s8;
    g_xr[31] = ra;
    S.in();
    if (!S.live) {  // (VU0 busy after the callees: the generated cull)
        ++g_tfrag_cull_generated;
        call(c4adc98);
    } else {
        Cull c;
        c.at = g_xr[1];
        c.v1 = g_xr[3];
        c.a0.lo = a0.lo;
        c.a1.lo = a1.lo;
        c.a2.lo = a2.lo;
        c.a3.lo = a3.lo;
        c.t0.lo = t0.lo;
        c.t1.lo = t1.lo;
        c.t2.lo = t2.lo;
        c.t3.lo = t3.lo;
        c.t4 = g_xr[12];
        c.t5 = g_xr[13];
        c.t6 = g_xr[14];
        c.t7 = g_xr[15];
        c.s0 = g_xr[16];
        c.s1 = g_xr[17];
        c.s2 = g_xr[18];
        c.s3 = g_xr[19];
        c.s4 = g_xr[20];
        c.s5 = g_xr[21];
        c.s6 = g_xr[22];
        c.s7 = g_xr[23];
        c.t8 = g_xr[24];
        c.t9 = g_xr[25];
        c.sp = g_xr[29];
        c.s8 = g_xr[30];
        c.ra = g_xr[31];
        native::observed(native::Pass::Ground);
        c.setup();
        c.tfrags();
        c.finish();
        S.out();
        g_xr[1] = c.at;
        g_xr[3] = c.v1;
        g_xr[4] = c.a0;
        g_xr[5] = c.a1;
        g_xr[6] = c.a2;
        g_xr[7] = c.a3;
        g_xr[8] = c.t0;
        g_xr[9] = c.t1;
        g_xr[10] = c.t2;
        g_xr[11] = c.t3;
        g_xr[12] = c.t4;
        g_xr[13] = c.t5;
        g_xr[14] = c.t6;
        g_xr[15] = c.t7;
        g_xr[16] = c.s0;
        g_xr[17] = c.s1;
        g_xr[18] = c.s2;
        g_xr[19] = c.s3;
        g_xr[20] = c.s4;
        g_xr[21] = c.s5;
        g_xr[22] = c.s6;
        g_xr[23] = c.s7;
        g_xr[24] = c.t8;
        g_xr[25] = c.t9;
        g_xr[29] = c.sp;
        g_xr[30] = c.s8;
        g_xr[31] = c.ra;
        v0.lo = c.v0.lo;
    }
    at = g_xr[1];
    v1 = g_xr[3];
    a0 = g_xr[4];
    a1 = g_xr[5];
    a2 = g_xr[6];
    a3 = g_xr[7];
    t0 = g_xr[8];
    t1 = g_xr[9];
    t2 = g_xr[10];
    t3 = g_xr[11];
    t4 = g_xr[12];
    t5 = g_xr[13];
    t6 = g_xr[14];
    t7 = g_xr[15];
    s0 = g_xr[16];
    s3 = g_xr[19];
    s4 = g_xr[20];
    s5 = g_xr[21];
    s6 = g_xr[22];
    t8 = g_xr[24];
    s8 = g_xr[30];
    // the lighting (0x4ada10)
    set32(ra, LV(0x004adc6cu));
    g_xr[1] = at;
    g_xr[3] = v1;
    g_xr[12] = t4;
    g_xr[13] = t5;
    g_xr[14] = t6;
    g_xr[15] = t7;
    g_xr[16] = s0;
    g_xr[19] = s3;
    g_xr[20] = s4;
    g_xr[21] = s5;
    g_xr[22] = s6;
    g_xr[24] = t8;
    g_xr[30] = s8;
    call(c4ada10);
    at = g_xr[1];
    v1 = g_xr[3];
    a3 = g_xr[7];
    t0 = g_xr[8];
    t1 = g_xr[9];
    t2 = g_xr[10];
    t3 = g_xr[11];
    // the relight list back to RAM (0x40bde0)
    set32(a1, zero.w() + 0x3000);
    set32(a0, LV(0x0023c180u));
    set32(a2, zero.w() + 0x40);
    set32(ra, LV(0x004adc80u));
    g_xr[1] = at;
    g_xr[3] = v1;
    call(c40bde0);
    s0.lo = LD(sp.w() + 0x40);
    ra.lo = LD(sp.w() + 0x48);
    set32(sp, sp.w() + 0x50);
    g_xr[1] = at;
    g_xr[3] = v1;
    g_xr[4] = a0;
    g_xr[5] = a1;
    g_xr[6] = a2;
    g_xr[7] = a3;
    g_xr[8] = t0;
    g_xr[9] = t1;
    g_xr[10] = t2;
    g_xr[11] = t3;
    g_xr[12] = t4;
    g_xr[13] = t5;
    g_xr[14] = t6;
    g_xr[15] = t7;
    g_xr[17] = s1;
    g_xr[18] = s2;
    g_xr[19] = s3;
    g_xr[20] = s4;
    g_xr[21] = s5;
    g_xr[22] = s6;
    g_xr[23] = s7;
    g_xr[24] = t8;
    g_xr[25] = t9;
    g_xr[30] = s8;
    ee_stack_free(80);
    out = eer::TrRet{v0.lo, fr0};
    return true;
}

}  // namespace rac3::world_hand
