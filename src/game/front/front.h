// The boot module (the front end: intro, title, main menu, the start of a level), linked at the addresses every level's
// code overwrites (docs/reversing/memory_map.md section 2, boot_sequence.md section 3).
#ifndef RAC3_GAME_FRONT_FRONT_H
#define RAC3_GAME_FRONT_FRONT_H

#include <cstdint>

namespace rac3 {

// orig: 0x003982e0 — boot_init: the libraries' start, the disc's SYSTEM.CNF and TOC, the IOP's modules, the memory
// layout and frame buffers, the console's language, timer 1 (boot_sequence.md section 4)
void boot_init();

}  // namespace rac3

#endif
