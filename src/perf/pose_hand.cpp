// The pose 0x439e00 ported by hand (M30a, docs/performance.md "M30a"; see pose.h). Hand-written VU0 code in the game (rac1's
// moby_joints_pose 0x250fe0, native/1.0 src/game/ovl/moby_joints.cpp), kept here in its control flow and its register use: the
// EE's registers as the routine leaves them (all of them, 128 bits: the caller and the next record's skinning read them), its
// memory accesses in the same order. The VU0 operations: the hot loops (the keys' blend, the joints' matrices, the bind) on SIMD
// locals (src/perf/vu0s.h), the others on the copy of VU0's registers (src/perf/vu0l_ops.h, M25's, by their instruction words:
// the same operation by construction). The scratchpad's transfers (D9, toSPR) are done at their kick by the DMAC
// (runtime/kernel/ee_hw.cpp dma_spr: RAM to the scratchpad, its end's interrupt only raised), so the routine's waits on the
// sentinel words find them written; the D9 registers' accesses touch no VU0 state (the copy stays live across them).
//
// The routine (a0 the skinning record, a1 the work area), as its code reads:
//  - vf28 = a1, the caller's s0..s2 parked in vf31..vf29 (back at the end); n = record +0x10 (no joints: the identity at the
//    scratchpad's 0, done);
//  - a toSPR chain at work + 0x1fc0 (three tags: the joints' rest data n qw from +0x18, the first key's +0x24 qw from +0x20 (the
//    chain ended there when +4, the second key, is 0), the second key's +0x34 qw from +0x30) to the scratchpad's 0x2000; the
//    sentinels -1 before each part, waited on;
//  - per joint 0x40 bytes at the scratchpad's 0 (rotation, scale, translation, the second key's translation; +0x2c the parent,
//    +0x3c a list link), the scale keys' lists in the work area (+0x10.., 0x20 a joint);
//  - the two keys blended by t (record +0 .. as vf7; 1 - t in vf6): quaternions (normalised unless +0x12 & 0x400), scales,
//    translations; the blend channels (+8: each its keys by DMA, weighted) and the additive layers (+0xc);
//  - each joint's matrix from its quaternion, scale and translation, under its parent's; then times its bind matrix (DMA'd to
//    the scratchpad's 0x1c00, n * 4 qw from +0x1c).
// Host code (no address of the game: the routine is the same on every level, src/perf/pose.cpp).
#include <perf/pose.h>

#include <perf/vu0s.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac3::pose_hand {

namespace {

using eer::neg;
using eer::Q128;
using eer::set32;
namespace v = vu0s;
using v::I4;

vu0l::LState S;  // the copy of VU0's registers while the routine runs (the game's thread only)

// ---- memory: the RAM's inline path, the scratchpad's, then the accesses' other forms (journal, hardware registers: D9 only) ----
template <class T>
[[gnu::always_inline]] inline T rd(uint32_t a) {
    T x;
    if (eer::ram_rd(a, x)) return x;
    if (const uint8_t* p = eer::spr_at(a)) {
        std::memcpy(&x, p, sizeof(T));
        return x;
    }
    if constexpr (sizeof(T) == 4) return eer::lw_slow(a);
    else if constexpr (sizeof(T) == 8) return eer::ld_slow(a);
    else return eer::rd_slow<T>(a);
}
[[gnu::always_inline]] inline uint32_t LW(uint32_t a) { return rd<uint32_t>(a); }
[[gnu::always_inline]] inline uint32_t LHU(uint32_t a) { return rd<uint16_t>(a); }
[[gnu::always_inline]] inline uint32_t LBU(uint32_t a) { return rd<uint8_t>(a); }
[[gnu::always_inline]] inline uint64_t LD(uint32_t a) { return rd<uint64_t>(a); }
[[gnu::always_inline]] inline Q128 LQ(uint32_t a) {
    Q128 r;
    if (eer::ram_rd(a & ~15u, r)) return r;
    if (const uint8_t* p = eer::spr_at(a & ~15u)) {
        std::memcpy(&r, p, 16);
        return r;
    }
    return eer::lq_slow(a);
}
[[gnu::always_inline]] inline void SW(uint32_t a, uint32_t x) {
    if (eer::ram_wr(a, x)) return;
    if (uint8_t* p = eer::spr_at(a)) {
        std::memcpy(p, &x, 4);
        return;
    }
    eer::sw_slow(a, x);
}
[[gnu::always_inline]] inline void SQ(uint32_t a, const Q128& x) {
    if (eer::ram_wr(a & ~15u, x)) return;
    if (uint8_t* p = eer::spr_at(a & ~15u)) {
        std::memcpy(p, &x, 16);
        return;
    }
    eer::sq_slow(a, x);
}
// a VF register of the copy from / to memory (LQC2 / SQC2)
[[gnu::always_inline]] inline void LQC(int r, uint32_t a) { vu0l::lqc2(S, r, a); }
[[gnu::always_inline]] inline void SQC(uint32_t a, int r) { vu0l::sqc2(S, a, r); }
// a local register from / to memory
[[gnu::always_inline]] inline I4 lqv(uint32_t a) {
    I4 r;
    if (eer::ram_rd(a & ~15u, r)) return r;
    if (const uint8_t* p = eer::spr_at(a & ~15u)) return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
    VUVector t;
    eer::lqc2_slow(t, a);
    return vun::ld4(t);
}
[[gnu::always_inline]] inline void sqv(uint32_t a, I4 x) {
    if (eer::ram_wr(a & ~15u, x)) return;
    if (uint8_t* p = eer::spr_at(a & ~15u)) {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(p), x);
        return;
    }
    alignas(16) VUVector t;
    vun::st4(t, x);
    eer::sqc2_slow(a, t);
}
// the routine's waits on a sentinel word (-1) the transfer overwrites
[[gnu::always_inline]] inline uint32_t wait_word(uint32_t a) {
    uint32_t w;
    do w = LW(a);
    while (w == 0xffffffffu);
    return w;
}
// a VU0 operation by its instruction word on the copy (vu0l_ops.h: the generated code's cop2_k<W>, the same operation)
#define V(word, r) vu0l::op<word>(S, r)

[[noreturn]] void lost() {
    std::fprintf(stderr, "[pose] the copy of VU0's registers was lost inside the pose (a micro program started?)\n");
    std::abort();
}

// ---- the hot loops on locals ----

