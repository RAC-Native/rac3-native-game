// The host's calls at the draw frame's start and end (render_frame's hand port, render_frame.cpp): the widened view's window
// (src/render/view_widen.h, M7). Set by the host; nullptr (the oracle, the tests): nothing. Host code, no regeneration.
#ifndef RAC3_GAME_RENDER_RENDER_FRAME_WINDOW_H
#define RAC3_GAME_RENDER_RENDER_FRAME_WINDOW_H

#include <cstdint>

namespace rac3 {

extern void (*g_render_frame_open)();
extern void (*g_render_frame_close)();
// (M7) while the widened view's window is open: the game's own (4:3) VU0 culling constants the moby draw loop loads (0x1e76b0: the
// tangents and the side scales, vf20; 0x1e77f0, vf22), 8 words; nullptr otherwise. The draw loop's drawn flag (+0x31, which the
// mobys' updates read) is kept as the 4:3 view decides it (moby_draw.cpp)
extern const uint32_t* (*g_view_own_cull)();

}  // namespace rac3

#endif
