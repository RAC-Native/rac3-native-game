// What the world culls by hand share (M29a, src/perf/world_cull.h): the memory accesses as the generated code's (the RAM's inline
// path, the scratchpad's, then the other forms: the journal, the hardware registers), the MMI helpers' forms the routines use, and
// VU0's operations on SIMD locals (src/perf/vu0s.h) with the forms vu0s.h lacks. Host code (no address of the game).
#ifndef RAC3_PERF_WORLD_HAND_H
#define RAC3_PERF_WORLD_HAND_H

#include <game/lib/ee_regs.h>
#include <perf/vu0l_ops.h>
#include <perf/vu0s.h>

#include <cstring>

namespace rac3::world_hand {

using eer::Q128;

// ---- memory: the RAM's inline path, the scratchpad's, then the accesses' other forms (journal, hardware registers) ----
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
template <class T>
[[gnu::always_inline]] inline void wr(uint32_t a, T x) {
    if (eer::ram_wr(a, x)) return;
    if (uint8_t* p = eer::spr_at(a)) {
        std::memcpy(p, &x, sizeof(T));
        return;
    }
    if constexpr (sizeof(T) == 4) eer::sw_slow(a, x);
    else if constexpr (sizeof(T) == 8) eer::sd_slow(a, x);
    else eer::wr_slow<T>(a, x);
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
[[gnu::always_inline]] inline void SW(uint32_t a, uint32_t x) { wr<uint32_t>(a, x); }
[[gnu::always_inline]] inline void SH(uint32_t a, uint32_t x) { wr<uint16_t>(a, static_cast<uint16_t>(x)); }
[[gnu::always_inline]] inline void SD(uint32_t a, uint64_t x) { wr<uint64_t>(a, x); }
[[gnu::always_inline]] inline void SB(uint32_t a, uint32_t x) { wr<uint8_t>(a, static_cast<uint8_t>(x)); }
[[gnu::always_inline]] inline void SQ(uint32_t a, const Q128& x) {
    if (eer::ram_wr(a & ~15u, x)) return;
    if (uint8_t* p = eer::spr_at(a & ~15u)) {
        std::memcpy(p, &x, 16);
        return;
    }
    eer::sq_slow(a, x);
}
inline uint64_t sra(uint64_t v, int n) { return static_cast<uint64_t>(static_cast<int64_t>(v) >> n); }
inline uint32_t lb(uint32_t a) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(LBU(a)))); }

namespace v = vu0s;
using v::I4;

// a local register from / to memory (LQC2 / SQC2)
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
// VFTOI12 (vu0l_ops.h's FTOI: scaled, truncated, 2^31 and beyond saturated by the sign), VABS, VMR32, VMAX / VMINI's lanes
[[gnu::always_inline]] inline I4 ftoi12(I4 s) {
    const __m128 f = _mm_mul_ps(_mm_castsi128_ps(s), _mm_set1_ps(4096.0f));
    const I4 u = _mm_castps_si128(f);
    const I4 big = _mm_cmpgt_epi32(_mm_and_si128(u, _mm_set1_epi32(0x7f800000)), _mm_set1_epi32(0x4effffff));
    const I4 sat = _mm_xor_si128(_mm_set1_epi32(0x7fffffff), _mm_srai_epi32(u, 31));
    return _mm_or_si128(_mm_and_si128(big, sat), _mm_andnot_si128(big, _mm_cvttps_epi32(f)));
}
template <int SCALE_LOG2>
[[gnu::always_inline]] inline I4 ftoi(I4 s) {
    __m128 f = _mm_castsi128_ps(s);
    if constexpr (SCALE_LOG2 != 0) f = _mm_mul_ps(f, _mm_set1_ps(static_cast<float>(1 << SCALE_LOG2)));
    const I4 u = _mm_castps_si128(f);
    const I4 big = _mm_cmpgt_epi32(_mm_and_si128(u, _mm_set1_epi32(0x7f800000)), _mm_set1_epi32(0x4effffff));
    const I4 sat = _mm_xor_si128(_mm_set1_epi32(0x7fffffff), _mm_srai_epi32(u, 31));
    return _mm_or_si128(_mm_and_si128(big, sat), _mm_andnot_si128(big, _mm_cvttps_epi32(f)));
}
// VITOF12 (vu0l_ops.h's ITOF: the word converted, scaled by 2^-12)
[[gnu::always_inline]] inline I4 itof12(I4 s) { return _mm_castps_si128(_mm_mul_ps(_mm_cvtepi32_ps(s), _mm_set1_ps(1.0f / 4096.0f))); }
[[gnu::always_inline]] inline I4 vabs(I4 s) { return _mm_and_si128(s, _mm_set1_epi32(0x7fffffff)); }
// FMAC operations whose operands are given as VU0 reads them (vu0s.h's C / B already applied: a register the loop does not
// write, clamped once; or ACC, whose lanes the operation uses are an earlier operation's results, which are clamped already): the
// same operation as vu0s.h's on the same values
template <unsigned M> [[gnu::always_inline]] inline void addK(v::Fl& f, I4& d, I4 ca, I4 cb) { d = v::put<M>(d, v::fin<M>(f, vun::vadd(ca, cb))); }
template <unsigned M> [[gnu::always_inline]] inline void subK(v::Fl& f, I4& d, I4 ca, I4 cb) { d = v::put<M>(d, v::fin<M>(f, vun::vsub(ca, cb))); }
template <unsigned M> [[gnu::always_inline]] inline void mulK(v::Fl& f, I4& d, I4 ca, I4 cb) { d = v::put<M>(d, v::fin<M>(f, vun::vmul(ca, cb))); }
template <unsigned M> [[gnu::always_inline]] inline void maddK(v::Fl& f, I4& d, I4 cacc, I4 ca, I4 cb) {
    d = v::put<M>(d, v::fin<M>(f, vun::vadd(cacc, vun::vmul(ca, cb))));
}
// a register's lane broadcast, clamped (vu0s.h's B)
template <int L>
[[gnu::always_inline]] inline I4 BC(I4 v) { return v::B<L>(v); }
[[gnu::always_inline]] inline I4 mr32(I4 s) { return _mm_shuffle_epi32(s, 0x39); }

}  // namespace rac3::world_hand

#endif
