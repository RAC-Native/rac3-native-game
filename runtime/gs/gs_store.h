// The GS's local -> host transfer (TRXDIR 1): what the GS sends back through the VIF1 FIFO when the EE reads its local
// memory (libgraph's StoreImage, 0x12ce48 in RAC3). Level 1's pause menu (mode 3, entered by 0x47a6e0) stores the local
// memory from block *(0x1a1ed4) on, 64 x 64 CT24 rectangles of width 1 (0x4c23c8: blocks 7808.. in a run, the
// textures the menu's own uploads overwrite), and its leave (0x47a350) loads them back. The hardware layer's VIF1
// transfer to memory (runtime/kernel/ee_hw.h hw_set_gs_readback) takes the pixels from here: BITBLTBUF's source (SBP,
// SBW, SPSM), TRXPOS's SSAX / SSAY, TRXREG's size, row by row as the GS packs them (CT32 4 bytes, CT24 3, CT16 2, T8 1,
// T4 two pixels a byte), the rest of the transfer's quadwords 0.
//
// The replica draws no pixels into its memory (gs_emu.h): before the first read of a transfer the host's store hook
// (gs_emu.h set_store_image_hook) may put there what the GS would hold. The Z formats are not modelled (read as 0: the
// front end reads a 16 x 8 Z32 area during the new game's cinematics).
#ifndef RAC3_RUNTIME_GS_GS_STORE_H
#define RAC3_RUNTIME_GS_GS_STORE_H

#include <cstdint>

namespace rac3::gs {

// `bytes` of the transfer in progress into `dst` (a transfer spread over several DMA transfers goes on where the last
// one stopped)
void store_image_read(uint8_t* dst, uint32_t bytes);

}  // namespace rac3::gs

#endif
