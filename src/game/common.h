// The helpers every port uses: the EE's loads and stores by their MIPS names (on EE memory, at the original's
// addresses), the game's $gp, and a stack frame in EE memory for the buffers a function keeps on its stack.
#pragma once

#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace rac3 {

// the game's $gp (the first record's REGINFO, docs/reversing/memory_map.md): gp-relative addresses are written GP - k
inline constexpr uint32_t GP = 0x001dc8b0u;

inline uint32_t lbu(uint32_t a) { return ee_read<uint8_t>(a); }
inline int32_t lb(uint32_t a) { return ee_read<int8_t>(a); }
inline uint32_t lhu(uint32_t a) { return ee_read<uint16_t>(a); }
inline int32_t lh(uint32_t a) { return ee_read<int16_t>(a); }
inline uint32_t lw(uint32_t a) { return ee_read<uint32_t>(a); }
inline uint64_t ld(uint32_t a) { return ee_read<uint64_t>(a); }
inline void sb(uint32_t a, uint32_t v) { ee_write<uint8_t>(a, static_cast<uint8_t>(v)); }
inline void sh(uint32_t a, uint32_t v) { ee_write<uint16_t>(a, static_cast<uint16_t>(v)); }
inline void sw(uint32_t a, uint32_t v) { ee_write<uint32_t>(a, v); }
inline void sd(uint32_t a, uint64_t v) { ee_write<uint64_t>(a, v); }

// orig: (helper) the EE stack: a function's stack frame (a generated function's prologue, a hand-written port's buffers
// it hands on by EE address) is a block taken from the top of EE RAM (the game's thread's stack, below 32 MB), freed in
// reverse order and cleared (no leftovers for an uninitialised read); ee_stack_ptr() is the current sp. One stack for
// the generated and the hand-written code: a generated callee's sp is its caller's.
inline uint32_t& ee_stack_ptr() {
    static uint32_t sp = 0x02000000u - 0x1000u;
    return sp;
}
inline uint32_t ee_stack_alloc(uint32_t n) { return ee_stack_ptr() -= (n + 15u) & ~15u; }
inline void ee_stack_free(uint32_t n) {
    const uint32_t m = (n + 15u) & ~15u;
    for (uint32_t i = 0; i < m;) {
        const uint32_t a = ee_stack_ptr() + i, k = std::min(m - i, 0x1000u - (a & 0xfffu));
        std::memset(ee_ram_ptr_write(a, k), 0, k);
        i += k;
    }
    ee_stack_ptr() += m;
}

}  // namespace rac3
