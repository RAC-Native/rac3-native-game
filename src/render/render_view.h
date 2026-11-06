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

// (M12) the game's lights as a draw frame left them (render_view_snapshot), for the modern lighting (mrp_lighting.h): read, never
// written. RAC3's places (level 1's; the level map's for the others), rac1's in brackets: the 16 directional light sets 0x1f17c0
// (0x17fec0: per set colour 1 - w the back-light factor -, direction 1, colour 2, direction 2; the moby draw loop 0x43ea78 sends them
// to the scratchpad's 0x2000), the 8 dynamic point lights after them 0x1f1bc0 (0x1802c0: colour, position at +0x10, radius at +0x1c;
// one in use when its position's first doubleword is not 0, as the draw loop packs them), the hero's moby *(0x1a71a0) (*(0x15ffd8))
// and its light sets +0x38 / +0x39 and their blend +0x3a / 256 (the same fields as rac1's)
struct LightSnap {
    bool ok = false;
    float sets[16][16] = {};
    float points[8][8] = {};
    bool hero = false;
    uint8_t hero_a = 0, hero_b = 0, hero_w = 0;
    float hero_pos[3] = {};
    int32_t level = -1;
    int32_t mode = 0;
    // (testing, RAC3_LIT_PROBE) the level's zones' point lights: *(0x1dfef0) of them at *(0x1dfef4) + 0x800, 0x10 each (read at the
    // level's load by 0x4252f0; the moby draw loop lights a cell's mobys with them, 0x440330; the world's lighting does not use them):
    // x y z w as unsigned halfwords / 64 (the draw loop's pextlh with zero, psllw 6, itof12), the colour's as / 4096 - their w (the
    // radius the draw loop squares: out when d^2 - r^2 > 0) is 0 in every level's data, so the game never lights with them; (M13)
    // Secondary Lights All adds them with a reach of ours (docs/lighting.md "Point lights")
    int nzone = 0;
    float zone[128][8] = {};
    // (M14, the ambient particles: mrp_particles.h) the fog the frame draws with (0x1e7600 +0x250..0x258 the colour, +0x228 / +0x22c
    // its near / far - units x 1024 -, +0x238 / +0x23c the GS FOG there, 255 none: 0x3fec2c sets them from the level block's
    // 0x1dfa64.., 0x4252f0's copy at the load) and the game's frame counter 0x1df9c8 (docs/reversing/main_loop.md)
    uint8_t fog_rgb[3] = {};
    float fog[4] = {};
    uint32_t frame = 0;
    // (testing, RAC3_SUN_TRACE) the sun's lens flare (0x3f4068): its moby *(0x1e2f40), its state 0x1e2f44 (1: drawn), the moby's place
    int32_t flare = 0;
    float flare_pos[3] = {};
};
// The game's view as a draw frame left it (render_view_snapshot), carried with the frame it drew (Capture::view)
struct RenderView {
    bool ok = false;
    float rot[3][3] = {};  // the camera's rotation rows (0x1e2900: x right, y down, z forward, as rac1's 0x166c80)
    float cam[3] = {};     // the camera's position (0x1e2a40)
    float tx = 0, ty = 0;  // the projection's tangents (0x1e76b0 / 0x1e76b4)
    float offx = 2048, offy = 2048;  // the screen's offset (0x1e77a0)
    LightSnap light;                 // (M12) the lights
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
