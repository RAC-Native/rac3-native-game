// The bridge guard (RAC3_BRIDGE_GUARD, M26; docs/native.md "The bridge guard"): a run-time watch over ranges of the emulated
// memory, to prove that nothing reads or writes a range whose object moved to native storage any more, and to measure what a
// static scan of the sources cannot see. Its core (the ranges, the census, the trap) is the engine's since stage A3
// (engine/src/rac/verify/guard.h: the variables, the ranges' syntax, the census file); RAC3's part is guard.cpp: the built-in range
// sets, the level map (LV()), the memory accessors' names, ee_memory's hook.
//
// Off (the variable unset) it costs nothing: ee_memory's inline fast paths are unchanged and its slow path tests one pointer.
// On, ee_memory turns its inline paths off (runtime/kernel/ee_guard.h) so that every access through ee_ram_ptr / ee_read /
// ee_write and the generated code's loads and stores reaches ee_ram_ptr_slow, which hands it to the guard.
// The ranges: RAC3_BRIDGE_RANGES=<file> or built-in sets by name (comma-separated; default `player`). In a file:
//   name lo hi       level 1's addresses [lo, hi): the level in memory's copy (LV(), again at each change of the overlay)
//   name! lo hi      an absolute range (the core's data below 0x1d5680, the scratchpad 0x70000000..): never translated
//
// Not seen: accesses through a host pointer taken once (ee_get_ram_base() + a: the renderer's readers, the behaviour trace,
// the RAM hash) count once where the pointer is taken, or not at all; the EE interpreter (the oracle's original, and a VU
// program's run) reaches memory through its own pointer.
#ifndef RAC3_GAME_BRIDGE_GUARD_H
#define RAC3_GAME_BRIDGE_GUARD_H

// (the program's own units have the engine's include path; the game's units, which never get it, reach the header by its path in the
// submodule: src/platform/platform.h)
#if __has_include(<rac/verify/guard.h>)
#include <rac/verify/guard.h>
#else
#include "../../../engine/src/rac/verify/guard.h"
#endif

namespace rac3 {

// RAC3_BRIDGE_GUARD read; the guard set up and installed in ee_memory (once, from the host's start, before its other
// threads): true when it is on
bool bridge_guard_init();

using rac::verify::BridgeScope;

}  // namespace rac3

#endif  // RAC3_GAME_BRIDGE_GUARD_H
