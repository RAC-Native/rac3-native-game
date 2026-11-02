// The widened view (M7: Options > Graphics > Aspect Ratio and Field of View; rac2-native-game's docs/widescreen.md and
// rac1-native-game's render_view_projection, adapted): the game only ever sees its own 4:3 projection; a wider one (Hor+) exists only
// while a draw frame runs. Host code (`// orig: (none)`), outside src/game/: no regeneration.
//
// At the draw frame's start (0x4010d0, the hand port in src/game/render/render_frame.cpp calls view_window_open) the projection block
// 0x1e7600 is set up again by projection_setup_scaled (a hand port of RAC3's projection set-up 0x3ffac8, rac1's 0x1f7980 -
// xmatch.md), its x tangent +0xb0 times the view's widening and the field of view's scale, its y tangent +0xb4 times the field of
// view's scale (the game derives +0xb4 from +0xb0: the original function cannot widen one without the other); the bytes it changes
// are journaled. Everything the frame draws is then culled and projected wider: the world passes, the moby pass, the VU programs'
// constants, the effects. At the draw frame's end (view_window_close) those bytes get the game's own values back, so the update
// that follows reads the 4:3 projection (the proof: EE memory at 4:3 and widened the same, docs/rendering.md "The widened view").
//
// With the defaults (4:3, field of view x1.00) nothing is done: the window is never opened.
#ifndef RAC3_RENDER_VIEW_WIDEN_H
#define RAC3_RENDER_VIEW_WIDEN_H

#include <cstdint>

namespace rac3::mrpw {

// orig: (none) the widening (>= 1: the view's aspect over 4:3) and the field of view's scale the next draw frames take; set by the
// host from the Graphics settings each frame (any thread)
void view_widen_set(float widen, float fov);
// orig: (none) the draw frame's start and end (the game's thread, render_frame)
void view_window_open();
void view_window_close();
// orig: (none) while the window is open: the game's own (4:3) words of 0x1e76b0 and 0x1e77f0 (the moby draw loop's culling constants
// vf20 / vf22), else nullptr (render_frame_window.h g_view_own_cull)
const uint32_t* view_window_own_cull();
// orig: (none) the x / y tangents the last draw frame was drawn with (false: its own, the window not opened): render_view_snapshot
bool view_window_tangents(float& tx, float& ty);

// orig: 0x003ffac8 (hand port, RAC3's projection set-up, rac1's projection_setup 0x1f7980) the projection block 0x1e7600 derived
// from its x tangent +0xb0: the y tangent (x times 0.755, 0.775 when 0x143950 is 0; over 4/3 with the game's 16:9 option 0x1439fd),
// then the tangents times `xs` / `ys` (the port's one change: 1 / 1 is the original), the side scales, the clip and screen
// constants, the VU's matrices and the copies the passes read (0x1e78c0.., 0x2eeb40.., 0x1da060..). On the game's thread.
void projection_setup_scaled(float xs, float ys);
// orig: (none) (testing, RAC3_VIEW_PROJ_CHECK=1) the port against the original on journals at each draw frame: false when they differ
bool projection_setup_check();

}  // namespace rac3::mrpw

#endif
