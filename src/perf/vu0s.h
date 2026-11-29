// VU0 macro ops on SIMD locals for the hand ports' hot loops (M30a, docs/performance.md "M30a"): a loop loads the VF registers
// it uses from the copy of VU0's registers (src/perf/vu0l_ops.h LState) into locals, runs its operations on them, and stores the
// registers it wrote back when it ends. Each FMAC operation is vu0l_ops.h's fmac (ee_regs.h's cop2_fmac) on the locals: the
// operands clamped (cop4), the same single-precision operation in the same order, the result clamped through the MAC flag rules,
// the lanes written; its flags kept as vu0l's are (the last operation's raw result and lanes, the sticky lanes ORed), merged into
// the copy (`Fl::into`) before anything reads them there. No FMA, no reassociation. Host code (no address of the game).
#ifndef RAC3_PERF_VU0S_H
#define RAC3_PERF_VU0S_H

#include <perf/vu0l_ops.h>

#include <emmintrin.h>

namespace rac3::vu0s {

using I4 = __m128i;

// the lanes written, as vu0l_ops.h's m: bit 0 x, 1 y, 2 z, 3 w
inline constexpr unsigned X = 1, Y = 2, Z = 4, W = 8, XY = 3, XYZ = 7, XYZW = 15;
// a broadcast lane
inline constexpr int x = 0, y = 1, z = 2, w = 3;

// the flags of the operations since the loop started
struct Fl {
    I4 zs = _mm_setzero_si128(), ss = _mm_setzero_si128(), us = _mm_setzero_si128(), os = _mm_setzero_si128(), lv = _mm_setzero_si128();
    unsigned lm = 0;
    bool pend = false;
    // into the copy, as its own operations would have left it; then empty again
    [[gnu::always_inline]] void into(vu0l::LState& s) {
        if (!pend) return;
        s.zs = _mm_or_si128(s.zs, zs);
        s.ss = _mm_or_si128(s.ss, ss);
        s.us = _mm_or_si128(s.us, us);
        s.os = _mm_or_si128(s.os, os);
        s.last_v = lv;
        s.last_m = lm;
        s.pend = true;
        *this = Fl{};
    }
};

template <unsigned M>
[[gnu::always_inline]] inline I4 lanes() {
    return _mm_set_epi32((M & 8) != 0 ? -1 : 0, (M & 4) != 0 ? -1 : 0, (M & 2) != 0 ? -1 : 0, (M & 1) != 0 ? -1 : 0);
}
// the lanes M of `nw`, the others `old`'s
template <unsigned M>
[[gnu::always_inline]] inline I4 put(I4 old, I4 nw) {
    if constexpr (M == 15) {
        (void)old;
        return nw;
    } else {
        const I4 k = lanes<M>();
        return _mm_or_si128(_mm_and_si128(k, nw), _mm_andnot_si128(k, old));
    }
}
// an operand as VU0 reads it
[[gnu::always_inline]] inline I4 C(I4 v) { return vun::cop4(v); }
// a lane of an operand, broadcast (the lane clamped)
template <int L>
[[gnu::always_inline]] inline I4 B(I4 v) {
    return VUN_BC(vun::cop4(v), L);
}
// Q as an FMAC operand
[[gnu::always_inline]] inline I4 Q(float q) { return vun::vq(q); }

// an FMAC result: clamped, its flags (the lanes M) kept
template <unsigned M>
[[gnu::always_inline]] inline I4 fin(Fl& f, I4 v) {
    const I4 expm = _mm_set1_epi32(0x7f800000);
    const I4 e = _mm_and_si128(v, expm);
    const I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
    const I4 isi = _mm_cmpeq_epi32(e, expm);
    const I4 sgn = _mm_and_si128(v, _mm_set1_epi32(static_cast<int>(0x80000000u)));
    I4 r = _mm_andnot_si128(_mm_and_si128(isz, _mm_set1_epi32(0x7fffffff)), v);
    r = _mm_or_si128(_mm_andnot_si128(isi, r), _mm_and_si128(isi, _mm_or_si128(sgn, _mm_set1_epi32(0x7f7fffff))));
    const I4 nz = _mm_cmpeq_epi32(_mm_and_si128(v, _mm_set1_epi32(0x007fffff)), _mm_setzero_si128());
    const I4 und = _mm_andnot_si128(nz, isz);
    if constexpr (M == 15) {
        f.zs = _mm_or_si128(f.zs, isz);
        f.ss = _mm_or_si128(f.ss, v);
        f.us = _mm_or_si128(f.us, und);
        f.os = _mm_or_si128(f.os, isi);
    } else {
        const I4 k = lanes<M>();
        f.zs = _mm_or_si128(f.zs, _mm_and_si128(isz, k));
        f.ss = _mm_or_si128(f.ss, _mm_and_si128(v, k));
        f.us = _mm_or_si128(f.us, _mm_and_si128(und, k));
        f.os = _mm_or_si128(f.os, _mm_and_si128(isi, k));
    }
    f.lv = v;
    f.lm = M;
    f.pend = true;
    return r;
}

// The operations. `d` the destination (its lanes outside M kept); the operands as the registers hold them (clamped here, as
// VU0 reads them); `b` already broadcast / clamped by B / Q where the form has one (bc, q).
template <unsigned M> [[gnu::always_inline]] inline void add(Fl& f, I4& d, I4 a, I4 b) { d = put<M>(d, fin<M>(f, vun::vadd(C(a), C(b)))); }
template <unsigned M> [[gnu::always_inline]] inline void sub(Fl& f, I4& d, I4 a, I4 b) { d = put<M>(d, fin<M>(f, vun::vsub(C(a), C(b)))); }
template <unsigned M> [[gnu::always_inline]] inline void mul(Fl& f, I4& d, I4 a, I4 b) { d = put<M>(d, fin<M>(f, vun::vmul(C(a), C(b)))); }
template <unsigned M> [[gnu::always_inline]] inline void addb(Fl& f, I4& d, I4 a, I4 bb) { d = put<M>(d, fin<M>(f, vun::vadd(C(a), bb))); }
template <unsigned M> [[gnu::always_inline]] inline void subb(Fl& f, I4& d, I4 a, I4 bb) { d = put<M>(d, fin<M>(f, vun::vsub(C(a), bb))); }
template <unsigned M> [[gnu::always_inline]] inline void mulb(Fl& f, I4& d, I4 a, I4 bb) { d = put<M>(d, fin<M>(f, vun::vmul(C(a), bb))); }
// madd / msub: ACC + / - a * b (the product not clamped before the sum, as cop2_fmac)
template <unsigned M> [[gnu::always_inline]] inline void maddb(Fl& f, I4& d, I4 acc, I4 a, I4 bb) {
    d = put<M>(d, fin<M>(f, vun::vadd(C(acc), vun::vmul(C(a), bb))));
}
template <unsigned M> [[gnu::always_inline]] inline void madd(Fl& f, I4& d, I4 acc, I4 a, I4 b) {
    d = put<M>(d, fin<M>(f, vun::vadd(C(acc), vun::vmul(C(a), C(b)))));
}
// ITOF15 / ITOF0 (no flags)
template <unsigned M> [[gnu::always_inline]] inline void itof15(I4& d, I4 s) {
    d = put<M>(d, _mm_castps_si128(_mm_mul_ps(_mm_cvtepi32_ps(s), _mm_set1_ps(1.0f / 32768.0f))));
}
template <unsigned M> [[gnu::always_inline]] inline void itof0(I4& d, I4 s) { d = put<M>(d, _mm_castps_si128(_mm_cvtepi32_ps(s))); }
// QMTC2 / QMFC2
[[gnu::always_inline]] inline I4 from_gpr(const eer::Q128& r) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(&r)); }
[[gnu::always_inline]] inline eer::Q128 to_gpr(I4 v) {
    eer::Q128 r;
    _mm_storeu_si128(reinterpret_cast<__m128i*>(&r), v);
    return r;
}
// a register of the copy / back into it
[[gnu::always_inline]] inline I4 ld(const vu0l::LState& s, int r) { return vun::ld4(s.vf[r]); }
[[gnu::always_inline]] inline void st(vu0l::LState& s, int r, I4 v) { vun::st4(s.vf[r], v); }

}  // namespace rac3::vu0s

#endif