// The keys' blend, two joints a turn (0x43a260): their quaternions (s16, 1.15) lerped by vf6x / vf7x and normalised (the
// shorter arc: the second key's sign flipped when the dot is negative), their scale keys (vf14 / vf15: the second's times vf5x)
// blended the same way; stored at the joint's +0 / +0x40 (t4). (`at` / `a0` the two keys' quaternions, v0 the joints left.)
void lerp_rotations(Q128& at, Q128& v0, Q128& a0, Q128& a1, Q128& a2, Q128& a3, Q128& t0, Q128& t4, const Q128& zero) {
    if (!S.live) lost();
    v::Fl f;
    const I4 v4 = v::ld(S, 4), v5 = v::ld(S, 5), v6 = v::ld(S, 6), v7 = v::ld(S, 7);
    I4 v8 = v::ld(S, 8), v9 = v::ld(S, 9), v10 = v::ld(S, 10), v11 = v::ld(S, 11), v12 = v::ld(S, 12), v13 = v::ld(S, 13), v14 = v::ld(S, 14),
       v15 = v::ld(S, 15), acc = vun::ld4(S.acc);
    const I4 b5x = v::B<v::x>(v5), b6x = v::B<v::x>(v6), b7x = v::B<v::x>(v7);
    for (;;) {
        a3 = LQ(at.w());
        if (static_cast<int64_t>(v0.lo) <= 0) break;
        set32(v0, v0.w() - 2);
        t0 = LQ(a0.w());
        a1 = eer::psraw(eer::pextlh(a3, zero), 16);
        a2 = eer::psraw(eer::pextlh(t0, zero), 16);
        v8 = v::from_gpr(a1);  // QMTC2 vf8 (the QMTC2s to vf0 between: nothing)
        v9 = v::from_gpr(a2);
        a3 = eer::psraw(eer::pextuh(a3, zero), 16);
        t0 = eer::psraw(eer::pextuh(t0, zero), 16);
        v10 = v::from_gpr(a3);
        v11 = v::from_gpr(t0);
        v::itof15<v::XYZW>(v8, v8);
        v::itof15<v::XYZW>(v9, v9);
        v::itof15<v::XYZW>(v10, v10);
        v::itof15<v::XYZW>(v11, v11);
        v::mul<v::XYZW>(f, v12, v8, v9);                // VMUL.xyzw vf12, vf8, vf9
        v::mul<v::XYZW>(f, v13, v10, v11);              // VMUL.xyzw vf13, vf10, vf11
        v::mulb<v::XYZW>(f, v14, v9, b5x);              // VMULx.xyzw vf14, vf9, vf5x
        v::mulb<v::XYZW>(f, v15, v11, b5x);             // VMULx.xyzw vf15, vf11, vf5x
        v::mulb<v::XYZW>(f, acc, v8, b6x);              // VMULAx.xyzw ACC, vf8, vf6x
        v::maddb<v::XYZW>(f, v8, acc, v9, b7x);         // VMADDx.xyzw vf8, vf9, vf7x
        v::maddb<v::XYZW>(f, v9, acc, v14, b7x);        // VMADDx.xyzw vf9, vf14, vf7x
        set32(at, at.w() + 0x10);
        v::addb<v::Y>(f, acc, v12, v::B<v::x>(v12));    // VADDAx.y ACC, vf12, vf12x
        v::maddb<v::Y>(f, acc, acc, v4, v::B<v::z>(v12));  // VMADDAz.y ACC, vf4, vf12z
        v::maddb<v::Y>(f, v12, acc, v4, v::B<v::w>(v12));  // VMADDw.y vf12, vf4, vf12w
        set32(a0, a0.w() + 0x10);
        v::addb<v::Y>(f, acc, v13, v::B<v::x>(v13));    // VADDAx.y ACC, vf13, vf13x
        v::maddb<v::Y>(f, acc, acc, v4, v::B<v::z>(v13));  // VMADDAz.y ACC, vf4, vf13z
        v::maddb<v::Y>(f, v13, acc, v4, v::B<v::w>(v13));  // VMADDw.y vf13, vf4, vf13w
        v::mulb<v::XYZW>(f, acc, v10, b6x);             // VMULAx.xyzw ACC, vf10, vf6x
        a3 = v::to_gpr(v12);                            // QMFC2 a3, vf12
        v::maddb<v::XYZW>(f, v10, acc, v11, b7x);       // VMADDx.xyzw vf10, vf11, vf7x
        set32(t4, t4.w() + 0x80);
        v::maddb<v::XYZW>(f, v11, acc, v15, b7x);       // VMADDx.xyzw vf11, vf15, vf7x
        t0 = v::to_gpr(v13);                            // QMFC2 t0, vf13
        if (!neg(a3)) {
            v::mul<v::XYZW>(f, v9, v8, v8);             // VMUL.xyzw vf9, vf8, vf8
        } else {
            v8 = v9;                                    // VMOVE.xyzw vf8, vf9
            v::mul<v::XYZW>(f, v9, v9, v9);             // VMUL.xyzw vf9, vf9, vf9
        }
        if (!neg(t0)) {
            v::mul<v::XYZW>(f, v11, v10, v10);          // VMUL.xyzw vf11, vf10, vf10
        } else {
            v10 = v11;                                  // VMOVE.xyzw vf10, vf11
            v::mul<v::XYZW>(f, v11, v11, v11);          // VMUL.xyzw vf11, vf11, vf11
        }
        v::addb<v::X>(f, acc, v9, v::B<v::y>(v9));      // VADDAy.x ACC, vf9, vf9y
        v::maddb<v::X>(f, acc, acc, v4, v::B<v::z>(v9));   // VMADDAz.x ACC, vf4, vf9z
        v::maddb<v::X>(f, v9, acc, v4, v::B<v::w>(v9));    // VMADDw.x vf9, vf4, vf9w
        v::addb<v::X>(f, acc, v11, v::B<v::y>(v11));    // VADDAy.x ACC, vf11, vf11y
        v::maddb<v::X>(f, acc, acc, v4, v::B<v::z>(v11));  // VMADDAz.x ACC, vf4, vf11z
        v::maddb<v::X>(f, v11, acc, v4, v::B<v::w>(v11));  // VMADDw.x vf11, vf4, vf11w
        // VRSQRT Q, vf0w, vf9x / WAITQ: on the copy (its status flag's D / I bits after the flags so far)
        v::st(S, 9, v9);
        f.into(S);
        V(0x4a6903beu, at);
        v::mulb<v::XYZW>(f, v8, v8, v::Q(S.q));         // VMULq.xyzw vf8, vf8, Q
        v::st(S, 11, v11);
        f.into(S);
        V(0x4a6b03beu, at);                             // VRSQRT Q, vf0w, vf11x
        v::mulb<v::XYZW>(f, v10, v10, v::Q(S.q));       // VMULq.xyzw vf10, vf10, Q
        sqv(t4.w(), v8);
        sqv(t4.w() + 0x40, v10);
    }
    v::st(S, 8, v8);
    v::st(S, 9, v9);
    v::st(S, 10, v10);
    v::st(S, 11, v11);
    v::st(S, 12, v12);
    v::st(S, 13, v13);
    v::st(S, 14, v14);
    v::st(S, 15, v15);
    vun::st4(S.acc, acc);
    f.into(S);
}

// The same, keys lerped and not normalised (+0x12 & 0x400; 0x43a380).
void lerp_rotations_plain(Q128& at, Q128& v0, Q128& a0, Q128& a1, Q128& a2, Q128& a3, Q128& t0, Q128& t4, const Q128& zero) {
    if (!S.live) lost();
    v::Fl f;
    const I4 v6 = v::ld(S, 6), v7 = v::ld(S, 7);
    I4 v8 = v::ld(S, 8), v9 = v::ld(S, 9), v10 = v::ld(S, 10), v11 = v::ld(S, 11), acc = vun::ld4(S.acc);
    const I4 b6x = v::B<v::x>(v6), b7x = v::B<v::x>(v7);
    for (;;) {
        a3 = LQ(at.w());
        if (static_cast<int64_t>(v0.lo) <= 0) break;
        set32(v0, v0.w() - 2);
        t0 = LQ(a0.w());
        a1 = eer::psraw(eer::pextlh(a3, zero), 16);
        a2 = eer::psraw(eer::pextlh(t0, zero), 16);
        v8 = v::from_gpr(a1);
        v9 = v::from_gpr(a2);
        a3 = eer::psraw(eer::pextuh(a3, zero), 16);
        t0 = eer::psraw(eer::pextuh(t0, zero), 16);
        v10 = v::from_gpr(a3);
        v11 = v::from_gpr(t0);
        v::itof15<v::XYZW>(v8, v8);
        set32(t4, t4.w() + 0x80);
        v::itof15<v::XYZW>(v9, v9);
        set32(at, at.w() + 0x10);
        v::itof15<v::XYZW>(v10, v10);
        v::itof15<v::XYZW>(v11, v11);
        v::mulb<v::XYZW>(f, acc, v8, b6x);              // VMULAx.xyzw ACC, vf8, vf6x
        v::maddb<v::XYZW>(f, v8, acc, v9, b7x);         // VMADDx.xyzw vf8, vf9, vf7x
        v::mulb<v::XYZW>(f, acc, v10, b6x);             // VMULAx.xyzw ACC, vf10, vf6x
        v::maddb<v::XYZW>(f, v10, acc, v11, b7x);       // VMADDx.xyzw vf10, vf11, vf7x
        sqv(t4.w(), v8);
        set32(a0, a0.w() + 0x10);
        sqv(t4.w() + 0x40, v10);
    }
    v::st(S, 8, v8);
    v::st(S, 9, v9);
    v::st(S, 10, v10);
    v::st(S, 11, v11);
    vun::st4(S.acc, acc);
    f.into(S);
}

