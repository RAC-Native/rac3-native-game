// The game's own start (the resident core's crt0 and main) and the C runtime pieces it calls.
// docs/reversing/boot_sequence.md §1, §2.
#pragma once

#include <cstdint>

namespace rac3 {

// orig: 0x0013ada8 — the game's entry (the boot ELF's loader jumps here)
void crt0_entry();
// orig: 0x0013b330 — main(argc, argv): the boot options, then forever: the front end / a level's code, and the next
// level's code loaded
int32_t game_main(int32_t argc, uint32_t argv);
// orig: 0x0013aff8 — load_overlay: the code records of the file at *(0x1d4b50) (its word 0 the records' offset;
// {dest, size, type, entry} then size bytes, copied exactly, by doublewords when size, data and dest are 8-aligned) up to
// the first record whose entry differs from the first one's; returns that entry (docs/reversing/level_load.md section 5)
uint32_t load_overlay();
// orig: 0x0013b208 — the BOPT= boot options: hex digits into 8 bytes, scattered into the game's settings
void parse_bopt(uint32_t text);
// orig: 0x00116fd0 — atexit(fn): fn appended to the C library's exit list (*(0x13d770) + 0x148)
int32_t lib_atexit(uint32_t fn);
// orig: 0x001260d0 — __main: the global constructors, once (guard 0x15a0c8)
void lib_main_init();
// orig: 0x00126020 — the global constructors of the list at 0x1d48c8, last to first
void lib_do_global_ctors();
// orig: 0x00124b90 — _InitSys_hyp: the libraries' start-up (eight initialisers, then 0x125f38): the kernel's patches,
// the alarms, the threads and semaphores of libkernel and libcdvd (0x11fae8 creates a thread)
void lib_init_sys();
// orig: 0x0012a940 — _init (empty)
void lib_init();
// orig: 0x0012a948 — _fini (empty; atexit'ed by the crt0)
void lib_fini();

}  // namespace rac3
