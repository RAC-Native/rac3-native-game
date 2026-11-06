// The original's register file as a hand port of level code carries it (docs/renderer-port.md, M2).
//
// A hand port installed at a hook point (src/game/dispatch.h dispatch_set_hook) stands where a generated function was:
// its callers hand it their registers through the exchange (eer::g_xr) and its arguments, and read back what the
// original handed them. Its callees that are generated helpers (hook points, called through dispatch_hook_call, and the
// hand-written routines called through dispatch_tr) read registers from the exchange too: the hand-written ones keep the
// caller's s-registers, sp and ra in memory while they run (0x43e998 at 0x201d80, 0x4aec50 in the scratchpad, 0x439e00
// in VU0's vf29..vf31, 0x4b3368 in the registers' upper halves). So a hand port carries the registers its original
// would hold at each such call: an OrigRegs, the caller's registers at the call, with the s-registers the original
// writes, sp (its frame, an EeFrame of the original's size: the same EE stack addresses for its callees), ra (the call's
// return address) set as the original sets them, and each callee's registers taken back after it.
//
// The caller-saved registers (at, v0, v1, the a- and t-registers) are carried too, as the callees leave them; where the
// original writes one before a call (an argument, a constant it loaded) the port sets it. They reach no memory: only the
// s-registers, sp, gp and ra are saved by the hand-written routines (and the oracle's check, src/host/port_check.h,
// compares the whole of EE memory and the scratchpad after every call of a port against the original's).
//
// Host code for the hand ports: no address of the game here (its header has no `orig:` line, so it is not an input of
// the generators, tools/codegen/generate_all.py).
#ifndef RAC3_GAME_LIB_ORIG_REGS_H
#define RAC3_GAME_LIB_ORIG_REGS_H

#include <game/common.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace rac3 {

// The EE's registers by number.
enum EeReg : int {
    R_ZERO = 0, R_AT, R_V0, R_V1, R_A0, R_A1, R_A2, R_A3, R_T0, R_T1, R_T2, R_T3, R_T4, R_T5, R_T6, R_T7,
    R_S0, R_S1, R_S2, R_S3, R_S4, R_S5, R_S6, R_S7, R_T8, R_T9, R_K0, R_K1, R_GP, R_SP, R_S8, R_RA
};

// Testing: whether RAC3_PORT_ORIG names `addr` (OrigRegs::as_callee).
inline bool port_orig_wanted(uint32_t addr) {
    static const char* const list = std::getenv("RAC3_PORT_ORIG");
    if (list == nullptr) return false;
    for (const char* p = list; *p != 0;) {
        char* e = nullptr;
        const unsigned long a = std::strtoul(p, &e, 16);
        if (e == p) break;
        if (a == addr) return true;
        p = *e == ',' ? e + 1 : e;
    }
    return false;
}

struct OrigRegs {
    eer::Q128 r[32];
    float f0 = 0.0f;
    float fa[8] = {};  // f12..f19 (the float arguments), as the caller passed them

    // The registers at a call of the hook point: the exchange as the generated caller wrote it, the arguments.
    OrigRegs(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0_,
             float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
        for (int i = 0; i < 32; ++i) r[i] = eer::g_xr[i];
        r[R_ZERO] = eer::Q128{};
        const uint64_t a[8] = {a0, a1, a2, a3, t0, t1, t2, t3};
        for (int i = 0; i < 8; ++i) r[R_A0 + i] = eer::Q128{a[i], 0};  // (the uniform ABI's arguments: their lower halves)
        f0 = f0_;
        const float f[8] = {f12, f13, f14, f15, f16, f17, f18, f19};
        for (int i = 0; i < 8; ++i) fa[i] = f[i];
        set(R_GP, GP);
        r[R_SP].lo = sx(ee_stack_ptr());
    }

