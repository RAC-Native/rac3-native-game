// The engine's vector and memory helpers (level 1's code; rac1-native-game's math/vecmath.h), generated in the unit level1 as
// its entries.
#ifndef RAC3_GAME_MATH_VECMATH_H
#define RAC3_GAME_MATH_VECMATH_H

#include <cstdint>

namespace rac3 {

// orig(level1): 0x0040bd58 — rac1 mem_copy128: `n` bytes copied a quadword at a time (lq / sq), at least one (hand-written:
// a0, a1, a2 and v1 changed, v0 kept)
void mem_copy128(uint32_t dst, uint32_t src, int32_t n);

}  // namespace rac3

#endif
