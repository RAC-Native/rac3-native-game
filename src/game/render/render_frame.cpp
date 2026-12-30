// Level 1's draw frame, ported by hand from rac1-native-game's render_frame (src/game/ovl/overlay_entry.cpp there) and
// adapted to RAC3's code (0x4010d0, docs/reversing/main_loop.md §5): the passes the bits of 0x1df9c4 select, each between
// its marker tags, the effects and the HUD in their texture blocks, the tints, the VU0 programs sent, the frame's time,
// then each world pass's second half after its DMA wait and the fog of the next frame. rac1's host additions (the MRP's
// shadows, the effect windows, the profiler zones) are left out: what the host needs of the frame its observers note at
// the hook points (src/mrp/frame_hooks.h), which the passes are called through (dispatch_hook_call).
//
// What differs from rac1's: the shrubs come after the first effect list (rac1: before it), the moby pass has a mode-2
// form (0x4009b8), RAC3 adds two draw lists (0x4026f0 after the particles, 0x4027b8 before the screen effects), the
// packets 0x1d0a50 / 0x1d2a50 and 0x4db630 after the effects block, the GUI's draw (0x433370) and the weapons' HUD with
// rac1's HUD, the per-camera fade of 0x1df9d8; the PAL branches are gone (one tie pass), the frame's time divides T1 by
// 9600 or 11520 by 0x143950.
#include <game/render/render_frame_port.h>
#include <game/hand_ports.h>

#include <game/common.h>
#include <game/lib/libkernel.h>
#include <game/level_entries.h>
#include <game/level_map.h>
#include <game/lib/orig_regs.h>
#include <game/ovl/moby_draw.h>
#include <game/ovl/moby_pass.h>
#include <game/ovl/moby_pass_port.h>
#include <game/ovl/options_page.h>
#include <game/render/packet.h>
#include <game/render/render_frame.h>
#include <game/render/render_frame_window.h>
#include <perf/tfrag_light.h>
#include <perf/tie_light.h>

#include <cstdlib>

