// tfrag's lighting 0x4aec50 ported by hand (M54, docs/performance.md "M54"; see tfrag_light.h). Hand-written VU0 / MMI code in
// the game (rac1's world_tfrag_lighting), kept here in its control flow and its register use: the EE's registers as the routine
// leaves them (128 bits: its caller reads them back through the exchange), its memory accesses in the same order. The VU0
// operations of the per-vertex loops on SIMD locals (src/perf/vu0s.h: each FMAC operation the same clamped single-precision
// operation in the same order, its flags kept as M25's copy keeps them), the others on the copy of VU0's registers
// (src/perf/vu0l_ops.h, by their instruction words: the same operation by construction). The MMI operations the generated
// code hands to the interpreter (PEXT5, PADDUW, PMAXH, PMINH) as the interpreter's own lanes. The scratchpad's transfers
// (D9 toSPR at the start, D8 fromSPR per instance) are done at their kick by the DMAC (runtime/kernel/ee_hw.cpp dma_spr), so
// the routine's waits on CHCR find them done; those registers' accesses touch no VU0 state (the copy stays live across them).
//
// The routine (a0 the instances' list: 16-bit indices, 0xffff-ended), as its code reads:
//  - the caller's s8, s0..s6 saved at the scratchpad's 0x800 (back at the end); the normals' table (0x80 qw, 256 entries of 8
//    bytes) to the scratchpad's 0x3800 (toSPR, waited on); vf21 the level's constant, vf22.x 0x478000ff (the colours' clamp);
//  - per instance (64 bytes at *(0x1e0f10) + 64 * index): its vertices at *(+0x10) + (s16)+0x30 + 0x10, 8 bytes each (the
//    normal's two table bytes at +2, the colour 5551 at +4); its colours to the scratchpad's 0x1000 / 0x2000 (by turns);
//  - +0x34 >= 0: one matrix (the level's matrices at 0x1f17c0, 64 bytes each), two vertices a turn, (s8)+0x29 * 2 turns;
//    else a blend of two matrices per vertex by its +6 nibbles and weight (normalised), (s8)+0x3c vertices;
//  - each vertex: the normal from the table (x / y scaled by z, z = w, negated), kept at the scratchpad's 0 (a qw each), lit by
//    the two directional lights (the matrix's columns, the dots clamped below by vf31 x / y times themselves), the colour as
//    floats 65536 + c (PADDUW of 0x47800000), clamped by vf22.x, packed to bytes;
//  - the point lights (+0x36's nibbles, 0xf the end; the lights at 0x1f1bc0, 32 bytes each): per vertex the light's colour by
//    its falloff added to the colour bytes (PMAXH 0 / PMINH 255);
//  - the instance's colours back to RAM at *(+0x10) + (s16)+0x1e, (s8)+0x29 qw (fromSPR, the channel waited on first).
// Host code (no address of the game: the level's addresses through the level map, src/perf/tfrag_light.cpp checks the code).
#include <perf/tfrag_light.h>

#include <game/level_map.h>
#include <perf/world_hand.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac3::tfrag_light_hand {

namespace {

using eer::neg;
using eer::Q128;
using eer::set32;
using world_hand::LBU;
using world_hand::LD;
using world_hand::LHU;
using world_hand::LQ;
using world_hand::LW;
using world_hand::lqv;
using world_hand::SB;
using world_hand::SD;
using world_hand::sqv;
using world_hand::SW;
namespace v = vu0s;
using v::I4;

vu0l::LState S;  // the copy of VU0's registers while the routine runs (the game's thread only)

#define V(word, r) vu0l::op<word>(S, r)
[[gnu::always_inline]] inline void LQC(int r, uint32_t a) { vu0l::lqc2(S, r, a); }

[[noreturn]] void lost() {
    std::fprintf(stderr, "[tlight] the copy of VU0's registers was lost inside tfrag's lighting (a micro program started?)\n");
    std::abort();
}

inline uint32_t sx16(uint32_t h) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(h))); }
inline uint32_t sx8(uint32_t b) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(b))); }

// ---- the MMI operations the generated code hands to ee_exec_alu (runtime/ee/ee_interpreter.cpp's lanes) ----
inline Q128 pext5(const Q128& t) {  // PEXT5 rd, rt
    uint32_t w[4];
    std::memcpy(w, &t, 16);
    for (uint32_t& x : w) x = ((x & 0x1fu) << 3) | ((x & 0x3e0u) << 6) | ((x & 0x7c00u) << 9) | ((x & 0x8000u) << 16);
    Q128 r;
    std::memcpy(&r, w, 16);
    return r;
}
inline Q128 padduw(const Q128& s, const Q128& t) {  // PADDUW rd, rs, rt
    const __m128i a = v::from_gpr(s), b = v::from_gpr(t);
    const __m128i sum = _mm_add_epi32(a, b);
    const __m128i bias = _mm_set1_epi32(static_cast<int>(0x80000000u));
    const __m128i over = _mm_cmpgt_epi32(_mm_xor_si128(a, bias), _mm_xor_si128(sum, bias));  // (a > a + b unsigned: a carry)
    return v::to_gpr(_mm_or_si128(sum, over));
}
inline Q128 pmaxh(const Q128& s, const Q128& t) { return v::to_gpr(_mm_max_epi16(v::from_gpr(s), v::from_gpr(t))); }
inline Q128 pminh(const Q128& s, const Q128& t) { return v::to_gpr(_mm_min_epi16(v::from_gpr(s), v::from_gpr(t))); }

