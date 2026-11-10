// An observer of the scratchpad DMA transfers (runtime/kernel/ee_hw.h), for the host's checks (the MRP's moby skinning
// check, src/mrp/moby_mrp.h): kept out of ee_hw.h, which the generated code includes (through src/game/lib/ee_regs.h).
#pragma once

#include <cstdint>
#include <cstddef>

#include <runtime/kernel/ee_hw.h>

namespace rac3 {

// Called on the game's thread right after a normal-mode scratchpad transfer ran (ch 8 fromSPR, ch 9 toSPR; the write
// that set CHCR.STR): MADR, QWC and SADR as the EE set them before the start. No effect on the transfer.
using SprDmaObserver = void (*)(int ch, uint32_t madr, uint32_t qwc, uint32_t sadr);
// (none: no call)
extern SprDmaObserver g_spr_dma_observer;

// Called on the game's thread when the EE starts a VIF0 / VIF1 / GIF transfer (the write that sets CHCR.STR; the walk runs
// later, hw_dma_flush): the channel and its TADR. The widened view (src/render/view_widen.h) sends its picture of the frame's
// packet there, and silences the transfer (hw_dma_silence). nullptr: none.
using DmaKickObserver = void (*)(int ch, uint32_t tadr);
extern DmaKickObserver g_dma_kick_observer;

// Called on the game's thread before it reads or writes the GS's CSR (its FINISH, set by the GS replica through hw_gs_finish;
// the other privileged registers are the game's alone): the host's DMA sink, when it runs on a thread of its own (src/host/gs_display.cpp), done with what
// was sent first. nullptr: none.
extern void (*g_gs_priv_sync)();

// The VIF1 / GIF transfers handed to the DMA sink and the GS reads into EE memory so far (testing: the hand ports' check,
// src/host/port_check.h, asserts that the code it runs twice sends none).
extern uint64_t g_dma_sink_transfers;
// A hash of what they carried (FNV-1a over each one's channel and bytes, in order): the same transfers on both sides. Made only
// while g_dma_sink_hash_on (M24: the port check sets it; hashing every byte the sink is handed cost 5 ms a frame on level 1).
extern uint64_t g_dma_sink_hash;
extern bool g_dma_sink_hash_on;


// (host, M24) Called by a VIF1 / GIF chain's walk before it reads EE RAM at [addr, addr + bytes) (the tags and the data; RAM
// addresses, without the scratchpad's): the widened view's packet parts (src/render/view_widen.cpp) put the picture's bytes in
// memory there first. nullptr: none.
using DmaReadHook = void (*)(uint32_t addr, uint32_t bytes);
extern DmaReadHook g_dma_read_hook;

// The host's runs of the game's code whose drawing is not shown (the widened view's second draw frame, src/render/view_widen.h).
// While quiet, a FIFO's quadword is not handed on. A silent transfer (hw_dma_silence: those of `channels` started and not run
// yet) runs as any other - its tags walked, VU0's codes sent, the GS read into memory, the DMAC's registers and the interrupt as
// always - but hands nothing to the sink or the observers. The silent channels are hardware state beside hw_state_save's
// (src/host/ee_run_state.h saves both).
void hw_dma_quiet(bool on);
void hw_dma_silence(uint32_t channels);
uint32_t hw_dma_silent();
void hw_dma_silent_set(uint32_t channels);
uint32_t hw_dma_pending();
// The transfer channel `ch` (1 or 2) was started with, walked now from its registers into the sink and the observers as the
// DMAC would, the DMAC's registers left as they are and no interrupt: a copy of it for the picture (the transfer itself still
// runs later, as before; the host silences it). With `chcr` not 0: the transfer that CHCR and TADR would start instead.
void hw_dma_walk_copy(int ch, uint32_t tadr = 0, uint32_t chcr = 0);
// The DMA sink set (hw_set_dma_sink).
DmaSink hw_dma_sink();
// A channel's CHCR as last written (no transfer run for it).
uint32_t hw_dma_chcr(int ch);

}  // namespace rac3

namespace rac3 {

// Called on the game's thread when a VIF1 source-chain transfer has built its stream, before the stream goes to the DMA sink:
// the stream (`bytes`, `n`) and its pieces (each one's offset in the stream and the tag it came from at the chain's own level,
// as hw_dma_sources has them; the pieces are kept for this call whenever the observer is set). The host's world renderer
// (src/render/mrp_world_scene.h) takes its world passes' pieces there (their bytes are what the DMA reads). nullptr: none.
struct DmaSource;
using Vif1StreamObserver = void (*)(const uint8_t* bytes, size_t n, const DmaSource* pieces, size_t npieces);
extern Vif1StreamObserver g_vif1_stream_observer;

}  // namespace rac3
