// AArch64 only (CMakeLists.txt puts this directory first on the include path there): the x86 intrinsics the hand-written SIMD
// of the game, the runtime and the engine includes, given by sse2neon. Always present: the CPU question answered yes.
#pragma once

#include <sse2neon.h>

#define __builtin_cpu_supports(feature) 1

// (and its prefetch, written in x86's assembly: the same request, a line to be written, as AArch64's)
__asm__(".macro prefetchw at:vararg\n prfm pstl1keep, \\at\n.endm\n");