// ---- the forms vu0s.h lacks ----
template <unsigned M>
[[gnu::always_inline]] inline void itof12(I4& d, I4 s) {
    d = v::put<M>(d, _mm_castps_si128(_mm_mul_ps(_mm_cvtepi32_ps(s), _mm_set1_ps(1.0f / 4096.0f))));
}
template <unsigned M>
[[gnu::always_inline]] inline void ftoi0(I4& d, I4 s) {
    const __m128 f = _mm_castsi128_ps(s);
    const I4 u = s;
    const I4 big = _mm_cmpgt_epi32(_mm_and_si128(u, _mm_set1_epi32(0x7f800000)), _mm_set1_epi32(0x4effffff));
    const I4 sat = _mm_xor_si128(_mm_set1_epi32(0x7fffffff), _mm_srai_epi32(u, 31));
    d = v::put<M>(d, _mm_or_si128(_mm_and_si128(big, sat), _mm_andnot_si128(big, _mm_cvttps_epi32(f))));
}
// MAX / MINI: the raw words (vu0l_ops.h maxmin), fs's lanes M against ft (its lane L broadcast when L >= 0)
template <unsigned M, bool MAX, int L = -1>
[[gnu::always_inline]] inline void maxmin(I4& d, I4 a, I4 b) {
    if constexpr (L >= 0) b = VUN_BC(b, L);
    d = v::put<M>(d, vu0l::maxmin<MAX>(a, b));
}
const I4 kVf0 = _mm_set_epi32(0x3f800000, 0, 0, 0);

// The registers the routine works in (128 bits each, as the EE's), and its constants.
struct R {
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s8, k0, k1, gp, ra;
};

