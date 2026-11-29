// VU0 macro ops on a local register file (M30b, docs/performance.md "M30b"): a copied function's VF registers, ACC, Q and I taken
// from the copy of VU0's registers (src/perf/vu0l_ops.h LState, a global the compiler must keep in memory: every store through the
// game's memory may alias it) into a local struct whose address never escapes, so the compiler keeps what a loop uses in its own
// registers. tools/vu0local/gen_vu0l.py rewrites a copied function this way (its statements as they are, in their order): its
// operations `vu0r::op<W>`, its LQC2 / SQC2 and its memory accesses on the locals, the locals written back into the copy before it
// returns and around anything that could look at VU0 (a hardware register's access, as the copy's own accesses do). `M` names the
// VF registers the function uses (the others stay current in the copy, which the function never changes).
//
// Each operation is named by its instruction word, as the generated code's cop2_k<W> / vu0l::op<W>, its fields decoded when it is
// compiled: the FMAC operations as vu0l_ops.h's fmac (ee_regs.h's cop2_fmac: the operands clamped, the same single-precision
// operation in the same order, the result through the MAC flag rules, the lanes written), their flags kept as vu0s.h's Fl (merged
// into the copy before anything reads them there); QMFC2 / QMTC2, MOVE, MR32, WAITQ / NOP on the locals; any other (ITOF / FTOI /
// ABS / MAX / MINI, DIV / SQRT / RSQRT, CLIP, CFC2, ...) by vu0l_ops.h's op on the copy, the registers it names put there first and
// read back after (and ACC, Q, I and the flags). The same results by construction. Host code (no address of the game).
#ifndef RAC3_PERF_VU0R_H
#define RAC3_PERF_VU0R_H

#include <perf/vu0s.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace rac3::vu0r {

using vun::I4;

template <uint32_t M>
struct R {
    static constexpr uint32_t mask = M;
    I4 v[32];
    I4 acc;
    float q, i;
    vu0s::Fl f;
};

[[noreturn, gnu::cold, gnu::noinline]] inline void lost() {
    std::fprintf(stderr, "[vu0l] the copy of VU0's registers was lost inside a function on locals (a micro program started?)\n");
    std::abort();
}

// the copy's registers into the locals / the locals back into the copy (their flags merged)
template <class RT>
[[gnu::always_inline]] inline void get(RT& r, const vu0l::LState& s) {
    [&]<size_t... K>(std::index_sequence<K...>) {
        ((((RT::mask >> K) & 1u) != 0 ? (void)(r.v[K] = vun::ld4(s.vf[K])) : void()), ...);
    }(std::make_index_sequence<32>{});
    r.acc = vun::ld4(s.acc);
    r.q = s.q;
    r.i = s.i;
    r.f = vu0s::Fl{};
}
template <class RT>
[[gnu::always_inline]] inline void put(RT& r, vu0l::LState& s) {
    [&]<size_t... K>(std::index_sequence<K...>) {
        (((K != 0 && ((RT::mask >> K) & 1u) != 0) ? (void)vun::st4(s.vf[K], r.v[K]) : void()), ...);
    }(std::make_index_sequence<32>{});
    vun::st4(s.acc, r.acc);
    s.q = r.q;
    s.i = r.i;
    r.f.into(s);
}

template <uint32_t W>
struct Dec {
    static constexpr uint32_t ft = (W >> 16) & 31, fs = (W >> 11) & 31, fd = (W >> 6) & 31, fn = W & 63;
    static constexpr unsigned m = ((W >> 24) & 1) | (((W >> 23) & 1) << 1) | (((W >> 22) & 1) << 2) | (((W >> 21) & 1) << 3);
    static constexpr uint32_t rs = (W >> 21) & 31;
    static constexpr bool moves = (W >> 26) == 0x12 && (rs == 1 || rs == 2 || rs == 5 || rs == 6);
    static constexpr bool special = (W >> 25) == ((0x12u << 1) | 1u);
    static constexpr uint32_t idx = (W & 3) | ((W >> 4) & 0x7c);
    static constexpr bool fmac = !moves && special && eer::fmac_class(W) != 0;
    static constexpr bool vmove = !moves && special && (W & 0x3c) == 0x3c && idx == 48;
    static constexpr bool vmr32 = !moves && special && (W & 0x3c) == 0x3c && idx == 49;
    static constexpr bool nop = !moves && special && vu0l::other_op(W) == 7;
};

