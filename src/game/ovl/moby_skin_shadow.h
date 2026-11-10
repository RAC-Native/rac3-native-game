// The moby skinning's shadow mesh (level 1's 0x3f6ff0, its tail from 0x3f7d48), ported by hand for the MRP's skinning
// replacement (src/mrp/moby_skin_mrp.h): a ring record with a shadow mesh (+0x14 non-zero) has its parts skinned by the CPU
// reference, then its shadow mesh by this, the routine's own code from the point its parts are done.
#ifndef RAC3_GAME_OVL_MOBY_SKIN_SHADOW_H
#define RAC3_GAME_OVL_MOBY_SKIN_SHADOW_H

#include <cstdint>

namespace rac3 {

// The routine's tail: the shadow data (its quadwords << 16 | its vertex count, the scratchpad's 0x1fd8 as the routine's start
// writes it) brought to the scratchpad from the record's end (0x1fd4), each of its batches' vertices skinned and lit on VU0
// (the programs at 0x111 / 0x121 / 0x12d, one start a vertex) and sent by fromSPR where the batch says. On entry the
// scratchpad and VU0 hold what the routine's parts leave (the variables 0x1fc0.., the record's light rows in VU0's vf25..vf31,
// VU0 not running). Returns the next record (the routine's v0). The registers it leaves are dead, as the replacement's.
uint32_t moby_skin_shadow_tail();

}  // namespace rac3

#endif
