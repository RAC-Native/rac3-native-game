// The libraries' routines that are hardware, not game: the PS2's own operations on its DMA, VIF, VU and GIF paths and
// its kernel-mode registers, done by host code where their effect is the hardware's (runtime/). Each one is a function
// of the game's executable, under its address; the generators (tools/codegen) call them through these declarations.
#ifndef RAC3_GAME_LIB_LIBHW_H
#define RAC3_GAME_LIB_LIBHW_H

#include <cstdint>

namespace rac3 {

// orig: 0x0012a950 — the paths' reset (sceGsResetPath_hyp): VIF1 reset (FBRST 0x10003c10 = 1, ERR 0x10003c20 = 2), VU1
// reset (VU0's control register vi28 | 0x200, waited on), VIF1's FIFO given two set-up packets (0x13f8b0, 0x13f8c0 to
// 0x10005000), GIF reset (GIF_CTRL 0x10003000 = 1). The host's VIF / VU1 / GIF are reset by the runtime.
void lib_reset_paths_hyp();
// orig: 0x0012a9f0 — waits until the DMA channels 1 (VIF1) and 2 (GIF), VIF1, VU0 / VU1 and the GIF are idle
// (sceGsSyncPath_hyp): on the host they finish at once. Returns 0.
int32_t lib_sync_paths_hyp();
// orig: 0x00125090 — a store made in kernel mode (EXL through eret): `value` to `addr` (libkernel's alarms write timer 2,
// 0xb0001000.. through it, 0x125100 / 0x125110 / 0x125120).
void lib_kernel_store_hyp(uint32_t addr, uint32_t value);

}  // namespace rac3

#endif
