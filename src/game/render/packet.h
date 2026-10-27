// The frame packet's small builders (level 1's code): the tags each appends at the frame packet's cursor 0x1e10e8 (`gp` +
// 0x4838, the buffer 0x4c1cb0 flips each frame, docs/reversing/main_loop.md §3), the VIF0 send and the DMA waits. The
// callees of the draw frame 0x4010d0 and of the moby pass the hand ports call (docs/renderer-port.md, M0), generated in the
// unit level1 as its entries. Names after rac1-native-game's counterparts (assets/generated/xmatch/functions.txt) where the
// map pairs them; `packet_ref_<addr>` a REF tag to a fixed packet at that RAC3 address.
#ifndef RAC3_GAME_RENDER_PACKET_H
#define RAC3_GAME_RENDER_PACKET_H

#include <cstdint>

namespace rac3 {

// orig(level1): 0x004c1e98 — a REF tag to `qwc` quadwords at `addr` (DMA tag 0x30000000 | qwc)
void packet_ref(uint32_t addr, uint32_t qwc);
// orig(level1): 0x004c1fe8 — rac1 sub_002a0ba8: one GS register written through the GIF (CNT 2, DIRECT 2, a GIF tag of
// one A+D, then `data` to register `reg`); `data` is a 64-bit register value (sd)
void packet_ad(uint32_t reg, uint64_t data);
// orig(level1): 0x004c2a38 — a tag with the IRQ bit and `marker` (0x20N0000) in its upper bits, between the draw frame's
// passes (*hypothesis* the engine's profiler marks, rac1's prof_mark)
void packet_marker_hyp(uint32_t marker);
// orig(level1): 0x004c21c0 — rac1 packet_ref_1c2f00: a REF to the 3 quadwords at 0x1da2f0 (and a DIRECT 3)
void packet_ref_1da2f0();
// orig(level1): 0x004c2220 — rac1 packet_ref_1c24c0: a REF to the 3 quadwords at 0x1d9dc0
void packet_ref_1d9dc0();
// orig(level1): 0x004c2280 — rac1 packet_ref_1c24f0: a REF to the 4 quadwords at 0x1d9df0
void packet_ref_1d9df0();
// orig(level1): 0x004130d8 — rac1 packet_ref_151900: a REF to the 0x26 quadwords at 0x1d0070
void packet_ref_1d0070();
// orig(level1): 0x00412d40 — rac1 sub_00200fd8: a REF to the 0x15 quadwords at 0x1d07b0 (`alt` 0) or 0x1d0900 (`alt` != 0),
// when the packet's cursor is set
void packet_ref_1d07b0(int32_t alt);
// orig(level1): 0x004da990 — a REF to the packet at 0x1d0a50 (its size *(0x1d55f0) >> 4 quadwords)
void packet_ref_1d0a50();
// orig(level1): 0x004daa10 — a REF to the packet at 0x1d2a50 (its size *(0x1d55f4) >> 4 quadwords)
void packet_ref_1d2a50();
// orig(level1): 0x004c1af0 — rac1 vif0_send: the VIF0 DMA of the source chain at `chain` (VU0 micro programs)
void vif0_send(uint32_t chain);
// orig(level1): 0x004c1e50 — rac1 dma_wait: waits until the bits `mask` of 0x1dae90 clear (main_loop.md §3, step 12)
void dma_wait(uint32_t mask);

}  // namespace rac3

#endif
