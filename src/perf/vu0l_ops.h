// The VU0 macro ops of the inlined VU0 routines (M25, docs/performance.md "The VU0 routines inlined"; tools/vu0local/gen_vu0l.py
// writes the routines). The routines' VU0 registers are a copy of VU0's (LState: the 32 VF registers, ACC, Q, I and the MAC /
// status flags) while they run, written back to VU0 before anything else can see or change them (a call out of the copied
// routines, a VU0 micro program, a hardware register's access, an operation done by VU0's own routine) and read again after.
// An FMAC operation is ee_regs.h's cop2_fmac on the copy: the same operands clamped, the same operation, the same result through
// the MAC flag rules, the same lanes written; its flags are kept as what makes them (the last operation's raw result and lanes,
// the sticky bits' lanes ORed) and made words where they are read (CFC2, the write back): the same words cop2_fmac leaves. QMFC2 /
// QMTC2, CFC2 of the status / MAC flags, Q and I, MOVE and MR32 are done on the copy as VU0's routine does them; every other
// operation writes the copy back and runs cop2_k (the original's own path). The copy is used only while no micro program runs
// and vf0 / vi0 hold their constants (else every operation is cop2_k's). The same results by construction; RAC3_PERF_VU0L=2
// checks them (src/perf/vu0l.h). Host code.
#ifndef RAC3_PERF_VU0L_OPS_H
#define RAC3_PERF_VU0L_OPS_H

#include <game/lib/ee_regs.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu_cop2.h>
#include <runtime/vu/vu_native_fast.h>

#include <cmath>
#include <cstring>
#include <type_traits>
#include <utility>

namespace rac3::vu0l {

using vun::I4;

struct alignas(16) LState {
    VUVector vf[32];
    VUVector acc;
    float q = 0.0f, i = 0.0f;
    uint32_t mac = 0, status = 0, clip = 0;
    bool live = false;
    bool pend = false;  // (an FMAC operation since the flags were last made words)
    uint32_t last_m = 0;
    I4 last_v{}, zs{}, ss{}, us{}, os{};

