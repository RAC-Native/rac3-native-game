// The mobys in the level's grid, in groups and in sets, and their matrix and place: the engine's module `moby` (engine/docs/shared-moby.md)
// on the level in memory. The folded levels call it in place of their own routines (tools/codegen/gen/math.txt).
#ifndef RAC3_PERF_MOBYS_H
#define RAC3_PERF_MOBYS_H

#include <rac/moby/mobys.h>

#include <cstdint>

namespace rac3 {

namespace perf {
// RAC3's layout: level 1's addresses, on each level its own (with RAC3_LEVEL_MAPS=0 too: these are the game's routines, not the host's)
struct MobyLayout : moby::Rac3 {
    static uint32_t at(uint32_t address);
};
}  // namespace perf

using FoldMobys = moby::Mobys<perf::MobyLayout>;

}  // namespace rac3

extern template class rac3::moby::Mobys<rac3::perf::MobyLayout>;

#endif