// ---- one matrix, two vertices a turn (0x4aed88): t1 turns ----
void single_loop(R& r) {
    if (!S.live) lost();
    v::Fl f;
    const I4 c21 = v::ld(S, 21), c22 = v::ld(S, 22), c24 = v::ld(S, 24), c25 = v::ld(S, 25), c27 = v::ld(S, 27), c28 = v::ld(S, 28),
             c31 = v::ld(S, 31);
    I4 f1 = v::ld(S, 1), f2 = v::ld(S, 2), f4 = v::ld(S, 4), f5 = v::ld(S, 5), f6 = v::ld(S, 6), f7 = v::ld(S, 7), f8 = v::ld(S, 8), f9 = v::ld(S, 9),
       f23 = v::ld(S, 23), f30 = v::ld(S, 30), acc = vun::ld4(S.acc);
    const I4 b21x = v::B<v::x>(c21), b31x = v::B<v::x>(c31), b31y = v::B<v::y>(c31), b0w = v::B<v::w>(kVf0);
    (void)b21x;
    Q128& at = r.at; Q128& v0 = r.v0; Q128& v1 = r.v1; Q128& a0 = r.a0; Q128& a1 = r.a1; Q128& a2 = r.a2;
    Q128& t1 = r.t1; Q128& t3 = r.t3; Q128& t4 = r.t4; Q128& t5 = r.t5; const Q128& zero = r.zero;
    for (;;) {
        set32(v1, sx16(LHU(t3.w() + 0x2)));
        v1 = eer::pextlb(r.s3, v1);
        set32(v0, sx16(LHU(t3.w() + 0x4)));
        v1 = eer::pextlh(r.s4, v1);
        set32(a1, sx16(LHU(t3.w() + 0xa)));
        v1 = eer::psllw(v1, 3);
        a1 = eer::pextlb(r.s3, a1);
        set32(a0, sx16(LHU(t3.w() + 0xc)));
        a1 = eer::pextlh(r.s4, a1);
        at.lo = LD(v1.w());
        v0 = pext5(v0);
        a1 = eer::psllw(a1, 3);
        v1.lo = v1.lo >> 32;
        a2.lo = LD(a1.w());
        a0 = pext5(a0);
        v1.lo = LD(v1.w());
        v0 = eer::pextlb(zero, v0);
        a1.lo = a1.lo >> 32;
        set32(t3, t3.w() + 0x10);
        v1 = eer::pcpyld(v1, at);
        a1.lo = LD(a1.w());
        a0 = eer::pextlb(zero, a0);
        v0 = eer::pextlh(zero, v0);
        f1 = v::from_gpr(v1);                                      // QMTC2 v1 -> vf1
        v0 = padduw(v0, r.s2);
        v::mulb<v::XY>(f, f1, f1, v::B<v::z>(f1));                 // MULz.xy vf1, vf1, vf1z
        a1 = eer::pcpyld(a1, a2);
        v::addb<v::Z>(f, f1, kVf0, v::B<v::w>(f1));               // ADDw.z vf1, vf0, vf1w
        v::sub<v::XYZ>(f, f1, kVf0, f1);                           // SUB.xyz vf1, vf0, vf1
        a0 = eer::pextlh(zero, a0);
        f6 = v::from_gpr(a1);                                      // QMTC2 a1 -> vf6
        f30 = v::from_gpr(v0);                                     // QMTC2 v0 -> vf30
        sqv(t5.w() + 0x0, f1);                                     // SQC2 vf1
        a0 = padduw(a0, r.s2);
        v::mulb<v::XY>(f, f6, f6, v::B<v::z>(f6));                 // MULz.xy vf6, vf6, vf6z
        v::addb<v::Z>(f, f6, kVf0, v::B<v::w>(f6));               // ADDw.z vf6, vf0, vf6w
        v::sub<v::XYZ>(f, f6, kVf0, f6);                           // SUB.xyz vf6, vf0, vf6
        f23 = v::from_gpr(a0);                                     // QMTC2 a0 -> vf23
        sqv(t5.w() + 0x10, f6);                                    // SQC2 vf6
        v::mul<v::XYZ>(f, f2, f1, c25);                            // MUL.xyz vf2, vf1, vf25
        v::mul<v::XYZ>(f, f1, f1, c24);                            // MUL.xyz vf1, vf1, vf24
        v::mul<v::XYZ>(f, f7, f6, c25);                            // MUL.xyz vf7, vf6, vf25
        v::mul<v::XYZ>(f, f6, f6, c24);                            // MUL.xyz vf6, vf6, vf24
        v::addb<v::X>(f, acc, f2, v::B<v::y>(f2));                 // ADDAy.x ACC, vf2, vf2y
        v::maddb<v::X>(f, f5, acc, c21, v::B<v::z>(f2));           // MADDz.x vf5, vf21, vf2z
        v::addb<v::X>(f, acc, f1, v::B<v::y>(f1));                 // ADDAy.x ACC, vf1, vf1y
        v::maddb<v::X>(f, f4, acc, c21, v::B<v::z>(f1));           // MADDz.x vf4, vf21, vf1z
        v::addb<v::X>(f, acc, f7, v::B<v::y>(f7));                 // ADDAy.x ACC, vf7, vf7y
        v::maddb<v::X>(f, f9, acc, c21, v::B<v::z>(f7));           // MADDz.x vf9, vf21, vf7z
        v::addb<v::X>(f, acc, f6, v::B<v::y>(f6));                 // ADDAy.x ACC, vf6, vf6y
        v::maddb<v::X>(f, f8, acc, c21, v::B<v::z>(f6));           // MADDz.x vf8, vf21, vf6z
        v::mulb<v::X>(f, f1, f4, b31x);                            // MULx.x vf1, vf4, vf31x
        v::mulb<v::X>(f, f2, f5, b31y);                            // MULy.x vf2, vf5, vf31y
        v::mulb<v::X>(f, f6, f8, b31x);                            // MULx.x vf6, vf8, vf31x
        v::mulb<v::X>(f, f7, f9, b31y);                            // MULy.x vf7, vf9, vf31y
        maxmin<v::X, true>(f4, f4, f1);                            // MAX.x vf4, vf4, vf1
        maxmin<v::X, true>(f5, f5, f2);                            // MAX.x vf5, vf5, vf2
        maxmin<v::X, true>(f8, f8, f6);                            // MAX.x vf8, vf8, vf6
        maxmin<v::X, true>(f9, f9, f7);                            // MAX.x vf9, vf9, vf7
        v::mulb<v::XYZW>(f, acc, f30, b0w);                        // MULAw.xyzw ACC, vf30, vf0w
        v::maddb<v::XYZW>(f, acc, acc, c27, v::B<v::x>(f4));       // MADDAx.xyzw ACC, vf27, vf4x
        v::maddb<v::XYZW>(f, f1, acc, c28, v::B<v::x>(f5));        // MADDx.xyzw vf1, vf28, vf5x
        v::mulb<v::XYZW>(f, acc, f23, b0w);                        // MULAw.xyzw ACC, vf23, vf0w
        v::maddb<v::XYZW>(f, acc, acc, c27, v::B<v::x>(f8));       // MADDAx.xyzw ACC, vf27, vf8x
        v::maddb<v::XYZW>(f, f6, acc, c28, v::B<v::x>(f9));        // MADDx.xyzw vf6, vf28, vf9x
        maxmin<v::XYZ, false, 0>(f1, f1, c22);                     // MINIx.xyz vf1, vf1, vf22x
        maxmin<v::XYZ, false, 0>(f6, f6, c22);                     // MINIx.xyz vf6, vf6, vf22x
        at = v::to_gpr(f1);                                        // QMFC2 at <- vf1
        set32(t5, t5.w() + 0x20);
        at = eer::ppach(zero, at);
        v0 = v::to_gpr(f6);                                        // QMFC2 v0 <- vf6
        v0 = eer::ppach(zero, v0);
        set32(t1, t1.w() + static_cast<uint32_t>(-0x1));
        at = eer::ppacb(zero, at);
        SW(t4.w() + 0x0, at.w());
        v0 = eer::ppacb(zero, v0);
        SW(t4.w() + 0x4, v0.w());
        const bool c = t1.lo != zero.lo;
        set32(t4, t4.w() + 0x8);
        if (!c) break;
    }
    v::st(S, 1, f1); v::st(S, 2, f2); v::st(S, 4, f4); v::st(S, 5, f5); v::st(S, 6, f6); v::st(S, 7, f7); v::st(S, 8, f8); v::st(S, 9, f9);
    v::st(S, 23, f23); v::st(S, 30, f30);
    vun::st4(S.acc, acc);
    f.into(S);
}

