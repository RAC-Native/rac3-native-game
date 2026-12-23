// See mobys.h.
#include <perf/mobys.h>

#include <game/level_map.h>

#include <cstddef>
#include <iterator>

namespace rac3::perf {

// orig: (none) the last level's addresses kept: one compare a call. The game's thread only, as the routines
uint32_t MobyLayout::at(uint32_t address) {
    static constexpr uint32_t kAll[] = {kMobysPtr, kGrid, kBlocksUsed, kGroups, kLastGroup, kWalk, kRootTable};
    thread_local uint32_t generation = ~0u, here[std::size(kAll)];
    if (generation != lv_generation()) {
        for (std::size_t i = 0; i < std::size(kAll); ++i) here[i] = lv_addr_routine(kAll[i]);
        generation = lv_generation();
    }
    for (std::size_t i = 0; i < std::size(kAll); ++i)
        if (kAll[i] == address) return here[i];
    return lv_addr_routine(address);
}

}  // namespace rac3::perf

template class rac3::moby::Mobys<rac3::perf::MobyLayout>;
