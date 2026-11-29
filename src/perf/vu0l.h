// The VU0 routines on a copy of VU0's registers (M25, docs/performance.md "M25"; every level since M30b, "M30b"): each level's hottest
// routines of the draw frame (the pose 0x439e00 on level 1, the moby shadows 0x437b48 with the drop shadows 0x4a0830, the tie 0x4af6d0,
// shrub 0x4a2198 and tfrag 0x4adbc0 passes, the sky 0x405768, the particles 0x45e810, the decals 0x402830; level 1's addresses) run as
// copies of that level's generated statements whose VU0 macro ops work on a copy of VU0's registers (tools/vu0local/gen_vu0l.py at
// build time, from each level's own unit; src/perf/vu0l_ops.h): the same statements in the same order, so the same results.
// RAC3_PERF_VU0L=0: the generated functions; =2: at every call (RAC3_PERF_VU0L_EVERY: one in that many; RAC3_PERF_VU0L_LEVEL=n: on
// level n only) the unit's function and the copy from the same state, what each leaves compared (EE RAM, the scratchpad, VU0, the
// exchange registers, sp, the result, the DMAC's registers), the copy's kept. Host code.
#ifndef RAC3_PERF_VU0L_H
#define RAC3_PERF_VU0L_H

#include <game/dispatch.h>
#include <game/lib/orig_regs.h>

namespace rac3::vu0l {

// (the build's copies, tools/vu0local/gen_vu0l.py) a root: level 1's address, the copy's entry (VU0's registers to the copy and
// back around it), the copy's own function (as a copy calling a hook point hands it on)
struct CopyRoot {
    uint32_t addr;
    TrFn entry, raw;
};
struct LevelCopies {  // a level's copies (its overlay's number)
    int level, n;
    const CopyRoot* roots;
};
extern const LevelCopies* const kLevelCopies[];  // (the build's index)
extern const int kLevelCopyCount;

// (host) the hooks installed (before the frame hooks', so that theirs wrap these)
void install();
// (host) whether the pose's copy runs for this call (level 1 in memory, on)
bool pose_on();
// (host) the pose 0x439e00 called as OrigRegs::tr calls it (moby_pass.cpp's moby_joints)
eer::TrRet pose(OrigRegs& r, uint32_t ra, uint32_t readback);
// (host) the counts at exit
void report();

}  // namespace rac3::vu0l

#endif