// RSQRT Q, vf0w, vf<R>x on the copy (vu0l_ops.h: the flags made words first, Q and the status flag's D / I bits)
template <uint32_t W, int R_>
[[gnu::always_inline]] inline void rsqrt(v::Fl& f, I4 reg, Q128& rt) {
    v::st(S, R_, reg);
    f.into(S);
    V(W, rt);
}

// ---- a blend of two matrices, a vertex a turn (0x4aeef0): t1 turns ----
void blend_loop(R& r) {
    if (!S.live) lost();
    v::Fl f;
    const I4 c21 = v::ld(S, 21), c22 = v::ld(S, 22);
    I4 f1 = v::ld(S, 1), f2 = v::ld(S, 2), f3 = v::ld(S, 3), f4 = v::ld(S, 4), f5 = v::ld(S, 5), f6 = v::ld(S, 6), f7 = v::ld(S, 7), f8 = v::ld(S, 8),
       f9 = v::ld(S, 9), f24 = v::ld(S, 24), f25 = v::ld(S, 25), f27 = v::ld(S, 27), f28 = v::ld(S, 28), f30 = v::ld(S, 30), f31 = v::ld(S, 31),
       acc = vun::ld4(S.acc);
    const I4 b0w = v::B<v::w>(kVf0);
    Q128& at = r.at; Q128& v0 = r.v0; Q128& a0 = r.a0; Q128& a2 = r.a2;
    Q128& t1 = r.t1; Q128& t3 = r.t3; Q128& t4 = r.t4; Q128& t5 = r.t5; const Q128& zero = r.zero;
    for (;;) {
        set32(a0, sx16(LHU(t3.w() + 0x6)));
        at.lo = a0.lo & 0xff00;
        if (at.lo != zero.lo) {
            set32(at, a0.w() >> 4);
            at.lo = at.lo & 0xff0;
            f1 = v::from_gpr(at);                                  // QMTC2 at -> vf1
            itof12<v::X>(f1, f1);                                  // ITOF12.x vf1, vf1
            at.lo = a0.lo & 0xf;
            set32(at, at.w() << 6);
            v::subb<v::W>(f, f1, kVf0, v::B<v::x>(f1));            // SUBx.w vf1, vf0, vf1x
            set32(at, at.w() + r.t6.w());
            f2 = lqv(at.w() + 0x0);
            set32(v0, a0.w() >> 4);
            f3 = lqv(at.w() + 0x10);
            v0.lo = v0.lo & 0xf;
            f4 = lqv(at.w() + 0x20);
            set32(v0, v0.w() << 6);
            f5 = lqv(at.w() + 0x30);
            set32(v0, v0.w() + r.t6.w());
            f6 = lqv(v0.w() + 0x0);
            v::mulb<v::XYZW>(f, f2, f2, v::B<v::w>(f1));           // MULw.xyzw vf2, vf2, vf1w
            f7 = lqv(v0.w() + 0x10);
            v::mulb<v::XYZ>(f, f3, f3, v::B<v::w>(f1));            // MULw.xyz vf3, vf3, vf1w
            f8 = lqv(v0.w() + 0x20);
            v::mulb<v::XYZW>(f, f4, f4, v::B<v::w>(f1));           // MULw.xyzw vf4, vf4, vf1w
            f9 = lqv(v0.w() + 0x30);
            v::mulb<v::XYZ>(f, f5, f5, v::B<v::w>(f1));            // MULw.xyz vf5, vf5, vf1w
            v::mulb<v::XYZ>(f, f7, f7, v::B<v::x>(f1));            // MULx.xyz vf7, vf7, vf1x
            v::mulb<v::XYZ>(f, f9, f9, v::B<v::x>(f1));            // MULx.xyz vf9, vf9, vf1x
            v::mulb<v::XYZW>(f, f6, f6, v::B<v::x>(f1));           // MULx.xyzw vf6, vf6, vf1x
            v::mulb<v::XYZW>(f, f8, f8, v::B<v::x>(f1));           // MULx.xyzw vf8, vf8, vf1x
            v::add<v::XYZW>(f, f24, f3, f7);                       // ADD.xyzw vf24, vf3, vf7
            v::add<v::XYZW>(f, f25, f5, f9);                       // ADD.xyzw vf25, vf5, vf9
            v::add<v::XYZW>(f, f27, f2, f6);                       // ADD.xyzw vf27, vf2, vf6
            v::add<v::XYZW>(f, f28, f4, f8);                       // ADD.xyzw vf28, vf4, vf8
            v::mul<v::XYZW>(f, f1, f24, f24);                      // MUL.xyzw vf1, vf24, vf24
            v::addb<v::X>(f, acc, f1, v::B<v::y>(f1));             // ADDAy.x ACC, vf1, vf1y
            v::maddb<v::X>(f, f1, acc, c21, v::B<v::z>(f1));       // MADDz.x vf1, vf21, vf1z
            rsqrt<0x4a6103beu, 1>(f, f1, at);                      // RSQRT Q, vf0w, vf1x
            v::mul<v::XYZW>(f, f1, f25, f25);                      // MUL.xyzw vf1, vf25, vf25
            v::addb<v::X>(f, acc, f1, v::B<v::y>(f1));             // ADDAy.x ACC, vf1, vf1y
            v::maddb<v::X>(f, f1, acc, c21, v::B<v::z>(f1));       // MADDz.x vf1, vf21, vf1z
            v::mulb<v::XYZ>(f, f24, f24, v::Q(S.q));               // (WAITQ) MULq.xyz vf24, vf24
            rsqrt<0x4a6103beu, 1>(f, f1, at);                      // RSQRT Q, vf0w, vf1x
            v::mulb<v::XYZ>(f, f25, f25, v::Q(S.q));               // (WAITQ) MULq.xyz vf25, vf25
        } else {
            at.lo = a0.lo & 0xf;
            set32(at, at.w() << 6);
            set32(at, at.w() + r.t6.w());
            f27 = lqv(at.w() + 0x0);
            f24 = lqv(at.w() + 0x10);
            f28 = lqv(at.w() + 0x20);
            f25 = lqv(at.w() + 0x30);
        }
        v::addb<v::X>(f, f31, kVf0, v::B<v::w>(f27));              // ADDw.x vf31, vf0, vf27w
        v::addb<v::Y>(f, f31, kVf0, v::B<v::w>(f28));              // ADDw.y vf31, vf0, vf28w
        v::subb<v::W>(f, f27, kVf0, b0w);                          // SUBw.w vf27, vf0, vf0w
        v::subb<v::W>(f, f28, kVf0, b0w);                          // SUBw.w vf28, vf0, vf0w
        set32(a0, sx16(LHU(t3.w() + 0x2)));
        a0 = eer::pextlb(r.s3, a0);
        a0 = eer::pextlh(r.s4, a0);
        a0 = eer::psllw(a0, 3);
        a2.lo = LD(a0.w());
        a0.lo = a0.lo >> 32;
        a0.lo = LD(a0.w());
        a0 = eer::pcpyld(a0, a2);
        f1 = v::from_gpr(a0);                                      // QMTC2 a0 -> vf1
        v::mulb<v::XY>(f, f1, f1, v::B<v::z>(f1));                 // MULz.xy vf1, vf1, vf1z
        v::addb<v::Z>(f, f1, kVf0, v::B<v::w>(f1));               // ADDw.z vf1, vf0, vf1w
        v::sub<v::XYZ>(f, f1, kVf0, f1);                           // SUB.xyz vf1, vf0, vf1
        sqv(t5.w() + 0x0, f1);                                     // SQC2 vf1
        set32(a0, sx16(LHU(t3.w() + 0x4)));
        a0 = pext5(a0);
        a0 = eer::pextlb(zero, a0);
        a0 = eer::pextlh(zero, a0);
        a0 = padduw(a0, r.s2);
        f30 = v::from_gpr(a0);                                     // QMTC2 a0 -> vf30
        v::mul<v::XYZ>(f, f2, f1, f25);                            // MUL.xyz vf2, vf1, vf25
        v::mul<v::XYZ>(f, f1, f1, f24);                            // MUL.xyz vf1, vf1, vf24
        v::addb<v::X>(f, acc, f1, v::B<v::y>(f1));                 // ADDAy.x ACC, vf1, vf1y
        v::maddb<v::X>(f, f4, acc, c21, v::B<v::z>(f1));           // MADDz.x vf4, vf21, vf1z
        v::addb<v::X>(f, acc, f2, v::B<v::y>(f2));                 // ADDAy.x ACC, vf2, vf2y
        v::maddb<v::X>(f, f5, acc, c21, v::B<v::z>(f2));           // MADDz.x vf5, vf21, vf2z
        v::mulb<v::X>(f, f1, f4, v::B<v::x>(f31));                 // MULx.x vf1, vf4, vf31x
        v::mulb<v::X>(f, f2, f5, v::B<v::y>(f31));                 // MULy.x vf2, vf5, vf31y
        maxmin<v::X, true>(f4, f4, f1);                            // MAX.x vf4, vf4, vf1
        maxmin<v::X, true>(f5, f5, f2);                            // MAX.x vf5, vf5, vf2
        v::mulb<v::XYZW>(f, acc, f30, b0w);                        // MULAw.xyzw ACC, vf30, vf0w
        v::maddb<v::XYZW>(f, acc, acc, f27, v::B<v::x>(f4));       // MADDAx.xyzw ACC, vf27, vf4x
        v::maddb<v::XYZW>(f, f1, acc, f28, v::B<v::x>(f5));        // MADDx.xyzw vf1, vf28, vf5x
        maxmin<v::XYZ, false, 0>(f1, f1, c22);                     // MINIx.xyz vf1, vf1, vf22x
        at = v::to_gpr(f1);                                        // QMFC2 at <- vf1
        at = eer::ppach(zero, at);
        at = eer::ppacb(zero, at);
        SW(t4.w() + 0x0, at.w());
        set32(t5, t5.w() + 0x10);
        set32(t4, t4.w() + 0x4);
        set32(t1, t1.w() + static_cast<uint32_t>(-0x1));
        set32(t3, t3.w() + 0x8);
        if (t1.lo == zero.lo) break;
    }
    v::st(S, 1, f1); v::st(S, 2, f2); v::st(S, 3, f3); v::st(S, 4, f4); v::st(S, 5, f5); v::st(S, 6, f6); v::st(S, 7, f7); v::st(S, 8, f8);
    v::st(S, 9, f9); v::st(S, 24, f24); v::st(S, 25, f25); v::st(S, 27, f27); v::st(S, 28, f28); v::st(S, 30, f30); v::st(S, 31, f31);
    vun::st4(S.acc, acc);
    f.into(S);
}

