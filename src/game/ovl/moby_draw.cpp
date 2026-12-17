// Level 1's moby draw loop, ported by hand from rac1-native-game's moby_draw.cpp (see moby_draw.h) and adapted to RAC3's
// code (0x43ea78..0x4404b4, 1680 words against rac1's 1288). Hand-written assembly kept in its control flow (labels by
// address, the branches' delay slots resolved in place): its VU0 macro operations through vu0_macro.h (the generated
// code's semantics, flags and all), its GPRs as the 128-bit registers they are (the loop parks values in the upper halves
// of s4 / s5 / s6 / s7 / sp / ra), its scratchpad transfers (toSPR the light block, fromSPR each skinning record) by the
// DMAC's registers as the original writes them. The caller's s0..s8, sp and ra are kept on the scratchpad's top
// (0x70003fa8..0x70003ff8) while sp, s8 and ra serve the loop, as the original keeps them.
//
// Scratchpad while it runs (RAC3's places; rac1's in brackets): 0x0000 the light block (toSPR from *(0x1dfef4), then the
// sets from 0x1f17c0 at 0x2000) [0x2000], 0x2000 + 0x40 n the directional light sets, 0x2400 the point lights (packed in
// place), 0x0400 / 0x0800 the zones' point light masks and lights, 0x3400 the point lights reaching the moby [0x2500],
// 0x2600 per-class LOD counters, 0x2800 / 0x2c00 the skinning record's two buffers, 0x1000 the deferred mobys (0x10 each,
// to 0x1800; 0x1800 their sorting) [0x3000], 0x3300 the shadow table (0x1e00f0) [0x3300], 0x3800 the visibility masks
// (0x1ea8c0) [0x3800], 0x3a00 per-group nearest depths, 0x3e00 / 0x3e04 the end list's cursor and limit (0x21f260..),
// 0x3e80.. / 0x3f00.. / 0x3f60 the chain templates [0x3e80 / 0x3f00 / 0x3f40].
//
// What differs from rac1's (besides the moves above): the moby record's fields +0x68 / +0x6c / +0x72 / +0x73 / +0x84 /
// +0x88 are +0x58 / +0x5c / +0x62 / +0x63 / +0x70 / +0x74, the class +0x24 the same; the loop's mode (a3) has a second
// bit (ra's upper half: a moby's +0x31 kept when it is not drawn); +0x23 < 8 (the fade) is not drawn; the light sets'
// colours are clamped at 0 (pmaxw) and a second-pass moby's GS state differs (+0x34 & 0x2000: a chain of references to
// the record, 0x43f910); point lights from the zones' grid (+0x7e & 1, 0x440330); a moby with +0x7c < 0 takes its
// packets per bit of +0x7c (0x43fba0, the class's +0x2c sub-meshes); the moby's chain end recorded into the end list
// 0x21f260 (+0x40 < 0: 0x43ffd8); the drop shadows' records at 0x21f0e0 with the moby's +0x70 / +0x74 / +0xbd and the
// table's direction (or the moby's own, +0xbd < 0); the last flag of 0x1dbce0 (|= 8 when no moby took the fade path).
#include <game/ovl/moby_draw.h>

#include <cstring>

#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <game/ovl/vu0_macro.h>
#include <game/render/render_frame_window.h>
#include <runtime/vu/vu0.h>

namespace rac3 {

const uint32_t* (*g_view_own_cull)() = nullptr;
void (*g_zones_wrap)(void (*make)()) = nullptr;

// orig: (host) the observer of the draw loop (moby_draw.h); null: nothing
MobyDrawObserver g_moby_draw_observer = nullptr;

namespace {
using eer::Q128;
using eer::neg;
using eer::set32;
using eer::lbu_;
using eer::lhu_;
using eer::lw_;
using eer::ld_;
using eer::sb_;
using eer::sh_;
using eer::sw_;

// orig: (none) (host, M7) the draw loop's side test (vf7 = vf20.xy z - (|p.xy| - vf22.xy r): negative off the screen's sides) done
// again on VU0 with the game's own constants (g_view_own_cull), the registers and flags it uses put back; false when the window
// is not open or the moby is inside the game's own view
// (`moby` is for a drawn camera not at the game's place, a vid-comic's stage end: the moby's place seen from the game's)
bool moby_outside_own(uint32_t moby) {
    const uint32_t* own = g_view_own_cull();
    if (own == nullptr) return false;
    if (own[12] != 0) {  // (a zone the game's own camera does not see)
        const uint32_t zone = lbu_(moby + 0x37);
        if ((lbu_(moby + 0x36) & (own[13 + zone / 4] >> (8 * (zone % 4))) & 0xff) == 0) return true;
    }
    VUState& st = vu0::global().st;
    const VUVector k20 = st.vf[20], k22 = st.vf[22], r5 = st.vf[5], r6 = st.vf[6], r7 = st.vf[7], r8 = st.vf[8], r2 = st.vf[2], acc = st.acc;
    const uint32_t mac = st.macflag, stat = st.statusflag, macv = st.mac_visible, statv = st.status_visible;
    std::memcpy(&st.vf[20], own, 16);
    std::memcpy(&st.vf[22], own + 4, 16);
    if (own[12] != 0) {
        std::memcpy(&st.vf[5], own + 8, 16);
        vu0m::lqc2(2, moby);
        vu0m::sub<vu0m::XYZ, 2, 2, 5>();
        vu0m::mulabc<vu0m::XYZ, 25, 2, vu0m::x>();
        vu0m::maddabc<vu0m::XYZ, 26, 2, vu0m::y>();
        vu0m::maddbc<vu0m::XYZ, 2, 27, 2, vu0m::z>();
        vu0m::abs<vu0m::XY, 2, 2>();
    }
    vu0m::mulbc<vu0m::XY, 8, 22, 1, vu0m::w>();
    vu0m::mulbc<vu0m::XY, 5, 20, 2, vu0m::z>();
    vu0m::sub<vu0m::XY, 6, 2, 8>();
    vu0m::sub<vu0m::XY, 7, 5, 6>();
    const bool out = (st.vf[7].u[0] >> 31) != 0 || (st.vf[7].u[1] >> 31) != 0;
    st.vf[20] = k20;
    st.vf[22] = k22;
    st.vf[5] = r5;
    st.vf[6] = r6;
    st.vf[7] = r7;
    st.vf[8] = r8;
    st.vf[2] = r2;
    st.acc = acc;
    st.macflag = mac;
    st.statusflag = stat;
    st.mac_visible = macv;
    st.status_visible = statv;
    return out;
}
// orig: (none) (host) off the drawn picture's sides but in the game's own view (a drawn camera not at the game's place)
bool moby_only_own(uint32_t moby) {
    if (g_view_own_cull == nullptr) return false;
    const uint32_t* own = g_view_own_cull();
    return own != nullptr && own[12] != 0 && !moby_outside_own(moby);
}
using eer::sd_;
using eer::lq;
using eer::sq;
using namespace vu0m;

constexpr uint32_t SPR = 0x70000000u;
const Q128 zero{};
// orig: (helper) LB / LH: the byte / halfword sign-extended
uint32_t lb32(uint32_t a) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(lbu_(a)))); }
uint32_t lh32(uint32_t a) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(lhu_(a)))); }
// orig: (helper) SLTI
uint64_t slti(const Q128& r, int64_t k) { return static_cast<int64_t>(r.lo) < k ? 1u : 0u; }
bool gtz(const Q128& r) { return static_cast<int64_t>(r.lo) > 0; }
bool lez(const Q128& r) { return static_cast<int64_t>(r.lo) <= 0; }
// orig: (helper) the DMA tag + VIF FLUSHA closing a chain part (rac1 chain_flush)
void chain_flush(Q128& sp, Q128& t) {
    sq(sp.w(), zero);
    set32(t, 0x10000000u);
    sw_(sp.w(), t.w());
    set32(t, 0x13000000u);
    sw_(sp.w() + 0xc, t.w());
    set32(sp, sp.w() + 0x10);
}
// orig: (helper) MULT rd, rs, rt: LO / HI the product's halves, rd = LO
void mult(Q128& rd, const Q128& rs, const Q128& rt, Q128& lo, Q128& hi) {
    const int64_t p = static_cast<int64_t>(static_cast<int32_t>(rs.w())) * static_cast<int32_t>(rt.w());
    set32(lo, static_cast<uint32_t>(p));
    set32(hi, static_cast<uint32_t>(static_cast<uint64_t>(p) >> 32));
    rd.lo = lo.lo;
}
// orig: (helper) the scratchpad's fromSPR channel (D8) idle
void spr_from_wait(Q128& v0, const Q128& at) {
    do {
        set32(v0, lw_(at.w()));
        v0.lo &= 0x100;
    } while (v0.lo != 0);
}
}  // namespace