// (host) the operation W (the generated code's cop2_k<W>(rt)) on the locals
template <uint32_t W, class RT>
[[gnu::always_inline]] inline void op(RT& r, vu0l::LState& s, eer::Q128& rt) {
    using D = Dec<W>;
    using namespace vun;
    static_assert(((RT::mask >> D::fs) & (RT::mask >> D::ft) & (RT::mask >> D::fd) & 1u) != 0, "a register outside the function's mask");
    if constexpr (D::moves && D::rs == 1) {  // QMFC2
        if constexpr (D::ft != 0) std::memcpy(&rt, &r.v[D::fs], 16);
    } else if constexpr (D::moves && D::rs == 5) {  // QMTC2
        if constexpr (D::fs != 0) std::memcpy(&r.v[D::fs], &rt, 16);
    } else if constexpr (D::fmac) {
        constexpr int cls = eer::fmac_class(W), b = eer::fmac_operand(W);
        constexpr bool to_acc = (D::fn & 0x3c) == 0x3c;
        const I4 a = cop4(r.v[D::fs]);
        I4 bb;
        if constexpr (b < 4) bb = VUN_BC(cop4(r.v[D::ft]), b);
        else if constexpr (b == 4) bb = cop4(r.v[D::ft]);
        else if constexpr (b == 5) bb = vq(r.q);
        else bb = vq(r.i);
        I4 x;
        if constexpr (cls == 1) x = vadd(a, bb);
        else if constexpr (cls == 2) x = vsub(a, bb);
        else if constexpr (cls == 3) x = vmul(a, bb);
        else if constexpr (cls == 4) x = vadd(cop4(r.acc), vmul(a, bb));
        else x = vsub(cop4(r.acc), vmul(a, bb));
        const I4 res = vu0s::fin<D::m>(r.f, x);
        if constexpr (to_acc) r.acc = vu0s::put<D::m>(r.acc, res);
        else if constexpr (D::fd != 0) r.v[D::fd] = vu0s::put<D::m>(r.v[D::fd], res);
    } else if constexpr (D::vmove) {
        if constexpr (D::ft != 0) r.v[D::ft] = vu0s::put<D::m>(r.v[D::ft], r.v[D::fs]);
    } else if constexpr (D::vmr32) {
        if constexpr (D::ft != 0) r.v[D::ft] = vu0s::put<D::m>(r.v[D::ft], _mm_shuffle_epi32(r.v[D::fs], 0x39));
    } else if constexpr (D::nop) {  // WAITQ, NOP: nothing
    } else {
        // any other on the copy (vu0l_ops.h's op): the registers its fields name, Q, I and the flags put there first, read back after
        vun::st4(s.vf[D::fs], r.v[D::fs]);
        vun::st4(s.vf[D::ft], r.v[D::ft]);
        vun::st4(s.vf[D::fd], r.v[D::fd]);
        vun::st4(s.acc, r.acc);
        s.q = r.q;
        s.i = r.i;
        r.f.into(s);
        vu0l::op<W>(s, rt);
        if (!s.live) lost();
        r.acc = vun::ld4(s.acc);
        r.q = s.q;
        r.i = s.i;
        r.v[D::fs] = vun::ld4(s.vf[D::fs]);
        r.v[D::ft] = vun::ld4(s.vf[D::ft]);
        r.v[D::fd] = vun::ld4(s.vf[D::fd]);
    }
}

// (host) LQC2 / SQC2 on the locals (vu0l_ops.h's lqc2 / sqc2; their other paths with the copy made current around them)
template <class RT>
[[gnu::always_inline]] inline void lqc2(RT& r, vu0l::LState& s, int vf, uint32_t a) {
    if (vf == 0) return;
    I4 x;
    if (eer::ram_rd(a & ~15u, x)) {
        r.v[vf] = x;
        return;
    }
    if (const uint8_t* p = eer::spr_at(a & ~15u)) {
        r.v[vf] = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
        return;
    }
    put(r, s);
    vu0l::lqc2(s, vf, a);
    if (!s.live) lost();
    get(r, s);
}
template <class RT>
[[gnu::always_inline]] inline void sqc2(RT& r, vu0l::LState& s, uint32_t a, int vf) {
    const I4 x = r.v[vf];
    if (eer::ram_wr(a & ~15u, x)) return;
    if (uint8_t* p = eer::spr_at(a & ~15u)) {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(p), x);
        return;
    }
    if (!eer::is_hw(a)) {
        alignas(16) VUVector t;
        vun::st4(t, x);
        eer::sqc2_slow(a, t);
        return;
    }
    put(r, s);
    vu0l::sqc2(s, a, vf);
    if (!s.live) lost();
    get(r, s);
}