// ---- a point light's vertices (0x4af1b8): until t4 is t1 ----
void light_loop(R& r) {
    if (!S.live) lost();
    v::Fl f;
    const I4 c16 = v::ld(S, 16), c20 = v::ld(S, 20), c21 = v::ld(S, 21), c26 = v::ld(S, 26), c29 = v::ld(S, 29);
    I4 f1 = v::ld(S, 1), f2 = v::ld(S, 2), f4 = v::ld(S, 4), f5 = v::ld(S, 5), f6 = v::ld(S, 6), f8 = v::ld(S, 8), f10 = v::ld(S, 10),
       acc = vun::ld4(S.acc);
    Q128& at = r.at; Q128& v0 = r.v0; Q128& v1 = r.v1; Q128& a0 = r.a0;
    Q128& t1 = r.t1; Q128& t3 = r.t3; Q128& t4 = r.t4; Q128& t5 = r.t5; const Q128& zero = r.zero;
    for (;;) {
        v1.lo = LHU(t3.w() + 0x0);
        set32(t3, t3.w() + 0x8);
        set32(v1, r.s5.w() + v1.w());
        v1.lo = v1.lo & r.a2.lo;
        set32(at, sx16(LHU(v1.w() + 0x0)));
        set32(v0, sx16(LHU(v1.w() + 0x2)));
        at = eer::pextlw(v0, at);
        set32(v0, sx16(LHU(v1.w() + 0x4)));
        at = eer::pcpyld(v0, at);
        at = eer::psllw(at, 2);
        f1 = lqv(t5.w() + 0x0);                                    // LQC2 vf1
        f10 = v::from_gpr(at);                                     // QMTC2 at -> vf10
        set32(a0, LW(t4.w() + 0x0));
        itof12<v::XYZ>(f10, f10);                                  // ITOF12.xyz vf10, vf10
        v::mulb<v::X>(f, f4, f4, v::Q(S.q));                       // MULq.x vf4, vf4
        v::mulb<v::XYZ>(f, f5, f5, v::Q(S.q));                     // MULq.xyz vf5, vf5
        v::subb<v::W>(f, f4, c26, v::B<v::x>(f4));                 // SUBx.w vf4, vf26, vf4x
        v::add<v::XYZ>(f, f10, f10, c20);                          // ADD.xyz vf10, vf10, vf20
        v::mulb<v::XYZW>(f, f8, c29, v::B<v::w>(f4));              // MULw.xyzw vf8, vf29, vf4w
        v::mulb<v::W>(f, f6, c16, v::B<v::w>(f4));                 // MULw.w vf6, vf16, vf4w
        v::sub<v::XYZ>(f, f2, f10, c26);                           // SUB.xyz vf2, vf10, vf26
        v::addb<v::X>(f, acc, f5, v::B<v::y>(f5));                 // ADDAy.x ACC, vf5, vf5y
        v::maddb<v::X>(f, f4, acc, c21, v::B<v::z>(f5));           // MADDz.x vf4, vf21, vf5z
        v::addb<v::X>(f, f4, f4, v::B<v::w>(f6));                  // ADDw.x vf4, vf4, vf6w
        maxmin<v::X, true, 0>(f4, f4, kVf0);                       // MAXx.x vf4, vf4, vf0x
        v::mulb<v::XYZW>(f, f6, f8, v::B<v::x>(f4));               // MULx.xyzw vf6, vf8, vf4x
        v::mul<v::XYZ>(f, f4, f2, f2);                             // MUL.xyz vf4, vf2, vf2
        v::mul<v::XYZ>(f, f5, f1, f2);                             // MUL.xyz vf5, vf1, vf2
        ftoi0<v::XYZW>(f6, f6);                                    // FTOI0.xyzw vf6, vf6
        v0 = v::to_gpr(f6);                                        // QMFC2 v0 <- vf6
        a0 = eer::pextlb(zero, a0);
        v::addb<v::X>(f, acc, f4, v::B<v::y>(f4));                 // ADDAy.x ACC, vf4, vf4y
        v::maddb<v::X>(f, f4, acc, c21, v::B<v::z>(f4));           // MADDz.x vf4, vf21, vf4z
        v0 = eer::ppach(zero, v0);
        v0 = pmaxh(v0, zero);
        v0 = eer::paddh(v0, a0);
        rsqrt<0x4a6403beu, 4>(f, f4, a0);                          // RSQRT Q, vf0w, vf4x
        v0 = pminh(v0, r.t7);
        v0 = eer::ppacb(zero, v0);
        SW(t4.w() + 0x0, v0.w());
        set32(t4, t4.w() + 0x4);
        const bool c = t4.lo != t1.lo;
        set32(t5, t5.w() + 0x10);
        if (!c) break;
    }
    v::st(S, 1, f1); v::st(S, 2, f2); v::st(S, 4, f4); v::st(S, 5, f5); v::st(S, 6, f6); v::st(S, 8, f8); v::st(S, 10, f10);
    vun::st4(S.acc, acc);
    f.into(S);
}

