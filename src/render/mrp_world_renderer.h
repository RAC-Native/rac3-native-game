// The Modern Rendering Pipeline's world renderer (rac1-native-game's src/game/render/mrp_world_renderer.h, ported and adapted;
// docs/renderer-port.md M4, docs/rendering.md): tfrag, tie and shrub drawn from the setup's MRP world assets (src/formats/world_mrp.h,
// assets/generated/mrp/world/level<N>/) with the frame's scene (mrp_world_scene.h). Host code (`// orig: (none)`).
//
// Inputs, nothing else:
//  - load time: the level's world asset (its tfrag images and plans, the shrub packets' and tie draws' kick programs) and its tfrag
//    / tie / shrub textures (every mip) in texture arrays;
//  - per frame: the scene: the world passes' chain decoded on a private VU1, the draws found in the asset with their instances'
//    rows, colours, fog, morphs, the tfrag draws' views and constants, the clipping programs' kicks.
// Where: inside the GS replica's order (gs_emu.h WorldMark, a type-10 primitive where each world pass's range starts in the chain:
// gs_draw.h Viewport::world_3d), onto the game's frame (rac1's projection 1: the VU's projection, the replica's pixels and depth),
// so that what the replica and the batch MRP still draw (the 2D, the effects, the mobys) composes with it as before. The GS state
// as the replica has it there and as the ranges' writes change it; the GL state for it the replica's own (gs_draw.h host_bind).
// The vertex shaders work each vertex out as the VU does (tfrag: the compute program, mrp_tfrag_gpu.h; tie A: RAC3's program,
// src/mrp/tie_trace.h's model with its culling, as tie_mrp.cpp's; shrub A: as shrub_mrp.cpp's) and make the replica's vertex of
// it; the fragment shader is the GS's (the texture function, the alpha test and its fail modes in two passes, the GS's mip level
// from Q, the fog) on the assets' textures. Left out for now (rac1 has them, docs/renderer-port.md M7): the modern lighting, the
// LOD slider and the host's world decisions, the shadows, the world projection (0) and its shared depth, Vulkan.
//
// The switch: RAC3_RENDERER=mrp1 (the debug menu's Rendering tab); the batch MRP draws the world otherwise (the default).
// Testing: RAC3_MRPW_TFRAG_VERIFY=1 the compute program's vertices read back and compared with the CPU reference's (tfrag_kick
// on the walker's VU1 memory); RAC3_MRPW_SCENE_CHECK=1 the scene's draws against the VU1 starts and kicks of the real passes (the
// replica runs the world programs then, nothing skipped); RAC3_MRPW_FOG=0 no GS fog (RAC3_GS_FOG=1 gives the replica's own).
#ifndef RAC3_RENDER_MRP_WORLD_RENDERER_H
#define RAC3_RENDER_MRP_WORLD_RENDERER_H

#include <memory>
#include <vector>

namespace rac3::gs {
struct Primitive;
struct HostDrawCtx;
}  // namespace rac3::gs

namespace rac3::mrpw {

struct WorldFrame;

// orig: (none) the projection (0 the world renderers' GL projection: later; 1 the VU's onto the game's frame), the texture level
// rule (0 the GS's from Q), the GS's fog (1 as the packets enable it, RAC3_MRPW_FOG; 2 as the replica: RAC3_GS_FOG)
extern int g_mrp_world_projection;
extern int g_mrp_world_fog;

// orig: (none) installed (the host, with the GL context): the frame hooks' notes, the DMA's observer, the drawing's callback
bool mrp_world_install();
// orig: (none) (gs_display.cpp, the GL's thread) the frame being drawn's world (null: none): its WorldMarks drawn from it
void mrp_world_set_frame(std::shared_ptr<WorldFrame> wf);
// orig: (none) gs_draw.h Viewport::world_3d
void mrp_world_draw_mark(const gs::Primitive& p, const gs::HostDrawCtx& c);
// orig: (none) testing (RAC3_MRPW_TEXCHECK): the replica's world triangles' textures against the scene's level textures
void mrp_world_texcheck(const std::vector<gs::Primitive>& prims, const std::shared_ptr<WorldFrame>& wf);
// orig: (none) the totals at the run's end (the host, after the sink and the scene's worker are done)
void mrp_world_report();

}  // namespace rac3::mrpw

#endif
