// The levels' code: each level's overlay is the whole engine relinked with that level's own code, laid over the boot
// module's addresses (docs/reversing/overlay_layout.md); `load_overlay` 0x13aff8 copies it and main 0x13b330 calls its
// entry. Generated per level from that level's image (tools/codegen/image.py `level<N>`), its functions registered with
// the dispatcher under the level's overlay (src/game/dispatch.h).
#ifndef RAC3_GAME_LEVEL_LEVEL_H
#define RAC3_GAME_LEVEL_LEVEL_H

#include <cstdint>

namespace rac3 {

// orig(level1): 0x003ee988 — level 1's entry: its main loop (docs/reversing/main_loop.md), until the level is left
void level1_main();

}  // namespace rac3

#endif