// a scratchpad channel's wait (its CHCR's STR bit)
inline void wait_chcr(R& r) {
    do {
        set32(r.v0, LW(r.at.w() + 0x0));
        r.v0.lo = r.v0.lo & 0x100;
    } while (r.v0.lo != r.zero.lo);
}

eer::TrRet body(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in) {
    using eer::g_xr;
    R r;
    r.a0.lo = a0_in; r.a1.lo = a1_in; r.a2.lo = a2_in; r.a3.lo = a3_in;
    r.t0.lo = t0_in; r.t1.lo = t1_in; r.t2.lo = t2_in; r.t3.lo = t3_in;
    r.at = g_xr[1]; r.v1 = g_xr[3]; r.t4 = g_xr[12]; r.t5 = g_xr[13]; r.t6 = g_xr[14]; r.t7 = g_xr[15];
    r.s0 = g_xr[16]; r.s1 = g_xr[17]; r.s2 = g_xr[18]; r.s3 = g_xr[19]; r.s4 = g_xr[20]; r.s5 = g_xr[21]; r.s6 = g_xr[22]; r.s8 = g_xr[30];
    Q128& at = r.at; Q128& v0 = r.v0; Q128& v1 = r.v1; Q128& a0 = r.a0; Q128& a1 = r.a1; Q128& a2 = r.a2; Q128& a3 = r.a3;
    Q128& t0 = r.t0; Q128& t1 = r.t1; Q128& t2 = r.t2; Q128& t3 = r.t3; Q128& t4 = r.t4; Q128& t5 = r.t5; Q128& t6 = r.t6; Q128& t7 = r.t7;
    Q128& s0 = r.s0; Q128& s1 = r.s1; Q128& s2 = r.s2; Q128& s3 = r.s3; Q128& s4 = r.s4; Q128& s5 = r.s5; Q128& s6 = r.s6; Q128& s8 = r.s8;
    Q128& zero = r.zero;
    // the caller's s-registers to the scratchpad; the constants; the normals' table to the scratchpad (toSPR, waited on)
    set32(at, 0x70000800u);
    SD(0x70000800u, s8.lo);
    SD(0x70000808u, s0.lo);
    SD(0x70000810u, s1.lo);
    SD(0x70000818u, s2.lo);
    SD(0x70000820u, s3.lo);
    SD(0x70000828u, s4.lo);
    SD(0x70000830u, s5.lo);
    SD(0x70000838u, s6.lo);
    set32(t2, LW(LV(0x001e0f10u)));
    s8.lo = a0.lo + zero.lo;
    set32(s2, 0x47800000u);
    s0.lo = zero.lo | 0xffff;
    s2 = eer::pextlw(s2, s2);
    set32(t6, LV(0x001f17c0u));
    set32(s1, LV(0x001f1bc0u));
    set32(at, LV(0x001d6cc0u));
    LQC(21, LV(0x001d6cc0u));
    s2 = eer::pextlw(s2, s2);
    set32(at, 0x478000ffu);
    set32(s3, 0x707u);
    set32(s4, 0xe000e00u);
    V(0x48a1b000u, at);  // QMTC2 at -> vf22
    set32(s6, 0x70001000u);
    set32(at, 0x1000d400u);
    set32(a1, 0x3800u);
    set32(a2, 0x80u);
    set32(a0, LV(0x002bf5a0u));
    SW(0x1000d480u, a1.w());
    SW(0x1000d410u, a0.w());
    v0.lo = zero.lo | 0x100;
    SW(0x1000d420u, a2.w());
    SW(0x1000d400u, v0.w());
    wait_chcr(r);
    for (;;) {  // (0x4aed18) an instance
        a2.lo = LHU(s8.w() + 0x0);
        set32(s8, s8.w() + 0x2);
        if (a2.lo == s0.lo) break;
        set32(at, a2.w() << 6);
        set32(a3, t2.w() + at.w());
        set32(s5, LW(a3.w() + 0x10));
        set32(v1, sx16(LHU(a3.w() + 0x30)));
        set32(t3, s5.w() + v1.w());
        t4.lo = s6.lo + zero.lo;
        set32(t3, t3.w() + 0x10);
        set32(t5, 0x70000000u);
        set32(at, sx8(LBU(a3.w() + 0x34)));
        if (neg(at)) {  // (0x4aeee8) a blend of two matrices per vertex
            set32(t1, sx8(LBU(a3.w() + 0x3c)));
            blend_loop(r);
        } else {  // one matrix
            set32(at, at.w() << 6);
            set32(t0, t6.w() + at.w());
            set32(t1, sx8(LBU(a3.w() + 0x29)));
            set32(t1, t1.w() << 1);
            LQC(27, t0.w() + 0x0);
            LQC(28, t0.w() + 0x20);
            LQC(24, t0.w() + 0x10);
            LQC(25, t0.w() + 0x30);
            V(0x4b1b07c3u, r.k1);  // ADDw.x vf31, vf0, vf27w
            V(0x4a9c07c3u, r.gp);  // ADDw.y vf31, vf0, vf28w
            V(0x4a2006c7u, zero);  // SUBw.w vf27, vf0, vf0w
            V(0x4a200707u, zero);  // SUBw.w vf28, vf0, vf0w
            single_loop(r);
        }
        // (0x4af0c8) the point lights: +0x36's nibbles, 0xf the end
        set32(v0, 0x43000000u);
        set32(at, 0xf0000u);
        v0 = eer::pextlw(v0, v0);
        a1.lo = LHU(a3.w() + 0x36);
        v0 = eer::pextlw(v0, v0);
        t7.lo = zero.lo | 0xff;
        a1.lo = a1.lo | at.lo;
        t7 = eer::pcpyh(t7);
        SB(a3.w() + 0x35, zero.w());
        V(0x48a27800u, v0);  // QMTC2 v0 -> vf15
        set32(a2, static_cast<uint32_t>(-0x2));
        for (;;) {  // (0x4af0f8) a light
            v0.lo = zero.lo | 0xf;
            at.lo = a1.lo & v0.lo;
            const bool c = at.lo == v0.lo;
            set32(a1, static_cast<uint32_t>(static_cast<int32_t>(a1.w()) >> 4));
            if (c) break;
            set32(at, at.w() << 5);
            set32(v1, sx16(LHU(a3.w() + 0x30)));
            set32(at, at.w() + s1.w());
            t4.lo = s6.lo + zero.lo;
            LQC(26, at.w() + 0x10);
            set32(t3, s5.w() + v1.w());
            V(0x4bfa03bcu, r.k0);  // DIV Q, vf0w, vf26w
            v1 = LQ(t3.w() + 0x0);
            LQC(29, at.w() + 0x0);
            v1 = eer::psllw(v1, 2);
            V(0x48a3a000u, v1);  // QMTC2 v1 -> vf20
            set32(t5, 0x70000000u);
            V(0x4bd4a13eu, s4);  // ITOF12.xyz vf20, vf20
            set32(t1, sx8(LBU(a3.w() + 0x3c)));
            V(0x4befef6au, t7);  // MUL.xyzw vf29, vf29, vf15
            set32(t1, t1.w() << 2);
            set32(t3, t3.w() + 0x10);
            set32(t1, t1.w() + t4.w());
            v1.lo = LHU(t3.w() + 0x0);
            set32(v1, s5.w() + v1.w());
            set32(t3, t3.w() + 0x8);
            V(0x4a20041cu, zero);  // MULq.w vf16, vf0
            set32(at, sx16(LHU(v1.w() + 0x0)));
            V(0x4be0ef5cu, zero);  // MULq.xyzw vf29, vf29
            set32(v0, sx16(LHU(v1.w() + 0x2)));
            at = eer::pextlw(v0, at);
            set32(v0, sx16(LHU(v1.w() + 0x4)));
            at = eer::pcpyld(v0, at);
            at = eer::psllw(at, 2);
            V(0x48a15000u, at);  // QMTC2 at -> vf10
            V(0x4bca513eu, t2);  // ITOF12.xyz vf10, vf10
            V(0x4bd452a8u, s4);  // ADD.xyz vf10, vf10, vf20
            V(0x4bda50acu, r.k0);  // SUB.xyz vf2, vf10, vf26
            V(0x4bc2112au, v0);  // MUL.xyz vf4, vf2, vf2
            V(0x4b04203du, a0);  // ADDAy.x ACC, vf4, vf4y
            V(0x4b04a90au, a0);  // MADDz.x vf4, vf21, vf4z
            V(0x4a6403beu, a0);  // RSQRT Q, vf0w, vf4x
            LQC(1, 0x70000000u);
            V(0x4bc2096au, v0);  // MUL.xyz vf5, vf1, vf2
            set32(t5, 0x70000010u);
            light_loop(r);
        }
        // (0x4af298) the instance's colours back to RAM (fromSPR, the channel waited on first); the other buffer next
        set32(at, 0x1000d000u);
        wait_chcr(r);
        a1.lo = s6.lo & 0xffff;
        set32(a2, sx8(LBU(a3.w() + 0x29)));
        set32(a0, LW(a3.w() + 0x10));
        set32(v1, sx16(LHU(a3.w() + 0x1e)));
        set32(a0, a0.w() + v1.w());
        SW(at.w() + 0x80, a1.w());
        SW(at.w() + 0x10, a0.w());
        v0.lo = zero.lo | 0x100;
        SW(at.w() + 0x20, a2.w());
        SW(at.w() + 0x0, v0.w());
        at.lo = zero.lo | 0x2000;
        s6.lo = s6.lo & 0xffff;
        set32(at, at.w() - s6.w());
        set32(s6, 0x70000000u);
        set32(at, at.w() + 0x1000);
        s6.lo = s6.lo | at.lo;
    }
    // (0x4af300) the last transfer waited on; the caller's s-registers back
    set32(at, 0x1000d000u);
    wait_chcr(r);
    set32(at, 0x70000800u);
    s8.lo = LD(0x70000800u);
    s0.lo = LD(0x70000808u);
    s1.lo = LD(0x70000810u);
    s2.lo = LD(0x70000818u);
    s3.lo = LD(0x70000820u);
    s4.lo = LD(0x70000828u);
    s5.lo = LD(0x70000830u);
    s6.lo = LD(0x70000838u);
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3;
    g_xr[12] = t4; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[16] = s0; g_xr[17] = s1; g_xr[18] = s2; g_xr[19] = s3; g_xr[20] = s4;
    g_xr[21] = s5; g_xr[22] = s6; g_xr[30] = s8;
    return eer::TrRet{v0.lo, 0.0f};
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

}  // namespace rac3::tfrag_light_hand
