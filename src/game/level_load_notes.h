// What the host is told while a level loads: a level's code just put in memory (its primary file still where it was read, its
// index not used yet), and a WAD stream just decompressed. Host code, outside the headers the generated units include. nullptr
// (the default): nothing is told. Set once at the start (src/enhance/first_agents.cpp).
#ifndef RAC3_GAME_LEVEL_LOAD_NOTES_H
#define RAC3_GAME_LEVEL_LOAD_NOTES_H

#include <cstdint>

namespace rac3 {

extern void (*g_note_overlay)(int overlay);                   // (src/game/level_map.cpp, after its map is chosen)
extern void (*g_note_unpacked)(uint32_t src, uint32_t dst);  // (src/game/lib/wad.cpp)

}  // namespace rac3

#endif
