// The helpers every port uses: the EE's loads and stores by their MIPS names and its stack (the engine's), the game's $gp.
#pragma once

#include <rac/ps2/ee_common.h>

namespace rac3 {

// the game's $gp (the first record's REGINFO, docs/reversing/memory_map.md): gp-relative addresses are written GP - k
inline constexpr uint32_t GP = 0x001dc8b0u;

}  // namespace rac3
