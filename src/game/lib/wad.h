// The game's WAD decompression (docs/reversing/loader_stub.md section 3).
#ifndef RAC3_GAME_LIB_WAD_H
#define RAC3_GAME_LIB_WAD_H

#include <cstdint>

namespace rac3 {

// orig: 0x003a0a20 — decompresses the WAD stream at `src` to `dst` (read through the scratchpad by the toSPR DMA); returns
// the bytes written. Word for word the boot ELF's loader's 0x800160 (its 11 differing words are its jal / j targets,
// relocated, to the same DMA helpers at 0x3a0cf0 / 0x3a0d10), so its port is the same.
// orig(level1): 0x00433ea0 — the same, in level 1's code (docs/reversing/overlay_layout.md)
uint32_t wad_decompress(uint32_t src, uint32_t dst);

}  // namespace rac3

#endif