    // the MAC / status words made from the operations since the last time (cop2_fmac's fin_m on the last one, the sticky bits
    // of every one)
    [[gnu::always_inline]] void sync() {
        if (!pend) return;
        const uint32_t sticky = (_mm_movemask_ps(_mm_castsi128_ps(zs)) != 0 ? 1u : 0u) | (_mm_movemask_ps(_mm_castsi128_ps(ss)) != 0 ? 2u : 0u) |
                                (_mm_movemask_ps(_mm_castsi128_ps(us)) != 0 ? 4u : 0u) | (_mm_movemask_ps(_mm_castsi128_ps(os)) != 0 ? 8u : 0u);
        struct {
            uint32_t macflag, statusflag;
        } f{mac, (status & 0xfc0u) | (sticky << 6)};
        (void)vun::fin_m(f, last_v, last_m);
        mac = f.macflag;
        status = f.statusflag;
        zs = ss = us = os = _mm_setzero_si128();
        pend = false;
    }
    // VU0's registers to the copy (when it may be used: no micro program running, vf0 / vi0 their constants)
    void in() {
        const vu0::Vu0& g = vu0::global();
        const VUState& st = g.st;
        if (vu0::running() || st.vi[0] != 0 || st.vf[0].u[0] != 0 || st.vf[0].u[1] != 0 || st.vf[0].u[2] != 0 || st.vf[0].u[3] != 0x3f800000u) {
            live = false;
            return;
        }
        std::memcpy(vf, st.vf.data(), sizeof vf);
        acc = st.acc;
        q = st.q;
        i = st.i;
        mac = st.macflag;
        status = st.statusflag;
        clip = st.clipflag;
        pend = false;
        zs = ss = us = os = _mm_setzero_si128();
        live = true;
    }
    // the copy written back to VU0's registers (vf0 is VU0's: never written by the copy)
    void out() {
        if (!live) return;
        sync();
        VUState& st = vu0::global().st;
        std::memcpy(&st.vf[1], &vf[1], sizeof vf - sizeof vf[0]);
        st.acc = acc;
        st.q = q;
        st.i = i;
        st.macflag = mac;
        st.statusflag = status;
        st.clipflag = clip;
        live = false;
    }
};

// (host) ee_regs.h's cop2_fmac on the copy
template <int CLS, int B, bool TO_ACC, uint32_t FS, uint32_t FT, uint32_t FD, uint32_t M>
[[gnu::always_inline]] inline void fmac(LState& s) {
    using namespace vun;
    const I4 a = cop4(ld4(s.vf[FS]));
    I4 b;
    if constexpr (B < 4) b = VUN_BC(cop4(ld4(s.vf[FT])), B);
    else if constexpr (B == 4) b = cop4(ld4(s.vf[FT]));
    else if constexpr (B == 5) b = vq(s.q);
    else b = vq(s.i);
    I4 v;
    if constexpr (CLS == 1) v = vadd(a, b);
    else if constexpr (CLS == 2) v = vsub(a, b);
    else if constexpr (CLS == 3) v = vmul(a, b);
    else if constexpr (CLS == 4) v = vadd(cop4(ld4(s.acc)), vmul(a, b));
    else v = vsub(cop4(ld4(s.acc)), vmul(a, b));
    // the result as fin_m makes it; its flags' makings kept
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
        s.zs = _mm_or_si128(s.zs, isz);
        s.ss = _mm_or_si128(s.ss, v);
        s.us = _mm_or_si128(s.us, und);
        s.os = _mm_or_si128(s.os, isi);
    } else {
        const I4 mv = _mm_set_epi32((M & 8) != 0 ? -1 : 0, (M & 4) != 0 ? -1 : 0, (M & 2) != 0 ? -1 : 0, (M & 1) != 0 ? -1 : 0);
        s.zs = _mm_or_si128(s.zs, _mm_and_si128(isz, mv));
        s.ss = _mm_or_si128(s.ss, _mm_and_si128(v, mv));
        s.us = _mm_or_si128(s.us, _mm_and_si128(und, mv));
        s.os = _mm_or_si128(s.os, _mm_and_si128(isi, mv));
    }
    s.last_v = v;
    s.last_m = M;
    s.pend = true;
    if constexpr (TO_ACC) st4m<static_cast<int>(M)>(s.acc, r);
    else if constexpr (FD != 0) st4m<static_cast<int>(M)>(s.vf[FD], r);
}

