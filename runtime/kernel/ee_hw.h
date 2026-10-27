// The EE's hardware registers (0x10000000..0x1000ffff) as the port reads and writes them: only the parts the
// ported code reaches are modelled; every other register keeps what was written and reads it back (0 until written).
//
// Modelled: the DMA channels' transfers run to their end (or, in source chain mode, to a tag with IRQ set when the
// channel's TIE is), at the write that sets CHCR.STR: the chain's tags walked as the DMAC does (refe / cnt / next / ref /
// refs / call / ret / end, the two-level call stack), CHCR's TAG field (bits 16..31: the last tag's) and its MADR / TADR /
// QWC left as the DMAC leaves them; the channel's end raised as an interrupt (runtime/kernel/ee_kernel.h), delivered
// when the EE lets time pass. VIF0 (channel 0) gives VU0 its micro programs (runtime/vu/vu0.h). The scratchpad channels'
// data is copied; VIF1's and the GIF's goes to a sink (hw_set_dma_sink).
// Before: the scratchpad DMA channels (fromSPR ch 8 at 0x1000d000, toSPR ch 9 at 0x1000d400) in normal mode,
// run to their end at the write that sets CHCR.STR, which is then cleared (the EE User's Manual, DMAC chapter:
// +0x00 CHCR, +0x10 MADR, +0x20 QWC, +0x80 SADR). The R5900 interpreter (runtime/ee/ee_interpreter.cpp) does the
// same for the original code, so a port and its original leave the same memory.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <unordered_map>

namespace rac3 {

uint32_t hw_read32(uint32_t addr);
void hw_write32(uint32_t addr, uint32_t value);
// 64-bit accesses (ld / sd): the GS's privileged registers (0x12000000..0x12001fff) are 64 bits wide. They keep what was
// written (for the host's display); they read 0, as the interpreter has them (CSR's waits are host code), except CSR's
// FINISH bit (hw_gs_finish).
uint64_t hw_read64(uint32_t addr);
void hw_write64(uint32_t addr, uint64_t value);
// The data a VIF1 / GIF DMA transfer carries (channel 1 or 2): the transfer's whole stream, in order (for VIF1 with TTE,
// each tag's upper 64 bits, its VIF codes, before its data), handed to the sink the host's VIF1 / GS set (none: not read)
using DmaSink = void (*)(int channel, const uint8_t* bytes, size_t n);
// A quadword stored into a FIFO (sq to 0x10004000 VIF0, 0x10005000 VIF1, 0x10006000 GIF): handed on as its DMA channel's
// data would be (VIF0: VU0's codes; VIF1 / GIF: the sink). false: not a FIFO address.
bool hw_write128(uint32_t addr, uint64_t lo, uint64_t hi);
void hw_set_dma_sink(DmaSink sink);
// Testing (the frame hooks' check, src/mrp/frame_hooks.h): the VIF1 stream handed to the sink now, as the chain's pieces in
// order: each one's offset in the stream and the address of the chain's tag it came from, at the chain's own level (a CALL's
// callee's pieces carry the CALL's tag: the tags the game appended to the frame's packet). Kept only while
// hw_dma_sources_keep(true); empty for a FIFO's quadword. The sink reads it while it runs (the sink on the game's thread).
struct DmaSource {
    uint32_t offset, tag;
};
void hw_dma_sources_keep(bool on);
const std::vector<DmaSource>& hw_dma_sources();
// The last value written to a GS privileged register (0x12000000 + offset), for the host's display.
uint64_t hw_gs_priv(uint32_t offset);
// The GS -> EE direction (libgraph's StoreImage, 0x12ce48 in RAC3): with BUSDIR (0x12001040) 1, a VIF1 transfer in
// normal mode with CHCR.DIR 0 reads the GS's local memory (the transfer TRXDIR 1 set up) into EE memory at MADR, QWC
// quadwords: the reader the host's GS sets (none: the transfer leaves the memory as it was).
using GsReadback = void (*)(uint8_t* dst, uint32_t bytes);
void hw_set_gs_readback(GsReadback reader);
// The GS's FINISH event (its FINISH register written, the drawing before it done at once in the replica): CSR's FINISH
// (bit 1) reads 1 until the EE clears it (CSR written with bit 1 set). Every other bit of CSR reads 0, as before.
void hw_gs_finish();
// Forgets every register written (a new run: the oracle's cases, a new boot).
void hw_reset();
// A vsync: GS_CSR's FIELD (bit 13) flips. Returns the new field.
uint32_t hw_vsync_field_flip();
// The registers as a whole (the oracle puts them back before each run of a case).
struct HwState {
    std::unordered_map<uint32_t, uint32_t> regs;
    std::unordered_map<uint32_t, uint64_t> gs_priv;
    uint32_t dma_pending = 0;  // (bit ch: a VIF0 / VIF1 / GIF transfer started and not run yet)
};
// The VIF0 / VIF1 / GIF transfers started and not run yet, run now (the DMAC worked on them while the EE ran on: their
// chains read as the EE has written them by now). Called when the EE looks at the DMAC (its registers read), lets time
// pass (the delays, the vsync, a path sync), or starts the same channel again.
void hw_dma_flush();
HwState hw_state_save();
void hw_state_restore(const HwState& s);

}  // namespace rac3
