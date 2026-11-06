// The ambient particles (rac1-native-game's src/game/render/mrp_particles.{h,cpp}, ported and adapted to RAC3; docs/particles.md):
// our own dust, ash, embers, fireflies, motes in the light, rain and snow in the air around the camera, purely visual. Host code
// (`// orig: (none)`): none of it is the game's, and none of it changes the game's state: it reads the frame's view and lights
// (render_view.h, taken on the game's thread at the draw frame's end) and draws over the 3D this renderer drew; nothing is written
// to EE memory.
//
// Off by default (Options > Graphics > Ambient Particles: Off; rac1's file key `ambient_particles`): then nothing here runs.
//
// What rac1 takes from its level files (data/lights/levelNN.txt "particles" lines: the kinds, densities, colours, winds of a level,
// our art) is in RAC3 a small table of ours (mrp_particles.inc: level numbers and parameters only, nothing from the disc), and what
// can be read from the game is read from it rather than written by hand:
//  - the light: the zone's (the hero's light sets, as rac1's), so the particles are dim where the game's light is;
//  - the air's colour: the level's fog colour (its block's, 0x1dfa64) tints the dust and the ash by the line's share, and the
//    particles fade into the fog as the scene does;
//  - indoors: what falls from the sky (rain, snow, ash) is not drawn in the interiors' table's places (mrp_interiors.inc, the lighting's).
// rac1's sky grid (the collision seen from above: no rain under a roof), its lava sources and its rain splashes are not ported
// (RAC3's collision is not read yet; docs/particles.md).
//
// How it is drawn (what differs from rac1): rac1 projects with its GL view; here a particle is taken through the frame's VU projection
// as the world renderer's vertices are (the view, the screen's centre and scales from the frame's moby record, the GS Z = A + B / w)
// into the 3D's target, soft against the target's depth (a copy: the GS Z as window depth), after the frame's last moby place (and
// the lighting's post pass), before the effects and the 2D.
#ifndef RAC3_RENDER_MRP_PARTICLES_H
#define RAC3_RENDER_MRP_PARTICLES_H

#include <cstdint>

namespace rac3::mrpw {

struct RenderView;
struct PostTarget;

// orig: (none) the setting (0 Off, 1 Low, 2 High: Options > Graphics > Ambient Particles; RAC3_PARTICLES over it, testing)
int particles_setting();
// orig: (none) whether this frame has particles to draw (the setting on, the level has lines): the world renderer then keeps the
// 3D's target and the depth mapping for particles_draw
bool particles_wanted(const RenderView& v);
// orig: (none) (the GL's thread, after the frame's last moby place) the frame's particles over the target `t` (its colour and depth;
// its alpha kept); `zab` / `focal` the frame's depth mapping and screen scales (mrp_lighting.h lighting_depth_map), `ndc` projection
// 0's NDC scale (the widened view's). The GL state the replica's again after it (host_bind)
void particles_draw(const PostTarget& t, const RenderView& v, const float zab[2], const float focal[2], const float ndc[2]);
// orig: (none) the totals at the run's end
void particles_report();

}  // namespace rac3::mrpw

#endif