// (host) the other operations done on the copy, as VU0's routine (runtime/vu/vu_cop2.h cop2_execute) does them: 1 ITOF0..15,
// 2 FTOI0..15, 3 ABS, 4 CLIP, 5 MAX / MINI (and their bc / i forms), 6 DIV / SQRT / RSQRT, 7 WAITQ / NOP; 0 none
constexpr int other_op(uint32_t w) {
    if ((w & 0x3c) == 0x3c) {
        const uint32_t idx = (w & 3) | ((w >> 4) & 0x7c);
        if (idx >= 16 && idx <= 19) return 1;
        if (idx >= 20 && idx <= 23) return 2;
        if (idx == 29) return 3;
        if (idx == 31) return 4;
        if (idx >= 56 && idx <= 58) return 6;
        if (idx == 59 || idx == 47) return 7;
        return 0;
    }
    const uint32_t fn = w & 63;
    if ((fn >= 16 && fn <= 23) || fn == 29 || fn == 31 || fn == 43 || fn == 47) return 5;
    return 0;
}
// (host) MAX / MINI's lane rule (vu_cop2.h fp_max / fp_min): as signed words, the smaller (MAX) / larger (MINI) when both are
// negative
template <bool MAX>
[[gnu::always_inline]] inline I4 maxmin(I4 a, I4 b) {
    const I4 gt = _mm_cmpgt_epi32(a, b);
    const I4 hi = _mm_or_si128(_mm_and_si128(gt, a), _mm_andnot_si128(gt, b));
    const I4 lo = _mm_or_si128(_mm_and_si128(gt, b), _mm_andnot_si128(gt, a));
    const I4 neg = _mm_srai_epi32(_mm_and_si128(a, b), 31);
    const I4 x = MAX ? hi : lo, y = MAX ? lo : hi;
    return _mm_or_si128(_mm_and_si128(neg, y), _mm_andnot_si128(neg, x));
}
template <uint32_t W>
[[gnu::always_inline]] inline void other(LState& s) {
    constexpr uint32_t ft = (W >> 16) & 31, fs = (W >> 11) & 31, fd = (W >> 6) & 31;
    constexpr int m = static_cast<int>(((W >> 24) & 1) | (((W >> 23) & 1) << 1) | (((W >> 22) & 1) << 2) | (((W >> 21) & 1) << 3));
    constexpr int k = other_op(W);
    constexpr uint32_t idx = (W & 3) | ((W >> 4) & 0x7c);
    using namespace vun;
    if constexpr (k == 1) {  // ITOF: the word converted (the thread's rounding), scaled by 2^-4 / 2^-12 / 2^-15
        if constexpr (ft != 0) {
            __m128 f = _mm_cvtepi32_ps(ld4(s.vf[fs]));
            if constexpr (idx == 17) f = _mm_mul_ps(f, _mm_set1_ps(1.0f / 16.0f));
            else if constexpr (idx == 18) f = _mm_mul_ps(f, _mm_set1_ps(1.0f / 4096.0f));
            else if constexpr (idx == 19) f = _mm_mul_ps(f, _mm_set1_ps(1.0f / 32768.0f));
            st4m<m>(s.vf[ft], _mm_castps_si128(f));
        }
    } else if constexpr (k == 2) {  // FTOI: scaled, truncated, 2^31 and beyond saturated by the sign
        if constexpr (ft != 0) {
            __m128 f = _mm_castsi128_ps(ld4(s.vf[fs]));
            if constexpr (idx == 21) f = _mm_mul_ps(f, _mm_set1_ps(16.0f));
            else if constexpr (idx == 22) f = _mm_mul_ps(f, _mm_set1_ps(4096.0f));
            else if constexpr (idx == 23) f = _mm_mul_ps(f, _mm_set1_ps(32768.0f));
            const I4 u = _mm_castps_si128(f);
            const I4 big = _mm_cmpgt_epi32(_mm_and_si128(u, _mm_set1_epi32(0x7f800000)), _mm_set1_epi32(0x4effffff));
            const I4 sat = _mm_xor_si128(_mm_set1_epi32(0x7fffffff), _mm_srai_epi32(u, 31));
            const I4 t = _mm_cvttps_epi32(f);
            st4m<m>(s.vf[ft], _mm_or_si128(_mm_and_si128(big, sat), _mm_andnot_si128(big, t)));
        }
    } else if constexpr (k == 3) {  // ABS
        if constexpr (ft != 0) st4m<m>(s.vf[ft], _mm_and_si128(ld4(s.vf[fs]), _mm_set1_epi32(0x7fffffff)));
    } else if constexpr (k == 4) {  // CLIP: fs's x y z against |ft.w| as words, the six judgements into the clip flag
        const uint32_t vu = s.vf[ft].u[3];
        const int32_t value = (vu & 0x7f800000u) != 0 ? static_cast<int32_t>(vu & 0x7fffffffu) : 0x007fffff;
        const I4 x = ld4(s.vf[fs]);
        const I4 v = _mm_set1_epi32(value);
        const uint32_t pos = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(x, v))));
        const uint32_t neg = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(_mm_xor_si128(x, _mm_set1_epi32(static_cast<int>(0x80000000u))), v))));
        const uint32_t j = (pos & 1) | ((neg & 1) << 1) | ((pos & 2) << 1) | ((neg & 2) << 2) | ((pos & 4) << 2) | ((neg & 4) << 3);
        s.clip = ((s.clip << 6) | j) & 0xffffff;
    } else if constexpr (k == 5) {  // MAX / MINI
        if constexpr (fd != 0) {
            constexpr uint32_t fn = W & 63;
            constexpr bool mx = fn == 43 || fn == 29 || (fn >= 16 && fn <= 19);
            const I4 a = ld4(s.vf[fs]);
            I4 b;
            if constexpr (fn == 29 || fn == 31) {
                uint32_t iu;
                std::memcpy(&iu, &s.i, 4);
                b = _mm_set1_epi32(static_cast<int>(iu));
            } else if constexpr (fn == 43 || fn == 47) {
                b = ld4(s.vf[ft]);
            } else {
                b = VUN_BC(ld4(s.vf[ft]), fn & 3);
            }
            st4m<m>(s.vf[fd], maxmin<mx>(a, b));
        }
    } else if constexpr (k == 6) {  // DIV / SQRT / RSQRT: Q, the status flag's D / I bits
        s.sync();
        constexpr uint32_t fsf = (W >> 21) & 3, ftf = (W >> 23) & 3;
        const float t = vu_cop2::ps2_clamp_operand(s.vf[ft].u[ftf]);
        uint32_t efu = 0;
        if constexpr (idx == 56) {
            const float sv = vu_cop2::ps2_clamp_operand(s.vf[fs].u[fsf]);
            if (t == 0.0f) {
                efu |= sv == 0.0f ? 0x10u : 0x20u;
                const uint32_t q = ((s.vf[ft].u[ftf] ^ s.vf[fs].u[fsf]) & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu;
                std::memcpy(&s.q, &q, 4);
            } else {
                s.q = vu_cop2::ps2_clamp_float(sv / t);
            }
        } else if constexpr (idx == 57) {
            if (t < 0.0f) efu |= 0x10u;
            s.q = vu_cop2::ps2_clamp_float(std::sqrt(std::abs(t)));
        } else {
            const float sv = vu_cop2::ps2_clamp_operand(s.vf[fs].u[fsf]);
            if (t == 0.0f) {
                efu |= 0x20u;
                const bool diff = ((s.vf[ft].u[ftf] ^ s.vf[fs].u[fsf]) & 0x80000000u) != 0;
                uint32_t q;
                if (sv != 0.0f) {
                    q = diff ? 0xff7fffffu : 0x7f7fffffu;
                } else {
                    q = diff ? 0x80000000u : 0u;
                    efu |= 0x10u;
                }
                std::memcpy(&s.q, &q, 4);
            } else {
                if (t < 0.0f) efu |= 0x10u;
                const float r = std::sqrt(std::abs(t));
                s.q = vu_cop2::ps2_clamp_float(sv / r);
            }
        }
        s.status = (s.status & 0x3cfu) | efu | (efu << 6);
    }
    // (k == 7: WAITQ, NOP: nothing; vf0 / vi0 are the copy's constants)
}