// orig: 0x0043ea78
void moby_draw_loop(OrigRegs& r) {
    // the registers: those the original reads from its caller (s0..s8, sp, ra, and at / v1 / t4..t9 as the caller left
    // them), its arguments' lower halves; v0 none
    Q128 at = r.r[R_AT], v0{}, v1 = r.r[R_V1], a0 = r.r[R_A0], a1 = r.r[R_A1], a2 = r.r[R_A2], a3 = r.r[R_A3];
    Q128 t0 = r.r[R_T0], t1 = r.r[R_T1], t2 = r.r[R_T2], t3 = r.r[R_T3], t4 = r.r[R_T4], t5 = r.r[R_T5], t6 = r.r[R_T6], t7 = r.r[R_T7];
    Q128 s0 = r.r[R_S0], s1 = r.r[R_S1], s2 = r.r[R_S2], s3 = r.r[R_S3], s4 = r.r[R_S4], s5 = r.r[R_S5], s6 = r.r[R_S6], s7 = r.r[R_S7];
    Q128 t8 = r.r[R_T8], t9 = r.r[R_T9], sp = r.r[R_SP], s8 = r.r[R_S8], ra = r.r[R_RA], lo{}, hi{};
    float f10 = 0.0f, f11 = 0.0f, f12 = r.fa[0];
    uint32_t chain_begin = 0;  // (host) where the moby's chain parts begin, for the observer

    // the caller's registers on the scratchpad's top
    set32(at, SPR);
    sd_(SPR + 0x3ff8, ra.lo);
    sd_(SPR + 0x3ff0, s8.lo);
    sd_(SPR + 0x3fe8, sp.lo);
    sd_(SPR + 0x3fe0, s7.lo);
    sd_(SPR + 0x3fd8, s6.lo);
    sd_(SPR + 0x3fd0, s5.lo);
    sd_(SPR + 0x3fc8, s4.lo);
    sd_(SPR + 0x3fc0, s3.lo);
    sd_(SPR + 0x3fb8, s2.lo);
    sd_(SPR + 0x3fb0, s1.lo);
    sd_(SPR + 0x3fa8, s0.lo);
    set32(s8, a0.w() - 0x100);  // the moby before the first
    set32(s5, a2.w() << 8);
    set32(t9, a1.w());  // the ring
    set32(s5, s5.w() + a0.w());  // the list's end
    set32(ra, 0);
    set32(at, 0x2c00);
    v0.lo = a3.lo & 1;
    v1.lo = a3.lo & 2;
    if (v0.lo != 0) ra.lo = at.lo;  // the pass (bit 0): the drop-shadow mobys deferred
    set32(t2, 0x10000000);
    ra = eer::pcpyld(v1, ra);  // ra's upper half: bit 1, the drawn flag +0x31 kept
    qmtc2<0>(zero);
    // the light block toSPR: *(0x1dfef0) + 0x80 quadwords from *(0x1dfef4) to the scratchpad's start
    set32(v1, LV(0x001dfef0));
    set32(v0, LV(0x001dfef4));
    set32(v1, lw_(LV(0x001dfef0)));
    t2.lo |= 0xd400;
    set32(v0, lw_(LV(0x001dfef4)));
    sw_(t2.w() + 0x10, v0.w());
    set32(v0, 0);
    sw_(t2.w() + 0x80, v0.w());
    set32(v0, v1.w() + 0x80);
    sw_(t2.w() + 0x20, v0.w());
    v0.lo = 0x100;
    sw_(t2.w(), v0.w());
    set32(s6, SPR);
    set32(at, lw_(LV(0x001e0130)));  // the end list's cursor and limit
    set32(v0, LV(0x0021f360));
    sw_(s6.w() + 0x3e00, at.w());
    sw_(s6.w() + 0x3e04, v0.w());
    set32(v0, s6.w() + 0x2800);
    set32(at, s6.w() + 0x2600);
    do {  // the LOD counters cleared
        sq(at.w(), zero);
        sq(at.w() + 0x10, zero);
        sq(at.w() + 0x20, zero);
        sq(at.w() + 0x30, zero);
        set32(at, at.w() + 0x40);
    } while (at.lo != v0.lo);
    set32(v0, s6.w() + 0x3800);  // the visibility masks
    set32(at, LV(0x001ea8c0));
    set32(v1, v0.w() + 0x80);
    do {
        a0 = lq(at.w());
        a1 = lq(at.w() + 0x10);
        sq(v0.w(), a0);
        set32(at, at.w() + 0x20);
        sq(v0.w() + 0x10, a1);
        set32(v0, v0.w() + 0x20);
    } while (v0.lo != v1.lo);
    set32(v0, s6.w() + 0x3300);  // the shadow table
    set32(at, LV(0x001e00f0));
    set32(v1, v0.w() + 0x40);
    do {
        a0 = lq(at.w());
        a1 = lq(at.w() + 0x10);
        sq(v0.w(), a0);
        set32(at, at.w() + 0x20);
        sq(v0.w() + 0x10, a1);
        set32(v0, v0.w() + 0x20);
    } while (v0.lo != v1.lo);
    do {
        set32(v0, lw_(t2.w()));
        v0.lo &= 0x100;
    } while (v0.lo != 0);
    // the light sets toSPR: 0x50 quadwords from 0x1f17c0 to 0x2000
    set32(t2, 0x10000000);
    set32(v0, LV(0x001f17c0));
    t2.lo |= 0xd400;
    sw_(t2.w() + 0x10, v0.w());
    set32(v0, 0x2000);
    sw_(t2.w() + 0x80, v0.w());
    set32(v0, 0x50);
    sw_(t2.w() + 0x20, v0.w());
    v0.lo = 0x100;
    sw_(t2.w(), v0.w());
    set32(sp, lw_(LV(0x001e10e8)));  // sp: the frame packet's cursor, its upper half the packet buffer's limit
    addbc<X, 11, 0, 0, w>();
    at = lq(LV(0x001da0e0));
    subbc<Y, 11, 0, 0, w>();
    set32(v0, lw_(LV(0x001e10ec)));
    sp = eer::pcpyld(v0, sp);
    sq(s6.w() + 0x3f60, at);
    set32(at, lw_(LV(0x001d7b80)));
    set32(at, at.w() << 10);
    set32(s7, lw_(LV(0x001e00d0)));  // s7: the draw distance; its upper half 0x1d7b80 << 10 (the depth's limit)
    s7 = eer::pcpyld(at, s7);
    set32(at, 0x44800000);  // 1024 (vf1's other lanes: what at held)
    set32(v0, s6.w() + 0x1000);
    qmtc2<1>(at);
    s5 = eer::pcpyld(v0, s5);  // s5's upper half: the deferred mobys' end
    set32(at, LV(0x001e2900));
    lqc2(24, LV(0x001e2a40));  // the camera
    lqc2(25, LV(0x001e2900));  // the view rotation
    lqc2(26, LV(0x001e2910));
    lqc2(27, LV(0x001e2920));
    lqc2(28, LV(0x001e2940));  // the view matrix
    lqc2(29, LV(0x001e2950));
    lqc2(30, LV(0x001e2960));
    lqc2(31, LV(0x001e2970));
    mulbc<XYZ, 24, 24, 1, x>();
    set32(t8, s6.w() + 0x2c00);
    mulbc<W, 24, 0, 1, x>();
    set32(at, LV(0x001e7600));
    lqc2(19, LV(0x001e76a0));  // the projection block's culling planes
    lqc2(20, LV(0x001e76b0));
    lqc2(21, LV(0x001e77e0));
    lqc2(22, LV(0x001e77f0));
    lqc2(23, LV(0x001e7800));
    set32(v0, LV(0x002ef1c0));  // the colour fade's GS state templates to 0x3f00..
    v1 = lq(LV(0x002ef1c0));
    a0 = lq(LV(0x002ef1d0));
    a1 = lq(LV(0x002ef1e0));
    a2 = lq(LV(0x002ef1f0));
    a3 = lq(LV(0x002ef200));
    t0 = lq(LV(0x002ef210));
    sq(s6.w() + 0x3f00, v1);
    sq(s6.w() + 0x3f10, a0);
    sq(s6.w() + 0x3f20, a1);
    sq(s6.w() + 0x3f30, a2);
    sq(s6.w() + 0x3f40, a3);
    sq(s6.w() + 0x3f50, t0);
    at = lq(LV(0x001da0f0));  // the chain templates to 0x3e80..
    v0 = lq(LV(0x001da100));
    v1 = lq(LV(0x001da110));
    a0 = lq(LV(0x001da120));
    a1 = lq(LV(0x001da130));
    a2 = lq(LV(0x001da140));
    sq(s6.w() + 0x3e80, at);
    sq(s6.w() + 0x3e90, v0);
    sq(s6.w() + 0x3ea0, v1);
    sq(s6.w() + 0x3eb0, a0);
    sq(s6.w() + 0x3ec0, a1);
    sq(s6.w() + 0x3ed0, a2);
    at = lq(LV(0x001da150));
    a1.lo = 1;
    sq(s6.w() + 0x3ee0, at);
    f12 = eer::u2f(a1.w());  // (no moby took the fade path yet)
    // the chain's head: MSCAL 0, the VU1 set up (ref 0x1d9d80), the view matrices twice
    sq(sp.w(), zero);
    set32(at, 0x10000000);
    sw_(sp.w(), at.w());
    set32(at, 0x1400);
    sh_(sp.w() + 0xe, at.w());
    set32(at, 0);
    sh_(sp.w() + 0xc, at.w());
    set32(sp, sp.w() + 0x10);
    sq(sp.w(), zero);
    set32(at, LV(0x001d9d80));
    set32(v0, 0x30000000);
    sw_(sp.w() + 4, at.w());
    set32(v0, v0.w() + 4);
    sw_(sp.w(), v0.w());
    set32(sp, sp.w() + 0x10);
    v0 = lq(s6.w() + 0x3f60);
    sq(sp.w(), v0);
    set32(at, LV(0x001e7600));
    sq(sp.w() + 0x70, v0);
    set32(v0, 6);
    set32(v1, 0x123);
    sb_(sp.w(), v0.w());
    sb_(sp.w() + 0xe, v0.w());
    sb_(sp.w() + 0x70, v0.w());
    sb_(sp.w() + 0x7e, v0.w());
    sh_(sp.w() + 0xc, v1.w());
    set32(v1, 0x287);
    sh_(sp.w() + 0x7c, v1.w());
    set32(sp, sp.w() + 0xe0);
    a0 = lq(LV(0x001e7600));
    a1 = lq(LV(0x001e7610));
    a2 = lq(LV(0x001e7620));
    a3 = lq(LV(0x001e7630));
    t0 = lq(LV(0x001e7640));
    t1 = lq(LV(0x001e7650));
    sq(sp.w() - 0xd0, a0);
    sq(sp.w() - 0xc0, a1);
    sq(sp.w() - 0xb0, a2);
    sq(sp.w() - 0xa0, a3);
    sq(sp.w() - 0x90, t0);
    sq(sp.w() - 0x80, t1);
    sq(sp.w() - 0x60, a0);
    sq(sp.w() - 0x50, a1);
    sq(sp.w() - 0x40, a2);
    sq(sp.w() - 0x30, a3);
    sq(sp.w() - 0x20, t0);
    sq(sp.w() - 0x10, t1);
    do {
        set32(v0, lw_(t2.w()));
        v0.lo &= 0x100;
    } while (v0.lo != 0);
    // the point lights: the ones set (+0x10 non-zero) packed, w = 1 / (radius / 1024), the position scaled by 1024
    set32(at, 0x44800000);
    qmtc2<3>(at);
    set32(at, 0x3a800000);
    qmtc2<4>(at);
    set32(at, s6.w() + 0x2400);
    set32(v0, s6.w() + 0x2500);
    set32(v1, s6.w() + 0x2400);
    set32(a0, 0);
    for (;;) {
        const bool end = at.lo == v0.lo;
        a1.lo = ld_(at.w() + 0x10);
        if (end) break;
        const bool unset = a1.lo == 0;
        set32(at, at.w() + 0x20);
        if (unset) continue;
        lqc2(1, at.w() - 0x10);
        lqc2(2, at.w() - 0x20);
        div<4, x, 1, w>();
        mulbc<XYZW, 1, 1, 3, x>();
        sqc2(v1.w() + 0x10, 1);
        mulq<W, 2, 0>();
        sqc2(v1.w(), 2);
        set32(a0, a0.w() + 1);
        set32(v1, v1.w() + 0x20);
    }
    s6 = eer::pcpyld(a0, s6);  // s6's upper half: the point lights' count

L_43ee70: {  // the next moby (0x100 bytes each)
    set32(v0, lh32(s8.w() + 0x132));
    set32(s8, s8.w() + 0x100);
    const bool end = s8.lo == s5.lo;
    lqc2(1, s8.w());
    if (end) goto L_43fa88;
}
    set32(at, lb32(s8.w() + 0x20));
    v0 = eer::pminw(v0, s7);  // the draw distance: the smaller of the moby's +0x32 and s7
    v0.lo <<= 42;
    sub<XYZ, 2, 1, 24>();
    {
        const bool c = neg(at);  // +0x20 < 0: not drawn (-1: the list's end)
        qmtc2<4>(v0);
        if (c) goto L_43fa78;
    }
    mulbc<XY, 3, 11, 1, w>();
    itof0<Y, 19, 4>();
    a2.lo = lbu_(s8.w() + 0x37);
    mulabc<XYZ, 25, 2, x>();
    a3.lo = lbu_(s8.w() + 0x36);
    maddabc<XYZ, 26, 2, y>();
    set32(a2, a2.w() + s6.w());
    maddbc<XYZ, 2, 27, 2, z>();
    a2.lo = lbu_(a2.w() + 0x3800);  // the zone's visibility mask
    subbc<Y, 19, 19, 1, w>();
    t0.lo = lbu_(s8.w() + 0x31);
    mulbc<XY, 8, 22, 1, w>();
    a3.lo &= a2.lo;
    {
        const bool c = a3.lo == 0;  // not in a visible zone
        t6.lo = lhu_(s8.w() + 0x34);
        if (c) goto L_43fa60;
    }
    addbc<XY, 1, 3, 2, z>();
    a3.lo = lbu_(s8.w() + 0x22);
    mulbc<XY, 5, 20, 2, z>();
    v0.lo = t6.lo & 0x81;
    {
        const bool c = v0.lo != 0;  // hidden
        abs<XY, 2, 2>();
        if (c) goto L_43fa60;
    }
    mulbc<XY, 7, 8, 22, z>();
    set32(t1, a3.w() << 1);
    sub<XY, 3, 19, 1>();
    t2.lo = lbu_(s8.w() + 0x23);
    mul<XY, 9, 5, 21>();
    set32(a3, a3.w() << 2);
    sub<XY, 6, 2, 8>();
    t2.lo = slti(t2, 8);
    add<XY, 8, 2, 7>();
    set32(a1, 0x40000000);
    sub<XY, 4, 1, 23>();
    a1.lo += a1.lo;
    {
        const bool c = t2.lo != 0;  // faded out (+0x23 < 8)
        max<Z, 1, 0, 2>();
        if (c) goto L_43fa60;
    }
    qmfc2<3>(at);
    a2.lo = t6.lo & ra.lo;
    sub<XY, 7, 5, 6>();
    set32(s3, 0xa);
    sub<XY, 8, 9, 8>();
    v0.lo = at.lo << 32;
    {
        const bool c = neg(at);  // above the draw distance
        qmfc2<4>(a0);
        if (c) goto L_43fa60;
    }
    {
        const bool c = !neg(v0);  // behind the camera
        mr32<XY, 1, 1>();
        if (c) goto L_43fa60;
    }
    {
        const bool c = a2.lo != 0;  // a drop-shadow moby of the pass: deferred
        qmfc2<7>(v0);
        if (c) goto L_43fd80;
    }
    qmfc2<8>(v1);
    a0.lo ^= a1.lo;
    {
        const bool c = neg(v0);  // off the screen's sides
        v0.lo <<= 32;
        if (c) goto L_sides;
    }
    {
        const bool c = neg(v0);
        ftoi0<XY, 1, 1>();
        if (c) goto L_sides;
    }
    v1.lo |= a0.lo;
    ftoi0<Y, 3, 3>();
    {
        const bool c = neg(v1);  // crossing the guard band: the clipping program
        v1.lo <<= 32;
        if (c) goto L_43ef90;
    }
    if (neg(v1)) goto L_43ef90;
    set32(s3, 0xe);
L_43ef90: {
    const bool c = t0.lo != 0;
    set32(at, 1);
    // (host, M7: the widened view) a moby drawn only because the view is wider than the game's: its drawn flag as the game's 4:3
    // view leaves it (L_43fa60's: cleared unless the mode keeps it), the side test done again with the game's own constants
    if (g_view_own_cull != nullptr && moby_outside_own(s8.w())) {
        if (c && !gtz(eer::pcpyud(ra, zero))) sb_(s8.w() + 0x31, 0);
    } else if (!c) {
        sb_(s8.w() + 0x31, at.w());  // drawn this frame
    }
}

L_43efa0:  // the moby drawn (rac1 L_255e48)
    chain_begin = sp.w();
    lqc2(18, s8.w() + 0x10);
    set32(a3, a3.w() + s6.w());
    set32(at, lw_(a3.w() + 0x3a00));
    set32(v0, 0x14000000);
    set32(a0, lw_(s8.w() + 0x2c));
    s3.lo |= v0.lo;
    set32(s2, 2);
    qmfc2<1>(v0);
    mulbc<XYZ, 18, 18, 24, w>();
    t8.lo ^= 0x400;  // the other record buffer
    qmtc2<10>(a0);
    v0 = eer::pminw(v0, at);
    sw_(a3.w() + 0x3a00, v0.w());  // the group's nearest depth
    t2.lo = ld_(s8.w() + 0x38);
    qmfc2<3>(at);
    sub<XYZ, 18, 18, 24>();
    v1.lo = lbu_(s8.w() + 0x23);
    at.lo >>= 39;
    set32(v0, 0x80);
    at = eer::pminw(at, v0);
    qmtc2<0>(zero);
    {
        Q128 none;  // (mult at,v1: LO / HI only)
        mult(none, at, v1, lo, hi);
    }
    set32(a0, 0x47800000);
    sq(t8.w() + 0x40, zero);
    t6.lo &= 0x2208;
    sq(t8.w() + 0x50, zero);
    at.lo = slti(at, 0x80);
    sq(t8.w() + 0x60, zero);
    set32(at, at.w() << 3);
    sq(t8.w() + 0x70, zero);
    t6.lo |= at.lo;  // + 8: the fade
    sq(t8.w() + 0x80, zero);
    a0 = eer::pextlw(a0, a0);
    sq(t8.w() + 0x90, zero);
    a0 = eer::pextlw(a0, a0);
    at.lo = lo.lo;
    sq(t8.w() + 0xa0, zero);
    set32(at, at.w() >> 7);
    v0.lo = t2.lo >> 32;
    set32(v1, at.w() << 24);
    f10 = eer::u2f(at.w());
    v0 = eer::por(v0, v1);
    qmtc2<0>(zero);
    v0 = eer::pextlb(zero, v0);
    qmtc2<0>(zero);
    v0 = eer::pextlh(zero, v0);
    qmtc2<0>(zero);
    v0 = eer::por(v0, a0);
    qmtc2<0>(zero);
    sq(t8.w() + 0xb0, v0);  // the colour: +0x3c's bytes, the alpha scaled by the fade, as floats 65536 + byte
    at = eer::pcpyud(sp, zero);
    lqc2(15, s8.w() + 0xc0);
    lqc2(16, s8.w() + 0xd0);
    set32(at, at.w() - sp.w());
    {
        const bool c = neg(at);  // the packet buffer full
        lqc2(17, s8.w() + 0xe0);
        if (c) goto L_43fa88;
    }
    // the inverse rotation (negated transpose) for the lights, the model-to-view matrix
    sub<X, 12, 0, 15>();
    sub<Y, 13, 0, 16>();
    sub<Z, 14, 0, 17>();
    subbc<X, 13, 0, 15, y>();
    subbc<X, 14, 0, 15, z>();
    subbc<Y, 12, 0, 16, x>();
    subbc<Y, 14, 0, 16, z>();
    subbc<Z, 12, 0, 17, x>();
    subbc<Z, 13, 0, 17, y>();
    mulbc<XYZ, 15, 15, 10, x>();
    mulbc<XYZ, 16, 16, 10, x>();
    mulbc<XYZ, 17, 17, 10, x>();
    mulabc<XYZW, 28, 15, x>();
    maddabc<XYZW, 29, 15, y>();
    maddabc<XYZW, 30, 15, z>();
    maddbc<XYZW, 15, 31, 15, w>();
    mulabc<XYZW, 28, 16, x>();
    maddabc<XYZW, 29, 16, y>();
    maddabc<XYZW, 30, 16, z>();
    maddbc<XYZW, 16, 31, 16, w>();
    mulabc<XYZW, 28, 17, x>();
    maddabc<XYZW, 29, 17, y>();
    maddabc<XYZW, 30, 17, z>();
    maddbc<XYZW, 17, 31, 17, w>();
    mulabc<XYZW, 28, 18, x>();
    maddabc<XYZW, 29, 18, y>();
    maddabc<XYZW, 30, 18, z>();
    maddbc<XYZW, 18, 31, 0, w>();
    set32(s1, lw_(s8.w() + 0x24));  // the class
    t7.lo = lbu_(s8.w() + 0x63);
    set32(t1, t1.w() + s6.w());
    at.lo = lbu_(s8.w() + 0x62);
    set32(t1, t1.w() + 0x2600);
    {
        const bool c = t7.lo != 0;
        qmfc2<1>(t0);
        if (c) goto L_440038;
    }
L_43f128:
    set32(v1, lw_(s8.w() + 0x44));
    a0 = eer::pcpyud(s7, zero);
    t0 = eer::pminw(t0, a0);
    set32(a0, lw_(s8.w() + 0x58));
    set32(at, at.w() << 10);
    set32(a1, lw_(s8.w() + 0x5c));
    t0 = eer::pmaxw(t0, zero);
    set32(a2, lw_(s8.w() + 0x50));
    set32(t0, t0.w());  // (sra t0,t0,0) the depth, 0..the limit
    set32(a3, lw_(s8.w() + 0x54));
    set32(at, t0.w() - at.w());
    sw_(t8.w() + 4, v1.w());
    sw_(t8.w() + 8, a2.w());
    sw_(t8.w() + 0xc, a3.w());
    {
        const bool c = gtz(at);  // past +0x62 << 10: the low detail model
        t3.lo = lw_(s8.w() + 0x40);
        if (c) goto L_43f190;
    }
L_43f170:
    t0.lo = lbu_(t1.w());
    s4 = eer::pcpyld(zero, s4);
    set32(at, 0);
    v0.lo = lbu_(s1.w() + 4);
    set32(t0, t0.w() + 1);
    a2.lo = lbu_(s1.w() + 8);
    sb_(t1.w(), t0.w());
    goto L_43f1b8;
L_43f190: {
    v0.lo = lbu_(s1.w() + 5);
    set32(a3, 1);
    const bool c = v0.lo == 0;  // no low detail packets
    t0.lo = lbu_(t1.w() + 1);
    if (c) goto L_43f170;
}
    at.lo = lbu_(s1.w() + 4);
    set32(t0, t0.w() + 1);
    a2.lo = lbu_(s1.w() + 9);
    sb_(t1.w() + 1, t0.w());
    s4 = eer::pcpyld(a3, s4);  // s4's upper half: the low detail model
L_43f1b8:
    set32(t4, t3.w() >> 16);
    set32(s4, lh32(s8.w() + 0x7c));
    set32(t0, lw_(s1.w() + 0x18));
    t4.lo &= 0xff;
    set32(t1, lw_(s1.w() + 0x14));
    set32(t5, t3.w() >> 24);
    set32(s1, lw_(s1.w()));
    sw_(t8.w(), v0.w());
    set32(at, at.w() << 4);
    sw_(t8.w() + 0x10, a2.w());
    set32(v0, v0.w() << 4);
    sw_(t8.w() + 0x14, t7.w());
    set32(s1, s1.w() + at.w());  // the mesh's packets s1..s0
    sw_(t8.w() + 0x18, t0.w());
    set32(s0, s1.w() + v0.w());
    sw_(t8.w() + 0x1c, t1.w());
    {
        const bool c = a2.lo == 0;  // not animated
        a2.lo = t3.lo & 0xff;
        if (c) goto L_43f260;
    }
    {
        const bool c = t4.lo != t5.lo;
        set32(a3, t3.w() >> 8);
        if (c) goto L_43f220;
    }
    a3.lo &= 0xff;
    set32(a2, a2.w() + 1);
    {
        const bool c = a2.lo != a3.lo;
        set32(a2, 0x400);
        if (!c) sh_(t8.w() + 0x12, a2.w());
    }
L_43f220:  // the two animation records +0x58 / +0x5c
    a2.lo = lhu_(a0.w() + 6);
    set32(a3, lw_(a0.w() + 8));
    set32(t0, lw_(a0.w() + 0xc));
    set32(a0, a0.w() + 0x10);
    sw_(t8.w() + 0x20, a0.w());
    sw_(t8.w() + 0x24, a2.w());
    sw_(t8.w() + 0x28, a3.w());
    sw_(t8.w() + 0x2c, t0.w());
    a2.lo = lhu_(a1.w() + 6);
    set32(a3, lw_(a1.w() + 8));
    set32(t0, lw_(a1.w() + 0xc));
    set32(a1, a1.w() + 0x10);
    sw_(t8.w() + 0x30, a1.w());
    sw_(t8.w() + 0x34, a2.w());
    sw_(t8.w() + 0x38, a3.w());
    sw_(t8.w() + 0x3c, t0.w());
L_43f260:
    t5.lo = lhu_(s8.w() + 0x34);
    set32(v1, t2.w() >> 16);
    set32(t3, lb32(s8.w() + 0x7e));
    at.lo = t2.lo & 0xf;
    v1.lo &= 0xff;
    set32(at, at.w() << 6);
    t5.lo &= 0x10;
    t4.lo = t3.lo & 1;
    {
        const bool c = v1.lo != 0;  // two light sets blended
        set32(at, at.w() + s6.w());
        if (c) goto L_43f308;
    }
    // one directional light set (+0x38): its directions into the moby's space, its colours clamped at 0
    lqc2(1, at.w() + 0x2010);
    lqc2(2, at.w() + 0x2030);
    mulabc<XYZW, 12, 1, x>();
    a0 = lq(at.w() + 0x2000);
    maddabc<XYZW, 13, 1, y>();
    a1 = lq(at.w() + 0x2020);
    a0 = eer::pmaxw(a0, zero);
    a1 = eer::pmaxw(a1, zero);
    maddbc<XYZW, 1, 14, 1, z>();
    sq(t8.w() + 0x70, a0);
    mulabc<XYZW, 12, 2, x>();
    sq(t8.w() + 0x80, a1);
    maddabc<XYZW, 13, 2, y>();
    set32(a0, lw_(at.w() + 0x200c));
    maddbc<XYZW, 2, 14, 2, z>();
    set32(a1, lw_(at.w() + 0x202c));
    sw_(t8.w() + 0xa0, a0.w());
    sw_(t8.w() + 0xa4, a1.w());
    qmfc2<1>(a0);
    qmfc2<2>(a2);
    sw_(t8.w() + 0x40, a0.w());
    a1.lo = a0.lo >> 32;
    sw_(t8.w() + 0x50, a1.w());
    a0 = eer::pcpyud(a0, a0);
    sw_(t8.w() + 0x60, a0.w());
    sw_(t8.w() + 0x44, a2.w());
    a3.lo = a2.lo >> 32;
    sw_(t8.w() + 0x54, a3.w());
    a2 = eer::pcpyud(a2, a2);
    sw_(t8.w() + 0x64, a2.w());
    goto L_43f450;
L_43f308:  // two sets blended by +0x3a / 4096, the directions renormalised
    set32(v1, v1.w() << 4);
    v0.lo = t2.lo & 0xf00;
    set32(a0, 0x1000);
    set32(v0, v0.w() >> 2);
    set32(a0, a0.w() - v1.w());
    set32(v0, v0.w() + s6.w());
    addbc<XYZ, 10, 0, 0, w>();
    v1 = eer::pcpyld(a0, v1);
    qmtc2<9>(v1);
    lqc2(1, at.w() + 0x2010);
    lqc2(2, at.w() + 0x2030);
    lqc2(3, at.w() + 0x2000);
    lqc2(4, at.w() + 0x2020);
    itof12<XZ, 9, 9>();
    lqc2(5, v0.w() + 0x2010);
    lqc2(6, v0.w() + 0x2030);
    lqc2(7, v0.w() + 0x2000);
    lqc2(8, v0.w() + 0x2020);
    mulbc<XYZ, 1, 1, 9, z>();
    mulbc<XYZ, 2, 2, 9, z>();
    mulbc<XYZW, 3, 3, 9, z>();
    mulbc<XYZW, 4, 4, 9, z>();
    mulbc<XYZ, 5, 5, 9, x>();
    mulbc<XYZ, 6, 6, 9, x>();
    mulbc<XYZW, 7, 7, 9, x>();
    mulbc<XYZW, 8, 8, 9, x>();
    add<XYZ, 1, 1, 5>();
    add<XYZ, 2, 2, 6>();
    add<XYZW, 3, 3, 7>();
    add<XYZW, 4, 4, 8>();
    mul<XYZ, 5, 1, 1>();
    mul<XYZ, 6, 2, 2>();
    max<XYZ, 3, 3, 0>();
    max<XYZ, 4, 4, 0>();
    addabc<X, 5, 5, y>();
    maddbc<X, 5, 10, 5, z>();
    addabc<X, 6, 6, y>();
    maddbc<X, 6, 10, 6, z>();
    rsqrt<0, w, 5, x>();
    sqc2(t8.w() + 0x70, 3);
    sqc2(t8.w() + 0x80, 4);
    mulabc<XYZW, 12, 1, x>();
    maddabc<XYZW, 13, 1, y>();
    maddbc<XYZW, 1, 14, 1, z>();
    set32(at, lw_(t8.w() + 0x7c));
    set32(v0, lw_(t8.w() + 0x8c));
    sw_(t8.w() + 0x7c, 0);
    sw_(t8.w() + 0x8c, 0);
    sw_(t8.w() + 0xa0, at.w());
    sw_(t8.w() + 0xa4, v0.w());
    waitq();
    mulq<XYZ, 1, 1>();
    rsqrt<0, w, 6, x>();
    mulabc<XYZW, 12, 2, x>();
    maddabc<XYZW, 13, 2, y>();
    maddbc<XYZW, 2, 14, 2, z>();
    qmfc2<1>(a0);
    sw_(t8.w() + 0x40, a0.w());
    a1.lo = a0.lo >> 32;
    sw_(t8.w() + 0x50, a1.w());
    a0 = eer::pcpyud(a0, a0);
    sw_(t8.w() + 0x60, a0.w());
    waitq();
    mulq<XYZ, 2, 2>();
    qmfc2<2>(a0);
    sw_(t8.w() + 0x44, a0.w());
    a1.lo = a0.lo >> 32;
    sw_(t8.w() + 0x54, a1.w());
    a0 = eer::pcpyud(a0, a0);
    sw_(t8.w() + 0x64, a0.w());
L_43f450: {  // the point lights reaching the moby (into 0x3400), summed into a third direction / colour
    set32(at, s6.w() + 0x3400);
    set32(a0, 0);
    lqc2(1, s8.w());
    v1 = eer::pcpyud(s6, zero);
    const bool c = v1.lo == 0;
    set32(t8, t8.w() + 0xc0);
    if (c) goto L_43f560;
}
    lqc2(2, s6.w() + 0x2410);
    set32(v0, s6.w() + 0x2400);
    sub<XYZ, 3, 2, 1>();
    addbc<XYZ, 6, 0, 0, w>();
    subbc<XYZ, 7, 0, 0, w>();
    for (;;) {
        const bool done = v1.lo == 0;
        mul<XYZ, 3, 3, 3>();
        if (done) break;
        mul<W, 4, 2, 2>();
        set32(v0, v0.w() + 0x20);
        lqc2(2, v0.w() + 0x10);
        set32(v1, v1.w() - 1);
        addabc<Y, 3, 3, x>();
        maddabc<Y, 6, 3, z>();
        maddbc<Y, 5, 7, 4, w>();
        maddbc<Y, 8, 0, 0, x>();
        sub<XYZ, 3, 2, 1>();
        qmfc2<5>(a1);
        sqrt<8, y>();
        if (gtz(a1)) continue;  // out of its radius
        lqc2(8, v0.w() - 0x10);
        lqc2(9, v0.w() - 0x20);
        sub<XYZ, 8, 1, 8>();
        nop();
        nop();
        mulq<W, 5, 0>();
        mulq<W, 9, 9>();
        nop();
        nop();
        div<0, w, 5, w>();
        sub<W, 9, 0, 9>();
        mulabc<XYZW, 12, 8, x>();
        maddabc<XYZW, 13, 8, y>();
        maddbc<XYZW, 8, 14, 8, z>();
        mulbc<XYZ, 9, 9, 9, w>();
        nop();
        mulq<XYZ, 8, 8>();
        nop();
        sqc2(at.w(), 9);
        set32(a0, a0.w() + 1);
        sqc2(at.w() + 0x10, 8);
        set32(at, at.w() + 0x20);
    }
L_43f560:
    if (t4.lo != 0) goto L_440330;  // (+0x7e & 1) the zones' point lights
L_43f568:
    {
        const bool c = a0.lo == 0;
        set32(at, 1);
        if (c) goto L_43f658;
    }
    {
        const bool c = a0.lo != at.lo;
        set32(at, s6.w() + 0x3400);
        if (c) goto L_43f5b0;
    }
    // one: its colour and direction as they are
    v0 = lq(at.w());
    v1 = lq(at.w() + 0x10);
    v0 = eer::pmaxw(v0, zero);
    qmtc2<0>(zero);
    sq(t8.w() - 0x30, v0);
    sw_(t8.w() - 0x24, 0);
    sw_(t8.w() - 0x78, v1.w());
    a0.lo = v1.lo >> 32;
    sw_(t8.w() - 0x68, a0.w());
    v1 = eer::pcpyud(v1, v1);
    sw_(t8.w() - 0x58, v1.w());
    goto L_43f658;
L_43f5b0:  // several: the colours summed, the directions weighted by a third of their colours' sum, renormalised
    add<XYZ, 1, 0, 0>();
    set32(v1, 0x3eaa0000);
    add<XYZ, 2, 0, 0>();
    qmtc2<5>(v1);
    addbc<Y, 5, 0, 0, w>();
    do {
        lqc2(3, at.w());
        mulbc<XYZ, 6, 3, 5, x>();
        lqc2(4, at.w() + 0x10);
        add<XYZ, 1, 1, 3>();
        set32(at, at.w() + 0x20);
        addabc<Y, 6, 6, x>();
        maddbc<Y, 6, 5, 6, z>();
        mulbc<XYZ, 4, 4, 6, y>();
        set32(a0, a0.w() - 1);
        add<XYZ, 2, 2, 4>();
    } while (a0.lo != 0);
    mul<XYZ, 3, 2, 2>();
    addabc<Y, 3, 3, x>();
    maddbc<Y, 3, 5, 3, z>();
    rsqrt<0, w, 3, y>();
    max<XYZ, 1, 1, 0>();
    waitq();
    mulq<XYZ, 2, 2>();
    sqc2(t8.w() - 0x30, 1);
    sw_(t8.w() - 0x24, 0);
    qmfc2<2>(v1);
    sw_(t8.w() - 0x78, v1.w());
    a0.lo = v1.lo >> 32;
    sw_(t8.w() - 0x68, a0.w());
    v1 = eer::pcpyud(v1, v1);
    sw_(t8.w() - 0x58, v1.w());
L_43f658: {
    const bool c = neg(t3);  // +0x7e < 0: the moby's chain end into the end list
    f11 = eer::u2f(t3.w());
    if (c) goto L_43ffd8;
}
L_43f660: {
    const bool c = t5.lo != 0;  // +0x34 & 0x10: the record's sub-mesh word
    t1 = lq(s6.w() + 0x3f60);
    if (c) goto L_440018;
}
L_43f668: {
    t2 = lq(s6.w() + 0x3e80);
    t3 = lq(s6.w() + 0x3e90);
    t4 = lq(s6.w() + 0x3ec0);
    const bool c = neg(s4);  // +0x7c < 0: the packets per bit of +0x7c
    t5 = lq(s6.w() + 0x3ed0);
    if (c) goto L_43fba0;
}
L_43f680: {  // the chain, a part per packet of the mesh (s1..s0, 0x10 each): the matrices (the first two parts), the
             // vertex data's references, the program call
    const bool c = lez(s2);
    at.lo = 0x8129;
    if (!c) {
        sq(sp.w(), t1);
        set32(s2, s2.w() - 1);
        sqc2(sp.w() + 0x10, 15);
        sqc2(sp.w() + 0x20, 16);
        sqc2(sp.w() + 0x30, 17);
        sqc2(sp.w() + 0x40, 18);
        sh_(sp.w() + 0xc, at.w());
        set32(sp, sp.w() + 0x50);
    }
}
    set32(at, lw_(s1.w() + 8));
    set32(v0, lw_(s1.w() + 0xc));
    set32(a2, sp.w() + 0x20);
    sq(sp.w(), t2);
    set32(at, at.w() << 4);
    sq(sp.w() + 0x10, t3);
    v1.lo = v0.lo & 0xff;
    at.lo |= v1.lo;
    set32(v1, v0.w() >> 24);
    sw_(t8.w(), at.w());
    set32(a0, v0.w() >> 8);
    sw_(t8.w() + 4, a2.w());
    a0.lo &= 0xff;
    sb_(sp.w() + 0xe, v1.w());
    set32(a1, v0.w() >> 16);
    sb_(sp.w() + 0x1e, v1.w());
    a1.lo &= 0xff;
    sh_(sp.w(), a0.w());
    set32(a0, a0.w() << 4);
    sh_(sp.w() + 0x10, a1.w());
    set32(a1, a1.w() << 4);
    set32(t8, t8.w() + 8);
    set32(a2, a2.w() + a1.w());
    sw_(sp.w() + 4, a2.w());
    set32(a2, a2.w() + a0.w());
    sw_(sp.w() + 0x14, a2.w());
    set32(sp, a2.w());
    v0.lo = ld_(s1.w());
    set32(s1, s1.w() + 0x10);
    sq(sp.w(), t4);
    set32(sp, sp.w() + 0x10);
    sw_(sp.w() - 0xc, v0.w());
    v1.lo = v0.lo >> 32;
    {
        const bool c = lez(s2);
        sh_(sp.w() - 0x10, v1.w());
        if (c) goto L_43f7f0;
    }
    {  // the first part of a faded / alpha-tested moby: its GS state
        const bool c = t6.lo == 0;
        set32(a1, eer::f2u(f11));
        if (c) goto L_43f7a0;
    }
    chain_flush(sp, v0);
    v0 = lq(s6.w() + 0x3f00);
    at.lo = t6.lo & 0x200;
    v1 = lq(s6.w() + 0x3f10);
    a2.lo = t7.lo & 0x2000;
    sq(sp.w(), v0);
    a0 = lq(s6.w() + 0x3f20);
    sq(sp.w() + 0x10, v1);
    {
        const bool c = at.lo != 0;
        a0.lo = 0x48;
        if (c) goto L_43f798;
    }
    {
        const bool c = a2.lo != 0;
        a0 = lq(s6.w() + 0x3f40);
        if (c) goto L_43f798;
    }
    a0 = lq(s6.w() + 0x3f30);
    set32(v1, v1.w() - 0x600);
    set32(a0, a0.w() + v1.w());
L_43f798:
    sq(sp.w() + 0x20, a0);
    set32(sp, sp.w() + 0x30);
L_43f7a0:
    a1.lo &= 8;
    set32(at, eer::f2u(f10));
    {
        const bool c = a1.lo == 0;  // (+0x7e & 8) the fade's alpha into the GS state
        v1 = lq(s6.w() + 0x3f50);
        if (c) goto L_43f7f0;
    }
    {
        const bool c = t6.lo != 0;
        a2 = lq(s6.w() + 0x3f00);
        if (!c) chain_flush(sp, v0);
    }
    v0 = lq(s6.w() + 0x3f10);
    at.lo <<= 32;
    sq(sp.w(), a2);
    v1.lo |= at.lo;
    sq(sp.w() + 0x10, v0);
    f12 = 0.0f;
    sq(sp.w() + 0x20, v1);
    set32(sp, sp.w() + 0x30);
L_43f7f0: {
    sq(sp.w(), t5);
    set32(sp, sp.w() + 0x10);
    const bool c = s1.lo != s0.lo;
    sh_(sp.w() - 4, s3.w());
    if (c) goto L_43f680;
}
L_43f800:
    if (s4.lo != 0) goto L_43fbc8;
    {  // the GS state put back
        const bool c = t6.lo == 0;
        set32(a1, eer::f2u(f11));
        if (c) goto L_43f860;
    }
    chain_flush(sp, v0);
    v0 = lq(s6.w() + 0x3f00);
    at.lo = t6.lo & 0x200;
    v1 = lq(s6.w() + 0x3f10);
    sq(sp.w(), v0);
    a0.lo = t6.lo & 0x2000;
    {
        const bool c = a0.lo != 0;  // a second-pass moby's state: its parts again, by reference to the record
        sq(sp.w() + 0x10, v1);
        if (c) goto L_43f910;
    }
    {
        const bool c = at.lo != 0;
        a0 = lq(s6.w() + 0x3f20);
        if (!c) a0 = lq(s6.w() + 0x3f30);
    }
    sq(sp.w() + 0x20, a0);
    set32(sp, sp.w() + 0x30);
L_43f860:
    {
        const bool c = a1.lo == 0;
        v1 = lq(s6.w() + 0x3f00);
        if (c) goto L_43f8a0;
    }
    {
        const bool c = t6.lo != 0;
        a2 = lq(s6.w() + 0x3f10);
        if (!c) chain_flush(sp, v0);
    }
    v0 = lq(s6.w() + 0x3f20);
    sq(sp.w(), v1);
    sq(sp.w() + 0x10, a2);
    sq(sp.w() + 0x20, v0);
    set32(sp, sp.w() + 0x30);
L_43f8a0: {
    const bool c = t7.lo != 0;  // (+0x63) the shadow mesh
    sd_(t8.w(), 0);
    if (c) goto L_440070;
}
    set32(at, 0x10000000);
    at.lo |= 0xd000;
    set32(t8, t8.w() + 0x10);
L_43f8b8: {  // the skinning record to the ring (fromSPR)
    for (;;) {
        set32(v0, lw_(at.w()));
        v0.lo &= 0x100;
        const bool busy = v0.lo != 0;
        a0.lo = t8.lo & 0x3ff;
        if (!busy) break;
    }
    sd_(t8.w() - 8, 0);
    t8.lo &= 0x2c00;
    set32(a0, a0.w() >> 4);
    sw_(at.w() + 0x80, t8.w());
    sw_(at.w() + 0x20, a0.w());
    const uint32_t qwords = a0.w();
    set32(a0, a0.w() << 4);
    sw_(at.w() + 0x10, t9.w());
    set32(v0, 0x100);
    sw_(at.w(), v0.w());
    if (g_moby_draw_observer != nullptr)  // (host)
        g_moby_draw_observer(s8.w(), chain_begin, sp.w(), t9.w(), SPR + t8.w(), qwords, static_cast<uint32_t>(s4.hi), neg(ra) ? 1u : 0u);
    set32(t9, t9.w() + a0.w());
    const bool c = !neg(ra);
    set32(t8, t8.w() + s6.w());
    if (c) goto L_43ee70;
    goto L_43fd30;
}

L_43f910:  // a second-pass moby's GS state: its parts again by reference to the record's (0x3000 qwc), the state
    t0.lo = t8.lo & 0x2c00;
    set32(t0, t0.w() + s6.w());
    set32(t0, t0.w() + 0xc0);
    set32(at, t8.w() - t0.w());
    set32(at, at.w() << 1);
    set32(sp, sp.w() - 0x10);
    set32(s1, s1.w() - at.w());
    set32(s2, 2);
    do {
        {
            const bool c = lez(s2);
            at.lo = 0x8129;
            if (!c) {
                sq(sp.w(), t1);
                set32(s2, s2.w() - 1);
                sqc2(sp.w() + 0x10, 15);
                sqc2(sp.w() + 0x20, 16);
                sqc2(sp.w() + 0x30, 17);
                sqc2(sp.w() + 0x40, 18);
                sh_(sp.w() + 0xc, at.w());
                set32(sp, sp.w() + 0x50);
            }
        }
        set32(v0, lw_(s1.w() + 0xc));
        set32(at, lw_(t0.w() + 4));
        set32(t0, t0.w() + 8);
        sq(sp.w(), t2);
        set32(v1, v0.w() >> 24);
        sq(sp.w() + 0x10, t3);
        set32(a0, v0.w() >> 8);
        sb_(sp.w() + 0xe, v1.w());
        a0.lo &= 0xff;
        sh_(sp.w(), a0.w());
        set32(a1, v0.w() >> 16);
        sw_(sp.w() + 0x14, at.w());
        a1.lo &= 0xff;
        sh_(sp.w() + 0x10, a1.w());
        set32(a1, a1.w() << 4);
        sb_(sp.w() + 0x1e, v1.w());
        set32(at, at.w() + a1.w());
        sw_(sp.w() + 4, at.w());
        at.lo = 0x3000;
        sh_(sp.w() + 0x12, at.w());
        set32(sp, sp.w() + 0x20);
        v0.lo = ld_(s1.w());
        set32(s1, s1.w() + 0x10);
        sq(sp.w(), t4);
        set32(sp, sp.w() + 0x10);
        sw_(sp.w() - 0xc, v0.w());
        v1.lo = v0.lo >> 32;
        {
            const bool c = lez(s2);
            sh_(sp.w() - 0x10, v1.w());
            if (!c) {
                chain_flush(sp, v0);
                v0 = lq(s6.w() + 0x3f00);
                v1 = lq(s6.w() + 0x3f10);
                a0 = lq(s6.w() + 0x3f40);
                sq(sp.w(), v0);
                sq(sp.w() + 0x10, v1);
                sq(sp.w() + 0x20, a0);
                a1.lo = 0x1001;
                sh_(sp.w() + 0x20, a1.w());
                set32(sp, sp.w() + 0x30);
            }
        }
        sq(sp.w(), t5);
        set32(sp, sp.w() + 0x10);
        sh_(sp.w() - 4, s3.w());
    } while (s1.lo != s0.lo);
    chain_flush(sp, v0);
    v0 = lq(s6.w() + 0x3f00);
    v1 = lq(s6.w() + 0x3f10);
    a0 = lq(s6.w() + 0x3f30);
    sq(sp.w(), v0);
    sq(sp.w() + 0x10, v1);
    sq(sp.w() + 0x20, a0);
    set32(sp, sp.w() + 0x30);
    goto L_43f860;

L_sides:  // (host) off the picture's sides: as L_43fa60, but for a moby the game's own view has: its flag as drawn
    if (moby_only_own(s8.w())) {
        at = eer::pcpyud(ra, zero);
        if (t0.lo == 0) sb_(s8.w() + 0x31, 1);
        goto L_43ee70;
    }
L_43fa60: {  // not drawn: its drawn flag cleared (unless the mode keeps it)
    const bool c = t0.lo == 0;
    at = eer::pcpyud(ra, zero);
    if (c) goto L_43ee70;
}
    if (gtz(at)) goto L_43ee70;
    sb_(s8.w() + 0x31, 0);
    goto L_43ee70;
L_43fa78:  // +0x20 < 0: -1 the list's end, else skipped
    set32(at, at.w() + 1);
    if (at.lo != 0) goto L_43ee70;
L_43fa88:
    if (gtz(ra)) goto L_43fc60;  // the deferred mobys after the first chain
L_43fa90: {  // the end: the deferred mobys' shadow words to 0x21f0e0 (count at 0x1e00e0), the end list's cursor, the
             // chain closed, the ring's terminator
    v0 = eer::pcpyud(s5, zero);
    set32(a0, LV(0x0021f0e0));
    set32(at, s6.w() + 0x1000);
    set32(v1, 0);
    while (at.lo != v0.lo) {
        a1.lo = ld_(at.w());
        set32(at, at.w() + 0x10);
        a2.lo = a1.lo >> 32;
        sd_(a0.w(), a1.lo);
        if (a2.lo != 0) {
            set32(a0, a0.w() + 8);
            set32(v1, v1.w() + 1);
        }
    }
    sw_(LV(0x001e00e0), v1.w());
    set32(at, lw_(s6.w() + 0x3e00));
    sw_(LV(0x001e0130), at.w());
    chain_flush(sp, at);
    sw_(LV(0x001e10e8), sp.w());
    set32(v1, t9.w());
    set32(at, SPR);
    ra.lo = ld_(SPR + 0x3ff8);
    s8.lo = ld_(SPR + 0x3ff0);
    sp.lo = ld_(SPR + 0x3fe8);
    s7.lo = ld_(SPR + 0x3fe0);
    s6.lo = ld_(SPR + 0x3fd8);
    s5.lo = ld_(SPR + 0x3fd0);
    s4.lo = ld_(SPR + 0x3fc8);
    s3.lo = ld_(SPR + 0x3fc0);
    s2.lo = ld_(SPR + 0x3fb8);
    s1.lo = ld_(SPR + 0x3fb0);
    s0.lo = ld_(SPR + 0x3fa8);
    set32(at, 0x10000000);
    at.lo |= 0xd000;
    do {
        set32(v0, lw_(at.w()));
        v0.lo &= 0x100;
        const bool busy = v0.lo != 0;
        set32(v0, SPR);
        if (!busy) break;
    } while (true);
    sq(v0.w(), zero);  // the terminator (a zero record) fromSPR to the ring's end
    set32(v0, 1);
    sw_(at.w() + 0x80, 0);
    sw_(at.w() + 0x20, v0.w());
    sw_(at.w() + 0x10, v1.w());
    set32(v0, 0x100);
    sw_(at.w(), v0.w());
    set32(t0, eer::f2u(f12));
    if (t0.lo == 0) {  // a moby took the fade path: 0x1dbce0 |= 8
        t0.lo = slti(t0, 1);
        set32(t1, LVHI(0x001dbce0));
        set32(t2, lw_(LV(0x001dbce0)));
        set32(t0, t0.w() << 3);
        t2.lo |= t0.lo;
        sw_(LV(0x001dbce0), t2.w());
    }
    set32(v0, v1.w() + 0x10);
    goto L_return;
}

L_43fba0:  // +0x7c < 0 (s4): the packets per bit of +0x7c, from the highest
    s4.lo &= 0x7fff;
    at.lo = t8.lo & 0x2c00;
    set32(at, at.w() + s6.w());
    if (s4.lo == 0) s4.lo = 1;
    sw_(at.w(), 0);
    set32(t7, 0);
    sw_(at.w() + 0x14, 0);
L_43fbc8:
    at.lo = eer::plzcw_(s4.lo);
    set32(a0, lw_(s8.w() + 0x24));
    set32(v0, 0x1e);
    set32(v1, 1);
    set32(at, v0.w() - at.w());  // the highest bit
    a1.lo = lbu_(a0.w() + 0x2c);
    set32(v1, v1.w() << (at.w() & 31));
    set32(at, at.w() << 2);
    s4.lo ^= v1.lo;
    {
        const bool c = a1.lo == 0;  // no sub-meshes
        set32(a1, a1.w() << 4);
        if (c) goto L_43f800;
    }
    set32(s1, lw_(a0.w()));
    v0 = eer::pcpyud(s4, zero);
    set32(a0, a0.w() + a1.w());
    v1.lo = t8.lo & 0x2c00;
    set32(a0, a0.w() + at.w());
    set32(v1, v1.w() + s6.w());
    if (v0.lo != 0) {  // the low detail model: its packets, else the high detail's
        at.lo = lbu_(a0.w() + 6);
        s0.lo = lbu_(a0.w() + 7);
        if (at.lo != 0) goto L_43fc30;
    }
    at.lo = lbu_(a0.w() + 4);
    s0.lo = lbu_(a0.w() + 5);
L_43fc30: {
    v0.lo = lhu_(v1.w());
    set32(at, at.w() << 4);
    const bool c = s0.lo == 0;
    set32(s1, s1.w() + at.w());
    if (c) goto L_43f800;
}
    set32(v0, v0.w() + s0.w());
    set32(s0, s0.w() << 4);
    set32(a0, v0.w() - 0x66);
    set32(s0, s0.w() + s1.w());
    if (!neg(a0)) goto L_43f800;  // the record's packets full (0x66)
    sh_(v1.w(), v0.w());
    goto L_43f680;

L_43fc60:  // the first chain closed (0x1e00e4), the deferred mobys sorted (those with a shadow first) and drawn after it
    chain_flush(sp, at);
    sw_(LV(0x001e00e4), sp.w());
    set32(sp, sp.w() + 0x10);
    set32(ra, 0xffffffffu);
    set32(at, s6.w() + 0x1000);
    set32(v1, s6.w() + 0x1800);
    v0 = eer::pcpyud(s5, zero);
    qmtc2<0>(zero);
    if (at.lo == v0.lo) goto L_43fa90;
    do {
        a0.lo = lhu_(at.w() + 4);
        a1 = lq(at.w());
        set32(at, at.w() + 0x10);
        a0.lo = slti(a0, 1);
        a0.lo ^= 1;
        sq(v1.w(), a1);
        set32(a0, a0.w() << 4);
        set32(v1, v1.w() + a0.w());
    } while (at.lo != v0.lo);
    set32(at, s6.w() + 0x1000);
    do {
        a0.lo = lhu_(at.w() + 4);
        a1 = lq(at.w());
        set32(at, at.w() + 0x10);
        a0.lo = slti(a0, 1);
        sq(v1.w(), a1);
        set32(a0, a0.w() << 4);
        set32(v1, v1.w() + a0.w());
    } while (at.lo != v0.lo);
    set32(at, s6.w() + 0x1000);
    set32(v1, s6.w() + 0x1800);
    do {
        a0 = lq(v1.w());
        set32(v1, v1.w() + 0x10);
        sq(at.w(), a0);
        set32(at, at.w() + 0x10);
    } while (at.lo != v0.lo);
    set32(t5, s6.w() + 0x1000);
    sw_(s6.w() + 0x3ef0, t5.w());
    s5 = eer::pcpyld(v0, s5);
L_43fd30: {  // the next deferred moby
    set32(t5, lw_(s6.w() + 0x3ef0));
    at = eer::pcpyud(s5, zero);
    const bool end = t5.lo == at.lo;
    set32(s8, lw_(t5.w()));
    if (end) goto L_43fa90;
}
    set32(t1, lh32(t5.w() + 8));
    set32(t3, lw_(t5.w() + 0xc));
    t6.lo = lhu_(s8.w() + 0x34);
    set32(a3, t1.w() << 1);
    set32(at, lh32(s8.w() + 0x32));
    set32(s3, lh32(t5.w() + 0xa));
    set32(t5, t5.w() + 0x10);
    sw_(s6.w() + 0x3ef0, t5.w());
    set32(at, at.w() << 10);
    {
        const bool c = s3.lo == 0;
        set32(at, at.w() - t3.w());
        if (c) goto L_43fd30;
    }
    at.lo <<= 32;
    qmtc2<1>(t3);
    qmtc2<3>(at);
    goto L_43efa0;

L_43fd80:  // a drop-shadow moby (+0x34 & the mode's mask, the pass): deferred, its shadow's place found
    set32(s3, 0);
    ftoi0<Y, 3, 3>();
    qmfc2<8>(v1);
    a0.lo ^= a1.lo;
    {
        const bool c = neg(v0);
        v0.lo <<= 32;
        if (c) goto L_sides_deferred;
    }
    {
        const bool c = neg(v0);
        ftoi0<XY, 1, 1>();
        if (c) goto L_sides_deferred;
    }
    set32(s3, 0xa);
    {
        const bool c = t0.lo != 0;
        v1.lo |= a0.lo;
        // (host, M7: the widened view) drawn only because the view is wider than the game's: the drawn flag as L_43fdd0 leaves it
        if (g_view_own_cull != nullptr && moby_outside_own(s8.w())) {
            if (c && !gtz(eer::pcpyud(ra, zero))) sb_(s8.w() + 0x31, 0);
        } else if (!c) {
            set32(at, 1);
            sb_(s8.w() + 0x31, at.w());
        }
    }
    {
        const bool c = neg(v1);
        v1.lo <<= 32;
        if (c) goto L_43fde8;
    }
    if (neg(v1)) goto L_43fde8;
    set32(s3, 0xe);
    goto L_43fde8;
L_sides_deferred:  // (host) as L_sides
    if (moby_only_own(s8.w())) {
        v0 = eer::pcpyud(ra, zero);
        if (t0.lo == 0) sb_(s8.w() + 0x31, 1);
        goto L_43fde8;
    }
L_43fdd0: {
    const bool c = t0.lo == 0;
    v0 = eer::pcpyud(ra, zero);
    if (c) goto L_43fde8;
}
    if (gtz(v0)) goto L_43fde8;
    sb_(s8.w() + 0x31, 0);
L_43fde8: {
    t5 = eer::pcpyud(s5, zero);
    qmfc2<1>(t3);
    set32(v0, s6.w() + 0x1800);
    const bool full = t5.lo == v0.lo;  // the deferred list full
    a2.lo = lhu_(s8.w() + 0x34);
    if (full) goto L_43fa60;
}
    sw_(t5.w(), s8.w());
    sh_(t5.w() + 8, t1.w());
    sh_(t5.w() + 0xa, s3.w());
    v0.lo = a2.lo & 0x400;
    {
        const bool c = v0.lo == 0;  // no drop shadow of its own
        sw_(t5.w() + 0xc, t3.w());
        if (c) goto L_43ff98;
    }
    set32(a0, lw_(s8.w() + 0x74));
    set32(v1, lw_(s8.w() + 0x70));
    set32(v0, lb32(s8.w() + 0xbd));
    {
        const bool c = a0.lo == 0;
        qmtc2<4>(v1);
        if (c) goto L_43ffb0;
    }
    qmtc2<9>(a0);
    set32(v0, v0.w() << 4);
    if (neg(v0)) goto L_43ff80;  // +0xbd < 0: the moby's own direction
L_43fe40:
    // the shadow's place: on the plane +0x70 / +0x74 (x 1024) along the direction of the shadow table's entry +0xbd,
    // culled as a moby of +0x6f's distance
    at.lo = lbu_(s8.w() + 0x6f);
    set32(v0, v0.w() + s6.w());
    mulbc<XYZ, 4, 4, 24, w>();
    mulbc<XYZ, 9, 9, 24, w>();
    lqc2(5, v0.w() + 0x3300);
    lqc2(6, s8.w());
    lqc2(7, s8.w() + 0xe0);
    lqc2(8, s8.w() + 0x10);
    mulabc<XYZ, 8, 24, w>();
    maddbc<XYZ, 4, 7, 4, x>();
    addbc<W, 6, 6, 9, x>();
    sub<XYZ, 9, 4, 6>();
    mul<XYZ, 8, 5, 7>();
    mul<XYZ, 9, 9, 7>();
    addbc<X, 8, 8, 8, y>();
    addbc<X, 9, 9, 9, y>();
    addbc<X, 8, 8, 8, z>();
    addbc<X, 9, 9, 9, z>();
    div<9, x, 8, x>();
    waitq();
    mulaq<XYZ, 5>();
    maddbc<XYZ, 1, 6, 0, w>();
    at.lo <<= 42;
    sub<XYZ, 2, 1, 24>();
    {
        const bool c = at.lo == 0;
        qmtc2<4>(at);
        if (c) goto L_43ffb0;
    }
    mulbc<XY, 3, 11, 1, w>();
    itof0<Y, 19, 4>();
    mulabc<XYZ, 25, 2, x>();
    maddabc<XYZ, 26, 2, y>();
    maddbc<XYZ, 2, 27, 2, z>();
    subbc<Y, 19, 19, 1, w>();
    mulbc<XY, 8, 22, 1, w>();
    addbc<XY, 1, 3, 2, z>();
    mulbc<XY, 5, 20, 2, z>();
    abs<XY, 2, 2>();
    mulbc<XY, 7, 8, 22, z>();
    sub<XY, 3, 19, 1>();
    mul<XY, 9, 5, 21>();
    sub<XY, 6, 2, 8>();
    add<XY, 8, 2, 7>();
    set32(a1, 0x40000000);
    sub<XY, 4, 1, 23>();
    a1.lo += a1.lo;
    qmfc2<3>(at);
    sub<XY, 7, 5, 6>();
    sub<XY, 8, 9, 8>();
    v0.lo = at.lo << 32;
    set32(t2, 1);
    {
        const bool c = neg(at);
        qmfc2<4>(a0);
        if (c) goto L_43ffb0;
    }
    {
        const bool c = !neg(v0);
        qmfc2<7>(v0);
        if (c) goto L_43ffb0;
    }
    qmfc2<8>(v1);
    a0.lo ^= a1.lo;
    {
        const bool c = neg(v0);
        v0.lo <<= 32;
        if (c) goto L_43ffb0;
    }
    {
        const bool c = neg(v0);
        v1.lo |= a0.lo;
        if (c) goto L_43ffb0;
    }
    ftoi0<Y, 3, 3>();
    {
        const bool c = neg(v1);
        v1.lo <<= 32;
        if (!c && !neg(v1)) set32(t2, 0);  // inside the guard band
    }
    // the shadow's intensity from its distance, 0..0x1000
    qmfc2<3>(a0);
    a0.lo = static_cast<uint64_t>(static_cast<int64_t>(a0.lo) >> 33);
    set32(v1, 0x1000);
    v1 = eer::pminw(v1, a0);
    sh_(t5.w() + 6, t2.w());
    sh_(t5.w() + 4, v1.w());
    set32(t5, t5.w() + 0x10);
    s5 = eer::pcpyld(t5, s5);
    goto L_43ee70;
L_43ff80:
    lqc2(7, s8.w() + 0xe0);
    set32(v0, 0x30);
    sub<XYZW, 7, 0, 7>();
    sqc2(s6.w() + 0x3330, 7);
    goto L_43fe40;
L_43ff98: {  // no shadow seen
    const bool c = s3.lo == 0;
    sh_(t5.w() + 6, 0);
    if (c) goto L_43ee70;
}
    sh_(t5.w() + 4, 0);
    set32(t5, t5.w() + 0x10);
    s5 = eer::pcpyld(t5, s5);
    goto L_43ee70;
L_43ffb0: {  // its shadow not seen: the moby drawn now (unless +0x34 & 0x800)
    const bool c = s3.lo == 0;
    set32(at, lh32(s8.w() + 0x32));
    if (c) goto L_43ee70;
}
    a2.lo &= 0x800;
    {
        const bool c = a2.lo != 0;
        at.lo <<= 42;
        if (c) goto L_43ff98;
    }
    at.lo -= t3.lo;
    qmtc2<1>(t3);
    qmtc2<3>(at);
    goto L_43efa0;

L_43ffd8: {  // +0x7e < 0: the chain's position and the moby (| (+0x7e >> 4) & 7) into the end list, a NEXT tag after it
    set32(at, lw_(s6.w() + 0x3e00));
    set32(v0, lw_(s6.w() + 0x3e04));
    set32(t3, t3.w() >> 4);
    const bool full = at.lo == v0.lo;
    t3.lo &= 7;
    if (full) goto L_43f660;
}
    t3.lo |= s8.lo;
    sw_(at.w(), sp.w());
    sw_(at.w() + 4, t3.w());
    set32(at, at.w() + 8);
    sq(sp.w(), zero);
    set32(v0, 0x10000000);
    sw_(sp.w(), v0.w());
    set32(sp, sp.w() + 0x10);
    sw_(s6.w() + 0x3e00, at.w());
    goto L_43f660;

L_440018:  // +0x34 & 0x10: the record's sub-mesh word (+0x78) and the alpha
    set32(a2, lw_(s8.w() + 0x78));
    a3.lo = lbu_(t8.w() - 4);
    sw_(t8.w() - 0x14, a2.w());
    sb_(t8.w() - 0x11, a3.w());
    goto L_43f668;

L_440038:  // +0x63: the shadow mesh's fade with the depth (0..0x80) times +0x23 / 128
    set32(v1, t7.w() << 10);
    t7.lo = lbu_(s1.w() + 6);
    set32(a0, t0.w());
    a1.lo = lbu_(s8.w() + 0x23);
    {
        const bool c = lez(t7);
        set32(v1, v1.w() - a0.w());
        if (c) goto L_43f128;
    }
    {
        const bool c = lez(v1);
        set32(t7, 0);
        if (c) goto L_43f128;
    }
    set32(v1, v1.w() >> 7);
    set32(a0, 0x80);
    v1 = eer::pminw(v1, a0);
    mult(t7, v1, a1, lo, hi);
    set32(t7, t7.w() >> 7);
    goto L_43f128;

L_440070:  // the shadow mesh (class +6 / +7 packets): flattened along the light's direction
    lqc2(9, s8.w());
    a0.lo = t8.lo & 0x3ff;
    set32(at, lw_(s8.w() + 0x24));
    set32(a0, t8.w() - a0.w());
    v0.lo = lbu_(at.w() + 7);
    v1.lo = lbu_(at.w() + 6);
    set32(t8, t8.w() + 0x10);
    set32(s1, lw_(at.w()));
    set32(v0, v0.w() << 4);
    set32(a1, v1.w() + 0xa);
    set32(v1, v1.w() << 4);
    sub<XYZ, 9, 9, 24>();
    set32(a1, a1.w() >> 1);
    a2.lo = t8.lo & 0x3ff;
    set32(a3, a1.w() << 4);
    set32(a2, a2.w() + a3.w());
    set32(s1, s1.w() + v0.w());
    set32(a2, a2.w() - 0x3f0);
    set32(s0, s1.w() + v1.w());
    if (!neg(a2)) goto L_440308;  // the record full
    sh_(a0.w() + 0x16, a1.w());
    set32(t8, t8.w() >> 4);
    t2 = lq(s6.w() + 0x3e80);
    set32(t8, t8.w() << 4);
    t3 = lq(s6.w() + 0x3ea0);
    mul<XYZ, 5, 9, 9>();
    t4 = lq(s6.w() + 0x3eb0);
    addbc<XYZ, 6, 0, 0, w>();
    t5 = lq(s6.w() + 0x3ec0);
    t6 = lq(s6.w() + 0x3ed0);
    addabc<X, 5, 5, y>();
    maddbc<X, 5, 6, 5, z>();
    lqc2(1, s8.w() + 0xc0);
    lqc2(2, s8.w() + 0xd0);
    lqc2(3, s8.w() + 0xe0);
    rsqrt<0, w, 5, x>();
    mulabc<XYZW, 25, 1, x>();
    maddabc<XYZW, 26, 1, y>();
    maddbc<XYZW, 1, 27, 1, z>();
    mulabc<XYZW, 25, 2, x>();
    maddabc<XYZW, 26, 2, y>();
    maddbc<XYZW, 2, 27, 2, z>();
    mulabc<XYZW, 25, 3, x>();
    maddabc<XYZW, 26, 3, y>();
    maddbc<XYZW, 3, 27, 3, z>();
    move<XYZW, 4, 0>();
    add<XYZ, 5, 0, 0>();
    add<XYZ, 6, 0, 0>();
    add<XYZ, 7, 0, 0>();
    mulq<XYZ, 9, 9>();
    mulabc<XYZW, 25, 9, x>();
    maddabc<XYZW, 26, 9, y>();
    maddbc<XYZW, 9, 27, 9, z>();
    addbc<X, 5, 0, 0, w>();
    addbc<Y, 6, 0, 9, z>();
    subbc<Y, 7, 0, 9, y>();
    addbc<Z, 6, 0, 9, y>();
    addbc<Z, 7, 0, 9, z>();
    mulabc<XYZW, 5, 1, x>();
    maddabc<XYZW, 6, 1, y>();
    maddbc<XYZW, 1, 7, 1, z>();
    mulabc<XYZW, 5, 2, x>();
    maddabc<XYZW, 6, 2, y>();
    maddbc<XYZW, 2, 7, 2, z>();
    mulabc<XYZW, 5, 3, x>();
    maddabc<XYZW, 6, 3, y>();
    maddbc<XYZW, 3, 7, 3, z>();
    addbc<X, 5, 0, 9, z>();
    add<XYZ, 6, 0, 0>();
    subbc<X, 7, 0, 9, x>();
    addbc<Z, 5, 0, 9, x>();
    addbc<Y, 6, 0, 0, w>();
    addbc<Y, 7, 0, 0, y>();
    addbc<Z, 7, 0, 9, z>();
    mulabc<XYZW, 5, 1, x>();
    maddabc<XYZW, 6, 1, y>();
    maddbc<XYZW, 1, 7, 1, z>();
    mulabc<XYZW, 5, 2, x>();
    maddabc<XYZW, 6, 2, y>();
    maddbc<XYZW, 2, 7, 2, z>();
    mulabc<XYZW, 5, 3, x>();
    maddabc<XYZW, 6, 3, y>();
    maddbc<XYZW, 3, 7, 3, z>();
    sqc2(t8.w(), 1);
    sqc2(t8.w() + 0x10, 2);
    sqc2(t8.w() + 0x20, 3);
    sqc2(t8.w() + 0x30, 4);
    set32(t8, t8.w() + 0x40);
    lqc2(1, s6.w() + 0x3ee0);
    t1 = lq(s6.w() + 0x3f60);
    add<XYZW, 18, 18, 1>();
    set32(s2, 2);
    set32(s3, 0x14000000);
    s3.lo |= 0xa;
    do {
        {
            const bool c = lez(s2);
            at.lo = 0x8129;
            if (!c) {
                sq(sp.w(), t1);
                set32(s2, s2.w() - 1);
                sqc2(sp.w() + 0x10, 15);
                sqc2(sp.w() + 0x20, 16);
                sqc2(sp.w() + 0x30, 17);
                sqc2(sp.w() + 0x40, 18);
                sh_(sp.w() + 0xc, at.w());
                set32(sp, sp.w() + 0x50);
            }
        }
        set32(at, lw_(s1.w() + 8));
        set32(v0, lw_(s1.w() + 0xc));
        sq(sp.w(), t2);
        set32(at, at.w() << 4);
        sq(sp.w() + 0x10, t3);
        v1.lo = v0.lo & 0xff;
        sq(sp.w() + 0x20, t4);
        set32(a2, sp.w() + 0x30);
        at.lo |= v1.lo;
        set32(v1, v0.w() >> 24);
        sw_(t8.w(), at.w());
        set32(a0, v0.w() >> 8);
        sw_(t8.w() + 4, a2.w());
        a0.lo &= 0xff;
        sb_(sp.w() + 0xe, v1.w());
        set32(a1, v0.w() >> 16);
        sb_(sp.w() + 0x1e, v1.w());
        a1.lo &= 0xff;
        sb_(sp.w() + 0x2e, v1.w());
        sh_(sp.w(), a0.w());
        set32(a0, a0.w() << 4);
        sh_(sp.w() + 0x10, a1.w());
        sh_(sp.w() + 0x20, a1.w());
        set32(a1, a1.w() << 4);
        set32(t8, t8.w() + 8);
        set32(a2, a2.w() + a1.w());
        sw_(sp.w() + 4, a2.w());
        set32(a2, a2.w() + a0.w());
        sw_(sp.w() + 0x14, a2.w());
        set32(a2, a2.w() + a1.w());
        sw_(sp.w() + 0x24, a2.w());
        set32(sp, a2.w());
        v0.lo = ld_(s1.w());
        set32(s1, s1.w() + 0x10);
        sq(sp.w(), t5);
        set32(sp, sp.w() + 0x10);
        sw_(sp.w() - 0xc, v0.w());
        v1.lo = v0.lo >> 32;
        sh_(sp.w() - 0x10, v1.w());
        sq(sp.w(), t6);
        set32(sp, sp.w() + 0x10);
        sh_(sp.w() - 4, s3.w());
    } while (s1.lo != s0.lo);
    sd_(t8.w(), 0);
    set32(at, 0x10000000);
    set32(t8, t8.w() + 0x10);
    at.lo |= 0xd000;
    goto L_43f8b8;
L_440308:  // the shadow mesh does not fit the record: none
    at.lo = t8.lo & 0x3ff;
    set32(at, t8.w() - at.w());
    sw_(at.w() + 0x14, 0);
    set32(t8, t8.w() - 0x10);
    sd_(t8.w(), 0);
    set32(at, 0x10000000);
    set32(t8, t8.w() + 0x10);
    at.lo |= 0xd000;
    goto L_43f8b8;

L_440330: {  // +0x7e & 1: the point lights of the moby's cell of the zones' grid (masks at 0x400.., lights at 0x800..)
    set32(a3, 0xf);
    set32(v1, 0x3a800000);
    set32(v0, s6.w() + 0x400);
    qmtc2<2>(v1);
    {
        Q128 unused;
        eer::alu_(0x04180004u, zero, zero, unused, lo, hi);  // mtsab zero,4: SA = 4 bytes
    }
    mulbc<XYZ, 3, 1, 2, x>();
    set32(v1, s6.w());
    ftoi0<XYZW, 4, 3>();
    qmfc2<4>(a1);
    a3.lo = ~(zero.lo | a3.lo);
    a2 = eer::pextlw(zero, a1);
    a1.lo >>= 32;
    a2.lo &= a3.lo;
    set32(v1, v1.w() + a2.w());
    a1.lo &= a3.lo;
    v1 = lq(v1.w());
    set32(v0, v0.w() + a1.w());
    v0 = lq(v0.w());
    set32(a1, s6.w() + 0x800);
    v0 = eer::pand(v0, v1);
    a2 = eer::pcpyud(v0, zero);
    a2.lo |= v0.lo;
    set32(v1, 4);
    if (a2.lo == 0) goto L_43f568;
    do {  // the mask's words, 32 lights each
        a2 = eer::pextlw(zero, v0);
        const bool empty = a2.lo == 0;
        set32(v1, v1.w() - 1);
        if (empty) {
            set32(a1, a1.w() + 0x200);
        } else {
            set32(a3, 0x20);
            do {
                t0.lo = a2.lo & 1;
                if (t0.lo != 0) {
                    t0.lo = ld_(a1.w());
                    addbc<Y, 2, 0, 0, w>();
                    t0 = eer::pextlh(zero, t0);
                    t0 = eer::psllw(t0, 6);
                    qmtc2<4>(t0);
                    itof12<XYZW, 4, 4>();
                    div<0, w, 4, w>();
                    sub<XYZW, 5, 4, 3>();
                    mul<XYZ, 5, 5, 5>();
                    mul<W, 6, 4, 4>();
                    addabc<Y, 5, 5, x>();
                    maddabc<Y, 2, 5, z>();
                    msubbc<Y, 5, 2, 6, w>();
                    maddbc<Y, 6, 0, 0, x>();
                    mulq<W, 2, 0>();
                    nop();
                    nop();
                    sqrt<6, y>();
                    qmfc2<5>(t0);
                    const bool out = gtz(t0);  // out of its radius
                    sub<XYZ, 5, 3, 4>();
                    if (!out) {
                        t0.lo = ld_(a1.w() + 8);
                        t0 = eer::pextlh(zero, t0);
                        waitq();
                        qmtc2<9>(t0);
                        mulq<W, 5, 0>();
                        mulq<W, 2, 2>();
                        div<0, w, 5, w>();
                        itof12<XYZW, 9, 9>();
                        sub<W, 2, 0, 2>();
                        mulabc<XYZ, 12, 5, x>();
                        maddabc<XYZ, 13, 5, y>();
                        maddbc<XYZ, 5, 14, 5, z>();
                        mulbc<XYZ, 9, 9, 2, w>();
                        sqc2(at.w(), 9);
                        mulq<XYZ, 5, 5>();
                        set32(a0, a0.w() + 1);
                        sqc2(at.w() + 0x10, 5);
                        set32(at, at.w() + 0x20);
                    }
                }
                set32(a3, a3.w() - 1);
                set32(a2, a2.w() >> 1);
                set32(a1, a1.w() + 0x10);
            } while (a2.lo != 0);
            set32(a3, a3.w() << 4);
            set32(a1, a1.w() + a3.w());
        }
        eer::alu_(0x704016e8u, v0, zero, v0, lo, hi);  // qfsrv v0,v0,zero: the next word down
    } while (v1.lo != 0);
    goto L_43f568;
}

L_return:
    // the registers handed back (the original's at its return: the caller's s0..s8, sp and ra put back)
    {
        Q128* const out[] = {&at, &v0, &v1, &a0, &a1, &a2, &a3, &t0, &t1, &t2, &t3, &t4, &t5, &t6, &t7,
                             &s0, &s1, &s2, &s3, &s4, &s5, &s6, &s7, &t8, &t9};
        for (int i = 0; i < 25; ++i) r.r[R_AT + i] = *out[i];
        r.r[R_SP] = sp;
        r.r[R_S8] = s8;
        r.r[R_RA] = ra;
    }
}

}  // namespace rac3
