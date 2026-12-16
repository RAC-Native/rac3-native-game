// The widened view (M7: Options > Graphics > Aspect Ratio and Field of View; rac2-native-game's docs/widescreen.md and rac1-native-game's
// shadow runs, adapted): the game's state is the 4:3 game's - EE memory, the registers, VU0, the hardware's (but one value, below) -
// and the picture is the frame drawn in a wider projection (Hor+). Host code (`// orig: (none)`), outside src/game/: no regeneration.
//
// The once run (the default; RAC3_VIEW_RUNS=0): the draw frame runs one time, widened, as a widescreen patch on the PS2 does: the
// projection set up wider (and the Level of Detail's distances scaled) for the frame and put back after it; the mobys' drawn flags
// stay the 4:3 view's (moby_draw.cpp, g_view_own_cull). The drawing's own data in EE memory (the packet, the lists, the lit colours'
// caches) is the widened view's, so the memory is not the 4:3 game's byte for byte: the double run stays for what compares it
// (RAC3_VIEW_RUNS=2: the gate's tours; view_widen_exact: online play, whose machines may have other views).
//
// The double run (RAC3_VIEW_RUNS=2; RAC3_VIEW_RUNS=1 the single run below): the draw frame
// (0x4010d0, the outermost hook there) runs twice from the same state when the view is not the original's:
//   1. the picture: on a journal of EE memory, the projection block 0x1e7600 set up again by projection_setup_scaled (a hand port of
//      RAC3's projection set-up 0x3ffac8, rac1's 0x1f7980 - xmatch.md) with its x tangent +0xb0 times the view's widening and the
//      field of view's scale, its y tangent +0xb4 times the field of view's scale (the game derives +0xb4 from +0xb0: the original
//      function cannot widen one without the other); everything the frame draws is culled and projected wider (the world passes,
//      the moby pass, the VU programs' constants, the effects); its transfers go to the DMA sink, the host's observers note it;
//      then every byte it changed is put back and the registers, VU0, the hardware's and the kernel's state with them
//      (src/host/ee_run_state.h);
//   2. the game's own: the same frame in the game's own projection, quietly (no transfer to the sink, no observer): what it leaves
//      is the game's state, as at 4:3.
// The frame packet both runs built is sent later, in parts (the next frame's start, 0x4c1d30, sends the first; the game's DMA
// handler each next one, the DMAC stopping at the packet's IRQ tags; main_loop.md §3): at each part's start (ee_hw_observe.h
// g_dma_kick_observer) the widened run's part is walked first into the sink (hw_dma_walk_copy) from memory as that run left it -
// the packet and the scratchpad the widened run's, elsewhere its bytes wherever memory still holds what the game's run left there -
// memory is put back, and the game's own transfer runs silent (hw_dma_silence). So the sink draws the widened frame while the game
// reads only its own. The game's occlusion queries read the widened picture's depth where it has the 4:3 point
// (view_picture_scale; settings.md: the sun flare's share, the one value the picture gives the game).
//
// The single run (M15; RAC3_VIEW_RUNS=1, not the default): the draw frame runs once as a sequence of steps - each pass at its hook point and the
// frame's own code between them (render_frame_window.h g_frame_step_wrap) - each step run twice in a row: first in the game's own
// world, quietly (own_view_run), then widened as it is. Memory holds the picture's world; the own world is kept beside it where the
// two differ: EE memory and the scratchpad by byte (g_own), the frame packet being written by page, the registers, VU0's registers
// and data, the hardware's registers. At the frame's end the own world is put in memory (as the double run's second run leaves it)
// and the packet's transfers read the picture's bytes where memory now holds the own ones (own_send). Its cost is the steps' second
// runs and the journals; measured, no faster than the double run on the tour. Level of Detail other than Original takes the double run.
// RAC3_VIEW_ORACLE=1 (testing): the double run, its first run a single run without the steps' own runs, and what that leaves that the
// game's own does not, by 16-byte line (RAC3_VIEW_ORACLE_SHOW=<lo>-<hi>,.. the words); RAC3_VIEW_ORACLE=2: the single run against the
// game's own run of each frame from the same state.
//
// With the defaults (4:3, field of view x1.00) the hook only calls the draw frame: nothing else runs.
#ifndef RAC3_RENDER_VIEW_WIDEN_H
#define RAC3_RENDER_VIEW_WIDEN_H