// Each joint's matrix (0x43a840): from its quaternion (+0: the rotation, 2q times its lanes), its scale (+0x10, when +0x1c is
// set) and translation (+0x20), under its parent's matrix (+0x2c, the parent's record: already a matrix; none: the identity
// vf1..vf3, vf0); written over the joint's 0x40 bytes. a3 the joint, t4 the end.
void joint_matrices(Q128& a3, Q128& t0, Q128& t1, const Q128& t4) {
    if (!S.live) lost();
    v::Fl f;
    const I4 v0 = v::ld(S, 0), v1 = v::ld(S, 1), v2 = v::ld(S, 2), v3 = v::ld(S, 3);
    I4 v8 = v::ld(S, 8), v9 = v::ld(S, 9), v10 = v::ld(S, 10), v11 = v::ld(S, 11), v12 = v::ld(S, 12), v13 = v::ld(S, 13), v14 = v::ld(S, 14),
       v15 = v::ld(S, 15), v16 = v::ld(S, 16), v17 = v::ld(S, 17), v18 = v::ld(S, 18), v19 = v::ld(S, 19), v20 = v::ld(S, 20),
       v21 = v::ld(S, 21), v22 = v::ld(S, 22), v23 = v::ld(S, 23), acc = vun::ld4(S.acc);
    const I4 b0w = v::B<v::w>(v0);
    do {
        v10 = lqv(a3.w());
        v16 = v1;                                       // VMOVE.xyzw vf16, vf1
        v::add<v::XYZW>(f, v11, v10, v10);              // VADD.xyzw vf11, vf10, vf10
        v17 = v2;                                       // VMOVE.xyzw vf17, vf2
        v18 = v3;                                       // VMOVE.xyzw vf18, vf3
        v19 = v0;                                       // VMOVE.xyzw vf19, vf0
        v::mulb<v::XYZ>(f, v12, v11, v::B<v::w>(v10));  // VMULw.xyz vf12, vf11, vf10w
        v::mulb<v::XYZ>(f, v13, v11, v::B<v::x>(v10));  // VMULx.xyz vf13, vf11, vf10x
        v::mulb<v::Y | v::Z>(f, v14, v11, v::B<v::y>(v10));  // VMULy.yz vf14, vf11, vf10y
        v::mulb<v::Z>(f, v15, v11, v::B<v::z>(v10));    // VMULz.z vf15, vf11, vf10z
        v::addb<v::X>(f, v17, v0, v::B<v::z>(v12));     // VADDz.x vf17, vf0, vf12z
        v::subb<v::X>(f, v18, v0, v::B<v::y>(v12));     // VSUBy.x vf18, vf0, vf12y
        v::addb<v::Y>(f, v18, v0, v::B<v::x>(v12));     // VADDx.y vf18, vf0, vf12x
        v::subb<v::X>(f, v16, v16, v::B<v::y>(v14));    // VSUBy.x vf16, vf16, vf14y
        v::subb<v::Y>(f, v17, v17, v::B<v::x>(v13));    // VSUBx.y vf17, vf17, vf13x
        v::subb<v::Z>(f, v18, v18, v::B<v::x>(v13));    // VSUBx.z vf18, vf18, vf13x
        v::subb<v::Y>(f, v16, v13, v::B<v::z>(v12));    // VSUBz.y vf16, vf13, vf12z
        v::addb<v::Z>(f, v16, v13, v::B<v::y>(v12));    // VADDy.z vf16, vf13, vf12y
        v::subb<v::Z>(f, v17, v14, v::B<v::x>(v12));    // VSUBx.z vf17, vf14, vf12x
        v::addb<v::X>(f, v17, v17, v::B<v::y>(v13));    // VADDy.x vf17, vf17, vf13y
        v::addb<v::X>(f, v18, v18, v::B<v::z>(v13));    // VADDz.x vf18, vf18, vf13z
        v::addb<v::Y>(f, v18, v18, v::B<v::z>(v14));    // VADDz.y vf18, vf18, vf14z
        set32(a3, a3.w() + 0x40);
        v::subb<v::X>(f, v16, v16, v::B<v::z>(v15));    // VSUBz.x vf16, vf16, vf15z
        set32(t0, LW(a3.w() - 0x24));
        v::subb<v::Y>(f, v17, v17, v::B<v::z>(v15));    // VSUBz.y vf17, vf17, vf15z
        set32(t1, LW(a3.w() - 0x14));
        v::subb<v::Z>(f, v18, v18, v::B<v::y>(v14));    // VSUBy.z vf18, vf18, vf14y
        v8 = lqv(a3.w() - 0x30);
        v9 = lqv(a3.w() - 0x20);
        if (t0.lo != 0) {
            v::mulb<v::XYZ>(f, v16, v16, v::B<v::x>(v8));  // VMULx.xyz vf16, vf16, vf8x
            v::mulb<v::XYZ>(f, v17, v17, v::B<v::y>(v8));  // VMULy.xyz vf17, vf17, vf8y
            v::mulb<v::XYZ>(f, v18, v18, v::B<v::z>(v8));  // VMULz.xyz vf18, vf18, vf8z
        }
        v12 = v1;                                       // VMOVE.xyzw vf12, vf1
        if (t1.lo == 0) {
            v13 = v2;                                   // VMOVE.xyzw vf13, vf2
            v14 = v3;                                   // VMOVE.xyzw vf14, vf3
            v15 = v0;                                   // VMOVE.xyzw vf15, vf0
        } else {
            v12 = lqv(t1.w());
            v13 = lqv(t1.w() + 0x10);
            v14 = lqv(t1.w() + 0x20);
            v15 = lqv(t1.w() + 0x30);
        }
        v::add<v::XYZ>(f, v19, v19, v9);                // VADD.xyz vf19, vf19, vf9
        v::mulb<v::XYZW>(f, acc, v12, v::B<v::x>(v16));        // VMULAx.xyzw ACC, vf12, vf16x
        v::maddb<v::XYZW>(f, acc, acc, v13, v::B<v::y>(v16));  // VMADDAy.xyzw ACC, vf13, vf16y
        v::maddb<v::XYZW>(f, v20, acc, v14, v::B<v::z>(v16));  // VMADDz.xyzw vf20, vf14, vf16z
        v::mulb<v::XYZW>(f, acc, v12, v::B<v::x>(v17));
        v::maddb<v::XYZW>(f, acc, acc, v13, v::B<v::y>(v17));
        v::maddb<v::XYZW>(f, v21, acc, v14, v::B<v::z>(v17));  // vf21
        v::mulb<v::XYZW>(f, acc, v12, v::B<v::x>(v18));
        v::maddb<v::XYZW>(f, acc, acc, v13, v::B<v::y>(v18));
        v::maddb<v::XYZW>(f, v22, acc, v14, v::B<v::z>(v18));  // vf22
        v::mulb<v::XYZW>(f, acc, v12, v::B<v::x>(v19));        // VMULAx.xyzw ACC, vf12, vf19x
        v::maddb<v::XYZW>(f, acc, acc, v13, v::B<v::y>(v19));  // VMADDAy.xyzw ACC, vf13, vf19y
        v::maddb<v::XYZW>(f, acc, acc, v14, v::B<v::z>(v19));  // VMADDAz.xyzw ACC, vf14, vf19z
        v::maddb<v::XYZW>(f, v23, acc, v15, b0w);              // VMADDw.xyzw vf23, vf15, vf0w
        sqv(a3.w() - 0x40, v20);
        sqv(a3.w() - 0x30, v21);
        sqv(a3.w() - 0x20, v22);
        sqv(a3.w() - 0x10, v23);
    } while (a3.lo != t4.lo);
    v::st(S, 8, v8);
    v::st(S, 9, v9);
    v::st(S, 10, v10);
    v::st(S, 11, v11);
    v::st(S, 12, v12);
    v::st(S, 13, v13);
    v::st(S, 14, v14);
    v::st(S, 15, v15);
    v::st(S, 16, v16);
    v::st(S, 17, v17);
    v::st(S, 18, v18);
    v::st(S, 19, v19);
    v::st(S, 20, v20);
    v::st(S, 21, v21);
    v::st(S, 22, v22);
    v::st(S, 23, v23);
    vun::st4(S.acc, acc);
    f.into(S);
}

