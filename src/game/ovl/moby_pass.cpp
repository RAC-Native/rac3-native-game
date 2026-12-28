// Level 1's moby pass group, ported by hand from rac1-native-game's moby_pass.cpp (and its moby_skin.h moby_joints /
// moby_skin_all) and adapted to RAC3's code (see moby_pass_port.h).
//
// What differs from rac1's: the pass's flags are gone (rac1 tests 0x16a018 / 0x16a014 / 0x15fff8 around the draw loop,
// the uploads, the joints and the sub-mesh colours: RAC3 always runs them, and has no sub-mesh colour fill); the draw
// loop's mode is 1, or 3 once when 0x1e00d4 is set (cleared); the start also sets the end's list 0x1e0130 (0x21f260),
// whose records past its start the end hands to 0x437c88; the uploads' GS templates are five quadwords stored whole
// (0x1da090..); the joints' scratchpad block 0x3800 comes from 0x2bf5a0; the mode-2 pass 0x4009b8 is RAC3's own (rac1
// has none). rac1's host additions (the MRP's skips, the stage timers, the upload chain's range) are left out.
//
// The registers: each port works on the original's (src/game/lib/orig_regs.h); a port called by a port enters as the
// generated callee it stands for (OrigRegs::as_callee with that function's live-in registers, kLive_* in
// moby_pass_port.h), every call takes back the registers the generated caller takes back there (the masks at the calls,
// read from the generated code), and the leaf ports leave the registers they hand back as the original leaves them
// (moby_textures, moby_texture_slots).
#include <game/ovl/moby_pass_port.h>

#include <game/common.h>
#include <game/level_entries.h>
#include <game/level_map.h>
#include <game/lib/libkernel.h>
#include <game/math/vecmath.h>
#include <game/ovl/moby_pass.h>
#include <game/render/packet.h>
#include <game/render/render_frame.h>
#include <perf/pose.h>
#include <perf/skin_batch.h>
#include <render/view_widen.h>

