// The ties' lighting 0x4b3368 by hand on every level (M55, docs/performance.md "M55"): the game's hand-written VU0 / MMI routine
// that relights the ties listed as changed (the two lists the frame moves to the scratchpad, merged in order, 0x4000-ended): per
// tie, its class's vertices (8 bytes each: x y z and the normal's two table bytes) moved to the scratchpad when the class changes,
// its matrix (or a blend of two) and its directional lights turned into the tie's frame, then four vertices a turn lit by VU0's
// micro programs 0x58 / 0x84 (the colours from the tie's stream, 5551 widened and shifted, an ambient added), then up to four point
// lights a vertex at a time by micro program 0xb0, then the colours of the tie's shared vertices made from their neighbours' (the
// class's chunks moved to the scratchpad) and each chunk moved back to RAM (fromSPR). Called by the draw frame's step 2
// (src/game/render/render_frame.cpp) through the dispatcher by address: the only caller (each level's copy of the draw frame is
// ported by hand), so no hook point. The port (tie_light_hand.cpp) reads the level's addresses through the level map: the same code
// on all 34 levels (the routine's words, its level addresses' halves masked, hashed against level 1's once a level is in memory; the
// port runs where it matches).
//   RAC3_PERF_TIE_LIGHT=0   the routine as generated (the draw frame's call through the dispatcher, as before)
//                       1   the hand port (the default)
//                       2   at every call (RAC3_PERF_TIE_LIGHT_EVERY=n: one in n) the generated routine and the port from the same
//                           state, what each leaves compared (src/perf/port_cmp.h), the port's kept; a summary at exit with the
//                           paths the port took (RAC3_PERF_TIE_LIGHT_LEVEL=n: the check on level n only); with
//                           RAC3_PERF_TIE_LIGHT_BLEND=1 also, before each checked call, the same comparison from the call's state
//                           with every listed tie given a blend of two matrices (a path no level's run takes), then the state put
//                           back whole
//   RAC3_PERF_TIE_KEEP=1    the widened run's lit colours kept by the host and put back in the ties' slots while what they were made
//                           of is the same (that run's slots are undone with its journal, so it lights every wide tie each frame);
//                       2   lit every time and compared with the kept ones; 0 (the default) neither
//   RAC3_PERF_TIE_LIGHT_AGAIN=n  (testing) the widened run's lighting made n times more: its time on the same picture
//   RAC3_LOAD_LOG=1         (testing, M54's switch) each call longer than 0.2 ms timed on the game's thread ([load] tie_light:
//                           wall and the thread's CPU ms), and the calls' CPU time summed at exit
// (The routine keeps its caller's s0..s8, sp and ra in their upper halves while it runs: pcpyld / pcpyud.) Host code (no address
// of the game is declared here).
#ifndef RAC3_PERF_TIE_LIGHT_H
#define RAC3_PERF_TIE_LIGHT_H

#include <game/lib/orig_regs.h>

namespace rac3 {

namespace tie_light_hand {
// the paths the port took (testing: RAC3_PERF_TIE_LIGHT=2's summary)
struct Paths {
    uint64_t ties = 0, empty = 0, skipped = 0, class_moves = 0, blend = 0, lit = 0, lights = 0, light_vertices = 0, vertices = 0,
             f90 = 0, f90_bytes = 0, chunks = 0, tail_copy = 0, tail_pairs = 0, tail_quads = 0, tail_triples = 0, tail_zero = 0;
};
extern Paths g_paths;
// (host, RAC3_PERF_TIE_KEEP) asked of each listed tie with a slot, before anything of it is read: true, its colours are in the slot
// already (the instance, its record, its class, the slot's address)
extern bool (*g_keep)(uint32_t inst, uint32_t tie, uint32_t cls, uint32_t slot);
// (host) the port, the routine's arguments a0..t3 (the other registers it reads in the exchange); v0 and f0 its result
eer::TrRet run(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0);
}  // namespace tie_light_hand

namespace perf::tie_light {
// (host) the switches read
void install();
// (host) the draw frame's step 2 call (OrigRegs::tr's way: the registers through the exchange, `readback` taken back)
eer::TrRet call(OrigRegs& r, uint32_t ra, uint32_t readback);
// (host) the counts at exit
void report();
}  // namespace perf::tie_light

}  // namespace rac3

#endif