// Each joint's matrix times its bind matrix (0x43aa38): the bind at the scratchpad's 0x1c00 (t5), the joint's at its 0 (t6),
// t4 the end.
void bind_matrices(Q128& t5, Q128& t6, const Q128& t4) {
    if (!S.live) lost();
    v::Fl f;
    const I4 b0w = v::B<v::w>(v::ld(S, 0));
    I4 v12 = v::ld(S, 12), v13 = v::ld(S, 13), v14 = v::ld(S, 14), v15 = v::ld(S, 15), v16 = v::ld(S, 16), v17 = v::ld(S, 17), v18 = v::ld(S, 18),
       v19 = v::ld(S, 19), v20 = v::ld(S, 20), v21 = v::ld(S, 21), v22 = v::ld(S, 22), v23 = v::ld(S, 23), acc = vun::ld4(S.acc);
    do {
        v15 = lqv(t5.w() + 0x30);
        v14 = lqv(t5.w() + 0x20);
        v13 = lqv(t5.w() + 0x10);
        v12 = lqv(t5.w());
        v20 = lqv(t6.w());
        v21 = lqv(t6.w() + 0x10);
        v22 = lqv(t6.w() + 0x20);
        v23 = lqv(t6.w() + 0x30);
        v::mulb<v::XYZW>(f, acc, v20, v::B<v::x>(v15));        // VMULAx.xyzw ACC, vf20, vf15x
        v::maddb<v::XYZW>(f, acc, acc, v21, v::B<v::y>(v15));  // VMADDAy.xyzw ACC, vf21, vf15y
        v::maddb<v::XYZW>(f, acc, acc, v22, v::B<v::z>(v15));  // VMADDAz.xyzw ACC, vf22, vf15z
        v::maddb<v::XYZW>(f, v19, acc, v23, b0w);              // VMADDw.xyzw vf19, vf23, vf0w
        v::mulb<v::XYZW>(f, acc, v20, v::B<v::x>(v12));        // VMULAx.xyzw ACC, vf20, vf12x
        v::maddb<v::XYZW>(f, acc, acc, v21, v::B<v::y>(v12));  // VMADDAy.xyzw ACC, vf21, vf12y
        v::maddb<v::XYZW>(f, v16, acc, v22, v::B<v::z>(v12));  // VMADDz.xyzw vf16, vf22, vf12z
        v::mulb<v::XYZW>(f, acc, v20, v::B<v::x>(v13));
        v::maddb<v::XYZW>(f, acc, acc, v21, v::B<v::y>(v13));
        v::maddb<v::XYZW>(f, v17, acc, v22, v::B<v::z>(v13));  // vf17
        v::mulb<v::XYZW>(f, acc, v20, v::B<v::x>(v14));
        v::maddb<v::XYZW>(f, acc, acc, v21, v::B<v::y>(v14));
        v::maddb<v::XYZW>(f, v18, acc, v22, v::B<v::z>(v14));  // vf18
        sqv(t6.w(), v16);
        sqv(t6.w() + 0x10, v17);
        sqv(t6.w() + 0x20, v18);
        set32(t5, t5.w() + 0x40);
        sqv(t6.w() + 0x30, v19);
        set32(t6, t6.w() + 0x40);
    } while (t4.lo != t6.lo);
    v::st(S, 12, v12);
    v::st(S, 13, v13);
    v::st(S, 14, v14);
    v::st(S, 15, v15);
    v::st(S, 16, v16);
    v::st(S, 17, v17);
    v::st(S, 18, v18);
    v::st(S, 19, v19);
    v::st(S, 20, v20);
    v::st(S, 21, v21);
    v::st(S, 22, v22);
    v::st(S, 23, v23);
    vun::st4(S.acc, acc);
    f.into(S);
}