// (host) the instruction W (cop2_k<W>'s) on the copy, or by cop2_k with the copy written back around it
template <uint32_t W>
[[gnu::always_inline]] inline void op(LState& s, eer::Q128& rt) {
    if (!s.live) {
        s.in();
        if (!s.live) {
            eer::cop2_k<W>(rt);
            return;
        }
    }
    constexpr uint32_t rs = (W >> 21) & 31;
    constexpr bool moves = (W >> 26) == 0x12 && (rs == 1 || rs == 2 || rs == 5 || rs == 6);
    constexpr uint32_t ft = (W >> 16) & 31, fs = (W >> 11) & 31, fd = (W >> 6) & 31;
    constexpr uint32_t m = ((W >> 24) & 1) | (((W >> 23) & 1) << 1) | (((W >> 22) & 1) << 2) | (((W >> 21) & 1) << 3);
    if constexpr (moves && rs == 1) {  // QMFC2
        if constexpr (ft != 0) std::memcpy(&rt, &s.vf[fs], 16);
    } else if constexpr (moves && rs == 5) {  // QMTC2
        if constexpr (fs != 0) std::memcpy(&s.vf[fs], &rt, 16);
    } else if constexpr (moves && rs == 2 && (fs == 16 || fs == 17 || fs == 21 || fs == 22)) {  // CFC2 status, MAC, I, Q
        s.sync();
        if constexpr (ft != 0) {
            uint32_t u;
            if constexpr (fs == 16) u = s.status;
            else if constexpr (fs == 17) u = s.mac;
            else if constexpr (fs == 21) std::memcpy(&u, &s.i, 4);
            else std::memcpy(&u, &s.q, 4);
            const int64_t val = fs >= 20 ? static_cast<int64_t>(static_cast<int32_t>(u)) : static_cast<int64_t>(u);
            rt.lo = static_cast<uint64_t>(val);
            rt.hi = 0;
        }
    } else if constexpr (!moves && (W >> 25) == ((0x12u << 1) | 1u) && eer::fmac_class(W) != 0) {
        constexpr uint32_t fn = W & 63;
        fmac<eer::fmac_class(W), eer::fmac_operand(W), (fn & 0x3c) == 0x3c, fs, ft, fd, m>(s);
    } else if constexpr (!moves && (W >> 25) == ((0x12u << 1) | 1u) && (W & 0x3c) == 0x3c && ((W & 3) | ((W >> 4) & 0x7c)) == 48) {  // VMOVE
        if constexpr (ft != 0) vun::st4m<static_cast<int>(m)>(s.vf[ft], vun::ld4(s.vf[fs]));
    } else if constexpr (!moves && (W >> 25) == ((0x12u << 1) | 1u) && (W & 0x3c) == 0x3c && ((W & 3) | ((W >> 4) & 0x7c)) == 49) {  // VMR32
        if constexpr (ft != 0) vun::st4m<static_cast<int>(m)>(s.vf[ft], _mm_shuffle_epi32(vun::ld4(s.vf[fs]), 0x39));
    } else if constexpr (!moves && (W >> 25) == ((0x12u << 1) | 1u) && other_op(W) != 0) {
        other<W>(s);
    } else {
        s.out();
        eer::cop2_k<W>(rt);
        s.in();
    }
}

