// The tie pass's remaining routines by hand (native tie records, stage T1: docs/perf.md "Plan: the native tie records"):
// 0x4b0990 (VU0's micro programs), 0x4b1d60, 0x4b2aa0, 0x4af5e0 and their callees, in world_tie_rest_hand.cpp (written by
// tools/perf/tie_rest_port.py from level 1's generated unit, every level address through the level map). The tie pass's hand port
// (world_tie_hand.cpp) calls them in place of the level's generated functions when RAC3_PERF_TIE_REST_HAND is on and the level's
// routines are level 1's (the words of each, a relink's changes masked, hashed as world_cull.cpp hashes the culls) with every
// address the port reads in the level's map.
//   RAC3_PERF_TIE_REST_HAND=0   the level's generated functions, as before (the default until the stage is proved)
//                           1   the routines by hand
// The check is the tie pass's own: RAC3_PERF_WORLD_CULL_HAND=2 runs the level's generated pass and the hand pass (with these
// routines when this switch is on) from the same state and compares what each leaves.
// Host code (no address of the game is declared here).
#ifndef RAC3_PERF_WORLD_TIE_REST_HAND_H
#define RAC3_PERF_WORLD_TIE_REST_HAND_H

#include <game/dispatch.h>

#include <cstdint>

namespace rac3::world_hand {

struct TieRestRoutine {
    uint32_t a1;    // level 1's address
    uint32_t size;  // its words' bytes (the level map's copy; 0: an entry inside another routine, hashed with it)
    TrFn fn;        // the port
};
extern const TieRestRoutine kTieRestRoutines[];
extern const int kTieRestRoutineCount;
extern const uint32_t kTieRestAddrs[];  // the level-1 addresses the ports take through the map
extern const int kTieRestAddrCount;

// (host) the switch (RAC3_PERF_TIE_REST_HAND)
bool tie_rest_on();
// (host) whether the level in memory runs the ports: its routines' hashes level 1's and every address in its map (worked out once
// a level change; a line on stderr)
bool tie_rest_here();
// (host) the port of level 1's routine at `a1` (one of the four the tie pass calls), nullptr when not ported
TrFn tie_rest_fn(uint32_t a1);
// (world_cull.cpp) a routine's words hashed with what a relink changes made the same (its norm_hash)
uint64_t code_hash(uint32_t a, uint32_t words);
// (host) the counts at exit
void tie_rest_report();
// (native tie records T3) RAC3_PERF_TIE_DECIDE=2: the host decision against the cull's lists, said at exit
void tie_decide_report();

}  // namespace rac3::world_hand

#endif
