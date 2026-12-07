// tfrag's lighting 0x4aec50 by hand on every level (M54, docs/performance.md "M54"): rac1's world_tfrag_lighting, the
// game's hand-written VU0 / MMI routine that bakes each listed instance's vertex colours - its normals (two bytes each, through
// a 256-entry table it moves to the scratchpad) lit by its matrix (or a blend of two) and the level's directional lights, then
// up to four point lights - into the scratchpad, and moves each instance's colours back to RAM (fromSPR). Called by the draw
// frame's step 1 (src/game/render/render_frame.cpp) and, on a level's load, by the generated code (level 23's 0x4905a8 from
// 0x408330 / 0x40b300 / 0x4b4db8: M53's spike frame); M54's hook point (tools/codegen/gen/hooks.txt) reaches the latter. The
// port (tfrag_light_hand.cpp) reads the level's addresses through the level map: the same code on all 34 levels (the routine's
// words, its level addresses' halves masked, hashed against level 1's once a level is in memory; the port runs where it matches).
//   RAC3_PERF_TFRAG_LIGHT=0   the routine as generated (the hook not installed; the draw frame's call as before)
//                         1   the hand port (the default)
//                         2   at every call (RAC3_PERF_TFRAG_LIGHT_EVERY=n: one in n) the generated routine and the port from the
//                             same state, what each leaves compared (src/perf/port_cmp.h), the port's kept; a summary at exit
//                             (RAC3_PERF_TFRAG_LIGHT_LEVEL=n: the check on level n only)
//   RAC3_LOAD_LOG=1           (testing) each call of 0x4aec50 and of the new mobys' first update 0x45b1a8 (M54's other hook point)
//                             longer than 0.2 ms timed on the game's thread ([load] lines: wall and the thread's CPU ms)
// Host code (no address of the game is declared here).
#ifndef RAC3_PERF_TFRAG_LIGHT_H
#define RAC3_PERF_TFRAG_LIGHT_H

#include <game/lib/orig_regs.h>

namespace rac3 {

namespace tfrag_light_hand {
// (host) the port, the routine's arguments a0..t3 and f0 (the other registers it reads in the exchange); false when VU0's
// registers cannot be copied (a micro program running): nothing done
bool run(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, eer::TrRet& out);
}  // namespace tfrag_light_hand

namespace perf::tfrag_light {
// (host) the switches read, the hooks installed
void install();
// (host) the draw frame's step 1 call (OrigRegs::tr's way: the registers through the exchange, `readback` taken back)
eer::TrRet call(OrigRegs& r, uint32_t ra, uint32_t readback);
// (host) the counts at exit
void report();
}  // namespace perf::tfrag_light

}  // namespace rac3

#endif