namespace rac3 {

void (*g_hud_part_observer)(int part, bool after) = nullptr;
void (*g_frame_step_wrap)(int step, void (*run)(void*, int own), void* ctx) = nullptr;

namespace {
// (host) a HUD block's call between the observer's notes (render_frame_window.h)
template <class F>
void hud_part(int part, F&& f) {
    if (g_hud_part_observer != nullptr) g_hud_part_observer(part, false);
    f();
    if (g_hud_part_observer != nullptr) g_hud_part_observer(part, true);
}
// (host) a step of the draw frame through the widened view's wrapper (render_frame_window.h): run once, or twice (`own` 1: in the
// game's own world, then widened). Each run starts from the registers the step started with; the own world's run from the own
// world's: where they are as the last step's widened run left them, as its own run left them (the registers the steps hand on)
struct StepRegs {
    OrigRegs own{0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    OrigRegs wide{0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    bool valid = false;
};
StepRegs g_step_regs;
bool same(const eer::Q128& a, const eer::Q128& b) { return a.lo == b.lo && a.hi == b.hi; }
template <class F>
void frame_step(int step, OrigRegs& r, F&& f) {
    if (g_frame_step_wrap == nullptr) {
        f();
        return;
    }
    const OrigRegs r0 = r;
    OrigRegs own_out = r0;
    bool own_ran = false;
    auto run = [&](int own) {
        r = r0;
        if (own != 0 && g_step_regs.valid) {
            for (int i = 1; i < 32; ++i)
                if (same(r0.r[i], g_step_regs.wide.r[i])) r.r[i] = g_step_regs.own.r[i];
            if (r0.f0 == g_step_regs.wide.f0) r.f0 = g_step_regs.own.f0;
        }
        f();
        if (own != 0) own_out = r, own_ran = true;
    };
    g_frame_step_wrap(step, [](void* c, int own) { (*static_cast<decltype(run)*>(c))(own); }, &run);
    if (own_ran) {
        if (g_step_regs.valid) {  // (the registers this step did not change: the own world's still)
            for (int i = 1; i < 32; ++i)
                if (same(own_out.r[i], r0.r[i]) && same(r.r[i], r0.r[i]) && same(r0.r[i], g_step_regs.wide.r[i])) own_out.r[i] = g_step_regs.own.r[i];
        }
        g_step_regs.own = own_out;
        g_step_regs.wide = r;
        g_step_regs.valid = true;
    } else {
        g_step_regs.valid = false;
    }
}
uint32_t kPassBits() { return LV(0x001df9c4); }  // the passes' mask (the modes' draws store it: 0x100ff)
uint32_t passes() { return lw(kPassBits()); }
}  // namespace

// orig: 0x004010d0
void render_frame(OrigRegs& r) {
    const EeFrame frame(0x20);
    frame.save(0x8, r.r[R_S1]);
    frame.save(0x0, r.r[R_S0]);
    const eer::Q128 s0_in = r.r[R_S0], s1_in = r.r[R_S1], ra_in = r.r[R_RA];
    frame.save(0x10, ra_in);
    const uint32_t camera = r.w(R_A0);
    r.move(R_S1, R_A0);  // (s1: the camera, for the callees that keep it)
    g_step_regs.valid = false;
    if (g_hud_part_observer != nullptr) g_hud_part_observer(0, false);  // (host: the draw frame's start)
    if (g_hud_part_observer != nullptr) g_hud_part_observer(10, false);  // (host: the frame's 3D section, up to the HUD block)

    frame_step(5, r, [&] {
        const uint32_t lv = lw(LV(0x001e0e70));
        if (lv == 0 || lh(lv + 4) != 0 || (lbu(kPassBits()) & 1) == 0) lve::packet_ref_1d07b0(0);
        lve::render_view_setup();
        lve::sub_00437500();
        if (g_zones_wrap != nullptr) g_zones_wrap([] { lve::zones_update(); });  // (host: a vid-comic's stage end)
        else lve::zones_update();
        lve::render_static_packets();
        sw(LV(0x001dfbdc), 0xffffffffu);
        sw(LV(0x001dbce0), 0);
        sw(LV(0x001dbce4), 0);
    });
    r.set(R_V1, lw(LV(0x001e0e70)));
    r.set(R_AT, LVHI(0x001e0e70));
    frame_step(13, r, [&] {
        if (r.w(R_V1) != 0 && (passes() & 1) != 0) r.hook(0x00405768, LV(0x00401174), 0x0300fffau);  // the sky
        if ((passes() & 2) != 0) r.hook(0x004adbc0, LV(0x00401190), 0x43feffe2u);                     // tfrag
    });
    frame_step(6, r, [&] {
        lve::packet_marker_hyp(0x02010000);
    });
    frame_step(14, r, [&] {
        if ((passes() & 4) != 0) r.hook(0x004af6d0, LV(0x004011b4), 0x43ffffe2u);  // tie
    });
    frame_step(7, r, [&] {
        lve::packet_marker_hyp(0x02020000);
        if ((passes() & 0x20) != 0 && lw(LV(0x001dfa10)) != 0) {  // the draw list 0x1e8900 in its texture block
            lve::packet_ref_1d9df0();
            lve::texture_block_begin(1);
            r.set(R_A0, 1);
            r.hook(0x004025b0, LV(0x004011f0), 0x00000010u);
            lve::texture_block_end();
            lve::packet_ref_1d9dc0();
        }
    });
    frame_step(15, r, [&] {
        if ((passes() & 8) != 0) r.hook(0x004a2198, LV(0x0040121c), 0x43ffffe2u);  // shrub
    });
    frame_step(8, r, [&] {
        lve::packet_marker_hyp(0x02040000);
        if (lbu(LV(0x001d6170)) != 0) lve::sub_00403518(static_cast<int32_t>(LV(0x001d6170)));
        if ((passes() & 0x20) != 0 && lw(LV(0x001dfa14)) != 0) {  // the draw list 0x1e8b00 in its texture block
            lve::packet_ref_1d9df0();
            lve::texture_block_begin(1);
            r.set(R_A0, 1);
            r.hook(0x00402628, LV(0x00401270), 0x00000010u);
            lve::texture_block_end();
            lve::packet_ref_1d9dc0();
        }
    });
    frame_step(16, r, [&] {
        if ((passes() & 0x10) != 0) {  // the mobys
            r.set(R_V0, 2);
            r.set(R_V1, lw(LV(0x001d6694)));
            if (r.w(R_V1) == 2) r.hook(0x004009b8, LV(0x004012a8), 0x0300fffau);
            else r.hook(0x00438120, LV(0x004012b8), 0x43ffffe2u);
        }
    });
    frame_step(9, r, [&] {
        lve::packet_marker_hyp(0x02080000);
        lve::texture_block_begin(0);
        if ((passes() & 0x20) != 0) {  // the 3D effects
            lve::packet_ref_1d9df0();
            if (lw(LV(0x001dfa08)) != 0) r.hook(0x004024e8, LV(0x004012fc), 0x00000000u);  // the draw list 0x1e8500
            lve::packet_ad(0x42, 0x8000000048ull);
            r.set(R_A0, 0x42);
            r.set64(R_A1, 0x8000000048ull);
            r.hook(0x003f4068, LV(0x00401318), 0x0000fff2u);  // the lens flare
            lve::packet_ref_1d9df0();
            r.hook(0x00402830, LV(0x00401328), 0x0380ffc2u);  // the decals
            lve::packet_ad(8, 5);
            lve::packet_ref_1d9df0();
            lve::packet_ad(0x47, 0x53001);
            r.set(R_A0, 0);
            r.set(R_A1, 0x53001);
            sys_flush_cache(0, r.w(R_A1), r.w(R_A2), r.w(R_A3), r.w(R_T0));
            r.hook(0x0045e810, LV(0x0040135c), 0x030fffc0u);  // the particles
            sw(LV(0x001dfbdc), 9);
            lve::packet_ad(0x47, 0x5360b);
            r.set(R_A0, 0x47);
            r.set(R_A1, 0x5360b);
            if (lw(LV(0x001dfa0c)) != 0) {  // the draw list 0x1e8700
                lve::packet_ref_1d9df0();
                r.hook(0x004026f0, LV(0x00401394), 0x00000010u);
            }
            lve::texture_block_end();
            uint32_t v0 = lw(LV(0x001dbcfc));
            if (lw(LV(0x001dbce0)) != 0) {
                lve::packet_ref_1d0a50();
                v0 = lw(LV(0x001dbcfc));
                if (lw(LV(0x001dbce0)) != 0) {
                    lve::packet_ref_1d2a50();
                    v0 = lw(LV(0x001dbcfc));
                }
            }
            if (v0 != 0) {
                lve::sub_004db630();
                v0 = lw(LV(0x001dbcfc));
            }
            sw(LV(0x001dbcfc), 0);
            sw(LV(0x001dbd00), v0);
            lve::texture_block_begin(0);
            if (lw(LV(0x001dfa38)) != 0) {  // the draw list 0x1dfa18
                lve::packet_ref_1d9df0();
                r.hook(0x004027b8, LV(0x00401420), 0x00000000u);
            }
            lve::packet_ad(0x42, 0x8000000044ull);
            r.move(R_A0, R_S1);
            r.set64(R_A1, 0x8000000044ull);
            r.hook(0x003f4fe0, LV(0x0040143c), 0x0000fff2u);  // the screen effects (the camera)
            lve::texture_block_end();
        }
        lve::packet_ref_1d0070();
    });
    if (g_hud_part_observer != nullptr) g_hud_part_observer(10, true);
    frame_step(10, r, [&] {
        lve::texture_block_begin(0);
        lve::packet_ref_1d9df0();
        if ((passes() & 0x180) != 0 && lve::mode_pending_is_hyp(3) == 0) {  // the HUD and the screen overlays
            lve::packet_ad(0x47, 0x33001);
            r.set(R_A0, 0x47);
            r.set(R_A1, 0x33001);
            lve::screen_bars();
            if ((passes() & 0x80) != 0) {
                lve::sub_004c78d8(0);
                r.set(R_A0, 0);
                hud_part(1, [&] { r.hook(0x00433370, LV(0x004014bc), 0x0300fff0u); });  // the GUI's draw
                r.set(R_S0, lw(LV(0x001dfdb8)));     // (kept across rac1's hud_draw)
                hud_part(2, [] { lve::hud_draw(); });
                sw(LV(0x001dfdb8), r.w(R_S0));
                hud_part(3, [] { lve::sub_00475248(); });
                hud_part(4, [] { lve::sub_004752b8(lw(0x001d52f0)); });
                hud_part(5, [] { lve::sub_00475280(); });
                hud_part(6, [] { lve::help_draw(); });
            }
        }
        if (lw(LV(0x001d6694)) == 2) hud_part(7, [] { lve::sub_00402d50(); });  // (rac1: the cutscene's subtitles)
        lve::texture_block_end();
    });
    frame_step(11, r, [&] {
        if ((passes() & 0x40) == 0) return;  // the tints, the fades, the flash
        lve::packet_ad(0x42, 0x8000000044ull);
        const uint32_t cam = LV(0x001e2ac0) + 0x460 * camera;
        const uint32_t ta = lbu(LV(0x001daea0));
        if (lw(cam + 0x450) != 0) lve::screen_tint(ta, lbu(LV(0x001daea1)), lbu(LV(0x001daea2)), lbu(LV(0x001daea3)));
        if (0.0f < eer::u2f(lw(LV(0x001df9d0))) && lw(LV(0x001d6698)) == 0) {  // the fade to black
            if (1.0f < eer::u2f(lw(LV(0x001df9d0)))) sw(LV(0x001df9d0), 0x3f800000u);
            const float a = eer::fpu_mul(eer::u2f(lw(LV(0x001df9d0))), 128.0f);
            lve::screen_tint(0, 0, 0, static_cast<int32_t>(eer::f2u(eer::cvt_w(a))));
        }
        if (0.0f < eer::u2f(lw(LV(0x001df9d8))) && lw(LV(0x001d6698)) == 0) {  // the fade to white (the camera's)
            if (1.0f < eer::u2f(lw(LV(0x001df9d8)))) sw(LV(0x001df9d8), 0x3f800000u);
            const float a = eer::fpu_mul(eer::u2f(lw(LV(0x001df9d8) + (camera << 2))), 128.0f);
            lve::screen_tint(0xff, 0xff, 0xff, static_cast<int32_t>(eer::f2u(eer::cvt_w(a))));
        }
        if (lbu(LV(0x001d60f4)) != 0 && lw(LV(0x001d6158)) != 0) lve::screen_flash();
    });
    lve::vif0_send(0x00100ae0);  // the VU0 micro programs
    r.set(R_A0, 0);
    sys_flush_cache(0, r.w(R_A1), r.w(R_A2), r.w(R_A3), r.w(R_T0));
    {  // the frame's time: T1 (unsigned) / 9600, or 11520 (0x143950 set)
        const uint32_t t1 = eer::lw_(0x10000800);  // (T1: the hardware register)
        float f;
        if (static_cast<int32_t>(t1) >= 0) {
            f = static_cast<float>(static_cast<int32_t>(t1));
        } else {
            f = static_cast<float>(static_cast<int32_t>((t1 & 1) | (t1 >> 1)));
            f = eer::fpu_add(f, f);
        }
        r.set(R_V1, lw(0x00143950));
        r.f0 = eer::fpu_div(f, r.w(R_V1) != 0 ? 11520.0f : 9600.0f);
        sw(LV(0x001dfbd0), eer::f2u(r.f0));
    }
    r.set(R_AT, LVHI(0x001dfbd0));
    lve::dma_wait(2);
    r.set(R_V0, passes() & 2);
    if (r.w(R_V0) != 0) {  // tfrag's lighting and end
        frame_step(1, r, [&] {
            r.set(R_A0, LV(0x0023c180));
            perf::tfrag_light::call(r, LV(0x0040172c), 0x407ffff2u);  // (0x4aec50; M54: by hand, src/perf/tfrag_light.h)
            lve::world_tfrag_end();
        });
    }
    lve::dma_wait(4);
    r.set(R_V0, passes() & 4);
    if (r.w(R_V0) != 0) {  // the ties': their three quadwords 0x1e7790.. to 0x2eeb00.., then the lighting and end
        frame_step(2, r, [&] {
            r.set(R_V0, LV(0x001e77a0));
            r.set(R_V1, LV(0x002eeb00));
            r.r[R_A0] = eer::lq(LV(0x001e77c0));
            r.r[R_A1] = eer::lq(LV(0x001e77a0));
            r.r[R_A2] = eer::lq(LV(0x001e7790));
            eer::sq(LV(0x002eeb20), r.r[R_A0]);
            eer::sq(LV(0x002eeb00), r.r[R_A1]);
            eer::sq(LV(0x002eeb10), r.r[R_A2]);
            perf::tie_light::call(r, LV(0x00401778), 0x4307fff2u);  // (0x4b3368; M55: by hand, src/perf/tie_light.h)
            lve::world_tie_end();
        });
    }
    lve::dma_wait(8);
    r.set(R_V0, passes() & 8);
    if (r.w(R_V0) != 0) {  // the shrubs' lighting and end
        frame_step(3, r, [&] {
            r.set(R_A0, LV(0x0023a070));
            r.tr(0x004a3d80, LV(0x004017a4), 0x0002fcf0u);
            lve::world_shrub_end();
        });
    }
    lve::dma_wait(0x10);
    r.set(R_V0, passes() & 0x10);
    if (r.w(R_V0) != 0) {  // the mobys' textures' slots
        frame_step(4, r, [&] {
            r.set(R_RA, LV(0x004017d0));
            r.as_callee(0x004379e0, kLive_4379e0, 0x00000fe0u, [&] { moby_texture_slots(r); });
        });
    }
    frame_step(12, r, [&] {
        r.move(R_A0, R_S1);
        lve::fog_setup(camera);
    });
    r.r[R_S0] = s0_in;
    r.r[R_S1] = s1_in;
    r.r[R_RA] = ra_in;
    r.set(R_AT, LVHI(0x001dfc10));
    sw(LV(0x001dfc10), 0);
}

// ---- the hooks ----

namespace {
bool g_ports_on = false;
const PortPoint kPoints[] = {
    {0x004010d0, "render_frame", &port_hook<&render_frame, 1, kLive_4010d0>},
    {0x00438120, "moby_pass", &port_hook<&moby_pass, 1, kLive_438120>},
    {0x004009b8, "moby_pass_mode2", &port_hook<&moby_pass_mode2, 1, kLive_4009b8>},
    {0x0043ea78, "moby_draw_loop", &port_hook<&moby_draw_loop, 1, kLive_43ea78>},
    {0x0048ce58, "options_page_start", &port_hook<&options_page_start, 1, kLive_48ce58>},  // (M7: options_page.h)
};
}  // namespace

const PortPoint* render_port_points(int* count) {
    *count = static_cast<int>(sizeof kPoints / sizeof kPoints[0]);
    return kPoints;
}

bool render_ports_install() {
    const char* e = std::getenv("RAC3_HAND_PORTS");
    if (e != nullptr && e[0] == '0') return false;
    for (const PortPoint& p : kPoints)
        if (!hand_ports::generated(p.name)) dispatch_set_hook(p.addr, p.hook);
    g_ports_on = true;
    return true;
}

bool render_ports_on() { return g_ports_on; }

}  // namespace rac3
