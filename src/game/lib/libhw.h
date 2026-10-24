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

// orig: 0x00124a80 — libkernel's patches of the PS2's kernel (_InitSys 0x124b90's second step): finds code in kernel
// memory (syscall 131 over 0x80000000..0x80080000, the patterns at 0x124a28 / 0x1249f0) and rewrites it. The host's
// kernel has nothing to patch: nothing done.
void lib_kernel_patches_hyp();

// orig: 0x0038ce78 — a delay: a busy loop of n / 2 passes. The time the EE lets pass: the host's IOP moves on (its work in
// flight done, runtime/iop/iop_modules.h)
// orig(level1): 0x0040bb80 — the same, in level 1's code (docs/reversing/overlay_layout.md)
void lib_delay_hyp(int32_t n);
// orig: 0x0011fc78 — DelayThread_hyp(microseconds): the thread sleeps on an alarm (with interrupts off it returns
// 0x80008008 at once, as the host's kernel has them). The IOP's time moves on.
int32_t lib_delay_thread_hyp(uint32_t usec);
// The points inside the game's functions where the EE waits on the IOP and nothing else lets time pass there (decision
// 15): the generators call lib_time_passes_hyp() before the instruction at each one (tools/codegen/mkall.py), the oracle
// runs it at that address. The IOP's time moves on.
// time point: 0x0013ce68 — the loop of 0x13cdf0(0), waiting for 989snd's disc read: 0x13b620, then InvalidDCache 0x11f7c8
//             over its status block 0x1d4980 and its busy word read (the movie's reads, 0x3a8d80)
void lib_time_passes_hyp();

// orig: 0x0012c908 — sceGsSyncV_hyp: waits for the next vsync (0x11f2b0: INTC_STAT's vsync bit, or 0x11f340 through
// SetVSyncFlag) and returns the field (GS_CSR bit 13) when interlaced (libgraph's parameters 0x1414d0: +0 interlace),
// else 1. The host: the frame of the game's coroutine ends there (runtime/ee/ee_thread.h, decision 12), the IOP's time
// moves on (decision 15), the field alternates.
int32_t lib_gs_sync_v_hyp(int32_t mode);

}  // namespace rac3

#endif
