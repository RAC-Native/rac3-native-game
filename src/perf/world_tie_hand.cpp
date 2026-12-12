// The tie pass 0x4af6d0 and its cull 0x4afa28 ported by hand (M29b, docs/performance.md "M29b"; see world_cull.h), as the shrub and
// tfrag culls (world_shrub_hand.cpp, world_tfrag_hand.cpp): the cull hand-written VU0 code in the game (rac1's world_tie_cull,
// native/1.0 src/game/ovl/world_cull_tie.cpp, by organisation only: RAC3's routine is its own), ported from RAC3's listing in its
// control flow (the per-instance machinery keeps the routine's labels: its lighting, LOD lists, sway and clip paths share their
// tails), the EE's registers as 128-bit values as it leaves them, its memory accesses in its order, every VU0 operation in its order.
// The per-instance test runs VU0's registers on SIMD locals (vu0s.h); the rest on the copy of VU0's registers by the instruction
// words (vu0l_ops.h). The cull's callee 0x4b0964 (the fromSPR channel's wait) is inline, with the exchange as it leaves it.
//
// What the cull does (level 1's addresses, every one through the level's map). The tie classes (*(0x1e0f50) of them, queued at
// 0x23c580; a class record: its flags at +0x3c, its instances (0x20 bytes each from *(0x1e0f88), its first *(+0x20), *(+0x3e) of
// them), its matrix data, its three LOD lists' heads at +0x0 / +0x4 / +0x8 with their counts at +0xc..) and their instances:
//  1. class by class (flags 0x9: skipped), each instance tested by its bounding sphere (its visibility byte against its group's at
//     0x3c00, its LOD byte, the list's room): one outside or beyond its LOD's distance is dropped; one on a frustum plane gets the clip
//     test (its class's eight corners, +0x80.., by the clip matrix vf12..15: all outside one plane, dropped); one drawn has its LOD
//     chosen by its depth against its class's distances (vf16, the morph's vf18), is put on its LOD's list (linked lists through
//     0x1000.., the class's lists' sizes), on the relight list (0x3400), maybe its LOD's change noted (0x1800), and its matrix (swayed
//     when the class asks) rotated into the view (or by the clip matrix), lit (the lighting's three forms by the class's +0x3c bits)
//     into the packet (SPR 0x0000, flushed at three quarters by fromSPR, the channel's end waited for);
//  2. at the class's end its record of the lists (0x800..: the class, its three lists' instance counts and entries, at 0x2000..);
//  3. then the lists' ends, the packet's tags, the counts (0x1e0f6c..), and the lists sent to RAM (0x242080, 0x240880, 0x242880,
//     0x242c80, 0x241880) by fromSPR.
//
// Host code: the level-1 addresses below are the level map's names (src/game/level_map.h), no address is declared here.
#include <perf/world_cull.h>

#include <game/common.h>
#include <game/dispatch.h>
#include <game/level_entries.h>
#include <game/lib/libkernel.h>
#include <game/level_map.h>
#include <perf/vu0l_ops.h>
#include <perf/vu0s.h>
#include <perf/world_hand.h>
#include <perf/world_tie_rest_hand.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <algorithm>
#include <chrono>

#include <render/view_lod.h>
#include <render/view_widen.h>