#include <cstdint>
#include <functional>

namespace rac3::mrpw {

// orig: (none) the widening (>= 1: the view's aspect over 4:3) and the field of view's scale the next draw frames take; set by the
// host from the Graphics settings each frame (any thread)
void view_widen_set(float widen, float fov);
// orig: (none) the hook at the draw frame 0x4010d0, outside every other there (the host, after the frame hooks' install)
void view_widen_install();
// orig: (none) the host's frame counter (the oracle's notes); the oracle's summary at exit (RAC3_VIEW_ORACLE)
void view_widen_frame(uint64_t frame);
void view_widen_report();
// orig: (none) the draw frame's run going on (the game's thread): 0 none or the single run, 1 the widened (the picture's), 2 the game's
// own (its drawing not shown: src/render/hud_wide.h notes nothing there)
int view_widen_run();
// orig: (none) on: the double run, the game's memory the 4:3 game's whatever the view (online play: every machine's the same); any thread
void view_widen_exact(bool on);
// orig: (none) the x / y tangents the last draw frame was drawn with (false: its own, the window not opened): render_view_snapshot
bool view_window_tangents(float& tx, float& ty);
// orig: (none) the last draw frame's picture's scale over the game's own view (false: not widened): its x and y tangents over the
// game's. A point of the game's 4:3 frame at (x, y) is in the widened picture at (c + (x - c) / sx, cy + (y - cy) / sy) about the
// screen's centre (the GS's Z read back for the game's occlusion queries, src/host/gs_display.cpp)
bool view_picture_scale(float& sx, float& sy);
// orig: (none) a second view inside the draw frame, into a small target of its own (the talking screens' character, the moby pass
// 0x400930: src/game/ovl/moby_pass.cpp): in the game's own 4:3 projection, its picture's shape. `begin` before that view's set-up;
// `end` in place of the projection set-up after it: the widened view's again. false: nothing done (the frame not widened, or the
// game's own run), the game's code as it is
bool view_inner_begin();
bool view_inner_end();
// orig: (none) the flight between two planets (view_flight.cpp): its own small draw frame 0x4d3460 run in the widened view, as the once
// run. false: not now (the view the game's own, online's exact one, the double run): `run` not called
bool view_widen_flight(const std::function<void()>& run);
// orig: (none) how many of those were drawn (the game's thread)
uint64_t view_flight_frames();
// orig: (none) the hook at 0x4d3460 (the host, after view_widen_install)
void view_flight_install();
// orig: (none) how many draw frames were drawn widened (the game's thread)
uint64_t view_widened_frames();

// orig: 0x003ffac8 (hand port, RAC3's projection set-up, rac1's projection_setup 0x1f7980) the projection block 0x1e7600 derived
// from its x tangent +0xb0: the y tangent (x times 0.755, 0.775 when 0x143950 is 0; over 4/3 with the game's 16:9 option 0x1439fd),
// then the tangents times `xs` / `ys` (the port's one change: 1 / 1 is the original), the side scales, the clip and screen
// constants, the VU's matrices and the copies the passes read (0x1e78c0.., 0x2eeb40.., 0x1da060..). On the game's thread.
void projection_setup_scaled(float xs, float ys);
// orig: (none) (testing, RAC3_VIEW_PROJ_CHECK=1) the port against the original on journals at each draw frame: false when they differ
bool projection_setup_check();

}  // namespace rac3::mrpw

#endif
