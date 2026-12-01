// (M39) A clean run of a VU0 program's FMAC operations, for the build-time ports of tools/vu0local/gen_vu0d.py (docs/performance.md
// "M39").
//
// The fast form (runtime/vu/vu_native_fast.h) clamps the operands it does not know clamped (cop4: a denormal to a signed zero, an
// infinity or a NaN to the signed largest float) and puts every result through fin: clamped the same way, the MAC flag rebuilt
// and the status flag's bits 0..3 set, its sticky bits 6..9 added to (the zero / sign / underflow / overflow lanes of the
// operation's mask). The MAC flag is the last operation's, but the sticky bits gather every operation's, so every operation's lane
// sets were made and folded into the flags.
//
// A run is clean when the thread's float unit rounds toward zero and flushes denormal results to zero and reads denormal operands
// as zero (MXCSR's RC = 11, FTZ, DAZ: the EE's mode, runtime/ee/ps2_fpu.h) and no register the run reads holds an infinity or a NaN
// (clean_entry, at every call). Then every FMAC result is a normal number or a signed zero (toward zero no finite sum or product
// rounds to infinity; a denormal result is flushed to the signed zero fin makes of it; a denormal operand is read as the signed
// zero cop4 makes of it), so fin's clamp is the identity, its underflow and overflow lanes empty, and an operand written only by
// FMAC operations and ITOF needs no cop4 (the generator leaves those out). fin here keeps the zero and sign lanes (two vectors)
// and the last result; settle() makes the flags fin would have left: the last operation's MAC flag and status bits 0..3 (fin_m on
// its result, from the status flag as it was before the first: fin_m keeps bits 6..11 and clears 4..5 each time, so only the first's
// view of 6..11 and the last's 0..3 remain) and bits 6..9 the union of every operation's (underflow and overflow: none). Exact for a
// program whose flags nothing reads before the run's end (the generator checks it on the fast form's text).
#ifndef RAC3_PERF_VU0D_H
#define RAC3_PERF_VU0D_H

#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

#include <emmintrin.h>
#include <xmmintrin.h>

namespace rac3::vu0d {

using vun::I4;

struct FlagAcc {
    uint32_t macflag = 0, statusflag = 0, clipflag = 0;  // (as FlagRegs: the run's entry values until settle())
    float q = 0.0f;
    I4 az = _mm_setzero_si128(), as = _mm_setzero_si128();  // (the zero and sign lanes so far)
    I4 last = _mm_setzero_si128();                          // (the last operation's result and its mask)
    uint32_t last_m = 0;
    bool any = false;
};

// the lanes of mask M (bit l: lane l) as a vector mask
template <int M>
VUN_INLINE I4 lanes() {
    return _mm_set_epi32((M & 8) != 0 ? -1 : 0, (M & 4) != 0 ? -1 : 0, (M & 2) != 0 ? -1 : 0, (M & 1) != 0 ? -1 : 0);
}

// a clean run's fin<M>: the result as it is (fin's clamp is the identity there), its zero and sign lanes added
template <int M>
VUN_INLINE I4 fin(FlagAcc& f, I4 v) {
    const I4 isz = _mm_cmpeq_epi32(_mm_and_si128(v, _mm_set1_epi32(0x7f800000)), _mm_setzero_si128());
    if constexpr (M == 15) {
        f.az = _mm_or_si128(f.az, isz);
        f.as = _mm_or_si128(f.as, v);
    } else {
        const I4 m = lanes<M>();
        f.az = _mm_or_si128(f.az, _mm_and_si128(m, isz));
        f.as = _mm_or_si128(f.as, _mm_and_si128(m, v));
    }
    f.last = v;
    f.last_m = static_cast<uint32_t>(M);
    f.any = true;
    return v;
}

// the flags as the fast form's fin would have left them after the run's last operation
VUN_INLINE void settle(FlagAcc& f) {
    if (!f.any) return;
    vun::FlagRegs t;
    t.macflag = f.macflag;
    t.statusflag = f.statusflag;
    (void)vun::fin_m(t, f.last, f.last_m);  // (the last operation's MAC flag, status bits 0..3 and their sticky copies)
    const uint32_t z = _mm_movemask_ps(_mm_castsi128_ps(f.az)) != 0 ? 1u : 0u;  // (a lane set's sign bits: some lane had it)
    const uint32_t s = _mm_movemask_ps(_mm_castsi128_ps(f.as)) != 0 ? 2u : 0u;
    f.macflag = t.macflag;
    f.statusflag = t.statusflag | ((z | s) << 6);
    f.any = false;
    f.az = f.as = _mm_setzero_si128();
}

// a run from an entry is clean: the float unit's mode, and no infinity or NaN in the registers (vf `R...`, ACC when `ACC`) whose
// operands the entry's blocks read without a clamp
template <bool ACC, int... R>
VUN_INLINE bool clean_entry(const VUState& s) {
    if ((_mm_getcsr() & 0xe040u) != 0xe040u) return false;  // (RC toward zero, FTZ, DAZ)
    const I4 expm = _mm_set1_epi32(0x7f800000);
    I4 bad = _mm_setzero_si128();
    ((bad = _mm_or_si128(bad, _mm_cmpeq_epi32(_mm_and_si128(vun::ld4(s.vf[R]), expm), expm))), ...);
    if constexpr (ACC) bad = _mm_or_si128(bad, _mm_cmpeq_epi32(_mm_and_si128(vun::ld4(s.acc), expm), expm));
    return _mm_movemask_ps(_mm_castsi128_ps(bad)) == 0;
}

}  // namespace rac3::vu0d

namespace rac3 {

// a set ported by tools/vu0local/gen_vu0d.py: its range in micro memory, the fnv1a64 of its instructions (vu0::register_program's
// guard), the clean-run form and the generated fast form it stands for (tools/codegen/gen_world_vu.py's), which runs where a call's
// checks fail
struct Vu0dSet {
    const char* name;
    uint32_t addr, n;
    uint64_t hash;
    VuNativeStep fast;
    VuNativeStep before;
};
// (generated at build time: tools/vu0local/gen_vu0d.py) the table
const Vu0dSet* vu0d_sets(int& count);

}  // namespace rac3

#endif