// (host) LQC2 / SQC2 on the copy (ee_regs.h's lqc2_ / sqc2_; a hardware register's access with the copy written back around it)
[[gnu::always_inline]] inline void lqc2(LState& s, int vf, uint32_t a) {
    if (!s.live) {
        eer::lqc2_(vf, a);
        return;
    }
    if (vf == 0) return;
    if (eer::ram_rd(a & ~15u, s.vf[vf].u)) return;
    if (const uint8_t* p = eer::spr_at(a & ~15u)) {
        std::memcpy(s.vf[vf].u, p, 16);
        return;
    }
    s.out();
    eer::lqc2_(vf, a);
    s.in();
}
[[gnu::always_inline]] inline void sqc2(LState& s, uint32_t a, int vf) {
    if (!s.live) {
        eer::sqc2_(a, vf);
        return;
    }
    if (eer::ram_wr(a & ~15u, s.vf[vf].u)) return;
    if (uint8_t* p = eer::spr_at(a & ~15u)) {
        std::memcpy(p, s.vf[vf].u, 16);
        return;
    }
    if (!eer::is_hw(a)) {
        eer::sqc2_slow(a, s.vf[vf]);
        return;
    }
    s.out();
    eer::sqc2_(a, vf);
    s.in();
}

// (host) a call that may see or change VU0 (a micro program, a callee outside the copies, the dispatcher): the copy written back
// before, read again after
template <class F>
struct Out {
    LState& s;
    F f;
    template <class... A>
    decltype(auto) operator()(A&&... a) {
        s.out();
        if constexpr (std::is_void_v<decltype(f(std::forward<A>(a)...))>) {
            f(std::forward<A>(a)...);
            s.in();
        } else {
            auto r = f(std::forward<A>(a)...);
            s.in();
            return r;
        }
    }
};
template <class F>
Out<F> make_out(LState& s, F f) {
    return Out<F>{s, f};
}
// (host) a memory access's other path (not the RAM's inline one): around a hardware register's, the copy written back and read again
template <class F>
[[gnu::always_inline]] inline decltype(auto) hw_guard(LState& s, uint32_t a, F f) {
    if (!eer::is_hw(a) || !s.live) return f();
    s.out();
    if constexpr (std::is_void_v<decltype(f())>) {
        f();
        s.in();
    } else {
        auto r = f();
        s.in();
        return r;
    }
}

}  // namespace rac3::vu0l

