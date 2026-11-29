// The pose 0x439e00 by hand on every level (M30a, docs/performance.md "M30a"): the skinning loop's pose of a record's joints
// (moby_pass.cpp moby_skin_all; rac1's moby_joints_pose, native/1.0 src/game/ovl/moby_joints.cpp), ported by hand in
// src/perf/pose_hand.cpp. The routine reads no address of a level (the scratchpad, the D9 registers, the record's pointers): the
// same code on all 34 levels (the generated functions compared statement for statement at M30a; at run time the routine's
// words in EE memory hashed against level 1's once a level is in memory), so the port runs on each level the hash matches.
//   RAC3_PERF_POSE_HAND=0   the pose as before (M25's VU0 copy on level 1, the generated function elsewhere)
//                       1   the hand port (the default)
//                       2   at every call (RAC3_PERF_POSE_HAND_EVERY=n: one in n) the generated function and the port from the
//                           same state, what each leaves compared (src/perf/port_cmp.h), the port's kept; a summary at exit
//                           (RAC3_PERF_POSE_HAND_LEVEL=n: the check on level n only)
// Host code (no address of the game is declared here).
#ifndef RAC3_PERF_POSE_H
#define RAC3_PERF_POSE_H

#include <game/lib/orig_regs.h>

namespace rac3 {

namespace pose_hand {
// (host) the port (pose_hand.cpp), the routine's arguments a0..t3 and f0, the other registers it reads in the exchange; false
// when VU0's registers cannot be copied (a micro program running): nothing done
bool run(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, eer::TrRet& out);
}  // namespace pose_hand

namespace perf::pose {
// (host) the switches read
void install();
// (host) the pose called as moby_skin_all calls it (OrigRegs::tr's way: the registers through the exchange, `readback` taken back)
eer::TrRet call(OrigRegs& r, uint32_t ra, uint32_t readback);
// (host) the counts at exit
void report();
}  // namespace perf::pose

}  // namespace rac3

#endif