namespace rac3 {

namespace {
constexpr uint32_t SPR = 0x70000000u;
uint32_t kCursor() { return LV(0x001e10e8); }   // the frame packet's cursor
uint32_t kRing() { return LV(0x001e0098); }     // the draw loop's ring position (`gp` + 0x37e8)
uint32_t kSlot() { return LV(0x001e0090); }     // the start's chain slot (the jump to the textures' uploads)
uint32_t kEndList() { return LV(0x0021f260); }  // the end's list (0x1e0130: its end)

// orig: (none) one pass of those g_moby_no_shadows says; false: the game's shadows are drawn
bool moby_shadows_hidden() {
    int left = g_moby_no_shadows.load(std::memory_order_relaxed);
    while (left > 0)
        if (g_moby_no_shadows.compare_exchange_weak(left, left - 1, std::memory_order_relaxed)) return true;
    return false;
}
using eer::Q128;
using eer::set32;
}  // namespace

// orig: 0x00437f80
void moby_pass_start(OrigRegs& r) {
    const EeFrame frame(0x10);
    frame.save(0, r.r[R_RA]);
    const Q128 ra = r.r[R_RA];
    lve::packet_ref(0x00110790, lhu(0x00110780));  // the VU1 moby programs (MPG)
    sw(LV(0x001dfbdc), 6);
    lve::vif0_send(0x00100080);  // the VU0 micro programs (skinning)
    lve::packet_ad(0x47, 0x5360b);
    const uint32_t p = lw(kCursor());
    const uint32_t limit = lw(LV(0x001dfbf8)) + 0xffff0000u;
    const uint32_t vram = lw(0x001d4bb4);
    sw(kSlot(), p);
    const uint32_t ring = lw(LV(0x001dfbf0));
    sw(0x001d4bb0, vram);
    sw(kCursor(), p + 0x10);
    sw(LV(0x001e0130), kEndList());
    sw(LV(0x001e10ec), limit);  // the packet buffer's limit
    sw(kRing(), ring);
    sw(LV(0x001e00e4), 0);  // the first chain's end (the deferred mobys after it)
    r.set(R_V0, p + 0x10);
    r.set(R_V1, kEndList());
    r.set(R_A0, limit);
    r.set(R_A1, 0xffff0000u);
    r.set(R_A2, vram);
    r.set(R_A3, ring);
    r.set(R_AT, LVHI(0x001e00e4));
    r.r[R_RA] = ra;
}

// orig: 0x00438120
void moby_pass(OrigRegs& r) {
    const EeFrame frame(0x10);
    frame.save(0, r.r[R_RA]);
    const Q128 ra = r.r[R_RA];
    r.set(R_RA, LV(0x00438130));
    r.as_callee(0x00437f80, kLive_437f80, 0x000000f2u, [&] { moby_pass_start(r); });
    lve::spr_moby_fill();
    uint32_t mode = 1;
    r.set(R_V0, lw(LV(0x001e00d4)));
    if (r.w(R_V0) != 0) {  // (once: the drawn flags kept)
        sw(LV(0x001e00d4), 0);
        mode = 3;
    }
    r.set(R_A0, lw(LV(0x001e009c)));  // the first moby
    r.set(R_A1, lw(kRing()));
    r.set(R_A2, 0xffffffffu);  // all of them
    r.set(R_A3, mode);
    r.hook(0x0043ea78, LV(0x00438168), 0x43fffffau);  // the draw loop
    sw(kRing(), r.w(R_V0));
    r.set(R_RA, LV(0x00438170));
    r.as_callee(0x004380c0, kLive_4380c0, 0x00000000u, [&] { moby_pass_end(r); });
    r.r[R_RA] = ra;
}

// orig: 0x00438040
void moby_draw_list(OrigRegs& r) {
    const EeFrame frame(0x20);
    frame.save(0x0, r.r[R_S0]);
    frame.save(0x8, r.r[R_S1]);
    frame.save(0x10, r.r[R_RA]);
    const Q128 s0 = r.r[R_S0], s1 = r.r[R_S1], ra = r.r[R_RA];
    r.move(R_S0, R_A1);  // the count
    r.move(R_S1, R_A0);  // the first moby
    lve::packet_ad(0x47, 0x5360b);
    r.set(R_A0, 0);
    r.set(R_A1, 0x5360b);
    r.set(R_V0, static_cast<uint32_t>(sys_flush_cache(0, r.w(R_A1), r.w(R_A2), r.w(R_A3), r.w(R_T0))));
    lve::spr_moby_load();
    r.set(R_A1, lw(kRing()));
    r.move(R_A2, R_S0);
    r.move(R_A0, R_S1);
    r.set(R_A3, 0);
    r.hook(0x0043ea78, LV(0x00438090), 0x00000ff0u);  // the draw loop
    sw(kRing(), r.w(R_V0));
    lve::spr_moby_save();
    r.set(R_V0, lw(kRing()) - 0x10);
    sw(kRing(), r.w(R_V0));
    r.r[R_S0] = s0;
    r.r[R_S1] = s1;
    r.r[R_RA] = ra;
    r.set(R_AT, LVHI(0x001e0098));
}

std::atomic<int> g_moby_no_shadows{0};

// orig: 0x004380c0
void moby_pass_end(OrigRegs& r) {
    const EeFrame frame(0x10);
    frame.save(0, r.r[R_RA]);
    const Q128 ra = r.r[R_RA];
    r.set(R_RA, LV(0x004380d0));
    r.as_callee(0x004378f0, kLive_4378f0, 0x0300ffbau, [&] { moby_textures_chain(r); });
    r.set(R_RA, LV(0x004380d8));
    r.as_callee(0x00437eb0, kLive_437eb0, 0x43fcfff2u, [&] { moby_joints(r); });
    r.set(R_V0, lw(LV(0x001e00e4)));
    r.set(R_V1, lw(LV(0x001e0130)));
    if (r.w(R_V0) != 0) {
        // (host: under the lighting's sun shadows the pass is as with none of the game's to draw, their count 0. It is still called: it
        // closes the chain's word between the mobys drawn before the shadows and those drawn after)
        const bool none = moby_shadows_hidden();
        const uint32_t count = lw(LV(0x001e00e0));
        if (none) sw(LV(0x001e00e0), 0);
        r.hook(0x00437b48, LV(0x004380f0), 0x00000ff0u);  // the moby shadows
        if (none) sw(LV(0x001e00e0), count);
        r.set(R_V1, lw(LV(0x001e0130)));
    }
    r.set(R_V0, kEndList() < r.w(R_V1) ? 1u : 0u);
    if (r.w(R_V0) != 0) lve::sub_00437c88();  // the end's list, when it has records
    r.r[R_RA] = ra;
}

// orig: 0x004378f0
void moby_textures_chain(OrigRegs& r) {
    const EeFrame frame(0x20);
    frame.save(0x0, r.r[R_S0]);
    frame.save(0x8, r.r[R_S1]);
    frame.save(0x10, r.r[R_RA]);
    const Q128 s0 = r.r[R_S0], s1 = r.r[R_S1], ra = r.r[R_RA];
    const uint32_t end = lw(kCursor());  // the mobys' chain's end: a NEXT past the uploads
    r.set(R_S0, end);
    r.set(R_S1, 0x20000000u);
    sw(kCursor(), end + 0x10);
    sw(lw(kSlot()), 0x20000000u);  // the start's slot: NEXT to the uploads
    sw(lw(kSlot()) + 4, lw(kCursor()));
    sw(lw(kSlot()) + 8, 0);
    sw(lw(kSlot()) + 0xc, 0);
    r.set(R_A0, lw(0x001d4bb0));  // the VRAM's start
    r.set(R_RA, LV(0x0043795c));
    r.as_callee(0x0043e6e8, kLive_43e6e8, 0x00000fb0u, [&] { moby_textures(r); });
    lve::packet_ref_1da2f0();
    sw(lw(kCursor()), 0x20000000u);  // NEXT back to the mobys' chain
    sw(lw(kCursor()) + 4, lw(kSlot()) + 0x10);
    sw(lw(kCursor()) + 8, 0);
    const uint32_t c = lw(kCursor());
    sw(c + 0xc, 0);
    sw(kCursor(), c + 0x10);
    sw(end, 0x20000000u);
    sw(end + 0xc, 0);
    sw(end + 4, lw(kCursor()));
    sw(end + 8, 0);
    r.set(R_V1, c);
    r.set(R_A0, c);
    r.set(R_V0, lw(kCursor()));
    r.set(R_AT, LVHI(0x001e10e8));
    r.r[R_S0] = s0;
    r.r[R_S1] = s1;
    r.r[R_RA] = ra;
}

// orig: 0x0043e6e8
void moby_textures(OrigRegs& r) {
    // (hand-written: its registers as the original's, those it hands back among them)
    Q128 at, v0, v1, a0 = r.r[R_A0], a1 = r.r[R_A1], a2 = r.r[R_A2], a3 = r.r[R_A3], t0, t1, t2, t3, t4, t5, t6, t7, t8, t9;
    set32(t6, LV(0x002006f0));  // the groups' distances
    set32(t7, SPR + 0x3a00);  // the groups' nearest depths
    set32(t5, SPR + 0x3e00);  // per texture: the mips needed (1 the small one, 3 both)
    set32(t4, LV(0x00200ab0));  // the groups drawn, -1 ended
    set32(t2, lw(LV(0x001e0080)));  // the groups
    set32(t3, LV(0x00200e70));  // the groups' texture lists (0x10 each, 0xff ended)
    set32(t1, 0);
    set32(t0, 0x40000000);
    set32(t8, lw(kCursor()));
    set32(t9, a0.w() >> 8);
    set32(at, t5.w());
    set32(v0, t5.w() + 0x100);
    do {
        for (uint32_t q = 0; q < 0x40; q += 0x10) eer::sq(at.w() + q, Q128{});
        set32(at, at.w() + 0x40);
    } while (at.lo != v0.lo);
    // the groups drawn this frame (their nearest depth set) and the mips they need: 3 nearer than the group's distance,
    // else 1 when nearer than twice it
    for (;;) {
        const bool end = t1.lo == t2.lo;
        set32(t1, t1.w() + 1);
        if (end) break;
        set32(at, lw(t7.w()));
        set32(t7, t7.w() + 4);
        set32(v0, lw(t6.w()));
        set32(t6, t6.w() + 4);
        set32(t3, t3.w() + 0x10);
        if (at.lo == t0.lo) continue;  // not drawn
        set32(v1, v0.w() << 1);
        set32(a0, t1.w() - 1);
        set32(v1, v1.w() - at.w());
        sw(t4.w(), a0.w());
        if (static_cast<int64_t>(v1.lo) <= 0) {
            set32(v1, v0.w() - at.w());
            continue;
        }
        set32(v1, v0.w() - at.w());
        const bool near = static_cast<int64_t>(v1.lo) > 0;
        set32(v1, near ? 3 : 1);
        set32(t4, t4.w() + 4);
        set32(at, t3.w() - 0x10);
        set32(v0, 0xff);
        for (;;) {
            a0.lo = lbu(at.w());
            set32(at, at.w() + 1);
            const bool listed = a0.lo != v0.lo;
            set32(a0, a0.w() + t5.w());
            if (!listed) break;
            a1.lo = lbu(a0.w());
            a1.lo |= v1.lo;
            sb(a0.w(), a1.w());
        }
    }
    set32(at, 0xffffffffu);
    sw(t4.w(), at.w());
    t3 = eer::lq(LV(0x001da090));  // the GS upload's templates (BITBLTBUF / TRXPOS / TRXREG / TRXDIR, the image's GIF tag)
    t4 = eer::lq(LV(0x001da0a0));
    t5 = eer::lq(LV(0x001da0b0));
    t6 = eer::lq(LV(0x001da0c0));
    t7 = eer::lq(LV(0x001da0d0));
    set32(t2, LV(0x002002f0));  // the textures' VRAM slots
    set32(a3, LV(0x001ffef0));  // the textures' descriptors
    set32(t0, SPR + 0x3e00);
    set32(t1, lw(LV(0x001e008c)));
    set32(t1, t1.w() + t0.w());
    // one GS upload per mip (v1 log2 its size): the templates, the base pointer and width, the size, the image by REF;
    // its VRAM slot (in blocks) into the slot's half `half` (0 the big mip, 2 the small); true when past the GS memory
    // (the upload then undone: the end)
    auto upload = [&](uint32_t half) {
        eer::sq(t8.w(), t3);
        eer::sq(t8.w() + 0x10, t4);
        eer::sq(t8.w() + 0x20, t5);
        eer::sq(t8.w() + 0x30, t6);
        eer::sq(t8.w() + 0x40, Q128{});
        set32(at, 0x53);
        eer::sq(t8.w() + 0x50, t7);
        sw(t8.w() + 0x48, at.w());
        sh(t8.w() + 0x24, t9.w());
        set32(v0, v1.w() - 6);
        set32(at, 1);
        if (static_cast<int64_t>(v0.lo) > 0) {
            set32(v0, at.w() << (v0.w() & 31));
            sb(t8.w() + 0x26, v0.w());
        }
        set32(at, at.w() << (v1.w() & 31));
        set32(v0, 1);
        sw(t8.w() + 0x30, at.w());
        set32(v0, v0.w() << (v1.w() & 31));
        sw(t8.w() + 0x34, at.w());
        set32(v0, v0.w() << (v1.w() & 31));
        if (half == 2) {  // the small mip: its image after the big one's
            set32(at, v0.w() << 2);
            set32(v0, v0.w() >> 4);
            set32(a0, a0.w() + at.w());
        } else {
            set32(v0, v0.w() >> 4);
        }
        set32(at, 0x8000u + v0.w());
        sw(t8.w() + 0x50, at.w());
        eer::sq(t8.w() + 0x60, Q128{});
        set32(at, 0x30000000u + v0.w());
        sw(t8.w() + 0x64, a0.w());
        sw(t8.w() + 0x60, at.w());
        set32(at, 0x50000000u + v0.w());
        set32(v0, v0.w() >> 4);
        sh(t2.w() - 4 + half, t9.w());
        set32(t9, t9.w() + v0.w());
        sw(t8.w() + 0x6c, at.w());
        set32(v0, t9.w() - 0x3ffb);
        set32(t8, t8.w() + 0x70);
        return static_cast<int64_t>(v0.lo) > 0;
    };
    for (;;) {
        const bool end = t0.lo == t1.lo;
        at.lo = lbu(t0.w());
        if (end) break;
        set32(t0, t0.w() + 1);
        set32(a0, lw(a3.w()));
        set32(a3, a3.w() + 4);
        sw(t2.w(), 0);
        set32(t2, t2.w() + 4);
        if (at.lo == 0) continue;
        v0.lo = at.lo & 2;
        set32(v1, a0.w() >> 28);
        set32(a0, a0.w() << 4);
        set32(a0, a0.w() >> 4);
        if (v0.lo != 0 && upload(0)) {
            set32(t8, t8.w() - 0x70);
            break;
        }
        set32(v1, v1.w() - 1);
        if (upload(2)) {
            set32(t8, t8.w() - 0x70);
            break;
        }
    }
    sw(kCursor(), t8.w());
    set32(v0, t9.w() << 8);
    const Q128* const out[] = {&at, &v0, &v1, &a0, &a1, &a2, &a3, &t0, &t1, &t2, &t3, &t4, &t5, &t6, &t7};
    for (int i = 0; i < 15; ++i) r.r[R_AT + i] = *out[i];
    r.r[R_T8] = t8;
    r.r[R_T9] = t9;
}

// orig: 0x004379e0
void moby_texture_slots(OrigRegs& r) {
    // the groups drawn (0x200ab0, -1 ended): each class's (0x1fd200) texture entries (+0x20: 16 bytes each, texture ids
    // ended by 0xff, +0xc the packets, sign bit the last entry); a texture's VRAM slots (0x2002f0: big / small mip, 0 not
    // uploaded) into the TBP of its packet's two TEX0 words (+0x30 / +0x40, 0x40 per texture). (Hand-written: its
    // registers as the original's, those it hands back among them.)
    Q128 v0, v1 = r.r[R_V1], a0 = r.r[R_A0], a1 = r.r[R_A1], a2 = r.r[R_A2], a3 = r.r[R_A3], t0 = r.r[R_T0], t1 = r.r[R_T1];
    Q128 t2 = r.r[R_T2], t3 = r.r[R_T3], t4 = r.r[R_T4], t5 = r.r[R_T5], t6 = r.r[R_T6], t7 = r.r[R_T7];
    set32(v0, LVHI(0x00200ab0));
    set32(v1, lw(LV(0x00200ab0)));
    set32(a0, LV(0x00200ab0));
    if (static_cast<int64_t>(v1.lo) >= 0) {
        set32(v0, LVHI(0x001fd200));
        set32(t7, LV(0x001fd200));
        set32(t3, 0x7fffffff);
        set32(t6, 0xff);
        set32(t5, LVHI(0x002002f0));
        set32(v0, lw(a0.w()));
        set32(t4, a0.w() + 4);
        for (;;) {
            set32(v0, v0.w() << 2);
            set32(v0, v0.w() + t7.w());
            set32(v1, lw(v0.w()));
            set32(t0, lw(v1.w() + 0x20));
            for (;;) {
                set32(v1, lw(t0.w() + 0xc));
                a3.lo = t0.lo;
                v0.lo = lbu(t0.w());
                v1.lo &= t3.lo;
                if (v0.lo != t6.lo) {
                    set32(a2, 0xffffc000u);
                    set32(t2, LV(0x002002f0));  // (lui t5 + addiu 0x2f0: the whole address, the level in memory's)
                    set32(t1, 0xff);
                    v0.lo = lbu(a3.w());
                    do {
                        set32(v0, v0.w() << 2);
                        set32(a1, v0.w() + t2.w());
                        set32(a0, static_cast<uint32_t>(lh(a1.w())));
                        if (a0.lo != 0) {
                            set32(v0, lw(v1.w() + 0x30));
                            v0.lo &= a2.lo;
                            v0.lo |= a0.lo;
                            sw(v1.w() + 0x30, v0.w());
                        }
                        set32(a0, static_cast<uint32_t>(lh(a1.w() + 2)));
                        set32(a3, a3.w() + 1);
                        if (a0.lo != 0) {
                            set32(v0, lw(v1.w() + 0x40));
                            v0.lo &= a2.lo;
                            v0.lo |= a0.lo;
                            sw(v1.w() + 0x40, v0.w());
                        }
                        v0.lo = lbu(a3.w());
                        set32(v1, v1.w() + 0x40);
                    } while (v0.lo != t1.lo);
                }
                set32(v0, lw(t0.w() + 0xc));
                set32(t0, t0.w() + 0x10);
                if (static_cast<int64_t>(v0.lo) < 0) break;
            }
            a0.lo = t4.lo;
            set32(v0, lw(a0.w()));
            set32(t4, a0.w() + 4);
            if (static_cast<int64_t>(v0.lo) < 0) break;
        }
    }
    const Q128* const out[] = {&v0, &v1, &a0, &a1, &a2, &a3, &t0, &t1, &t2, &t3, &t4, &t5, &t6, &t7};
    for (int i = 0; i < 14; ++i) r.r[R_V0 + i] = *out[i];
}

// orig: 0x00437eb0
void moby_joints(OrigRegs& r) {
    const EeFrame frame(0x10);
    frame.save(0, r.r[R_RA]);
    const Q128 ra = r.r[R_RA];
    r.set(R_A0, 0);
    r.set(R_V0, static_cast<uint32_t>(sys_flush_cache(0, r.w(R_A1), r.w(R_A2), r.w(R_A3), r.w(R_T0))));
    lve::mem_copy128(SPR + 0x3800, LV(0x002bf5a0), 0x800);
    r.set(R_A2, 0x800);
    r.set(R_A0, lw(LV(0x001dfbf0)));  // the ring's start
    r.set(R_A1, lw(LV(0x001dfbf8)));  // the work area
    r.set(R_RA, LV(0x00437ee8));
    r.as_callee(0x0043e998, kLive_43e998, 0x00000000u, [&] { moby_skin_all(r); });
    r.r[R_RA] = ra;
}

namespace perf {
void (*g_skin_batch_begin)(uint32_t) = nullptr;  // (host, M28d: perf/skin_batch.h)
void (*g_skin_batch_end)() = nullptr;
}  // namespace perf

// orig: 0x0043e998
void moby_skin_all(OrigRegs& r) {
    // (hand-written: the caller's s0..s7, gp, sp, s8 and ra kept at 0x201d80 while it runs, a0 / a1 in f0 / f1)
    const uint32_t kSave = LV(0x00201d80);
    static constexpr int kSaved[] = {R_S0, R_S1, R_S2, R_S3, R_S4, R_S5, R_S6, R_S7, R_GP, R_SP, R_S8, R_RA};
    r.r[R_SP].lo = OrigRegs::sx(ee_stack_ptr());
    r.set(R_AT, kSave);
    for (int i = 0; i < 12; ++i) sd(kSave + 8 * i, r.r[kSaved[i]].lo);
    const uint32_t work = r.w(R_A1);
    uint32_t rec = r.w(R_A0);
    r.f0 = eer::u2f(rec);
    r.set(R_AT, lw(rec));
    if (perf::g_skin_batch_begin != nullptr) perf::g_skin_batch_begin(work);  // (host, M28d: perf/skin_batch.h)
    while (r.w(R_AT) != 0) {
        r.set(R_A0, rec);
        r.set(R_A1, work);
        perf::pose::call(r, LV(0x0043e9f0), 0x0307ffcau);  // the record's joints' pose (the engine's: src/perf/pose.h)
        r.set(R_A0, rec);
        r.set(R_A1, work);
        r.hook(0x003f6ff0, LV(0x0043ea00), 0x63ffffc8u);  // the record skinned (rac1 moby_skin): the next record
        rec = r.w(R_V0);
        r.set(R_AT, lw(rec));
        r.set(R_A0, rec);
        r.f0 = eer::u2f(rec);
    }
    if (perf::g_skin_batch_end != nullptr) perf::g_skin_batch_end();  // (host, M28d)
    r.set(R_AT, 0x1000d000);
    do r.set(R_V0, eer::lw_(0x1000d000) & 0x100); while (r.w(R_V0) != 0);  // the scratchpad's DMA from it done
    r.set(R_AT, kSave);
    for (int i = 0; i < 12; ++i) r.r[kSaved[i]].lo = ld(kSave + 8 * i);
}

// orig: (none) the call whose return address is `ra`, to the function the level in memory itself calls there (its jal's target):
// for a function that is another one on some level, so that level 1's address has no copy there (level 8: 0x404440 and 0x4044a0
// hide a moby of the list's view and show it again, in the place of level 1's empty 0x421dd0 and 0x421dd8)
static void level_call(OrigRegs& r, uint32_t ra) {
    const uint32_t target = (lw(ra - 8) & 0x03ffffffu) << 2;
    r.call(ra, 0x00000000u, [&] {
        return dispatch_tr(target, r.r[R_A0].lo, r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo, r.r[R_T1].lo, r.r[R_T2].lo, r.r[R_T3].lo,
                           r.f0, r.fa[0], r.fa[1], r.fa[2], r.fa[3], r.fa[4], r.fa[5], r.fa[6], r.fa[7]);
    });
}

// orig: 0x004009b8
void moby_pass_mode2(OrigRegs& r) {
    // the mobys of the list *(0x1e6e50) (+0x40: up to four) drawn under their own view (+0x10..+0x18 its rotation, +0x0 its
    // position; the camera 0x1e2a40 / 0x1e2a60 replaced while they draw, and the projection's +0xb0 put back after), then
    // the list's quads (+0x20, +0x2c of them) and their extras (+0x30); without the list the pass as in the other modes
    const EeFrame frame(0x580);
    const uint32_t sp = frame.sp;
    static constexpr int kSaved[] = {R_S4, R_S0, R_S1, R_S2, R_S3, R_S5, R_S6, R_S7, R_S8, R_RA};
    static constexpr uint32_t kAt[] = {0x540, 0x520, 0x528, 0x530, 0x538, 0x548, 0x550, 0x558, 0x560, 0x568};
    for (int i = 0; i < 10; ++i) frame.save(kAt[i], r.r[kSaved[i]]);
    float f20 = 0.0f;
    sw(sp + 0x570, eer::f2u(f20));
    level_call(r, LV(0x004009ec));  // (0x421dd0: empty, but on level 8)
    r.set(R_V0, LV(0x001e6e00));
    r.set(R_S4, lw(LV(0x001e6e50)));  // the list
    const uint32_t list = r.w(R_S4);
    if (list == 0) {
        r.hook(0x00438120, LV(0x00400dbc), 0x00000ff0u);  // the pass as in the other modes
    } else {
        r.set(R_S6, 0);  // the list's mobys
        r.set(R_RA, LV(0x00400a08));
        r.as_callee(0x00437f80, kLive_437f80, 0x000000f2u, [&] { moby_pass_start(r); });
        r.set(R_S3, 0);
        lve::spr_moby_fill();
        r.set(R_S7, LVHI(0x001e2a60));
        lve::spr_moby_save();
        r.set(R_S5, sp + 0x400);
        r.set(R_S8, LVHI(0x001e7600));
        r.set(R_S2, LV(0x001d6210));
        r.set(R_S1, sp + 0x450);
        // the list's mobys (+0x40..+0x4c, 0 ended): each one's 0x4388e8, its +0x34 bit 0 set (hidden from the pass)
        for (; static_cast<int32_t>(r.w(R_S3)) < 4; r.set(R_S3, r.w(R_S3) + 1)) {
            r.set(R_V0, r.w(R_S3) << 2);
            r.set(R_V0, list + r.w(R_V0));
            r.set(R_S0, lw(r.w(R_V0) + 0x40));
            r.set(R_A1, 0x00400000);
            if (r.w(R_S0) == 0) break;
            r.move(R_A0, R_S0);
            r.set(R_A1, 0x00404040);
            r.set(R_A2, 0xe);
            r.set(R_A3, 0);
            r.set(R_T0, 0);
            r.hook(0x004388e8, LV(0x00400a68), 0x00000180u);
            r.set(R_S6, r.w(R_S6) + 1);
            r.set(R_V0, lhu(r.w(R_S0) + 0x34) | 1);
            sh(r.w(R_S0) + 0x34, r.w(R_V0));
        }
        // the level's mobys
        r.set(R_A0, lw(LV(0x001e009c)));
        r.set(R_A1, 0xffffffffu);
        r.set(R_S3, 0);
        r.set(R_RA, LV(0x00400a90));
        r.as_callee(0x00438040, kLive_438040, 0x43fcff80u, [&] { moby_draw_list(r); });
        // the list's mobys shown again
        r.set(R_S0, lw(list + 0x40));
        r.set(R_V1, list + 0x40);
        if (r.w(R_S0) != 0) {
            r.set(R_V0, lhu(r.w(R_S0) + 0x34));
            for (;;) {
                r.set(R_V0, r.w(R_V0) & 0xfffe);
                sh(r.w(R_S0) + 0x34, r.w(R_V0));
                r.set(R_S3, r.w(R_S3) + 1);
                r.set(R_V0, static_cast<int32_t>(r.w(R_S3)) < 4 ? 1 : 0);
                r.set(R_V1, r.w(R_V1) + 4);
                if (r.w(R_V0) == 0) break;
                r.set(R_S0, lw(r.w(R_V1)));
                if (r.w(R_S0) == 0) break;
                r.set(R_V0, lhu(r.w(R_S0) + 0x34));
            }
        }
        // the camera 0x1e2a60 kept at sp + 0x400, 0x1e2a40 at sp + 0x440, the projection's +0xb0 in f20; the list's view
        r.set(R_S0, LV(0x001e2a60));
        r.set(R_A2, 0x40);
        r.set(R_A0, sp + 0x400);
        r.set(R_A1, LV(0x001e2a60));
        lve::mem_copy128(sp + 0x400, LV(0x001e2a60), 0x40);
        r.r[R_V1] = eer::lq(LV(0x001e2a40));
        r.set(R_V0, LV(0x001e7600));
        f20 = eer::u2f(lw(LV(0x001e76b0)));
        r.set(R_A1, 8);
        r.set(R_AT, 0x3f800000);
        r.fa[0] = 1.0f;
        r.set(R_A0, 8);
        eer::sq(sp + 0x440, r.r[R_V1]);
        r.tr(0x004004e8, LV(0x00400b08), 0x0000ffe2u);
        r.set(R_A0, sp + 0x450);
        r.tr(0x0012ff40, LV(0x00400b10), 0x00000000u);  // the matrix at sp + 0x450 (rac1's matrix_identity)
        r.fa[0] = eer::u2f(lw(list + 0x10));
        r.set(R_A0, sp + 0x450);
        r.set(R_A1, sp + 0x450);
        r.tr(0x00130088, LV(0x00400b20), 0x000001c2u);  // rotated by +0x10
        r.fa[0] = eer::u2f(lw(list + 0x14));
        r.set(R_A0, sp + 0x450);
        r.set(R_A1, sp + 0x450);
        r.tr(0x00130130, LV(0x00400b30), 0x000001c2u);  // by +0x14
        r.fa[0] = eer::u2f(lw(list + 0x18));
        r.set(R_A0, sp + 0x450);
        r.set(R_A1, sp + 0x450);
        r.tr(0x0012ffe0, LV(0x00400b40), 0x00000182u);  // by +0x18
        r.set(R_A1, sp + 0x450);
        r.set(R_A0, LV(0x001e2a60));
        r.set(R_A2, 0x40);
        lve::mem_copy128(LV(0x001e2a60), sp + 0x450, 0x40);
        r.r[R_V0] = eer::lq(list);
        eer::sq(LV(0x001e2a40), r.r[R_V0]);
        mrpw::view_inner_begin();  // (host: in a widened view, this one in the game's own shape)
        lve::render_view_setup();
        r.set(R_V0, LVHI(0x001f1b40));
        r.set(R_T0, LV(0x001d6220));
        r.set(R_V1, LV(0x001f1b40));
        r.r[R_A2] = eer::lq(LV(0x001d6220));
        r.set(R_V0, LV(0x001d6230));
        r.set(R_T0, LV(0x001d6240));
        r.r[R_A0] = eer::lq(LV(0x001d6230));
        r.set(R_A3, 1);
        r.r[R_A1] = eer::lq(LV(0x001d6210));
        r.r[R_V0] = eer::lq(LV(0x001d6240));
        eer::sq(LV(0x001f1b40), r.r[R_A1]);  // the light set 0 from 0x1d6210..
        eer::sq(LV(0x001f1b70), r.r[R_V0]);
        eer::sq(LV(0x001f1b60), r.r[R_A2]);
        eer::sq(LV(0x001f1b50), r.r[R_A0]);
        if (r.w(R_S6) == 1) {  // one: drawn from its place
            r.set(R_A0, lw(list + 0x40));
            r.set(R_A1, 1);
            r.set(R_RA, LV(0x00400ba4));
            r.as_callee(0x00438040, kLive_438040, 0x43fcfffau, [&] { moby_draw_list(r); });
        } else {  // several: copied to sp.. (0x100 each), drawn from there
            r.set(R_S2, sp);
            r.set(R_S1, list + 0x40);
            r.set(R_S3, 3);
            do {
                r.set(R_S0, lw(r.w(R_S1)));
                r.move(R_A0, R_S2);
                if (r.w(R_S0) != 0) {
                    r.move(R_A1, R_S0);
                    r.set(R_A2, 0x100);
                    const uint32_t d = r.w(R_S2);
                    r.set(R_S2, r.w(R_S2) + 0x100);
                    lve::mem_copy128(d, r.w(R_S0), 0x100);
                }
                r.set(R_S3, r.w(R_S3) - 1);
                r.set(R_S1, r.w(R_S1) + 4);
            } while (static_cast<int32_t>(r.w(R_S3)) >= 0);
            r.move(R_A1, R_S6);
            r.set(R_A0, sp);
            r.set(R_RA, LV(0x00400bec));
            r.as_callee(0x00438040, kLive_438040, 0x43fcfffau, [&] { moby_draw_list(r); });
        }
        r.set(R_S0, LV(0x001e2a60));
        r.tr(0x00400570, LV(0x00400bf4), 0x0300f07au);
        r.set(R_V0, LV(0x001e7600));
        r.set(R_S1, 0);
        sw(LV(0x001e76b0), eer::f2u(f20));  // the projection's +0xb0 back
        // (host: the widened view's set-up again in its place: from +0xb0 alone the y tangent would be the widened x one's)
        if (!mrpw::view_inner_end()) r.tr(0x003ffac8, LV(0x00400c04), 0x0000ff82u);
        r.set(R_A2, 0x40);
        r.set(R_A1, sp + 0x400);
        r.set(R_A0, LV(0x001e2a60));
        lve::mem_copy128(LV(0x001e2a60), sp + 0x400, 0x40);  // the camera back
        r.r[R_V0] = eer::lq(sp + 0x440);
        eer::sq(LV(0x001e2a40), r.r[R_V0]);
        lve::render_view_setup();
        lve::packet_ad(0x42, 0x8000000044ull);
        lve::packet_ad(8, 5);
        r.set(R_A0, 8);
        r.set(R_A1, 5);
        lve::packet_ref_1da2f0();
        lve::spr_moby_load();
        r.set(R_RA, LV(0x00400c58));
        r.as_callee(0x004380c0, kLive_4380c0, 0x0312ff60u, [&] { moby_pass_end(r); });
        // the list's quads (+0x20: 0x40 bytes each, +0x2c of them), each with its texture's UVs about 0.5
        r.set(R_A0, LV(0x001e6e00));
        r.set(R_V0, lw(LV(0x001e6e50)));
        r.set(R_V1, lw(r.w(R_V0) + 0x2c));
        r.set(R_A3, 0);
        if (static_cast<int32_t>(r.w(R_V1)) > 0) {
            r.set(R_AT, 0x3f000000);
            f20 = 0.5f;
            r.set(R_S6, sp + 0x4e0);
            r.set(R_S8, LV(0x001d61e8));
            r.set(R_S5, sp + 0x4e4);
            r.set(R_S7, LV(0x001d61f8));
            r.set(R_S3, sp + 0x490);
            do {
                r.set(R_A0, lw(LV(0x001d6260)));
                r.set(R_A1, 5);
                r.set64(R_V1, ld(0x001d4c30));
                r.set64(R_A2, 0x8000000044ull);
                r.set64(R_V0, 0x0000ff9000000260ull);
                r.set(R_S0, r.w(R_A3) + 1);
                sd(sp + 0x500, r.r[R_A1].lo);
                r.set(R_S2, r.w(R_S1) + 4);
                sd(sp + 0x518, r.r[R_A2].lo);
                r.set(R_T1, r.w(R_S1) << 4);
                sw(sp + 0x4d0, r.w(R_A0));
                r.set(R_T0, sp + 0x490);
                sw(sp + 0x4dc, r.w(R_A0));
                r.move(R_A3, R_S5);
                sw(sp + 0x4d8, r.w(R_A0));
                r.move(R_A2, R_S7);
                sw(sp + 0x4d4, r.w(R_A0));
                r.move(R_A1, R_S6);
                sd(sp + 0x510, r.r[R_V0].lo);
                r.move(R_A0, R_S8);
                sd(sp + 0x508, r.r[R_V1].lo);
                r.set(R_T2, 3);
                float f0 = 0.0f;
                do {  // the four corners: u, v from 0x1d61e8.. / 0x1d61f8.. times +0x24 / +0x28, plus 0.5; the quad's qword
                    const float f1 = eer::u2f(lw(r.w(R_A0)));
                    r.set(R_T2, r.w(R_T2) - 1);
                    f0 = eer::u2f(lw(list + 0x24));
                    r.set(R_A0, r.w(R_A0) + 4);
                    const float f2 = eer::u2f(lw(r.w(R_A2)));
                    f0 = eer::fpu_mul(f0, f1);
                    r.set(R_A2, r.w(R_A2) + 4);
                    f0 = eer::fpu_add(f0, f20);
                    sw(r.w(R_A1), eer::f2u(f0));
                    r.set(R_A1, r.w(R_A1) + 8);
                    f0 = eer::u2f(lw(list + 0x28));
                    f0 = eer::fpu_mul(f0, f2);
                    f0 = eer::fpu_add(f0, f20);
                    sw(r.w(R_A3), eer::f2u(f0));
                    r.set(R_A3, r.w(R_A3) + 8);
                    r.set(R_V0, lw(list + 0x20));
                    r.set(R_V0, r.w(R_T1) + r.w(R_V0));
                    r.r[R_V1] = eer::lq(r.w(R_V0));
                    r.set(R_T1, r.w(R_T1) + 0x10);
                    eer::sq(r.w(R_T0), r.r[R_V1]);
                    r.set(R_T0, r.w(R_T0) + 0x10);
                } while (static_cast<int32_t>(r.w(R_T2)) >= 0);
                r.f0 = f0;
                r.move(R_A0, R_S3);
                r.set(R_A1, 0);
                r.set(R_A2, 0);
                r.tr(0x00405a58, LV(0x00400d68), 0x038fffd2u);  // the quad (rac1's effect quads)
                r.set(R_V0, lw(list + 0x30));
                r.set(R_A1, r.w(R_S1) << 4);
                if (r.w(R_V0) != 0) {
                    r.set(R_V0, lw(list + 0x20));
                    r.set64(R_A2, ld(0x001d4c30));
                    r.set(R_A0, list);
                    r.set(R_A1, r.w(R_V0) + r.w(R_A1));
                    r.tr(0x00400590, LV(0x00400d8c), 0x0380ff72u);
                }
                r.set(R_V1, LVHI(0x001e6e50));
                r.move(R_A3, R_S0);
                r.set(R_V0, LV(0x001e6e00));
                r.set(R_V1, lw(LV(0x001e6e50)));
                r.set(R_V0, lw(r.w(R_V1) + 0x2c));
                r.set(R_V0, static_cast<int32_t>(r.w(R_A3)) < static_cast<int32_t>(r.w(R_V0)) ? 1 : 0);
                r.move(R_S1, R_S2);
            } while (r.w(R_V0) != 0);
        }
    }
    level_call(r, LV(0x00400dc4));  // (0x421dd8: empty, but on level 8)
    for (int i = 0; i < 10; ++i) r.r[kSaved[i]].lo = ld(sp + kAt[i]);
}

}  // namespace rac3
