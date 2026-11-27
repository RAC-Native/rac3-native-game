// The bridge guard (RAC3_BRIDGE_GUARD, M26; docs/native.md "The bridge guard"): a run-time watch over ranges of the emulated
// memory, to prove that nothing reads or writes a range whose object moved to native storage any more, and to measure what a
// static scan of the sources cannot see (addresses computed at run time, a record's address passed as a parameter, data
// reached through pointers). rac1-native-game's (native/1.0, src/game/bridge/guard.{h,cpp} at 9fa51610: the census file's
// layout and the trap's report the same; its scratchpad flow mode and the ranges derived from level-data tables not carried
// over: RAC3 has no native structure yet).
//
// Off (the variable unset) it costs nothing: ee_memory's inline fast paths are unchanged and its slow path tests one pointer.
// On, ee_memory turns its inline paths off (runtime/kernel/ee_guard.h) so that every access through ee_ram_ptr / ee_read /
// ee_write and the generated code's loads and stores reaches ee_ram_ptr_slow, which hands it to the guard. The guard tests it
// against its ranges and then:
//   census[:<file>]  counts each access to a range by (range, read / write / pointer, calling function), never stopping; the
//                    counts live in a file mapped into memory (default bridge_census.bin), complete however the process ends;
//                    tools/bridge/guard_report.py names the functions and sums them
//   trap             the first access by code outside a BridgeScope prints the address, the range, the kind and a backtrace,
//                    and aborts
// The ranges: RAC3_BRIDGE_RANGES=<file> or built-in sets by name (comma-separated; default `player`). A file has a range a
// line, `#` a comment, addresses in hex:
//   name lo hi       level 1's addresses [lo, hi): the level in memory's copy (LV(), again at each change of the overlay)
//   name! lo hi      an absolute range (the core's data below 0x1d5680, the scratchpad 0x70000000..): never translated
// A name on several lines is one range of several pieces; ranges must not overlap (the earlier keeps the bytes).
//
// Not seen: accesses through a host pointer taken once (ee_get_ram_base() + a: the renderer's readers, the behaviour trace,
// the RAM hash) count once where the pointer is taken, or not at all; the EE interpreter (the oracle's original, and a VU
// program's run) reaches memory through its own pointer.
#ifndef RAC3_GAME_BRIDGE_GUARD_H
#define RAC3_GAME_BRIDGE_GUARD_H

#include <cstdint>

namespace rac3 {

// RAC3_BRIDGE_GUARD read; the guard set up and installed in ee_memory (once, from the host's start, before its other
// threads): true when it is on
bool bridge_guard_init();
bool bridge_guard_on();

// While one is alive on a thread, that thread's accesses to guarded ranges are not trapped and are counted apart (the
// census's lower-case kinds): the bridge's mirror writers, which keep the EE bytes of a migrated object for the readers
// left, will run inside one. Nests.
class BridgeScope {
public:
    BridgeScope();
    ~BridgeScope();
    BridgeScope(const BridgeScope&) = delete;
    BridgeScope& operator=(const BridgeScope&) = delete;
};

}  // namespace rac3

#endif  // RAC3_GAME_BRIDGE_GUARD_H
