// The widened view's window (src/render/view_widen.h, M7), as the hand ports of the draw frame's passes see it. Set by the host;
// nullptr (the oracle, the tests): nothing. Host code, no regeneration.
#ifndef RAC3_GAME_RENDER_RENDER_FRAME_WINDOW_H
#define RAC3_GAME_RENDER_RENDER_FRAME_WINDOW_H

#include <cstdint>

namespace rac3 {

// while the draw frame draws in the widened projection: the game's own (4:3) VU0 culling constants the moby draw loop loads
// (0x1e76b0: the tangents and the side scales, vf20; 0x1e77f0, vf22), 8 words, then the game's own camera's place (4 words) and whether the drawn one is
// elsewhere (a vid-comic's stage end, src/render/stage_ends.h), and the zones it sees (0x1ea8c0, 32 words); nullptr otherwise. The draw loop's drawn flag
// (+0x31, which the mobys' updates read) is kept as the 4:3 view decides it (moby_draw.cpp)
extern const uint32_t* (*g_view_own_cull)();
// the draw frame's zones' mask (zones_update) made by `make`, when the drawn camera is not at the game's place; nullptr: as it is
extern void (*g_zones_wrap)(void (*make)());

// (M8, a HUD wider than 4:3: src/render/hud_wide.h) the draw frame's HUD block (render_frame.cpp), around each of its calls: `part`
// 1 the GUI's draw 0x433370, 2 the HUD slots 0x41d750, 3 0x475248, 4 the GUI screens 0x4752b8, 5 0x475280, 6 the help messages
// 0x418f00, 7 the cutscene's subtitles 0x402d50 (mode 2); before (`after` false) and after it; 0 (before) the draw frame's start,
// 10 its 3D section (from its start to the HUD block). Nothing of the game's state is read or changed by it. nullptr: none.
extern void (*g_hud_part_observer)(int part, bool after);

// (M15, the widened view's single run: src/render/view_widen.cpp) the draw frame's steps that are not called through a hook point,
// each called through it: `step` 1 tfrag's lighting and end (0x4aec50, 0x4adb20), 2 the ties' (their quadwords to 0x2eeb00..,
// 0x4b3368, 0x4af610), 3 the shrubs' (0x4a3d80, 0x4a2090), 4 the mobys' textures' slots (0x4379e0); `run(ctx)` runs the step, from
// the registers it started with each time; (M15) the draw frame's own code between the passes too: 5 its start (render_view_setup ..
// the static packets), 6 / 7 / 8 the markers and draw lists between the world passes, 9 the effects' block, 10 the HUD block, 11 the
// tints, 12 the fog's set-up, 13 the sky and tfrag, 14 the ties, 15 the shrubs, 16 the mobys. `run(ctx, own)`: `own` 1 the run in the
// game's own world (its registers the own world's: render_frame.cpp). nullptr: each step run as it is.
extern void (*g_frame_step_wrap)(int step, void (*run)(void*, int own), void* ctx);


}  // namespace rac3

#endif
