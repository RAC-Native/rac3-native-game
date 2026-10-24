// The front end's movie player (0x3afaa8 and its module 0x3afc70..0x3b3068: Sony's streaming MPEG sample player, as in
// R&C1: the disc's PSS stream read into a ring, demultiplexed, the pictures decoded on the IPU by a thread of its own,
// shown by a DMA / vblank handler, the sound sent to the IOP). The host stands in for the player's three steps
// (runtime/ipu/movie_hw.h: FFmpeg's MPEG-2 decoding of the same stream); 0x3afaa8 itself runs as the game's code (its
// allocations, its flags). Declared for the generators (tools/codegen), which call them through these declarations.
#ifndef RAC3_GAME_LIB_LIBMOVIE_H
#define RAC3_GAME_LIB_LIBMOVIE_H

#include <cstdint>

namespace rac3 {

// orig: 0x003affe8 — the player opened on the PSS at sector `lsn`, `size` bytes, its sound track `track` (0x3b2798's
// third argument; *hypothesis*: the language, as in R&C1)
void movie_open_hyp(uint32_t lsn, uint32_t size, uint32_t track);
// orig: 0x003afc70 — the player's loop: a picture a frame until the stream ends or the player skips it (its pad test as
// the original's: the pads read each frame, 0x3a3e30; START pressed, once 10 pictures were shown with nothing held);
// 1 when skipped, else 0
int32_t movie_loop_hyp(uint32_t player, uint32_t ring, uint32_t pss);
// orig: 0x003b01c0 — the player closed
void movie_close_hyp();

}  // namespace rac3

#endif
