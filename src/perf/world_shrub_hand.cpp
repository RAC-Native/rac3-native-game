// The shrub pass 0x4a2198 and its cull 0x4a2200 ported by hand (M29a, docs/performance.md "M29a"; see world_cull.h). The cull is
// hand-written VU0 code in the game (rac1's world_shrub_cull 0x286f10, native/1.0 src/game/ovl/world_cull_shrub.cpp, whose
// organisation this follows); RAC3's is its own routine and is ported from RAC3's listing: its control flow, the EE's registers as
// 128-bit values as the routine leaves them (the pass hands a3, t0..t9 on, the exchange keeps the others), its memory accesses in
// its order, every VU0 operation in its order (the flags' last operation and sticky bits are VU0's state too: the operations on
// instances later dropped, those writing vf0, are done). The VU0 operations run on a copy of VU0's registers (src/perf/vu0l_ops.h,
// M25's) by their instruction words: the same operation by construction. The scratchpad's transfers (D8 / D9) are done at their
// kick by the DMAC, so the routine's waits on the channels find them done; they touch no VU0 state (the copy stays live across).
//
// What the cull does (level 1's addresses; every one taken through the level's map, LV()). The shrub classes (*(0x1e0e40) of
// them, queued at 0x2384f0; a class record: its flags at +0x14, its instances' bounds at *(+0x18), *(+0x16) of them, its fade data
// at *(+0x1c), its LOD packets (8-byte entries: address, size) at +0x40, *(+0x28) of them) and their instances (the table
// *(0x1e0e50), 0x40 bytes each: a matrix):
//  1. class by class (a class whose flags' bit 0 is set: skipped), the bounds come into the scratchpad (0x1000) 128 at a time and
//     are tested: an instance whose bounds' +0x16 bit 0 is set is skipped; one outside is dropped; one on a frustum plane is
//     queued for clipping (0x3d00); one inside is queued, by its fade (its depth against the class's fade data), on the
//     billboards' list (0x2000: index and fade; nothing drawn now), the opaque list (0x2c00) or the faded list (0x3700, its colour
//     in the packet), and its matrix (swayed when the class asks) rotated into the view is written into the packet. A list entry is
//     the instance's index << 19 | its matrix's offset in the frame packet from the base (t9's upper half). Each class's opaque
//     instances are then chained, LOD packet by LOD packet, 5 instances a group;
//  2. the faded instances, chained the same way, class by class;
//  3. the billboards (a second program): the fully faded ones first (fade bit 0x80), then the others, each a quad of 4 corners
//     facing the camera (or, a class with no size, the instance's own matrix) projected here;
//  4. the instances to clip (a third program): their matrices by the clip matrix, class by class, then chained;
// then the classes' and the three programs' reserved tags made NEXT tags. On the way: the relight list (0x3200, ended by 0xffff),
// the classes' counts (0x3600 billboards, 0x3680 faded, 0x3c80 clipped), their tags (0x3000) and nearest depths (0x3100). The
// packet buffer is the scratchpad's 0x0000, double buffered by 0x800, sent to the frame packet (*(0x1e10e8)) by fromSPR.
//
// Host code: the level-1 addresses below are the level map's names (src/game/level_map.h), no address is declared here.
#include <perf/world_cull.h>

#include <game/common.h>
#include <game/dispatch.h>
#include <game/lib/libkernel.h>
#include <game/level_map.h>
#include <perf/vu0l_ops.h>
#include <perf/vu0s.h>
#include <native/world_check.h>
#include <native/world_draw.h>
#include <perf/world_hand.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac3::world_hand {

// the level-1 addresses taken through the level's map (world_cull.cpp checks the level has every one)
const uint32_t kShrubAddrs[] = {0x001d9f00u, 0x001d9f10u, 0x001d9f20u, 0x001d9f30u, 0x001d9f40u, 0x001d9f50u, 0x001d9f60u, 0x001d9f70u,
                                0x001d9f80u, 0x001d9f90u, 0x001da500u, 0x001da510u, 0x001da520u, 0x001da530u, 0x001da540u, 0x001da550u,
                                0x001da560u, 0x001da570u, 0x001da580u, 0x001da590u, 0x001da980u, 0x001da990u, 0x001df9c8u, 0x001e0e40u,
                                0x001e0e50u, 0x001e0e54u, 0x001e0e58u, 0x001e0e60u, 0x001e10e8u, 0x001e2900u, 0x001e2910u, 0x001e2920u,
                                0x001e2940u, 0x001e2950u, 0x001e2960u, 0x001e2970u, 0x001e2980u, 0x001e2990u, 0x001e29a0u, 0x001e29b0u,
                                0x001e29c0u, 0x001e29d0u, 0x001e29e0u, 0x001e29f0u, 0x001e2a40u, 0x001e7600u, 0x001e76a0u, 0x001e76b0u,
                                0x001e77a0u, 0x001e77e0u, 0x001e77f0u, 0x001e7800u, 0x001e7820u, 0x001e7830u, 0x002384f0u, 0x0023a070u,
                                0x002eed40u, 0x002eed50u, 0x002eed60u, 0x002eed70u, 0x002eed80u, 0x002eed90u, 0x002eeda0u, 0x002eedb0u,
                                0x002eedc0u, 0x002eedd0u, 0x002eede0u, 0x002eedf0u, 0x002eee00u, 0x002eee10u, 0x002eee20u, 0x002eee30u,
                                0x002eee40u, 0x002eee50u, 0x002eee60u, 0x002eeee0u, 0x002efc20u, 0x0040bde0u, 0x004a1f88u, 0x004a21d0u,
                                0x004a21d8u, 0x004a21ecu, 0x004a21f4u, 0x004a2200u, 0x004a2820u, 0x004a36e8u};
const int kShrubAddrCount = sizeof kShrubAddrs / sizeof kShrubAddrs[0];
TrFn g_shrub_callee[2] = {};

namespace {

using eer::neg;
using eer::Q128;
using eer::set32;

vu0l::LState S;  // the copy of VU0's registers while the cull runs (the game's thread only)

// a VF register of the copy from / to memory (LQC2 / SQC2)
[[gnu::always_inline]] inline void LQC(int r, uint32_t a) { vu0l::lqc2(S, r, a); }
[[gnu::always_inline]] inline void SQC(uint32_t a, int r) { vu0l::sqc2(S, a, r); }
// a VU0 operation by its instruction word on the copy (vu0l_ops.h: the generated code's cop2_k<W>, the same operation)
#define V(word, r) vu0l::op<word>(S, r)

constexpr uint32_t SPR = 0x70000000u;
// the scratchpad during the cull (the routine's own layout)
constexpr uint32_t BOUNDS = SPR + 0x1000;      // the instances' bounds (128 of 0x20)
constexpr uint32_t BILLBOARDS = SPR + 0x2000;  // the billboards: (index, fade) halfword pairs, to 0x2c00
constexpr uint32_t OPAQUE = SPR + 0x2c00;      // the class's opaque instances, to 0x3000
constexpr uint32_t CLASS_TAGS = SPR + 0x3000;  // per class: its tag (0x3000), its nearest depth (0x3100)
constexpr uint32_t RELIGHT = SPR + 0x3200;     // the relight list (halfword indices), to 0x35fe
constexpr uint32_t COUNTS_BB = SPR + 0x3600, COUNTS_FADED = SPR + 0x3680, COUNTS_CLIP = SPR + 0x3c80;  // per class (halfwords)
constexpr uint32_t FADED = SPR + 0x3700;       // the faded instances, to 0x3b00
constexpr uint32_t CORNERS = SPR + 0x3800;     // phase 3: the billboard's corners (0x80 bytes)
constexpr uint32_t SINES = SPR + 0x3b00;       // the sway's sine table (0x100 signed bytes)
constexpr uint32_t WIND = SPR + 0x3c00;        // the sway's parameters (2 quadwords) and its clock (+0x20)
constexpr uint32_t CLIP_QUEUE = SPR + 0x3d00;  // the instances to clip (their bounds' RAM addresses), to 0x3f00
constexpr uint32_t TEMPLATES = SPR + 0x3f00;   // the chain's templates (6 quadwords)
constexpr uint32_t CLASSES = SPR + 0x3f60, CLASS_NEXT = SPR + 0x3f64, OPAQUE_END = SPR + 0x3f68, BB_END = SPR + 0x3f6c;
constexpr uint32_t FADED_END = SPR + 0x3f70, CLIP_END = SPR + 0x3f74, BATCH_SRC = SPR + 0x3f78;
constexpr uint32_t TOGGLE_A = SPR + 0x3f7c, TOGGLE_B = SPR + 0x3f80, TOGGLE_C = SPR + 0x3f84;  // the chain's alternating fields
constexpr uint32_t COLOURS = SPR + 0x3f88, RELIGHT_END = SPR + 0x3f8c;
constexpr uint32_t TAG_OPAQUE = SPR + 0x3f90, TAG_BB = SPR + 0x3f94, TAG_CLIP = SPR + 0x3f98;  // the programs' reserved tags
constexpr uint32_t SWAY = SPR + 0x3f9c, RESUME = SPR + 0x3fa0, LOD_LIMIT = SPR + 0x3fa4;
constexpr uint32_t SAVE = SPR + 0x3fa8;        // the s registers, sp, s8, ra (their low halves) while the cull runs
constexpr uint32_t D8 = 0x1000d000u;           // the fromSPR channel's registers (CHCR, MADR +0x10, QWC +0x20, SADR +0x80)

struct Cull {
    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, sp, s8, ra;
    uint32_t resume_records = 0, resume_clipped = 0;  // the level's code addresses the sway returns to (0x4a2820, 0x4a36e8)

    // ---- the packet buffer's flush (the routine's one form, written out at each of its places) ----
    // the channel's wait: its STR bit (the transfers are done at their kick: one read)
    void wait_d8() {
        do {
            set32(v1, LW(a0.w()));
            v1.lo = v1.lo & 0x100;
        } while (v1.lo != zero.lo);
    }
    // fromSPR: `at` bytes from sp - at to the frame packet's s8 - at
    void kick_d8() {
        SW(a0.w() + 0x80, v0.w());
        set32(v0, s8.w() - at.w());
        SW(a0.w() + 0x10, v0.w());
        set32(v0, at.w() >> 4);
        SW(a0.w() + 0x20, v0.w());
        v0.lo = zero.lo | 0x100;
        SW(a0.w() + 0x0, v0.w());
    }
    // the buffer's filled part out, the other half taken
    void flush() {
        at.lo = sp.lo & 0x7ff;
        set32(a0, D8);
        set32(v0, sp.w() - at.w());
        wait_d8();
        kick_d8();
        set32(sp, sp.w() - at.w());
        sp.lo = sp.lo ^ 0x800;
    }
    // (its test: the buffer's half three quarters full)
    bool full() {
        at.lo = sp.lo & 0x600;
        set32(v0, zero.w() + 0x600);
        return at.lo == v0.lo;
    }
    // a fixed part of `n` quadwords from RAM into the packet (the routine's straight loads into v0, v1, a0 .. then stores)
    void copy3(uint32_t q0, uint32_t q1, uint32_t q2) {
        v0 = LQ(q0);
        v1 = LQ(q1);
        a0 = LQ(q2);
        SQ(sp.w() + 0x0, v0);
        SQ(sp.w() + 0x10, v1);
        SQ(sp.w() + 0x20, a0);
        set32(sp, sp.w() + 0x30);
        set32(s8, s8.w() + 0x30);
    }
    void copy4(uint32_t q0, uint32_t q1, uint32_t q2, uint32_t q3) {
        v0 = LQ(q0);
        v1 = LQ(q1);
        a0 = LQ(q2);
        a1 = LQ(q3);
        SQ(sp.w() + 0x0, v0);
        SQ(sp.w() + 0x10, v1);
        SQ(sp.w() + 0x20, a0);
        SQ(sp.w() + 0x30, a1);
        set32(sp, sp.w() + 0x40);
        set32(s8, s8.w() + 0x40);
    }
    void copy5(uint32_t q0, uint32_t q1, uint32_t q2, uint32_t q3, uint32_t q4) {
        v0 = LQ(q0);
        v1 = LQ(q1);
        a0 = LQ(q2);
        a1 = LQ(q3);
        a2 = LQ(q4);
        SQ(sp.w() + 0x0, v0);
        SQ(sp.w() + 0x10, v1);
        SQ(sp.w() + 0x20, a0);
        SQ(sp.w() + 0x30, a1);
        SQ(sp.w() + 0x40, a2);
        set32(sp, sp.w() + 0x50);
        set32(s8, s8.w() + 0x50);
    }
    // a program's start: a REF tag to the microcode at `prog` (its size the halfword there), from `prog` + 0x10
    void program(uint32_t prog) {
        SQ(sp.w() + 0x0, zero);
        set32(at, prog + 0x10);
        set32(v0, LW(prog));
        SW(sp.w() + 0x4, at.w());
        set32(at, 0x30000000u);
        SW(sp.w() + 0x0, at.w());
        set32(s8, s8.w() + 0x10);
        SH(sp.w() + 0x0, v0.w());
        set32(sp, sp.w() + 0x10);
    }
    // an END tag
    void end_tag() {
        SQ(sp.w() + 0x0, zero);
        set32(at, 0x10000000u);
        SW(sp.w() + 0x0, at.w());
        set32(at, 0x13000000u);
        SW(sp.w() + 0x8, at.w());
        set32(sp, sp.w() + 0x10);
        set32(s8, s8.w() + 0x10);
    }
    // the chain's templates t2 .. t7
    void templates() {
        t2 = LQ(TEMPLATES + 0x0);
        t3 = LQ(TEMPLATES + 0x10);
        t4 = LQ(TEMPLATES + 0x20);
        t5 = LQ(TEMPLATES + 0x30);
        t6 = LQ(TEMPLATES + 0x40);
        t7 = LQ(TEMPLATES + 0x50);
    }
    void toggles_in() {
        set32(a3, LW(TOGGLE_A));
        set32(t0, LW(TOGGLE_B));
        set32(t1, LW(TOGGLE_C));
    }
    void toggles_out() {
        SW(TOGGLE_A, a3.w());
        SW(TOGGLE_B, t0.w());
        SW(TOGGLE_C, t1.w());
    }