// (host) the memory accesses (vu0l_ops.h's VU0L_ACCESSES: a hardware register's with the copy made current and written back
// around it)
template <class RT, class F>
[[gnu::always_inline]] inline decltype(auto) guard(RT& r, vu0l::LState& s, uint32_t a, F f) {
    if (!eer::is_hw(a) || !s.live) return f();
    put(r, s);
    if constexpr (std::is_void_v<decltype(f())>) {
        vu0l::hw_guard(s, a, f);
        if (!s.live) lost();
        get(r, s);
    } else {
        auto v = vu0l::hw_guard(s, a, f);
        if (!s.live) lost();
        get(r, s);
        return v;
    }
}
template <class RT>
[[gnu::always_inline]] inline uint32_t lw_(RT& r, vu0l::LState& s, uint32_t a) {
    uint32_t v;
    if (eer::ram_rd(a, v)) return v;
    return guard(r, s, a, [&] { return eer::lw_slow(a); });
}
template <class RT>
[[gnu::always_inline]] inline uint32_t lbu_(RT& r, vu0l::LState& s, uint32_t a) {
    uint8_t v;
    if (eer::ram_rd(a, v)) return v;
    return guard(r, s, a, [&] { return static_cast<uint32_t>(eer::rd_slow<uint8_t>(a)); });
}
template <class RT>
[[gnu::always_inline]] inline uint32_t lhu_(RT& r, vu0l::LState& s, uint32_t a) {
    uint16_t v;
    if (eer::ram_rd(a, v)) return v;
    return guard(r, s, a, [&] { return static_cast<uint32_t>(eer::rd_slow<uint16_t>(a)); });
}
template <class RT>
[[gnu::always_inline]] inline uint64_t ld_(RT& r, vu0l::LState& s, uint32_t a) {
    uint64_t v;
    if (eer::ram_rd(a, v)) return v;
    return guard(r, s, a, [&] { return eer::ld_slow(a); });
}
template <class RT>
[[gnu::always_inline]] inline eer::Q128 lq(RT& r, vu0l::LState& s, uint32_t a) {
    eer::Q128 v;
    if (eer::ram_rd(a & ~15u, v)) return v;
    return guard(r, s, a, [&] { return eer::lq_slow(a); });
}
template <class RT>
[[gnu::always_inline]] inline void sw_(RT& r, vu0l::LState& s, uint32_t a, uint32_t v) {
    if (!eer::ram_wr(a, v)) guard(r, s, a, [&] { eer::sw_slow(a, v); });
}
template <class RT>
[[gnu::always_inline]] inline void sh_(RT& r, vu0l::LState& s, uint32_t a, uint32_t v) {
    const uint16_t h = static_cast<uint16_t>(v);
    if (!eer::ram_wr(a, h)) guard(r, s, a, [&] { eer::wr_slow<uint16_t>(a, h); });
}
template <class RT>
[[gnu::always_inline]] inline void sb_(RT& r, vu0l::LState& s, uint32_t a, uint32_t v) {
    const uint8_t b = static_cast<uint8_t>(v);
    if (!eer::ram_wr(a, b)) guard(r, s, a, [&] { eer::wr_slow<uint8_t>(a, b); });
}
template <class RT>
[[gnu::always_inline]] inline void sd_(RT& r, vu0l::LState& s, uint32_t a, uint64_t v) {
    if (!eer::ram_wr(a, v)) guard(r, s, a, [&] { eer::sd_slow(a, v); });
}
template <class RT>
[[gnu::always_inline]] inline void sq(RT& r, vu0l::LState& s, uint32_t a, const eer::Q128& v) {
    if (!eer::ram_wr(a & ~15u, v)) guard(r, s, a, [&] { eer::sq_slow(a, v); });
}

}  // namespace rac3::vu0r

#endif
