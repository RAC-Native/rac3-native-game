// The draw frame 0x4010d0 (docs/reversing/main_loop.md §5, rac1's render_frame 0x1f85b8): the callees its hand port
// (docs/renderer-port.md, M2) calls that are not hook points, generated in the unit level1 as its entries (M0). The passes
// and the effects the frame calls (the sky, tfrag, tie, shrub, the moby pass, the draw lists, the lens flare, the decals,
// the particles, the screen effects, the HUD) are hook points instead (tools/codegen/gen/hooks.txt): a hand port calls them
// through dispatch_hook_call (src/game/dispatch.h), so that the host's hooks still see them. The packet builders are in
// render/packet.h. Names after rac1-native-game's counterparts where the cross-game map pairs them
// (assets/generated/xmatch/functions.txt), else `sub_<addr>`.
#ifndef RAC3_GAME_RENDER_RENDER_FRAME_H
#define RAC3_GAME_RENDER_RENDER_FRAME_H

#include <cstdint>

namespace rac3 {

// ---- the frame's start ----
// orig(level1): 0x003fe8f8 — rac1 render_view_setup: the view's matrices and the projection for the frame
void render_view_setup();
// orig(level1): 0x00437500 — a walk of the pointers from 0x1e0000 (their mobys' byte +0x20, +0x42) before the passes
void sub_00437500();
// orig(level1): 0x003ff920 — rac1 zones_update: the visibility zones' mask 0x1ea8c0 (all set, or from the camera)
void zones_update();
// orig(level1): 0x004002a0 — rac1 render_static_packets
void render_static_packets();

// ---- the texture blocks around the draw lists and the effects ----
// orig(level1): 0x00401978 — rac1 texture_block_begin: a texture block opened at the packet's cursor (`keep` 0: the
// block's texture slots cleared)
void texture_block_begin(int32_t keep);
// orig(level1): 0x00401aa8 — rac1 texture_block_end: the block's texture uploads, its tag closed
void texture_block_end();

// ---- the effects block, after the moby pass ----
// orig(level1): 0x00403518 — rac1 0x1f9f78 (overlay_entry.cpp): after the shrubs, with bit 5 of 0x1df9c4
void sub_00403518(int32_t a0);
// orig(level1): 0x004db630
void sub_004db630();

// ---- the HUD, the bars, the tints ----
// orig(level1): 0x00457270 — whether the pending mode 0x1d6690 is `mode` (1 / 0)
uint32_t mode_pending_is_hyp(int32_t mode);
// orig(level1): 0x00403120 — rac1 screen_bars
void screen_bars();
// orig(level1): 0x004c78d8 — the byte 0x1db0c0 = `v`
void sub_004c78d8(uint32_t v);
// orig(level1): 0x0041d750 — rac1 hud_draw
void hud_draw();
// orig(level1): 0x00475248 — the weapons' HUD (0x511a88 / 0x511bf8)
void sub_00475248();
// orig(level1): 0x004752b8
void sub_004752b8(uint32_t a0);
// orig(level1): 0x00475280
void sub_00475280();
// orig(level1): 0x00418f00 — rac1 help_draw (the help messages)
void help_draw();
// orig(level1): 0x00402d50
void sub_00402d50();
// orig(level1): 0x004035f8 — rac1 sub_001fa050: the screen tinted with (r, g, b, a) (main_loop.md §3.1: the pause menu's
// darkening, alpha 0x60); the four are shifted together into one 64-bit register value
void screen_tint(int64_t r, int64_t g, int64_t b, int64_t a);
// orig(level1): 0x00403398 — rac1 screen_flash
void screen_flash();

// ---- after the frame's kick: the world passes' second halves (each after its dma_wait) ----
// (0x4aec50, rac1 world_tfrag_lighting(list): not an entry, a helper of the unit: hand-written, it saves the caller's s0..s6
// and s8 in the scratchpad 0x70000800 and takes them back, so only the uniform ABI, which hands it the caller's registers
// through the exchange, leaves that memory as the game does. A hand port calls it as dispatch_tr(0x4aec50, list, ...).)
// orig(level1): 0x004adb20 — rac1 world_tfrag_end
void world_tfrag_end();
// (0x4b3368, the ties' lighting: a helper, as 0x4aec50: hand-written, it keeps the caller's s0..s8, sp and ra in their own
// upper halves (pcpyld / pcpyud) while it runs, and leaves them so. dispatch_tr(0x4b3368).)
// orig(level1): 0x004af610 — rac1 world_tie_end
void world_tie_end();
// (0x4a3d80, rac1 world_shrub_lighting(list): a helper, as 0x4aec50: the caller's s0..s2, s8 saved in the scratchpad
// 0x70003fe0. dispatch_tr(0x4a3d80, list).)
// orig(level1): 0x004a2090 — rac1 world_shrub_end
void world_shrub_end();
// orig(level1): 0x003febc8 — rac1 fog_setup: the fog of camera `camera` (its 0x460-byte block at 0x1e2ac0)
void fog_setup(uint32_t camera);

}  // namespace rac3

#endif