    void setup();
    void classes();
    void records();
    void sway();
    void chain(bool faded);
    void faded();
    void billboards();
    void clipped();
    void finish();
    void restore();
};

// ---- 0x4a2200: the s registers saved, the scratchpad's tables, the view's registers, the opaque program's start ----
void Cull::setup() {
    set32(at, SPR);
    SD(SAVE + 0x50, ra.lo);
    SD(SAVE + 0x48, s8.lo);
    SD(SAVE + 0x40, sp.lo);
    SD(SAVE + 0x38, s7.lo);
    SD(SAVE + 0x30, s6.lo);
    SD(SAVE + 0x28, s5.lo);
    SD(SAVE + 0x20, s4.lo);
    SD(SAVE + 0x18, s3.lo);
    SD(SAVE + 0x10, s2.lo);
    SD(SAVE + 0x8, s1.lo);
    SD(SAVE + 0x0, s0.lo);
    set32(ra, SPR);
    set32(s3, LW(LV(0x001e0e50u)));
    set32(at, LW(LV(0x001e0e40u)));
    set32(v0, LV(0x002384f0u));
    set32(v1, LW(LV(0x001e0e58u)));
    set32(a0, LW(LV(0x001e0e54u)));
    set32(a1, FADED);
    set32(a2, CLIP_QUEUE);
    set32(a3, BILLBOARDS);
    set32(t0, RELIGHT);
    SW(CLASSES, at.w());
    SW(CLASS_NEXT, v0.w());
    SW(LOD_LIMIT, v1.w());
    SW(COLOURS, a0.w());
    SW(FADED_END, a1.w());
    SW(CLIP_END, a2.w());
    SW(BB_END, a3.w());
    SW(RELIGHT_END, t0.w());
    set32(s3, s3.w() + -0x40);
    set32(t9, zero.w() + 0x0);
    // (0x4a2298) the sway's sines
    set32(v0, SINES);
    set32(at, LV(0x002efc20u));
    set32(v1, WIND);
    do {
        a0 = LQ(at.w() + 0x0);
        a1 = LQ(at.w() + 0x10);
        SQ(v0.w() + 0x0, a0);
        set32(at, at.w() + 0x20);
        SQ(v0.w() + 0x10, a1);
        set32(v0, v0.w() + 0x20);
    } while (v0.lo != v1.lo);
    // the wind's two quadwords and its clock; the sway's return into the records' loop; the chain's alternating fields
    set32(at, LV(0x001da980u));
    v0 = LQ(LV(0x001da980u));
    v1 = LQ(LV(0x001da990u));
    SQ(ra.w() + 0x3c00, v0);
    SQ(ra.w() + 0x3c10, v1);
    set32(v0, LW(LV(0x001df9c8u)));
    SW(ra.w() + 0x3c20, v0.w());
    set32(v0, resume_records);
    SW(ra.w() + 0x3fa0, v0.w());
    set32(at, zero.w() + 0x2);
    set32(v0, zero.w() + 0xee);
    set32(v1, zero.w() + 0x11);
    SW(ra.w() + 0x3f7c, at.w());
    SW(ra.w() + 0x3f80, v0.w());
    SW(ra.w() + 0x3f84, v1.w());
    set32(s8, LW(LV(0x001e10e8u)));
    set32(sp, ra.w() + 0x0);
    // (0x4a2310) the bounds' area cleared
    set32(at, ra.w() + 0x1000);
    set32(v0, ra.w() + 0x2000);
    for (;;) {
        SQ(at.w() + 0x0, zero);
        SQ(at.w() + 0x10, zero);
        v1.lo = at.lo + zero.lo;
        SQ(at.w() + 0x20, zero);
        set32(at, at.w() + 0x40);
        const bool c = at.lo != v0.lo;
        SQ(v1.w() + 0x30, zero);
        if (!c) break;
    }
    // the view: the camera (vf24, w = 1024), its rotation's rows (vf25..27), the view matrix (vf28..31); the frustum's (vf18..23)
    set32(v0, 0x44800000u);
    set32(at, LV(0x001e2900u));
    V(0x48a20800u, v0);  // QMTC2 vf1, v0
    LQC(24, LV(0x001e2a40u));
    LQC(25, LV(0x001e2900u));
    LQC(26, LV(0x001e2910u));
    LQC(27, LV(0x001e2920u));
    LQC(28, LV(0x001e2980u));
    LQC(29, LV(0x001e2990u));
    LQC(30, LV(0x001e29a0u));
    LQC(31, LV(0x001e29b0u));
    V(0x4a210618u, at);  // VMULx.w vf24, vf0, vf1x
    set32(at, LV(0x001e7600u));
    LQC(18, LV(0x001e7830u));
    LQC(19, LV(0x001e76a0u));
    LQC(20, LV(0x001e76b0u));
    LQC(21, LV(0x001e77e0u));
    LQC(22, LV(0x001e77f0u));
    LQC(23, LV(0x001e7800u));
    set32(at, 0x3a800000u);
    V(0x48a10800u, at);  // QMTC2 vf1, at
    V(0x4b819cd8u, at);  // VMULx.xy vf19, vf19, vf1x
    V(0x4b81bdd8u, at);  // VMULx.xy vf23, vf23, vf1x
    // the chain's templates
    at = LQ(LV(0x001da500u));
    v0 = LQ(LV(0x001da510u));
    v1 = LQ(LV(0x001da520u));
    a0 = LQ(LV(0x001da530u));
    a1 = LQ(LV(0x001da540u));
    a2 = LQ(LV(0x001da550u));
    SQ(ra.w() + 0x3f00, at);
    SQ(ra.w() + 0x3f10, v0);
    SQ(ra.w() + 0x3f20, v1);
    SQ(ra.w() + 0x3f30, a0);
    SQ(ra.w() + 0x3f40, a1);
    SQ(ra.w() + 0x3f50, a2);
    // the opaque program (0x101850) and its setup, its reserved tag, its first part
    program(0x00101850u);
    set32(at, LV(0x002eed40u));
    copy5(LV(0x002eed40u), LV(0x002eed50u), LV(0x002eed60u), LV(0x002eed70u), LV(0x002eed80u));
    SW(ra.w() + 0x3f90, s8.w());
    set32(s8, s8.w() + 0x10);
    SQ(sp.w() + 0x0, zero);
    set32(sp, sp.w() + 0x10);
    set32(at, LV(0x001d9f00u));
    copy4(LV(0x001d9f00u), LV(0x001d9f10u), LV(0x001d9f20u), LV(0x001d9f30u));
    t9 = eer::pcpyld(s8, t9);  // (the base of the list entries' packet offsets, in t9's upper half)
    V(0x48a00000u, zero);      // QMTC2 vf0, zero
}

// ---- 0x4a2930: the sway (the matrix vf1..vf3 sheared by two sines of the wind's clock and the instance's address a3, within the
// wind's reach; `at` the class's sway: bit 1 the stronger one); then 0x4a2aa0: a3 = the scratchpad's return word ----
void Cull::sway() {
    a2.lo = ra.lo | 0x3c00;
    LQC(9, a2.w() + 0x10);
    LQC(8, a2.w() + 0x0);
    set32(a1, LW(a2.w() + 0x20));
    set32(at, at.w() >> 1);
    V(0x4b0002c3u, zero);  // VADDw.x vf11, vf0, vf0w
    V(0x4bc4232au, a0);    // VMUL.xyz vf12, vf4, vf4
    a2.lo = ra.lo | 0x3b00;
    V(0x4b0c603du, t4);    // VADDAy.x ACC, vf12, vf12y
    V(0x4b0c5b0au, t4);    // VMADDz.x vf12, vf11, vf12z
    V(0x4a8c4804u, t4);    // VSUBx.y vf0, vf9, vf12x (the reach's test: its MAC flag)
    V(0x4a0002ffu, zero);  // VNOP
    V(0x4a0002ffu, zero);  // VNOP
    V(0x4a0002ffu, zero);  // VNOP
    V(0x4a0002ffu, zero);  // VNOP
    V(0x48448800u, a0);    // CFC2 a0, vi17 (the MAC flag)
    V(0x4b09631au, t1);    // VMULz.x vf12, vf12, vf9z
    a0.lo = a0.lo & 0x40;
    {
        const bool c = a0.lo != zero.lo;
        V(0x4a2c0304u, t4);  // VSUBx.w vf12, vf0, vf12x
        if (c) {             // beyond the reach
            set32(a3, LW(ra.w() + 0x3fa0));
            return;
        }
    }
    V(0x4be00158u, zero);  // VMULx.xyzw vf5, vf0, vf0x
    set32(v0, a3.w() << 6);
    V(0x4be00198u, zero);  // VMULx.xyzw vf6, vf0, vf0x
    set32(a0, a3.w() << 1);
    V(0x4be7033du, a3);    // VMR32.xyzw vf7, vf0
    set32(v0, v0.w() + a0.w());
    V(0x4b002943u, zero);  // VADDw.x vf5, vf5, vf0w
    set32(v0, v0.w() + a3.w());
    V(0x4a803183u, zero);  // VADDw.y vf6, vf6, vf0w
    set32(v1, a3.w() << 7);
    set32(a0, a3.w() << 2);
    set32(v1, v1.w() - a0.w());
    set32(v1, v1.w() - a3.w());
    set32(v0, v0.w() + a1.w());
    {
        const bool c = at.lo == zero.lo;
        set32(v1, v1.w() + a1.w());
        if (!c) set32(v1, v1.w() + a1.w());
    }
    // (0x4a29c8) the four sines
    a0.lo = v0.lo & 0xff;
    set32(a0, a0.w() + a2.w());
    set32(a0, lb(a0.w()));
    set32(a0, a0.w() << 5);
    V(0x48a45000u, a0);  // QMTC2 vf10, a0
    V(0x4bea513eu, t2);  // VITOF12.xyzw vf10, vf10
    set32(a0, v0.w() >> 1);
    a0.lo = a0.lo & 0xff;
    set32(a0, a0.w() + a2.w());
    set32(a0, lb(a0.w()));
    set32(a0, a0.w() << 5);
    V(0x48a45800u, a0);  // QMTC2 vf11, a0
    V(0x4beb593eu, t3);  // VITOF12.xyzw vf11, vf11
    V(0x4b0b536au, t3);  // VMUL.x vf13, vf10, vf11
    set32(a0, v1.w() + 0x40);
    V(0x4a290344u, t1);  // VSUBx.w vf13, vf0, vf9x
    a0.lo = a0.lo & 0xff;
    V(0x4b096b58u, t1);  // VMULx.x vf13, vf13, vf9x
    set32(a0, a0.w() + a2.w());
    V(0x4b0d6b43u, t5);  // VADDw.x vf13, vf13, vf13w
    set32(a0, lb(a0.w()));
    set32(a0, a0.w() << 5);
    V(0x48a45000u, a0);  // QMTC2 vf10, a0
    V(0x4bea513eu, t2);  // VITOF12.xyzw vf10, vf10
    set32(a0, v1.w() >> 1);
    a0.lo = a0.lo & 0xff;
    set32(a0, a0.w() + a2.w());
    set32(a0, lb(a0.w()));
    set32(a0, a0.w() << 5);
    V(0x48a45800u, a0);  // QMTC2 vf11, a0
    V(0x4beb593eu, t3);  // VITOF12.xyzw vf11, vf11
    V(0x4b086b58u, t0);  // VMULx.x vf13, vf13, vf8x
    V(0x4b0851bdu, t0);  // VMULAy.x ACC, vf10, vf8y
    V(0x4b086a8au, t0);  // VMADDz.x vf10, vf13, vf8z
    V(0x4b0c529bu, t4);  // VMULw.x vf10, vf10, vf12w
    V(0x4b0859bdu, t0);  // VMULAy.x ACC, vf11, vf8y
    V(0x4b086acbu, t0);  // VMADDw.x vf11, vf13, vf8w
    {
        const bool c = at.lo != zero.lo;
        V(0x4b0c5adbu, t4);  // VMULw.x vf11, vf11, vf12w
        if (!c) {
            V(0x4b09529bu, t1);  // VMULw.x vf10, vf10, vf9w
            V(0x4b095adbu, t1);  // VMULw.x vf11, vf11, vf9w
        }
    }
    // (0x4a2a70) the shear's matrix vf5..vf7, the rows by it
    V(0x4b0a01c0u, t2);  // VADDx.x vf7, vf0, vf10x
    V(0x4a8b01c0u, t3);  // VADDx.y vf7, vf0, vf11x
    V(0x4bc129bcu, at);  // VMULAx.xyz ACC, vf5, vf1x
    V(0x4bc130bdu, at);  // VMADDAy.xyz ACC, vf6, vf1y
    V(0x4bc1384au, at);  // VMADDz.xyz vf1, vf7, vf1z
    V(0x4bc229bcu, v0);  // VMULAx.xyz ACC, vf5, vf2x
    V(0x4bc230bdu, v0);  // VMADDAy.xyz ACC, vf6, vf2y
    V(0x4bc2388au, v0);  // VMADDz.xyz vf2, vf7, vf2z
    V(0x4bc329bcu, v1);  // VMULAx.xyz ACC, vf5, vf3x
    V(0x4bc330bdu, v1);  // VMADDAy.xyz ACC, vf6, vf3y
    V(0x4bc338cau, v1);  // VMADDz.xyz vf3, vf7, vf3z
    set32(a3, LW(ra.w() + 0x3fa0));
}

// ---- 0x4a2538: a batch of bounds (s4 .. s5 on the scratchpad, s3 the instance's matrix) tested, queued, drawn ----
// The hot loop: the registers it uses on locals (the EE's in Q128 locals, VU0's on SIMD locals, src/perf/vu0s.h: each FMAC
// operation as vu0l_ops.h's fmac, its flags kept and merged into the copy at the loop's end and before the sway, which runs on
// the copy); the same statements in the same order.
void Cull::records() {
    using v::X;
    using v::XY;
    using v::XYZ;
    using v::XYZW;
    using v::Y;
    using v::Z;
    using v::B;
    // the EE's registers the loop uses (ra: the scratchpad's base, SPR)
    Q128 at = this->at, v0 = this->v0, v1 = this->v1, a0 = this->a0, a1 = this->a1, a2 = this->a2, a3 = this->a3, t2 = this->t2, s0 = this->s0,
         s1 = this->s1, s2 = this->s2, s3 = this->s3, s4 = this->s4, sp = this->sp, s8 = this->s8;
    const Q128 t6 = this->t6, t7 = this->t7, t9 = this->t9, s5 = this->s5, zero{};
    // VU0's
    v::Fl f;
    const I4 k0 = v::ld(S, 0);
    I4 r1 = v::ld(S, 1), r2 = v::ld(S, 2), r3 = v::ld(S, 3), r4 = v::ld(S, 4), r5 = v::ld(S, 5), r6 = v::ld(S, 6), r7 = v::ld(S, 7), r8 = v::ld(S, 8),
       r9 = v::ld(S, 9), r17 = v::ld(S, 17), r19 = v::ld(S, 19), acc = vun::ld4(S.acc);
    const I4 r20 = v::ld(S, 20), r21 = v::ld(S, 21), r22 = v::ld(S, 22), r23 = v::ld(S, 23), r24 = v::ld(S, 24), r25 = v::ld(S, 25), r26 = v::ld(S, 26),
             r27 = v::ld(S, 27), r28 = v::ld(S, 28), r29 = v::ld(S, 29), r30 = v::ld(S, 30), r31 = v::ld(S, 31);
    // (the registers the loop does not write, as VU0 reads them: clamped once)
    const I4 C20 = v::C(r20), C21 = v::C(r21), C22 = v::C(r22), C23 = v::C(r23), C24 = v::C(r24), C25 = v::C(r25), C26 = v::C(r26), C27 = v::C(r27),
             C28 = v::C(r28), C29 = v::C(r29), C30 = v::C(r30), C31 = v::C(r31), B24w = BC<v::w>(r24), B22z = BC<v::z>(r22), B0x = BC<v::x>(k0),
             B0w = BC<v::w>(k0);
    // the locals back (the loop's end, the sway)
    auto out = [&]() __attribute__((always_inline)) {
        this->at = at;
        this->v0 = v0;
        this->v1 = v1;
        this->a0 = a0;
        this->a1 = a1;
        this->a2 = a2;
        this->a3 = a3;
        this->t2 = t2;
        this->s0 = s0;
        this->s1 = s1;
        this->s2 = s2;
        this->s3 = s3;
        this->s4 = s4;
        this->sp = sp;
        this->s8 = s8;
        v::st(S, 1, r1);
        v::st(S, 2, r2);
        v::st(S, 3, r3);
        v::st(S, 4, r4);
        v::st(S, 5, r5);
        v::st(S, 6, r6);
        v::st(S, 7, r7);
        v::st(S, 8, r8);
        v::st(S, 9, r9);
        v::st(S, 17, r17);
        v::st(S, 19, r19);
        vun::st4(S.acc, acc);
        f.into(S);
    };
    // the packet buffer's flush (Cull::flush on the locals)
    auto flush_l = [&]() __attribute__((always_inline)) {
        at.lo = sp.lo & 0x7ff;
        set32(a0, D8);
        set32(v0, sp.w() - at.w());
        do {
            set32(v1, LW(a0.w()));
            v1.lo = v1.lo & 0x100;
        } while (v1.lo != zero.lo);
        SW(a0.w() + 0x80, v0.w());
        set32(v0, s8.w() - at.w());
        SW(a0.w() + 0x10, v0.w());
        set32(v0, at.w() >> 4);
        SW(a0.w() + 0x20, v0.w());
        v0.lo = zero.lo | 0x100;
        SW(a0.w() + 0x0, v0.w());
        set32(sp, sp.w() - at.w());
        sp.lo = sp.lo ^ 0x800;
    };
    for (;;) {
        set32(v0, LW(s4.w() + 0x30));
        set32(s4, s4.w() + 0x20);
        {
            const bool c = s4.lo == s5.lo;
            r1 = lqv(s4.w() + 0x0);  // LQC2 vf1
            if (c) break;
        }
        v0 = eer::pminw(v0, t7);  // (the LOD: at most the limit)
        v1.lo = LBU(s4.w() + 0x16);
        subK<XYZ>(f, r2, v::C(r1), C24);      // VSUB.xyz vf2, vf1, vf24
        addK<X>(f, r3, k0, BC<v::w>(r1));     // VADDw.x vf3, vf0, vf1w
        v0.lo = v0.lo << 32;
        r4 = v::from_gpr(v0);  // QMTC2 vf4, v0
        {
            const bool c = v0.lo == zero.lo;
            subK<Y>(f, r3, k0, BC<v::w>(r1));  // VSUBw.y vf3, vf0, vf1w
            if (c) {  // (0x4a2918: the record not arrived - the transfer's wait: the same record again)
                set32(s4, s4.w() + -0x20);
                continue;
            }
        }
        mulK<XYZ>(f, acc, C25, BC<v::x>(r2));        // VMULAx.xyz ACC, vf25, vf2x
        maddK<XYZ>(f, acc, acc, C26, BC<v::y>(r2));  // VMADDAy.xyz ACC, vf26, vf2y
        set32(s3, s3.w() + 0x40);
        maddK<XYZ>(f, r2, acc, C27, BC<v::z>(r2));  // VMADDz.xyz vf2, vf27, vf2z
        SW(s4.w() + 0x10, zero.w());
        subK<Y>(f, r19, v::C(r4), BC<v::w>(r1));  // VSUBw.y vf19, vf4, vf1w
        mulK<XY>(f, r8, C22, BC<v::w>(r1));       // VMULw.xy vf8, vf22, vf1w
        v1.lo = v1.lo & 0x1;
        if (v1.lo != zero.lo) continue;  // (the instance skipped)
        addK<XY>(f, r1, v::C(r3), BC<v::z>(r2));  // VADDz.xy vf1, vf3, vf2z
        mulK<XY>(f, r5, C20, BC<v::z>(r2));       // VMULz.xy vf5, vf20, vf2z
        r2 = v::put<XY>(r2, vabs(r2));             // VABS.xy vf2, vf2
        mulK<XY>(f, r7, v::C(r8), B22z);           // VMULz.xy vf7, vf8, vf22z
        v::sub<XY>(f, r3, r19, r1);                // VSUB.xy vf3, vf19, vf1
        mulK<XY>(f, r9, v::C(r5), C21);            // VMUL.xy vf9, vf5, vf21
        v::sub<XY>(f, r6, r2, r8);                 // VSUB.xy vf6, vf2, vf8
        v::add<XY>(f, r8, r2, r7);                 // VADD.xy vf8, vf2, vf7
        subK<XY>(f, r4, v::C(r1), C23);            // VSUB.xy vf4, vf1, vf23
        r1 = v::put<Z>(r1, vu0l::maxmin<true>(k0, r2));  // VMAX.z vf1, vf0, vf2
        at = v::to_gpr(r3);                     // QMFC2 at, vf3
        v::sub<XY>(f, r7, r5, r6);              // VSUB.xy vf7, vf5, vf6
        set32(a1, 0x40000000u);
        v::sub<XY>(f, r8, r9, r8);  // VSUB.xy vf8, vf9, vf8
        v0.lo = at.lo << 32;
        {
            const bool c = neg(at);
            a0 = v::to_gpr(r4);  // QMFC2 a0, vf4
            if (c) continue;     // beyond its LOD's distance
        }
        {
            const bool c = !neg(v0);
            r1 = v::put<XY>(r1, mr32(r1));  // VMR32.xy vf1, vf1
            if (c) continue;                // behind the camera
        }
        r3 = v::put<XY>(r3, ftoi12(r3));  // VFTOI12.xy vf3, vf3
        t2.lo = LHU(s4.w() + 0x18);
        v0 = v::to_gpr(r7);  // QMFC2 v0, vf7
        a1.lo = a1.lo + a1.lo;
        v1 = v::to_gpr(r8);  // QMFC2 v1, vf8
        a0.lo = a0.lo ^ a1.lo;
        {
            const bool c = neg(v0);
            v0.lo = v0.lo << 32;
            if (c) continue;  // beside the view
        }
        {
            const bool c = neg(v0);
            v1.lo = v1.lo | a0.lo;
            if (c) continue;
        }
        mulK<X>(f, r2, v::C(r1), B24w);  // VMULw.x vf2, vf1, vf24w
        r4 = lqv(s3.w() + 0x30);               // LQC2 vf4
        at.lo = LBU(s4.w() + 0x1b);
        v0.lo = LHU(s4.w() + 0x1e);
        // with lights: on the relight list
        bool relit;
        {
            const bool c = at.lo != zero.lo;
            at.lo = zero.lo | 0xffff;
            relit = c || at.lo != v0.lo;
        }
        if (relit) {  // (0x4a2668)
            set32(at, LW(RELIGHT_END));
            set32(v0, SPR + 0x35fe);
            if (at.lo != v0.lo) {
                SH(at.w() + 0x0, t2.w());
                set32(at, at.w() + 0x2);
                SW(RELIGHT_END, at.w());
            }
        }
        // (0x4a2688) on a frustum plane: queued for clipping
        bool clip;
        {
            const bool c = neg(v1);
            v1.lo = v1.lo << 32;
            clip = c;
        }
        if (!clip) {
            const bool c = neg(v1);
            r5 = v::put<Y>(r5, ftoi12(r1));  // VFTOI12.y vf5, vf1
            clip = c;
        }
        if (clip) {  // (0x4a28e0)
            set32(at, LW(CLIP_END));
            set32(v0, TEMPLATES);
            r17 = v::put<X>(r17, vu0l::maxmin<false>(r2, r17));  // VMINI.x vf17, vf2, vf17
            {
                const bool c = at.lo == v0.lo;
                set32(v1, LW(BATCH_SRC));
                if (c) continue;
            }
            a0.lo = s4.lo & 0xfff;
            set32(s1, s1.w() + 0x1);
            set32(v1, v1.w() + a0.w());
            SW(at.w() + 0x0, v1.w());
            set32(at, at.w() + 0x4);
            native::note(native::Pass::Shrub, v1.w(), 0);
            SW(CLIP_END, at.w());
            continue;
        }
        // inside: its fade (a class with fade data): a billboard (queued, nothing drawn here), or opaque / faded
        {
            const bool c = t6.lo == zero.lo;
            v1 = v::to_gpr(r3);  // QMFC2 v1, vf3
            if (!c) {
                bool bb = true;
                at.lo = LBU(s4.w() + 0x17);
                v1.lo = zero.lo | 0x8000;
                a2.lo = zero.lo | 0x8000;
                {
                    const bool c2 = at.lo == zero.lo;
                    v1.lo = v1.lo << 32;
                    if (!c2) {
                        v0 = v::to_gpr(r5);  // QMFC2 v0, vf5
                        at.lo = at.lo << 44;
                        a0.lo = zero.lo | 0x8000;
                        v1.lo = v1.lo + at.lo;
                        a2.lo = v0.lo - at.lo;
                        v1.lo = v1.lo - v0.lo;
                        const bool c3 = neg(a2);
                        a2.lo = sra(a2.lo, 32);
                        if (c3) bb = false;
                        else a2 = eer::pminw(a2, a0);
                    }
                }
                if (bb) {  // (0x4a26e0) on the billboards' list
                    set32(a2, a2.w() >> 8);
                    set32(v0, zero.w() + 0x80);
                    const bool c4 = a2.lo != v0.lo;
                    set32(at, LW(BB_END));
                    if (!c4) {  // fully faded: the billboard's fade from vf3.y / 2, nothing drawn
                        v1 = v::to_gpr(r3);  // QMFC2 v1, vf3
                        set32(v0, OPAQUE);
                        {
                            const bool c5 = at.lo == v0.lo;
                            v1.lo = sra(v1.lo, 33);
                            if (c5) continue;
                        }
                        v0.lo = zero.lo | 0x8000;
                        set32(s0, s0.w() + 0x1);
                        v1 = eer::pminw(v1, v0);
                        SH(at.w() + 0x0, t2.w());
                        set32(v1, v1.w() >> 8);
                        SH(at.w() + 0x2, v1.w());
                        set32(at, at.w() + 0x4);
                        if (native::observing) native::note(native::Pass::Shrub, LW(BATCH_SRC) + (s4.w() & 0xfff), 3);
                        SW(BB_END, at.w());
                        continue;
                    }
                    // (0x4a2728)
                    set32(v0, OPAQUE);
                    if (at.lo == v0.lo) continue;
                    SH(at.w() + 0x2, a2.w());
                    set32(s0, s0.w() + 0x1);
                    SH(at.w() + 0x0, t2.w());
                    set32(at, at.w() + 0x4);
                    if (native::observing) native::note(native::Pass::Shrub, LW(BATCH_SRC) + (s4.w() & 0xfff), 3);
                    SW(BB_END, at.w());
                }
            }
        }
        // (0x4a2750) opaque or faded: the entry (the matrix's packet offset | the index << 19), the class's nearest depth
        a0 = eer::pcpyud(t9, zero);
        r17 = v::put<X>(r17, vu0l::maxmin<false>(r2, r17));  // (QMTC2 vf0, zero: nothing) VMINI.x vf17, vf2, vf17
        set32(a0, s8.w() - a0.w());
        v1.lo = sra(v1.lo, 32);
        v0.lo = zero.lo | 0x8000;
        SQ(sp.w() + 0x40, zero);
        v1 = eer::pminw(v1, v0);
        {
            const bool c = v1.lo != v0.lo;
            set32(a1, t2.w() << 19);
            if (!c) {  // opaque
                set32(at, LW(OPAQUE_END));
                set32(v0, CLASS_TAGS);
                const bool c2 = at.lo == v0.lo;
                a0.lo = a0.lo | a1.lo;
                if (c2) continue;
                SW(at.w() + 0x0, a0.w());
                set32(at, at.w() + 0x4);
                SW(OPAQUE_END, at.w());
            } else {  // (0x4a2798) faded: its colour (the word at the colours + index x 0x60, its bytes as words) and fade
                a0.lo = a0.lo | a1.lo;
                set32(a1, LW(COLOURS));
                set32(a2, t2.w() << 6);
                set32(a3, t2.w() << 5);
                set32(a2, a2.w() + a3.w());
                set32(v1, v1.w() + 0xff);
                set32(a1, a1.w() + a2.w());
                set32(v1, v1.w() >> 8);
                set32(a1, LW(a1.w() + 0x0));
                a1 = eer::pextlb(zero, a1);
                a1 = eer::pextlh(zero, a1);
                set32(at, LW(FADED_END));
                SQ(sp.w() + 0x40, a1);
                set32(v0, SINES);
                const bool c2 = at.lo == v0.lo;
                SW(sp.w() + 0x4c, v1.w());
                if (c2) continue;
                SW(at.w() + 0x0, a0.w());
                set32(at, at.w() + 0x4);
                SW(FADED_END, at.w());
                set32(s2, s2.w() + 0x1);
            }
        }
        if (native::observing) native::note(native::Pass::Shrub, LW(BATCH_SRC) + (s4.w() & 0xfff), 0);
        if (native::marker_only) continue;  // keep counts, nearest depth and relighting, omit the matrix
        // (0x4a27f0) the matrix: its rows scaled, the translation from the camera; swayed when the class asks
        r1 = lqv(s3.w() + 0x0);
        set32(a3, s3.w() + 0x0);
        r2 = lqv(s3.w() + 0x10);
        r3 = lqv(s3.w() + 0x20);
        {
            const I4 b4w = BC<v::w>(r4);
            mulK<XYZ>(f, r1, v::C(r1), b4w);  // VMULw.xyz vf1, vf1, vf4w
            mulK<XYZ>(f, r2, v::C(r2), b4w);  // VMULw.xyz vf2, vf2, vf4w
            set32(at, LW(SWAY));
            mulK<XYZ>(f, r3, v::C(r3), b4w);  // VMULw.xyz vf3, vf3, vf4w
        }
        set32(sp, sp.w() + 0x50);
        {
            const bool c = at.lo != zero.lo;
            subK<XYZ>(f, r4, v::C(r4), C24);  // VSUB.xyz vf4, vf4, vf24
            if (c) {                      // the sway (on the copy)
                out();
                sway();
                if (this->a3.w() != resume_records) {
                    std::fprintf(stderr, "[wcull] the shrub sway's return %08x is not the records' (%08x)\n", this->a3.w(), resume_records);
                    std::abort();
                }
                at = this->at;
                v0 = this->v0;
                v1 = this->v1;
                a0 = this->a0;
                a1 = this->a1;
                a2 = this->a2;
                a3 = this->a3;
                r1 = v::ld(S, 1);
                r2 = v::ld(S, 2);
                r3 = v::ld(S, 3);
                r5 = v::ld(S, 5);
                r6 = v::ld(S, 6);
                r7 = v::ld(S, 7);
                r8 = v::ld(S, 8);
                r9 = v::ld(S, 9);
                acc = vun::ld4(S.acc);
            }
        }
        // (0x4a2820) the matrix vf1..vf4 into the view, into the packet
        mulK<XYZW>(f, acc, C28, BC<v::x>(r1));        // VMULAx.xyzw ACC, vf28, vf1x
        maddK<XYZW>(f, acc, acc, C29, BC<v::y>(r1));  // VMADDAy.xyzw ACC, vf29, vf1y
        maddK<XYZW>(f, acc, acc, C30, BC<v::z>(r1));  // VMADDAz.xyzw ACC, vf30, vf1z
        maddK<XYZW>(f, r1, acc, C31, B0x);            // VMADDx.xyzw vf1, vf31, vf0x
        mulK<XYZ>(f, r4, v::C(r4), B24w);             // VMULw.xyz vf4, vf4, vf24w
        set32(s8, s8.w() + 0x50);
        mulK<XYZW>(f, acc, C28, BC<v::x>(r2));        // VMULAx.xyzw ACC, vf28, vf2x
        maddK<XYZW>(f, acc, acc, C29, BC<v::y>(r2));  // VMADDAy.xyzw ACC, vf29, vf2y
        maddK<XYZW>(f, acc, acc, C30, BC<v::z>(r2));  // VMADDAz.xyzw ACC, vf30, vf2z
        maddK<XYZW>(f, r2, acc, C31, B0x);            // VMADDx.xyzw vf2, vf31, vf0x
        mulK<XYZW>(f, acc, C28, BC<v::x>(r3));        // VMULAx.xyzw ACC, vf28, vf3x
        maddK<XYZW>(f, acc, acc, C29, BC<v::y>(r3));  // VMADDAy.xyzw ACC, vf29, vf3y
        maddK<XYZW>(f, acc, acc, C30, BC<v::z>(r3));  // VMADDAz.xyzw ACC, vf30, vf3z
        maddK<XYZW>(f, r3, acc, C31, B0x);            // VMADDx.xyzw vf3, vf31, vf0x
        mulK<XYZW>(f, acc, C28, BC<v::x>(r4));        // VMULAx.xyzw ACC, vf28, vf4x
        maddK<XYZW>(f, acc, acc, C29, BC<v::y>(r4));  // VMADDAy.xyzw ACC, vf29, vf4y
        maddK<XYZW>(f, acc, acc, C30, BC<v::z>(r4));  // VMADDAz.xyzw ACC, vf30, vf4z
        maddK<XYZW>(f, r4, acc, C31, B0w);            // VMADDw.xyzw vf4, vf31, vf0w
        sqv(sp.w() + -0x50, r1);
        sqv(sp.w() + -0x40, r2);
        at.lo = sp.lo & 0x600;
        sqv(sp.w() + -0x30, r3);
        set32(v0, zero.w() + 0x600);
        const bool c = at.lo != v0.lo;
        sqv(sp.w() + -0x20, r4);
        if (c) continue;
        flush_l();
    }
    out();
}

// ---- the chain of a class's listed instances (`a2` the list, `s6` their count; s4 .. s5 its LOD packets), for each LOD
// packet: its REF and unpack, then groups of up to 5 instances (each a REF of its matrix in the packet and its colours'
// unpack, the two in the order `faded` says), each group ended by the template's MSCAL; the alternating fields a3, t0, t1
// flipped. The opaque (0x4a2b60) and clipped (0x4a37c8) chains: the REF first; the faded (0x4a2dc8): the unpack first ----
void Cull::chain(bool faded) {
    const uint32_t list = a2.w();
    do {  // (per LOD packet)
        set32(at, LW(s4.w() + 0x0));
        set32(v0, LW(s4.w() + 0x4));
        set32(s4, s4.w() + 0x8);
        SQ(sp.w() + 0x0, t2);
        SW(sp.w() + 0x4, at.w());
        set32(v0, v0.w() >> 4);
        SH(sp.w() + 0x0, v0.w());
        set32(s8, s8.w() + 0x10);
        SH(sp.w() + 0x8, a3.w());
        set32(sp, sp.w() + 0x10);
        SQ(sp.w() + 0x0, t3);
        set32(s8, s8.w() + 0x10);
        SH(sp.w() + 0xc, t1.w());
        set32(sp, sp.w() + 0x10);
        set32(s7, s6.w() + 0x0);
        set32(a2, list);
        for (;;) {  // (per group)
            set32(at, zero.w() + 0x5);
            set32(a1, t0.w() + 0x1);
            {
                const bool c = s7.lo == zero.lo;
                a0 = eer::pminw(s7, at);
                if (c) break;
            }
            SQ(sp.w() + 0x0, t4);
            set32(s7, s7.w() - a0.w());
            SH(sp.w() + 0x8, t0.w());
            set32(s8, s8.w() + 0x10);
            SW(sp.w() + 0xc, a0.w());
            set32(sp, sp.w() + 0x10);
            const uint32_t ref = faded ? 0x10u : 0x0u, unpack = faded ? 0x0u : 0x10u;
            for (;;) {  // (per instance)
                set32(at, LW(a2.w() + 0x0));
                set32(a2, a2.w() + 0x4);
                SQ(sp.w() + ref, t5);
                v1 = eer::pcpyud(t9, zero);
                set32(a0, a0.w() + -0x1);
                set32(v0, at.w() << 13);
                set32(at, at.w() >> 19);
                set32(v0, v0.w() >> 13);
                SH(sp.w() + ref + 0xc, a1.w());
                set32(v0, v0.w() + v1.w());
                SW(sp.w() + ref + 0x4, v0.w());
                set32(v1, a1.w() + 0x4);
                v0.lo = at.lo << 38;
                at.lo = at.lo << 37;
                at.lo = at.lo + v0.lo;
                set32(a1, a1.w() + 0x1c);
                SQ(sp.w() + unpack, t7);
                at.lo = at.lo + t7.lo;
                v1.lo = v1.lo | 0x4000;
                SD(sp.w() + unpack, at.lo);
                SH(sp.w() + unpack + 0xc, v1.w());
                set32(s8, s8.w() + 0x20);
                const bool c = a0.lo != zero.lo;
                set32(sp, sp.w() + 0x20);
                if (!c) break;
            }
            SQ(sp.w() + 0x0, t6);
            set32(sp, sp.w() + 0x10);
            set32(at, zero.w() + 0x269);
            set32(v0, zero.w() + 0x26);
            set32(t0, at.w() - t0.w());
            set32(t1, v0.w() - t1.w());
            at.lo = sp.lo & 0x600;
            set32(v0, zero.w() + 0x600);
            const bool c = at.lo != v0.lo;
            set32(s8, s8.w() + 0x10);
            if (c) continue;
            flush();
        }
        // (the group's end)
        set32(at, zero.w() + 0x7a);
        const bool c = s4.lo != s5.lo;
        set32(a3, at.w() - a3.w());
        if (!c) break;
    } while (true);
}

// ---- 0x4a2478: the classes ----
void Cull::classes() {
    for (;;) {
        set32(at, LW(ra.w() + 0x3f60));
        set32(v0, LW(ra.w() + 0x3f64));
        if (at.lo == t9.lo) return;
        set32(t8, LW(v0.w() + 0x0));
        set32(v0, v0.w() + 0x4);
        SW(ra.w() + 0x3f64, v0.w());
        set32(v1, 0x50000000u);
        V(0x48a38800u, v1);  // QMTC2 vf17, v1 (the class's nearest depth, far)
        set32(s0, zero.w() + 0x0);
        at.lo = LHU(t8.w() + 0x14);
        set32(s1, zero.w() + 0x0);
        set32(s6, LW(t8.w() + 0x18));
        set32(s2, zero.w() + 0x0);
        s7.lo = LHU(t8.w() + 0x16);
        set32(sp, sp.w() + 0x10);  // (the class's tag, made at the end)
        v0.lo = at.lo & 0x1;
        at.lo = at.lo & 0x6;
        bool drawn = false;
        {
            const bool c = v0.lo != zero.lo;
            set32(s8, s8.w() + 0x10);
            if (c) {  // (0x4a2cd0) not drawn: its instances skipped
                set32(s7, s7.w() << 6);
                set32(s3, s3.w() + s7.w());
            } else {
                set32(t6, LW(t8.w() + 0x1c));
                set32(at, at.w() >> 1);
                SW(ra.w() + 0x3f9c, at.w());
                set32(at, ra.w() + 0x2c00);
                SW(ra.w() + 0x3f68, at.w());
                s3 = eer::pcpyld(s8, s3);  // (the class's start in the packet, in s3's upper half)
                for (;;) {                 // (0x4a24e8) 128 bounds at a time
                    {
                        const bool c2 = s7.lo == zero.lo;
                        set32(t2, 0x10000000u);
                        if (c2) break;
                    }
                    set32(t2, 0x1000d400u);
                    set32(t7, LW(ra.w() + 0x3fa4));
                    set32(v0, zero.w() + 0x1000);
                    set32(at, zero.w() + 0x80);
                    SW(0x1000d480u, v0.w());  // toSPR: SADR, MADR, QWC, CHCR (the transfer)
                    at = eer::pminw(at, s7);
                    SW(0x1000d410u, s6.w());
                    set32(v0, at.w() << 1);
                    SW(0x1000d420u, v0.w());
                    v0.lo = zero.lo | 0x100;
                    SW(0x1000d400u, v0.w());
                    set32(s7, s7.w() - at.w());
                    set32(s4, ra.w() + 0x1000);
                    set32(s5, at.w() << 5);
                    SW(ra.w() + 0x3f78, s6.w());
                    set32(s6, s6.w() + s5.w());
                    set32(s5, s4.w() + s5.w());
                    set32(s4, s4.w() + -0x20);
                    records();
                }
                // (0x4a2ab0) the class's end
                a0 = eer::pcpyud(s3, zero);
                const bool c2 = a0.lo == s8.lo;
                V(0x4b11897cu, s1);  // VFTOI0.x vf17, vf17
                drawn = native::marker_only ? s2.w() != 0 || LW(OPAQUE_END) != SPR + 0x2c00 : !c2;
            }
        }
        if (!drawn) {  // (0x4a2cd8) nothing of it in the packet: its tag given back
            set32(sp, sp.w() + -0x10);
            set32(v0, t9.w() << 1);
            set32(v0, ra.w() + v0.w());
            set32(s8, s8.w() + -0x10);
            SH(t8.w() + 0x38, s0.w());
            SH(t8.w() + 0x36, s1.w());
            SH(t8.w() + 0x34, zero.w());
            SH(v0.w() + 0x3600, s0.w());
            set32(at, t9.w() << 2);
            SH(v0.w() + 0x3c80, s1.w());
            set32(at, ra.w() + at.w());
            SH(v0.w() + 0x3680, s2.w());
            set32(t9, t9.w() + 0x1);
            SW(at.w() + 0x3000, zero.w());
            V(0x48228800u, v0);  // QMFC2 v0, vf17
            SW(at.w() + 0x3100, v0.w());
            continue;
        }
        // its tag (a NEXT over its part), its counts, its nearest depth; its opaque instances chained
        set32(at, a0.w() >> 4);
        set32(v0, s8.w() - a0.w());
        set32(v0, v0.w() << 16);
        set32(s6, LW(ra.w() + 0x3f68));
        set32(v1, v0.w() + at.w());
        set32(v0, t9.w() << 1);
        set32(v0, ra.w() + v0.w());
        SH(v0.w() + 0x3600, s0.w());
        set32(at, t9.w() << 2);
        SH(v0.w() + 0x3c80, s1.w());
        set32(at, ra.w() + at.w());
        SH(v0.w() + 0x3680, s2.w());
        set32(t9, t9.w() + 0x1);
        V(0x48228800u, v0);  // QMFC2 v0, vf17
        set32(s6, s6.w() - ra.w());
        SW(at.w() + 0x3000, v1.w());
        set32(s6, s6.w() + -0x2c00);
        SW(at.w() + 0x3100, v0.w());
        set32(s6, s6.w() >> 2);
        SH(t8.w() + 0x38, s0.w());
        set32(at, s2.w() + s6.w());
        SH(t8.w() + 0x36, s1.w());
        SH(t8.w() + 0x34, at.w());
        if (native::marker_only) continue;
        {
            const bool c = s6.lo == zero.lo;
            s5.lo = LHU(t8.w() + 0x28);
            if (c) continue;
        }
        set32(s4, t8.w() + 0x40);
        set32(s5, s5.w() << 3);
        set32(s5, s4.w() + s5.w());
        toggles_in();
        templates();
        set32(a2, ra.w() + 0x2c00);
        chain(false);
        toggles_out();
    }
}

// ---- 0x4a2d28: the opaque program's part ended, the faded instances chained class by class ----
void Cull::faded() {
    set32(at, LV(0x001d9f40u));
    copy3(LV(0x001d9f40u), LV(0x001d9f50u), LV(0x001d9f60u));
    set32(t9, zero.w() + 0x0);
    set32(s3, LV(0x002384f0u));
    set32(s2, LW(ra.w() + 0x3f60));
    set32(s1, ra.w() + 0x3680);
    set32(s0, ra.w() + 0x3700);
    toggles_in();
    templates();
    for (;;) {  // (0x4a2d90)
        {
            const bool c = t9.lo == s2.lo;
            s6.lo = LHU(s1.w() + 0x0);
            if (c) break;
        }
        set32(t9, t9.w() + 0x1);
        set32(s1, s1.w() + 0x2);
        {
            const bool c = s6.lo == zero.lo;
            set32(s3, s3.w() + 0x4);
            if (c) continue;
        }
        set32(t8, LW(s3.w() + -0x4));
        set32(s4, t8.w() + 0x40);
        s5.lo = LHU(t8.w() + 0x28);
        set32(s5, s5.w() << 3);
        set32(s5, s4.w() + s5.w());
        set32(a2, s0.w() + 0x0);
        chain(true);
        set32(at, s6.w() << 2);
        set32(s0, s0.w() + at.w());
    }
    // (0x4a2f38) the opaque program's end, out
    toggles_out();
    end_tag();
    at.lo = sp.lo & 0x7ff;
    set32(a0, D8);
    set32(v0, sp.w() - at.w());
    wait_d8();
    kick_d8();
    set32(sp, sp.w() - at.w());
    sp.lo = sp.lo ^ 0x800;
}

// ---- 0x4a2fb4: the billboards' program: its reserved tag, its setup; the fully faded (fade bit 0x80), then the others ----
void Cull::billboards() {
    SW(ra.w() + 0x3f94, s8.w());
    set32(s8, s8.w() + 0x10);
    SQ(sp.w() + 0x0, zero);
    set32(sp, sp.w() + 0x10);
    set32(at, LV(0x002eee10u));
    copy5(LV(0x002eee10u), LV(0x002eee20u), LV(0x002eee30u), LV(0x002eee40u), LV(0x002eee50u));
    set32(at, LV(0x001e2900u));
    LQC(28, LV(0x001e2940u));
    LQC(29, LV(0x001e2950u));
    LQC(30, LV(0x001e2960u));
    LQC(31, LV(0x001e2970u));
    set32(at, LV(0x001e7600u));
    LQC(21, LV(0x001e7830u));
    LQC(22, LV(0x001e7820u));
    LQC(23, LV(0x001e77a0u));
    set32(t7, LW(LV(0x001e0e50u)));
    set32(s7, zero.w() + 0x80);
    // (0x4a3050) the corners
    set32(at, LV(0x002eee60u));
    set32(v0, LV(0x002eeee0u));
    set32(v1, CORNERS);
    for (;;) {
        a0 = LQ(at.w() + 0x0);
        a1 = LQ(at.w() + 0x10);
        set32(at, at.w() + 0x20);
        SQ(v1.w() + 0x0, a0);
        SQ(v1.w() + 0x10, a1);
        const bool c = at.lo != v0.lo;
        set32(v1, v1.w() + 0x20);
        if (!c) break;
    }
    t3 = LQ(LV(0x001da560u));
    t4 = LQ(LV(0x001da570u));
    t5 = LQ(LV(0x001da580u));
    t6 = LQ(LV(0x001da590u));
    set32(t9, zero.w() + 0x0);
    set32(s3, LV(0x002384f0u));
    set32(s2, LW(ra.w() + 0x3f60));
    set32(s1, ra.w() + 0x3600);
    set32(s0, ra.w() + 0x2000);
    // VU0's registers on locals (vu0s.h, as the records' loop); DIV and RSQRT on the copy (Q, the status flag's D / I bits after
    // the flags so far: the flags merged first, the operands written there)
    using v::B;
    using v::X;
    using v::XY;
    using v::XYZ;
    using v::XYZW;
    using v::Y;
    using v::Z;
    using v::W;
    v::Fl f;
    const I4 k0 = v::ld(S, 0);
    I4 r1 = v::ld(S, 1), r2 = v::ld(S, 2), r3 = v::ld(S, 3), r4 = v::ld(S, 4), r5 = v::ld(S, 5), r6 = v::ld(S, 6), r7 = v::ld(S, 7), r8 = v::ld(S, 8),
       r10 = v::ld(S, 10), r11 = v::ld(S, 11), r12 = v::ld(S, 12), r13 = v::ld(S, 13), r15 = v::ld(S, 15), r16 = v::ld(S, 16), acc = vun::ld4(S.acc);
    const I4 r21 = v::ld(S, 21), r23 = v::ld(S, 23), r24 = v::ld(S, 24);
    const I4 C23 = v::C(r23), C28 = v::C(v::ld(S, 28)), C29 = v::C(v::ld(S, 29)), C30 = v::C(v::ld(S, 30)), C31 = v::C(v::ld(S, 31)),
             B24w = BC<v::w>(r24), B0x = BC<v::x>(k0), B0w = BC<v::w>(k0), r21z = VUN_BC(r21, 2), r0mr = mr32(k0);
    // DIV Q, vf22x, vfNw / RSQRT Q, vf0w, vf2x on the copy: the operand written there, the flags merged, the operation
    auto on_copy = [&](int r, I4 x) __attribute__((always_inline)) {
        v::st(S, r, x);
        f.into(S);
    };
    for (;;) {
        for (;;) {  // (0x4a3098) the classes
            {
                const bool c = t9.lo == s2.lo;
                s6.lo = LHU(s1.w() + 0x0);
                if (c) break;
            }
            set32(t9, t9.w() + 0x1);
            set32(s1, s1.w() + 0x2);
            {
                const bool c = s6.lo == zero.lo;
                set32(s3, s3.w() + 0x4);
                if (c) continue;
            }
            set32(t8, LW(s3.w() + -0x4));
            set32(at, LW(t8.w() + 0x1c));
            r16 = lqv(at.w() + 0x0);  // LQC2 vf16
            s4.lo = at.lo + zero.lo;
            set32(s5, at.w() + 0x40);
            for (;;) {  // (0x4a30d8) the class's billboards
                {
                    const bool c = s6.lo == zero.lo;
                    v0.lo = LHU(s0.w() + 0x0);
                    if (c) break;
                }
                v1.lo = LHU(s0.w() + 0x2);
                set32(s0, s0.w() + 0x4);
                set32(v0, v0.w() << 6);
                set32(v0, v0.w() + t7.w());
                a0.lo = v1.lo & s7.lo;
                {
                    const bool c = a0.lo == zero.lo;
                    set32(s6, s6.w() + -0x1);
                    if (c) continue;
                }
                set32(t2, LW(v0.w() + 0x1c));
                set32(v1, v1.w() << 24);
                {
                    const bool c = s4.lo == zero.lo;
                    set32(a0, LW(v0.w() + 0x2c));
                    if (!c) {  // the class's quad part, once
                        a1 = LQ(s4.w() + 0x10);
                        a2 = LQ(s4.w() + 0x20);
                        a3 = LQ(s4.w() + 0x30);
                        set32(s4, zero.w() + 0x0);
                        SQ(sp.w() + 0x0, t3);
                        SQ(sp.w() + 0x10, t4);
                        SQ(sp.w() + 0x20, a1);
                        SQ(sp.w() + 0x30, a2);
                        SQ(sp.w() + 0x40, a3);
                        set32(sp, sp.w() + 0x50);
                        set32(s8, s8.w() + 0x50);
                    }
                }
                // (0x4a3140) the colour's bytes (the fade in its top byte) as words; the size's halfwords as words
                r1 = lqv(v0.w() + 0x30);  // LQC2 vf1
                t2.lo = t2.lo | v1.lo;
                a0 = eer::pextlh(zero, a0);
                SQ(sp.w() + 0x0, t5);
                t2 = eer::pextlb(zero, t2);
                SQ(sp.w() + 0x10, t6);
                t2 = eer::pextlh(zero, t2);
                r3 = v::from_gpr(a0);            // QMTC2 vf3, a0
                v::sub<XYZ>(f, r1, r1, r24);     // VSUB.xyz vf1, vf1, vf24
                set32(sp, sp.w() + 0x20);
                r3 = v::put<XY>(r3, itof12(r3));  // VITOF12.xy vf3, vf3
                set32(s8, s8.w() + 0x20);
                if (a0.lo != zero.lo) {  // a quad facing the camera
                    addK<XYZ>(f, r4, k0, B0w);                 // VADDw.xyz vf4, vf0, vf0w
                    v::mul<XYZ>(f, r2, r1, r1);                // VMUL.xyz vf2, vf1, vf1
                    v::addb<X>(f, acc, r2, B<v::y>(r2));       // VADDAy.x ACC, vf2, vf2y
                    maddK<X>(f, r2, acc, v::C(r4), B<v::z>(r2));  // VMADDz.x vf2, vf4, vf2z
                    on_copy(2, r2);
                    V(0x4a6203beu, v0);                        // VRSQRT Q, vf0w, vf2x
                    v::mulb<Y>(f, r15, r16, B<v::x>(r3));      // VMULx.y vf15, vf16, vf3x
                    mulK<XYZW>(f, r4, k0, B0x);                // VMULx.xyzw vf4, vf0, vf0x
                    mulK<XYZW>(f, r5, k0, B0x);                // VMULx.xyzw vf5, vf0, vf0x
                    r6 = r0mr;                                 // VMR32.xyzw vf6, vf0
                    r7 = k0;                                   // VMOVE.xyzw vf7, vf0
                    addK<X>(f, r4, v::C(r4), B0w);             // VADDw.x vf4, vf4, vf0w
                    set32(at, CORNERS);
                    addK<Y>(f, r5, v::C(r5), B0w);             // VADDw.y vf5, vf5, vf0w
                    set32(v1, CORNERS + 0x40);
                    v::mulb<Z | W>(f, r15, r16, B<v::y>(r3));  // VMULy.zw vf15, vf16, vf3y
                    v::mulb<XYZ>(f, r2, r1, v::Q(S.q));        // (WAITQ) VMULq.xyz vf2, vf1, Q
                    v::mulb<Y | Z | W>(f, r15, r15, B<v::w>(r1));  // VMULw.yzw vf15, vf15, vf1w
                    v::add<XY>(f, r4, k0, r2);                 // VADD.xy vf4, vf0, vf2
                    v::addb<X>(f, r5, k0, B<v::y>(r2));        // VADDy.x vf5, vf0, vf2y
                    v::subb<Y>(f, r5, k0, B<v::x>(r2));        // VSUBx.y vf5, vf0, vf2x
                    mulK<XYZ>(f, r7, v::C(r1), B24w);          // VMULw.xyz vf7, vf1, vf24w
                } else {                                       // (0x4a31d8) the instance's own matrix, the class's corners
                    r4 = lqv(v0.w() + 0x0);
                    r5 = lqv(v0.w() + 0x10);
                    r6 = lqv(v0.w() + 0x20);
                    at.lo = s5.lo + zero.lo;
                    const I4 b1w = B<v::w>(r1);
                    mulK<XYZ>(f, r4, v::C(r4), b1w);  // VMULw.xyz vf4, vf4, vf1w
                    mulK<XYZ>(f, r5, v::C(r5), b1w);  // VMULw.xyz vf5, vf5, vf1w
                    mulK<XYZ>(f, r6, v::C(r6), b1w);  // VMULw.xyz vf6, vf6, vf1w
                    mulK<XYZ>(f, r7, v::C(r1), B24w);  // VMULw.xyz vf7, vf1, vf24w
                    r15 = r16;                          // VMOVE.xyzw vf15, vf16
                    set32(v1, CORNERS + 0x40);
                }
                // (0x4a3200) the quad's matrix into the view; its four corners projected (each: its colour, its texture
                // coordinates, its position)
                mulK<XYZW>(f, acc, C28, B<v::x>(r4));        // VMULAx.xyzw ACC, vf28, vf4x
                maddK<XYZW>(f, acc, acc, C29, B<v::y>(r4));  // VMADDAy.xyzw ACC, vf29, vf4y
                maddK<XYZW>(f, acc, acc, C30, B<v::z>(r4));  // VMADDAz.xyzw ACC, vf30, vf4z
                maddK<XYZW>(f, r10, acc, C31, B0x);          // VMADDx.xyzw vf10, vf31, vf0x
                mulK<XYZW>(f, acc, C28, B<v::x>(r5));        // VMULAx.xyzw ACC, vf28, vf5x
                maddK<XYZW>(f, acc, acc, C29, B<v::y>(r5));  // VMADDAy.xyzw ACC, vf29, vf5y
                maddK<XYZW>(f, acc, acc, C30, B<v::z>(r5));  // VMADDAz.xyzw ACC, vf30, vf5z
                maddK<XYZW>(f, r11, acc, C31, B0x);          // VMADDx.xyzw vf11, vf31, vf0x
                mulK<XYZW>(f, acc, C28, B<v::x>(r6));        // VMULAx.xyzw ACC, vf28, vf6x
                maddK<XYZW>(f, acc, acc, C29, B<v::y>(r6));  // VMADDAy.xyzw ACC, vf29, vf6y
                maddK<XYZW>(f, acc, acc, C30, B<v::z>(r6));  // VMADDAz.xyzw ACC, vf30, vf6z
                maddK<XYZW>(f, r12, acc, C31, B0x);          // VMADDx.xyzw vf12, vf31, vf0x
                mulK<XYZW>(f, acc, C28, B<v::x>(r7));        // VMULAx.xyzw ACC, vf28, vf7x
                maddK<XYZW>(f, acc, acc, C29, B<v::y>(r7));  // VMADDAy.xyzw ACC, vf29, vf7y
                maddK<XYZW>(f, acc, acc, C30, B<v::z>(r7));  // VMADDAz.xyzw ACC, vf30, vf7z
                maddK<XYZW>(f, r13, acc, C31, B0w);          // VMADDw.xyzw vf13, vf31, vf0w
                r1 = lqv(at.w() + 0x0);
                r2 = lqv(at.w() + 0x10);
                r3 = lqv(at.w() + 0x20);
                r4 = lqv(at.w() + 0x30);
                {
                    const I4 c15 = v::C(r15), b15w = B<v::w>(r15);
                    mulK<Y | Z>(f, r1, v::C(r1), c15);  // VMUL.yz vf1, vf1, vf15
                    mulK<Y | Z>(f, r2, v::C(r2), c15);  // VMUL.yz vf2, vf2, vf15
                    mulK<Y | Z>(f, r3, v::C(r3), c15);  // VMUL.yz vf3, vf3, vf15
                    mulK<Y | Z>(f, r4, v::C(r4), c15);  // VMUL.yz vf4, vf4, vf15
                    addK<Z>(f, r1, v::C(r1), b15w);     // VADDw.z vf1, vf1, vf15w
                    addK<Z>(f, r2, v::C(r2), b15w);     // VADDw.z vf2, vf2, vf15w
                    addK<Z>(f, r3, v::C(r3), b15w);     // VADDw.z vf3, vf3, vf15w
                    addK<Z>(f, r4, v::C(r4), b15w);     // VADDw.z vf4, vf4, vf15w
                }
                const I4 C10 = v::C(r10), C11 = v::C(r11), C12 = v::C(r12), C13 = v::C(r13);
                mulK<XYZW>(f, acc, C10, B<v::x>(r1));        // VMULAx.xyzw ACC, vf10, vf1x
                maddK<XYZW>(f, acc, acc, C11, B<v::y>(r1));  // VMADDAy.xyzw ACC, vf11, vf1y
                maddK<XYZW>(f, acc, acc, C12, B<v::z>(r1));  // VMADDAz.xyzw ACC, vf12, vf1z
                maddK<XYZW>(f, r1, acc, C13, B0w);           // VMADDw.xyzw vf1, vf13, vf0w
                SQ(sp.w() + 0x10, t2);
                SQ(sp.w() + 0x40, t2);
                SQ(sp.w() + 0x70, t2);
                SQ(sp.w() + 0xa0, t2);
                on_copy(1, r1);
                V(0x4b81b3bcu, at);  // VDIV Q, vf22x, vf1w
                r5 = lqv(v1.w() + 0x0);
                v::add<W>(f, r1, r1, r23);                   // VADD.w vf1, vf1, vf23
                mulK<XYZW>(f, acc, C10, B<v::x>(r2));        // VMULAx.xyzw ACC, vf10, vf2x
                maddK<XYZW>(f, acc, acc, C11, B<v::y>(r2));  // VMADDAy.xyzw ACC, vf11, vf2y
                maddK<XYZW>(f, acc, acc, C12, B<v::z>(r2));  // VMADDAz.xyzw ACC, vf12, vf2z
                maddK<XYZW>(f, r2, acc, C13, B0w);           // VMADDw.xyzw vf2, vf13, vf0w
                {
                    const I4 q = v::Q(S.q);
                    mulK<XYZ>(f, r1, v::C(r1), q);  // VMULq.xyz vf1, vf1, Q
                    mulK<XYZ>(f, r5, v::C(r5), q);  // VMULq.xyz vf5, vf5, Q
                }
                on_copy(2, r2);
                V(0x4b82b3bcu, v0);  // (VNOP x2) VDIV Q, vf22x, vf2w
                r6 = lqv(v1.w() + 0x10);
                v::add<W>(f, r2, r2, r23);                   // VADD.w vf2, vf2, vf23
                mulK<XYZW>(f, acc, C10, B<v::x>(r3));        // VMULAx.xyzw ACC, vf10, vf3x
                maddK<XYZW>(f, acc, acc, C11, B<v::y>(r3));  // VMADDAy.xyzw ACC, vf11, vf3y
                maddK<XYZW>(f, acc, acc, C12, B<v::z>(r3));  // VMADDAz.xyzw ACC, vf12, vf3z
                maddK<XYZW>(f, r3, acc, C13, B0w);           // VMADDw.xyzw vf3, vf13, vf0w
                {
                    const I4 q = v::Q(S.q);
                    mulK<XYZ>(f, r2, v::C(r2), q);  // VMULq.xyz vf2, vf2, Q
                    mulK<XYZ>(f, r6, v::C(r6), q);  // VMULq.xyz vf6, vf6, Q
                }
                r1 = v::put<W>(r1, vu0l::maxmin<true>(r1, r21));  // VMAX.w vf1, vf1, vf21
                on_copy(3, r3);
                V(0x4b83b3bcu, v1);  // (VNOP) VDIV Q, vf22x, vf3w
                r7 = lqv(v1.w() + 0x20);
                v::add<W>(f, r3, r3, r23);                   // VADD.w vf3, vf3, vf23
                mulK<XYZW>(f, acc, C10, B<v::x>(r4));        // VMULAx.xyzw ACC, vf10, vf4x
                maddK<XYZW>(f, acc, acc, C11, B<v::y>(r4));  // VMADDAy.xyzw ACC, vf11, vf4y
                maddK<XYZW>(f, acc, acc, C12, B<v::z>(r4));  // VMADDAz.xyzw ACC, vf12, vf4z
                maddK<XYZW>(f, r4, acc, C13, B0w);           // VMADDw.xyzw vf4, vf13, vf0w
                {
                    const I4 q = v::Q(S.q);
                    mulK<XYZ>(f, r3, v::C(r3), q);  // VMULq.xyz vf3, vf3, Q
                    mulK<XYZ>(f, r7, v::C(r7), q);  // VMULq.xyz vf7, vf7, Q
                }
                r2 = v::put<W>(r2, vu0l::maxmin<true>(r2, r21));  // VMAX.w vf2, vf2, vf21
                on_copy(4, r4);
                V(0x4b84b3bcu, a0);  // (VNOP) VDIV Q, vf22x, vf4w
                r8 = lqv(v1.w() + 0x30);
                v::add<W>(f, r4, r4, r23);  // VADD.w vf4, vf4, vf23
                sqv(sp.w() + 0x0, r5);
                sqv(sp.w() + 0x30, r6);
                r1 = v::put<W>(r1, vu0l::maxmin<false>(r1, r21z));  // VMINIz.w vf1, vf1, vf21z
                r2 = v::put<W>(r2, vu0l::maxmin<false>(r2, r21z));  // VMINIz.w vf2, vf2, vf21z
                r3 = v::put<W>(r3, vu0l::maxmin<true>(r3, r21));    // VMAX.w vf3, vf3, vf21
                {
                    const I4 q = v::Q(S.q);
                    mulK<XYZ>(f, r4, v::C(r4), q);  // VMULq.xyz vf4, vf4, Q
                    mulK<XYZ>(f, r8, v::C(r8), q);  // VMULq.xyz vf8, vf8, Q
                }
                sqv(sp.w() + 0x60, r7);
                r3 = v::put<W>(r3, vu0l::maxmin<false>(r3, r21z));  // VMINIz.w vf3, vf3, vf21z
                r4 = v::put<W>(r4, vu0l::maxmin<true>(r4, r21));    // VMAX.w vf4, vf4, vf21
                sqv(sp.w() + 0x90, r8);
                r4 = v::put<W>(r4, vu0l::maxmin<false>(r4, r21z));  // VMINIz.w vf4, vf4, vf21z
                addK<XYZ>(f, r1, v::C(r1), C23);  // VADD.xyz vf1, vf1, vf23
                addK<XYZ>(f, r2, v::C(r2), C23);  // VADD.xyz vf2, vf2, vf23
                addK<XYZ>(f, r3, v::C(r3), C23);  // VADD.xyz vf3, vf3, vf23
                addK<XYZ>(f, r4, v::C(r4), C23);  // VADD.xyz vf4, vf4, vf23
                r1 = ftoi<4>(r1);                 // VFTOI4.xyzw vf1, vf1
                r2 = ftoi<4>(r2);                 // VFTOI4.xyzw vf2, vf2
                r3 = ftoi<4>(r3);                 // VFTOI4.xyzw vf3, vf3
                r4 = ftoi<4>(r4);                 // VFTOI4.xyzw vf4, vf4
                sqv(sp.w() + 0x20, r1);
                sqv(sp.w() + 0x50, r2);
                sqv(sp.w() + 0x80, r3);
                sqv(sp.w() + 0xb0, r4);
                set32(sp, sp.w() + 0xc0);
                set32(s8, s8.w() + 0xc0);
                if (!full()) continue;
                flush();
            }
        }
        // (0x4a33f8) both passes done, or the second (the others: fade bits 0x7f) after its part
        at.lo = zero.lo | 0x7f;
        if (at.lo == s7.lo) break;
        set32(t9, zero.w() + 0x0);
        set32(s3, LV(0x002384f0u));
        set32(s1, ra.w() + 0x3600);
        set32(s0, ra.w() + 0x2000);
        s7.lo = zero.lo | 0x7f;
        set32(at, LV(0x001d9f70u));
        copy3(LV(0x001d9f70u), LV(0x001d9f80u), LV(0x001d9f90u));
    }
    v::st(S, 1, r1);
    v::st(S, 2, r2);
    v::st(S, 3, r3);
    v::st(S, 4, r4);
    v::st(S, 5, r5);
    v::st(S, 6, r6);
    v::st(S, 7, r7);
    v::st(S, 8, r8);
    v::st(S, 10, r10);
    v::st(S, 11, r11);
    v::st(S, 12, r12);
    v::st(S, 13, r13);
    v::st(S, 15, r15);
    v::st(S, 16, r16);
    vun::st4(S.acc, acc);
    f.into(S);
}

// ---- 0x4a3450: the billboards' part ended, out; the clipped instances' program, class by class: a NEXT over their matrices
// (by the clip matrix), then their chain ----
void Cull::clipped() {
    SW(ra.w() + 0x3f98, s8.w());
    set32(s8, s8.w() + 0x10);
    SQ(sp.w() + 0x0, zero);
    set32(sp, sp.w() + 0x10);
    at.lo = sp.lo & 0x7ff;
    set32(a0, D8);
    set32(v0, sp.w() - at.w());
    wait_d8();
    if (at.lo != zero.lo) {
        kick_d8();
        set32(sp, sp.w() - at.w());
        sp.lo = sp.lo ^ 0x800;
    }
    // (0x4a34c0) the opaque program's setup again
    set32(at, LV(0x001d9f00u));
    copy4(LV(0x001d9f00u), LV(0x001d9f10u), LV(0x001d9f20u), LV(0x001d9f30u));
    set32(at, LW(ra.w() + 0x3f74));
    set32(v0, ra.w() + 0x3d00);
    if (at.lo == v0.lo) return;  // none to clip
    program(0x001023e0u);
    {
        set32(at, LV(0x002eed90u));
        v0 = LQ(LV(0x002eed90u));
        v1 = LQ(LV(0x002eeda0u));
        a0 = LQ(LV(0x002eedb0u));
        a1 = LQ(LV(0x002eedc0u));
        a2 = LQ(LV(0x002eedd0u));
        a3 = LQ(LV(0x002eede0u));
        t0 = LQ(LV(0x002eedf0u));
        t1 = LQ(LV(0x002eee00u));
        SQ(sp.w() + 0x0, v0);
        SQ(sp.w() + 0x10, v1);
        SQ(sp.w() + 0x20, a0);
        SQ(sp.w() + 0x30, a1);
        SQ(sp.w() + 0x40, a2);
        SQ(sp.w() + 0x50, a3);
        SQ(sp.w() + 0x60, t0);
        SQ(sp.w() + 0x70, t1);
        set32(sp, sp.w() + 0x80);
        set32(s8, s8.w() + 0x80);
    }
    set32(at, LV(0x001e2900u));
    LQC(28, LV(0x001e29c0u));
    LQC(29, LV(0x001e29d0u));
    LQC(30, LV(0x001e29e0u));
    LQC(31, LV(0x001e29f0u));
    set32(v0, resume_clipped);
    SW(ra.w() + 0x3fa0, v0.w());
    set32(at, zero.w() + 0x2);
    set32(v0, zero.w() + 0xee);
    set32(v1, zero.w() + 0x11);
    SW(ra.w() + 0x3f7c, at.w());
    SW(ra.w() + 0x3f80, v0.w());
    SW(ra.w() + 0x3f84, v1.w());
    templates();
    set32(t9, zero.w() + 0x0);
    set32(s3, LV(0x002384f0u));
    set32(s2, LW(ra.w() + 0x3f60));
    set32(s1, ra.w() + 0x3c80);
    set32(s0, ra.w() + 0x3d00);
    set32(at, LW(LV(0x001e0e50u)));
    V(0x48a18000u, at);  // QMTC2 vf16, at (the instance table)
    for (;;) {           // (0x4a35f8)
        {
            const bool c = t9.lo == s2.lo;
            s6.lo = LHU(s1.w() + 0x0);
            if (c) break;
        }
        set32(t9, t9.w() + 0x1);
        set32(s1, s1.w() + 0x2);
        {
            const bool c = s6.lo == zero.lo;
            set32(s3, s3.w() + 0x4);
            if (c) continue;
        }
        set32(a0, LW(s3.w() + -0x4));
        SQ(sp.w() + 0x0, zero);
        set32(at, 0x20000000u);
        SW(sp.w() + 0x0, at.w());
        set32(at, s6.w() << 6);
        set32(v0, s6.w() << 4);
        set32(s8, s8.w() + 0x10);
        set32(at, at.w() + v0.w());
        set32(at, at.w() + s8.w());
        SW(sp.w() + 0x4, at.w());
        set32(sp, sp.w() + 0x10);
        set32(s4, a0.w() + 0x40);
        s5.lo = LHU(a0.w() + 0x28);
        at.lo = LHU(a0.w() + 0x14);
        set32(s5, s5.w() << 3);
        set32(s5, s4.w() + s5.w());
        at.lo = at.lo & 0x6;
        set32(t8, s0.w() + 0x0);
        set32(at, at.w() >> 1);
        SW(ra.w() + 0x3f9c, at.w());
        for (;;) {  // (0x4a3678) the class's instances to clip
            {
                const bool c = s6.lo == zero.lo;
                set32(at, LW(s0.w() + 0x0));
                if (c) break;
            }
            set32(s0, s0.w() + 0x4);
            set32(s6, s6.w() + -0x1);
            v1.lo = LHU(at.w() + 0x18);
            V(0x48248000u, a0);  // QMFC2 a0, vf16
            set32(v0, v1.w() << 6);
            set32(v0, v0.w() + a0.w());
            a0 = eer::pcpyud(t9, zero);
            V(0x48a00000u, zero);  // QMTC2 vf0, zero
            LQC(4, v0.w() + 0x30);
            set32(a0, s8.w() - a0.w());
            LQC(1, v0.w() + 0x0);
            set32(v1, v1.w() << 19);
            LQC(2, v0.w() + 0x10);
            v1.lo = v1.lo | a0.lo;
            LQC(3, v0.w() + 0x20);
            SW(s0.w() + -0x4, v1.w());
            V(0x4bd8212cu, t8);  // VSUB.xyz vf4, vf4, vf24
            V(0x4bc4085bu, a0);  // VMULw.xyz vf1, vf1, vf4w
            set32(at, LW(ra.w() + 0x3f9c));
            V(0x4bc4109bu, a0);  // VMULw.xyz vf2, vf2, vf4w
            set32(a3, v0.w() + 0x0);
            {
                const bool c = at.lo != zero.lo;
                V(0x4bc418dbu, a0);  // VMULw.xyz vf3, vf3, vf4w
                if (c) {
                    sway();
                    if (a3.w() != resume_clipped) {
                        std::fprintf(stderr, "[wcull] the shrub sway's return %08x is not the clipped's (%08x)\n", a3.w(), resume_clipped);
                        std::abort();
                    }
                }
            }
            // (0x4a36e8) into the view by the clip matrix, into the packet
            V(0x4be1e1bcu, at);    // VMULAx.xyzw ACC, vf28, vf1x
            V(0x4be1e8bdu, at);    // VMADDAy.xyzw ACC, vf29, vf1y
            V(0x4be1f0beu, at);    // VMADDAz.xyzw ACC, vf30, vf1z
            V(0x4be0f848u, zero);  // VMADDx.xyzw vf1, vf31, vf0x
            V(0x4bd8211bu, t8);    // VMULw.xyz vf4, vf4, vf24w
            V(0x4be2e1bcu, v0);    // VMULAx.xyzw ACC, vf28, vf2x
            V(0x4be2e8bdu, v0);    // VMADDAy.xyzw ACC, vf29, vf2y
            V(0x4be2f0beu, v0);    // VMADDAz.xyzw ACC, vf30, vf2z
            V(0x4be0f888u, zero);  // VMADDx.xyzw vf2, vf31, vf0x
            V(0x4be3e1bcu, v1);    // VMULAx.xyzw ACC, vf28, vf3x
            V(0x4be3e8bdu, v1);    // VMADDAy.xyzw ACC, vf29, vf3y
            V(0x4be3f0beu, v1);    // VMADDAz.xyzw ACC, vf30, vf3z
            V(0x4be0f8c8u, zero);  // VMADDx.xyzw vf3, vf31, vf0x
            V(0x4be4e1bcu, a0);    // VMULAx.xyzw ACC, vf28, vf4x
            V(0x4be4e8bdu, a0);    // VMADDAy.xyzw ACC, vf29, vf4y
            V(0x4be4f0beu, a0);    // VMADDAz.xyzw ACC, vf30, vf4z
            V(0x4be0f90bu, zero);  // VMADDw.xyzw vf4, vf31, vf0w
            SQC(sp.w() + 0x0, 1);
            SQC(sp.w() + 0x10, 2);
            SQC(sp.w() + 0x20, 3);
            SQC(sp.w() + 0x30, 4);
            SQ(sp.w() + 0x40, zero);
            set32(sp, sp.w() + 0x50);
            at.lo = sp.lo & 0x600;
            set32(v0, zero.w() + 0x600);
            const bool c = at.lo != v0.lo;
            set32(s8, s8.w() + 0x50);
            if (c) continue;
            flush();
        }
        // (0x4a37b0) the class's clipped instances chained
        s6.lo = LHU(s1.w() + -0x2);
        toggles_in();
        set32(a2, t8.w() + 0x0);
        chain(false);
        toggles_out();
    }
    end_tag();  // (0x4a3938)
}

// ---- 0x4a3958: the last part out (its transfer waited for), the relight list's end, the classes' tags and the three programs'
// made NEXT tags (each to the next part), the packet's cursor; the registers back ----
void Cull::finish() {
    if (native::marker_only) {
        SH(LW(RELIGHT_END), 0xffff);
        restore();
        return;
    }
    at.lo = sp.lo & 0x7ff;
    set32(a0, D8);
    set32(v0, sp.w() - at.w());
    wait_d8();
    if (at.lo != zero.lo) {
        kick_d8();
        for (;;) {  // (0x4a39b0)
            set32(v1, LW(a0.w() + 0x0));
            v1.lo = v1.lo & 0x100;
            const bool c = v1.lo == zero.lo;
            set32(v1, zero.w() + 0x10);
            if (c) break;
            do set32(v1, v1.w() + -0x1);
            while (v1.lo != zero.lo);
        }
    }
    // (0x4a39f8)
    set32(at, LW(ra.w() + 0x3f8c));
    set32(v0, zero.w() + -0x1);
    SH(at.w() + 0x0, v0.w());
    set32(v0, LW(ra.w() + 0x3f60));
    set32(at, ra.w() + 0x3000);
    set32(v0, v0.w() << 2);
    set32(v0, at.w() + v0.w());
    for (;;) {  // (0x4a3a18)
        {
            const bool c = at.lo == v0.lo;
            set32(v1, LW(at.w() + 0x0));
            if (c) break;
        }
        set32(at, at.w() + 0x4);
        {
            const bool c = v1.lo == zero.lo;
            set32(a0, v1.w() >> 16);
            if (c) continue;
        }
        a0.lo = a0.lo & 0xfff0;
        set32(v1, v1.w() << 12);
        set32(v1, v1.w() >> 8);
        set32(a1, 0x20000000u);
        SQ(v1.w() + -0x10, zero);
        set32(a0, v1.w() + a0.w());
        SW(v1.w() + -0x10, a1.w());
        SW(v1.w() + -0xc, a0.w());
    }
    // (0x4a3a60)
    set32(at, LW(ra.w() + 0x3f90));
    set32(v0, LW(ra.w() + 0x3f94));
    set32(v1, LW(ra.w() + 0x3f98));
    set32(a0, 0x20000000u);
    SW(at.w() + 0x0, a0.w());
    SW(v0.w() + 0x0, a0.w());
    SW(v1.w() + 0x0, a0.w());
    set32(a0, v0.w() + 0x10);
    SW(at.w() + 0x4, a0.w());
    set32(a0, v1.w() + 0x10);
    SW(v0.w() + 0x4, a0.w());
    set32(a0, at.w() + 0x10);
    SW(v1.w() + 0x4, a0.w());
    SW(LV(0x001e10e8u), s8.w());
    restore();
}

void Cull::restore() {
    set32(at, SPR);
    ra.lo = LD(SAVE + 0x50);
    s8.lo = LD(SAVE + 0x48);
    sp.lo = LD(SAVE + 0x40);
    s7.lo = LD(SAVE + 0x38);
    s6.lo = LD(SAVE + 0x30);
    s5.lo = LD(SAVE + 0x28);
    s4.lo = LD(SAVE + 0x20);
    s3.lo = LD(SAVE + 0x18);
    s2.lo = LD(SAVE + 0x10);
    s1.lo = LD(SAVE + 0x8);
    s0.lo = LD(SAVE + 0x0);
}

}  // namespace

