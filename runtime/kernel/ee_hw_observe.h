// An observer of the scratchpad DMA transfers (runtime/kernel/ee_hw.h), for the host's checks (the MRP's moby skinning
// check, src/mrp/moby_mrp.h): kept out of ee_hw.h, which the generated code includes (through src/game/lib/ee_regs.h).
#pragma once

#include <cstdint>

namespace rac3 {

// Called on the game's thread right after a normal-mode scratchpad transfer ran (ch 8 fromSPR, ch 9 toSPR; the write
// that set CHCR.STR): MADR, QWC and SADR as the EE set them before the start. No effect on the transfer.
using SprDmaObserver = void (*)(int ch, uint32_t madr, uint32_t qwc, uint32_t sadr);
// (none: no call)
extern SprDmaObserver g_spr_dma_observer;

// Called on the game's thread before it reads or writes the GS's CSR (its FINISH, set by the GS replica through hw_gs_finish;
// the other privileged registers are the game's alone): the host's DMA sink, when it runs on a thread of its own (src/host/gs_display.cpp), done with what
// was sent first. nullptr: none.
extern void (*g_gs_priv_sync)();

// The VIF1 / GIF transfers handed to the DMA sink and the GS reads into EE memory so far (testing: the hand ports' check,
// src/host/port_check.h, asserts that the code it runs twice sends none).
extern uint64_t g_dma_sink_transfers;
// A hash of what they carried (FNV-1a over each one's channel and bytes, in order): the same transfers on both sides.
extern uint64_t g_dma_sink_hash;

}  // namespace rac3
