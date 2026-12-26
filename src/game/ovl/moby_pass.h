// The moby pass's callees (level 1's code; rac1's moby_pass.cpp / moby_skin.h / pause_menu.h): those the hand ports of the
// moby pass group (0x438120, its start 0x437f80, the list 0x438040, the end 0x4380c0, the joints 0x437eb0, the skinning of
// all 0x43e998, the textures 0x4378f0 / 0x43e6e8 / 0x4379e0) and of moby_draw_loop 0x43ea78 call that are not hook points,
// generated in the unit level1 as its entries (docs/renderer-port.md, M0). The draw loop 0x43ea78, the moby shadows
// 0x437b48 and the skinning of a record 0x3f6ff0 are hook points (tools/codegen/gen/hooks.txt): a hand port calls them
// through dispatch_hook_call (src/game/dispatch.h). The packet builders are in render/packet.h, mem_copy128 in
// math/vecmath.h.
#ifndef RAC3_GAME_OVL_MOBY_PASS_H
#define RAC3_GAME_OVL_MOBY_PASS_H

#include <atomic>
#include <cstdint>

namespace rac3 {

// orig(level1): 0x00437ef8 — rac1 spr_moby_fill: the scratchpad's 0x3c0 bytes at 0x70003a00 filled with 0x40000000
// (0x40bba8; rac1: the moby depths' buffer)
void spr_moby_fill();
// orig(level1): 0x00437f50 — rac1 spr_moby_load: the scratchpad's 0x70003a00 loaded from 0x1fce40 (0x3c0 bytes)
void spr_moby_load();
// orig(level1): 0x00437f20 — rac1 spr_moby_save: the scratchpad's 0x70003a00 saved to 0x1fce40 (0x3c0 bytes)
void spr_moby_save();
// orig(level1): 0x00437c88 — the moby pass end's last call (0x4380c0), on the list *(0x1e0130)
void sub_00437c88();
// (0x439e00, rac1 moby_joints_pose(job, work): not an entry, a helper of the unit: hand-written VU0 code, it keeps the
// caller's s0..s2 in VU0's vf29..vf31 while it runs, so only the uniform ABI, which hands it the caller's registers through
// the exchange, leaves VU0 as the game does. A hand port calls it as dispatch_tr(0x439e00, job, work, ...).)

// (host) for how many moby passes yet the game's own shadows under the mobys are not drawn: set by each frame drawn with the sun's shadow
// maps, 0 by one without (mrp_world_renderer.cpp lit_frame), a pass takes one. When such frames stop, whatever stopped them, the game's
// shadows are back after these: more than the drawing can be behind (a widened view's frame makes three passes)
inline constexpr int kNoShadowsPasses = 12;
extern std::atomic<int> g_moby_no_shadows;

}  // namespace rac3

#endif
