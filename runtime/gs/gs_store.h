// The GS's local -> host transfer (TRXDIR 1): what the GS sends back through the VIF1 FIFO when the EE reads its local
// memory (libgraph's StoreImage, 0x12ce48 in RAC3). Level 1's pause menu (mode 3, entered by 0x47a6e0) stores the local
// memory from block *(0x1a1ed4) on, 64 x 64 CT24 rectangles of width 1 (0x4c23c8: blocks 7808.. in a run, the
// textures the menu's own uploads overwrite), and its leave (0x47a350) loads them back. The hardware layer's VIF1
// transfer to memory (runtime/kernel/ee_hw.h hw_set_gs_readback) takes the pixels from here: BITBLTBUF's source (SBP,
// SBW, SPSM), TRXPOS's SSAX / SSAY, TRXREG's size, row by row as the GS packs them (CT32 4 bytes, CT24 3, CT16 2, T8 1,
// T4 two pixels a byte), the rest of the transfer's quadwords 0.
//
// The replica draws no pixels into its memory (gs_emu.h): before the first read of a transfer the host's store hook
// (gs_emu.h set_store_image_hook) may put there what the GS would hold. Nor does it keep Z there: a Z format's transfer
// (Z32 4 bytes a pixel, Z24 3, Z16 / Z16S 2) takes its values from the Z hook (set_store_z_hook: the host's depth buffer
// mapped back to GS Z), read once at the transfer's first read; without a hook, or when it has no Z buffer there, 0.
// Level 1's occlusion queries (0x405580, run at a frame's start: 32 slots at 0x1e6fe0, a rect, a Z and where the result
// goes) read a 16 x 8 Z32 area each (0x4135c8) and store the share of its pixels whose Z (low 24 bits) is not above the
// slot's Z; the sun's lens flare (0x34ee28: its Z 0, the share of pixels nothing was drawn at) scales by it.
#ifndef RAC3_RUNTIME_GS_GS_STORE_H
#define RAC3_RUNTIME_GS_GS_STORE_H

#include <cstdint>
#include <vector>

namespace rac3::gs {

// (host) the Z of the w x h area at (x, y) of the Z buffer at block `bp` (rows from row y) into `z`; false: none known there
using StoreZHook = bool (*)(uint32_t bp, uint32_t x, uint32_t y, uint32_t w, uint32_t h, std::vector<uint32_t>& z);
void set_store_z_hook(StoreZHook hook);

// `bytes` of the transfer in progress into `dst` (a transfer spread over several DMA transfers goes on where the last
// one stopped)
void store_image_read(uint8_t* dst, uint32_t bytes);

}  // namespace rac3::gs

#endif
