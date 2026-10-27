// The moby pass's draw loop (level 1's 0x43ea78, rac1-native-game's moby_draw_loop 0x2559c0), ported by hand (see
// moby_draw.cpp): per moby of the list, its visibility (the zones' mask, the draw distance, the frustum), its level of
// detail and the colour's fade, the light sets and the point lights reaching it, then its VIF1 chain (the matrices, the
// mesh's packets, the program calls) into the frame packet, the animated ones' skinning records into the ring and the
// shadows' into 0x21f260.. No `orig:` line here (see src/game/render/render_frame_port.h).
#ifndef RAC3_GAME_OVL_MOBY_DRAW_H
#define RAC3_GAME_OVL_MOBY_DRAW_H

#include <game/lib/orig_regs.h>

#include <cstdint>

namespace rac3 {

// level 1's 0x43ea78 (a hook point): a0 the first moby, a1 the ring's position, a2 the count (-1: to the list's end,
// *(0x1e00a0)), a3 the mode (rac1's: 0 a list on its own, 1 the pass; RAC3's pass passes 3 once after 0x1e00d4); v0 the
// ring's position after it.
void moby_draw_loop(OrigRegs& r);

// An observer of the draw loop (no effect on it; host code, rac1's g_moby_draw_observer with rac1's arguments): called
// once per moby drawn, after its chain parts and its skinning record are written: the moby, its chain parts
// [chain_begin, chain_end) in the packet buffer, the record's place in the ring (ring) and in the scratchpad (spr_rec,
// `qwords` quadwords, sent to the ring by the fromSPR just issued), the moby's detail (0 near / 1 far mesh) and whether
// this is the deferred (drop shadow) pass.
using MobyDrawObserver = void (*)(uint32_t moby, uint32_t chain_begin, uint32_t chain_end, uint32_t ring, uint32_t spr_rec, uint32_t qwords,
                                  uint32_t far_lod, uint32_t deferred);
extern MobyDrawObserver g_moby_draw_observer;

}  // namespace rac3

#endif
