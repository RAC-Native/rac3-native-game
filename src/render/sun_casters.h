// What casts into the sun's shadow maps whether the view takes it or not (docs/lighting.md, "What casts"): the level's own geometry and the
// mobys the draw loop leaves out, from the engine's models (engine's src/rac/level/casters.h, its docs/native-level.md "The sun's maps").
// The game draws and poses only what its view takes, so maps made from its draws alone lost shadows as the camera turned.
//
// Two sides. The game's thread reads the level's tables and the mobys as a draw frame leaves them and hands them over by a number that goes
// with the frame (Capture::casters). The drawing's thread, inside lit_frame, draws them into each cascade. On Vulkan; elsewhere (OpenGL,
// Direct3D 12), or while the level is not read yet, everything casts from the frame's own draws, as before. It only reads the game's memory.
//
// Testing: RAC3_SUN_CASTERS=0 the frame's own draws alone, 2 every moby from here too; RAC3_SUN_STATS=N every N frames what each map cost;
// RAC3_SUN_KEPT=<a bit a cascade, 7 all> their maps begin from one kept between frames, with what never moves of the level in it.
#ifndef RAC3_RENDER_SUN_CASTERS_H
#define RAC3_RENDER_SUN_CASTERS_H

#include <cstdint>

namespace rac3::mrpw {

struct RenderView;

#if RAC3_HAS_NATIVE_CASTERS
// ---- the game's thread ----
// The draw loop drew this moby; its record `rec` is about to be skinned, its joints' pose on the scratchpad (mrp_scene.cpp's observers)
void sun_casters_drawn(uint32_t moby);
void sun_casters_posed(uint32_t rec, uint32_t moby, uint32_t class_ptr);
// The draw frame is done (its distances and its view still in memory): its casters' number; 0: none
uint32_t sun_casters_put(int level, const RenderView& v);

// ---- the drawing's thread ----
// Each frame drawn: whether it has the sun's shadows (without them the game's thread reads nothing)
void sun_casters_want(bool shadows);
// Outside a rendering, before the cascades: whether the world and what the view leaves out cast from here in this frame
bool sun_casters_begin(uint32_t id);
// With cascade k's target bound (lighting_cascade_begin), after the frame's own draws into it
void sun_casters_draw(int k);
#else
inline void sun_casters_drawn(uint32_t) {}
inline void sun_casters_posed(uint32_t, uint32_t, uint32_t) {}
inline uint32_t sun_casters_put(int, const RenderView&) { return 0; }
inline void sun_casters_want(bool) {}
inline bool sun_casters_begin(uint32_t) { return false; }
inline void sun_casters_draw(int) {}
#endif

}  // namespace rac3::mrpw

#endif