// (in a copied unit's namespace, with its copy `vl_S`) a call that may see or change VU0
#define VU0L_OUT(fn) ::rac3::vu0l::make_out(vl_S, [&](auto&&... a) -> decltype(auto) { return fn(std::forward<decltype(a)>(a)...); })
// the memory accesses of the copied functions: ee_regs.h's, a hardware register's with the copy written back around it
#define VU0L_ACCESSES                                                                                                            \
    inline uint32_t lw_(uint32_t a) {                                                                                           \
        uint32_t v;                                                                                                             \
        if (eer::ram_rd(a, v)) return v;                                                                                         \
        return ::rac3::vu0l::hw_guard(vl_S, a, [&] { return eer::lw_slow(a); });                                                 \
    }                                                                                                                           \
    inline uint32_t lbu_(uint32_t a) {                                                                                          \
        uint8_t v;                                                                                                              \
        if (eer::ram_rd(a, v)) return v;                                                                                         \
        return ::rac3::vu0l::hw_guard(vl_S, a, [&] { return static_cast<uint32_t>(eer::rd_slow<uint8_t>(a)); });                \
    }                                                                                                                           \
    inline uint32_t lhu_(uint32_t a) {                                                                                          \
        uint16_t v;                                                                                                             \
        if (eer::ram_rd(a, v)) return v;                                                                                         \
        return ::rac3::vu0l::hw_guard(vl_S, a, [&] { return static_cast<uint32_t>(eer::rd_slow<uint16_t>(a)); });               \
    }                                                                                                                           \
    inline uint64_t ld_(uint32_t a) {                                                                                           \
        uint64_t v;                                                                                                             \
        if (eer::ram_rd(a, v)) return v;                                                                                         \
        return ::rac3::vu0l::hw_guard(vl_S, a, [&] { return eer::ld_slow(a); });                                                 \
    }                                                                                                                           \
    inline eer::Q128 lq(uint32_t a) {                                                                                           \
        eer::Q128 r;                                                                                                            \
        if (eer::ram_rd(a & ~15u, r)) return r;                                                                                  \
        return ::rac3::vu0l::hw_guard(vl_S, a, [&] { return eer::lq_slow(a); });                                                 \
    }                                                                                                                           \
    inline void sw_(uint32_t a, uint32_t v) {                                                                                   \
        if (!eer::ram_wr(a, v)) ::rac3::vu0l::hw_guard(vl_S, a, [&] { eer::sw_slow(a, v); });                                    \
    }                                                                                                                           \
    inline void sh_(uint32_t a, uint32_t v) {                                                                                   \
        const uint16_t h = static_cast<uint16_t>(v);                                                                            \
        if (!eer::ram_wr(a, h)) ::rac3::vu0l::hw_guard(vl_S, a, [&] { eer::wr_slow<uint16_t>(a, h); });                          \
    }                                                                                                                           \
    inline void sb_(uint32_t a, uint32_t v) {                                                                                   \
        const uint8_t b = static_cast<uint8_t>(v);                                                                              \
        if (!eer::ram_wr(a, b)) ::rac3::vu0l::hw_guard(vl_S, a, [&] { eer::wr_slow<uint8_t>(a, b); });                           \
    }                                                                                                                           \
    inline void sd_(uint32_t a, uint64_t v) {                                                                                   \
        if (!eer::ram_wr(a, v)) ::rac3::vu0l::hw_guard(vl_S, a, [&] { eer::sd_slow(a, v); });                                    \
    }                                                                                                                           \
    inline void vl_sq(uint32_t a, const eer::Q128& v) {                                                                            \
        if (!eer::ram_wr(a & ~15u, v)) ::rac3::vu0l::hw_guard(vl_S, a, [&] { eer::sq_slow(a, v); });                             \
    }

#endif
