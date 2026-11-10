// See moby_skin_shadow.h. Level 1's 0x3f6ff0 from 0x3f7d48 (the wait for the last part's fromSPR, the shadow mesh's test) and
// 0x3f8048..0x3f83a4 (the shadow mesh), the generated code's statements as they are (tools/codegen's form of the routine's
// instructions, the delay slots in place), the registers the tail reads before writing given as the routine leaves them:
// a2 the scratchpad's base, t6 the DMAC's 0x10010000, t5 0x0e000e00 (set at the routine's start, never changed after).
#include <game/ovl/moby_skin_shadow.h>

#include <game/lib/ee_regs.h>
#include <runtime/vu/vu0.h>

namespace rac3 {

using namespace eer;

// orig: 0x003f7d48
uint32_t moby_skin_shadow_tail() {
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s8, t8, t9, gp, sp, ra;
    set32(a2, 0x70000000u);
    set32(t6, 0x10010000u);
    set32(t5, 0xe000e00u);
L_3f7d48:
    set32(t1, lw_(t6.w() + -0x3000));
    set32(a0, lw_(a2.w() + 0x1fd8));
    set32(at, 0x70000000u);
    t1.lo = t1.lo & 0x100;
    ra = lq(0x70001ff0u);
    if (t1.lo != zero.lo) goto L_3f7d48;
    {
        const bool c = a0.lo != zero.lo;
        set32(v0, lw_(a2.w() + 0x1fd4));
        if (!c) return static_cast<uint32_t>(v0.lo);  // (no shadow mesh: the record after the parts)
    }
    // L_3f8048:
    set32(t9, 0x10010000u);
    set32(v1, a0.w() >> 16);
    sw_(0x1000d410u, v0.w());
    set32(t8, 0x70000000u);
    sw_(0x1000d420u, v1.w());
    set32(t7, 0x70001c00u);
    sw_(0x1000d480u, t7.w());
    set32(v1, v1.w() << 4);
    set32(t7, t7.w() + v1.w());
    set32(gp, v0.w() + v1.w());
    set32(t7, t7.w() + -0x8);
    set32(s0, 0x70002000u);
    sd_(t7.w() + 0x0, t7.lo);
    set32(at, zero.w() + 0x100);
    sw_(0x1000d400u, at.w());
    sp.lo = a0.lo & 0xffff;
    set32(s8, 0x70001c40u);
    set32(t4, zero.w() + 0x707);
    set32(at, 0x3e800000u);
    set32(v1, 0x47800000u);
    cop2_k<0x48a10800u>(at);
    set32(v0, 0x47800070u);
    cop2_k<0x48a21000u>(v0);
    set32(v1, 0x47800080u);
    cop2_k<0x48a31800u>(v1);
    cop2_k<0x4bc1e718u>(at);
    cop2_k<0x4bc1ef58u>(at);
    cop2_k<0x4bc1f798u>(at);
    cop2_k<0x4a3f1b3du>(ra);
    cop2_k<0x4bc207c0u>(v0);
L_3f80c0:
    at.lo = ld_(t7.w() + 0x0);
    if (at.lo != zero.lo) goto L_3f80c0;
    set32(at, lw_(s8.w() + 0x0));
    sw_(t9.w() + -0x2b80, s0.w());
    v0.lo = at.lo & 0xff;
    set32(at, at.w() >> 8);
    sw_(t9.w() + -0x2be0, v0.w());
    set32(at, at.w() << 4);
    sw_(t9.w() + -0x2bf0, at.w());
    set32(v0, v0.w() << 4);
    set32(s1, s0.w() + v0.w());
    set32(s1, s1.w() + -0x10);
    set32(at, zero.w() + 0x100);
    sd_(s1.w() + 0x0, zero.lo);
    sw_(t9.w() + -0x2c00, at.w());
    s0.lo = s0.lo ^ 0x800;
    lqc2_(22, t8.w() + 0x1c00);
    lqc2_(23, t8.w() + 0x1c10);
    lqc2_(24, t8.w() + 0x1c20);
    t5 = pextlw(t5, t5);
L_3f8128:
    {
        const bool c = s1.lo == zero.lo;
        s0.lo = s0.lo ^ 0x800;
        if (c) goto L_3f83a0;
    }
L_3f8130:
    a0.lo = ld_(s1.w() + 0x0);
    set32(t9, 0x10010000u);
    set32(at, lw_(s8.w() + 0x8));
    v1.lo = s0.lo ^ 0x800;
    {
        const bool c = a0.lo == zero.lo;
        set32(t7, lw_(s8.w() + 0x4));
        if (c) goto L_3f8130;
    }
    {
        const bool c = at.lo == zero.lo;
        set32(s1, zero.w() + 0x0);
        if (c) goto L_3f8188;
    }
    v0.lo = at.lo & 0xff;
    set32(at, at.w() >> 8);
    sw_(0x1000d480u, v1.w());
    set32(at, at.w() << 4);
    sw_(0x1000d420u, v0.w());
    set32(v0, v0.w() << 4);
    sw_(0x1000d410u, at.w());
    set32(s1, v1.w() + v0.w());
    set32(s1, s1.w() + -0x10);
    sd_(s1.w() + 0x0, zero.lo);
    set32(at, zero.w() + 0x100);
    sw_(0x1000d400u, at.w());
L_3f8188:
    set32(at, s0.w() + 0x10);
    set32(t9, lw_(s0.w() + 0x0));
    set32(v1, t8.w() + 0x3000);
    set32(a0, lw_(s0.w() + 0x4));
    set32(a1, lw_(s0.w() + 0x8));
    set32(a3, t9.w() << 4);
    set32(t6, lw_(s0.w() + 0xc));
    set32(a3, a3.w() + at.w());
    set32(a0, a0.w() + v1.w());
    set32(a1, a1.w() + v1.w());
    set32(a2, t6.w() + v1.w());
    sq(a0.w() + -0x10, zero);
    sq(a1.w() + -0x10, zero);
    set32(t6, t6.w() >> 4);
    sq(a2.w() + -0x10, zero);
    set32(v0, zero.w() + -0x1);
    sq(a3.w() + 0x0, zero);
    set32(s8, s8.w() + 0x8);
L_3f81d0:
    a3.lo = lhu_(at.w() + 0x6);
    set32(v0, v0.w() + 0x1);
    a2.lo = ld_(at.w() + 0x0);
    t0 = pextlb(t4, a3);
    t1.lo = lbu_(at.w() + 0xb);
    t0 = pextlh(t5, t0);
    set32(t2, lw_(at.w() + 0x8));
    t0 = psllw(t0, 3);
    set32(t3, lw_(at.w() + 0xc));
    a3.lo = ld_(t0.w() + 0x0);
    a2 = pextlh(a2, zero);
    t0.lo = t0.lo >> 32;
    set32(t1, t1.w() + -0x2);
    t0.lo = ld_(t0.w() + 0x0);
    a2 = psraw(a2, 16);
    t2 = pextlb(zero, t2);
    cop2_k<0x48a00000u>(zero);
    cop2_k<0x48a63800u>(a2);
    a3 = pcpyld(t0, a3);
    {
        const bool c = neg(t1);
        cop2_k<0x48a74000u>(a3);
        if (c) goto L_3f8290;
    }
    t3 = pextlb(zero, t3);
    t2 = psllw(t2, 3);
    t3 = pextlh(zero, t3);
    t2 = pextlh(t5, t2);
    t3 = psllw(t3, 4);
    cop2_k<0x48a00000u>(zero);
    t2 = psllw(t2, 3);
    cop2_k<0x48ab4800u>(t3);
    lqc2_(10, t2.w() + 0x0);
    lqc2_(11, t2.w() + 0x10);
    lqc2_(12, t2.w() + 0x20);
    set32(t3, zero.w() + 0x121);
    lqc2_(13, t2.w() + 0x30);
    t2.lo = t2.lo >> 32;
    lqc2_(14, t2.w() + 0x0);
    lqc2_(15, t2.w() + 0x10);
    lqc2_(16, t2.w() + 0x20);
    lqc2_(17, t2.w() + 0x30);
    {
        const bool c = t1.lo == zero.lo;
        t2 = pcpyud(t2, zero);
        if (c) goto L_3f82b8;
    }
    lqc2_(18, t2.w() + 0x0);
    lqc2_(19, t2.w() + 0x10);
    lqc2_(20, t2.w() + 0x20);
    set32(t3, zero.w() + 0x111);
    lqc2_(21, t2.w() + 0x30);
    goto L_3f82b8;
L_3f8290:
    t2.lo = t2.lo & 0xff;
    set32(t3, 0x70000000u);
    set32(t2, t2.w() << 6);
    t2.lo = t2.lo | t3.lo;
    lqc2_(10, t2.w() + 0x0);
    lqc2_(11, t2.w() + 0x10);
    lqc2_(12, t2.w() + 0x20);
    lqc2_(13, t2.w() + 0x30);
    set32(t3, zero.w() + 0x12d);
L_3f82b8:
    cop2_k<0x48cbd800u>(t3);
    cop2_k<0x48260801u>(a2);
    cop2_k<0x48271000u>(a3);
    set32(at, at.w() + 0x10);
    cop2_k<0x48281800u>(t0);
    a2 = ppach(zero, a2);
    {
        const bool c = v0.lo == zero.lo;
        vcallms_(vu0::global().cmsar0);
        if (c) goto L_3f8378;
    }
    sh_(a0.w() + 0x0, a2.w());
    a2.lo = a2.lo >> 16;
    sh_(a0.w() + 0x2, a2.w());
    a2.lo = a2.lo >> 16;
    sh_(a0.w() + 0x4, a2.w());
    set32(a0, a0.w() + 0x6);
    a3 = ppach(zero, a3);
    cop2_k<0x48a00000u>(zero);
    a3 = ppacb(zero, a3);
    cop2_k<0x48a00000u>(zero);
    sw_(a1.w() + 0x0, a3.w());
    t0 = psraw(t0, 1);
    t0 = ppach(zero, t0);
    sb_(a1.w() + 0x3, sp.w());
    sw_(v1.w() + 0x0, t0.w());
    set32(v1, v1.w() + 0x4);
    {
        const bool c = v0.lo != t9.lo;
        set32(a1, a1.w() + 0x4);
        if (c) goto L_3f81d0;
    }
    set32(t9, 0x10010000u);
    sw_(0x1000d020u, t6.w());
    sw_(0x1000d010u, t7.w());
    set32(at, zero.w() + 0x3000);
    sw_(0x1000d080u, at.w());
    set32(at, zero.w() + 0x100);
    sw_(0x1000d000u, at.w());
L_3f8348:
    set32(at, lw_(t9.w() + -0x3000));
    at.lo = at.lo & 0x100;
    {
        const bool c = at.lo == zero.lo;
        set32(at, zero.w() + 0x10);
        if (c) goto L_3f8128;
    }
L_3f8358:
    set32(at, at.w() + -0x1);
    if (at.lo != zero.lo) goto L_3f8358;
    goto L_3f8348;
L_3f8378:
    goto L_3f81d0;
L_3f83a0:
    set32(v0, gp.w() + 0x0);
    return static_cast<uint32_t>(v0.lo);
}

}  // namespace rac3
