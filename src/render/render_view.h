// The host renderer's view (rac1-native-game's src/game/render/render_view.h, ported and adapted; docs/renderer-port.md M6): the
// game's view (its camera, the projection's tangents, the screen's offset) taken at each draw frame's end, the GL view and projection
// built from them, and the shared depth. Host code (`// orig: (none)`), outside src/game/.
//
// RAC3's addresses (level 1's code, docs/reversing/xmatch.md's data map, checked in a RAM dump of frame 3500): the camera's rotation
// 0x1e2900 (rac1's 0x166c80: rows x right, y down, z forward), its position 0x1e2a40 (0x166dc0), the projection's tangents 0x1e76b0 /
// 0x1e76b4 (0x16caf0 / 0x16caf4: the screen's half width / height over the view distance), the screen's offset 0x1e77a0 (0x16cbe0:
// 2048, 2048).
//
// Projection 0 (mrp_world_renderer.h g_mrp_world_projection, rac1's "the world renderers' GL projection"): everything this renderer
// draws (the world, the mobys, the sky and the effects, the GS streams of the clipping programs) goes through one GL projection built
// from this view: the VU's screen point taken back to the view (the game's tangents) and projected with the host's (the game's times
// the field of view's scale and, horizontally, the window's widening: both 1 in M6, no PC enhancement yet - M7 sets them), its w the
// vertex's view depth where the drawing has it (the VU's homogeneous w: tfrag, tie, shrub, the mobys), the attributes interpolated as
// the GS does (on the screen: noperspective). The shared depth: one depth buffer for all of it and for what the GS replica draws, in
// the GS's own Z (render_gs_depth: the replica's window depth of a GS Z, gs_draw.cpp), so that the replica's 3D, the lens flare's
// occlusion reads (gs_store.h) and this renderer's meet as on the PS2. Projection 1 is the VU's projection onto the game's frame, as
// M4 / M5 drew (the same picture at the defaults, the frame's 12.4 grid and w = 1).
#ifndef RAC3_RENDER_RENDER_VIEW_H
#define RAC3_RENDER_RENDER_VIEW_H

#include <cstdint>

namespace rac3::mrpw {

// The game's view as a draw frame left it (render_view_snapshot), carried with the frame it drew (Capture::view)
struct RenderView {
    bool ok = false;
    float rot[3][3] = {};  // the camera's rotation rows (0x1e2900: x right, y down, z forward, as rac1's 0x166c80)
    float cam[3] = {};     // the camera's position (0x1e2a40)
    float tx = 0, ty = 0;  // the projection's tangents (0x1e76b0 / 0x1e76b4)
    float offx = 2048, offy = 2048;  // the screen's offset (0x1e77a0)
};
// orig: (none) the game's view now (the game's thread: at the draw frame's end)
RenderView render_view_snapshot();

// orig: (none) the GL view matrix (column-major, x right, y up, z backward) of the game's camera, rac1's render_view_matrix
void render_view_matrix(const RenderView& v, float out[16]);
// orig: (none) the GL projection's x / y scales: the game's tangents times the field of view's scale (and x the widening), as rac1's
float render_proj_x(const RenderView& v);
float render_proj_y(const RenderView& v);
// orig: (none) the host's projection over the game's in NDC (projection 0: the VU's screen point's NDC times these): 1 at the
// defaults (the host's tangents the game's)
void render_view_ndc_scale(const RenderView& v, float& sx, float& sy);
// orig: (none) the shared depth: the window depth of a GS Z as the GS replica draws it into the frame's target (gs_draw.cpp: 1 - Z s,
// s by ZBUF's format 0 / 1 / 2: Z32 / Z24 / Z16): depth = a + b Z
void render_gs_depth(uint32_t zpsm, double& a, double& b);

// orig: (none) (M7) the window's horizontal widening of the 3D and the field of view's scale: 1 (the game's own) until M7 sets them
// (RAC3_VIEW_FOV_SCALE, testing: projection 0's field of view scaled, the 3D this renderer draws only - the replica's not)
extern float g_view_widen;
extern float g_view_fov_scale;

}  // namespace rac3::mrpw

#endif
