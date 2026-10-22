// The boot module (the front end: intro, title, main menu, the start of a level), linked at the addresses every level's
// code overwrites (docs/reversing/memory_map.md section 2, boot_sequence.md section 3).
#ifndef RAC3_GAME_FRONT_FRONT_H
#define RAC3_GAME_FRONT_FRONT_H

#include <cstdint>

namespace rac3 {

// orig: 0x00381280 — boot_main: the front end (boot_init, its data file, then its frame loop: intro, title, main menu,
// until a level is chosen), then the level's read (boot_exit_to_level 0x3a7b40); back to main, which loads the level's
// code (boot_sequence.md section 3)
void boot_main();
// orig: 0x003982e0 — boot_init: the libraries' start, the disc's SYSTEM.CNF and TOC, the IOP's modules, the memory
// layout and frame buffers, the console's language, timer 1 (boot_sequence.md section 4)
void boot_init();

}  // namespace rac3

#endif
