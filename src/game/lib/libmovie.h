// The front end's movie player (0x3afaa8 and its module 0x3afc70..0x3b3068: Sony's streaming MPEG sample player, as in
// R&C1: the disc's PSS stream read into a ring, demultiplexed, the pictures decoded on the IPU by a thread of its own,
// shown by a DMA / vblank handler, the sound sent to the IOP). Level 1's code has its own copy (0x4cebf0, its module from
// 0x4cedb8, masked-identical: scratch/levels/boot_vs_lvl01.tsv), which mode 1 (0x4b4d48) plays the level's movies with,
// the level's end among them. The host stands in for the player's three steps
// (runtime/ipu/movie_hw.h: FFmpeg's MPEG-2 decoding of the same stream); 0x3afaa8 itself runs as the game's code (its
// allocations, its flags). Declared for the generators (tools/codegen), which call them through these declarations.
#ifndef RAC3_GAME_LIB_LIBMOVIE_H
#define RAC3_GAME_LIB_LIBMOVIE_H

#include <cstdint>

namespace rac3 {

// orig: 0x003affe8 — the player opened on the PSS at sector `lsn`, `size` bytes, its sound track `track` (0x3b2798's
// third argument; *hypothesis*: the language, as in R&C1)
// orig(level1): 0x004cf130 — the same, in level 1's code
void movie_open_hyp(uint32_t lsn, uint32_t size, uint32_t track);
// orig: 0x003afc70 — the player's loop: a picture a frame until the stream ends or the player skips it (its pad test as
// the original's: the pads read each frame, 0x3a3e30; START pressed, once 10 pictures were shown with nothing held);
// 1 when skipped, else 0
int32_t movie_loop_hyp(uint32_t player, uint32_t ring, uint32_t pss);
// orig(level1): 0x004cedb8 — the same, in level 1's code (its pads read by the level's copy 0x45e370 of 0x3a3e30; the
// pad block 0x1d52fc and the mode word 0x1d4d40 the same)
int32_t movie_loop_lv1_hyp(uint32_t player, uint32_t ring, uint32_t pss);
// orig: 0x003b01c0 — the player closed
// orig(level1): 0x004cf308 — the same, in level 1's code
void movie_close_hyp();

}  // namespace rac3

#endif