// ---- the routine ----
eer::TrRet body(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in) {
    using eer::g_xr;
    Q128 zero, s3, s4, s5;  // (zero: $zero; s3..s5 only name the GPR field of operations that move none)
    Q128 at = g_xr[1], v0 = g_xr[2], v1 = g_xr[3], a0, a1, a2, a3, t0, t1, t2, t3, t4 = g_xr[12], t5 = g_xr[13], t6 = g_xr[14], t7 = g_xr[15],
         s0 = g_xr[16], s1 = g_xr[17], s2 = g_xr[18], t8 = g_xr[24], t9 = g_xr[25];
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    auto leave = [&]() {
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
        g_xr[24] = t8;
        g_xr[25] = t9;
        return eer::TrRet{v0.lo, 0.0f};
    };
    set32(a3, a1.w());
    V(0x48a5e000u, a1);  // QMTC2 a1, vf28 (the work area)
    set32(t2, static_cast<uint32_t>(static_cast<int16_t>(LHU(a0.w() + 0x10))));  // n, the joints
    set32(a2, LW(a0.w() + 0x4));                                                 // the second key
    set32(t3, 0x30000000u);
    if (t2.lo == 0) {  // no joints: the identity at the scratchpad's 0
        V(0x4be00058u, zero);  // VMULx.xyzw vf1, vf0, vf0x
        set32(t6, 0x70000000u);
        V(0x4be00098u, zero);  // VMULx.xyzw vf2, vf0, vf0x
        V(0x4be3033du, v1);    // VMR32.xyzw vf3, vf0
        V(0x4b000843u, zero);  // VADDw.x vf1, vf1, vf0w
        V(0x4a801083u, zero);  // VADDw.y vf2, vf2, vf0w
        SQC(0x70000000u, 1);
        SQC(0x70000010u, 2);
        SQC(0x70000020u, 3);
        SQC(0x70000030u, 0);
        return leave();
    }
    // the transfer's chain at work + 0x1fc0, the constants, the keys' parts and their sentinels
    t4.lo = t3.lo | t2.lo;
    set32(a3, a3.w() + 0x1fc0);
    SW(a3.w(), t4.w());
    set32(t7, a0.w());
    set32(t5, LW(t7.w() + 0x18));
    a2 = eer::pceqw(a2, zero);
    set32(t1, LW(t7.w() + 0x24));
    set32(t6, 0x70000000u);
    SW(a3.w() + 0x4, t5.w());
    set32(t0, 0x1000d400u);
    a2.lo = ~(a2.lo | zero.lo);
    set32(t9, LW(t7.w() + 0x8));  // the blend channels
    at.lo = t3.lo | t1.lo;
    set32(t8, LW(t7.w() + 0xc));  // the additive layers
    a2.lo = a2.lo | 0xffff;
    at.lo = at.lo & a2.lo;
    set32(t5, LW(t7.w() + 0x20));
    V(0x48b2e800u, s2);  // QMTC2 s2, vf29
    set32(s2, static_cast<uint32_t>(static_cast<int16_t>(LHU(t7.w() + 0x12))));  // the flags
    SW(a3.w() + 0x10, at.w());
    V(0x4be00058u, zero);  // VMULx.xyzw vf1, vf0, vf0x
    SW(a3.w() + 0x14, t5.w());
    V(0x4be00098u, zero);  // VMULx.xyzw vf2, vf0, vf0x
    set32(a2, LW(t7.w() + 0x34));
    V(0x4be3033du, v1);  // VMR32.xyzw vf3, vf0
    set32(t4, LW(t7.w() + 0x30));
    V(0x4bc00103u, zero);  // VADDw.xyz vf4, vf0, vf0w
    t3.lo = zero.lo | a2.lo;
    V(0x4a20012cu, zero);  // VSUB.w vf4, vf0, vf0
    SW(a3.w() + 0x20, t3.w());
    V(0x4b000843u, zero);  // VADDw.x vf1, vf1, vf0w
    SW(a3.w() + 0x24, t4.w());
    V(0x4a801083u, zero);  // VADDw.y vf2, vf2, vf0w
    LQC(7, t7.w());
    set32(at, t2.w() << 4);
    set32(a0, LW(t7.w() + 0x24));
    v0.lo = LHU(t7.w() + 0x28);
    V(0x4b072185u, a3);  // VSUBy.x vf6, vf4, vf7y (1 - t)
    a1.lo = LHU(t7.w() + 0x38);
    V(0x4be73b3du, a3);  // VMR32.xyzw vf7, vf7 (t)
    v1.lo = LHU(t7.w() + 0x2c);
    set32(at, at.w() + t6.w());
    a2.lo = LHU(t7.w() + 0x3c);
    set32(at, at.w() + 0x2000);  // the first key
    set32(t5, 0xffffffffu);
    set32(a0, a0.w() << 4);
    SW(at.w() - 0x4, t5.w());
    set32(a0, a0.w() + at.w());  // the second key
    set32(t1, LW(t7.w() + 0x34));
    set32(v0, v0.w() + at.w());
    SW(a0.w() - 0x4, t5.w());
    set32(a1, a1.w() + a0.w());
    set32(t1, t1.w() << 4);
    set32(v1, v1.w() + at.w());
    V(0x48b1f000u, s1);  // QMTC2 s1, vf30
    set32(s1, t1.w() + a0.w());
    SW(s1.w() - 0x4, t5.w());
    set32(a2, a2.w() + a0.w());
    V(0x482de000u, t5);  // QMFC2 t5, vf28
    SW(0x1000d430u, a3.w());  // D9 TADR: the chain
    set32(a3, LW(t7.w() + 0x4));
    set32(t5, t5.w() + 0x10);
    t1.lo = zero.lo | 0x2000;
    SW(0x1000d480u, t1.w());  // D9 SADR
    V(0x4b000147u, zero);  // VSUBw.x vf5, vf0, vf0w
    SQ(t5.w() - 0x10, zero);
    t1.lo = zero.lo | 0x104;
    V(0x48b0f800u, s0);  // QMTC2 s0, vf31
    SW(0x1000d400u, t1.w());  // D9 CHCR: the chain's transfer
    if (a3.lo != 0) {
        // ---- two keys ----
        a3.lo = t2.lo + zero.lo;
        set32(t1, 0x6fffffc0u);
        set32(t0, t5.w() - 0x20);
        do {  // the scales 1 (the joints' and the lists')
            set32(t1, t1.w() + 0x40);
            SQC(t1.w(), 4);
            set32(t0, t0.w() + 0x20);
            SQC(t1.w() + 0x10, 4);
            set32(a3, a3.w() - 1);
            SQC(t0.w(), 4);
            SQC(t0.w() + 0x10, 4);
        } while (static_cast<int64_t>(a3.lo) > 0);
        set32(a3, wait_word(at.w() - 0x4));
        set32(t0, 0xffffffffu);
        a3.lo = t2.lo + zero.lo;
        t0.lo = t6.lo | 0x2000;
        set32(t1, t6.w() - 0x100);
        do {  // the rest translations, both keys' slots
            LQC(16, t0.w());
            set32(t1, t1.w() + 0x100);
            LQC(17, t0.w() + 0x10);
            set32(a3, a3.w() - 4);
            LQC(18, t0.w() + 0x20);
            LQC(19, t0.w() + 0x30);
            SQC(t1.w() + 0x20, 16);
            SQC(t1.w() + 0x60, 17);
            SQC(t1.w() + 0xa0, 18);
            SQC(t1.w() + 0xe0, 19);
            SQC(t1.w() + 0x30, 16);
            SQC(t1.w() + 0x70, 17);
            SQC(t1.w() + 0xb0, 18);
            SQC(t1.w() + 0xf0, 19);
            SW(t1.w() + 0x3c, 0);
            SW(t1.w() + 0x7c, 0);
            set32(t0, t0.w() + 0x40);
            SW(t1.w() + 0xbc, 0);
            SW(t1.w() + 0xfc, 0);
        } while (static_cast<int64_t>(a3.lo) > 0);
        set32(a3, wait_word(a0.w() - 0x4));
        set32(t0, 0xffffffffu);
        set32(s0, t5.w() - 0x10);
        set32(t3, t5.w() - 0x1c);
        for (;;) {  // the first key's scales (u3.13): a joint's (negative) or a list's
            a3.lo = LD(v0.w());
            if (v0.lo == v1.lo) break;
            t1.lo = LBU(v0.w() + 0x6);
            set32(v0, v0.w() + 0x8);
            t0 = eer::psrlw(eer::pextlh(a3, zero), 13);
            V(0x48a84000u, t0);  // QMTC2 t0, vf8
            set32(t4, t1.w() << 6);
            set32(t1, t1.w() << 5);
            set32(t4, t4.w() + t6.w());
            V(0x4bc8413fu, t0);  // VITOF15.xyz vf8, vf8
            if (neg(a3)) {
                SW(t3.w() + 0xc, t4.w());
                t3.lo = t4.lo + zero.lo;
                SQC(t4.w(), 8);
            } else {
                set32(t1, t1.w() + t5.w());
                SW(s0.w() + 0xc, t1.w());
                s0.lo = t1.lo + zero.lo;
                SQC(t1.w(), 8);
            }
        }
        set32(v0, static_cast<uint32_t>(static_cast<int16_t>(LHU(t7.w() + 0x2e))));
        set32(t4, t5.w() - 0x48);
        for (;;) {  // the first key's translations (s16)
            a3.lo = LD(v1.w());
            if (v0.lo == 0) break;
            set32(t0, static_cast<uint32_t>(static_cast<int8_t>(LBU(v1.w() + 0x6))));
            set32(v0, v0.w() - 1);
            a3 = eer::psraw(eer::pextlh(a3, zero), 16);
            V(0x48a74000u, a3);  // QMTC2 a3, vf8
            set32(t0, t0.w() << 6);
            set32(v1, v1.w() + 0x8);
            V(0x4bc8413cu, t0);  // VITOF0.xyz vf8, vf8
            set32(t0, t0.w() + t6.w());
            set32(a3, LW(t0.w() + 0x2c));
            SW(t4.w() + 0x3c, t0.w());
            t4.lo = t0.lo + zero.lo;
            SW(t0.w() + 0x3c, 0);
            SQC(t0.w() + 0x20, 8);
            SW(t0.w() + 0x2c, a3.w());
        }
        set32(a3, wait_word(s1.w() - 0x4));
        set32(t0, 0xffffffffu);
        for (;;) {  // the second key's scales
            a3.lo = LD(a1.w());
            if (a1.lo == a2.lo) break;
            t1.lo = LBU(a1.w() + 0x6);
            set32(a1, a1.w() + 0x8);
            t0 = eer::psrlw(eer::pextlh(a3, zero), 13);
            V(0x48a84000u, t0);  // QMTC2 t0, vf8
            set32(v1, t1.w() << 6);
            set32(t1, t1.w() << 5);
            set32(v1, v1.w() + t6.w());
            V(0x4bc8413fu, t0);  // VITOF15.xyz vf8, vf8
            if (neg(a3)) {
                set32(t0, LW(v1.w() + 0xc));
                SQC(v1.w() + 0x10, 8);
                if (t0.lo != 0) continue;
                SW(t3.w() + 0xc, v1.w());
                t3.lo = v1.lo + zero.lo;
            } else {
                set32(t1, t1.w() + t5.w());
                set32(t0, LW(t1.w() + 0x1c));
                SQC(t1.w() + 0x10, 8);
                if (t0.lo != 0) continue;
                SW(s0.w() + 0xc, t1.w());
                s0.lo = t1.lo + zero.lo;
            }
        }
        SW(t3.w() + 0xc, 0);
        SW(s0.w() + 0xc, 0);
        set32(v0, static_cast<uint32_t>(static_cast<int16_t>(LHU(t7.w() + 0x3e))));
        for (;;) {  // the second key's translations
            a3.lo = LD(a2.w());
            if (v0.lo == 0) break;
            set32(t0, static_cast<uint32_t>(static_cast<int8_t>(LBU(a2.w() + 0x6))));
            set32(v0, v0.w() - 1);
            a3 = eer::psraw(eer::pextlh(a3, zero), 16);
            V(0x48a74000u, a3);  // QMTC2 a3, vf8
            set32(t0, t0.w() << 6);
            set32(a2, a2.w() + 0x8);
            V(0x4bc8413cu, t0);  // VITOF0.xyz vf8, vf8
            set32(t0, t0.w() + t6.w());
            set32(v1, LW(t0.w() + 0x3c));
            SQC(t0.w() + 0x30, 8);
            SW(t0.w() + 0x3c, v1.w());
            if (v1.lo != 0) continue;
            SW(t4.w() + 0x3c, t0.w());
            t4.lo = t0.lo + zero.lo;
            SW(t0.w() + 0x3c, 0);
        }
        set32(v1, LW(t5.w() - 0x10));
        V(0x4a2a033cu, t2);  // VMOVE.w vf10, vf0
        for (;;) {  // the scales' lists blended (the lists' records)
            v0.lo = v1.lo + zero.lo;
            if (v1.lo == 0) break;
            LQC(8, v0.w());
            LQC(9, v0.w() + 0x10);
            V(0x4bc641bcu, a2);  // VMULAx.xyz ACC, vf8, vf6x
            V(0x4bc74a88u, a3);  // VMADDx.xyz vf10, vf9, vf7x
            set32(v1, LW(v0.w() + 0xc));
            SQC(v0.w() + 0x10, 10);
        }
        set32(v0, LW(t5.w() - 0xc));
        while (v0.lo != 0) {  // the joints' translations blended
            LQC(8, v0.w() + 0x20);
            LQC(9, v0.w() + 0x30);
            V(0x4bc641bcu, a2);  // VMULAx.xyz ACC, vf8, vf6x
            V(0x4bc74a88u, a3);  // VMADDx.xyz vf10, vf9, vf7x
            set32(v1, LW(v0.w() + 0x2c));
            SQC(v0.w() + 0x20, 10);
            SW(v0.w() + 0x2c, v1.w());
            set32(v0, LW(v0.w() + 0x3c));
        }
        a3.lo = s2.lo & 0x400;
        v0.lo = t2.lo + zero.lo;
        set32(t4, t6.w() - 0x80);
        if (a3.lo == 0) lerp_rotations(at, v0, a0, a1, a2, a3, t0, t4, zero);
        else lerp_rotations_plain(at, v0, a0, a1, a2, a3, t0, t4, zero);
    } else {
        // ---- one key ----
        a3.lo = t2.lo + zero.lo;
        set32(t1, t6.w() - 0x40);
        set32(t0, t5.w() - 0x20);
        do {  // the scales 1
            set32(t1, t1.w() + 0x40);
            set32(t0, t0.w() + 0x20);
            SQC(t1.w() + 0x10, 4);
            set32(a3, a3.w() - 1);
            SQC(t0.w(), 4);
        } while (static_cast<int64_t>(a3.lo) > 0);
        set32(a3, wait_word(at.w() - 0x4));
        set32(t0, 0xffffffffu);
        a3.lo = t2.lo + zero.lo;
        t0.lo = t6.lo | 0x2000;
        set32(t1, t6.w() - 0x100);
        do {  // the rest translations
            LQC(16, t0.w());
            set32(t1, t1.w() + 0x100);
            LQC(17, t0.w() + 0x10);
            set32(a3, a3.w() - 4);
            LQC(18, t0.w() + 0x20);
            LQC(19, t0.w() + 0x30);
            SQC(t1.w() + 0x20, 16);
            SQC(t1.w() + 0x60, 17);
            SQC(t1.w() + 0xa0, 18);
            set32(t0, t0.w() + 0x40);
            SQC(t1.w() + 0xe0, 19);
        } while (static_cast<int64_t>(a3.lo) > 0);
        set32(a3, wait_word(a0.w() - 0x4));
        set32(t0, 0xffffffffu);
        set32(s0, t5.w() - 0x10);
        for (;;) {  // the key's scales: a joint's (negative) or a list's
            a3.lo = LD(v0.w());
            if (v0.lo == v1.lo) break;
            t1.lo = LBU(v0.w() + 0x6);
            set32(v0, v0.w() + 0x8);
            t0 = eer::psrlw(eer::pextlh(a3, zero), 13);
            V(0x48a84000u, t0);  // QMTC2 t0, vf8
            set32(t4, t1.w() << 6);
            set32(t1, t1.w() << 5);
            set32(t4, t4.w() + t6.w());
            V(0x4bc8413fu, t0);  // VITOF15.xyz vf8, vf8
            if (neg(a3)) {
                SQC(t4.w() + 0x10, 8);
            } else {
                set32(t1, t1.w() + t5.w());
                SW(s0.w() + 0xc, t1.w());
                s0.lo = t1.lo + zero.lo;
                SQC(t1.w(), 8);
            }
        }
        SW(s0.w() + 0xc, 0);
        set32(v0, static_cast<uint32_t>(static_cast<int16_t>(LHU(t7.w() + 0x2e))));
        for (;;) {  // the key's translations
            a3.lo = LD(v1.w());
            if (v0.lo == 0) break;
            set32(t0, static_cast<uint32_t>(static_cast<int8_t>(LBU(v1.w() + 0x6))));
            set32(v0, v0.w() - 1);
            a3 = eer::psraw(eer::pextlh(a3, zero), 16);
            V(0x48a74000u, a3);  // QMTC2 a3, vf8
            set32(t0, t0.w() << 6);
            set32(v1, v1.w() + 0x8);
            V(0x4bc8413cu, t0);  // VITOF0.xyz vf8, vf8
            set32(t0, t0.w() + t6.w());
            set32(a3, LW(t0.w() + 0x2c));
            SQC(t0.w() + 0x20, 8);
            SW(t0.w() + 0x2c, a3.w());
        }
        // the rotations (s16, 1.15)
        v0.lo = t2.lo + zero.lo;
        set32(t4, t6.w() - 0x40);
        a3.lo = LD(at.w());
        set32(at, at.w() + 0x8);
        a1 = eer::psraw(eer::pextlh(a3, zero), 16);
        V(0x48a54000u, a1);  // QMTC2 a1, vf8
        do {
            a3.lo = LD(at.w());
            V(0x4be9413fu, t1);  // VITOF15.xyzw vf9, vf8
            set32(v0, v0.w() - 1);
            set32(at, at.w() + 0x8);
            a1 = eer::psraw(eer::pextlh(a3, zero), 16);
            V(0x48a54000u, a1);  // QMTC2 a1, vf8
            set32(t4, t4.w() + 0x40);
            SQC(t4.w(), 9);
        } while (static_cast<int64_t>(v0.lo) > 0);
    }
    // ---- the blend channels (+8): each its keys by DMA to the scratchpad's 0x2000, weighted by +8 ----
    for (;;) {
        set32(at, 0x10000000u);
        if (t9.lo == 0) break;
        t0.lo = LHU(t9.w() + 0x2);
        set32(at, 0x1000d400u);
        set32(t1, LW(t9.w() + 0x10));
        set32(v0, t0.w() + t0.w());
        SW(0x1000d410u, t1.w());  // D9 MADR
        set32(t0, t0.w() + v0.w());
        SW(0x1000d420u, t0.w());  // D9 QWC
        set32(v0, 0x2000);
        SW(0x1000d480u, v0.w());  // D9 SADR
        set32(v0, 0x100);
        SW(0x1000d400u, v0.w());  // D9 CHCR: the transfer
        set32(t0, t0.w() << 4);
        set32(v0, LW(t9.w() + 0x8));
        set32(t4, 0x70000000u);
        set32(t1, 0x70002000u);
        set32(t0, t0.w() + t1.w());
        V(0x48a2a800u, v0);  // QMTC2 v0, vf21 (the weight)
        set32(t9, LW(t9.w() + 0x1c));
        V(0x4b15252cu, s5);  // VSUB.x vf20, vf4, vf21 (1 - the weight)
        do set32(v0, LW(at.w()) & 0x100);
        while (v0.lo != 0);
        do {  // each joint: its record (+0x2c) blended with the channel's key
            set32(at, LW(t1.w() + 0x2c));
            set32(t1, t1.w() + 0x30);
            LQC(13, t1.w() - 0x30);
            LQC(14, t1.w() - 0x20);
            LQC(15, t1.w() - 0x10);
            LQC(10, at.w());
            LQC(11, at.w() + 0x10);
            LQC(12, at.w() + 0x20);
            V(0x4bf45298u, s4);  // VMULx.xyzw vf10, vf10, vf20x
            V(0x4bf56b58u, s5);  // VMULx.xyzw vf13, vf13, vf21x
            V(0x4bd45ad8u, s4);  // VMULx.xyz vf11, vf11, vf20x
            V(0x4bd57398u, s5);  // VMULx.xyz vf14, vf14, vf21x
            V(0x4bd46318u, s4);  // VMULx.xyz vf12, vf12, vf20x
            V(0x4bd57bd8u, s5);  // VMULx.xyz vf15, vf15, vf21x
            V(0x4bed5428u, t5);  // VADD.xyzw vf16, vf10, vf13
            V(0x4bed54aau, t5);  // VMUL.xyzw vf18, vf10, vf13
            V(0x4bce5ae8u, t6);  // VADD.xyz vf11, vf11, vf14
            V(0x4bcf6328u, t7);  // VADD.xyz vf12, vf12, vf15
            V(0x4bf0846au, s0);  // VMUL.xyzw vf17, vf16, vf16
            V(0x4a92903cu, s2);  // VADDAx.y ACC, vf18, vf18x
            V(0x4a9220beu, s2);  // VMADDAz.y ACC, vf4, vf18z
            V(0x4a92248bu, s2);  // VMADDw.y vf18, vf4, vf18w
            V(0x4b11883du, s1);  // VADDAy.x ACC, vf17, vf17y
            V(0x4b1120beu, s1);  // VMADDAz.x ACC, vf4, vf17z
            V(0x4b11244bu, s1);  // VMADDw.x vf17, vf4, vf17w
            V(0x48229000u, v0);  // QMFC2 v0, vf18
            if (neg(v0)) {
                V(0x4bed542cu, t5);  // VSUB.xyzw vf16, vf10, vf13
                V(0x4bf0846au, s0);  // VMUL.xyzw vf17, vf16, vf16
                V(0x4b11883du, s1);  // VADDAy.x ACC, vf17, vf17y
                V(0x4b1120beu, s1);  // VMADDAz.x ACC, vf4, vf17z
                V(0x4b11244bu, s1);  // VMADDw.x vf17, vf4, vf17w
            }
            V(0x4a7103beu, s1);  // VRSQRT Q, vf0w, vf17x
            SQC(at.w() + 0x10, 11);
            SQC(at.w() + 0x20, 12);
            set32(v0, LW(at.w() + 0x1c));
            set32(v1, LW(t1.w() - 0x14));
            if (v0.lo == 0) SW(at.w() + 0x1c, v1.w());
            V(0x4a0003bfu, zero);  // VWAITQ
            V(0x4be0829cu, zero);  // VMULq.xyzw vf10, vf16, Q
            SQC(at.w(), 10);
        } while (t1.lo != t0.lo);
    }
    // ---- the additive layers (+0xc, 0x40 each: +4 the joint, +3 a flag, +8 the next) ----
    V(0x4bf3033cu, s3);  // VMOVE.xyzw vf19, vf0
    for (;;) {
        set32(v1, t8.w());
        if (t8.lo == 0) break;
        set32(at, LW(v1.w() + 0x4));
        v0.lo = LBU(v1.w() + 0x3);
        LQC(8, at.w());
        LQC(10, at.w() + 0x10);
        LQC(12, at.w() + 0x20);
        LQC(9, v1.w() + 0x10);
        LQC(11, v1.w() + 0x20);
        LQC(13, v1.w() + 0x30);
        set32(t8, LW(v1.w() + 0x8));
        if (v0.lo == 0) {
            V(0x4a284baau, t0);  // VMUL.w vf14, vf9, vf8
            V(0x4bc84beau, t0);  // VMUL.xyz vf15, vf9, vf8
            V(0x4bc84c1bu, t0);  // VMULw.xyz vf16, vf9, vf8w
            V(0x4bc9445bu, t1);  // VMULw.xyz vf17, vf8, vf9w
            V(0x4bc942feu, t1);  // VOPMULA.xyz ACC, vf8, vf9
            V(0x4bc84caeu, t0);  // VOPMSUB.xyz vf18, vf9, vf8
            V(0x4b0f783du, t7);  // VADDAy.x ACC, vf15, vf15y
            V(0x4b0f23cau, t7);  // VMADDz.x vf15, vf4, vf15z
            V(0x4bd18228u, s1);  // VADD.xyz vf8, vf16, vf17
            V(0x4bd24228u, s2);  // VADD.xyz vf8, vf8, vf18
            V(0x4a2f7204u, t7);  // VSUBx.w vf8, vf14, vf15x
            V(0x4bcb54eau, t3);  // VMUL.xyz vf19, vf10, vf11
            V(0x4bcd6328u, t5);  // VADD.xyz vf12, vf12, vf13
        } else {
            set32(v1, LW(v1.w() + 0xc));
            V(0x48a3a000u, v1);  // QMTC2 v1, vf20
            V(0x4a340504u, s4);  // VSUBx.w vf20, vf0, vf20x
            V(0x4bf4421bu, s4);  // VMULw.xyzw vf8, vf8, vf20w
            V(0x4bf44a58u, s4);  // VMULx.xyzw vf9, vf9, vf20x
            V(0x4bd4529bu, s4);  // VMULw.xyz vf10, vf10, vf20w
            V(0x4bd45ad8u, s4);  // VMULx.xyz vf11, vf11, vf20x
            V(0x4bd4631bu, s4);  // VMULw.xyz vf12, vf12, vf20w
            V(0x4bd46b58u, s4);  // VMULx.xyz vf13, vf13, vf20x
            V(0x4be94428u, t1);  // VADD.xyzw vf16, vf8, vf9
            V(0x4be944aau, t1);  // VMUL.xyzw vf18, vf8, vf9
            V(0x4bcb54e8u, t3);  // VADD.xyz vf19, vf10, vf11
            V(0x4bcd6328u, t5);  // VADD.xyz vf12, vf12, vf13
            V(0x4bf0846au, s0);  // VMUL.xyzw vf17, vf16, vf16
            V(0x4a92903cu, s2);  // VADDAx.y ACC, vf18, vf18x
            V(0x4a9220beu, s2);  // VMADDAz.y ACC, vf4, vf18z
            V(0x4a92248bu, s2);  // VMADDw.y vf18, vf4, vf18w
            V(0x4b11883du, s1);  // VADDAy.x ACC, vf17, vf17y
            V(0x4b1120beu, s1);  // VMADDAz.x ACC, vf4, vf17z
            V(0x4b11244bu, s1);  // VMADDw.x vf17, vf4, vf17w
            V(0x48229000u, v0);  // QMFC2 v0, vf18
            if (neg(v0)) {
                V(0x4be9442cu, t1);  // VSUB.xyzw vf16, vf8, vf9
                V(0x4bf0846au, s0);  // VMUL.xyzw vf17, vf16, vf16
                V(0x4b11883du, s1);  // VADDAy.x ACC, vf17, vf17y
                V(0x4b1120beu, s1);  // VMADDAz.x ACC, vf4, vf17z
                V(0x4b11244bu, s1);  // VMADDw.x vf17, vf4, vf17w
            }
            V(0x4a7103beu, s1);    // VRSQRT Q, vf0w, vf17x
            V(0x4a0003bfu, zero);  // VWAITQ
            V(0x4be0821cu, zero);  // VMULq.xyzw vf8, vf16, Q
        }
        SQC(at.w(), 8);
        SQC(at.w() + 0x10, 19);
        SQC(at.w() + 0x20, 12);
    }
    // ---- the bind matrices' transfer (n * 4 qw from +0x1c to the scratchpad's 0x1c00), the joints' matrices ----
    set32(v0, LW(t7.w() + 0x1c));
    set32(v1, 0x1000d400u);
    at.lo = zero.lo | 0x1c00;
    SW(0x1000d480u, at.w());  // D9 SADR
    set32(a1, t2.w() << 6);
    set32(a0, t2.w() << 2);
    set32(a1, a1.w() + t6.w());
    SW(0x1000d410u, v0.w());  // D9 MADR
    set32(a1, a1.w() + 0x1bfc);
    SW(0x1000d420u, a0.w());  // D9 QWC
    set32(a2, 0xffffffffu);
    SW(a1.w(), a2.w());
    at.lo = at.lo | 0x100;
    SW(0x1000d400u, at.w());  // D9 CHCR: the transfer
    set32(t4, t2.w() << 6);
    a3.lo = t6.lo + zero.lo;
    set32(t4, t4.w() + t6.w());
    joint_matrices(a3, t0, t1, t4);
    // the joints' scales' lists (+4, the second key: the blend of the lists' two records first)
    set32(at, LW(t7.w() + 0x4));
    set32(t4, LW(t5.w() - 0x4));
    set32(t1, t4.w() - t5.w());
    if (at.lo != 0) {
        for (;;) {
            set32(t3, t1.w() << 1);
            if (t4.lo == 0) break;
            LQC(1, t4.w());
            set32(t3, t3.w() + t6.w());
            LQC(8, t4.w() + 0x10);
            V(0x4bc609bcu, a2);  // VMULAx.xyz ACC, vf1, vf6x
            V(0x4bc74048u, a3);  // VMADDx.xyz vf1, vf8, vf7x
            LQC(2, t3.w());
            LQC(3, t3.w() + 0x10);
            LQC(4, t3.w() + 0x20);
            V(0x4bc11098u, at);  // VMULx.xyz vf2, vf2, vf1x
            set32(t4, LW(t4.w() + 0xc));
            V(0x4bc118d9u, at);  // VMULy.xyz vf3, vf3, vf1y
            V(0x4bc1211au, at);  // VMULz.xyz vf4, vf4, vf1z
            set32(t1, t4.w() - t5.w());
            SQC(t3.w(), 2);
            SQC(t3.w() + 0x10, 3);
            SQC(t3.w() + 0x20, 4);
        }
    } else {
        for (;;) {
            set32(t3, t1.w() << 1);
            if (t4.lo == 0) break;
            LQC(1, t4.w());
            set32(t3, t3.w() + t6.w());
            LQC(2, t3.w());
            LQC(3, t3.w() + 0x10);
            LQC(4, t3.w() + 0x20);
            V(0x4bc11098u, at);  // VMULx.xyz vf2, vf2, vf1x
            set32(t4, LW(t4.w() + 0xc));
            V(0x4bc118d9u, at);  // VMULy.xyz vf3, vf3, vf1y
            V(0x4bc1211au, at);  // VMULz.xyz vf4, vf4, vf1z
            set32(t1, t4.w() - t5.w());
            SQC(t3.w(), 2);
            SQC(t3.w() + 0x10, 3);
            SQC(t3.w() + 0x20, 4);
        }
    }
    set32(a3, wait_word(a1.w()));
    set32(t0, 0xffffffffu);
    set32(t6, 0x70000000u);
    set32(t4, t2.w() << 6);
    set32(t4, t4.w() + t6.w());
    set32(t5, 0x70001c00u);
    bind_matrices(t5, t6, t4);
    V(0x4832e800u, s2);  // QMFC2 s2, vf29: the caller's s0..s2 back
    V(0x4831f000u, s1);  // QMFC2 s1, vf30
    V(0x4830f800u, s0);  // QMFC2 s0, vf31
    return leave();
}

}  // namespace

bool run(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, eer::TrRet& out) {
    S.in();
    if (!S.live) return false;
    out = body(a0, a1, a2, a3, t0, t1, t2, t3);
    out.f0 = f0;
    S.out();
    return true;
}

}  // namespace rac3::pose_hand