namespace rac3::world_hand {

const uint32_t kTieAddrs[] = {0x001da980u, 0x001da990u, 0x001dab00u, 0x001df9c8u, 0x001e0f50u, 0x001e0f54u, 0x001e0f5cu, 0x001e0f68u, 0x001e0f6cu, 0x001e0f70u, 0x001e0f74u, 0x001e0f78u, 0x001e0f94u, 0x001e10e8u, 0x001e2900u, 0x001e2910u, 0x001e2920u, 0x001e2980u, 0x001e2990u, 0x001e29a0u, 0x001e29b0u, 0x001e29c0u, 0x001e29d0u, 0x001e29e0u, 0x001e29f0u, 0x001e2a00u, 0x001e2a10u, 0x001e2a20u, 0x001e2a30u, 0x001e2a40u, 0x001e7600u, 0x001e76a0u, 0x001e76b0u, 0x001e77f0u, 0x001e7800u, 0x001e7830u, 0x001ea8c0u, 0x0023c580u, 0x00240880u, 0x00241880u, 0x00242080u, 0x00242880u, 0x00242c80u, 0x002eec50u, 0x002eec60u, 0x002eec70u, 0x002eec80u, 0x002eec90u, 0x002eeca0u, 0x002efc20u, 0x004b01ccu, 0x004b07a4u, 0x004b086cu, 0x004b089cu, 0x004b08ccu, 0x004b08fcu, 0x004b092cu, 0x004af5e0u, 0x004b2aa0u, 0x004b0990u, 0x004b1d60u, 0x004afa28u, 0x004c1fe8u, 0x004c1af0u, 0x0040bd58u, 0x001da420u, 0x004af6e8u, 0x004af6fcu, 0x004af704u, 0x004af70cu, 0x004af714u, 0x004af71cu, 0x004af728u, 0x004af730u, 0x004af738u, 0x004af744u, 0x004af75cu, 0x001e10e8u};
const int kTieAddrCount = sizeof kTieAddrs / sizeof kTieAddrs[0];
TrFn g_tie_callee[5] = {};
uint64_t g_tie_cull_generated = 0;

namespace {

using eer::neg;
using eer::Q128;
using eer::set32;

vu0l::LState S;  // the copy of VU0's registers while the cull runs (the game's thread only)

[[gnu::always_inline]] inline void LQC(int r, uint32_t a) { vu0l::lqc2(S, r, a); }
[[gnu::always_inline]] inline void SQC(uint32_t a, int r) { vu0l::sqc2(S, a, r); }
#define V(word, r) vu0l::op<word>(S, r)

constexpr uint32_t SPR = 0x70000000u;

// (native tie records T3) a tie's decision: which class and instance, its LOD, whether it needs clipping, its alpha, its morph
// factor and fade (VU floats' bits), its world matrix's index
struct TieDecision {
    uint32_t cls = 0, inst = 0, matrix = 0, alpha = 0, morph = 0, fade = 0;
    uint8_t lod = 0;
    bool clip = false;
    bool operator==(const TieDecision&) const = default;
};
// (T3 step 2) the view a decision is made for: VU0's registers as setup() leaves them in it (vf12..15 the clip matrix, vf18..31 the
// projection's and the camera's), the pass's maximum distance (s1), the scale of the classes' LOD distances (view_lod.h: 1 the game's)
struct TieView {
    vu0l::LState vu;
    uint32_t max = 0;
    float lod = 1.0f;
};

struct Cull {
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, sp, s8, ra;
    void setup();
    void classes();
    void decide(std::vector<TieDecision>& out, const TieView* view = nullptr);
};

// ---- 0x4afa28: the s registers saved, the scratchpad's tables (the lists' cursors 0x3f80.., the groups 0x3c00, the sines 0x3d00,
// the wind 0x3e00), the view's registers, the clip matrix (0x3f40..), the program's start (0x108f20), its tag noted ----
void Cull::setup() {
    set32(at, SPR);
    SD(0x70003ff8u, ra.lo);
    SD(0x70003ff0u, s8.lo);
    SD(0x70003fe8u, sp.lo);
    SD(0x70003fe0u, s7.lo);
    SD(0x70003fd8u, s6.lo);
    SD(0x70003fd0u, s5.lo);
    SD(0x70003fc8u, s4.lo);
    SD(0x70003fc0u, s3.lo);
    SD(0x70003fb8u, s2.lo);
    SD(0x70003fb0u, s1.lo);
    SD(0x70003fa8u, s0.lo);
    set32(at, LW(LV(0x001e0f50u)));
    set32(v0, LV(0x0023c580u));
    set32(ra, 0x70000000u);
    set32(v1, LW(LV(0x001e0f54u)));
    set32(a0, LW(LV(0x001e0f5cu)));
    SW(0x70003f80u, at.w());
    SW(0x70003f84u, v0.w());
    SW(0x70003f88u, v1.w());
    SW(0x70003f8cu, a0.w());
    set32(at, 0x70002000u);
    set32(v0, 0x70001800u);
    set32(v1, 0x70003400u);
    set32(a0, 0x70003800u);
    set32(a1, 0x70003000u);
    set32(a2, 0x70000800u);
    SW(0x70003f90u, at.w());
    SW(0x70003f94u, v0.w());
    SW(0x70003f98u, v1.w());
    SW(0x70003f9cu, a0.w());
    SW(0x70003fa4u, a1.w());
    SW(0x70003fa0u, a2.w());
    set32(s1, LW(LV(0x001e0f94u)));
    set32(t8, zero.w() + 0x0);
    set32(s8, LW(LV(0x001e10e8u)));
    set32(sp, 0x70000000u);
    set32(s1, s1.w() >> 4);
    set32(v0, 0x70003c00u);
    set32(at, LV(0x001ea8c0u));
    set32(v1, 0x70003c80u);
L_4afad8:
    a0 = LQ(at.w() + 0x0);
    a1 = LQ(at.w() + 0x10);
    SQ(v0.w() + 0x0, a0);
    set32(at, at.w() + 0x20);
    SQ(v0.w() + 0x10, a1);
    set32(v0, v0.w() + 0x20);
    if (v0.lo != v1.lo) goto L_4afad8;
    set32(v0, ra.w() + 0x3d00);
    set32(at, LV(0x002efc20u));
    set32(v1, v0.w() + 0x100);
L_4afb08:
    a0 = LQ(at.w() + 0x0);
    a1 = LQ(at.w() + 0x10);
    SQ(v0.w() + 0x0, a0);
    set32(at, at.w() + 0x20);
    SQ(v0.w() + 0x10, a1);
    set32(v0, v0.w() + 0x20);
    if (v0.lo != v1.lo) goto L_4afb08;
    set32(v0, LW(LV(0x001df9c8u)));
    set32(at, LV(0x001da980u));
    SW(ra.w() + 0x3e20, v0.w());
    v0 = LQ(LV(0x001da980u));
    v1 = LQ(LV(0x001da990u));
    SQ(ra.w() + 0x3e00, v0);
    SQ(ra.w() + 0x3e10, v1);
    set32(v0, 0x44800000u);
    set32(at, LV(0x001e2900u));
    V(0x48a20800u, v0);  // QMTC2 vf1, v0
    LQC(24, LV(0x001e2a40u));
    LQC(25, LV(0x001e2900u));
    LQC(26, LV(0x001e2910u));
    LQC(27, LV(0x001e2920u));
    LQC(28, LV(0x001e2980u));
    LQC(29, LV(0x001e2990u));
    LQC(30, LV(0x001e29a0u));
    LQC(31, LV(0x001e29b0u));
    LQC(12, LV(0x001e2a00u));
    LQC(13, LV(0x001e2a10u));
    LQC(14, LV(0x001e2a20u));
    LQC(15, LV(0x001e2a30u));
    V(0x4a210618u, at);  // VMULx.w vf24, vf0, vf1x
    LQC(1, LV(0x001e29c0u));
    LQC(2, LV(0x001e29d0u));
    LQC(3, LV(0x001e29e0u));
    LQC(4, LV(0x001e29f0u));
    SQC(ra.w() + 0x3f40, 1);
    SQC(ra.w() + 0x3f50, 2);
    SQC(ra.w() + 0x3f60, 3);
    SQC(ra.w() + 0x3f70, 4);
    set32(at, LV(0x001e7600u));
    LQC(18, LV(0x001e7830u));
    LQC(19, LV(0x001e76a0u));
    LQC(20, LV(0x001e76b0u));
    LQC(22, LV(0x001e77f0u));
    LQC(23, LV(0x001e7800u));
    set32(at, 0x3a800000u);
    V(0x48a10800u, at);  // QMTC2 vf1, at
    V(0x4b819cd8u, at);  // VMULx.xy vf19, vf19, vf1x
    V(0x4b81bdd8u, at);  // VMULx.xy vf23, vf23, vf1x
    LQC(21, LV(0x001dab00u));
    SQ(sp.w() + 0x0, zero);
    set32(v0, 0x108f20u);
    set32(at, 0x108f30u);
    set32(v0, LW(0x108f20u));
    SW(sp.w() + 0x4, at.w());
    set32(at, 0x30000000u);
    SW(sp.w() + 0x0, at.w());
    set32(s8, s8.w() + 0x10);
    SH(sp.w() + 0x0, v0.w());
    set32(sp, sp.w() + 0x10);
    set32(at, LV(0x002eec50u));
    v0 = LQ(LV(0x002eec50u));
    v1 = LQ(LV(0x002eec60u));
    a0 = LQ(LV(0x002eec70u));
    a1 = LQ(LV(0x002eec80u));
    a2 = LQ(LV(0x002eec90u));
    a3 = LQ(LV(0x002eeca0u));
    SQ(sp.w() + 0x0, v0);
    SQ(sp.w() + 0x10, v1);
    SQ(sp.w() + 0x20, a0);
    SQ(sp.w() + 0x30, a1);
    SQ(sp.w() + 0x40, a2);
    SQ(sp.w() + 0x50, a3);
    set32(sp, sp.w() + 0x60);
    set32(s8, s8.w() + 0x60);
    SW(ra.w() + 0x3fa8, s8.w());
    set32(s8, s8.w() + 0x10);
    SW(LV(0x001e0f68u), s8.w());
    set32(sp, sp.w() + 0x10);
    set32(t4, zero.w() + 0x3ff);

}

// ---- 0x4afc68: the classes and their instances; then 0x4b076c: the lists out, the counts, the registers back ----
void Cull::classes() {
    Q128 at = this->at, v0 = this->v0, v1 = this->v1, a0 = this->a0, a1 = this->a1, a2 = this->a2, a3 = this->a3, t0 = this->t0, t1 = this->t1, t2 = this->t2, t3 = this->t3, t4 = this->t4, t5 = this->t5, t6 = this->t6, t7 = this->t7, s0 = this->s0, s1 = this->s1, s2 = this->s2, s3 = this->s3, s4 = this->s4, s5 = this->s5, s6 = this->s6, s7 = this->s7, t8 = this->t8, t9 = this->t9, sp = this->sp, s8 = this->s8, ra = this->ra;
    Q128 zero{};
    // VU0's registers the per-instance test uses, on locals (vu0s.h) while `vl`; the registers it does not write clamped once
    using v::X;
    using v::XY;
    using v::XYZ;
    using v::Y;
    using v::Z;
    v::Fl f;
    bool vl = false;
    const I4 k0 = v::ld(S, 0), r20 = v::ld(S, 20), r22 = v::ld(S, 22), r23 = v::ld(S, 23), r24 = v::ld(S, 24), r25 = v::ld(S, 25),
             r26 = v::ld(S, 26), r27 = v::ld(S, 27);
    const I4 C20 = v::C(r20), C22 = v::C(r22), C23 = v::C(r23), C24 = v::C(r24), C25 = v::C(r25), C26 = v::C(r26), C27 = v::C(r27);
    I4 r1{}, r2{}, r3{}, r4{}, r5{}, r6{}, r7{}, r8{}, r19{}, acc{};
    auto vu_in = [&]() __attribute__((always_inline)) {
        r1 = v::ld(S, 1);
        r2 = v::ld(S, 2);
        r3 = v::ld(S, 3);
        r4 = v::ld(S, 4);
        r5 = v::ld(S, 5);
        r6 = v::ld(S, 6);
        r7 = v::ld(S, 7);
        r8 = v::ld(S, 8);
        r19 = v::ld(S, 19);
        acc = vun::ld4(S.acc);
        vl = true;
    };
    auto vu_out = [&]() __attribute__((always_inline)) {
        v::st(S, 1, r1);
        v::st(S, 2, r2);
        v::st(S, 3, r3);
        v::st(S, 4, r4);
        v::st(S, 5, r5);
        v::st(S, 6, r6);
        v::st(S, 7, r7);
        v::st(S, 8, r8);
        v::st(S, 19, r19);
        vun::st4(S.acc, acc);
        f.into(S);
        vl = false;
    };
    // the cull's callee 0x4b0964: the fromSPR channel's end waited for (its registers through the exchange: at, v0, ra in; at and ra
    // out, ra the scratchpad's base; the caller takes ra back unless `back` is false)
    auto wait_d8_call = [&](bool back) {
        eer::g_xr[1] = at;
        eer::g_xr[2] = v0;
        eer::g_xr[31] = ra;
        Q128 cat = eer::g_xr[1], cra = eer::g_xr[31];
        do {
            set32(cat, LW(a0.w() + -0x3000));
            cat.lo = cat.lo & 0x100;
        } while (cat.lo != zero.lo);
        set32(cra, SPR);
        eer::g_xr[1] = cat;
        eer::g_xr[31] = cra;
        if (back) ra = eer::g_xr[31];
    };
L_4afc68:
    set32(at, LW(ra.w() + 0x3f80));
    set32(v0, LW(ra.w() + 0x3f84));
    {
        const bool c = at.lo == zero.lo;
        set32(at, at.w() + -0x1);
        if (c) goto l_done;
    }
    set32(s0, LW(v0.w() + 0x0));
    set32(v0, v0.w() + 0x4);
    SW(ra.w() + 0x3f80, at.w());
    SW(ra.w() + 0x3f84, v0.w());
    at.lo = LHU(s0.w() + 0x3c);
    set32(v0, 0x50000000u);
    V(0x48a28800u, v0);  // QMTC2 vf17, v0
    set32(t3, zero.w() + 0x0);
    set32(s6, LW(s0.w() + 0x20));
    v0.lo = at.lo & 0x9;
    s7.lo = LHU(s0.w() + 0x3e);
    t5.lo = at.lo & 0x6;
    set32(s6, s6.w() << 5);
    set32(v1, LW(ra.w() + 0x3f88));
    {
        const bool c = v0.lo != zero.lo;
        LQC(16, s0.w() + 0x10);
        if (c) goto L_4b067c;
    }
    set32(s6, s6.w() + v1.w());
    set32(t5, t5.w() >> 1);
    s2.lo = zero.lo + zero.lo;
    set32(s5, ra.w() + 0x1000);
    set32(s6, s6.w() + -0x20);
    set32(s7, s7.w() << 5);
    set32(s7, s7.w() + s6.w());
    s3.lo = zero.lo + zero.lo;
    {
        const bool c = s6.lo == s7.lo;
        s4.lo = zero.lo + zero.lo;
        if (c) goto L_4b067c;
    }
L_4afce0:;  // (an instance: its bounding sphere's test on the locals)
    if (!vl) vu_in();
    {
        const bool c = s6.lo == s7.lo;
        v0.lo = LBU(s6.w() + 0x3c);
        if (c) {
            vu_out();
            goto L_4b067c;
        }
    }
    r1 = lqv(s6.w() + 0x20);  // LQC2 vf1
    set32(s6, s6.w() + 0x20);
    v0 = eer::pminw(v0, s1);
    at.lo = LBU(s6.w() + 0x11);
    subK<XYZ>(f, r2, v::C(r1), C24);  // VSUB.xyz vf2, vf1, vf24
    v0.lo = v0.lo << 36;
    addK<X>(f, r3, k0, BC<v::w>(r1));  // VADDw.x vf3, vf0, vf1w
    v1.lo = LBU(s6.w() + 0x10);
    r4 = v::from_gpr(v0);  // QMTC2 vf4, v0
    set32(at, at.w() + ra.w());
    subK<Y>(f, r3, k0, BC<v::w>(r1));  // VSUBw.y vf3, vf0, vf1w
    at.lo = LBU(at.w() + 0x3c00);
    r4 = v::put<Y>(r4, _mm_castps_si128(_mm_cvtepi32_ps(r4)));  // VITOF0.y vf4, vf4
    t9.lo = LHU(s6.w() + 0x12);
    mulK<XYZ>(f, acc, C25, BC<v::x>(r2));        // VMULAx.xyz ACC, vf25, vf2x
    maddK<XYZ>(f, acc, acc, C26, BC<v::y>(r2));  // VMADDAy.xyz ACC, vf26, vf2y
    at.lo = at.lo & v1.lo;
    {
        const bool c = at.lo == zero.lo;
        maddK<XYZ>(f, r2, acc, C27, BC<v::z>(r2));  // VMADDz.xyz vf2, vf27, vf2z
        if (c) goto L_4afce0;                       // not in a visible group
    }
    mulK<XY>(f, r8, C22, BC<v::w>(r1));  // VMULw.xy vf8, vf22, vf1w
    set32(at, LW(ra.w() + 0x3f8c));
    subK<Y>(f, r19, v::C(r4), BC<v::w>(r1));  // VSUBw.y vf19, vf4, vf1w
    set32(t7, t9.w() << 6);
    set32(t7, t7.w() + at.w());
    set32(t6, zero.w() + 0x1);
    addK<XY>(f, r1, v::C(r3), BC<v::z>(r2));  // VADDz.xy vf1, vf3, vf2z
    set32(at, ra.w() + 0x1800);
    {
        const bool c = at.lo == s5.lo;
        mulK<XY>(f, r5, C20, BC<v::z>(r2));  // VMULz.xy vf5, vf20, vf2z
        if (c) goto L_4afce0;                // the lists full
    }
    r2 = v::put<XY>(r2, vabs(r2));  // VABS.xy vf2, vf2
    at.lo = LBU(s6.w() + 0x1e);
    if (static_cast<int64_t>(t4.lo) <= 0) goto L_4afce0;
    v::sub<XY>(f, r3, r19, r1);  // VSUB.xy vf3, vf19, vf1
    at.lo = at.lo & 0x4;
    {
        const bool c = at.lo != zero.lo;
        subK<XY>(f, r4, v::C(r1), C23);  // VSUB.xy vf4, vf1, vf23
        if (c) goto L_4afce0;
    }
    v::sub<XY>(f, r6, r2, r8);                       // VSUB.xy vf6, vf2, vf8
    v::add<XY>(f, r8, r2, r8);                       // VADD.xy vf8, vf2, vf8
    r1 = v::put<Z>(r1, vu0l::maxmin<true>(k0, r2));  // VMAX.z vf1, vf0, vf2
    at = v::to_gpr(r3);                              // QMFC2 at, vf3
    v::sub<XY>(f, r7, r5, r6);                       // VSUB.xy vf7, vf5, vf6
    set32(a1, 0x40000000u);
    v::sub<XY>(f, r8, r5, r8);  // VSUB.xy vf8, vf5, vf8
    v0.lo = at.lo << 32;
    {
        const bool c = neg(at);
        a0 = v::to_gpr(r4);  // QMFC2 a0, vf4
        if (c) goto L_4afce0;
    }
    {
        const bool c = !neg(v0);
        r1 = v::put<XY>(r1, mr32(r1));  // VMR32.xy vf1, vf1
        if (c) goto L_4afce0;
    }
    r19 = v::put<Y>(r19, ftoi<4>(r3));  // VFTOI4.y vf19, vf3
    v0 = v::to_gpr(r7);                  // QMFC2 v0, vf7
    a1.lo = a1.lo + a1.lo;
    v1 = v::to_gpr(r8);  // QMFC2 v1, vf8
    a0.lo = a0.lo ^ a1.lo;
    {
        const bool c = neg(v0);
        v0.lo = v0.lo << 32;
        if (c) goto L_4afce0;
    }
    {
        const bool c = neg(v0);
        v1.lo = v1.lo | a0.lo;
        if (c) goto L_4afce0;
    }
    vu_out();  // (drawn or clipped: on the copy from here)
    {
        const bool c = neg(v1);
        v1.lo = v1.lo << 32;
        if (c) goto L_4b039c;
    }
    if (neg(v1)) goto L_4b039c;
L_4afdf8:;
    V(0x4a8b097cu, t3);  // VFTOI0.y vf11, vf1
    v1.lo = zero.lo | 0xffff;
    V(0x4bc18085u, at);  // VSUBy.xyz vf2, vf16, vf1y
    V(0x4b1808dbu, t8);  // VMULw.x vf3, vf1, vf24w
    at.lo = LBU(s6.w() + 0x1e);
    V(0x4a9202bcu, s2);  // VADDA.y ACC, vf0, vf18
    v0.lo = LHU(s6.w() + 0x1a);
    V(0x4a920908u, s2);  // VMADDx.y vf4, vf1, vf18x
    at.lo = at.lo & 0x1;
    {
        const bool c = at.lo != zero.lo;
        V(0x48295800u, t1);  // QMFC2 t1, vf11
        if (c) goto L_4afe30;
    }
    if (v0.lo == v1.lo) goto L_4afe50;
L_4afe30:;
    set32(at, LW(ra.w() + 0x3f98));
    set32(v0, ra.w() + 0x37fe);
    {
        const bool c = at.lo == v0.lo;
        set32(v0, at.w() + 0x2);
        if (c) goto L_4afe50;
    }
    SH(at.w() + 0x0, t9.w());
    SW(ra.w() + 0x3f98, v0.w());
L_4afe50:;
    V(0x48221000u, v0);  // QMFC2 v0, vf2
    set32(t4, t4.w() + -0x1);
    a1.lo = LBU(s6.w() + 0x1f);
    V(0x4b111c6fu, s1);  // VMINI.x vf17, vf3, vf17
    V(0x482a9800u, t2);  // QMFC2 t2, vf19
    at.lo = v0.lo << 32;
    {
        const bool c = !neg(at);
        v1 = eer::prot3w(v0);
        if (c) goto L_4aff40;
    }
    if (neg(v1)) goto L_4aff80;
    if (!neg(v0)) goto L_4afee0;
    V(0x4a5080c5u, s0);  // VSUBy.z vf3, vf16, vf16y
    t0.lo = s5.lo + zero.lo;
    V(0x4a8200ecu, v0);  // VSUB.y vf3, vf0, vf2
    V(0x4a922116u, s2);  // VMINIz.y vf4, vf4, vf18z
    SW(s5.w() + 0x4, s3.w());
    s3.lo = s5.lo + zero.lo;
    set32(s5, s5.w() + 0x8);
    V(0x4b231bbcu, v1);  // VDIV Q, vf3y, vf3z
    a1.lo = a1.lo ^ 0x1;
    V(0x4a249111u, a0);  // VMAXy.w vf4, vf18, vf4y
    set32(a2, zero.w() + 0x1);
    V(0x4ae000d8u, zero);  // VMULx.yzw vf3, vf0, vf0x
    V(0x4bc00128u, zero);  // VADD.xyz vf4, vf0, vf0
    V(0x4a0003bfu, zero);  // VWAITQ
    V(0x4b0000e0u, zero);  // VADDq.x vf3, vf0
    {
        const bool c = t6.lo == zero.lo;
        SQC(sp.w() + 0x50, 4);
        if (c) goto L_4b05b4;
    }
    SQC(sp.w() + 0x40, 3);
    goto L_4affc0;
L_4afee0:;
    V(0x4a9080c4u, s0);  // VSUBx.y vf3, vf16, vf16x
    t0.lo = s5.lo + zero.lo;
    V(0x4b0200ecu, v0);  // VSUB.x vf3, vf0, vf2
    V(0x4a922116u, s2);  // VMINIz.y vf4, vf4, vf18z
    SW(s5.w() + 0x4, s2.w());
    s2.lo = s5.lo + zero.lo;
    set32(s5, s5.w() + 0x8);
    V(0x4a831bbcu, v1);  // VDIV Q, vf3x, vf3y
    a1.lo = a1.lo ^ 0x0;
    V(0x4a249111u, a0);  // VMAXy.w vf4, vf18, vf4y
    set32(a2, zero.w() + 0x0);
    V(0x4ae000d8u, zero);  // VMULx.yzw vf3, vf0, vf0x
    V(0x4bc00128u, zero);  // VADD.xyz vf4, vf0, vf0
    V(0x4a0003bfu, zero);  // VWAITQ
    V(0x4b0000e0u, zero);  // VADDq.x vf3, vf0
    {
        const bool c = t6.lo == zero.lo;
        SQC(sp.w() + 0x50, 4);
        if (c) goto L_4b0594;
    }
    SQC(sp.w() + 0x40, 3);
    goto L_4affc0;
L_4aff40:;
    at = eer::por(zero, zero);
    V(0x48a00000u, zero);  // QMTC2 vf0, zero
    V(0x4a922116u, s2);  // VMINIz.y vf4, vf4, vf18z
    t0.lo = s5.lo + zero.lo;
    V(0x4bc000e8u, zero);  // VADD.xyz vf3, vf0, vf0
    SW(s5.w() + 0x4, s2.w());
    V(0x4a2490d1u, a0);  // VMAXy.w vf3, vf18, vf4y
    a1.lo = a1.lo ^ 0x0;
    set32(a2, zero.w() + 0x0);
    s2.lo = s5.lo + zero.lo;
    set32(s5, s5.w() + 0x8);
    {
        const bool c = t6.lo == zero.lo;
        SQ(sp.w() + 0x40, zero);
        if (c) goto L_4b0574;
    }
    SQC(sp.w() + 0x50, 3);
    goto L_4affc0;
L_4aff80:;
    at = eer::por(zero, zero);
    V(0x48a00000u, zero);  // QMTC2 vf0, zero
    V(0x4a922116u, s2);  // VMINIz.y vf4, vf4, vf18z
    t0.lo = s5.lo + zero.lo;
    V(0x4bc000e8u, zero);  // VADD.xyz vf3, vf0, vf0
    SW(s5.w() + 0x4, s4.w());
    V(0x4a2490d1u, a0);  // VMAXy.w vf3, vf18, vf4y
    a1.lo = a1.lo ^ 0x2;
    set32(a2, zero.w() + 0x2);
    s4.lo = s5.lo + zero.lo;
    set32(s5, s5.w() + 0x8);
    SQ(sp.w() + 0x40, zero);
    {
        const bool c = t6.lo == zero.lo;
        SQC(sp.w() + 0x50, 3);
        if (c) goto L_4b05d4;
    }
L_4affc0:;
    set32(at, t8.w() << 12);
    set32(v0, zero.w() + 0x7f);
    t1.lo = t1.lo >> 32;
    V(0x48a00000u, zero);  // QMTC2 vf0, zero
    t1 = eer::pminw(t1, v0);
    V(0x48a00000u, zero);  // QMTC2 vf0, zero
    at.lo = at.lo | t9.lo;
    set32(t1, t1.w() << 25);
    at.lo = at.lo | t1.lo;
    v0.lo = LBU(s6.w() + 0x1e);
    v0.lo = v0.lo & 0x8;
    SW(t0.w() + 0x0, at.w());
    LQC(4, t7.w() + 0x30);
    set32(v0, v0.w() << 2);
    {
        const bool c = a1.lo != zero.lo;
        SW(sp.w() + 0x58, v0.w());
        if (c) goto L_4b035c;
    }
L_4b0000:;
    LQC(9, t7.w() + 0x0);
    set32(at, zero.w() + 0x80);
    LQC(10, t7.w() + 0x10);
    t2.lo = sra(t2.lo, 32);
    LQC(11, t7.w() + 0x20);
    t2 = eer::pminw(t2, at);
    V(0x4bc4485bu, a0);  // VMULw.xyz vf1, vf9, vf4w
    SW(sp.w() + 0x44, t2.w());
    V(0x4bc4509bu, a0);  // VMULw.xyz vf2, vf10, vf4w
    V(0x4bc458dbu, a0);  // VMULw.xyz vf3, vf11, vf4w
    {
        const bool c = t5.lo != zero.lo;
        V(0x4bd8212cu, t8);  // VSUB.xyz vf4, vf4, vf24
        if (c) goto L_4b01d4;
    }
L_4b0030:;
    {
        const bool c = t6.lo == zero.lo;
        set32(s8, s8.w() + 0x60);
        if (c) goto L_4b0624;
    }
    V(0x4be1e1bcu, at);  // VMULAx.xyzw ACC, vf28, vf1x
    V(0x4be1e8bdu, at);  // VMADDAy.xyzw ACC, vf29, vf1y
    V(0x4be1f04au, at);  // VMADDz.xyzw vf1, vf30, vf1z
    V(0x4bd8211bu, t8);  // VMULw.xyz vf4, vf4, vf24w
    V(0x4be2e1bcu, v0);  // VMULAx.xyzw ACC, vf28, vf2x
    V(0x4be2e8bdu, v0);  // VMADDAy.xyzw ACC, vf29, vf2y
    V(0x4be2f08au, v0);  // VMADDz.xyzw vf2, vf30, vf2z
    V(0x4be3e1bcu, v1);  // VMULAx.xyzw ACC, vf28, vf3x
    V(0x4be3e8bdu, v1);  // VMADDAy.xyzw ACC, vf29, vf3y
    V(0x4be3f0cau, v1);  // VMADDz.xyzw vf3, vf30, vf3z
    V(0x4be4e1bcu, a0);  // VMULAx.xyzw ACC, vf28, vf4x
    V(0x4be4e8bdu, a0);  // VMADDAy.xyzw ACC, vf29, vf4y
    V(0x4be4f0beu, a0);  // VMADDAz.xyzw ACC, vf30, vf4z
    V(0x4be0f90bu, zero);  // VMADDw.xyzw vf4, vf31, vf0w
L_4b0078:;
    v1.lo = LHU(s0.w() + 0x3c);
    set32(t8, t8.w() + 0x6);
    SQC(sp.w() + 0x0, 1);
    v1.lo = v1.lo & 0x60;
    SQC(sp.w() + 0x10, 2);
    at.lo = sp.lo & 0x600;
    SQC(sp.w() + 0x20, 3);
    set32(v0, zero.w() + 0x600);
    {
        const bool c = v1.lo == zero.lo;
        SQC(sp.w() + 0x30, 4);
        if (c) goto L_4b0194;
    }
    LQC(4, t7.w() + 0x30);
    v1.lo = v1.lo & 0x40;
    {
        const bool c = v1.lo != zero.lo;
        LQC(4, t7.w() + 0x30);
        if (c) goto L_4b0138;
    }
    V(0x4bc94a5bu, t1);  // VMULw.xyz vf9, vf9, vf9w
    V(0x4bca529bu, t2);  // VMULw.xyz vf10, vf10, vf10w
    V(0x4bcb5adbu, t3);  // VMULw.xyz vf11, vf11, vf11w
    V(0x4bc9c9bcu, t1);  // VMULAx.xyz ACC, vf25, vf9x
    V(0x4bc9d0bdu, t1);  // VMADDAy.xyz ACC, vf26, vf9y
    V(0x4bc9d84au, t1);  // VMADDz.xyz vf1, vf27, vf9z
    V(0x4bcac9bcu, t2);  // VMULAx.xyz ACC, vf25, vf10x
    V(0x4bcad0bdu, t2);  // VMADDAy.xyz ACC, vf26, vf10y
    V(0x4bcad88au, t2);  // VMADDz.xyz vf2, vf27, vf10z
    V(0x4bcbc9bcu, t3);  // VMULAx.xyz ACC, vf25, vf11x
    V(0x4bcbd0bdu, t3);  // VMADDAy.xyz ACC, vf26, vf11y
    V(0x4bcbd8cau, t3);  // VMADDz.xyz vf3, vf27, vf11z
    V(0x4be4c12cu, a0);  // VSUB.xyzw vf4, vf24, vf4
    V(0x4be00153u, zero);  // VMAXw.xyzw vf5, vf0, vf0w
    V(0x4bc4c9bcu, a0);  // VMULAx.xyz ACC, vf25, vf4x
    V(0x4bc4d0bdu, a0);  // VMADDAy.xyz ACC, vf26, vf4y
    V(0x4bc4d90au, a0);  // VMADDz.xyz vf4, vf27, vf4z
    V(0x4be4012cu, a0);  // VSUB.xyzw vf4, vf0, vf4
    V(0x4be421aau, a0);  // VMUL.xyzw vf6, vf4, vf4
    V(0x4a46303du, a2);  // VADDAy.z ACC, vf6, vf6y
    V(0x4a462988u, a2);  // VMADDx.z vf6, vf5, vf6x
    V(0x4b6603beu, a2);  // VRSQRT Q, vf0w, vf6z
    SQC(sp.w() + 0x60, 1);
    set32(t8, t8.w() + 0x4);
    SQC(sp.w() + 0x70, 2);
    set32(s8, s8.w() + 0x40);
    SQC(sp.w() + 0x80, 3);
    V(0x4a0003bfu, zero);  // VWAITQ
    V(0x4be0211cu, zero);  // VMULq.xyzw vf4, vf4
    SQC(sp.w() + 0x90, 4);
    set32(sp, sp.w() + 0x40);
    goto L_4b0194;
L_4b0138:;
    V(0x4bc94a5bu, t1);  // VMULw.xyz vf9, vf9, vf9w
    V(0x4bca529bu, t2);  // VMULw.xyz vf10, vf10, vf10w
    V(0x4bcb5adbu, t3);  // VMULw.xyz vf11, vf11, vf11w
    V(0x4bc4c12cu, a0);  // VSUB.xyz vf4, vf24, vf4
    V(0x4b090140u, t1);  // VADDx.x vf5, vf0, vf9x
    V(0x4a8a0181u, t2);  // VADDy.y vf6, vf0, vf10y
    V(0x4a4b01c2u, t3);  // VADDz.z vf7, vf0, vf11z
    V(0x4a8a0140u, t2);  // VADDx.y vf5, vf0, vf10x
    V(0x4b090181u, t1);  // VADDy.x vf6, vf0, vf9y
    V(0x4b0901c2u, t1);  // VADDz.x vf7, vf0, vf9z
    V(0x4a4b0140u, t3);  // VADDx.z vf5, vf0, vf11x
    V(0x4a4b0181u, t3);  // VADDy.z vf6, vf0, vf11y
    V(0x4a8a01c2u, t2);  // VADDz.y vf7, vf0, vf10z
    V(0x4bc429bcu, a0);  // VMULAx.xyz ACC, vf5, vf4x
    V(0x4bc430bdu, a0);  // VMADDAy.xyz ACC, vf6, vf4y
    V(0x4bc4390au, a0);  // VMADDz.xyz vf4, vf7, vf4z
    V(0x4b09211bu, t1);  // VMULw.x vf4, vf4, vf9w
    V(0x4a8a211bu, t2);  // VMULw.y vf4, vf4, vf10w
    V(0x4a4b211bu, t3);  // VMULw.z vf4, vf4, vf11w
    SQC(sp.w() + 0x60, 4);
    set32(t8, t8.w() + 0x1);
    set32(s8, s8.w() + 0x10);
    set32(sp, sp.w() + 0x10);
L_4b0194:;
    {
        const bool c = at.lo != v0.lo;
        set32(sp, sp.w() + 0x60);
        if (c) goto L_4afce0;
    }
    set32(v0, ra.w() + 0x0);
    set32(a0, 0x10010000u);
    set32(at, sp.w() - v0.w());
    SW(0x1000d080u, v0.w());
    set32(v1, s8.w() - at.w());
    SW(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    SW(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    SW(a0.w() + -0x3000, v1.w());
    set32(ra, LV(0x004b01ccu));
    wait_d8_call(true);
    sp.lo = v0.lo + zero.lo;
    goto L_4afce0;
L_4b01d4:;
    LQC(9, ra.w() + 0x3e10);
    LQC(8, ra.w() + 0x3e00);
    SQC(ra.w() + 0x3e30, 12);
    V(0x4b0002c3u, zero);  // VADDw.x vf11, vf0, vf0w
    set32(a1, LW(ra.w() + 0x3e20));
    set32(at, t5.w() >> 1);
    V(0x4bc4232au, a0);  // VMUL.xyz vf12, vf4, vf4
    a2.lo = ra.lo | 0x3d00;
    V(0x4b0c603du, t4);  // VADDAy.x ACC, vf12, vf12y
    V(0x4b0c5b0au, t4);  // VMADDz.x vf12, vf11, vf12z
    V(0x4a8c4804u, t4);  // VSUBx.y vf0, vf9, vf12x
    V(0x4a0002ffu, zero);  // VVNOP
    V(0x4a0002ffu, zero);  // VVNOP
    V(0x4a0002ffu, zero);  // VVNOP
    V(0x4a0002ffu, zero);  // VVNOP
    V(0x48448800u, a0);  // CFC2 a0, vi17
    V(0x4b09631au, t1);  // VMULz.x vf12, vf12, vf9z
    a0.lo = a0.lo & 0x40;
    {
        const bool c = a0.lo != zero.lo;
        V(0x4a2c0304u, t4);  // VSUBx.w vf12, vf0, vf12x
        if (c) goto L_4b034c;
    }
    V(0x4be00158u, zero);  // VMULx.xyzw vf5, vf0, vf0x
    set32(a3, a3.w() >> 9);
    V(0x4be00198u, zero);  // VMULx.xyzw vf6, vf0, vf0x
    a3.lo = a3.lo & 0x1ff;
    V(0x4be7033du, a3);  // VMR32.xyzw vf7, vf0
    set32(v0, a3.w() << 6);
    V(0x4b002943u, zero);  // VADDw.x vf5, vf5, vf0w
    set32(a0, a3.w() << 1);
    V(0x4a803183u, zero);  // VADDw.y vf6, vf6, vf0w
    set32(v0, v0.w() + a0.w());
    set32(v0, v0.w() + a3.w());
    set32(v1, a3.w() << 7);
    set32(a0, a3.w() << 2);
    set32(v1, v1.w() - a0.w());
    set32(v1, v1.w() - a3.w());
    set32(v0, v0.w() + a1.w());
    {
        const bool c = at.lo == zero.lo;
        set32(v1, v1.w() + a1.w());
        if (c) goto L_4b0274;
    }
    set32(v1, v1.w() + a1.w());
L_4b0274:;
    a0.lo = v0.lo & 0xff;
    set32(a0, a0.w() + a2.w());
    set32(a0, lb(a0.w() + 0x0));
    set32(a0, a0.w() << 5);
    V(0x48a45000u, a0);  // QMTC2 vf10, a0
    V(0x4bea513eu, t2);  // VITOF12.xyzw vf10, vf10
    set32(a0, v0.w() >> 1);
    a0.lo = a0.lo & 0xff;
    set32(a0, a0.w() + a2.w());
    set32(a0, lb(a0.w() + 0x0));
    set32(a0, a0.w() << 5);
    V(0x48a45800u, a0);  // QMTC2 vf11, a0
    V(0x4beb593eu, t3);  // VITOF12.xyzw vf11, vf11
    V(0x4b0b51eau, t3);  // VMUL.x vf7, vf10, vf11
    set32(a0, v1.w() + 0x40);
    V(0x4a2901c4u, t1);  // VSUBx.w vf7, vf0, vf9x
    a0.lo = a0.lo & 0xff;
    V(0x4b0939d8u, t1);  // VMULx.x vf7, vf7, vf9x
    set32(a0, a0.w() + a2.w());
    V(0x4b0739c3u, a3);  // VADDw.x vf7, vf7, vf7w
    set32(a0, lb(a0.w() + 0x0));
    set32(a0, a0.w() << 5);
    V(0x48a45000u, a0);  // QMTC2 vf10, a0
    V(0x4bea513eu, t2);  // VITOF12.xyzw vf10, vf10
    set32(a0, v1.w() >> 1);
    a0.lo = a0.lo & 0xff;
    set32(a0, a0.w() + a2.w());
    set32(a0, lb(a0.w() + 0x0));
    set32(a0, a0.w() << 5);
    V(0x48a45800u, a0);  // QMTC2 vf11, a0
    V(0x4beb593eu, t3);  // VITOF12.xyzw vf11, vf11
    V(0x4b0839d8u, t0);  // VMULx.x vf7, vf7, vf8x
    V(0x4b0851bdu, t0);  // VMULAy.x ACC, vf10, vf8y
    V(0x4b083a8au, t0);  // VMADDz.x vf10, vf7, vf8z
    V(0x4b0c529bu, t4);  // VMULw.x vf10, vf10, vf12w
    V(0x4b0859bdu, t0);  // VMULAy.x ACC, vf11, vf8y
    V(0x4b083acbu, t0);  // VMADDw.x vf11, vf7, vf8w
    {
        const bool c = at.lo != zero.lo;
        V(0x4b0c5adbu, t4);  // VMULw.x vf11, vf11, vf12w
        if (c) goto L_4b031c;
    }
    V(0x4b09529bu, t1);  // VMULw.x vf10, vf10, vf9w
    V(0x4b095adbu, t1);  // VMULw.x vf11, vf11, vf9w
L_4b031c:;
    V(0x4b0a01c0u, t2);  // VADDx.x vf7, vf0, vf10x
    V(0x4a8b01c0u, t3);  // VADDx.y vf7, vf0, vf11x
    V(0x4bc129bcu, at);  // VMULAx.xyz ACC, vf5, vf1x
    V(0x4bc130bdu, at);  // VMADDAy.xyz ACC, vf6, vf1y
    V(0x4bc1384au, at);  // VMADDz.xyz vf1, vf7, vf1z
    V(0x4bc229bcu, v0);  // VMULAx.xyz ACC, vf5, vf2x
    V(0x4bc230bdu, v0);  // VMADDAy.xyz ACC, vf6, vf2y
    V(0x4bc2388au, v0);  // VMADDz.xyz vf2, vf7, vf2z
    V(0x4bc329bcu, v1);  // VMULAx.xyz ACC, vf5, vf3x
    V(0x4bc330bdu, v1);  // VMADDAy.xyz ACC, vf6, vf3y
    V(0x4bc338cau, v1);  // VMADDz.xyz vf3, vf7, vf3z
L_4b034c:;
    LQC(12, ra.w() + 0x3e30);
    goto L_4b0030;
L_4b035c:;
    set32(a1, a1.w() >> 7);
    SB(s6.w() + 0x1f, a2.w());
    a1.lo = static_cast<int64_t>(a1.lo) < 1 ? 1 : 0;
    set32(a2, a2.w() << 1);
    set32(at, LW(ra.w() + 0x3f94));
    set32(a2, a2.w() + s0.w());
    a2.lo = LHU(a2.w() + 0x24);
    set32(a1, a1.w() << 15);
    set32(v0, ra.w() + 0x1ffe);
    a1.lo = a1.lo | t9.lo;
    {
        const bool c = at.lo == v0.lo;
        SH(s6.w() + 0x16, a2.w());
        if (c) goto L_4b0000;
    }
    SH(at.w() + 0x0, a1.w());
    set32(v0, at.w() + 0x2);
    SW(ra.w() + 0x3f94, v0.w());
    goto L_4b0000;
L_4b039c:;
    V(0x4be00a5bu, zero);  // VMULw.xyzw vf9, vf1, vf0w
    LQC(4, t7.w() + 0x30);
    LQC(1, t7.w() + 0x0);
    LQC(2, t7.w() + 0x10);
    LQC(3, t7.w() + 0x20);
    LQC(5, s0.w() + 0x80);
    LQC(6, s0.w() + 0x90);
    V(0x4bc4085bu, a0);  // VMULw.xyz vf1, vf1, vf4w
    V(0x4bc4109bu, a0);  // VMULw.xyz vf2, vf2, vf4w
    V(0x4bc418dbu, a0);  // VMULw.xyz vf3, vf3, vf4w
    V(0x4bd8212cu, t8);  // VSUB.xyz vf4, vf4, vf24
    V(0x4be161bcu, at);  // VMULAx.xyzw ACC, vf12, vf1x
    V(0x4be168bdu, at);  // VMADDAy.xyzw ACC, vf13, vf1y
    V(0x4be1704au, at);  // VMADDz.xyzw vf1, vf14, vf1z
    V(0x4bd8211bu, t8);  // VMULw.xyz vf4, vf4, vf24w
    V(0x4be261bcu, v0);  // VMULAx.xyzw ACC, vf12, vf2x
    V(0x4be268bdu, v0);  // VMADDAy.xyzw ACC, vf13, vf2y
    V(0x4be2708au, v0);  // VMADDz.xyzw vf2, vf14, vf2z
    LQC(7, s0.w() + 0xa0);
    V(0x4be361bcu, v1);  // VMULAx.xyzw ACC, vf12, vf3x
    V(0x4be368bdu, v1);  // VMADDAy.xyzw ACC, vf13, vf3y
    V(0x4be370cau, v1);  // VMADDz.xyzw vf3, vf14, vf3z
    LQC(8, s0.w() + 0xb0);
    V(0x4be461bcu, a0);  // VMULAx.xyzw ACC, vf12, vf4x
    V(0x4be468bdu, a0);  // VMADDAy.xyzw ACC, vf13, vf4y
    V(0x4be470beu, a0);  // VMADDAz.xyzw ACC, vf14, vf4z
    V(0x4be0790bu, zero);  // VMADDw.xyzw vf4, vf15, vf0w
    V(0x4be509bcu, a1);  // VMULAx.xyzw ACC, vf1, vf5x
    V(0x4be510bdu, a1);  // VMADDAy.xyzw ACC, vf2, vf5y
    V(0x4be518beu, a1);  // VMADDAz.xyzw ACC, vf3, vf5z
    V(0x4be0214bu, zero);  // VMADDw.xyzw vf5, vf4, vf0w
    V(0x4be609bcu, a2);  // VMULAx.xyzw ACC, vf1, vf6x
    V(0x4be610bdu, a2);  // VMADDAy.xyzw ACC, vf2, vf6y
    V(0x4be618beu, a2);  // VMADDAz.xyzw ACC, vf3, vf6z
    V(0x4be0218bu, zero);  // VMADDw.xyzw vf6, vf4, vf0w
    V(0x4bc529ffu, a1);  // VCLIP.xyz ACC, vf5, vf5
    V(0x4be709bcu, a3);  // VMULAx.xyzw ACC, vf1, vf7x
    V(0x4be710bdu, a3);  // VMADDAy.xyzw ACC, vf2, vf7y
    V(0x4be718beu, a3);  // VMADDAz.xyzw ACC, vf3, vf7z
    V(0x4be021cbu, zero);  // VMADDw.xyzw vf7, vf4, vf0w
    V(0x4bc631ffu, a2);  // VCLIP.xyz ACC, vf6, vf6
    V(0x4be809bcu, t0);  // VMULAx.xyzw ACC, vf1, vf8x
    V(0x4be810bdu, t0);  // VMADDAy.xyzw ACC, vf2, vf8y
    V(0x4be818beu, t0);  // VMADDAz.xyzw ACC, vf3, vf8z
    V(0x4be0220bu, zero);  // VMADDw.xyzw vf8, vf4, vf0w
    V(0x4bc739ffu, a3);  // VCLIP.xyz ACC, vf7, vf7
    V(0x4b95296au, s5);  // VMUL.xy vf5, vf5, vf21
    V(0x4b9531aau, s5);  // VMUL.xy vf6, vf6, vf21
    V(0x4bc841ffu, t0);  // VCLIP.xyz ACC, vf8, vf8
    V(0x4b9539eau, s5);  // VMUL.xy vf7, vf7, vf21
    V(0x4b95422au, s5);  // VMUL.xy vf8, vf8, vf21
    LQC(10, s0.w() + 0xc0);
    LQC(11, s0.w() + 0xd0);
    V(0x48419000u, at);  // CFC2 at, vi18
    V(0x4bc529ffu, a1);  // VCLIP.xyz ACC, vf5, vf5
    V(0x4bc631ffu, a2);  // VCLIP.xyz ACC, vf6, vf6
    V(0x4bc739ffu, a3);  // VCLIP.xyz ACC, vf7, vf7
    V(0x4bc841ffu, t0);  // VCLIP.xyz ACC, vf8, vf8
    V(0x4bea09bcu, t2);  // VMULAx.xyzw ACC, vf1, vf10x
    V(0x4bea10bdu, t2);  // VMADDAy.xyzw ACC, vf2, vf10y
    V(0x4bea18beu, t2);  // VMADDAz.xyzw ACC, vf3, vf10z
    V(0x4be0214bu, zero);  // VMADDw.xyzw vf5, vf4, vf0w
    V(0x48439000u, v1);  // CFC2 v1, vi18
    LQC(7, s0.w() + 0xe0);
    LQC(8, s0.w() + 0xf0);
    V(0x4beb09bcu, t3);  // VMULAx.xyzw ACC, vf1, vf11x
    V(0x4beb10bdu, t3);  // VMADDAy.xyzw ACC, vf2, vf11y
    V(0x4beb18beu, t3);  // VMADDAz.xyzw ACC, vf3, vf11z
    V(0x4be0218bu, zero);  // VMADDw.xyzw vf6, vf4, vf0w
    V(0x4bc529ffu, a1);  // VCLIP.xyz ACC, vf5, vf5
    V(0x4be709bcu, a3);  // VMULAx.xyzw ACC, vf1, vf7x
    V(0x4be710bdu, a3);  // VMADDAy.xyzw ACC, vf2, vf7y
    V(0x4be718beu, a3);  // VMADDAz.xyzw ACC, vf3, vf7z
    V(0x4be021cbu, zero);  // VMADDw.xyzw vf7, vf4, vf0w
    V(0x4bc631ffu, a2);  // VCLIP.xyz ACC, vf6, vf6
    V(0x4be809bcu, t0);  // VMULAx.xyzw ACC, vf1, vf8x
    V(0x4be810bdu, t0);  // VMADDAy.xyzw ACC, vf2, vf8y
    V(0x4be818beu, t0);  // VMADDAz.xyzw ACC, vf3, vf8z
    V(0x4be0220bu, zero);  // VMADDw.xyzw vf8, vf4, vf0w
    V(0x4bc739ffu, a3);  // VCLIP.xyz ACC, vf7, vf7
    V(0x4b95296au, s5);  // VMUL.xy vf5, vf5, vf21
    V(0x4b9531aau, s5);  // VMUL.xy vf6, vf6, vf21
    V(0x4bc841ffu, t0);  // VCLIP.xyz ACC, vf8, vf8
    V(0x4b9539eau, s5);  // VMUL.xy vf7, vf7, vf21
    set32(a1, at.w() >> 6);
    V(0x4b95422au, s5);  // VMUL.xy vf8, vf8, vf21
    set32(a2, at.w() >> 12);
    set32(a3, at.w() >> 18);
    at.lo = at.lo & a1.lo;
    a2.lo = a2.lo & a3.lo;
    V(0x48429000u, v0);  // CFC2 v0, vi18
    at.lo = at.lo & a2.lo;
    V(0x4bc529ffu, a1);  // VCLIP.xyz ACC, vf5, vf5
    V(0x4bc631ffu, a2);  // VCLIP.xyz ACC, vf6, vf6
    set32(a1, v0.w() >> 6);
    V(0x4bc739ffu, a3);  // VCLIP.xyz ACC, vf7, vf7
    set32(a2, v0.w() >> 12);
    V(0x4bc841ffu, t0);  // VCLIP.xyz ACC, vf8, vf8
    set32(a3, v0.w() >> 18);
    v0.lo = v0.lo & a1.lo;
    a2.lo = a2.lo & a3.lo;
    v0.lo = v0.lo & a2.lo;
    at.lo = at.lo & v0.lo;
    at.lo = at.lo & 0x3f;
    {
        const bool c = at.lo != zero.lo;
        V(0x48449000u, a0);  // CFC2 a0, vi18
        if (c) goto L_4afce0;
    }
    V(0x4be0485bu, zero);  // VMULw.xyzw vf1, vf9, vf0w
    v1.lo = v1.lo | a0.lo;
    t6.lo = static_cast<int64_t>(v1.lo) < 1 ? 1 : 0;
    goto L_4afdf8;
L_4b0574:;
    set32(s2, LW(s2.w() + 0x4));
    set32(s5, s5.w() + -0x8);
    set32(v1, LW(s0.w() + 0x0));
    a0.lo = LBU(s0.w() + 0xc);
    SQC(sp.w() + 0x50, 3);
    goto L_4b05ec;
L_4b0594:;
    set32(s2, LW(s2.w() + 0x4));
    set32(s5, s5.w() + -0x8);
    set32(v1, LW(s0.w() + 0x0));
    a0.lo = LBU(s0.w() + 0xc);
    SQC(sp.w() + 0x40, 3);
    goto L_4b05ec;
L_4b05b4:;
    set32(s3, LW(s3.w() + 0x4));
    set32(s5, s5.w() + -0x8);
    set32(v1, LW(s0.w() + 0x4));
    a0.lo = LBU(s0.w() + 0xd);
    SQC(sp.w() + 0x40, 3);
    goto L_4b05ec;
L_4b05d4:;
    set32(s4, LW(s4.w() + 0x4));
    set32(s5, s5.w() + -0x8);
    set32(v1, LW(s0.w() + 0x8));
    a0.lo = LBU(s0.w() + 0xe);
L_4b05ec:;
    set32(at, LW(ra.w() + 0x3f9c));
    set32(v0, ra.w() + 0x3c00);
    {
        const bool c = at.lo == v0.lo;
        set32(v0, LW(s0.w() + 0x1c));
        if (c) goto L_4affc0;
    }
    SW(at.w() + 0x8, v1.w());
    set32(t3, t3.w() + 0x1);
    SW(at.w() + 0xc, a0.w());
    SW(at.w() + 0x4, v0.w());
    t0.lo = at.lo + zero.lo;
    set32(at, at.w() + 0x10);
    SW(ra.w() + 0x3f9c, at.w());
    goto L_4affc0;
L_4b0624:;
    LQC(5, ra.w() + 0x3f40);
    LQC(6, ra.w() + 0x3f50);
    LQC(7, ra.w() + 0x3f60);
    LQC(8, ra.w() + 0x3f70);
    V(0x4be129bcu, at);  // VMULAx.xyzw ACC, vf5, vf1x
    V(0x4be130bdu, at);  // VMADDAy.xyzw ACC, vf6, vf1y
    V(0x4be1384au, at);  // VMADDz.xyzw vf1, vf7, vf1z
    V(0x4bd8211bu, t8);  // VMULw.xyz vf4, vf4, vf24w
    V(0x4be229bcu, v0);  // VMULAx.xyzw ACC, vf5, vf2x
    V(0x4be230bdu, v0);  // VMADDAy.xyzw ACC, vf6, vf2y
    V(0x4be2388au, v0);  // VMADDz.xyzw vf2, vf7, vf2z
    V(0x4be329bcu, v1);  // VMULAx.xyzw ACC, vf5, vf3x
    V(0x4be330bdu, v1);  // VMADDAy.xyzw ACC, vf6, vf3y
    V(0x4be338cau, v1);  // VMADDz.xyzw vf3, vf7, vf3z
    V(0x4be429bcu, a0);  // VMULAx.xyzw ACC, vf5, vf4x
    V(0x4be430bdu, a0);  // VMADDAy.xyzw ACC, vf6, vf4y
    V(0x4be438beu, a0);  // VMADDAz.xyzw ACC, vf7, vf4z
    V(0x4be0410bu, zero);  // VMADDw.xyzw vf4, vf8, vf0w
    goto L_4b0078;
L_4b067c:;
    V(0x4b11897cu, s1);  // VFTOI0.x vf17, vf17
    set32(at, LW(ra.w() + 0x3fa0));
    set32(v0, LW(ra.w() + 0x3f90));
    set32(v1, s5.w() + -0x1000);
    set32(a0, LW(ra.w() + 0x3fa4));
    v1.lo = v1.lo & 0xfff;
    SQ(at.w() + 0x0, zero);
    set32(a1, at.w() + 0x10);
    SW(ra.w() + 0x3fa0, a1.w());
    V(0x48258800u, a1);  // QMFC2 a1, vf17
    SW(a0.w() + 0x0, a1.w());
    set32(a0, a0.w() + 0x4);
    SW(ra.w() + 0x3fa4, a0.w());
    set32(a1, v0.w() + -0x2000);
    {
        const bool c = v1.lo == zero.lo;
        SW(at.w() + 0x0, s0.w());
        if (c) goto L_4afc68;
    }
    a1.lo = a1.lo & 0xfff;
    SB(at.w() + 0xf, t3.w());
    SH(at.w() + 0x8, a1.w());
    {
        const bool c = s2.lo == zero.lo;
        v1.lo = zero.lo + zero.lo;
        if (c) goto L_4b0704;
    }
L_4b06dc:;
    set32(a0, LW(s2.w() + 0x0));
    set32(s2, LW(s2.w() + 0x4));
    SW(v0.w() + 0x0, a0.w());
    set32(v0, v0.w() + 0x4);
    {
        const bool c = s2.lo != zero.lo;
        set32(v1, v1.w() + 0x1);
        if (c) goto L_4b06dc;
    }
    SB(at.w() + 0xc, v1.w());
L_4b0704:;
    {
        const bool c = s3.lo == zero.lo;
        v1.lo = zero.lo + zero.lo;
        if (c) goto L_4b0734;
    }
L_4b070c:;
    set32(a0, LW(s3.w() + 0x0));
    set32(s3, LW(s3.w() + 0x4));
    SW(v0.w() + 0x0, a0.w());
    set32(v0, v0.w() + 0x4);
    {
        const bool c = s3.lo != zero.lo;
        set32(v1, v1.w() + 0x1);
        if (c) goto L_4b070c;
    }
    SB(at.w() + 0xd, v1.w());
L_4b0734:;
    {
        const bool c = s4.lo == zero.lo;
        v1.lo = zero.lo + zero.lo;
        if (c) goto L_4b0764;
    }
L_4b073c:;
    set32(a0, LW(s4.w() + 0x0));
    set32(s4, LW(s4.w() + 0x4));
    SW(v0.w() + 0x0, a0.w());
    set32(v0, v0.w() + 0x4);
    {
        const bool c = s4.lo != zero.lo;
        set32(v1, v1.w() + 0x1);
        if (c) goto L_4b073c;
    }
    SB(at.w() + 0xe, v1.w());
L_4b0764:;
    SW(ra.w() + 0x3f90, v0.w());
    goto L_4afc68;
l_done:;
L_4b076c:
    set32(v0, ra.w() + 0x0);
    set32(a0, 0x10010000u);
    set32(at, sp.w() - v0.w());
    SW(0x1000d080u, v0.w());
    set32(v1, s8.w() - at.w());
    SW(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    if (v1.lo == zero.lo) goto L_4b07a4;
    SW(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    SW(a0.w() + -0x3000, v1.w());
    set32(ra, LV(0x004b07a4u));
    wait_d8_call(true);
L_4b07a4:;
    set32(at, ra.w() + 0x3800);
    set32(v0, LW(ra.w() + 0x3f9c));
    {
        const bool c = at.lo == v0.lo;
        set32(v1, LW(ra.w() + 0x3f90));
        if (c) goto L_4b07dc;
    }
L_4b07b4:;
    set32(a0, LW(at.w() + 0x0));
    set32(at, at.w() + 0x10);
    SW(v1.w() + 0x0, a0.w());
    {
        const bool c = at.lo != v0.lo;
        set32(v1, v1.w() + 0x4);
        if (c) goto L_4b07b4;
    }
    SW(ra.w() + 0x3f90, v1.w());
L_4b07dc:;
    set32(at, LW(ra.w() + 0x3fa8));
    SQ(at.w() + 0x0, zero);
    set32(v0, 0x20000000u);
    SW(at.w() + 0x0, v0.w());
    SW(at.w() + 0x4, s8.w());
    set32(at, LW(ra.w() + 0x3fa0));
    SQ(at.w() + 0x0, zero);
    SW(LV(0x001e10e8u), s8.w());
    set32(a0, 0x10010000u);
    a1.lo = zero.lo | 0x100;
    s0.lo = LHU(ra.w() + 0x3f90);
    s1.lo = LHU(ra.w() + 0x3f9c);
    s2.lo = LHU(ra.w() + 0x3f98);
    s3.lo = LHU(ra.w() + 0x3f94);
    set32(s0, s0.w() + -0x2000);
    set32(s1, s1.w() + -0x3800);
    set32(s2, s2.w() + -0x3400);
    set32(s3, s3.w() + -0x1800);
    SW(LV(0x001e0f6cu), s0.w());
    SW(LV(0x001e0f74u), s1.w());
    SW(LV(0x001e0f78u), s2.w());
    SW(LV(0x001e0f70u), s3.w());
    set32(at, ra.w() + 0x800);
    set32(v0, LV(0x00242080u));
    set32(v1, zero.w() + 0x80);
    SW(0x1000d080u, at.w());
    SW(0x1000d010u, v0.w());
    SW(0x1000d020u, v1.w());
    SW(0x1000d000u, a1.w());
    set32(ra, LV(0x004b086cu));
    wait_d8_call(true);
    set32(at, ra.w() + 0x2000);
    set32(v0, LV(0x00240880u));
    set32(s0, s0.w() + 0xc);
    SW(a0.w() + -0x2f80, at.w());
    set32(s0, s0.w() >> 4);
    {
        const bool c = s0.lo == zero.lo;
        SW(a0.w() + -0x2ff0, v0.w());
        if (c) goto L_4b089c;
    }
    SW(a0.w() + -0x2fe0, s0.w());
    SW(a0.w() + -0x3000, a1.w());
    set32(ra, LV(0x004b089cu));
    wait_d8_call(true);
L_4b089c:;
    set32(at, ra.w() + 0x3800);
    set32(v0, LV(0x00242880u));
    set32(v1, s1.w() >> 4);
    {
        const bool c = v1.lo == zero.lo;
        SW(a0.w() + -0x2f80, at.w());
        if (c) goto L_4b08cc;
    }
    SW(a0.w() + -0x2ff0, v0.w());
    SW(a0.w() + -0x2fe0, v1.w());
    SW(a0.w() + -0x3000, a1.w());
    set32(ra, LV(0x004b08ccu));
    wait_d8_call(true);
L_4b08cc:;
    set32(at, ra.w() + 0x3400);
    set32(v0, LV(0x00242c80u));
    set32(v1, s2.w() + 0xe);
    SW(a0.w() + -0x2f80, at.w());
    set32(v1, v1.w() >> 4);
    {
        const bool c = v1.lo == zero.lo;
        SW(a0.w() + -0x2ff0, v0.w());
        if (c) goto L_4b08fc;
    }
    SW(a0.w() + -0x2fe0, v1.w());
    SW(a0.w() + -0x3000, a1.w());
    set32(ra, LV(0x004b08fcu));
    wait_d8_call(true);
L_4b08fc:;
    set32(at, ra.w() + 0x1800);
    set32(v0, LV(0x00241880u));
    set32(v1, s3.w() + 0xe);
    SW(a0.w() + -0x2f80, at.w());
    set32(v1, v1.w() >> 4);
    {
        const bool c = v1.lo == zero.lo;
        SW(a0.w() + -0x2ff0, v0.w());
        if (c) goto L_4b092c;
    }
    SW(a0.w() + -0x2fe0, v1.w());
    SW(a0.w() + -0x3000, a1.w());
    set32(ra, LV(0x004b092cu));
    wait_d8_call(false);
L_4b092c:;
    set32(at, 0x70000000u);
    ra.lo = LD(0x70003ff8u);
    s8.lo = LD(0x70003ff0u);
    sp.lo = LD(0x70003fe8u);
    s7.lo = LD(0x70003fe0u);
    s6.lo = LD(0x70003fd8u);
    s5.lo = LD(0x70003fd0u);
    s4.lo = LD(0x70003fc8u);
    s3.lo = LD(0x70003fc0u);
    s2.lo = LD(0x70003fb8u);
    s1.lo = LD(0x70003fb0u);
    s0.lo = LD(0x70003fa8u);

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
    this->t4 = t4;
    this->t5 = t5;
    this->t6 = t6;
    this->t7 = t7;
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
    this->ra = ra;
}

// ---- (native tie records T3) the cull's decision alone: the classes and instances as classes() takes them, the same tests on the
// same VU0 copy (its registers as setup() leaves them), the LOD's choice, the clip test; nothing written but `out` and the copy
// (the caller keeps the copy). The lists' room and the pass's maximum counted as the cull counts them. ----
// `view`: another view than memory's (its registers in the copy already); the class's LOD distances scaled as view_lod_patch scales them
void Cull::decide(std::vector<TieDecision>& out, const TieView* view) {
    Q128 at = this->at, v0 = this->v0, v1 = this->v1, a0 = this->a0, a1 = this->a1, a2 = this->a2, a3 = this->a3, t0 = this->t0, t1 = this->t1, t2 = this->t2, t3 = this->t3, t4 = this->t4, t5 = this->t5, t6 = this->t6, t7 = this->t7, s0 = this->s0, s1 = this->s1, s2 = this->s2, s3 = this->s3, s4 = this->s4, s5 = this->s5, s6 = this->s6, s7 = this->s7, t8 = this->t8, t9 = this->t9, sp = this->sp, s8 = this->s8, ra = this->ra;
    Q128 zero{};
    // VU0's registers the per-instance test uses, on locals (vu0s.h) while `vl`; the registers it does not write clamped once
    using v::X;
    using v::XY;
    using v::XYZ;
    using v::Y;
    using v::Z;
    v::Fl f;
    bool vl = false;
    const I4 k0 = v::ld(S, 0), r20 = v::ld(S, 20), r22 = v::ld(S, 22), r23 = v::ld(S, 23), r24 = v::ld(S, 24), r25 = v::ld(S, 25),
             r26 = v::ld(S, 26), r27 = v::ld(S, 27);
    const I4 C20 = v::C(r20), C22 = v::C(r22), C23 = v::C(r23), C24 = v::C(r24), C25 = v::C(r25), C26 = v::C(r26), C27 = v::C(r27);
    I4 r1{}, r2{}, r3{}, r4{}, r5{}, r6{}, r7{}, r8{}, r19{}, acc{};
    auto vu_in = [&]() __attribute__((always_inline)) {
        r1 = v::ld(S, 1);
        r2 = v::ld(S, 2);
        r3 = v::ld(S, 3);
        r4 = v::ld(S, 4);
        r5 = v::ld(S, 5);
        r6 = v::ld(S, 6);
        r7 = v::ld(S, 7);
        r8 = v::ld(S, 8);
        r19 = v::ld(S, 19);
        acc = vun::ld4(S.acc);
        vl = true;
    };
    auto vu_out = [&]() __attribute__((always_inline)) {
        v::st(S, 1, r1);
        v::st(S, 2, r2);
        v::st(S, 3, r3);
        v::st(S, 4, r4);
        v::st(S, 5, r5);
        v::st(S, 6, r6);
        v::st(S, 7, r7);
        v::st(S, 8, r8);
        v::st(S, 19, r19);
        vun::st4(S.acc, acc);
        f.into(S);
        vl = false;
    };
    // (the scratchpad as setup() left it: the class count and table, the ties, the matrices, the groups; read, never written)
    uint32_t ncls = LW(ra.w() + 0x3f80), ctab = LW(ra.w() + 0x3f84);
    uint32_t cls_index = 0;
    if (view != nullptr) set32(s1, view->max);
L_4afc68:
    if (ncls == 0) goto l_done;
    --ncls;
    set32(s0, LW(ctab));
    ctab += 4;
    ++cls_index;
    at.lo = LHU(s0.w() + 0x3c);
    set32(v0, 0x50000000u);
    V(0x48a28800u, v0);  // QMTC2 vf17, v0
    set32(t3, zero.w() + 0x0);
    set32(s6, LW(s0.w() + 0x20));
    v0.lo = at.lo & 0x9;
    s7.lo = LHU(s0.w() + 0x3e);
    t5.lo = at.lo & 0x6;
    set32(s6, s6.w() << 5);
    set32(v1, LW(ra.w() + 0x3f88));
    {
        const bool c = v0.lo != zero.lo;
        LQC(16, s0.w() + 0x10);
        if (view != nullptr && view->lod != 1.0f)
            for (int k = 0; k < 3; ++k) S.vf[16].f[k] = std::min(S.vf[16].f[k] * view->lod, 1.0e5f);
        if (c) goto L_4afc68;
    }
    set32(s6, s6.w() + v1.w());
    set32(t5, t5.w() >> 1);
    s2.lo = zero.lo + zero.lo;
    set32(s5, ra.w() + 0x1000);
    set32(s6, s6.w() + -0x20);
    set32(s7, s7.w() << 5);
    set32(s7, s7.w() + s6.w());
    s3.lo = zero.lo + zero.lo;
    {
        const bool c = s6.lo == s7.lo;
        s4.lo = zero.lo + zero.lo;
        if (c) goto L_4afc68;
    }
L_4afce0:;  // (an instance: its bounding sphere's test on the locals)
    if (!vl) vu_in();
    {
        const bool c = s6.lo == s7.lo;
        v0.lo = LBU(s6.w() + 0x3c);
        if (c) {
            vu_out();
            goto L_4afc68;
        }
    }
    r1 = lqv(s6.w() + 0x20);  // LQC2 vf1
    set32(s6, s6.w() + 0x20);
    v0 = eer::pminw(v0, s1);
    at.lo = LBU(s6.w() + 0x11);
    subK<XYZ>(f, r2, v::C(r1), C24);  // VSUB.xyz vf2, vf1, vf24
    v0.lo = v0.lo << 36;
    addK<X>(f, r3, k0, BC<v::w>(r1));  // VADDw.x vf3, vf0, vf1w
    v1.lo = LBU(s6.w() + 0x10);
    r4 = v::from_gpr(v0);  // QMTC2 vf4, v0
    set32(at, at.w() + ra.w());
    subK<Y>(f, r3, k0, BC<v::w>(r1));  // VSUBw.y vf3, vf0, vf1w
    at.lo = LBU(at.w() + 0x3c00);
    r4 = v::put<Y>(r4, _mm_castps_si128(_mm_cvtepi32_ps(r4)));  // VITOF0.y vf4, vf4
    t9.lo = LHU(s6.w() + 0x12);
    mulK<XYZ>(f, acc, C25, BC<v::x>(r2));        // VMULAx.xyz ACC, vf25, vf2x
    maddK<XYZ>(f, acc, acc, C26, BC<v::y>(r2));  // VMADDAy.xyz ACC, vf26, vf2y
    at.lo = at.lo & v1.lo;
    {
        const bool c = at.lo == zero.lo;
        maddK<XYZ>(f, r2, acc, C27, BC<v::z>(r2));  // VMADDz.xyz vf2, vf27, vf2z
        if (c) goto L_4afce0;                       // not in a visible group
    }
    mulK<XY>(f, r8, C22, BC<v::w>(r1));  // VMULw.xy vf8, vf22, vf1w
    set32(at, LW(ra.w() + 0x3f8c));
    subK<Y>(f, r19, v::C(r4), BC<v::w>(r1));  // VSUBw.y vf19, vf4, vf1w
    set32(t7, t9.w() << 6);
    set32(t7, t7.w() + at.w());
    set32(t6, zero.w() + 0x1);
    addK<XY>(f, r1, v::C(r3), BC<v::z>(r2));  // VADDz.xy vf1, vf3, vf2z
    set32(at, ra.w() + 0x1800);
    {
        const bool c = at.lo == s5.lo;
        mulK<XY>(f, r5, C20, BC<v::z>(r2));  // VMULz.xy vf5, vf20, vf2z
        if (c) goto L_4afce0;                // the lists full
    }
    r2 = v::put<XY>(r2, vabs(r2));  // VABS.xy vf2, vf2
    at.lo = LBU(s6.w() + 0x1e);
    if (static_cast<int64_t>(t4.lo) <= 0) goto L_4afce0;
    v::sub<XY>(f, r3, r19, r1);  // VSUB.xy vf3, vf19, vf1
    at.lo = at.lo & 0x4;
    {
        const bool c = at.lo != zero.lo;
        subK<XY>(f, r4, v::C(r1), C23);  // VSUB.xy vf4, vf1, vf23
        if (c) goto L_4afce0;
    }
    v::sub<XY>(f, r6, r2, r8);                       // VSUB.xy vf6, vf2, vf8
    v::add<XY>(f, r8, r2, r8);                       // VADD.xy vf8, vf2, vf8
    r1 = v::put<Z>(r1, vu0l::maxmin<true>(k0, r2));  // VMAX.z vf1, vf0, vf2
    at = v::to_gpr(r3);                              // QMFC2 at, vf3
    v::sub<XY>(f, r7, r5, r6);                       // VSUB.xy vf7, vf5, vf6
    set32(a1, 0x40000000u);
    v::sub<XY>(f, r8, r5, r8);  // VSUB.xy vf8, vf5, vf8
    v0.lo = at.lo << 32;
    {
        const bool c = neg(at);
        a0 = v::to_gpr(r4);  // QMFC2 a0, vf4
        if (c) goto L_4afce0;
    }
    {
        const bool c = !neg(v0);
        r1 = v::put<XY>(r1, mr32(r1));  // VMR32.xy vf1, vf1
        if (c) goto L_4afce0;
    }
    r19 = v::put<Y>(r19, ftoi<4>(r3));  // VFTOI4.y vf19, vf3
    v0 = v::to_gpr(r7);                  // QMFC2 v0, vf7
    a1.lo = a1.lo + a1.lo;
    v1 = v::to_gpr(r8);  // QMFC2 v1, vf8
    a0.lo = a0.lo ^ a1.lo;
    {
        const bool c = neg(v0);
        v0.lo = v0.lo << 32;
        if (c) goto L_4afce0;
    }
    {
        const bool c = neg(v0);
        v1.lo = v1.lo | a0.lo;
        if (c) goto L_4afce0;
    }
    vu_out();  // (drawn or clipped: on the copy from here)
    {
        const bool c = neg(v1);
        v1.lo = v1.lo << 32;
        if (c) goto L_4b039c;
    }
    if (neg(v1)) goto L_4b039c;
L_4afdf8:;
    V(0x4a8b097cu, t3);  // VFTOI0.y vf11, vf1
    v1.lo = zero.lo | 0xffff;
    V(0x4bc18085u, at);  // VSUBy.xyz vf2, vf16, vf1y
    V(0x4b1808dbu, t8);  // VMULw.x vf3, vf1, vf24w
    at.lo = LBU(s6.w() + 0x1e);
    V(0x4a9202bcu, s2);  // VADDA.y ACC, vf0, vf18
    v0.lo = LHU(s6.w() + 0x1a);
    V(0x4a920908u, s2);  // VMADDx.y vf4, vf1, vf18x
    at.lo = at.lo & 0x1;
    {
        const bool c = at.lo != zero.lo;
        V(0x48295800u, t1);  // QMFC2 t1, vf11
        if (c) {}
    }
L_4afe50:;
    V(0x48221000u, v0);  // QMFC2 v0, vf2
    set32(t4, t4.w() + -0x1);
    V(0x482a9800u, t2);  // QMFC2 t2, vf19
    {
        TieDecision d{};
        d.cls = cls_index - 1;
        d.inst = (s6.w() - LW(ra.w() + 0x3f88)) / 0x20u;
        d.matrix = t9.w();
        at.lo = v0.lo << 32;
        v1 = eer::prot3w(v0);
        if (!neg(at)) {  // (L_4aff40: LOD 0, no morph)
            d.lod = 0;
            V(0x48a00000u, zero);  // QMTC2 vf0, zero
            V(0x4a922116u, s2);    // VMINIz.y vf4, vf4, vf18z
            V(0x4bc000e8u, zero);  // VADD.xyz vf3, vf0, vf0
            V(0x4a2490d1u, a0);    // VMAXy.w vf3, vf18, vf4y
            d.morph = 0;
            d.fade = S.vf[3].u[3];
        } else if (neg(v1)) {  // (L_4aff80: LOD 2)
            d.lod = 2;
            V(0x48a00000u, zero);  // QMTC2 vf0, zero
            V(0x4a922116u, s2);    // VMINIz.y vf4, vf4, vf18z
            V(0x4bc000e8u, zero);  // VADD.xyz vf3, vf0, vf0
            V(0x4a2490d1u, a0);    // VMAXy.w vf3, vf18, vf4y
            d.morph = 0;
            d.fade = S.vf[3].u[3];
        } else if (!neg(v0)) {  // (L_4afee0: LOD 0 morphing)
            d.lod = 0;
            V(0x4a9080c4u, s0);    // VSUBx.y vf3, vf16, vf16x
            V(0x4b0200ecu, v0);    // VSUB.x vf3, vf0, vf2
            V(0x4a922116u, s2);    // VMINIz.y vf4, vf4, vf18z
            V(0x4a831bbcu, v1);    // VDIV Q, vf3x, vf3y
            V(0x4a249111u, a0);    // VMAXy.w vf4, vf18, vf4y
            V(0x4ae000d8u, zero);  // VMULx.yzw vf3, vf0, vf0x
            V(0x4bc00128u, zero);  // VADD.xyz vf4, vf0, vf0
            V(0x4a0003bfu, zero);  // VWAITQ
            V(0x4b0000e0u, zero);  // VADDq.x vf3, vf0
            d.morph = S.vf[3].u[0];
            d.fade = S.vf[4].u[3];
        } else {  // (LOD 1 morphing)
            d.lod = 1;
            V(0x4a5080c5u, s0);    // VSUBy.z vf3, vf16, vf16y
            V(0x4a8200ecu, v0);    // VSUB.y vf3, vf0, vf2
            V(0x4a922116u, s2);    // VMINIz.y vf4, vf4, vf18z
            V(0x4b231bbcu, v1);    // VDIV Q, vf3y, vf3z
            V(0x4a249111u, a0);    // VMAXy.w vf4, vf18, vf4y
            V(0x4ae000d8u, zero);  // VMULx.yzw vf3, vf0, vf0x
            V(0x4bc00128u, zero);  // VADD.xyz vf4, vf0, vf0
            V(0x4a0003bfu, zero);  // VWAITQ
            V(0x4b0000e0u, zero);  // VADDq.x vf3, vf0
            d.morph = S.vf[3].u[0];
            d.fade = S.vf[4].u[3];
        }
        d.clip = t6.lo == 0;
        t1.lo = t1.lo >> 32;
        set32(v0, zero.w() + 0x7f);
        t1 = eer::pminw(t1, v0);
        d.alpha = t1.w();
        out.push_back(d);
        // (the list's room as the cull counts it: an entry a tie on a list, given back for a tie that needs clipping)
        if (!d.clip) set32(s5, s5.w() + 0x8);
    }
    goto L_4afce0;
L_4b039c:;
    V(0x4be00a5bu, zero);  // VMULw.xyzw vf9, vf1, vf0w
    LQC(4, t7.w() + 0x30);
    LQC(1, t7.w() + 0x0);
    LQC(2, t7.w() + 0x10);
    LQC(3, t7.w() + 0x20);
    LQC(5, s0.w() + 0x80);
    LQC(6, s0.w() + 0x90);
    V(0x4bc4085bu, a0);  // VMULw.xyz vf1, vf1, vf4w
    V(0x4bc4109bu, a0);  // VMULw.xyz vf2, vf2, vf4w
    V(0x4bc418dbu, a0);  // VMULw.xyz vf3, vf3, vf4w
    V(0x4bd8212cu, t8);  // VSUB.xyz vf4, vf4, vf24
    V(0x4be161bcu, at);  // VMULAx.xyzw ACC, vf12, vf1x
    V(0x4be168bdu, at);  // VMADDAy.xyzw ACC, vf13, vf1y
    V(0x4be1704au, at);  // VMADDz.xyzw vf1, vf14, vf1z
    V(0x4bd8211bu, t8);  // VMULw.xyz vf4, vf4, vf24w
    V(0x4be261bcu, v0);  // VMULAx.xyzw ACC, vf12, vf2x
    V(0x4be268bdu, v0);  // VMADDAy.xyzw ACC, vf13, vf2y
    V(0x4be2708au, v0);  // VMADDz.xyzw vf2, vf14, vf2z
    LQC(7, s0.w() + 0xa0);
    V(0x4be361bcu, v1);  // VMULAx.xyzw ACC, vf12, vf3x
    V(0x4be368bdu, v1);  // VMADDAy.xyzw ACC, vf13, vf3y
    V(0x4be370cau, v1);  // VMADDz.xyzw vf3, vf14, vf3z
    LQC(8, s0.w() + 0xb0);
    V(0x4be461bcu, a0);  // VMULAx.xyzw ACC, vf12, vf4x
    V(0x4be468bdu, a0);  // VMADDAy.xyzw ACC, vf13, vf4y
    V(0x4be470beu, a0);  // VMADDAz.xyzw ACC, vf14, vf4z
    V(0x4be0790bu, zero);  // VMADDw.xyzw vf4, vf15, vf0w
    V(0x4be509bcu, a1);  // VMULAx.xyzw ACC, vf1, vf5x
    V(0x4be510bdu, a1);  // VMADDAy.xyzw ACC, vf2, vf5y
    V(0x4be518beu, a1);  // VMADDAz.xyzw ACC, vf3, vf5z
    V(0x4be0214bu, zero);  // VMADDw.xyzw vf5, vf4, vf0w
    V(0x4be609bcu, a2);  // VMULAx.xyzw ACC, vf1, vf6x
    V(0x4be610bdu, a2);  // VMADDAy.xyzw ACC, vf2, vf6y
    V(0x4be618beu, a2);  // VMADDAz.xyzw ACC, vf3, vf6z
    V(0x4be0218bu, zero);  // VMADDw.xyzw vf6, vf4, vf0w
    V(0x4bc529ffu, a1);  // VCLIP.xyz ACC, vf5, vf5
    V(0x4be709bcu, a3);  // VMULAx.xyzw ACC, vf1, vf7x
    V(0x4be710bdu, a3);  // VMADDAy.xyzw ACC, vf2, vf7y
    V(0x4be718beu, a3);  // VMADDAz.xyzw ACC, vf3, vf7z
    V(0x4be021cbu, zero);  // VMADDw.xyzw vf7, vf4, vf0w
    V(0x4bc631ffu, a2);  // VCLIP.xyz ACC, vf6, vf6
    V(0x4be809bcu, t0);  // VMULAx.xyzw ACC, vf1, vf8x
    V(0x4be810bdu, t0);  // VMADDAy.xyzw ACC, vf2, vf8y
    V(0x4be818beu, t0);  // VMADDAz.xyzw ACC, vf3, vf8z
    V(0x4be0220bu, zero);  // VMADDw.xyzw vf8, vf4, vf0w
    V(0x4bc739ffu, a3);  // VCLIP.xyz ACC, vf7, vf7
    V(0x4b95296au, s5);  // VMUL.xy vf5, vf5, vf21
    V(0x4b9531aau, s5);  // VMUL.xy vf6, vf6, vf21
    V(0x4bc841ffu, t0);  // VCLIP.xyz ACC, vf8, vf8
    V(0x4b9539eau, s5);  // VMUL.xy vf7, vf7, vf21
    V(0x4b95422au, s5);  // VMUL.xy vf8, vf8, vf21
    LQC(10, s0.w() + 0xc0);
    LQC(11, s0.w() + 0xd0);
    V(0x48419000u, at);  // CFC2 at, vi18
    V(0x4bc529ffu, a1);  // VCLIP.xyz ACC, vf5, vf5
    V(0x4bc631ffu, a2);  // VCLIP.xyz ACC, vf6, vf6
    V(0x4bc739ffu, a3);  // VCLIP.xyz ACC, vf7, vf7
    V(0x4bc841ffu, t0);  // VCLIP.xyz ACC, vf8, vf8
    V(0x4bea09bcu, t2);  // VMULAx.xyzw ACC, vf1, vf10x
    V(0x4bea10bdu, t2);  // VMADDAy.xyzw ACC, vf2, vf10y
    V(0x4bea18beu, t2);  // VMADDAz.xyzw ACC, vf3, vf10z
    V(0x4be0214bu, zero);  // VMADDw.xyzw vf5, vf4, vf0w
    V(0x48439000u, v1);  // CFC2 v1, vi18
    LQC(7, s0.w() + 0xe0);
    LQC(8, s0.w() + 0xf0);
    V(0x4beb09bcu, t3);  // VMULAx.xyzw ACC, vf1, vf11x
    V(0x4beb10bdu, t3);  // VMADDAy.xyzw ACC, vf2, vf11y
    V(0x4beb18beu, t3);  // VMADDAz.xyzw ACC, vf3, vf11z
    V(0x4be0218bu, zero);  // VMADDw.xyzw vf6, vf4, vf0w
    V(0x4bc529ffu, a1);  // VCLIP.xyz ACC, vf5, vf5
    V(0x4be709bcu, a3);  // VMULAx.xyzw ACC, vf1, vf7x
    V(0x4be710bdu, a3);  // VMADDAy.xyzw ACC, vf2, vf7y
    V(0x4be718beu, a3);  // VMADDAz.xyzw ACC, vf3, vf7z
    V(0x4be021cbu, zero);  // VMADDw.xyzw vf7, vf4, vf0w
    V(0x4bc631ffu, a2);  // VCLIP.xyz ACC, vf6, vf6
    V(0x4be809bcu, t0);  // VMULAx.xyzw ACC, vf1, vf8x
    V(0x4be810bdu, t0);  // VMADDAy.xyzw ACC, vf2, vf8y
    V(0x4be818beu, t0);  // VMADDAz.xyzw ACC, vf3, vf8z
    V(0x4be0220bu, zero);  // VMADDw.xyzw vf8, vf4, vf0w
    V(0x4bc739ffu, a3);  // VCLIP.xyz ACC, vf7, vf7
    V(0x4b95296au, s5);  // VMUL.xy vf5, vf5, vf21
    V(0x4b9531aau, s5);  // VMUL.xy vf6, vf6, vf21
    V(0x4bc841ffu, t0);  // VCLIP.xyz ACC, vf8, vf8
    V(0x4b9539eau, s5);  // VMUL.xy vf7, vf7, vf21
    set32(a1, at.w() >> 6);
    V(0x4b95422au, s5);  // VMUL.xy vf8, vf8, vf21
    set32(a2, at.w() >> 12);
    set32(a3, at.w() >> 18);
    at.lo = at.lo & a1.lo;
    a2.lo = a2.lo & a3.lo;
    V(0x48429000u, v0);  // CFC2 v0, vi18
    at.lo = at.lo & a2.lo;
    V(0x4bc529ffu, a1);  // VCLIP.xyz ACC, vf5, vf5
    V(0x4bc631ffu, a2);  // VCLIP.xyz ACC, vf6, vf6
    set32(a1, v0.w() >> 6);
    V(0x4bc739ffu, a3);  // VCLIP.xyz ACC, vf7, vf7
    set32(a2, v0.w() >> 12);
    V(0x4bc841ffu, t0);  // VCLIP.xyz ACC, vf8, vf8
    set32(a3, v0.w() >> 18);
    v0.lo = v0.lo & a1.lo;
    a2.lo = a2.lo & a3.lo;
    v0.lo = v0.lo & a2.lo;
    at.lo = at.lo & v0.lo;
    at.lo = at.lo & 0x3f;
    {
        const bool c = at.lo != zero.lo;
        V(0x48449000u, a0);  // CFC2 a0, vi18
        if (c) goto L_4afce0;
    }
    V(0x4be0485bu, zero);  // VMULw.xyzw vf1, vf9, vf0w
    v1.lo = v1.lo | a0.lo;
    t6.lo = static_cast<int64_t>(v1.lo) < 1 ? 1 : 0;
    goto L_4afdf8;
l_done:;
}


uint64_t g_dec_ns = 0, g_dec_timed = 0;
// (RAC3_PERF_TIE_DECIDE=3, T3 step 2) the wide decision made in the game's own run, from the game's own state and the view alone,
// against the one the widened run's state gave this frame (itself checked against that run's cull); the ties only the wide view has
TieView g_wide_view;
std::vector<TieDecision> g_wide_dec;
bool g_wide_kept = false;
uint64_t g_wide_frames = 0, g_wide_ties = 0, g_wide_differ = 0, g_wide_frames_differ = 0, g_wide_only = 0, g_wide_other = 0;
void wide_check(const std::vector<TieDecision>& w, const std::vector<TieDecision>& own) {
    uint64_t differ = w.size() > g_wide_dec.size() ? w.size() - g_wide_dec.size() : g_wide_dec.size() - w.size();
    for (size_t k = 0; k < w.size() && k < g_wide_dec.size(); ++k)
        if (!(w[k] == g_wide_dec[k])) {
            if (differ++ == 0 && g_wide_frames_differ < 8)
                std::fprintf(stderr, "[tie decide] wide, tie %zu: class %u inst %u LOD %d clip %d alpha %x morph %08x | widened run: class %u inst %u LOD %d clip %d alpha %x morph %08x\n",
                             k, w[k].cls, w[k].inst, w[k].lod, w[k].clip, w[k].alpha, w[k].morph, g_wide_dec[k].cls, g_wide_dec[k].inst,
                             g_wide_dec[k].lod, g_wide_dec[k].clip, g_wide_dec[k].alpha, g_wide_dec[k].morph);
        }
    ++g_wide_frames;
    g_wide_ties += w.size();
    g_wide_differ += differ;
    if (differ != 0) ++g_wide_frames_differ;
    // (both lists in the records' order: merged by instance)
    std::vector<std::pair<uint32_t, uint8_t>> o;
    o.reserve(own.size());
    for (const TieDecision& d : own) o.emplace_back(d.inst, d.lod);
    std::sort(o.begin(), o.end());
    for (const TieDecision& d : w) {
        const auto it = std::lower_bound(o.begin(), o.end(), std::make_pair(d.inst, uint8_t{0}));
        if (it == o.end() || it->first != d.inst) ++g_wide_only;
        else if (it->second != d.lod) ++g_wide_other;
    }
}

// (RAC3_PERF_TIE_DECIDE=2) the decision against what the cull left in the scratchpad: its classes' records (0x800.., 16 bytes: the
// class, +0x8 its words' offset from 0x2000, +0xc..+0xe its LOD lists' counts), the lists' words (LIFO a list, the matrix's packet
// slot in bits 12..24 not compared), the ties to clip (0x3800.., 16 bytes, the word at +0x0, in their order)
uint64_t g_dec_frames = 0, g_dec_ties = 0, g_dec_differ = 0, g_dec_frames_differ = 0;
void decide_check(const std::vector<TieDecision>& dec) {
    constexpr uint32_t kMask = ~(0x1fffu << 12);
    const uint32_t ctab = LV(0x0023c580u), ncls = LW(LV(0x001e0f50u));
    std::vector<std::vector<uint32_t>> want(ncls * 3);
    std::vector<uint32_t> want_clip;
    for (const TieDecision& d : dec) {
        const uint32_t w = (d.matrix | (d.alpha << 25)) & kMask;
        if (d.clip) want_clip.push_back(w);
        else if (d.cls < ncls) want[d.cls * 3 + d.lod].push_back(w);
    }
    uint64_t differ = 0;
    const uint32_t recs_end = LW(SPR + 0x3fa0);
    uint32_t ci = 0;
    for (uint32_t r = SPR + 0x800; r < recs_end && ci < ncls; r += 0x10, ++ci) {
        const uint32_t cls = LW(r), flags = LHU(cls + 0x3c);
        if (cls != LW(ctab + 4 * ci)) ++differ;
        if ((flags & 0x9) != 0) continue;  // (a class the cull skips: its record's lists are the class before's)
        uint32_t w = SPR + 0x2000 + (LHU(r + 0x8) & 0xfff);
        for (int l = 0; l < 3; ++l) {
            const std::vector<uint32_t>& x = want[ci * 3 + l];
            const uint32_t n = LBU(r + 0xc + l);
            if (n != x.size()) {
                ++differ;
                if (g_dec_differ < 8) std::fprintf(stderr, "[tie decide] class %u LOD %d: the cull %u ties, the decision %zu\n", ci, l, n, x.size());
            }
            for (uint32_t k = 0; k < n && k < x.size(); ++k)
                if ((LW(w + 4 * k) & kMask) != x[x.size() - 1 - k]) ++differ;
            w += 4 * n;
        }
    }
    const uint32_t clip_end = LW(SPR + 0x3f9c);
    const uint32_t nclip = (clip_end - (SPR + 0x3800)) / 0x10;
    if (nclip != want_clip.size()) {
        ++differ;
        if (g_dec_differ < 8) std::fprintf(stderr, "[tie decide] to clip: the cull %u, the decision %zu\n", nclip, want_clip.size());
    }
    for (uint32_t k = 0; k < nclip && k < want_clip.size(); ++k)
        if ((LW(SPR + 0x3800 + 0x10 * k) & kMask) != want_clip[k]) ++differ;
    ++g_dec_frames;
    g_dec_ties += dec.size();
    g_dec_differ += differ;
    if (differ != 0) ++g_dec_frames_differ;
}

}  // namespace

void tie_decide_report() {
    if (g_dec_frames == 0) return;
    std::fprintf(stderr, "[tie decide] %llu passes, %llu ties decided; %llu differences from the cull (in %llu passes)\n",
                 static_cast<unsigned long long>(g_dec_frames), static_cast<unsigned long long>(g_dec_ties),
                 static_cast<unsigned long long>(g_dec_differ), static_cast<unsigned long long>(g_dec_frames_differ));
    std::fprintf(stderr, "[tie decide] %.1f us a decision\n", g_dec_timed != 0 ? g_dec_ns / 1000.0 / g_dec_timed : 0.0);
    if (g_wide_frames != 0)
        std::fprintf(stderr, "[tie decide] wide from the own state: %llu frames, %llu ties; %llu differences from the widened run (in %llu frames); %.1f%% only in the wide view, %.1f%% at another LOD\n",
                     static_cast<unsigned long long>(g_wide_frames), static_cast<unsigned long long>(g_wide_ties), static_cast<unsigned long long>(g_wide_differ),
                     static_cast<unsigned long long>(g_wide_frames_differ), 100.0 * g_wide_only / std::max<uint64_t>(g_wide_ties, 1), 100.0 * g_wide_other / std::max<uint64_t>(g_wide_ties, 1));
}

// The pass 0x4af6d0: the tie programs' register set (packet_ad 0x47, 0x5340b), the relight list's word (0x1d4bb0), the data cache
// flushed; the cull; 0x4af5e0; the cache flushed again; 0x4b2aa0; VU0's microcode (vif0_send 0x1159b0); 0x4b0990 (its VU0 micro
// programs) and 0x4b1d60; VU0's microcode again (0x100ae0); the pass's end part (0x20 qw from 0x1da420) into the packet. The callees
// as the level's generated functions (the helpers as its entries, src/game/level_entries.h), the registers as the generated pass
// hands them to its callees and back. The cull itself: the port, or (VU0 busy at the cull: a micro program running) the generated
// cull.
bool tie_pass(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0,
              float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19, eer::TrRet& out) {
    using eer::g_xr;
    for (const TrFn fn : g_tie_callee)
        if (fn == nullptr) return false;
    if (eer::spr_at(SPR) == nullptr) return false;
    S.in();
    const bool live = S.live;
    S.live = false;  // (nothing done on the copy: VU0's registers as they are)
    if (!live) return false;
    // (native tie records T1, RAC3_PERF_TIE_REST_HAND) the pass's other callees by hand where the level's routines are level 1's
    const bool rest = tie_rest_on() && tie_rest_here();
    TrFn const c4af5e0 = rest ? tie_rest_fn(0x004af5e0u) : g_tie_callee[0], c4b2aa0 = rest ? tie_rest_fn(0x004b2aa0u) : g_tie_callee[1],
               c4b0990 = rest ? tie_rest_fn(0x004b0990u) : g_tie_callee[2], c4b1d60 = rest ? tie_rest_fn(0x004b1d60u) : g_tie_callee[3],
               c4afa28 = g_tie_callee[4];
    Q128 zero, at = g_xr[1], v0, v1 = g_xr[3], a0, a1, a2, a3, t0, t1, t2, t3, t4 = g_xr[12], t5 = g_xr[13], t6 = g_xr[14], t7 = g_xr[15],
               s0 = g_xr[16], s1 = g_xr[17], s2 = g_xr[18], s3 = g_xr[19], s4 = g_xr[20], s5 = g_xr[21], s6 = g_xr[22], s7 = g_xr[23], t8 = g_xr[24],
               t9 = g_xr[25], sp, s8 = g_xr[30], ra;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    float fr0 = f0;
    auto call = [&](TrFn fn) {
        const eer::TrRet r = fn(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr0, f12, f13, f14, f15, f16, f17, f18, f19);
        v0.lo = r.v0;
        fr0 = r.f0;
    };
    // all the exchange's registers the pass hands its large callees
    auto hand_all = [&]() {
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
    };
    set32(sp, ee_stack_alloc(16) + 16);
    set32(sp, sp.w() + -0x10);
    set32(a1, 0x5340bu);
    SD(sp.w() + 0x0, ra.lo);
    set32(a0, zero.w() + 0x47);
    set32(ra, LV(0x004af6e8u));
    lve::packet_ad(a0.w(), static_cast<uint64_t>(a1.lo));
    set32(v0, LW(0x001d4bb4u));
    a0.lo = zero.lo + zero.lo;
    SW(0x001d4bb0u, v0.w());
    set32(ra, LV(0x004af6fcu));
    set32(v0, static_cast<uint32_t>(sys_flush_cache(a0.w(), a1.w(), a2.w(), a3.w(), t0.w())));
    set32(ra, LV(0x004af704u));
    hand_all();
    S.in();
    if (!S.live) {  // (VU0 busy at the cull: the generated cull)
        ++g_tie_cull_generated;
        call(c4afa28);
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
        c.setup();
        static const int decide_mode = [] {
            const char* e = std::getenv("RAC3_PERF_TIE_DECIDE");
            return e != nullptr ? std::atoi(e) : 0;
        }();
        std::vector<TieDecision> dec;
        const int view_run = mrpw::view_widen_run();
        if (decide_mode != 0) {
            const vu0l::LState keep = S;
            Cull d = c;
            const auto t0_ = std::chrono::steady_clock::now();
            d.decide(dec);
            g_dec_ns += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0_).count());
            ++g_dec_timed;
            S = keep;
            if (decide_mode == 3 && view_run == 1) {  // (the widened run: its view and its decision kept for the own run)
                g_wide_view.vu = keep;
                g_wide_view.max = c.s1.w();
                g_wide_view.lod = mrpw::view_lod();
                g_wide_dec = dec;
                g_wide_kept = true;
            } else if (decide_mode == 3 && view_run == 2 && g_wide_kept) {
                g_wide_kept = false;
                std::vector<TieDecision> w;
                Cull e = c;
                S = g_wide_view.vu;
                e.decide(w, &g_wide_view);
                S = keep;
                wide_check(w, dec);
            }
        }
        c.classes();
        if (decide_mode >= 2) decide_check(dec);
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
    s1 = g_xr[17];
    s2 = g_xr[18];
    s3 = g_xr[19];
    s4 = g_xr[20];
    s5 = g_xr[21];
    s6 = g_xr[22];
    s7 = g_xr[23];
    t8 = g_xr[24];
    t9 = g_xr[25];
    s8 = g_xr[30];
    // 0x4af5e0
    set32(ra, LV(0x004af70cu));
    g_xr[1] = at;
    g_xr[3] = v1;
    g_xr[12] = t4;
    g_xr[13] = t5;
    g_xr[14] = t6;
    g_xr[15] = t7;
    g_xr[24] = t8;
    g_xr[25] = t9;
    call(c4af5e0);
    at = g_xr[1];
    a1 = g_xr[5];
    a3 = g_xr[7];
    t0 = g_xr[8];
    t1 = g_xr[9];
    t2 = g_xr[10];
    t3 = g_xr[11];
    t4 = g_xr[12];
    t5 = g_xr[13];
    t6 = g_xr[14];
    t7 = g_xr[15];
    t8 = g_xr[24];
    t9 = g_xr[25];
    a0.lo = zero.lo + zero.lo;
    set32(ra, LV(0x004af714u));
    set32(v0, static_cast<uint32_t>(sys_flush_cache(a0.w(), a1.w(), a2.w(), a3.w(), t0.w())));
    set32(ra, LV(0x004af71cu));
    // 0x4b2aa0 (the pass's exchange as the generated pass hands it: t4 not)
    g_xr[1] = at;
    g_xr[3] = v1;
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
    call(c4b2aa0);
    at = g_xr[1];
    a1 = g_xr[5];
    a2 = g_xr[6];
    a3 = g_xr[7];
    t2 = g_xr[10];
    t3 = g_xr[11];
    t5 = g_xr[13];
    t6 = g_xr[14];
    t7 = g_xr[15];
    s0 = g_xr[16];
    s1 = g_xr[17];
    s2 = g_xr[18];
    s3 = g_xr[19];
    s4 = g_xr[20];
    s5 = g_xr[21];
    s6 = g_xr[22];
    s7 = g_xr[23];
    t8 = g_xr[24];
    t9 = g_xr[25];
    s8 = g_xr[30];
    // VU0's microcode; 0x4b0990 (VU0 micro programs); 0x4b1d60
    set32(a0, 0x001159b0u);
    set32(ra, LV(0x004af728u));
    lve::vif0_send(a0.w());
    set32(ra, LV(0x004af730u));
    hand_all();
    call(c4b0990);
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
    s1 = g_xr[17];
    s2 = g_xr[18];
    s3 = g_xr[19];
    s4 = g_xr[20];
    s5 = g_xr[21];
    s6 = g_xr[22];
    s7 = g_xr[23];
    t8 = g_xr[24];
    t9 = g_xr[25];
    s8 = g_xr[30];
    set32(ra, LV(0x004af738u));
    hand_all();
    call(c4b1d60);
    a1 = g_xr[5];
    a2 = g_xr[6];
    a3 = g_xr[7];
    t0 = g_xr[8];
    t1 = g_xr[9];
    t2 = g_xr[10];
    t3 = g_xr[11];
    set32(a0, 0x00100ae0u);
    set32(ra, LV(0x004af744u));
    lve::vif0_send(a0.w());
    // the pass's end part into the packet
    set32(a0, LW(LV(0x001e10e8u)));
    set32(a1, LV(0x001da420u));
    set32(a2, zero.w() + 0x20);
    set32(ra, LV(0x004af75cu));
    lve::mem_copy128(a0.w(), a1.w(), static_cast<int32_t>(a2.w()));
    set32(v0, LW(LV(0x001e10e8u)));
    ra.lo = LD(sp.w() + 0x0);
    set32(v0, v0.w() + 0x20);
    set32(at, (LV(0x001e10e8u) + 0x8000u) & 0xffff0000u);  // (the lui of the store's address: the level's)
    SW(LV(0x001e10e8u), v0.w());
    set32(sp, sp.w() + 0x10);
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
    g_xr[30] = s8;
    ee_stack_free(16);
    out = eer::TrRet{v0.lo, fr0};
    return true;
}

}  // namespace rac3::world_hand
