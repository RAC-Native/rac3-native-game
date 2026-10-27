// The hand ports of level 1's moby pass group (docs/renderer-port.md, M2), from rac1-native-game's moby_pass.cpp and
// adapted to RAC3's code: the pass 0x438120 and its mode-2 form 0x4009b8 (hook points), the pass's start, the moby list
// drawn on its own, the end, the joints and the skinning of the ring, the textures' chain, uploads and slots. Each takes
// the original's registers (src/game/lib/orig_regs.h: its arguments in a0.., its result in v0); the moby draw loop and
// the moby shadows they call are hook points (dispatch_hook_call), the scratchpad's moby depths (spr_moby_fill / load /
// save) and the end's last call 0x437c88 are the generated entries of moby_pass.h. No `orig:` lines here (see
// render_frame_port.h): the addresses are on the definitions.
#ifndef RAC3_GAME_OVL_MOBY_PASS_PORT_H
#define RAC3_GAME_OVL_MOBY_PASS_PORT_H

#include <game/lib/orig_regs.h>

namespace rac3 {

// The registers each original reads from its caller (its live-in registers: tools/codegen/regflow.py, the generated
// function's first lines), bit n the register n: a port called by a port enters as the generated function it stands for
// (OrigRegs::as_callee; the registers its caller takes back are the call site's, given there).
inline constexpr uint32_t kLive_4010d0 = 0xc3fdf00au;  // the draw frame (render_frame_port.h)
inline constexpr uint32_t kLive_438120 = 0x43fff00au;
inline constexpr uint32_t kLive_4009b8 = 0x43eff00eu;
inline constexpr uint32_t kLive_43ea78 = 0xe3fff00au;  // the draw loop (moby_draw.h)
inline constexpr uint32_t kLive_437f80 = 0x0000000au;
inline constexpr uint32_t kLive_438040 = 0x43fcf00au;
inline constexpr uint32_t kLive_4380c0 = 0x43fff00au;
inline constexpr uint32_t kLive_437eb0 = 0x43fff00au;
inline constexpr uint32_t kLive_43e998 = 0xe3fff00eu;
inline constexpr uint32_t kLive_4378f0 = 0x0300f00au;
inline constexpr uint32_t kLive_4379e0 = 0x0000f008u;
inline constexpr uint32_t kLive_43e6e8 = 0x00000000u;

// level 1's 0x438120 (rac1 moby_pass): the start, the draw loop over the frame's mobys, the end
void moby_pass(OrigRegs& r);
// level 1's 0x4009b8: the pass of mode 2 (0x1d6694 == 2), the mobys of the list 0x1e6e50 drawn under their own view
void moby_pass_mode2(OrigRegs& r);
// level 1's 0x437f80 (rac1 moby_pass_start): the moby programs, the VU0 programs, the chain's slot and the ring set up
void moby_pass_start(OrigRegs& r);
// level 1's 0x438040 (rac1 moby_draw_list): `a1` mobys from `a0` drawn on their own at the ring's position
void moby_draw_list(OrigRegs& r);
// level 1's 0x4380c0 (rac1 moby_pass_end): the textures' chain, the joints and the skinning, the shadows, 0x437c88
void moby_pass_end(OrigRegs& r);
// level 1's 0x4378f0 (rac1 moby_textures_chain): the textures' uploads between the start's slot and the mobys' chain
void moby_textures_chain(OrigRegs& r);
// level 1's 0x43e6e8 (rac1 moby_textures): the uploads of the textures the drawn groups need (a0 the VRAM's start)
void moby_textures(OrigRegs& r);
// level 1's 0x4379e0 (rac1 moby_texture_slots): the uploaded textures' VRAM slots into the class packets' TEX0
void moby_texture_slots(OrigRegs& r);
// level 1's 0x437eb0 (rac1 moby_joints): the scratchpad's 0x3800 from 0x2bf5a0, then the ring skinned
void moby_joints(OrigRegs& r);
// level 1's 0x43e998 (rac1 moby_skin_all): the ring's records from a0 (a1 the work area), each posed then skinned
void moby_skin_all(OrigRegs& r);

}  // namespace rac3

#endif