// The pass 0x4a2198: the packet cursor noted (0x1e0e60) and moved past the pass's tag, the relight list's word (0x1d4bb0), the
// data cache flushed; the cull; the relight list sent back from the scratchpad (0x40bde0: 0x40 qw from 0x3200 to 0x23a070) and the
// relight packets (0x4a1f88). The registers as the generated pass hands them to its callees and back.
bool shrub_pass(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0,
                float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19, eer::TrRet& out) {
    using eer::g_xr;
    if (g_shrub_callee[0] == nullptr || g_shrub_callee[1] == nullptr || eer::spr_at(SPR) == nullptr) return false;
    S.in();
    if (!S.live) return false;
    // the pass's registers (the generated pass: a0..t3 its arguments, the others from the exchange)
    Q128 zero, at = g_xr[1], v0, v1 = g_xr[3], a0, a1, a2, a3, t0, t1, t2, t3, t4 = g_xr[12], t5 = g_xr[13], t6 = g_xr[14], t7 = g_xr[15], s0 = g_xr[16],
               s1 = g_xr[17], s2 = g_xr[18], s3 = g_xr[19], s4 = g_xr[20], s5 = g_xr[21], s6 = g_xr[22], s7 = g_xr[23], t8 = g_xr[24], t9 = g_xr[25], sp,
               s8 = g_xr[30], ra;
    a0.lo = a0_in;
    a1.lo = a1_in;
    a2.lo = a2_in;
    a3.lo = a3_in;
    t0.lo = t0_in;
    t1.lo = t1_in;
    t2.lo = t2_in;
    t3.lo = t3_in;
    set32(sp, ee_stack_alloc(16) + 16);
    set32(v0, LW(LV(0x001e10e8u)));
    set32(sp, sp.w() + -0x10);
    set32(v1, LW(0x001d4bb4u));
    a0.lo = zero.lo + zero.lo;
    SW(LV(0x001e0e60u), v0.w());
    set32(v0, v0.w() + 0x10);
    SD(sp.w() + 0x0, ra.lo);
    set32(at, 0x001d0000u);
    SW(0x001d4bb0u, v1.w());
    SW(LV(0x001e10e8u), v0.w());
    set32(ra, LV(0x004a21d0u));
    set32(v0, static_cast<uint32_t>(sys_flush_cache(a0.w(), a1.w(), a2.w(), a3.w(), t0.w())));
    set32(ra, LV(0x004a21d8u));
    // the cull
    {
        Cull c;
        c.at = at;
        c.v1 = v1;
        c.a0.lo = a0.lo;
        c.a1.lo = a1.lo;
        c.a2.lo = a2.lo;
        c.a3.lo = a3.lo;
        c.t0.lo = t0.lo;
        c.t1.lo = t1.lo;
        c.t2.lo = t2.lo;
        c.t3.lo = t3.lo;
        c.t4 = t4;
        c.t5 = t5;
        c.t6 = t6;
        c.t7 = t7;
        c.s0 = s0;
        c.s1 = s1;
        c.s2 = s2;
        c.s3 = s3;
        c.s4 = s4;
        c.s5 = s5;
        c.s6 = s6;
        c.s7 = s7;
        c.t8 = t8;
        c.t9 = t9;
        c.sp = sp;
        c.s8 = s8;
        c.ra = ra;
        c.resume_records = LV(0x004a2820u);
        c.resume_clipped = LV(0x004a36e8u);
        native::observed(native::Pass::Shrub);
        c.setup();
        c.classes();
        if (!native::marker_only) {
            c.faded();
            c.billboards();
            c.clipped();
        }
        c.finish();
        S.out();
        g_xr[1] = c.at;
        g_xr[3] = c.v1;
        g_xr[4] = c.a0;
        g_xr[5] = c.a1;
        g_xr[6] = c.a2;
        g_xr[7] = c.a3;
        g_xr[8] = c.t0;
        g_xr[9] = c.t1;
        g_xr[10] = c.t2;
        g_xr[11] = c.t3;
        g_xr[12] = c.t4;
        g_xr[13] = c.t5;
        g_xr[14] = c.t6;
        g_xr[15] = c.t7;
        g_xr[16] = c.s0;
        g_xr[17] = c.s1;
        g_xr[18] = c.s2;
        g_xr[19] = c.s3;
        g_xr[20] = c.s4;
        g_xr[21] = c.s5;
        g_xr[22] = c.s6;
        g_xr[23] = c.s7;
        g_xr[24] = c.t8;
        g_xr[25] = c.t9;
        g_xr[29] = c.sp;
        g_xr[30] = c.s8;
        g_xr[31] = c.ra;
        v0.lo = c.v0.lo;
    }
    // (the pass reads back the cull's registers it hands on)
    at = g_xr[1];
    v1 = g_xr[3];
    a3 = g_xr[7];
    t0 = g_xr[8];
    t1 = g_xr[9];
    t2 = g_xr[10];
    t3 = g_xr[11];
    t4 = g_xr[12];
    t5 = g_xr[13];
    t6 = g_xr[14];
    t7 = g_xr[15];
    t8 = g_xr[24];
    t9 = g_xr[25];
    // the relight list back to RAM (0x40bde0)
    set32(a0, LV(0x0023a070u));
    set32(a1, zero.w() + 0x3200);
    set32(a2, zero.w() + 0x40);
    set32(ra, LV(0x004a21ecu));
    g_xr[1] = at;
    g_xr[3] = v1;
    float fr0 = f0;
    {
        const eer::TrRet r = g_shrub_callee[0](a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr0, f12, f13, f14, f15, f16, f17, f18, f19);
        v0.lo = r.v0;
        fr0 = r.f0;
    }
    at = g_xr[1];
    v1 = g_xr[3];
    // the relight packets (0x4a1f88)
    set32(ra, LV(0x004a21f4u));
    g_xr[1] = at;
    g_xr[3] = v1;
    g_xr[12] = t4;
    g_xr[13] = t5;
    g_xr[14] = t6;
    g_xr[15] = t7;
    g_xr[24] = t8;
    g_xr[25] = t9;
    {
        const eer::TrRet r = g_shrub_callee[1](a0.lo, a1.lo, a2.lo, a3.lo, t0.lo, t1.lo, t2.lo, t3.lo, fr0, f12, f13, f14, f15, f16, f17, f18, f19);
        v0.lo = r.v0;
        fr0 = r.f0;
    }
    ra.lo = LD(sp.w() + 0x0);
    set32(sp, sp.w() + 0x10);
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
    g_xr[19] = s3;
    g_xr[20] = s4;
    g_xr[21] = s5;
    g_xr[22] = s6;
    g_xr[23] = s7;
    g_xr[24] = t8;
    g_xr[25] = t9;
    g_xr[30] = s8;
    ee_stack_free(16);
    out = eer::TrRet{v0.lo, fr0};
    return true;
}

}  // namespace rac3::world_hand