    static uint64_t sx(uint32_t v) { return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(v))); }
    uint32_t w(int i) const { return static_cast<uint32_t>(r[i].lo); }
    // a 32-bit value as the register holds it (sign-extended, the upper half kept)
    void set(int i, uint32_t v) { r[i].lo = sx(v); }
    void set64(int i, uint64_t v) { r[i].lo = v; }
    // (debugging, RAC3_PORT_TRACE=n: the registers at the first n calls, stderr)
    void trace(const char* what, uint32_t at) const {
        static int left = std::getenv("RAC3_PORT_TRACE") ? std::atoi(std::getenv("RAC3_PORT_TRACE")) : 0;
        if (left <= 0) return;
        --left;
        std::fprintf(stderr, "[port trace] %s %08x:", what, at);
        for (int i = 1; i < 32; ++i)
            std::fprintf(stderr, " %d=%llx:%llx", i, static_cast<unsigned long long>(r[i].hi), static_cast<unsigned long long>(r[i].lo));
        std::fprintf(stderr, "\n");
    }
    // MOVE (daddu d, s, zero): the lower half
    void move(int d, int s) { r[d].lo = r[s].lo; }

    // The registers as the generated function a port stands for starts with them (mips2cpp.py): those it reads from its
    // caller (`live`: its live-in registers, tools/codegen/regflow.py, the generated function's first lines), its
    // arguments a0..t3 (their lower halves), gp, sp; every other one zero.
    void enter(uint32_t live) {
        for (int i = 1; i < 32; ++i) {
            if (i >= R_A0 && i <= R_T3) r[i].hi = 0;
            else if (i != R_GP && i != R_SP && (live >> i & 1u) == 0) r[i] = eer::Q128{};
        }
        set(R_GP, GP);
        r[R_SP].lo = sx(ee_stack_ptr());
    }
    // A port called by a port as the generated callee it stands for is called by its generated caller: `fn` runs on the
    // callee's registers (enter(live)), then the caller has its own back but for those it takes back at that call
    // (`readback`) and v0's lower half (the result).
    // (Testing, RAC3_PORT_ORIG=<hex addr>[,..]: those callees run their generated originals instead, called as the
    // original calls them: a port's callees checked one by one, src/host/port_check.h.)
    template <typename Fn>
    void as_callee(uint32_t addr, uint32_t live, uint32_t readback, Fn fn) {
        if (port_orig_wanted(addr)) {
            tr(addr, w(R_RA), readback);
            return;
        }
        eer::Q128 caller[32];
        for (int i = 0; i < 32; ++i) caller[i] = r[i];
        enter(live);
        fn();
        const uint64_t v0 = r[R_V0].lo;
        for (int i = 1; i < 32; ++i)
            if ((readback >> i & 1u) == 0) r[i] = caller[i];
        r[R_V0].lo = v0;
    }

    // A generated helper called as the original calls it: the exchange set to these registers (sp the EE stack's
    // current top, ra the call's return address), `fn` run (dispatch_hook_call for a hook point, dispatch_tr for a
    // hand-written routine), v0 / f0 its result, and the registers the original takes back at that call (`readback`:
    // the generated caller's reads of the exchange after the call, regflow.py's liveness there, not all the callee hands
    // back) from the callee's.
    template <typename Fn>
    eer::TrRet call(uint32_t ra, uint32_t readback, Fn fn) {
        set(R_RA, ra);
        r[R_SP].lo = sx(ee_stack_ptr());
        for (int i = 1; i < 32; ++i) eer::g_xr[i] = r[i];
        trace("call", ra);
        const eer::TrRet t = fn();
        for (int i = 1; i < 32; ++i)
            if ((readback >> i & 1u) != 0) r[i] = eer::g_xr[i];
        r[R_V0].lo = t.v0;
        f0 = t.f0;
        set(R_GP, GP);
        r[R_SP].lo = sx(ee_stack_ptr());
        return t;
    }
    // a hook point (tools/codegen/gen/hooks.txt), its arguments in a0..t3 as set
    eer::TrRet hook(uint32_t addr, uint32_t ra, uint32_t readback) {
        return call(ra, readback, [&] {
            return dispatch_hook_call(addr, r[R_A0].lo, r[R_A1].lo, r[R_A2].lo, r[R_A3].lo, r[R_T0].lo, r[R_T1].lo, r[R_T2].lo,
                                      r[R_T3].lo, f0, fa[0], fa[1], fa[2], fa[3], fa[4], fa[5], fa[6], fa[7]);
        });
    }
    // a helper of the unit called by address (a hand-written routine kept a helper, src/game/render/render_frame.h)
    // (`addr` level 1's: the level in memory's copy, src/game/level_map.h; `ra` the level in memory's, LV at the call)
    eer::TrRet tr(uint32_t addr, uint32_t ra, uint32_t readback) {
        return call(ra, readback, [&] {
            return dispatch_tr(dispatch_overlay() > 1 ? lv_addr(addr) : addr, r[R_A0].lo, r[R_A1].lo, r[R_A2].lo, r[R_A3].lo, r[R_T0].lo, r[R_T1].lo, r[R_T2].lo, r[R_T3].lo,
                               f0, fa[0], fa[1], fa[2], fa[3], fa[4], fa[5], fa[6], fa[7]);
        });
    }
    // The port's return to its caller: the registers handed back through the exchange, v0 / f0 its result.
    eer::TrRet leave() {
        for (int i = 1; i < 32; ++i) eer::g_xr[i] = r[i];
        return eer::TrRet{r[R_V0].lo, f0};
    }
};

// The original's stack frame (its prologue's addiu sp,sp,-n): a block of the EE stack for as long as the port runs, so
// that its callees' frames are where the original's callees have theirs (src/game/common.h ee_stack_alloc / _free: freed
// cleared). `sd(off, v)` the prologue's saves.
struct EeFrame {
    uint32_t n, sp;
    explicit EeFrame(uint32_t size) : n(size), sp(ee_stack_alloc(size)) {}
    ~EeFrame() { ee_stack_free(n); }
    EeFrame(const EeFrame&) = delete;
    EeFrame& operator=(const EeFrame&) = delete;
    void save(uint32_t off, const eer::Q128& v) const { rac3::sd(sp + off, v.lo); }
};

// A hand port as the hook of its hook point: the original's own code (`orig`) for another overlay's code at that address
// (docs/reversing/overlay_layout.md: the boot module's; a level without a map), else PORT on the registers of the call, as the generated function
// starts with them (LIVE its live-in registers, OrigRegs::enter).
template <void (*PORT)(OrigRegs&), int OVERLAY, uint32_t LIVE>
eer::TrRet port_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3,
                     float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    // (a level 1 port: also on a level with a map, its copy of the function, src/game/level_map.h)
    const int ov = dispatch_overlay();
    if (ov != OVERLAY && !(OVERLAY == 1 && ov > 1 && lv_here()))
        return orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    OrigRegs r(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    r.enter(LIVE);
    PORT(r);
    return r.leave();
}

}  // namespace rac3

#endif
