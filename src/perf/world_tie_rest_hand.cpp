// The tie pass's routines that its hand port (world_tie_hand.cpp, M29b) still called as generated code, by hand (native tie
// records, stage T1: docs/perf.md "Plan: the native tie records"): 0x4b0990 (VU0's micro programs), 0x4b1d60, 0x4b2aa0, 0x4af5e0
// and what they call. Written by tools/perf/tie_rest_port.py from level 1's generated unit: the routines' statements as they are,
// every level address through the level map (LV()), so the same code runs on every level whose routines are level 1's
// (world_tie_rest_hand.h tie_rest_here). The next stages rewrite these statements over named records; until then they are the
// generated code's form. Host code: the level-1 addresses below are the level map's names.
#include <perf/world_tie_rest_hand.h>

#include <perf/tie_records.h>

#include <game/dispatch.h>
#include <game/level_entries.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <game/port_stubs.h>

namespace rac3::world_hand {

using namespace eer;

TrRet tie_4b0990(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b1d60(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b2aa0(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4af5e0(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b1d10(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b1d38(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b1280(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b13c8(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b17e8(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b279c(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b27c4(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b31e8(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b3330(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b3210(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);
TrRet tie_4b27f0(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);

const uint32_t kTieRestAddrs[] = {0x001da090u, 0x001da0a0u, 0x001da0b0u, 0x001da0c0u, 0x001da0d0u, 0x001da370u, 0x001da380u, 0x001da390u, 0x001da3a0u, 0x001da3b0u, 0x001da3c0u, 0x001da3d0u, 0x001da3e0u, 0x001da3f0u, 0x001da400u, 0x001da410u, 0x001da440u, 0x001da450u, 0x001da460u, 0x001da470u, 0x001da480u, 0x001da490u, 0x001da4a0u, 0x001da4b0u, 0x001da4c0u, 0x001da4d0u, 0x001da4e0u, 0x001daaf0u, 0x001dab10u, 0x001dab20u, 0x001dbce0u, 0x001e0f50u, 0x001e0f54u, 0x001e0f64u, 0x001e0f68u, 0x001e0f6cu, 0x001e0f70u, 0x001e0f74u, 0x001e0f7cu, 0x001e0f80u, 0x001e0f84u, 0x001e0f88u, 0x001e0f8cu, 0x001e0f90u, 0x001e10e8u, 0x00240880u, 0x00241880u, 0x00242080u, 0x00242880u, 0x00243080u, 0x00243480u, 0x00243880u, 0x00243a80u, 0x00243c80u, 0x002eecb0u, 0x002eecc0u, 0x002eecd0u, 0x002eece0u, 0x002eecf0u, 0x002eed00u, 0x002eed10u, 0x002eed20u, 0x002eed30u, 0x004af5e0u, 0x004b0990u, 0x004b1d60u, 0x004b2aa0u};
const int kTieRestAddrCount = 67;
const TieRestRoutine kTieRestRoutines[] = {{0x004b0990u, 0x1380u, &tie_4b0990}, {0x004b1d60u, 0xa3cu, &tie_4b1d60}, {0x004b2aa0u, 0x748u, &tie_4b2aa0}, {0x004af5e0u, 0x2cu, &tie_4af5e0}, {0x004b1d10u, 0x28u, &tie_4b1d10}, {0x004b1d38u, 0x28u, &tie_4b1d38}, {0x004b1280u, 0x148u, &tie_4b1280}, {0x004b13c8u, 0x0u, &tie_4b13c8}, {0x004b17e8u, 0x0u, &tie_4b17e8}, {0x004b279cu, 0x28u, &tie_4b279c}, {0x004b27c4u, 0x28u, &tie_4b27c4}, {0x004b31e8u, 0x28u, &tie_4b31e8}, {0x004b3330u, 0x38u, &tie_4b3330}, {0x004b3210u, 0x158u, &tie_4b3210}, {0x004b27f0u, 0x2b0u, &tie_4b27f0}};
const int kTieRestRoutineCount = 15;

TrRet tie_4b0990(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b0990
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v1 = g_xr[3];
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
    sp = g_xr[29];
    s8 = g_xr[30];
    ra = g_xr[31];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(at, 0x70000000u);
    sd_(0x70003ff8u, ra.lo);
    sd_(0x70003ff0u, s8.lo);
    sd_(0x70003fe8u, sp.lo);
    sd_(0x70003fe0u, s7.lo);
    sd_(0x70003fd8u, s6.lo);
    sd_(0x70003fd0u, s5.lo);
    sd_(0x70003fc8u, s4.lo);
    sd_(0x70003fc0u, s3.lo);
    sd_(0x70003fb8u, s2.lo);
    sd_(0x70003fb0u, s1.lo);
    sd_(0x70003fa8u, s0.lo);
    set32(a0, 0x10010000u);
    a1.lo = zero.lo | 0x100;
    set32(ra, 0x70000000u);
    set32(v1, lw_(LV(tie_rec::kNearBytes)));
    set32(v0, LV(tie_rec::kNearList));
    set32(at, (tie_rec::kSpr + tie_rec::kSprList));
    set32(v1, v1.w() + 0xc);
    sw_(0x1000d480u, at.w());
    set32(v1, v1.w() >> 4);
    sw_(0x1000d410u, v0.w());
    {
        const bool c = v1.lo == zero.lo;
        sw_(0x1000d420u, v1.w());
        if (c) goto L_4b1cc0;
    }
    sw_(a0.w() + -0x2c00, a1.w());
    set32(ra, (LV(0x004b0990u) + 0x70u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b1d10(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
    set32(at, (tie_rec::kSpr + tie_rec::kSprClassList));
    set32(v0, LV(tie_rec::kSecondList));
    set32(v1, zero.w() + 0x80);
    sw_(a0.w() + -0x2b80, at.w());
    sw_(a0.w() + -0x2bf0, v0.w());
    sw_(a0.w() + -0x2be0, v1.w());
    sw_(a0.w() + -0x2c00, a1.w());
    set32(t8, zero.w() + 0x1);
    set32(ra, (LV(0x004b0990u) + 0x98u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b1d10(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
    set32(t9, (tie_rec::kSpr + tie_rec::kSprClassList));
    set32(sp, 0x70000000u);
    set32(s8, lw_(LV(tie_rec::kCursor)));
    set32(t9, 0x70002ff0u);
    set32(at, lw_(LV(tie_rec::kTies)));
    set32(v0, lw_(LV(tie_rec::kColours)));
    set32(v1, lw_(LV(tie_rec::kMatrices)));
    sw_((tie_rec::kSpr + tie_rec::kSprTies), at.w());
    sw_((tie_rec::kSpr + tie_rec::kSprColours), v0.w());
    sw_((tie_rec::kSpr + tie_rec::kSprMatrices), v1.w());
    t2 = lq(LV(0x001da480u));
    t3 = lq(LV(0x001da490u));
    t4 = lq(LV(0x001da4b0u));
    t5 = lq(LV(0x001da4c0u));
    t6 = lq(LV(0x001da4d0u));
    t7 = lq(LV(0x001da4e0u));
    sq(0x70003e00u, t2);
    sq(0x70003e10u, t3);
    sq(0x70003e20u, t4);
    sq(0x70003e30u, t5);
    sq(0x70003e40u, t6);
    sq(0x70003e50u, t7);
    t2 = lq(LV(0x001da4a0u));
    t3 = lq(LV(0x001da3a0u));
    sq(0x70003e60u, t2);
    sq(0x70003e70u, t3);
    t2 = lq(LV(0x001da440u));
    t3 = lq(LV(0x001da450u));
    t4 = lq(LV(0x001da460u));
    t5 = lq(LV(0x001da470u));
    sq(0x70003e80u, t2);
    sq(0x70003e90u, t3);
    sq(0x70003ea0u, t4);
    sq(0x70003eb0u, t5);
    t2 = lq(LV(0x001da370u));
    t3 = lq(LV(0x001da380u));
    t4 = lq(LV(0x001da3c0u));
    fr[11] = u2f(t8.w());
    t5 = lq(LV(0x001da3f0u));
    fr[9] = u2f(zero.w());
    t6 = lq(LV(0x001da3e0u));
    { Q128 unused; alu_(0x04180004u, zero, zero, unused, lo, hi); }
    t7 = lq(LV(0x001da400u));
L_4b0ae8:
    set32(t8, lw_(t9.w() + 0x10));
    set32(t9, t9.w() + 0x10);
    set32(at, lw_(t9.w() + 0xc));
    set32(v0, ra.w() + 0x1000);
    {
        const bool c = t8.lo == zero.lo;
        set32(s6, static_cast<uint32_t>(static_cast<int16_t>(lhu_(t9.w() + 0x8))));
        if (c) goto L_4b1c68;
    }
    if (at.lo == zero.lo) goto L_4b0ae8;
    set32(s6, s6.w() + v0.w());
    s7.lo = lbu_(t9.w() + 0xc);
    {
        const bool c = s7.lo == zero.lo;
        s5.lo = lbu_(t8.w() + tie_rec::kClassCount0);
        if (c) goto L_4b0b40;
    }
    set32(s4, lw_(t8.w() + tie_rec::kClassChunks0));
    set32(s3, zero.w() + 0x0);
    set32(s5, s5.w() << 4);
    set32(s5, s4.w() + s5.w());
    set32(s2, lw_(s4.w() + 0x0));
    goto L_4b0b98;
L_4b0b40:
    s7.lo = lbu_(t9.w() + 0xd);
    {
        const bool c = s7.lo == zero.lo;
        s5.lo = lbu_(t8.w() + tie_rec::kClassCount1);
        if (c) goto L_4b0b70;
    }
    set32(s4, lw_(t8.w() + tie_rec::kClassChunks1));
    set32(s3, zero.w() + 0x1);
    set32(s5, s5.w() << 4);
    set32(s5, s4.w() + s5.w());
    set32(s2, lw_(s4.w() + 0x0));
    goto L_4b0b98;
L_4b0b70:
    s7.lo = lbu_(t9.w() + 0xe);
    {
        const bool c = s7.lo == zero.lo;
        s5.lo = lbu_(t8.w() + tie_rec::kClassCount2);
        if (c) goto L_4b0ae8;
    }
    set32(s4, lw_(t8.w() + tie_rec::kClassChunks2));
    set32(s3, zero.w() + 0x2);
    set32(s5, s5.w() << 4);
    set32(s5, s4.w() + s5.w());
    set32(s2, lw_(s4.w() + 0x0));
L_4b0b98:
    set32(at, lw_(ra.w() + tie_rec::kSprTies));
    a0.lo = s6.lo + zero.lo;
    set32(v0, lw_(ra.w() + tie_rec::kSprColours));
    a1.lo = zero.lo + zero.lo;
    set32(v1, lw_(ra.w() + tie_rec::kSprMatrices));
    set32(s0, ra.w() + 0x2000);
    t1.lo = zero.lo | 0x9999;
    set32(t1, zero.w() + t1.w());
L_4b0bbc:
    a3.lo = lw_(a0.w() + 0x0);
    set32(a0, a0.w() + 0x4);
    a2.lo = a3.lo & 0xfff;
    set32(a1, a1.w() + 0x1);
    set32(a2, a2.w() << 5);
    t0.lo = zero.lo | 0xffff;
    set32(a2, at.w() + a2.w());
    set32(a3, a3.w() >> 12);
    a2.lo = lhu_(a2.w() + tie_rec::kInstSlot);
    {
        const bool c = a2.lo == t0.lo;
        set32(a2, a2.w() << 4);
        if (c) goto L_4b0c1c;
    }
    set32(a2, a2.w() + v0.w());
    set32(t0, a3.w() >> 13);
    a3.lo = a3.lo & 0x1fff;
    sw_(s0.w() + 0x4, a2.w());
    set32(a3, a3.w() << 4);
    sw_(s0.w() + 0x8, t0.w());
    set32(a3, a3.w() + v1.w());
    sw_(s0.w() + 0x0, a3.w());
    set32(s0, s0.w() + 0x10);
    t1 = pminw(t1, t0);
    cop2_k<0x48a00000u>(zero);
L_4b0c1c:
    {
        const bool c = a1.lo != s7.lo;
        t0.lo = s0.lo & 0xfff;
        if (c) goto L_4b0bbc;
    }
    {
        const bool c = t0.lo == zero.lo;
        set32(t0, t0.w() >> 4);
        if (c) goto L_4b1c40;
    }
    fr[1] = u2f(t1.w());
L_4b0c34:
    {
        const bool c = s4.lo == s5.lo;
        set32(t1, f2u(fr[1]));
        if (c) goto L_4b1c40;
    }
    at.lo = lbu_(s4.w() + 0x5);
    t1.lo = static_cast<int64_t>(at.lo) < static_cast<int64_t>(t1.lo) ? 1 : 0;
    t1.lo = t1.lo ^ 0x1;
    set32(t1, t1.w() << 1);
    at.lo = lbu_(s4.w() + 0x4);
    set32(a0, s2.w() + 0x10);
    sq(sp.w() + 0x0, t2);
    set32(s8, s8.w() + 0x10);
    sw_(sp.w() + 0x4, s2.w());
    set32(sp, sp.w() + 0x10);
    set32(v0, lw_(t8.w() + tie_rec::kClassData));
    set32(v1, zero.w() + 0x1);
L_4b0c78:
    set32(a1, lw_(a0.w() + 0x0));
    set32(a0, a0.w() + 0x4);
    sq(sp.w() + 0x0, t2);
    set32(a2, zero.w() + 0x5);
    sb_(sp.w() + 0x0, a2.w());
    set32(a1, a1.w() + v0.w());
    sb_(sp.w() + 0xe, a2.w());
    set32(s8, s8.w() + 0x10);
    sh_(sp.w() + 0xc, v1.w());
    set32(v1, v1.w() + 0x5);
    sw_(sp.w() + 0x4, a1.w());
    set32(at, at.w() + -0x1);
    {
        const bool c = at.lo != zero.lo;
        set32(sp, sp.w() + 0x10);
        if (c) goto L_4b0c78;
    }
    v0.lo = lbu_(s4.w() + 0x7);
    set32(at, s2.w() + 0x20);
    sq(sp.w() + 0x0, t3);
    set32(v1, v1.w() + 0x4000);
    sw_(sp.w() + 0x4, at.w());
    sb_(sp.w() + 0x0, v0.w());
    v0.lo = lbu_(s4.w() + 0x6);
    sb_(sp.w() + 0xe, v0.w());
    set32(s8, s8.w() + 0x10);
    sh_(sp.w() + 0xc, v1.w());
    set32(sp, sp.w() + 0x10);
    at.lo = lbu_(s4.w() + 0x8);
    v0.lo = lbu_(s4.w() + 0x9);
    set32(s8, s8.w() + 0x20);
    sq(sp.w() + 0x0, t4);
    set32(at, at.w() << 4);
    sb_(sp.w() + 0x0, v0.w());
    set32(v0, v0.w() << 1);
    sb_(sp.w() + 0xe, v0.w());
    set32(at, at.w() + s2.w());
    sw_(sp.w() + 0x4, at.w());
    set32(sp, sp.w() + 0x10);
    a2.lo = lbu_(s4.w() + 0xe);
    set32(s0, f2u(fr[9]));
    a2.lo = a2.lo & 0x8;
    at = lq(ra.w() + 0x3e80);
    s0.lo = s0.lo ^ a2.lo;
    v0 = lq(ra.w() + 0x3e90);
    {
        const bool c = s0.lo == zero.lo;
        v1 = lq(ra.w() + 0x3eb0);
        if (c) goto L_4b0d58;
    }
    if (a2.lo != zero.lo) {
        v1 = lq(ra.w() + 0x3ea0);
        goto L_4b0d40;
    }
L_4b0d40:
    sq(sp.w() + 0x0, at);
    fr[9] = u2f(a2.w());
    sq(sp.w() + 0x10, v0);
    set32(s8, s8.w() + 0x30);
    sq(sp.w() + 0x20, v1);
    set32(sp, sp.w() + 0x30);
L_4b0d58:
    a3.lo = lbu_(s4.w() + 0xe);
    set32(v1, 0x10000000u);
    sq(sp.w() + 0x0, zero);
    v0.lo = a3.lo & 0x1;
    {
        const bool c = v0.lo != zero.lo;
        set32(at, 0x14000000u);
        if (c) goto L_4b0f90;
    }
    sw_(sp.w() + 0x0, v1.w());
    set32(at, 0x14000008u);
    set32(at, at.w() + t1.w());
    sw_(sp.w() + 0xc, at.w());
    set32(sp, sp.w() + 0x10);
L_4b0d88:
    a2.lo = lbu_(s4.w() + 0xb);
    set32(s0, ra.w() + 0x2000);
    set32(s2, lw_(s4.w() + 0x10));
    set32(at, zero.w() + 0x8);
    a1.lo = lbu_(s4.w() + 0x5);
    set32(s1, zero.w() + 0x0);
    t1.lo = lbu_(s4.w() + 0xa);
    a3.lo = a3.lo & at.lo;
    set32(s4, s4.w() + 0x10);
    set32(a3, a3.w() + a2.w());
    if (a3.lo == at.lo) {
        fr[11] = u2f(zero.w());
        goto L_4b0db8;
    }
L_4b0db8:
    set32(at, lw_(s0.w() + 0x0));
    set32(v1, t1.w() + 0x3);
    set32(v0, lw_(s0.w() + 0x4));
    set32(v1, v1.w() >> 2);
    sq(sp.w() + 0x0, t5);
    sw_(sp.w() + 0x4, at.w());
    a0.lo = sp.lo & 0xe00;
    a3.lo = lbu_(s0.w() + 0x8);
    set32(at, zero.w() + 0x2);
    sq(sp.w() + 0x10, t6);
    a3.lo = static_cast<int64_t>(a3.lo) < static_cast<int64_t>(a1.lo) ? 1 : 0;
    sb_(sp.w() + 0x10, v1.w());
    set32(v1, v1.w() << 4);
    sw_(sp.w() + 0x14, v0.w());
    set32(v0, v0.w() + v1.w());
    sb_(sp.w() + 0x1e, t1.w());
    set32(s8, s8.w() + 0x30);
    {
        const bool c = a3.lo == zero.lo;
        sq(sp.w() + 0x20, t7);
        if (c) goto L_4b0e10;
    }
    sb_(sp.w() + 0x2c, at.w());
L_4b0e10:
    sw_(s0.w() + 0x4, v0.w());
    set32(s0, s0.w() + 0x10);
    set32(at, zero.w() + 0xe00);
    set32(sp, sp.w() + 0x30);
    {
        const bool c = a0.lo == at.lo;
        set32(s1, s1.w() + 0x1);
        if (c) goto L_4b0fd0;
    }
    if (s1.lo != t0.lo) goto L_4b0db8;
    if (a2.lo == zero.lo) goto L_4b0c34;
L_4b0e38:
    set32(s4, s4.w() + -0x10);
    t1.lo = lbu_(s4.w() + 0xe);
    set32(s2, lw_(s4.w() + 0x0));
    v0.lo = t1.lo & 0x6;
    {
        const bool c = v0.lo != zero.lo;
        a0.lo = v0.lo & 0x2;
        if (c) goto L_4b1110;
    }
    set32(v0, lw_(t8.w() + tie_rec::kClassData));
    set32(v1, zero.w() + 0x3);
    at.lo = lbu_(s4.w() + 0xb);
    set32(at, at.w() << 4);
    a0.lo = lbu_(s4.w() + 0x4);
    set32(at, at.w() + s2.w());
L_4b0e68:
    set32(a1, lw_(at.w() + 0x0));
    set32(at, at.w() + 0x4);
    sq(sp.w() + 0x0, t2);
    set32(a2, zero.w() + 0x5);
    sb_(sp.w() + 0x0, a2.w());
    set32(a1, a1.w() + v0.w());
    sb_(sp.w() + 0xe, a2.w());
    set32(s8, s8.w() + 0x10);
    sh_(sp.w() + 0xc, v1.w());
    set32(v1, v1.w() + 0x5);
    sw_(sp.w() + 0x4, a1.w());
    set32(a0, a0.w() + -0x1);
    {
        const bool c = a0.lo != zero.lo;
        set32(sp, sp.w() + 0x10);
        if (c) goto L_4b0e68;
    }
    v0 = lq(ra.w() + 0x3e00);
    at.lo = lbu_(s4.w() + 0xb);
    set32(s8, s8.w() + 0x10);
    sq(sp.w() + 0x0, v0);
    set32(at, at.w() << 4);
    set32(at, at.w() + s2.w());
    set32(at, at.w() + 0x10);
    sw_(sp.w() + 0x4, at.w());
    set32(sp, sp.w() + 0x10);
    {
        const bool c = t1.lo != zero.lo;
        v0.lo = lbu_(s4.w() + 0xf);
        if (c) goto L_4b1068;
    }
    v1 = lq(ra.w() + 0x3e10);
    set32(s8, s8.w() + 0x20);
    at.lo = lbu_(s4.w() + 0xb);
    set32(at, at.w() << 4);
    sq(sp.w() + 0x0, v1);
    set32(at, at.w() + s2.w());
    sb_(sp.w() + 0x0, v0.w());
    set32(at, at.w() + 0x30);
    a0 = lq(ra.w() + 0x3e20);
    set32(v0, v0.w() << 2);
    sb_(sp.w() + 0xe, v0.w());
    set32(s4, s4.w() + 0x10);
    sw_(sp.w() + 0x4, at.w());
    set32(s0, ra.w() + 0x2000);
    sq(sp.w() + 0x10, a0);
    set32(s1, zero.w() + 0x0);
    set32(s2, lw_(s4.w() + 0x0));
    set32(sp, sp.w() + 0x20);
L_4b0f20:
    set32(at, f2u(fr[9]));
    v0 = lq(ra.w() + 0x3e80);
    {
        const bool c = at.lo == zero.lo;
        v1 = lq(ra.w() + 0x3e80);
        if (c) goto L_4b0f50;
    }
    sq(sp.w() + 0x0, v0);
    fr[9] = u2f(zero.w());
    sq(sp.w() + 0x10, v1);
    set32(s8, s8.w() + 0x30);
    v0 = lq(ra.w() + 0x3eb0);
    sq(sp.w() + 0x20, v0);
    set32(sp, sp.w() + 0x30);
L_4b0f50:
    set32(at, lw_(s0.w() + 0x0));
    set32(s1, s1.w() + 0x1);
    sq(sp.w() + 0x0, t5);
    set32(s0, s0.w() + 0x10);
    sw_(sp.w() + 0x4, at.w());
    a0.lo = sp.lo & 0xe00;
    set32(a1, zero.w() + 0xe00);
    set32(s8, s8.w() + 0x20);
    sq(sp.w() + 0x10, t7);
    set32(sp, sp.w() + 0x20);
    if (a0.lo == a1.lo) goto L_4b1020;
    if (s1.lo != t0.lo) goto L_4b0f50;
    goto L_4b0c34;
L_4b0f90:
    set32(v1, lw_(LV(0x001daaf0u)));
    a3.lo = a3.lo & 0xf0;
    at = lq(ra.w() + 0x3e70);
    set32(a3, a3.w() << 2);
    sq(sp.w() + 0x0, at);
    set32(v1, a3.w() + v1.w());
    sw_(sp.w() + 0x4, v1.w());
    set32(v1, 0x10000000u);
    sq(sp.w() + 0x10, zero);
    set32(at, 0x14000000u);
    sw_(sp.w() + 0x10, v1.w());
    set32(at, 0x1400000cu);
    sw_(sp.w() + 0x1c, at.w());
    set32(s8, s8.w() + 0x10);
    set32(sp, sp.w() + 0x20);
    goto L_4b0d88;
L_4b0fd0:
    set32(v0, ra.w() + 0x0);
    set32(a0, 0x10010000u);
    set32(at, sp.w() - v0.w());
    sw_(0x1000d080u, v0.w());
    set32(v1, s8.w() - at.w());
    sw_(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    sw_(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    sw_(0x1000d000u, v1.w());
    sp.lo = v0.lo + zero.lo;
    set32(ra, (LV(0x004b0990u) + 0x678u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b1d38(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
    if (s1.lo != t0.lo) goto L_4b0db8;
    if (a2.lo == zero.lo) goto L_4b0c34;
    goto L_4b0e38;
L_4b1020:
    set32(v0, ra.w() + 0x0);
    set32(a0, 0x10010000u);
    set32(at, sp.w() - v0.w());
    sw_(0x1000d080u, v0.w());
    set32(v1, s8.w() - at.w());
    sw_(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    sw_(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    sw_(0x1000d000u, v1.w());
    sp.lo = v0.lo + zero.lo;
    set32(ra, (LV(0x004b0990u) + 0x6c8u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b1d38(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
    if (s1.lo != t0.lo) goto L_4b0f50;
    goto L_4b0c34;
L_4b1068:
    set32(a0, v0.w() << 4);
    set32(a0, a0.w() + sp.w());
    a0.lo = a0.lo & 0xffff;
    set32(a0, a0.w() + -0xe00);
    {
        const bool c = static_cast<int64_t>(a0.lo) <= 0;
        set32(a2, ra.w() + 0x0);
        if (c) goto L_4b10b0;
    }
    set32(a0, 0x10010000u);
    set32(at, sp.w() - a2.w());
    sw_(0x1000d080u, a2.w());
    set32(v1, s8.w() - at.w());
    sw_(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    sw_(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    sw_(0x1000d000u, v1.w());
    sp.lo = a2.lo + zero.lo;
    set32(ra, (LV(0x004b0990u) + 0x720u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b1d38(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
L_4b10b0:
    at = lq(ra.w() + 0x3e60);
    set32(s8, s8.w() + 0x10);
    set32(a0, v0.w() << 2);
    sq(sp.w() + 0x0, at);
    set32(at, v0.w() << 4);
    sb_(sp.w() + 0x0, v0.w());
    v1.lo = lbu_(s4.w() + 0xb);
    set32(s8, s8.w() + at.w());
    sb_(sp.w() + 0xe, a0.w());
    set32(at, v1.w() << 4);
    set32(sp, sp.w() + 0x10);
    set32(at, at.w() + 0x30);
    set32(at, at.w() + s2.w());
    set32(ra, (LV(0x004b0990u) + 0x758u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[3] = v1; g_xr[29] = sp; g_xr[31] = ra; { const TrRet r = tie_4b1280(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } t1 = g_xr[9]; sp = g_xr[29]; ra = g_xr[31];
    a0 = lq(ra.w() + 0x3e20);
    sq(sp.w() + 0x0, a0);
    set32(sp, sp.w() + 0x10);
    set32(s8, s8.w() + 0x10);
    set32(s4, s4.w() + 0x10);
    set32(s0, ra.w() + 0x2000);
    set32(s1, zero.w() + 0x0);
    set32(s2, lw_(s4.w() + 0x0));
    goto L_4b0f20;
L_4b1110:
    at.lo = lbu_(s4.w() + 0xb);
    set32(v1, zero.w() + 0x3);
    set32(a3, (LV(0x004b0990u) + 0xa38u));
    set32(v0, lw_(t8.w() + tie_rec::kClassData));
    set32(at, at.w() << 4);
    {
        const bool c = a0.lo != zero.lo;
        s5 = pcpyld(s5, zero);
        if (c) goto L_4b1138;
    }
    set32(a3, (LV(0x004b0990u) + 0xe58u));
L_4b1138:
    a0.lo = lbu_(s4.w() + 0x4);
    set32(at, at.w() + s2.w());
L_4b1140:
    set32(a1, lw_(at.w() + 0x0));
    set32(at, at.w() + 0x4);
    sq(sp.w() + 0x0, t2);
    set32(s1, zero.w() + 0x5);
    sb_(sp.w() + 0x0, s1.w());
    set32(a1, a1.w() + v0.w());
    sb_(sp.w() + 0xe, s1.w());
    set32(s8, s8.w() + 0x10);
    sh_(sp.w() + 0xc, v1.w());
    set32(v1, v1.w() + 0x5);
    sw_(sp.w() + 0x4, a1.w());
    set32(a0, a0.w() + -0x1);
    {
        const bool c = a0.lo != zero.lo;
        set32(sp, sp.w() + 0x10);
        if (c) goto L_4b1140;
    }
    at.lo = lbu_(s4.w() + 0xb);
    set32(s1, zero.w() + 0x0);
    v0 = lq(ra.w() + 0x3e00);
    set32(s8, s8.w() + 0x20);
    sq(sp.w() + 0x0, v0);
    set32(at, at.w() << 4);
    a0 = lq(ra.w() + 0x3e30);
    set32(at, at.w() + s2.w());
    set32(s2, lw_(s4.w() + 0x10));
    set32(v0, at.w() + 0x10);
    sw_(sp.w() + 0x4, v0.w());
    set32(s0, ra.w() + 0x2000);
    sq(sp.w() + 0x10, a0);
    set32(s5, at.w() + 0x30);
    set32(a1, f2u(fr[9]));
    set32(sp, sp.w() + 0x20);
    {
        const bool c = a1.lo == zero.lo;
        a0 = lq(ra.w() + 0x3e80);
        if (c) goto L_4b11e0;
    }
    a1 = lq(ra.w() + 0x3e90);
    fr[9] = u2f(zero.w());
    sq(sp.w() + 0x0, a0);
    set32(s8, s8.w() + 0x30);
    a0 = lq(ra.w() + 0x3eb0);
    sq(sp.w() + 0x10, a1);
    sq(sp.w() + 0x20, a0);
    set32(sp, sp.w() + 0x30);
L_4b11e0:
    a1.lo = lbu_(s4.w() + 0xf);
    set32(a0, a1.w() << 5);
    set32(a0, a0.w() + sp.w());
    a0.lo = a0.lo & 0xffff;
    set32(a0, a0.w() + -0xe00);
    if (static_cast<int64_t>(a0.lo) > 0) goto L_4b1c00;
L_4b1200:
    set32(v1, lw_(s0.w() + 0x0));
    set32(s1, s1.w() + 0x1);
    sq(sp.w() + 0x0, t5);
    set32(s8, s8.w() + 0x30);
    a1.lo = lbu_(s4.w() + 0xf);
    sw_(sp.w() + 0x4, v1.w());
    at = lq(ra.w() + 0x3e50);
    set32(a0, a1.w() << 2);
    sq(sp.w() + 0x10, at);
    set32(t1, a1.w() << 1);
    set32(at, a1.w() << 5);
    sb_(sp.w() + 0x10, t1.w());
    sb_(sp.w() + 0x1e, a0.w());
    set32(sp, sp.w() + 0x20);
    {
        const uint32_t target = a3.w();
        set32(s8, s8.w() + at.w());
        set32(ra, (LV(0x004b0990u) + 0x8b0u));
        g_xr[1] = at; g_xr[2] = v0; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3; g_xr[12] = t4; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[16] = s0; g_xr[17] = s1; g_xr[18] = s2; g_xr[19] = s3; g_xr[20] = s4; g_xr[21] = s5; g_xr[22] = s6; g_xr[23] = s7; g_xr[24] = t8; g_xr[25] = t9; g_xr[26] = k0; g_xr[27] = k1; g_xr[29] = sp; g_xr[30] = s8; g_xr[31] = ra;
        const TrRet r = target == (LV(0x004b0990u) + 0xa38u) ? tie_4b13c8(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]) : target == (LV(0x004b0990u) + 0xe58u) ? tie_4b17e8(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]) : dispatch_tr(target, a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]);
        at = g_xr[1]; v1 = g_xr[3]; a0 = g_xr[4]; a1 = g_xr[5]; a2 = g_xr[6]; a3 = g_xr[7]; t0 = g_xr[8]; t1 = g_xr[9]; t2 = g_xr[10]; t3 = g_xr[11]; t4 = g_xr[12]; t5 = g_xr[13]; t6 = g_xr[14]; t7 = g_xr[15]; s0 = g_xr[16]; s1 = g_xr[17]; s2 = g_xr[18]; s3 = g_xr[19]; s4 = g_xr[20]; s5 = g_xr[21]; s6 = g_xr[22]; s7 = g_xr[23]; t8 = g_xr[24]; t9 = g_xr[25]; k0 = g_xr[26]; k1 = g_xr[27]; sp = g_xr[29]; s8 = g_xr[30]; ra = g_xr[31];
        v0.lo = r.v0;
        fr[0] = r.f0;
    }
    v0 = lq(ra.w() + 0x3e40);
    set32(s0, s0.w() + 0x10);
    sq(sp.w() + 0x0, v0);
    {
        const bool c = s1.lo != t0.lo;
        set32(sp, sp.w() + 0x10);
        if (c) goto L_4b11e0;
    }
    sq(sp.w() + 0x0, zero);
    set32(at, 0x10000000u);
    sw_(sp.w() + 0x0, at.w());
    set32(at, 0x11000000u);
    sw_(sp.w() + 0x8, at.w());
    set32(sp, sp.w() + 0x10);
    set32(s8, s8.w() + 0x10);
    set32(s4, s4.w() + 0x10);
    s5 = pcpyud(s5, zero);
    goto L_4b0c34;
    set32(v1, lw_(LV(0x001daaf0u)));
    t1.lo = t1.lo & 0xfc;
    set32(t1, t1.w() << 2);
    set32(v1, t1.w() + v1.w());
    lqc2_(2, v1.w() + 0x0);
    lqc2_(3, v1.w() + 0x10);
    lqc2_(5, v1.w() + 0x30);
L_4b129c:
    set32(v0, v0.w() + -0x1);
    a1 = lq(at.w() + 0x0);
    set32(v1, a1.w() << 16);
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(a1.w()) >> 16));
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 16));
    cop2_k<0x48a00000u>(zero);
    alu_(0x70a52ee8u, a1, a1, a1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    v1 = pextlw(t1, v1);
    cop2_k<0x48a30800u>(v1);
    cop2_k<0x4be1093eu>(at);
    cop2_k<0x4b8111bcu>(at);
    cop2_k<0x4b8118bdu>(at);
    cop2_k<0x4b80298bu>(zero);
    cop2_k<0x4be6317eu>(a2);
    cop2_k<0x48233000u>(v1);
    v1 = ppach(v1, v1);
    sw_(sp.w() + 0x0, v1.w());
    set32(v1, a1.w() << 16);
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(a1.w()) >> 16));
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 16));
    cop2_k<0x48a00000u>(zero);
    alu_(0x70a52ee8u, a1, a1, a1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    v1 = pextlw(t1, v1);
    cop2_k<0x48a30800u>(v1);
    cop2_k<0x4be1093eu>(at);
    cop2_k<0x4b8111bcu>(at);
    cop2_k<0x4b8118bdu>(at);
    cop2_k<0x4b80298bu>(zero);
    cop2_k<0x4be6317eu>(a2);
    cop2_k<0x48233000u>(v1);
    v1 = ppach(v1, v1);
    sw_(sp.w() + 0x4, v1.w());
    set32(v1, a1.w() << 16);
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(a1.w()) >> 16));
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 16));
    cop2_k<0x48a00000u>(zero);
    alu_(0x70a52ee8u, a1, a1, a1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    v1 = pextlw(t1, v1);
    cop2_k<0x48a30800u>(v1);
    cop2_k<0x4be1093eu>(at);
    cop2_k<0x4b8111bcu>(at);
    cop2_k<0x4b8118bdu>(at);
    cop2_k<0x4b80298bu>(zero);
    cop2_k<0x4be6317eu>(a2);
    cop2_k<0x48233000u>(v1);
    v1 = ppach(v1, v1);
    sw_(sp.w() + 0x8, v1.w());
    set32(v1, a1.w() << 16);
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(a1.w()) >> 16));
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 16));
    cop2_k<0x48a00000u>(zero);
    v1 = pextlw(t1, v1);
    cop2_k<0x48a30800u>(v1);
    cop2_k<0x4be1093eu>(at);
    cop2_k<0x4b8111bcu>(at);
    cop2_k<0x4b8118bdu>(at);
    cop2_k<0x4b80298bu>(zero);
    cop2_k<0x48233000u>(v1);
    cop2_k<0x4be6317eu>(a2);
    cop2_k<0x48233000u>(v1);
    v1 = ppach(v1, v1);
    sw_(sp.w() + 0xc, v1.w());
    set32(at, at.w() + 0x10);
    {
        const bool c = v0.lo != zero.lo;
        set32(sp, sp.w() + 0x10);
        if (c) goto L_4b129c;
    }
    set32(ra, 0x70000000u);
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3; g_xr[12] = t4; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[16] = s0; g_xr[17] = s1; g_xr[18] = s2; g_xr[19] = s3; g_xr[20] = s4; g_xr[21] = s5; g_xr[22] = s6; g_xr[23] = s7; g_xr[24] = t8; g_xr[25] = t9; g_xr[29] = sp; g_xr[30] = s8; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
    cop2_k<0x4bc007d3u>(zero);
    lqc2_(1, v1.w() + 0x60);
    set32(at, s5.w() + zero.w());
    lqc2_(2, v1.w() + 0x70);
    lqc2_(3, v1.w() + 0x80);
    lqc2_(9, v1.w() + 0x90);
    lqc2_(30, LV(0x001dab10u));
    fr[3] = u2f(a3.w());
    cop2_k<0x4bfdef6cu>(sp);
    fr[4] = u2f(t0.w());
    cop2_k<0x4a2007e8u>(zero);
    fr[5] = u2f(s1.w());
    cop2_k<0x4bfeef43u>(s8);
    fr[6] = u2f(s2.w());
    v0 = lq(at.w() + 0x0);
    set32(a2, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a2, static_cast<uint32_t>(static_cast<int32_t>(a2.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a2 = pextlw(v1, a2);
    cop2_k<0x48a00000u>(zero);
    a2 = pcpyld(a0, a2);
    cop2_k<0x48a00000u>(zero);
    set32(a3, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a3, static_cast<uint32_t>(static_cast<int32_t>(a3.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlw(v1, a3);
    cop2_k<0x48a00000u>(zero);
    a3 = pcpyld(a0, a3);
    cop2_k<0x48a00000u>(zero);
    set32(t0, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t0, static_cast<uint32_t>(static_cast<int32_t>(t0.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t0 = pextlw(v1, t0);
    cop2_k<0x48a00000u>(zero);
    t0 = pcpyld(a0, t0);
    cop2_k<0x48a00000u>(zero);
    set32(t1, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(t1.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    t1 = pextlw(v1, t1);
    cop2_k<0x48a67800u>(a2);
    t1 = pcpyld(a0, t1);
    cop2_k<0x48a78000u>(a3);
    cop2_k<0x48a88800u>(t0);
    cop2_k<0x48a99000u>(t1);
    vcallms_(0x2a);
    v0 = lq(at.w() + 0x10);
    set32(a2, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a2, static_cast<uint32_t>(static_cast<int32_t>(a2.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    a2 = pextlw(v1, a2);
    a2 = pcpyld(a0, a2);
    cop2_k<0x48a00000u>(zero);
    set32(a3, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a3, static_cast<uint32_t>(static_cast<int32_t>(a3.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlw(v1, a3);
    cop2_k<0x48a00000u>(zero);
    a3 = pcpyld(a0, a3);
    cop2_k<0x48a00000u>(zero);
    set32(t0, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t0, static_cast<uint32_t>(static_cast<int32_t>(t0.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t0 = pextlw(v1, t0);
    cop2_k<0x48a00000u>(zero);
    t0 = pcpyld(a0, t0);
    cop2_k<0x48a00000u>(zero);
    set32(t1, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(t1.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    t1 = pextlw(v1, t1);
    cop2_k<0x48a62800u>(a2);
    t1 = pcpyld(a0, t1);
    cop2_k<0x48a73000u>(a3);
    cop2_k<0x48a83800u>(t0);
    cop2_k<0x48a94000u>(t1);
L_4b15c0:
    v0 = lq(at.w() + 0x20);
    vcallms_(0x0);
    set32(a1, a1.w() + -0x1);
    cop2_k<0x48317800u>(s1);
    set32(a2, v0.w() << 21);
    cop2_k<0x48328000u>(s2);
    set32(v1, v0.w() << 10);
    sd_(sp.w() + 0x0, s1.lo);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    sd_(sp.w() + 0x8, s2.lo);
    set32(a2, static_cast<uint32_t>(static_cast<int32_t>(a2.w()) >> 19));
    cop2_k<0x48318800u>(s1);
    set32(a0, a0.w() << 3);
    cop2_k<0x48329000u>(s2);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    sd_(sp.w() + 0x10, s1.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    sd_(sp.w() + 0x18, s2.lo);
    a2 = pextlw(v1, a2);
    {
        const bool c = a1.lo == zero.lo;
        set32(sp, sp.w() + 0x20);
        if (c) goto L_4b17c0;
    }
    a2 = pcpyld(a0, a2);
    cop2_k<0x48a00000u>(zero);
    set32(a3, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a3, static_cast<uint32_t>(static_cast<int32_t>(a3.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlw(v1, a3);
    cop2_k<0x48a00000u>(zero);
    a3 = pcpyld(a0, a3);
    cop2_k<0x48a00000u>(zero);
    set32(t0, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t0, static_cast<uint32_t>(static_cast<int32_t>(t0.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t0 = pextlw(v1, t0);
    cop2_k<0x48a00000u>(zero);
    t0 = pcpyld(a0, t0);
    cop2_k<0x48a00000u>(zero);
    set32(t1, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(t1.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    t1 = pextlw(v1, t1);
    cop2_k<0x48a67800u>(a2);
    t1 = pcpyld(a0, t1);
    cop2_k<0x48a78000u>(a3);
    cop2_k<0x48a88800u>(t0);
    cop2_k<0x48a99000u>(t1);
    vcallms_(0x2a);
    set32(a1, a1.w() + -0x1);
    v0 = lq(at.w() + 0x30);
    cop2_k<0x48312800u>(s1);
    set32(a2, v0.w() << 21);
    cop2_k<0x48323000u>(s2);
    set32(v1, v0.w() << 10);
    sd_(sp.w() + 0x0, s1.lo);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    sd_(sp.w() + 0x8, s2.lo);
    set32(a2, static_cast<uint32_t>(static_cast<int32_t>(a2.w()) >> 19));
    cop2_k<0x48313800u>(s1);
    set32(a0, a0.w() << 3);
    cop2_k<0x48324000u>(s2);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    sd_(sp.w() + 0x10, s1.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    sd_(sp.w() + 0x18, s2.lo);
    a2 = pextlw(v1, a2);
    {
        const bool c = a1.lo == zero.lo;
        set32(sp, sp.w() + 0x20);
        if (c) goto L_4b17c0;
    }
    a2 = pcpyld(a0, a2);
    cop2_k<0x48a00000u>(zero);
    set32(a3, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a3, static_cast<uint32_t>(static_cast<int32_t>(a3.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlw(v1, a3);
    cop2_k<0x48a00000u>(zero);
    a3 = pcpyld(a0, a3);
    cop2_k<0x48a00000u>(zero);
    set32(t0, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t0, static_cast<uint32_t>(static_cast<int32_t>(t0.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t0 = pextlw(v1, t0);
    cop2_k<0x48a00000u>(zero);
    t0 = pcpyld(a0, t0);
    cop2_k<0x48a00000u>(zero);
    set32(t1, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(t1.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    t1 = pextlw(v1, t1);
    cop2_k<0x48a62800u>(a2);
    t1 = pcpyld(a0, t1);
    cop2_k<0x48a73000u>(a3);
    cop2_k<0x48a83800u>(t0);
    cop2_k<0x48a94000u>(t1);
    set32(at, at.w() + 0x20);
    goto L_4b15c0;
L_4b17c0:
    set32(a3, f2u(fr[3]));
    cop2_k<0x4bfdef6cu>(sp);
    set32(t0, f2u(fr[4]));
    cop2_k<0x4a2007e8u>(zero);
    set32(s1, f2u(fr[5]));
    cop2_k<0x4bfeef43u>(s8);
    set32(s2, f2u(fr[6]));
    set32(ra, 0x70000000u);
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3; g_xr[12] = t4; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[16] = s0; g_xr[17] = s1; g_xr[18] = s2; g_xr[19] = s3; g_xr[20] = s4; g_xr[21] = s5; g_xr[22] = s6; g_xr[23] = s7; g_xr[24] = t8; g_xr[25] = t9; g_xr[29] = sp; g_xr[30] = s8; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
    v0 = lq(s5.w() + 0x0);
    fr[2] = u2f(a3.w());
    lqc2_(4, v1.w() + 0x60);
    set32(at, s5.w() + zero.w());
    fr[3] = u2f(t0.w());
    fr[4] = u2f(s1.w());
    fr[5] = u2f(s2.w());
    fr[6] = u2f(s6.w());
    fr[7] = u2f(s7.w());
    fr[8] = u2f(t8.w());
    cop2_k<0x4bfce72cu>(gp);
    cop2_k<0x4be00753u>(zero);
    cop2_k<0x4bfdefa8u>(sp);
    lqc2_(31, LV(0x001dab20u));
    cop2_k<0x4be4e040u>(a0);
    cop2_k<0x4be4e081u>(a0);
    cop2_k<0x4be4e0c2u>(a0);
    a2 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    a2 = pextlb(a2, zero);
    cop2_k<0x48a00000u>(zero);
    a2 = psraw(a2, 24);
    cop2_k<0x48a00000u>(zero);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlb(a3, zero);
    cop2_k<0x48a00000u>(zero);
    a3 = psraw(a3, 24);
    cop2_k<0x48a00000u>(zero);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t0 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    v1 = lq(at.w() + 0x10);
    t0 = pextlb(t0, zero);
    t0 = psraw(t0, 24);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(s6, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = psraw(s6, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(s7, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = psraw(s7, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t8 = pextlb(v1, zero);
    cop2_k<0x48a67000u>(a2);
    t8 = pextlb(t8, zero);
    cop2_k<0x48a77800u>(a3);
    t8 = psraw(t8, 19);
    cop2_k<0x48a88000u>(t0);
    cop2_k<0x48b68800u>(s6);
    cop2_k<0x48b79000u>(s7);
    cop2_k<0x48b89800u>(t8);
    vcallms_(0x94);
    v0 = lq(at.w() + 0x20);
    a2 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    a2 = pextlb(a2, zero);
    cop2_k<0x48a00000u>(zero);
    a2 = psraw(a2, 24);
    cop2_k<0x48a00000u>(zero);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlb(a3, zero);
    cop2_k<0x48a00000u>(zero);
    a3 = psraw(a3, 24);
    cop2_k<0x48a00000u>(zero);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    v1 = lq(at.w() + 0x30);
    t0 = pextlb(v0, zero);
    t0 = pextlb(t0, zero);
    cop2_k<0x48a00000u>(zero);
    t0 = psraw(t0, 24);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(s6, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = psraw(s6, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(s7, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = psraw(s7, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t8 = pextlb(v1, zero);
    cop2_k<0x48a62000u>(a2);
    t8 = pextlb(t8, zero);
    cop2_k<0x48a72800u>(a3);
    t8 = psraw(t8, 19);
    cop2_k<0x48a83000u>(t0);
    cop2_k<0x48b63800u>(s6);
    cop2_k<0x48b74000u>(s7);
    cop2_k<0x48b84800u>(t8);
L_4b1a00:
    v0 = lq(at.w() + 0x40);
    set32(a1, a1.w() + -0x1);
    vcallms_(0x54);
    cop2_k<0x48318000u>(s1);
    a2 = pextlb(v0, zero);
    cop2_k<0x48328800u>(s2);
    a2 = pextlb(a2, zero);
    sd_(sp.w() + 0x0, s1.lo);
    a2 = psraw(a2, 24);
    sd_(sp.w() + 0x8, s2.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48319000u>(s1);
    a3 = pextlb(v0, zero);
    cop2_k<0x48329800u>(s2);
    a3 = pextlb(a3, zero);
    sd_(sp.w() + 0x10, s1.lo);
    a3 = psraw(a3, 24);
    sd_(sp.w() + 0x18, s2.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    {
        const bool c = a1.lo == zero.lo;
        set32(sp, sp.w() + 0x20);
        if (c) goto L_4b1bc0;
    }
    t0 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    v1 = lq(at.w() + 0x50);
    t0 = pextlb(t0, zero);
    t0 = psraw(t0, 24);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(s6, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = psraw(s6, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(s7, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = psraw(s7, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t8 = pextlb(v1, zero);
    cop2_k<0x48a67000u>(a2);
    t8 = pextlb(t8, zero);
    cop2_k<0x48a77800u>(a3);
    t8 = psraw(t8, 19);
    cop2_k<0x48a88000u>(t0);
    cop2_k<0x48b68800u>(s6);
    cop2_k<0x48b79000u>(s7);
    cop2_k<0x48b89800u>(t8);
    set32(a1, a1.w() + -0x1);
    vcallms_(0x94);
    v0 = lq(at.w() + 0x60);
    cop2_k<0x48313000u>(s1);
    a2 = pextlb(v0, zero);
    cop2_k<0x48323800u>(s2);
    a2 = pextlb(a2, zero);
    sd_(sp.w() + 0x0, s1.lo);
    a2 = psraw(a2, 24);
    sd_(sp.w() + 0x8, s2.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48314000u>(s1);
    a3 = pextlb(v0, zero);
    cop2_k<0x48324800u>(s2);
    a3 = pextlb(a3, zero);
    sd_(sp.w() + 0x10, s1.lo);
    a3 = psraw(a3, 24);
    sd_(sp.w() + 0x18, s2.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    {
        const bool c = a1.lo == zero.lo;
        set32(sp, sp.w() + 0x20);
        if (c) goto L_4b1bc0;
    }
    v1 = lq(at.w() + 0x70);
    t0 = pextlb(v0, zero);
    t0 = pextlb(t0, zero);
    cop2_k<0x48a00000u>(zero);
    t0 = psraw(t0, 24);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(s6, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = psraw(s6, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(s7, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = psraw(s7, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t8 = pextlb(v1, zero);
    cop2_k<0x48a62000u>(a2);
    t8 = pextlb(t8, zero);
    cop2_k<0x48a72800u>(a3);
    t8 = psraw(t8, 19);
    cop2_k<0x48a83000u>(t0);
    cop2_k<0x48b63800u>(s6);
    cop2_k<0x48b74000u>(s7);
    cop2_k<0x48b84800u>(t8);
    set32(at, at.w() + 0x40);
    goto L_4b1a00;
L_4b1bc0:
    set32(a3, f2u(fr[2]));
    set32(t0, f2u(fr[3]));
    set32(s1, f2u(fr[4]));
    set32(s2, f2u(fr[5]));
    set32(s6, f2u(fr[6]));
    set32(s7, f2u(fr[7]));
    set32(t8, f2u(fr[8]));
    set32(ra, 0x70000000u);
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3; g_xr[12] = t4; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[16] = s0; g_xr[17] = s1; g_xr[18] = s2; g_xr[19] = s3; g_xr[20] = s4; g_xr[21] = s5; g_xr[22] = s6; g_xr[23] = s7; g_xr[24] = t8; g_xr[25] = t9; g_xr[29] = sp; g_xr[30] = s8; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
L_4b1c00:
    set32(v0, ra.w() + 0x0);
    set32(a0, 0x10010000u);
    set32(at, sp.w() - v0.w());
    sw_(0x1000d080u, v0.w());
    set32(v1, s8.w() - at.w());
    sw_(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    sw_(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    sw_(0x1000d000u, v1.w());
    sp.lo = v0.lo + zero.lo;
    set32(ra, (LV(0x004b0990u) + 0x12a8u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b1d38(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
    goto L_4b1200;
L_4b1c40:
    set32(s7, s7.w() << 2);
    set32(s6, s6.w() + s7.w());
    set32(s3, s3.w() + -0x1);
    if (static_cast<int64_t>(s3.lo) > 0) goto L_4b0ae8;
    if (s3.lo == zero.lo) goto L_4b0b70;
    goto L_4b0b40;
L_4b1c68:
    sq(sp.w() + 0x0, zero);
    set32(at, 0x10000000u);
    sw_(sp.w() + 0x0, at.w());
    set32(at, 0x13000000u);
    sw_(sp.w() + 0x8, at.w());
    set32(sp, sp.w() + 0x10);
    set32(s8, s8.w() + 0x10);
    set32(v0, ra.w() + 0x0);
    set32(a0, 0x10010000u);
    set32(at, sp.w() - v0.w());
    sw_(0x1000d080u, v0.w());
    set32(v1, s8.w() - at.w());
    sw_(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    sw_(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    sw_(a0.w() + -0x3000, v1.w());
    set32(ra, (LV(0x004b0990u) + 0x1328u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b1d38(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; }
    sw_(LV(tie_rec::kCursor), s8.w());
L_4b1cc0:
    set32(at, 0x70000000u);
    ra.lo = ld_(0x70003ff8u);
    s8.lo = ld_(0x70003ff0u);
    set32(t0, f2u(fr[11]));
    {
        const bool c = t0.lo != zero.lo;
        sp.lo = ld_(0x70003fe8u);
        if (c) goto L_4b1ce8;
    }
    set32(t1, LVHI(0x001dbce0u));
    set32(t2, lw_(LV(0x001dbce0u)));
    t2.lo = t2.lo | 0x2;
    sw_(LV(0x001dbce0u), t2.w());
L_4b1ce8:
    s7.lo = ld_(at.w() + 0x3fe0);
    s6.lo = ld_(at.w() + 0x3fd8);
    s5.lo = ld_(at.w() + 0x3fd0);
    s4.lo = ld_(at.w() + 0x3fc8);
    s3.lo = ld_(at.w() + 0x3fc0);
    s2.lo = ld_(at.w() + 0x3fb8);
    s1.lo = ld_(at.w() + 0x3fb0);
    s0.lo = ld_(at.w() + 0x3fa8);
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3; g_xr[12] = t4; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[16] = s0; g_xr[17] = s1; g_xr[18] = s2; g_xr[19] = s3; g_xr[20] = s4; g_xr[21] = s5; g_xr[22] = s6; g_xr[23] = s7; g_xr[24] = t8; g_xr[25] = t9; g_xr[29] = sp; g_xr[30] = s8; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b1d60(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b1d60
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v1 = g_xr[3];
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
    sp = g_xr[29];
    s8 = g_xr[30];
    ra = g_xr[31];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(at, 0x70000000u);
    sd_(0x70003ff8u, ra.lo);
    sd_(0x70003ff0u, s8.lo);
    sd_(0x70003fe8u, sp.lo);
    sd_(0x70003fe0u, s7.lo);
    sd_(0x70003fd8u, s6.lo);
    sd_(0x70003fd0u, s5.lo);
    sd_(0x70003fc8u, s4.lo);
    sd_(0x70003fc0u, s3.lo);
    sd_(0x70003fb8u, s2.lo);
    sd_(0x70003fb0u, s1.lo);
    sd_(0x70003fa8u, s0.lo);
    set32(ra, 0x70000000u);
    set32(s8, lw_(LV(tie_rec::kCursor)));
    set32(sp, 0x70000000u);
    set32(t9, lw_(LV(tie_rec::kMidBytes)));
    set32(t8, (tie_rec::kSpr + tie_rec::kSprList));
    set32(a3, zero.w() + 0x1);
    set32(at, lw_(LV(tie_rec::kTies)));
    fr[11] = u2f(a3.w());
    set32(v0, lw_(LV(tie_rec::kColours)));
    fr[9] = u2f(zero.w());
    set32(v1, lw_(LV(tie_rec::kMatrices)));
    sw_((tie_rec::kSpr + tie_rec::kSprTies), at.w());
    sw_((tie_rec::kSpr + tie_rec::kSprColours), v0.w());
    sw_((tie_rec::kSpr + tie_rec::kSprMatrices), v1.w());
    {
        const bool c = t9.lo == zero.lo;
        set32(t9, t8.w() + t9.w());
        if (c) goto L_4b274c;
    }
    sq(0x70000000u, zero);
    set32(v0, 0x10b320u);
    set32(at, 0x10b330u);
    set32(v0, lw_(0x10b320u));
    sw_(0x70000004u, at.w());
    set32(at, 0x30000000u);
    sw_(0x70000000u, at.w());
    set32(s8, s8.w() + 0x10);
    sh_(0x70000000u, v0.w());
    set32(sp, 0x70000010u);
    set32(at, LV(0x002eecb0u));
    v0 = lq(LV(0x002eecb0u));
    v1 = lq(LV(0x002eecc0u));
    a0 = lq(LV(0x002eecd0u));
    a1 = lq(LV(0x002eece0u));
    a2 = lq(LV(0x002eecf0u));
    a3 = lq(LV(0x002eed00u));
    t0 = lq(LV(0x002eed10u));
    t1 = lq(LV(0x002eed20u));
    t2 = lq(LV(0x002eed30u));
    sq(0x70000010u, v0);
    sq(0x70000020u, v1);
    sq(0x70000030u, a0);
    sq(0x70000040u, a1);
    sq(0x70000050u, a2);
    sq(0x70000060u, a3);
    sq(0x70000070u, t0);
    sq(0x70000080u, t1);
    sq(0x70000090u, t2);
    set32(sp, 0x700000a0u);
    set32(s8, s8.w() + 0x90);
    set32(a0, 0x10010000u);
    a1.lo = zero.lo | 0x100;
    set32(v1, lw_(LV(tie_rec::kMidBytes)));
    set32(v0, LV(tie_rec::kMidList));
    set32(at, (tie_rec::kSpr + tie_rec::kSprList));
    sw_(0x1000d480u, at.w());
    set32(v1, v1.w() >> 4);
    sw_(0x1000d410u, v0.w());
    set32(a3, zero.w() + 0x0);
    sw_(0x1000d420u, v1.w());
    sw_(0x1000d400u, a1.w());
    set32(ra, (LV(0x004b1d60u) + 0x138u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b279c(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
    t2 = lq(LV(0x001da480u));
    t3 = lq(LV(0x001da490u));
    t4 = lq(LV(0x001da4b0u));
    t5 = lq(LV(0x001da4c0u));
    t6 = lq(LV(0x001da4d0u));
    t7 = lq(LV(0x001da4e0u));
    sq(0x70003e00u, t2);
    sq(0x70003e10u, t3);
    sq(0x70003e20u, t4);
    sq(0x70003e30u, t5);
    sq(0x70003e40u, t6);
    sq(0x70003e50u, t7);
    t2 = lq(LV(0x001da4a0u));
    t3 = lq(LV(0x001da3b0u));
    sq(0x70003e60u, t2);
    sq(0x70003e70u, t3);
    t2 = lq(LV(0x001da440u));
    t3 = lq(LV(0x001da450u));
    t4 = lq(LV(0x001da460u));
    t5 = lq(LV(0x001da470u));
    sq(0x70003e80u, t2);
    sq(0x70003e90u, t3);
    sq(0x70003ea0u, t4);
    sq(0x70003eb0u, t5);
    t2 = lq(LV(0x001da370u));
    t3 = lq(LV(0x001da390u));
    t4 = lq(LV(0x001da3d0u));
    t5 = lq(LV(0x001da3f0u));
    t6 = lq(LV(0x001da3e0u));
    t7 = lq(LV(0x001da400u));
    s0 = lq(LV(0x001da410u));
    { Q128 unused; alu_(0x04180004u, zero, zero, unused, lo, hi); }
L_4b1f2c:
    {
        const bool c = t8.lo == t9.lo;
        set32(s3, lw_(t8.w() + 0x4));
        if (c) goto L_4b26ec;
    }
    set32(at, lw_(ra.w() + tie_rec::kSprTies));
    set32(v0, lw_(ra.w() + tie_rec::kSprColours));
    set32(v1, lw_(ra.w() + tie_rec::kSprMatrices));
    set32(s5, lw_(t8.w() + 0xc));
    set32(s4, lw_(t8.w() + 0x8));
    set32(s2, lw_(s4.w() + 0x0));
    set32(s5, s5.w() << 4);
    set32(s5, s5.w() + s4.w());
    set32(s7, ra.w() + 0x1400);
L_4b1f5c:
    a1.lo = lw_(t8.w() + 0x0);
    set32(t8, t8.w() + 0x10);
    a2.lo = a1.lo & 0xfff;
    set32(a2, a2.w() << 5);
    t0.lo = zero.lo | 0xffff;
    set32(a0, lw_(t8.w() + 0x8));
    set32(a2, at.w() + a2.w());
    a2.lo = lhu_(a2.w() + tie_rec::kInstSlot);
    set32(a1, a1.w() >> 12);
    {
        const bool c = a2.lo == t0.lo;
        set32(a2, a2.w() << 4);
        if (c) goto L_4b1fb4;
    }
    set32(a2, a2.w() + v0.w());
    set32(t0, a1.w() >> 13);
    a1.lo = a1.lo & 0x1fff;
    sw_(s7.w() + 0x4, a2.w());
    sw_(s7.w() + 0x8, t0.w());
    set32(a1, a1.w() << 4);
    set32(a1, a1.w() + v1.w());
    sw_(s7.w() + 0x0, a1.w());
    set32(s7, s7.w() + 0x10);
L_4b1fb4:
    {
        const bool c = t8.lo == t9.lo;
        a1.lo = s7.lo & 0x3ff;
        if (c) goto L_4b1fc4;
    }
    if (a0.lo == s4.lo) goto L_4b1f5c;
L_4b1fc4:
    if (a1.lo == zero.lo) goto L_4b1f2c;
L_4b1fcc:
    if (s4.lo == s5.lo) goto L_4b1f2c;
    if (a3.lo == zero.lo) goto L_4b1ff4;
    sq(sp.w() + 0x0, t3);
    set32(at, 0x10000000u);
    sw_(sp.w() + 0xc, zero.w());
    set32(s8, s8.w() + 0x10);
    sw_(sp.w() + 0x0, at.w());
    set32(sp, sp.w() + 0x10);
L_4b1ff4:
    at.lo = lbu_(s4.w() + 0x4);
    set32(a0, s2.w() + 0x10);
    sq(sp.w() + 0x0, t2);
    set32(s8, s8.w() + 0x10);
    sw_(sp.w() + 0x4, s2.w());
    set32(sp, sp.w() + 0x10);
    v0.lo = s3.lo + zero.lo;
    set32(v1, zero.w() + 0x1);
L_4b2014:
    set32(a1, lw_(a0.w() + 0x0));
    set32(a0, a0.w() + 0x4);
    sq(sp.w() + 0x0, t2);
    set32(a2, zero.w() + 0x5);
    sb_(sp.w() + 0x0, a2.w());
    set32(a1, a1.w() + v0.w());
    sb_(sp.w() + 0xe, a2.w());
    set32(s8, s8.w() + 0x10);
    sh_(sp.w() + 0xc, v1.w());
    set32(v1, v1.w() + 0x5);
    sw_(sp.w() + 0x4, a1.w());
    set32(at, at.w() + -0x1);
    {
        const bool c = at.lo != zero.lo;
        set32(sp, sp.w() + 0x10);
        if (c) goto L_4b2014;
    }
    v0.lo = lbu_(s4.w() + 0x7);
    set32(at, s2.w() + 0x20);
    sq(sp.w() + 0x0, t3);
    set32(v1, v1.w() + 0x4000);
    {
        const bool c = a3.lo == zero.lo;
        sw_(sp.w() + 0x4, at.w());
        if (c) goto L_4b206c;
    }
    sw_(sp.w() + 0x8, zero.w());
L_4b206c:
    sb_(sp.w() + 0x0, v0.w());
    v0.lo = lbu_(s4.w() + 0x6);
    sb_(sp.w() + 0xe, v0.w());
    set32(s8, s8.w() + 0x10);
    sh_(sp.w() + 0xc, v1.w());
    set32(sp, sp.w() + 0x10);
    at.lo = lbu_(s4.w() + 0xc);
    v0.lo = lbu_(s4.w() + 0xd);
    set32(s8, s8.w() + 0x10);
    sq(sp.w() + 0x0, s0);
    set32(at, at.w() << 4);
    sb_(sp.w() + 0x0, v0.w());
    set32(v0, v0.w() << 2);
    sb_(sp.w() + 0xe, v0.w());
    set32(at, at.w() + s2.w());
    sw_(sp.w() + 0x4, at.w());
    set32(sp, sp.w() + 0x10);
    at.lo = lbu_(s4.w() + 0x8);
    v0.lo = lbu_(s4.w() + 0x9);
    set32(s8, s8.w() + 0x20);
    sq(sp.w() + 0x0, t4);
    set32(at, at.w() << 4);
    sb_(sp.w() + 0x0, v0.w());
    set32(v0, v0.w() << 1);
    sb_(sp.w() + 0xe, v0.w());
    set32(at, at.w() + s2.w());
    sw_(sp.w() + 0x4, at.w());
    set32(sp, sp.w() + 0x10);
    a2.lo = lbu_(s4.w() + 0xe);
    set32(a3, f2u(fr[9]));
    a2.lo = a2.lo & 0x8;
    at = lq(ra.w() + 0x3e80);
    a3.lo = a3.lo ^ a2.lo;
    v0 = lq(ra.w() + 0x3e90);
    {
        const bool c = a3.lo == zero.lo;
        v1 = lq(ra.w() + 0x3eb0);
        if (c) goto L_4b212c;
    }
    if (a2.lo != zero.lo) {
        v1 = lq(ra.w() + 0x3ea0);
        goto L_4b2114;
    }
L_4b2114:
    sq(sp.w() + 0x0, at);
    fr[9] = u2f(a2.w());
    sq(sp.w() + 0x10, v0);
    set32(s8, s8.w() + 0x30);
    sq(sp.w() + 0x20, v1);
    set32(sp, sp.w() + 0x30);
L_4b212c:
    a3.lo = lbu_(s4.w() + 0xe);
    set32(v1, 0x10000000u);
    sq(sp.w() + 0x0, zero);
    v0.lo = a3.lo & 0x1;
    {
        const bool c = v0.lo != zero.lo;
        set32(at, 0x14000000u);
        if (c) goto L_4b238c;
    }
    sw_(sp.w() + 0x0, v1.w());
    set32(at, 0x14000008u);
    sw_(sp.w() + 0xc, at.w());
    set32(sp, sp.w() + 0x10);
L_4b2154:
    a2.lo = lbu_(s4.w() + 0xb);
    set32(s6, ra.w() + 0x1400);
    set32(s2, lw_(s4.w() + 0x10));
    set32(at, zero.w() + 0x8);
    a1.lo = lbu_(s4.w() + 0x5);
    set32(s1, zero.w() + 0x0);
    s1.lo = lbu_(s4.w() + 0xa);
    a3.lo = a3.lo & at.lo;
    set32(s4, s4.w() + 0x10);
    set32(a3, a3.w() + a2.w());
    if (a3.lo == at.lo) {
        fr[11] = u2f(zero.w());
        goto L_4b2184;
    }
L_4b2184:
    set32(at, lw_(s6.w() + 0x0));
    set32(v1, s1.w() + 0x3);
    set32(v0, lw_(s6.w() + 0x4));
    set32(v1, v1.w() >> 2);
    sq(sp.w() + 0x0, t5);
    sw_(sp.w() + 0x4, at.w());
    set32(at, zero.w() + 0x2);
    a3.lo = lbu_(s6.w() + 0x8);
    a0.lo = sp.lo & 0xe00;
    sq(sp.w() + 0x10, t6);
    a3.lo = static_cast<int64_t>(a3.lo) < static_cast<int64_t>(a1.lo) ? 1 : 0;
    sb_(sp.w() + 0x10, v1.w());
    set32(v1, v1.w() << 4);
    sw_(sp.w() + 0x14, v0.w());
    set32(v0, v0.w() + v1.w());
    sb_(sp.w() + 0x1e, s1.w());
    set32(s8, s8.w() + 0x30);
    {
        const bool c = a3.lo == zero.lo;
        sq(sp.w() + 0x20, t7);
        if (c) goto L_4b21dc;
    }
    sb_(sp.w() + 0x2c, at.w());
L_4b21dc:
    sw_(s6.w() + 0x4, v0.w());
    set32(s6, s6.w() + 0x10);
    set32(at, zero.w() + 0xe00);
    set32(sp, sp.w() + 0x30);
    if (a0.lo == at.lo) goto L_4b23cc;
    if (s6.lo != s7.lo) goto L_4b2184;
    if (a2.lo == zero.lo) goto L_4b1fcc;
L_4b2204:
    set32(s4, s4.w() + -0x10);
    t1.lo = lbu_(s4.w() + 0xe);
    set32(s2, lw_(s4.w() + 0x0));
    v0.lo = t1.lo & 0x6;
    {
        const bool c = v0.lo != zero.lo;
        a0.lo = v0.lo & 0x2;
        if (c) goto L_4b250c;
    }
    set32(s2, lw_(s4.w() + 0x0));
    v0.lo = t1.lo & 0x6;
    {
        const bool c = v0.lo != zero.lo;
        a0.lo = v0.lo & 0x2;
        if (c) goto L_4b250c;
    }
    {
        const bool c = a3.lo == zero.lo;
        at = lq(ra.w() + 0x3e20);
        if (c) goto L_4b224c;
    }
    v0 = pcpyud(at, at);
    sq(sp.w() + 0x0, at);
    sw_(sp.w() + 0xc, v0.w());
    set32(s8, s8.w() + 0x10);
    set32(sp, sp.w() + 0x10);
L_4b224c:
    v0.lo = s3.lo + zero.lo;
    set32(v1, zero.w() + 0x3);
    at.lo = lbu_(s4.w() + 0xb);
    set32(at, at.w() << 4);
    a0.lo = lbu_(s4.w() + 0x4);
    set32(at, at.w() + s2.w());
L_4b2264:
    set32(a1, lw_(at.w() + 0x0));
    set32(at, at.w() + 0x4);
    sq(sp.w() + 0x0, t2);
    set32(a2, zero.w() + 0x5);
    sb_(sp.w() + 0x0, a2.w());
    set32(a1, a1.w() + v0.w());
    sb_(sp.w() + 0xe, a2.w());
    set32(s8, s8.w() + 0x10);
    sh_(sp.w() + 0xc, v1.w());
    set32(v1, v1.w() + 0x5);
    sw_(sp.w() + 0x4, a1.w());
    set32(a0, a0.w() + -0x1);
    {
        const bool c = a0.lo != zero.lo;
        set32(sp, sp.w() + 0x10);
        if (c) goto L_4b2264;
    }
    v0 = lq(ra.w() + 0x3e00);
    at.lo = lbu_(s4.w() + 0xb);
    set32(s8, s8.w() + 0x10);
    sq(sp.w() + 0x0, v0);
    set32(at, at.w() << 4);
    set32(at, at.w() + s2.w());
    set32(at, at.w() + 0x10);
    sw_(sp.w() + 0x4, at.w());
    set32(sp, sp.w() + 0x10);
    {
        const bool c = t1.lo != zero.lo;
        v0.lo = lbu_(s4.w() + 0xf);
        if (c) goto L_4b2464;
    }
    v1 = lq(ra.w() + 0x3e10);
    set32(s1, zero.w() + 0x0);
    at.lo = lbu_(s4.w() + 0xb);
    set32(s8, s8.w() + 0x20);
    sq(sp.w() + 0x0, v1);
    set32(at, at.w() << 4);
    v0.lo = lbu_(s4.w() + 0xf);
    set32(at, at.w() + s2.w());
    sb_(sp.w() + 0x0, v0.w());
    set32(at, at.w() + 0x30);
    a0 = lq(ra.w() + 0x3e20);
    set32(v0, v0.w() << 2);
    sw_(sp.w() + 0x4, at.w());
    set32(s4, s4.w() + 0x10);
    sb_(sp.w() + 0xe, v0.w());
    set32(s6, ra.w() + 0x1400);
    sq(sp.w() + 0x10, a0);
    set32(s2, lw_(s4.w() + 0x0));
    set32(sp, sp.w() + 0x20);
L_4b2324:
    set32(at, f2u(fr[9]));
    v0 = lq(ra.w() + 0x3e80);
    {
        const bool c = at.lo == zero.lo;
        v1 = lq(ra.w() + 0x3e80);
        if (c) goto L_4b2354;
    }
    sq(sp.w() + 0x0, v0);
    fr[9] = u2f(zero.w());
    sq(sp.w() + 0x10, v1);
    set32(s8, s8.w() + 0x30);
    v0 = lq(ra.w() + 0x3eb0);
    sq(sp.w() + 0x20, v0);
    set32(sp, sp.w() + 0x30);
L_4b2354:
    set32(at, lw_(s6.w() + 0x0));
    set32(a1, zero.w() + 0xe00);
    sq(sp.w() + 0x0, t5);
    set32(s6, s6.w() + 0x10);
    sw_(sp.w() + 0x4, at.w());
    a0.lo = sp.lo & 0xe00;
    sq(sp.w() + 0x10, t7);
    set32(sp, sp.w() + 0x20);
    {
        const bool c = a0.lo == a1.lo;
        set32(s8, s8.w() + 0x20);
        if (c) goto L_4b241c;
    }
    if (s6.lo != s7.lo) goto L_4b2354;
    set32(a3, zero.w() + zero.w());
    goto L_4b1fcc;
L_4b238c:
    set32(v1, lw_(LV(0x001daaf0u)));
    a2.lo = a2.lo & 0xf0;
    at = lq(ra.w() + 0x3e70);
    set32(a2, a2.w() << 2);
    sq(sp.w() + 0x0, at);
    set32(v1, a2.w() + v1.w());
    sw_(sp.w() + 0x4, v1.w());
    set32(v1, 0x10000000u);
    sq(sp.w() + 0x10, zero);
    set32(at, 0x14000000u);
    sw_(sp.w() + 0x10, v1.w());
    set32(at, 0x1400000cu);
    sw_(sp.w() + 0x1c, at.w());
    set32(s8, s8.w() + 0x10);
    set32(sp, sp.w() + 0x20);
    goto L_4b2154;
L_4b23cc:
    set32(v0, ra.w() + 0x0);
    set32(a0, 0x10010000u);
    set32(at, sp.w() - v0.w());
    sw_(0x1000d080u, v0.w());
    set32(v1, s8.w() - at.w());
    sw_(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    sw_(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    sw_(0x1000d000u, v1.w());
    sp.lo = v0.lo + zero.lo;
    set32(ra, (LV(0x004b1d60u) + 0x6a4u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b27c4(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
    if (s6.lo != s7.lo) goto L_4b2184;
    if (a2.lo == zero.lo) goto L_4b1fcc;
    goto L_4b2204;
L_4b241c:
    set32(v0, ra.w() + 0x0);
    set32(a0, 0x10010000u);
    set32(at, sp.w() - v0.w());
    sw_(0x1000d080u, v0.w());
    set32(v1, s8.w() - at.w());
    sw_(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    sw_(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    sw_(0x1000d000u, v1.w());
    sp.lo = v0.lo + zero.lo;
    set32(ra, (LV(0x004b1d60u) + 0x6f4u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b27c4(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
    if (s6.lo != s7.lo) goto L_4b2354;
    goto L_4b1fcc;
L_4b2464:
    set32(a0, v0.w() << 4);
    set32(a0, a0.w() + sp.w());
    a0.lo = a0.lo & 0xffff;
    set32(a0, a0.w() + -0xe00);
    {
        const bool c = static_cast<int64_t>(a0.lo) <= 0;
        set32(a2, ra.w() + 0x0);
        if (c) goto L_4b24ac;
    }
    set32(a0, 0x10010000u);
    set32(at, sp.w() - a2.w());
    sw_(0x1000d080u, a2.w());
    set32(v1, s8.w() - at.w());
    sw_(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    sw_(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    sw_(0x1000d000u, v1.w());
    sp.lo = a2.lo + zero.lo;
    set32(ra, (LV(0x004b1d60u) + 0x74cu));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b27c4(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
L_4b24ac:
    v1 = lq(ra.w() + 0x3e60);
    set32(s8, s8.w() + 0x10);
    sq(sp.w() + 0x0, v1);
    set32(a0, v0.w() << 2);
    sb_(sp.w() + 0x0, v0.w());
    set32(v1, v0.w() << 4);
    at.lo = lbu_(s4.w() + 0xb);
    set32(s8, s8.w() + v1.w());
    sb_(sp.w() + 0xe, a0.w());
    set32(at, at.w() << 4);
    set32(at, at.w() + 0x30);
    set32(sp, sp.w() + 0x10);
    set32(at, at.w() + s2.w());
    set32(ra, (LV(0x004b1d60u) + 0x784u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[3] = v1; g_xr[29] = sp; g_xr[31] = ra; { const TrRet r = tie_4b1280(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } t1 = g_xr[9]; sp = g_xr[29]; ra = g_xr[31];
    a0 = lq(ra.w() + 0x3e20);
    set32(s8, s8.w() + 0x10);
    sq(sp.w() + 0x0, a0);
    set32(sp, sp.w() + 0x10);
    set32(s4, s4.w() + 0x10);
    set32(s2, lw_(s4.w() + 0x0));
    set32(s6, ra.w() + 0x1400);
    set32(s1, zero.w() + 0x0);
    goto L_4b2324;
L_4b250c:
    {
        const bool c = a3.lo == zero.lo;
        at = lq(ra.w() + 0x3e30);
        if (c) goto L_4b2524;
    }
    sq(sp.w() + 0x0, at);
    set32(s8, s8.w() + 0x10);
    sw_(sp.w() + 0xc, zero.w());
    set32(sp, sp.w() + 0x10);
L_4b2524:
    at.lo = lbu_(s4.w() + 0xb);
    set32(v1, zero.w() + 0x3);
    set32(s6, (LV(0x004b0990u) + 0xa38u));
    v0.lo = s3.lo + zero.lo;
    set32(at, at.w() << 4);
    {
        const bool c = a0.lo != zero.lo;
        s5 = pcpyld(s5, zero);
        if (c) goto L_4b254c;
    }
    set32(s6, (LV(0x004b0990u) + 0xe58u));
L_4b254c:
    a0.lo = lbu_(s4.w() + 0x4);
    set32(at, at.w() + s2.w());
L_4b2554:
    set32(a1, lw_(at.w() + 0x0));
    set32(at, at.w() + 0x4);
    sq(sp.w() + 0x0, t2);
    set32(s1, zero.w() + 0x5);
    sb_(sp.w() + 0x0, s1.w());
    set32(a1, a1.w() + v0.w());
    sb_(sp.w() + 0xe, s1.w());
    set32(s8, s8.w() + 0x10);
    sh_(sp.w() + 0xc, v1.w());
    set32(v1, v1.w() + 0x5);
    sw_(sp.w() + 0x4, a1.w());
    set32(a0, a0.w() + -0x1);
    {
        const bool c = a0.lo != zero.lo;
        set32(sp, sp.w() + 0x10);
        if (c) goto L_4b2554;
    }
    at.lo = lbu_(s4.w() + 0xb);
    set32(s1, zero.w() + 0x0);
    v0 = lq(ra.w() + 0x3e00);
    set32(s8, s8.w() + 0x20);
    sq(sp.w() + 0x0, v0);
    set32(at, at.w() << 4);
    a0 = lq(ra.w() + 0x3e30);
    set32(at, at.w() + s2.w());
    set32(s2, lw_(s4.w() + 0x10));
    set32(v0, at.w() + 0x10);
    sw_(sp.w() + 0x4, v0.w());
    set32(s5, at.w() + 0x30);
    {
        const bool c = a3.lo == zero.lo;
        sq(sp.w() + 0x10, a0);
        if (c) goto L_4b25cc;
    }
    sw_(sp.w() + 0x18, zero.w());
L_4b25cc:
    a3.lo = s6.lo + zero.lo;
    set32(s6, ra.w() + 0x1400);
    set32(a1, f2u(fr[9]));
    set32(sp, sp.w() + 0x20);
    {
        const bool c = a1.lo == zero.lo;
        a0 = lq(ra.w() + 0x3e80);
        if (c) goto L_4b2604;
    }
    a1 = lq(ra.w() + 0x3e90);
    fr[9] = u2f(zero.w());
    sq(sp.w() + 0x0, a0);
    set32(s8, s8.w() + 0x30);
    a0 = lq(ra.w() + 0x3eb0);
    sq(sp.w() + 0x10, a1);
    sq(sp.w() + 0x20, a0);
    set32(sp, sp.w() + 0x30);
L_4b2604:
    a1.lo = lbu_(s4.w() + 0xf);
    set32(a0, a1.w() << 5);
    set32(a0, a0.w() + sp.w());
    a0.lo = a0.lo & 0xffff;
    set32(a0, a0.w() + -0xe00);
    if (static_cast<int64_t>(a0.lo) > 0) goto L_4b26ac;
L_4b2624:
    set32(v1, lw_(s6.w() + 0x0));
    set32(s1, s1.w() + 0x1);
    sq(sp.w() + 0x0, t5);
    set32(s8, s8.w() + 0x30);
    a1.lo = lbu_(s4.w() + 0xf);
    at = lq(ra.w() + 0x3e50);
    sw_(sp.w() + 0x4, v1.w());
    set32(a0, a1.w() << 2);
    sq(sp.w() + 0x10, at);
    set32(t1, a1.w() << 1);
    set32(at, a1.w() << 5);
    sb_(sp.w() + 0x10, t1.w());
    sb_(sp.w() + 0x1e, a0.w());
    set32(sp, sp.w() + 0x20);
    {
        const uint32_t target = a3.w();
        set32(s8, s8.w() + at.w());
        set32(ra, (LV(0x004b1d60u) + 0x904u));
        g_xr[1] = at; g_xr[2] = v0; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3; g_xr[12] = t4; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[16] = s0; g_xr[17] = s1; g_xr[18] = s2; g_xr[19] = s3; g_xr[20] = s4; g_xr[21] = s5; g_xr[22] = s6; g_xr[23] = s7; g_xr[24] = t8; g_xr[25] = t9; g_xr[26] = k0; g_xr[27] = k1; g_xr[29] = sp; g_xr[30] = s8; g_xr[31] = ra;
        const TrRet r = target == (LV(0x004b0990u) + 0xa38u) ? tie_4b13c8(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]) : target == (LV(0x004b0990u) + 0xe58u) ? tie_4b17e8(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]) : dispatch_tr(target, a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]);
        at = g_xr[1]; v1 = g_xr[3]; a0 = g_xr[4]; a1 = g_xr[5]; a2 = g_xr[6]; a3 = g_xr[7]; t0 = g_xr[8]; t1 = g_xr[9]; t2 = g_xr[10]; t3 = g_xr[11]; t4 = g_xr[12]; t5 = g_xr[13]; t6 = g_xr[14]; t7 = g_xr[15]; s0 = g_xr[16]; s1 = g_xr[17]; s2 = g_xr[18]; s3 = g_xr[19]; s4 = g_xr[20]; s5 = g_xr[21]; s6 = g_xr[22]; s7 = g_xr[23]; t8 = g_xr[24]; t9 = g_xr[25]; k0 = g_xr[26]; k1 = g_xr[27]; sp = g_xr[29]; s8 = g_xr[30]; ra = g_xr[31];
        v0.lo = r.v0;
        fr[0] = r.f0;
    }
    v0 = lq(ra.w() + 0x3e40);
    set32(s6, s6.w() + 0x10);
    sq(sp.w() + 0x0, v0);
    {
        const bool c = s6.lo != s7.lo;
        set32(sp, sp.w() + 0x10);
        if (c) goto L_4b2604;
    }
    sq(sp.w() + 0x0, zero);
    set32(at, 0x10000000u);
    sw_(sp.w() + 0x0, at.w());
    set32(at, 0x10000000u);
    sw_(sp.w() + 0x8, at.w());
    set32(sp, sp.w() + 0x10);
    set32(s8, s8.w() + 0x10);
    set32(s4, s4.w() + 0x10);
    set32(a3, zero.w() + zero.w());
    s5 = pcpyud(s5, zero);
    goto L_4b1fcc;
L_4b26ac:
    set32(v0, ra.w() + 0x0);
    set32(a0, 0x10010000u);
    set32(at, sp.w() - v0.w());
    sw_(0x1000d080u, v0.w());
    set32(v1, s8.w() - at.w());
    sw_(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    sw_(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    sw_(0x1000d000u, v1.w());
    sp.lo = v0.lo + zero.lo;
    set32(ra, (LV(0x004b1d60u) + 0x984u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b27c4(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } ra = g_xr[31];
    goto L_4b2624;
L_4b26ec:
    sq(sp.w() + 0x0, zero);
    set32(at, 0x10000000u);
    sw_(sp.w() + 0x0, at.w());
    set32(at, 0x13000000u);
    sw_(sp.w() + 0x8, at.w());
    set32(sp, sp.w() + 0x10);
    set32(s8, s8.w() + 0x10);
    set32(v0, ra.w() + 0x0);
    set32(a0, 0x10010000u);
    set32(at, sp.w() - v0.w());
    sw_(0x1000d080u, v0.w());
    set32(v1, s8.w() - at.w());
    sw_(0x1000d010u, v1.w());
    set32(v1, at.w() >> 4);
    sw_(0x1000d020u, v1.w());
    v1.lo = zero.lo | 0x100;
    sw_(0x1000d000u, v1.w());
    set32(v1, 0x20100000u);
    set32(ra, (LV(0x004b1d60u) + 0x9e4u));
    g_xr[1] = at; g_xr[2] = v0; g_xr[31] = ra; { const TrRet r = tie_4b27c4(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; }
    sw_(LV(tie_rec::kCursor), s8.w());
L_4b274c:
    set32(at, 0x70000000u);
    ra.lo = ld_(0x70003ff8u);
    s8.lo = ld_(0x70003ff0u);
    set32(t0, f2u(fr[11]));
    {
        const bool c = t0.lo != zero.lo;
        sp.lo = ld_(0x70003fe8u);
        if (c) goto L_4b2774;
    }
    set32(t1, LVHI(0x001dbce0u));
    set32(t2, lw_(LV(0x001dbce0u)));
    t2.lo = t2.lo | 0x2;
    sw_(LV(0x001dbce0u), t2.w());
L_4b2774:
    s7.lo = ld_(at.w() + 0x3fe0);
    s6.lo = ld_(at.w() + 0x3fd8);
    s5.lo = ld_(at.w() + 0x3fd0);
    s4.lo = ld_(at.w() + 0x3fc8);
    s3.lo = ld_(at.w() + 0x3fc0);
    s2.lo = ld_(at.w() + 0x3fb8);
    s1.lo = ld_(at.w() + 0x3fb0);
    s0.lo = ld_(at.w() + 0x3fa8);
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3; g_xr[12] = t4; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[16] = s0; g_xr[17] = s1; g_xr[18] = s2; g_xr[19] = s3; g_xr[20] = s4; g_xr[21] = s5; g_xr[22] = s6; g_xr[23] = s7; g_xr[24] = t8; g_xr[25] = t9; g_xr[29] = sp; g_xr[30] = s8; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b2aa0(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b2aa0
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v1 = g_xr[3];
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
    sp = g_xr[29];
    s8 = g_xr[30];
    ra = g_xr[31];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    s0 = pcpyld(s0, zero);
    s1 = pcpyld(s1, zero);
    s2 = pcpyld(s2, zero);
    s3 = pcpyld(s3, zero);
    s4 = pcpyld(s4, zero);
    s5 = pcpyld(s5, zero);
    s6 = pcpyld(s6, zero);
    s7 = pcpyld(s7, zero);
    sp = pcpyld(sp, zero);
    s8 = pcpyld(s8, zero);
    ra = pcpyld(ra, zero);
    set32(s8, 0x70000000u);
    set32(sp, lw_(LV(tie_rec::kTies)));
    set32(s7, lw_(LV(tie_rec::kCacheHead)));
    set32(t8, lw_(LV(tie_rec::kCacheTail)));
    set32(t9, lw_(LV(tie_rec::kCacheFree)));
    set32(a0, 0x10010000u);
    a1.lo = zero.lo | 0x100;
    set32(v1, lw_(LV(tie_rec::kNearBytes)));
    set32(v0, LV(tie_rec::kNearList));
    set32(at, 0x70000000u);
    set32(v1, v1.w() + 0xc);
    sw_(0x1000d480u, at.w());
    set32(v1, v1.w() >> 4);
    sw_(0x1000d410u, v0.w());
    {
        const bool c = v1.lo == zero.lo;
        sw_(0x1000d420u, v1.w());
        if (c) goto L_4b2b18;
    }
    sw_(a0.w() + -0x2c00, a1.w());
    set32(ra, (LV(0x004b2aa0u) + 0x78u));
    g_xr[1] = at; g_xr[2] = v0; { const TrRet r = tie_4b31e8(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; }
L_4b2b18:
    set32(at, s8.w() + 0x2000);
    set32(v0, lw_(LV(tie_rec::kCacheLinks)));
    set32(v1, t9.w() + 0x8);
    {
        const bool c = t9.lo == zero.lo;
        sw_(a0.w() + -0x2b80, at.w());
        if (c) goto L_4b2bb0;
    }
    set32(v1, v1.w() >> 4);
    sw_(a0.w() + -0x2bf0, v0.w());
    sw_(a0.w() + -0x2be0, v1.w());
    sw_(a0.w() + -0x2c00, a1.w());
    set32(at, s8.w() + 0x1000);
    set32(v0, s8.w() + 0x2000);
L_4b2b48:
    sq(at.w() + 0x0, zero);
    v1.lo = at.lo + zero.lo;
    sq(v1.w() + 0x10, zero);
    sq(v1.w() + 0x20, zero);
    set32(at, at.w() + 0x40);
    {
        const bool c = at.lo != v0.lo;
        sq(v1.w() + 0x30, zero);
        if (c) goto L_4b2b48;
    }
    set32(at, s8.w() + 0x0);
    set32(v0, lw_(LV(tie_rec::kNearBytes)));
    set32(v1, s8.w() + 0x1000);
    set32(a0, zero.w() + 0x1);
    {
        const bool c = v0.lo == zero.lo;
        set32(v0, v0.w() + at.w());
        if (c) goto L_4b2bb0;
    }
L_4b2b80:
    a1.lo = lhu_(at.w() + 0x0);
    set32(at, at.w() + 0x4);
    a2.lo = lhu_(at.w() + 0x0);
    a1.lo = a1.lo & 0xfff;
    set32(a1, a1.w() + v1.w());
    a2.lo = a2.lo & 0xfff;
    {
        const bool c = at.lo == v0.lo;
        sb_(a1.w() + 0x0, a0.w());
        if (c) goto L_4b2bb0;
    }
    set32(at, at.w() + 0x4);
    set32(a2, a2.w() + v1.w());
    {
        const bool c = at.lo != v0.lo;
        sb_(a2.w() + 0x0, a0.w());
        if (c) goto L_4b2b80;
    }
L_4b2bb0:
    set32(a0, 0x10010000u);
    a1.lo = zero.lo | 0x100;
    set32(ra, (LV(0x004b2aa0u) + 0x120u));
    g_xr[1] = at; g_xr[2] = v0; { const TrRet r = tie_4b31e8(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; }
    set32(v1, lw_(LV(tie_rec::kRelightBytes)));
    set32(v0, LV(tie_rec::kRelightList));
    set32(at, s8.w() + 0x0);
    set32(v1, v1.w() + 0xe);
    sw_(a0.w() + -0x2b80, at.w());
    set32(v1, v1.w() >> 4);
    sw_(a0.w() + -0x2bf0, v0.w());
    {
        const bool c = v1.lo == zero.lo;
        sw_(a0.w() + -0x2be0, v1.w());
        if (c) goto L_4b2bf0;
    }
    sw_(a0.w() + -0x2c00, a1.w());
    set32(ra, (LV(0x004b2aa0u) + 0x150u));
    g_xr[1] = at; g_xr[2] = v0; { const TrRet r = tie_4b31e8(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; }
L_4b2bf0:
    if (t9.lo == zero.lo) goto L_4b2e60;
    set32(at, s8.w() + 0x0);
    set32(v0, lw_(LV(tie_rec::kRelightBytes)));
    set32(v1, s8.w() + 0x1000);
    set32(v0, v0.w() + at.w());
    a0.lo = lhu_(at.w() + 0x0);
L_4b2c10:
    {
        const bool c = at.lo == v0.lo;
        a1.lo = a0.lo & 0x8000;
        if (c) goto L_4b2c38;
    }
    a2.lo = a0.lo & 0x7fff;
    set32(at, at.w() + 0x2);
    a0.lo = lhu_(at.w() + 0x0);
    set32(a2, a2.w() + s8.w());
    {
        const bool c = a1.lo == zero.lo;
        set32(a1, zero.w() + -0x1);
        if (c) goto L_4b2c10;
    }
    sb_(a2.w() + 0x1000, a1.w());
    goto L_4b2c10;
L_4b2c38:
    set32(at, s8.w() + 0x2000);
    set32(s7, s7.w() + at.w());
    set32(t8, t8.w() + at.w());
    set32(t9, t9.w() + at.w());
    at.lo = s7.lo + zero.lo;
L_4b2c50:
    v0.lo = ld_(at.w() + 0x0);
    v1.lo = v0.lo >> 32;
    a3.lo = v0.lo >> 54;
    v1.lo = v1.lo & 0xfff;
    set32(a0, v1.w() << 5);
    set32(v1, v1.w() + s8.w());
    set32(v1, static_cast<uint32_t>(static_cast<int8_t>(lbu_(v1.w() + 0x1000))));
    set32(a0, a0.w() + sp.w());
    set32(a3, a3.w() << 3);
    {
        const bool c = static_cast<int64_t>(v1.lo) <= 0;
        set32(a3, a3.w() + 0x2000);
        if (c) goto L_4b2ca0;
    }
    if (at.lo == t8.lo) goto L_4b2e80;
    set32(at, a3.w() + s8.w());
    goto L_4b2c50;
L_4b2ca0:
    {
        const bool c = neg(v1);
        v1.lo = zero.lo | 0xffff;
        if (c) goto L_4b2cb0;
    }
    sb_(a0.w() + tie_rec::kInstUncached, v1.w());
L_4b2cb0:
    {
        const bool c = s7.lo == t8.lo;
        sh_(a0.w() + tie_rec::kInstSlot, v1.w());
        if (c) goto L_4b2e70;
    }
    {
        const bool c = at.lo != s7.lo;
        v1.lo = v0.lo >> 54;
        if (c) goto L_4b2cd0;
    }
    set32(v1, v1.w() << 3);
    set32(s7, s8.w() + 0x2000);
    set32(s7, s7.w() + v1.w());
    goto L_4b2d08;
L_4b2cd0:
    v1.lo = v0.lo >> 41;
    set32(a0, s8.w() + 0x2000);
    v1.lo = v1.lo & 0x1ff8;
    a2.lo = v0.lo >> 54;
    set32(v1, v1.w() + a0.w());
    a2.lo = a2.lo << 54;
    a0.lo = ld_(v1.w() + 0x0);
    a1.lo = zero.lo | 0x3ff;
    a1.lo = a1.lo << 54;
    a1.lo = a0.lo & a1.lo;
    a0.lo = a0.lo ^ a1.lo;
    a0.lo = a0.lo | a2.lo;
    sd_(v1.w() + 0x0, a0.lo);
L_4b2d08:
    {
        const bool c = at.lo != t8.lo;
        v1.lo = v0.lo >> 41;
        if (c) goto L_4b2d20;
    }
    v1.lo = v1.lo & 0x1ff8;
    set32(t8, s8.w() + 0x2000);
    set32(t8, t8.w() + v1.w());
    goto L_4b2d58;
L_4b2d20:
    v1.lo = v0.lo >> 51;
    set32(a0, s8.w() + 0x2000);
    v1.lo = v1.lo & 0x1ff8;
    a2.lo = v0.lo >> 44;
    set32(v1, v1.w() + a0.w());
    a2.lo = a2.lo << 54;
    a0.lo = ld_(v1.w() + 0x0);
    a1.lo = zero.lo | 0x3ff;
    a2.lo = a2.lo >> 10;
    a1.lo = a1.lo << 44;
    a1.lo = a0.lo & a1.lo;
    a0.lo = a0.lo ^ a1.lo;
    a0.lo = a0.lo | a2.lo;
    sd_(v1.w() + 0x0, a0.lo);
L_4b2d58:
    set32(v1, t9.w() + -0x8);
    a3.lo = v0.lo >> 54;
    {
        const bool c = at.lo == v1.lo;
        set32(a3, a3.w() << 3);
        if (c) goto L_4b2e40;
    }
    v0.lo = ld_(v1.w() + 0x0);
    set32(a3, a3.w() + 0x2000);
    sd_(at.w() + 0x0, v0.lo);
    set32(a3, a3.w() + s8.w());
    if (v1.lo != a3.lo) goto L_4b2d88;
    a3.lo = at.lo + zero.lo;
L_4b2d88:
    if (v1.lo != s7.lo) goto L_4b2d98;
    s7.lo = at.lo + zero.lo;
    goto L_4b2dd0;
L_4b2d98:
    v1.lo = v0.lo >> 41;
    set32(a0, s8.w() + 0x2000);
    v1.lo = v1.lo & 0x1ff8;
    a2.lo = at.lo & 0x1ff8;
    set32(v1, v1.w() + a0.w());
    a2.lo = a2.lo << 51;
    a0.lo = ld_(v1.w() + 0x0);
    a1.lo = zero.lo | 0x3ff;
    a1.lo = a1.lo << 54;
    a1.lo = a0.lo & a1.lo;
    a0.lo = a0.lo ^ a1.lo;
    a0.lo = a0.lo | a2.lo;
    sd_(v1.w() + 0x0, a0.lo);
L_4b2dd0:
    set32(v1, t9.w() + -0x8);
    if (v1.lo != t8.lo) goto L_4b2de8;
    t8.lo = at.lo + zero.lo;
    goto L_4b2e20;
L_4b2de8:
    v1.lo = v0.lo >> 51;
    set32(a0, s8.w() + 0x2000);
    v1.lo = v1.lo & 0x1ff8;
    a2.lo = at.lo & 0x1ff8;
    set32(v1, v1.w() + a0.w());
    a2.lo = a2.lo << 41;
    a0.lo = ld_(v1.w() + 0x0);
    a1.lo = zero.lo | 0x3ff;
    a1.lo = a1.lo << 44;
    a1.lo = a0.lo & a1.lo;
    a0.lo = a0.lo ^ a1.lo;
    a0.lo = a0.lo | a2.lo;
    sd_(v1.w() + 0x0, a0.lo);
L_4b2e20:
    set32(t9, t9.w() + -0x8);
    at.lo = a3.lo + zero.lo;
    set32(v1, s8.w() + 0x3ff8);
    sd_(t9.w() + 0x0, zero.lo);
    if (v1.lo != at.lo) goto L_4b2c50;
    goto L_4b2e80;
L_4b2e40:
    set32(t9, t9.w() + -0x8);
    sd_(at.w() + 0x0, zero.lo);
    set32(a3, a3.w() + 0x2000);
    set32(v1, zero.w() + 0x3ff8);
    {
        const bool c = v1.lo != a3.lo;
        set32(at, a3.w() + s8.w());
        if (c) goto L_4b2c50;
    }
    goto L_4b2e80;
L_4b2e60:
    set32(s7, zero.w() + -0x1);
    set32(t8, zero.w() + -0x1);
    set32(t9, s8.w() + 0x2000);
    goto L_4b2e80;
L_4b2e70:
    sd_(at.w() + 0x0, zero.lo);
    set32(s7, zero.w() + -0x1);
    set32(t8, zero.w() + -0x1);
    set32(t9, s8.w() + 0x2000);
L_4b2e80:
    set32(s5, lw_(LV(tie_rec::kRelightBytes)));
    set32(at, s8.w() + 0x0);
    set32(v1, s8.w() + 0x800);
    {
        const bool c = s5.lo == zero.lo;
        set32(v0, at.w() + s5.w());
        if (c) goto L_4b3130;
    }
    set32(a0, v0.w() >> 3);
    set32(a1, zero.w() + -0x1);
    set32(a0, a0.w() << 3);
    sd_(a0.w() + 0x800, a1.lo);
    a0.lo = lhu_(at.w() + 0x0);
    set32(v1, v1.w() + -0x2);
    a0.lo = a0.lo & 0x7fff;
    set32(a0, a0.w() << 5);
    set32(a0, a0.w() + sp.w());
L_4b2ec0:
    a1.lo = lhu_(a0.w() + tie_rec::kInstSize);
    set32(at, at.w() + 0x2);
    a0.lo = lhu_(at.w() + 0x0);
    a0.lo = a0.lo & 0x7fff;
    set32(a0, a0.w() << 5);
    set32(a0, a0.w() + sp.w());
    set32(v1, v1.w() + 0x2);
    {
        const bool c = at.lo != v0.lo;
        sh_(v1.w() + 0x0, a1.w());
        if (c) goto L_4b2ec0;
    }
    {
        const bool c = neg(s7);
        s4.lo = s7.lo + zero.lo;
        if (c) goto L_4b3018;
    }
    set32(s2, zero.w() + 0x0);
    set32(ra, (LV(0x004b2aa0u) + 0x460u));
    g_xr[2] = v0; g_xr[3] = v1; g_xr[21] = s5; g_xr[22] = s6; g_xr[30] = s8; { const TrRet r = tie_4b3330(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } v1 = g_xr[3]; a1 = g_xr[5]; a2 = g_xr[6]; t2 = g_xr[10]; s6 = g_xr[22];
L_4b2f00:
    at.lo = lhu_(s4.w() + 0x0);
    set32(s3, at.w() - s2.w());
L_4b2f10:
    set32(at, s3.w() - s6.w());
    if (neg(at)) goto L_4b2fd0;
    a0.lo = s3.lo + zero.lo;
    set32(ra, (LV(0x004b2aa0u) + 0x488u));
    g_xr[1] = at; g_xr[3] = v1; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[21] = s5; g_xr[22] = s6; g_xr[30] = s8; { const TrRet r = tie_4b3210(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } at = g_xr[1]; a1 = g_xr[5]; a2 = g_xr[6]; a3 = g_xr[7]; t2 = g_xr[10]; t3 = g_xr[11]; t5 = g_xr[13]; t6 = g_xr[14]; t7 = g_xr[15]; s5 = g_xr[21]; s6 = g_xr[22];
    sh_(t9.w() + 0x0, s2.w());
    set32(s3, s3.w() - v0.w());
    sh_(t9.w() + 0x2, v0.w());
    set32(v1, at.w() << 5);
    set32(v1, v1.w() + sp.w());
    set32(a0, s4.w() >> 3);
    sh_(v1.w() + tie_rec::kInstSlot, s2.w());
    set32(v1, 0x3f0000u);
    set32(s2, s2.w() + v0.w());
    set32(v0, lw_(s4.w() + 0x4));
    set32(v1, 0x3ff000u);
    a0.lo = a0.lo & 0x3ff;
    v1.lo = v0.lo & v1.lo;
    set32(a0, a0.w() << 22);
    at.lo = at.lo | v1.lo;
    at.lo = at.lo | a0.lo;
    sw_(t9.w() + 0x4, at.w());
    v0.lo = v0.lo ^ v1.lo;
    {
        const bool c = s4.lo == s7.lo;
        set32(v1, v1.w() >> 9);
        if (c) goto L_4b2fa0;
    }
    set32(v1, v1.w() + s8.w());
    set32(a1, t9.w() >> 3);
    a0.lo = ld_(v1.w() + 0x2000);
    a1.lo = a1.lo & 0x3ff;
    a0.lo = a0.lo << 10;
    a1.lo = a1.lo << 54;
    a0.lo = a0.lo >> 10;
    a0.lo = a0.lo | a1.lo;
    sd_(v1.w() + 0x2000, a0.lo);
    goto L_4b2fa8;
L_4b2fa0:
    s7.lo = t9.lo + zero.lo;
L_4b2fa8:
    set32(v1, t9.w() >> 3);
    v1.lo = v1.lo & 0x3ff;
    set32(v1, v1.w() << 12);
    v0.lo = v0.lo | v1.lo;
    sw_(s4.w() + 0x4, v0.w());
    set32(t9, t9.w() + 0x8);
    if (s5.lo == zero.lo) goto L_4b3130;
    goto L_4b2f10;
L_4b2fd0:
    {
        const bool c = s4.lo == t8.lo;
        set32(v0, lw_(s4.w() + 0x4));
        if (c) goto L_4b3000;
    }
    s2.lo = lhu_(s4.w() + 0x0);
    set32(v0, v0.w() >> 22);
    set32(v0, v0.w() << 3);
    s3.lo = lhu_(s4.w() + 0x2);
    set32(s4, s8.w() + v0.w());
    set32(s4, s4.w() + 0x2000);
    set32(s2, s2.w() + s3.w());
    goto L_4b2f00;
L_4b3000:
    s2.lo = lhu_(t8.w() + 0x0);
    s3.lo = lhu_(t8.w() + 0x2);
    set32(s2, s2.w() + s3.w());
    set32(s3, lw_(LV(tie_rec::kCacheColours)));
    set32(s3, s3.w() - s2.w());
    goto L_4b3078;
L_4b3018:
    set32(s5, s5.w() + -0x2);
    set32(s2, zero.w() + 0x0);
    set32(v0, s8.w() + s5.w());
    set32(s3, lw_(LV(tie_rec::kCacheColours)));
    at.lo = lhu_(v0.w() + 0x0);
    s7.lo = t9.lo + zero.lo;
    v0.lo = lhu_(v0.w() + 0x800);
    t8.lo = t9.lo + zero.lo;
    at.lo = at.lo & 0x7fff;
    sh_(t9.w() + 0x0, s2.w());
    set32(v1, at.w() << 5);
    sh_(t9.w() + 0x2, v0.w());
    set32(s3, s3.w() - v0.w());
    set32(v1, v1.w() + sp.w());
    set32(a0, 0xffff0000u);
    sh_(v1.w() + tie_rec::kInstSlot, s2.w());
    at.lo = at.lo | a0.lo;
    set32(s2, s2.w() + v0.w());
    at.lo = at.lo | 0xf000;
    sw_(t9.w() + 0x4, at.w());
    set32(t9, t9.w() + 0x8);
    if (s5.lo == zero.lo) goto L_4b3130;
L_4b3078:
    set32(s5, s5.w() + -0x2);
    set32(at, s8.w() + s5.w());
    v0.lo = lhu_(at.w() + 0x800);
    at.lo = lhu_(at.w() + 0x0);
    set32(v1, s3.w() - v0.w());
    sh_(t9.w() + 0x0, s2.w());
    {
        const bool c = neg(v1);
        sh_(t9.w() + 0x2, v0.w());
        if (c) goto L_4b3118;
    }
    at.lo = at.lo & 0x7fff;
    set32(v1, at.w() << 5);
    set32(s3, s3.w() - v0.w());
    set32(v1, v1.w() + sp.w());
    sh_(v1.w() + tie_rec::kInstSlot, s2.w());
    set32(s2, s2.w() + v0.w());
    set32(v1, lw_(t8.w() + 0x4));
    set32(a0, t9.w() >> 3);
    a0.lo = a0.lo & 0x3ff;
    set32(v1, v1.w() << 10);
    set32(a0, a0.w() << 22);
    set32(v1, v1.w() >> 10);
    v1.lo = v1.lo | a0.lo;
    sw_(t8.w() + 0x4, v1.w());
    set32(v1, t8.w() >> 3);
    v1.lo = v1.lo & 0x3ff;
    set32(v1, v1.w() << 12);
    at.lo = at.lo | v1.lo;
    set32(v1, 0xffc00000u);
    at.lo = at.lo | v1.lo;
    t8.lo = t9.lo + zero.lo;
    sw_(t9.w() + 0x4, at.w());
    set32(t9, t9.w() + 0x8);
    if (static_cast<int64_t>(s5.lo) > 0) goto L_4b3078;
    goto L_4b3130;
L_4b3118:
    v1.lo = at.lo & 0x7fff;
    set32(v1, v1.w() << 5);
    set32(v1, v1.w() + sp.w());
    set32(at, zero.w() + 0xff);
    {
        const bool c = static_cast<int64_t>(s5.lo) > 0;
        sb_(v1.w() + tie_rec::kInstUncached, at.w());
        if (c) goto L_4b3078;
    }
L_4b3130:
    set32(a0, 0x10010000u);
    a1.lo = zero.lo | 0x100;
    if (neg(s7)) goto L_4b31a0;
    set32(at, s8.w() + 0x2000);
    set32(v0, lw_(LV(tie_rec::kCacheLinks)));
    set32(v1, t9.w() - s8.w());
    set32(v1, v1.w() + -0x1ff8);
    sw_(0x1000d080u, at.w());
    set32(v1, v1.w() >> 4);
    sw_(0x1000d010u, v0.w());
    sw_(0x1000d020u, v1.w());
    set32(s7, s7.w() - at.w());
    sw_(0x1000d000u, a1.w());
    set32(t8, t8.w() - at.w());
    set32(t9, t9.w() - at.w());
L_4b3178:
    set32(at, lw_(a0.w() + -0x3000));
    at.lo = at.lo & 0x100;
    if (at.lo != zero.lo) goto L_4b3178;
    goto L_4b31a8;
L_4b31a0:
    set32(t9, zero.w() + 0x0);
L_4b31a8:
    sw_(LV(tie_rec::kCacheHead), s7.w());
    sw_(LV(tie_rec::kCacheTail), t8.w());
    sw_(LV(tie_rec::kCacheFree), t9.w());
    ra = pcpyud(ra, zero);
    s8 = pcpyud(s8, zero);
    sp = pcpyud(sp, zero);
    s7 = pcpyud(s7, zero);
    s6 = pcpyud(s6, zero);
    s5 = pcpyud(s5, zero);
    s4 = pcpyud(s4, zero);
    s3 = pcpyud(s3, zero);
    s2 = pcpyud(s2, zero);
    s1 = pcpyud(s1, zero);
    s0 = pcpyud(s0, zero);
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[10] = t2; g_xr[11] = t3; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[16] = s0; g_xr[17] = s1; g_xr[18] = s2; g_xr[19] = s3; g_xr[20] = s4; g_xr[21] = s5; g_xr[22] = s6; g_xr[23] = s7; g_xr[24] = t8; g_xr[25] = t9; g_xr[29] = sp; g_xr[30] = s8; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4af5e0(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004af5e0
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v1 = g_xr[3];
    t4 = g_xr[12];
    t5 = g_xr[13];
    t6 = g_xr[14];
    t7 = g_xr[15];
    t8 = g_xr[24];
    t9 = g_xr[25];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(sp, ee_stack_alloc(16) + 16);  // the frame of the prologue's addiu sp,sp,-16
    set32(sp, sp.w() + -0x10);
    set32(a0, lw_(0x1d4bb0u));
    sd_(sp.w() + 0x0, ra.lo);
    set32(ra, (LV(0x004af5e0u) + 0x18u));
    { const TrRet r = tie_4b27f0(a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr[0], fr[12], fr[13], fr[14], fr[15], fr[16], fr[17], fr[18], fr[19]); v0.lo = r.v0; fr[0] = r.f0; } a0 = g_xr[4]; a1 = g_xr[5]; a3 = g_xr[7]; t0 = g_xr[8]; t1 = g_xr[9]; t2 = g_xr[10]; t3 = g_xr[11];
    set32(ra, (LV(0x004af5e0u) + 0x20u));
    lve::packet_ref_1da2f0();
    ra.lo = ld_(sp.w() + 0x0);
    set32(sp, sp.w() + 0x10);
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3; g_xr[12] = t4; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[24] = t8; g_xr[25] = t9; ee_stack_free(16); return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b1d10(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b1d10
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v0 = g_xr[2];
    ra = g_xr[31];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(sp, ee_stack_ptr());  // the caller's sp
L_4b1d10:
    set32(at, lw_(a0.w() + -0x2c00));
    at.lo = at.lo & 0x100;
    if (at.lo != zero.lo) goto L_4b1d10;
    set32(ra, 0x70000000u);
    g_xr[1] = at; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b1d38(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b1d38
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v0 = g_xr[2];
    ra = g_xr[31];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(sp, ee_stack_ptr());  // the caller's sp
L_4b1d38:
    set32(at, lw_(a0.w() + -0x3000));
    at.lo = at.lo & 0x100;
    if (at.lo != zero.lo) goto L_4b1d38;
    set32(ra, 0x70000000u);
    g_xr[1] = at; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b1280(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b1280
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v0 = g_xr[2];
    v1 = g_xr[3];
    sp = g_xr[29];
    ra = g_xr[31];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(v1, lw_(LV(0x001daaf0u)));
    t1.lo = t1.lo & 0xfc;
    set32(t1, t1.w() << 2);
    set32(v1, t1.w() + v1.w());
    lqc2_(2, v1.w() + 0x0);
    lqc2_(3, v1.w() + 0x10);
    lqc2_(5, v1.w() + 0x30);
L_4b129c:
    set32(v0, v0.w() + -0x1);
    a1 = lq(at.w() + 0x0);
    set32(v1, a1.w() << 16);
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(a1.w()) >> 16));
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 16));
    cop2_k<0x48a00000u>(zero);
    alu_(0x70a52ee8u, a1, a1, a1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    v1 = pextlw(t1, v1);
    cop2_k<0x48a30800u>(v1);
    cop2_k<0x4be1093eu>(at);
    cop2_k<0x4b8111bcu>(at);
    cop2_k<0x4b8118bdu>(at);
    cop2_k<0x4b80298bu>(zero);
    cop2_k<0x4be6317eu>(a2);
    cop2_k<0x48233000u>(v1);
    v1 = ppach(v1, v1);
    sw_(sp.w() + 0x0, v1.w());
    set32(v1, a1.w() << 16);
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(a1.w()) >> 16));
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 16));
    cop2_k<0x48a00000u>(zero);
    alu_(0x70a52ee8u, a1, a1, a1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    v1 = pextlw(t1, v1);
    cop2_k<0x48a30800u>(v1);
    cop2_k<0x4be1093eu>(at);
    cop2_k<0x4b8111bcu>(at);
    cop2_k<0x4b8118bdu>(at);
    cop2_k<0x4b80298bu>(zero);
    cop2_k<0x4be6317eu>(a2);
    cop2_k<0x48233000u>(v1);
    v1 = ppach(v1, v1);
    sw_(sp.w() + 0x4, v1.w());
    set32(v1, a1.w() << 16);
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(a1.w()) >> 16));
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 16));
    cop2_k<0x48a00000u>(zero);
    alu_(0x70a52ee8u, a1, a1, a1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    v1 = pextlw(t1, v1);
    cop2_k<0x48a30800u>(v1);
    cop2_k<0x4be1093eu>(at);
    cop2_k<0x4b8111bcu>(at);
    cop2_k<0x4b8118bdu>(at);
    cop2_k<0x4b80298bu>(zero);
    cop2_k<0x4be6317eu>(a2);
    cop2_k<0x48233000u>(v1);
    v1 = ppach(v1, v1);
    sw_(sp.w() + 0x8, v1.w());
    set32(v1, a1.w() << 16);
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(a1.w()) >> 16));
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 16));
    cop2_k<0x48a00000u>(zero);
    v1 = pextlw(t1, v1);
    cop2_k<0x48a30800u>(v1);
    cop2_k<0x4be1093eu>(at);
    cop2_k<0x4b8111bcu>(at);
    cop2_k<0x4b8118bdu>(at);
    cop2_k<0x4b80298bu>(zero);
    cop2_k<0x48233000u>(v1);
    cop2_k<0x4be6317eu>(a2);
    cop2_k<0x48233000u>(v1);
    v1 = ppach(v1, v1);
    sw_(sp.w() + 0xc, v1.w());
    set32(at, at.w() + 0x10);
    {
        const bool c = v0.lo != zero.lo;
        set32(sp, sp.w() + 0x10);
        if (c) goto L_4b129c;
    }
    set32(ra, 0x70000000u);
    g_xr[1] = at; g_xr[3] = v1; g_xr[5] = a1; g_xr[9] = t1; g_xr[29] = sp; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b13c8(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b13c8
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v1 = g_xr[3];
    s1 = g_xr[17];
    s2 = g_xr[18];
    s5 = g_xr[21];
    sp = g_xr[29];
    ra = g_xr[31];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    cop2_k<0x4bc007d3u>(zero);
    lqc2_(1, v1.w() + 0x60);
    set32(at, s5.w() + zero.w());
    lqc2_(2, v1.w() + 0x70);
    lqc2_(3, v1.w() + 0x80);
    lqc2_(9, v1.w() + 0x90);
    lqc2_(30, LV(0x001dab10u));
    fr[3] = u2f(a3.w());
    cop2_k<0x4bfdef6cu>(sp);
    fr[4] = u2f(t0.w());
    cop2_k<0x4a2007e8u>(zero);
    fr[5] = u2f(s1.w());
    cop2_k<0x4bfeef43u>(s8);
    fr[6] = u2f(s2.w());
    v0 = lq(at.w() + 0x0);
    set32(a2, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a2, static_cast<uint32_t>(static_cast<int32_t>(a2.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a2 = pextlw(v1, a2);
    cop2_k<0x48a00000u>(zero);
    a2 = pcpyld(a0, a2);
    cop2_k<0x48a00000u>(zero);
    set32(a3, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a3, static_cast<uint32_t>(static_cast<int32_t>(a3.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlw(v1, a3);
    cop2_k<0x48a00000u>(zero);
    a3 = pcpyld(a0, a3);
    cop2_k<0x48a00000u>(zero);
    set32(t0, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t0, static_cast<uint32_t>(static_cast<int32_t>(t0.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t0 = pextlw(v1, t0);
    cop2_k<0x48a00000u>(zero);
    t0 = pcpyld(a0, t0);
    cop2_k<0x48a00000u>(zero);
    set32(t1, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(t1.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    t1 = pextlw(v1, t1);
    cop2_k<0x48a67800u>(a2);
    t1 = pcpyld(a0, t1);
    cop2_k<0x48a78000u>(a3);
    cop2_k<0x48a88800u>(t0);
    cop2_k<0x48a99000u>(t1);
    vcallms_(0x2a);
    v0 = lq(at.w() + 0x10);
    set32(a2, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a2, static_cast<uint32_t>(static_cast<int32_t>(a2.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    a2 = pextlw(v1, a2);
    a2 = pcpyld(a0, a2);
    cop2_k<0x48a00000u>(zero);
    set32(a3, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a3, static_cast<uint32_t>(static_cast<int32_t>(a3.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlw(v1, a3);
    cop2_k<0x48a00000u>(zero);
    a3 = pcpyld(a0, a3);
    cop2_k<0x48a00000u>(zero);
    set32(t0, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t0, static_cast<uint32_t>(static_cast<int32_t>(t0.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t0 = pextlw(v1, t0);
    cop2_k<0x48a00000u>(zero);
    t0 = pcpyld(a0, t0);
    cop2_k<0x48a00000u>(zero);
    set32(t1, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(t1.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    t1 = pextlw(v1, t1);
    cop2_k<0x48a62800u>(a2);
    t1 = pcpyld(a0, t1);
    cop2_k<0x48a73000u>(a3);
    cop2_k<0x48a83800u>(t0);
    cop2_k<0x48a94000u>(t1);
L_4b15c0:
    v0 = lq(at.w() + 0x20);
    vcallms_(0x0);
    set32(a1, a1.w() + -0x1);
    cop2_k<0x48317800u>(s1);
    set32(a2, v0.w() << 21);
    cop2_k<0x48328000u>(s2);
    set32(v1, v0.w() << 10);
    sd_(sp.w() + 0x0, s1.lo);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    sd_(sp.w() + 0x8, s2.lo);
    set32(a2, static_cast<uint32_t>(static_cast<int32_t>(a2.w()) >> 19));
    cop2_k<0x48318800u>(s1);
    set32(a0, a0.w() << 3);
    cop2_k<0x48329000u>(s2);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    sd_(sp.w() + 0x10, s1.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    sd_(sp.w() + 0x18, s2.lo);
    a2 = pextlw(v1, a2);
    {
        const bool c = a1.lo == zero.lo;
        set32(sp, sp.w() + 0x20);
        if (c) goto L_4b17c0;
    }
    a2 = pcpyld(a0, a2);
    cop2_k<0x48a00000u>(zero);
    set32(a3, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a3, static_cast<uint32_t>(static_cast<int32_t>(a3.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlw(v1, a3);
    cop2_k<0x48a00000u>(zero);
    a3 = pcpyld(a0, a3);
    cop2_k<0x48a00000u>(zero);
    set32(t0, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t0, static_cast<uint32_t>(static_cast<int32_t>(t0.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t0 = pextlw(v1, t0);
    cop2_k<0x48a00000u>(zero);
    t0 = pcpyld(a0, t0);
    cop2_k<0x48a00000u>(zero);
    set32(t1, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(t1.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    t1 = pextlw(v1, t1);
    cop2_k<0x48a67800u>(a2);
    t1 = pcpyld(a0, t1);
    cop2_k<0x48a78000u>(a3);
    cop2_k<0x48a88800u>(t0);
    cop2_k<0x48a99000u>(t1);
    vcallms_(0x2a);
    set32(a1, a1.w() + -0x1);
    v0 = lq(at.w() + 0x30);
    cop2_k<0x48312800u>(s1);
    set32(a2, v0.w() << 21);
    cop2_k<0x48323000u>(s2);
    set32(v1, v0.w() << 10);
    sd_(sp.w() + 0x0, s1.lo);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    sd_(sp.w() + 0x8, s2.lo);
    set32(a2, static_cast<uint32_t>(static_cast<int32_t>(a2.w()) >> 19));
    cop2_k<0x48313800u>(s1);
    set32(a0, a0.w() << 3);
    cop2_k<0x48324000u>(s2);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    sd_(sp.w() + 0x10, s1.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    sd_(sp.w() + 0x18, s2.lo);
    a2 = pextlw(v1, a2);
    {
        const bool c = a1.lo == zero.lo;
        set32(sp, sp.w() + 0x20);
        if (c) goto L_4b17c0;
    }
    a2 = pcpyld(a0, a2);
    cop2_k<0x48a00000u>(zero);
    set32(a3, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(a3, static_cast<uint32_t>(static_cast<int32_t>(a3.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlw(v1, a3);
    cop2_k<0x48a00000u>(zero);
    a3 = pcpyld(a0, a3);
    cop2_k<0x48a00000u>(zero);
    set32(t0, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t0, static_cast<uint32_t>(static_cast<int32_t>(t0.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t0 = pextlw(v1, t0);
    cop2_k<0x48a00000u>(zero);
    t0 = pcpyld(a0, t0);
    cop2_k<0x48a00000u>(zero);
    set32(t1, v0.w() << 21);
    set32(v1, v0.w() << 10);
    set32(a0, static_cast<uint32_t>(static_cast<int32_t>(v0.w()) >> 22));
    set32(t1, static_cast<uint32_t>(static_cast<int32_t>(t1.w()) >> 19));
    set32(a0, a0.w() << 3);
    set32(v1, static_cast<uint32_t>(static_cast<int32_t>(v1.w()) >> 19));
    t1 = pextlw(v1, t1);
    cop2_k<0x48a62800u>(a2);
    t1 = pcpyld(a0, t1);
    cop2_k<0x48a73000u>(a3);
    cop2_k<0x48a83800u>(t0);
    cop2_k<0x48a94000u>(t1);
    set32(at, at.w() + 0x20);
    goto L_4b15c0;
L_4b17c0:
    set32(a3, f2u(fr[3]));
    cop2_k<0x4bfdef6cu>(sp);
    set32(t0, f2u(fr[4]));
    cop2_k<0x4a2007e8u>(zero);
    set32(s1, f2u(fr[5]));
    cop2_k<0x4bfeef43u>(s8);
    set32(s2, f2u(fr[6]));
    set32(ra, 0x70000000u);
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[17] = s1; g_xr[18] = s2; g_xr[29] = sp; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b17e8(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b17e8
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v1 = g_xr[3];
    s1 = g_xr[17];
    s2 = g_xr[18];
    s5 = g_xr[21];
    s6 = g_xr[22];
    s7 = g_xr[23];
    t8 = g_xr[24];
    sp = g_xr[29];
    ra = g_xr[31];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    v0 = lq(s5.w() + 0x0);
    fr[2] = u2f(a3.w());
    lqc2_(4, v1.w() + 0x60);
    set32(at, s5.w() + zero.w());
    fr[3] = u2f(t0.w());
    fr[4] = u2f(s1.w());
    fr[5] = u2f(s2.w());
    fr[6] = u2f(s6.w());
    fr[7] = u2f(s7.w());
    fr[8] = u2f(t8.w());
    cop2_k<0x4bfce72cu>(gp);
    cop2_k<0x4be00753u>(zero);
    cop2_k<0x4bfdefa8u>(sp);
    lqc2_(31, LV(0x001dab20u));
    cop2_k<0x4be4e040u>(a0);
    cop2_k<0x4be4e081u>(a0);
    cop2_k<0x4be4e0c2u>(a0);
    a2 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    a2 = pextlb(a2, zero);
    cop2_k<0x48a00000u>(zero);
    a2 = psraw(a2, 24);
    cop2_k<0x48a00000u>(zero);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlb(a3, zero);
    cop2_k<0x48a00000u>(zero);
    a3 = psraw(a3, 24);
    cop2_k<0x48a00000u>(zero);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t0 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    v1 = lq(at.w() + 0x10);
    t0 = pextlb(t0, zero);
    t0 = psraw(t0, 24);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(s6, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = psraw(s6, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(s7, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = psraw(s7, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t8 = pextlb(v1, zero);
    cop2_k<0x48a67000u>(a2);
    t8 = pextlb(t8, zero);
    cop2_k<0x48a77800u>(a3);
    t8 = psraw(t8, 19);
    cop2_k<0x48a88000u>(t0);
    cop2_k<0x48b68800u>(s6);
    cop2_k<0x48b79000u>(s7);
    cop2_k<0x48b89800u>(t8);
    vcallms_(0x94);
    v0 = lq(at.w() + 0x20);
    a2 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    a2 = pextlb(a2, zero);
    cop2_k<0x48a00000u>(zero);
    a2 = psraw(a2, 24);
    cop2_k<0x48a00000u>(zero);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    a3 = pextlb(a3, zero);
    cop2_k<0x48a00000u>(zero);
    a3 = psraw(a3, 24);
    cop2_k<0x48a00000u>(zero);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48a00000u>(zero);
    v1 = lq(at.w() + 0x30);
    t0 = pextlb(v0, zero);
    t0 = pextlb(t0, zero);
    cop2_k<0x48a00000u>(zero);
    t0 = psraw(t0, 24);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(s6, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = psraw(s6, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(s7, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = psraw(s7, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t8 = pextlb(v1, zero);
    cop2_k<0x48a62000u>(a2);
    t8 = pextlb(t8, zero);
    cop2_k<0x48a72800u>(a3);
    t8 = psraw(t8, 19);
    cop2_k<0x48a83000u>(t0);
    cop2_k<0x48b63800u>(s6);
    cop2_k<0x48b74000u>(s7);
    cop2_k<0x48b84800u>(t8);
L_4b1a00:
    v0 = lq(at.w() + 0x40);
    set32(a1, a1.w() + -0x1);
    vcallms_(0x54);
    cop2_k<0x48318000u>(s1);
    a2 = pextlb(v0, zero);
    cop2_k<0x48328800u>(s2);
    a2 = pextlb(a2, zero);
    sd_(sp.w() + 0x0, s1.lo);
    a2 = psraw(a2, 24);
    sd_(sp.w() + 0x8, s2.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48319000u>(s1);
    a3 = pextlb(v0, zero);
    cop2_k<0x48329800u>(s2);
    a3 = pextlb(a3, zero);
    sd_(sp.w() + 0x10, s1.lo);
    a3 = psraw(a3, 24);
    sd_(sp.w() + 0x18, s2.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    {
        const bool c = a1.lo == zero.lo;
        set32(sp, sp.w() + 0x20);
        if (c) goto L_4b1bc0;
    }
    t0 = pextlb(v0, zero);
    cop2_k<0x48a00000u>(zero);
    v1 = lq(at.w() + 0x50);
    t0 = pextlb(t0, zero);
    t0 = psraw(t0, 24);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(s6, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = psraw(s6, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(s7, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = psraw(s7, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t8 = pextlb(v1, zero);
    cop2_k<0x48a67000u>(a2);
    t8 = pextlb(t8, zero);
    cop2_k<0x48a77800u>(a3);
    t8 = psraw(t8, 19);
    cop2_k<0x48a88000u>(t0);
    cop2_k<0x48b68800u>(s6);
    cop2_k<0x48b79000u>(s7);
    cop2_k<0x48b89800u>(t8);
    set32(a1, a1.w() + -0x1);
    vcallms_(0x94);
    v0 = lq(at.w() + 0x60);
    cop2_k<0x48313000u>(s1);
    a2 = pextlb(v0, zero);
    cop2_k<0x48323800u>(s2);
    a2 = pextlb(a2, zero);
    sd_(sp.w() + 0x0, s1.lo);
    a2 = psraw(a2, 24);
    sd_(sp.w() + 0x8, s2.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    cop2_k<0x48314000u>(s1);
    a3 = pextlb(v0, zero);
    cop2_k<0x48324800u>(s2);
    a3 = pextlb(a3, zero);
    sd_(sp.w() + 0x10, s1.lo);
    a3 = psraw(a3, 24);
    sd_(sp.w() + 0x18, s2.lo);
    alu_(0x704216e8u, v0, v0, v0, lo, hi);
    {
        const bool c = a1.lo == zero.lo;
        set32(sp, sp.w() + 0x20);
        if (c) goto L_4b1bc0;
    }
    v1 = lq(at.w() + 0x70);
    t0 = pextlb(v0, zero);
    t0 = pextlb(t0, zero);
    cop2_k<0x48a00000u>(zero);
    t0 = psraw(t0, 24);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = pextlb(s6, zero);
    cop2_k<0x48a00000u>(zero);
    s6 = psraw(s6, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(v1, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = pextlb(s7, zero);
    cop2_k<0x48a00000u>(zero);
    s7 = psraw(s7, 19);
    cop2_k<0x48a00000u>(zero);
    alu_(0x70631ee8u, v1, v1, v1, lo, hi);
    cop2_k<0x48a00000u>(zero);
    t8 = pextlb(v1, zero);
    cop2_k<0x48a62000u>(a2);
    t8 = pextlb(t8, zero);
    cop2_k<0x48a72800u>(a3);
    t8 = psraw(t8, 19);
    cop2_k<0x48a83000u>(t0);
    cop2_k<0x48b63800u>(s6);
    cop2_k<0x48b74000u>(s7);
    cop2_k<0x48b84800u>(t8);
    set32(at, at.w() + 0x40);
    goto L_4b1a00;
L_4b1bc0:
    set32(a3, f2u(fr[2]));
    set32(t0, f2u(fr[3]));
    set32(s1, f2u(fr[4]));
    set32(s2, f2u(fr[5]));
    set32(s6, f2u(fr[6]));
    set32(s7, f2u(fr[7]));
    set32(t8, f2u(fr[8]));
    set32(ra, 0x70000000u);
    g_xr[1] = at; g_xr[3] = v1; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[8] = t0; g_xr[17] = s1; g_xr[18] = s2; g_xr[22] = s6; g_xr[23] = s7; g_xr[24] = t8; g_xr[29] = sp; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b279c(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b279c
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v0 = g_xr[2];
    ra = g_xr[31];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(sp, ee_stack_ptr());  // the caller's sp
L_4b279c:
    set32(at, lw_(a0.w() + -0x2c00));
    at.lo = at.lo & 0x100;
    if (at.lo != zero.lo) goto L_4b279c;
    set32(ra, 0x70000000u);
    g_xr[1] = at; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b27c4(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b27c4
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v0 = g_xr[2];
    ra = g_xr[31];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(sp, ee_stack_ptr());  // the caller's sp
L_4b27c4:
    set32(at, lw_(a0.w() + -0x3000));
    at.lo = at.lo & 0x100;
    if (at.lo != zero.lo) goto L_4b27c4;
    set32(ra, 0x70000000u);
    g_xr[1] = at; g_xr[31] = ra; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b31e8(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b31e8
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v0 = g_xr[2];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(sp, ee_stack_ptr());  // the caller's sp
L_4b31e8:
    set32(at, lw_(a0.w() + -0x2c00));
    at.lo = at.lo & 0x100;
    if (at.lo != zero.lo) goto L_4b31e8;
    g_xr[1] = at; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b3330(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b3330
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    v0 = g_xr[2];
    v1 = g_xr[3];
    s5 = g_xr[21];
    s6 = g_xr[22];
    s8 = g_xr[30];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(sp, ee_stack_ptr());  // the caller's sp
    set32(v1, s8.w() + 0x800);
    a0.lo = s5.lo + zero.lo;
    {
        const bool c = s5.lo == zero.lo;
        set32(t2, 0x40000000u);
        if (c) goto L_4b3360;
    }
L_4b3340:
    a1.lo = lhu_(v1.w() + 0x0);
    set32(a0, a0.w() + -0x4);
    a2.lo = lhu_(v1.w() + 0x2);
    set32(v1, v1.w() + 0x4);
    t2 = pminw(t2, a1);
    cop2_k<0x48a00000u>(zero);
    {
        const bool c = static_cast<int64_t>(a0.lo) > 0;
        t2 = pminw(t2, a2);
        if (c) goto L_4b3340;
    }
L_4b3360:
    s6.lo = t2.lo + zero.lo;
    g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[10] = t2; g_xr[22] = s6; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b3210(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b3210
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    at = g_xr[1];
    v1 = g_xr[3];
    t5 = g_xr[13];
    t6 = g_xr[14];
    t7 = g_xr[15];
    s5 = g_xr[21];
    s6 = g_xr[22];
    s8 = g_xr[30];
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(sp, ee_stack_ptr());  // the caller's sp
    set32(t2, s8.w() + 0x800);
    set32(t3, s5.w() + 0x6);
    t3.lo = t3.lo & 0xfff8;
    set32(t7, zero.w() + -0x1);
    set32(t3, t2.w() + t3.w());
    at.lo = ld_(t2.w() + 0x0);
    v0 = pextlh(zero, at);
    cop2_k<0x48a00000u>(zero);
    t6 = pcpyld(zero, zero);
    cop2_k<0x48a00000u>(zero);
    t5 = pextlw(a0, a0);
    t5 = pextlw(t5, t5);
L_4b3240:
    v1 = pminw(v0, t5);
    cop2_k<0x48a00000u>(zero);
    v1 = pmaxw(v1, t6);
    cop2_k<0x48a00000u>(zero);
    a0.lo = v0.lo << 32;
    a1.lo = v1.lo << 32;
    {
        const bool c = a0.lo == a1.lo;
        a2 = pcpyud(v0, zero);
        if (c) goto L_4b32d0;
    }
L_4b3260:
    a0.lo = v0.lo >> 32;
    a1.lo = v1.lo >> 32;
    {
        const bool c = a0.lo == a1.lo;
        a3 = pcpyud(v1, zero);
        if (c) goto L_4b32e8;
    }
L_4b3270:
    a0.lo = a2.lo << 32;
    a1.lo = a3.lo << 32;
    {
        const bool c = a0.lo == a1.lo;
        at.lo = ld_(t2.w() + 0x8);
        if (c) goto L_4b3300;
    }
L_4b3280:
    a0.lo = a2.lo >> 32;
    a1.lo = a3.lo >> 32;
    {
        const bool c = a0.lo == a1.lo;
        set32(t2, t2.w() + 0x8);
        if (c) goto L_4b3318;
    }
L_4b3290:
    {
        const bool c = t2.lo != t3.lo;
        v0 = pextlh(zero, at);
        if (c) goto L_4b3240;
    }
    at.lo = lhu_(t7.w() + 0x0);
    set32(s5, s5.w() + -0x2);
    v0.lo = t6.lo & 0xffff;
    set32(v1, s8.w() + s5.w());
    a1.lo = lhu_(v1.w() + 0x800);
    a0.lo = lhu_(v1.w() + 0x0);
    sh_(t7.w() + 0x0, a0.w());
    at.lo = at.lo & 0x7fff;
    sh_(t7.w() + 0x800, a1.w());
    a1.lo = zero.lo | 0xffff;
    {
        const bool c = v0.lo == s6.lo;
        sh_(v1.w() + 0x800, a1.w());
        if (c) goto L_4b3330;
    }
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[10] = t2; g_xr[11] = t3; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[21] = s5; g_xr[22] = s6; return TrRet{v0.lo, fr[0]};
L_4b32d0:
    set32(t7, t2.w() + -0x800);
    t6 = pextlw(v0, v0);
    t6 = pextlw(t6, t6);
    v1 = pmaxw(v1, t6);
    goto L_4b3260;
L_4b32e8:
    set32(t7, t2.w() + -0x7fe);
    t6 = pextlw(v0, v0);
    t6 = pcpyud(t6, t6);
    a3 = pmaxw(a3, t6);
    goto L_4b3270;
L_4b3300:
    set32(t7, t2.w() + -0x7fc);
    t6 = pextlw(a2, a2);
    t6 = pextlw(t6, t6);
    a3 = pmaxw(a3, t6);
    goto L_4b3280;
L_4b3318:
    set32(t7, t2.w() + -0x802);
    t6 = pextlw(a2, a2);
    cop2_k<0x48a00000u>(zero);
    t6 = pcpyud(t6, t6);
    goto L_4b3290;
L_4b3330:
    set32(v1, s8.w() + 0x800);
    a0.lo = s5.lo + zero.lo;
    {
        const bool c = s5.lo == zero.lo;
        set32(t2, 0x40000000u);
        if (c) goto L_4b3360;
    }
L_4b3340:
    a1.lo = lhu_(v1.w() + 0x0);
    set32(a0, a0.w() + -0x4);
    a2.lo = lhu_(v1.w() + 0x2);
    set32(v1, v1.w() + 0x4);
    t2 = pminw(t2, a1);
    cop2_k<0x48a00000u>(zero);
    {
        const bool c = static_cast<int64_t>(a0.lo) > 0;
        t2 = pminw(t2, a2);
        if (c) goto L_4b3340;
    }
L_4b3360:
    s6.lo = t2.lo + zero.lo;
    g_xr[1] = at; g_xr[3] = v1; g_xr[4] = a0; g_xr[5] = a1; g_xr[6] = a2; g_xr[7] = a3; g_xr[10] = t2; g_xr[11] = t3; g_xr[13] = t5; g_xr[14] = t6; g_xr[15] = t7; g_xr[21] = s5; g_xr[22] = s6; return TrRet{v0.lo, fr[0]};
}

TrRet tie_4b27f0(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x004b27f0
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;
    float fr[32] = {};
    float acc = 0.0f;
    bool fcc = false;
    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; (void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; (void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    fr[0] = f0_in;
    fr[12] = f12_in;
    fr[13] = f13_in;
    fr[14] = f14_in;
    fr[15] = f15_in;
    fr[16] = f16_in;
    fr[17] = f17_in;
    fr[18] = f18_in;
    fr[19] = f19_in;
    set32(gp, 0x1dc8b0u);  // the image's $gp (crt0)
    set32(sp, ee_stack_ptr());  // the caller's sp
    set32(at, 0x70000000u);
    set32(t6, LV(tie_rec::kClassDist));
    set32(t7, 0x70003000u);
    set32(t5, 0x70003e00u);
    set32(t4, LV(tie_rec::kClassLod));
    set32(t2, lw_(LV(tie_rec::kClassCount)));
    set32(t3, LV(tie_rec::kClassTex));
    set32(t8, lw_(LV(tie_rec::kCursor)));
    set32(t9, a0.w() >> 8);
    set32(t0, 0x7fffffffu);
    set32(t1, zero.w() + 0x0);
    set32(at, 0x70003e00u);
    set32(v0, 0x70003f00u);
L_4b2838:
    sq(at.w() + 0x0, zero);
    sq(at.w() + 0x10, zero);
    sq(at.w() + 0x20, zero);
    sq(at.w() + 0x30, zero);
    set32(at, at.w() + 0x40);
    if (at.lo != v0.lo) goto L_4b2838;
L_4b2858:
    {
        const bool c = t1.lo == t2.lo;
        set32(t1, t1.w() + 0x1);
        if (c) goto L_4b28d0;
    }
    set32(at, lw_(t7.w() + 0x0));
    set32(t7, t7.w() + 0x4);
    set32(v0, lw_(t6.w() + 0x0));
    set32(t6, t6.w() + 0x4);
    {
        const bool c = at.lo == t0.lo;
        set32(t3, t3.w() + 0x10);
        if (c) goto L_4b2858;
    }
    set32(v1, v0.w() << 1);
    set32(a0, t1.w() + -0x1);
    set32(v1, v1.w() - at.w());
    sw_(t4.w() + 0x0, a0.w());
    {
        const bool c = static_cast<int64_t>(v1.lo) <= 0;
        set32(v1, v0.w() - at.w());
        if (c) goto L_4b2858;
    }
    {
        const bool c = static_cast<int64_t>(v1.lo) <= 0;
        set32(v1, zero.w() + 0x1);
        if (c) goto L_4b28a0;
    }
    set32(v1, zero.w() + 0x3);
L_4b28a0:
    set32(t4, t4.w() + 0x4);
    set32(at, t3.w() + -0x10);
    set32(v0, zero.w() + 0xff);
L_4b28b0:
    a0.lo = lbu_(at.w() + 0x0);
    set32(at, at.w() + 0x1);
    {
        const bool c = a0.lo == v0.lo;
        set32(a0, a0.w() + t5.w());
        if (c) goto L_4b2858;
    }
    a1.lo = lbu_(a0.w() + 0x0);
    a1.lo = a1.lo | v1.lo;
    sb_(a0.w() + 0x0, a1.w());
    goto L_4b28b0;
L_4b28d0:
    set32(at, zero.w() + -0x1);
    sw_(t4.w() + 0x0, at.w());
    t3 = lq(LV(0x001da090u));
    t4 = lq(LV(0x001da0a0u));
    t5 = lq(LV(0x001da0b0u));
    t6 = lq(LV(0x001da0c0u));
    t7 = lq(LV(0x001da0d0u));
    set32(t2, LV(tie_rec::kClassTexFlag));
    set32(a3, LV(tie_rec::kClassTexWord));
    set32(t0, 0x70000000u);
    set32(t1, lw_(LV(tie_rec::kTexBytes)));
    set32(t0, 0x70003e00u);
    set32(t1, t1.w() + t0.w());
L_4b2910:
    {
        const bool c = t0.lo == t1.lo;
        at.lo = lbu_(t0.w() + 0x0);
        if (c) goto L_4b2a90;
    }
    set32(t0, t0.w() + 0x1);
    set32(a0, lw_(a3.w() + 0x0));
    set32(a3, a3.w() + 0x4);
    sw_(t2.w() + 0x0, zero.w());
    {
        const bool c = at.lo == zero.lo;
        set32(t2, t2.w() + 0x4);
        if (c) goto L_4b2910;
    }
    v0.lo = at.lo & 0x2;
    set32(v1, a0.w() >> 28);
    set32(a0, a0.w() << 4);
    {
        const bool c = v0.lo == zero.lo;
        set32(a0, a0.w() >> 4);
        if (c) goto L_4b29e0;
    }
    sq(t8.w() + 0x0, t3);
    sq(t8.w() + 0x10, t4);
    sq(t8.w() + 0x20, t5);
    sq(t8.w() + 0x30, t6);
    sq(t8.w() + 0x40, zero);
    set32(at, zero.w() + 0x53);
    sq(t8.w() + 0x50, t7);
    sw_(t8.w() + 0x48, at.w());
    sh_(t8.w() + 0x24, t9.w());
    set32(v0, v1.w() + -0x6);
    {
        const bool c = static_cast<int64_t>(v0.lo) <= 0;
        set32(at, zero.w() + 0x1);
        if (c) goto L_4b2980;
    }
    set32(v0, at.w() << (v0.w() & 31));
    sb_(t8.w() + 0x26, v0.w());
L_4b2980:
    set32(at, at.w() << (v1.w() & 31));
    set32(v0, zero.w() + 0x1);
    sw_(t8.w() + 0x30, at.w());
    set32(v0, v0.w() << (v1.w() & 31));
    sw_(t8.w() + 0x34, at.w());
    set32(v0, v0.w() << (v1.w() & 31));
    at.lo = zero.lo | 0x8000;
    set32(v0, v0.w() >> 4);
    set32(at, at.w() + v0.w());
    sw_(t8.w() + 0x50, at.w());
    set32(at, 0x30000000u);
    sq(t8.w() + 0x60, zero);
    set32(at, at.w() + v0.w());
    sw_(t8.w() + 0x64, a0.w());
    sw_(t8.w() + 0x60, at.w());
    set32(at, 0x50000000u);
    set32(at, at.w() + v0.w());
    set32(v0, v0.w() >> 4);
    sh_(t2.w() + -0x4, t9.w());
    set32(t9, t9.w() + v0.w());
    sw_(t8.w() + 0x6c, at.w());
    set32(v0, t9.w() + -0x3ffb);
    {
        const bool c = static_cast<int64_t>(v0.lo) > 0;
        set32(t8, t8.w() + 0x70);
        if (c) goto L_4b2a88;
    }
L_4b29e0:
    sq(t8.w() + 0x0, t3);
    sq(t8.w() + 0x10, t4);
    sq(t8.w() + 0x20, t5);
    sq(t8.w() + 0x30, t6);
    sq(t8.w() + 0x40, zero);
    set32(at, zero.w() + 0x53);
    sq(t8.w() + 0x50, t7);
    set32(v1, v1.w() + -0x1);
    sw_(t8.w() + 0x48, at.w());
    sh_(t8.w() + 0x24, t9.w());
    set32(v0, v1.w() + -0x6);
    {
        const bool c = static_cast<int64_t>(v0.lo) <= 0;
        set32(at, zero.w() + 0x1);
        if (c) goto L_4b2a20;
    }
    set32(v0, at.w() << (v0.w() & 31));
    sb_(t8.w() + 0x26, v0.w());
L_4b2a20:
    set32(at, at.w() << (v1.w() & 31));
    set32(v0, zero.w() + 0x1);
    sw_(t8.w() + 0x30, at.w());
    set32(v0, v0.w() << (v1.w() & 31));
    sw_(t8.w() + 0x34, at.w());
    set32(v0, v0.w() << (v1.w() & 31));
    set32(at, v0.w() << 2);
    set32(v0, v0.w() >> 4);
    set32(a0, a0.w() + at.w());
    at.lo = zero.lo | 0x8000;
    set32(at, at.w() + v0.w());
    sw_(t8.w() + 0x50, at.w());
    set32(at, 0x30000000u);
    sq(t8.w() + 0x60, zero);
    set32(at, at.w() + v0.w());
    sw_(t8.w() + 0x64, a0.w());
    sw_(t8.w() + 0x60, at.w());
    set32(at, 0x50000000u);
    set32(at, at.w() + v0.w());
    set32(v0, v0.w() >> 4);
    sh_(t2.w() + -0x2, t9.w());
    set32(t9, t9.w() + v0.w());
    sw_(t8.w() + 0x6c, at.w());
    set32(v0, t9.w() + -0x3ffb);
    {
        const bool c = static_cast<int64_t>(v0.lo) <= 0;
        set32(t8, t8.w() + 0x70);
        if (c) goto L_4b2910;
    }
L_4b2a88:
    set32(t8, t8.w() + -0x70);
L_4b2a90:
    sw_(LV(tie_rec::kCursor), t8.w());
    set32(v0, t9.w() << 8);
    g_xr[4] = a0; g_xr[5] = a1; g_xr[7] = a3; g_xr[8] = t0; g_xr[9] = t1; g_xr[10] = t2; g_xr[11] = t3; return TrRet{v0.lo, fr[0]};
}

}  // namespace rac3::world_hand
