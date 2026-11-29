// (M28d) The moby skinning's loop marked for the host (docs/performance.md "M28d"): the hand-ported loop 0x43e998
// (src/game/ovl/moby_pass.cpp moby_skin_all, which poses then skins each ring record) calls these around its records, so the
// skinning's replacement (src/mrp/moby_skin_mrp.h) knows which records belong to one loop: between the two calls only the poses
// (0x439e00) run beside the records' skinning. nullptr: nothing installed. Host code; defined in moby_pass.cpp (rac3_game).
#ifndef RAC3_PERF_SKIN_BATCH_H
#define RAC3_PERF_SKIN_BATCH_H

#include <cstdint>

namespace rac3::perf {

// (host) the loop starts on `work` (the vertex cache, 0x3f6ff0's a1)
extern void (*g_skin_batch_begin)(uint32_t work);
// (host) the loop's records are all skinned (before its scratchpad DMA wait and its registers put back)
extern void (*g_skin_batch_end)();

}  // namespace rac3::perf

#endif
