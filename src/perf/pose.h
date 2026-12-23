// The pose 0x439e00 from the engine's module `anim` (engine docs/shared-anim.md): the skinning loop's pose of a record's joints
// (moby_pass.cpp moby_skin_all). The routine reads no address of a level (the scratchpad, the D9 registers, the record's pointers) and is
// the same on all 34 levels: its words in EE memory are hashed against level 1's once a level is in memory, and the engine's runs where
// they match. It leaves the joints' matrices at the scratchpad's start, for the skinning, and nothing else of what the original left
// (its work area, the scratchpad from 0x1c00, the transfer's registers, VU0's, the caller-saved ones).
//   RAC3_PERF_POSE=0   the pose as before (M25's VU0 copy on level 1, the generated function elsewhere)
//                  1   the engine's (the default)
//                  2   at every call (RAC3_PERF_POSE_EVERY=n: one in n) the generated function, its results kept, and the engine's beside
//                      it, the matrices compared; a summary at exit (RAC3_PERF_POSE_LEVEL=n: the check on level n only)
// Host code (no address of the game is declared here).
#ifndef RAC3_PERF_POSE_H
#define RAC3_PERF_POSE_H

#include <game/lib/orig_regs.h>

namespace rac3::perf::pose {
// (host) the switches read
void install();
// (host) the pose called as moby_skin_all calls it (OrigRegs::tr's way: the registers through the exchange, `readback` taken back)
eer::TrRet call(OrigRegs& r, uint32_t ra, uint32_t readback);
// (host) whether the poses leave no transfer to the scratchpad's 0x2000 behind (the engine's do not: src/mrp/moby_skin_mrp.cpp jobs_pose)
bool no_transfer();
// (host) the counts at exit
void report();
}  // namespace rac3::perf::pose

#endif
