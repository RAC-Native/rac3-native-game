// The C library of the game's executable (newlib's R5900 build, linked into the core: 0x116f80..0x13d420,
// docs/reversing/memory_map.md section 2): the functions the ported code calls, on EE memory (the strings are EE
// addresses).
//
// Their code is generated from the game's own (tools/codegen, the unit libc_string: assets/generated/src/game/lib/
// libc_string.cpp, made by ./setup.sh from your disc, never in the repository). These declarations are hand-written and
// the generators read them: the `// orig:` address names the original, the signature gives the registers (integer
// parameters in a0..a3, the result in v0), and other generated code calls them through it.
#ifndef RAC3_GAME_LIB_LIBC_H
#define RAC3_GAME_LIB_LIBC_H

#include <cstdint>

namespace rac3 {

// orig: 0x0011b610 — strcmp(s1, s2): the difference of the first differing bytes, read unsigned (lbu), 0 when the
// strings are equal. newlib's R5900 strcmp: when both addresses are 16-aligned it compares quadwords (lq, psubw) until
// one holds a zero byte (the test (x - 0x0101..01) & ~x & 0x8080..80 on 16 bytes: psubb, pnor, pand), when both are
// 8-aligned doublewords (ld) with the same test, then bytes (lb) up to the difference or the end. A leaf (no calls).
// Callers: 9, among them main 0x13b330 (0x13b398: argv[i] against "gooey", 0x1d4d98) and 0x126824, 0x12a184 .. 0x12a1cc,
// 0x39caf8 .. 0x39cb44.
int32_t libc_strcmp(uint32_t s1, uint32_t s2);

// orig: 0x0011b9a0 — strncmp(s1, s2, n): as strcmp, over at most n bytes; 0 when n is 0 (0x11b9a0: bne a2,zero ..., jr ra
// with v0 = 0). The same quadword / doubleword / byte steps as strcmp, n counted down by 16, 8 and 1. A leaf.
// Callers: 3: main 0x13b330 (0x13b374: argv[i] against "BOPT=", 0x1d4d90, n = 5; on 0, parse_bopt 0x13b208 on
// argv[i] + 5), 0x39cb5c, 0x39cb78.
int32_t libc_strncmp(uint32_t s1, uint32_t s2, uint32_t n);

}  // namespace rac3

#endif
