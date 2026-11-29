// The world passes' culls by hand on every level (M29a, docs/performance.md "M29a"): the shrub cull 0x4a2200 (rac1's
// world_shrub_cull, native/1.0 src/game/ovl/world_cull_shrub.cpp, by organisation only: RAC3's routine is its own), ported by hand
// from RAC3's listing in src/perf/world_shrub_hand.cpp, the floats made statement for statement in the VU's arithmetic, the EE's
// registers and memory as the routine leaves them. The cull is called by its pass (the shrub pass 0x4a2198, a hook point) directly,
// so the port is installed at the pass's hook: the pass's few statements by hand, the port in place of the cull, then the pass's
// other callees (0x40bde0, 0x4a1f88) as the level's generated functions. The routine is the same code on every level but for the
// level map's addresses (compared at M29a per level, scratch tools); at run time its words in EE memory are hashed with the
// addresses' immediates masked (src/perf/world_cull.cpp) and the port runs on each level whose hash is level 1's, every address
// it reads taken through the level's map (LV()).
//   RAC3_PERF_WORLD_CULL_HAND=0   the passes as before (M25's VU0 copies, src/perf/vu0l.h; or the generated functions)
//                             1   the culls by hand (the default)
//                             2   at every call of a pass (RAC3_PERF_WORLD_CULL_HAND_EVERY=n: one in n) the level's generated
//                                 pass and the port from the same state, what each leaves compared (src/perf/port_cmp.h), the
//                                 port's kept; a summary at exit (RAC3_PERF_WORLD_CULL_HAND_LEVEL=n: the check on level n only)
// Host code (no address of the game is declared here).
#ifndef RAC3_PERF_WORLD_CULL_H
#define RAC3_PERF_WORLD_CULL_H

#include <game/dispatch.h>
#include <game/lib/ee_regs.h>

namespace rac3 {

namespace world_hand {
// (world_shrub_hand.cpp) the level-1 addresses the port takes through the level's map (world_cull.cpp: a level lacking one runs the
// pass as before), the pass's callees as the level's generated functions (0x40bde0, 0x4a1f88: taken at each level change)
extern const uint32_t kShrubAddrs[];
extern const int kShrubAddrCount;
extern TrFn g_shrub_callee[2];
extern const uint32_t kTfragAddrs[];
extern const int kTfragAddrCount;
extern uint64_t g_tfrag_cull_generated;  // (the calls whose cull ran as generated: VU0 busy after the pass's callees)
extern TrFn g_tfrag_callee[7];  // the level's generated 0x40c5d0, 0x40be90, 0x40c9b0, 0x4c1ef0, 0x4ada10, 0x40bde0, 0x4adc98 (the cull)
extern const uint32_t kTieAddrs[];
extern const int kTieAddrCount;
extern uint64_t g_tie_cull_generated;  // (the calls whose cull ran as generated: VU0 busy at the cull)
extern TrFn g_tie_callee[5];  // the level's generated 0x4af5e0, 0x4b2aa0, 0x4b0990, 0x4b1d60, 0x4afa28 (the cull)
// (host) the shrub pass 0x4a2198 by hand with the cull 0x4a2200 ported (world_shrub_hand.cpp): the pass's arguments, its other
// registers in the exchange as the generated pass has them. false when VU0's registers cannot be copied (a micro program
// running): nothing done
bool shrub_pass(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12, float f13,
                float f14, float f15, float f16, float f17, float f18, float f19, eer::TrRet& out);
// (host) the tfrag pass 0x4adbc0 by hand with the cull 0x4adc98 ported (world_tfrag_hand.cpp), as shrub_pass; the generated cull
// in its place when VU0 is busy after the pass's callees
bool tfrag_pass(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12, float f13,
                float f14, float f15, float f16, float f17, float f18, float f19, eer::TrRet& out);
// (host) the tie pass 0x4af6d0 by hand with the cull 0x4afa28 ported (world_tie_hand.cpp, M29b), as tfrag_pass
bool tie_pass(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12, float f13,
              float f14, float f15, float f16, float f17, float f18, float f19, eer::TrRet& out);
}  // namespace world_hand

namespace perf::world_cull {
// (host) the switches read, the pass's hook installed over the one there (after M25's copies', before the frame hooks')
void install();
// (host) the counts at exit
void report();
}  // namespace perf::world_cull

}  // namespace rac3

#endif
