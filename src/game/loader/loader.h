// The disc's boot ELF, SCUS_973.53: a small loader that unpacks the game's executable, kept compressed in its
// .rodata, and jumps to it (docs/reversing/loader_stub.md). Its other code (libkernel, printf) is linked in but
// never reached.
#pragma once

#include <cstdint>

namespace rac3 {

// orig: 0x00800008 (the boot ELF's entry point)
void loader_entry();
// orig: 0x00800488 — unpacks the game (the WAD stream at 0x806080 into 0x8bc700) and copies its records to their
// addresses; returns the game's entry point
uint32_t stub_unpack();
// orig: 0x00800160 — decompresses the WAD stream at `src` to `dst` (its input read through the scratchpad, by the
// toSPR DMA); returns the number of bytes written
uint32_t stub_wad_decompress(uint32_t src, uint32_t dst);

}  // namespace rac3
