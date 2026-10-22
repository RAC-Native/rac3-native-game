// Shared helpers of the oracle (ovl_oracle.cpp and its per-batch files batch_*.cpp): test areas, the random
// generator (one sequence for the whole run), RAM writers, check(). docs/oracle.md.
#ifndef RAC3_TESTS_OVL_ORACLE_H
#define RAC3_TESTS_OVL_ORACLE_H

#include "oracle_env.h"

#include <game/common.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <random>
#include <vector>

namespace rac3::oracle {

constexpr uint32_t T = TEST_AREA + 0x1000;   // tables / lists
constexpr uint32_t T2 = TEST_AREA + 0x2000;
constexpr uint32_t OUT = TEST_AREA + 0x3000;

inline std::mt19937 rng(20261020);
inline uint32_t R() { return static_cast<uint32_t>(rng()); }
inline int32_t ri(int32_t lo, int32_t hi) { return std::uniform_int_distribution<int32_t>(lo, hi)(rng); }
inline float rf(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); }
inline bool coin() { return (R() & 1) != 0; }
inline uint32_t u(int32_t v) { return static_cast<uint32_t>(v); }

inline void w8(uint32_t a, uint32_t v) { ee_write<uint8_t>(a, static_cast<uint8_t>(v)); }
inline void w16(uint32_t a, uint32_t v) { ee_write<uint16_t>(a, static_cast<uint16_t>(v)); }
inline void w32(uint32_t a, uint32_t v) { ee_write<uint32_t>(a, v); }
inline void wf(uint32_t a, float v) { ee_write<float>(a, v); }
inline void wrand(uint32_t a, int words) { for (int i = 0; i < words; ++i) w32(a + 4 * u(i), R()); }
inline uint64_t r32(uint32_t v) { return v; }
inline uint64_t rf32(float v) { return fbits(v); }

inline int g_fail = 0;
inline int g_batch = 1, g_only_batch = 0;  // `ovl_oracle --batch N` runs only that batch

// One port checked against the original at `orig`: n cases, each from gen(), the whole of EE RAM, the scratchpad and the
// return value compared.
inline void check(const char* name, uint32_t orig, int n, Ret ret, const std::function<Args()>& gen,
                  const std::function<uint64_t(const Args&)>& port, uint32_t ignore_word = 0, uint32_t ignore_word2 = 0) {
    if (g_only_batch != 0 && g_only_batch != g_batch) return;
    if (const char* only = std::getenv("ORACLE_ONLY"); only != nullptr && std::strcmp(only, name) != 0) return;
    if (!check_fn(name, orig, n, ret, gen, port, Scope::FullRam, ignore_word, ignore_word2)) ++g_fail;
}

inline void skip_check(const char* name, uint32_t orig, const char* why) {
    if (g_only_batch != 0 && g_only_batch != g_batch) return;
    std::printf("%-26s 0x%08x  skipped (%s)\n", name, orig, why);
}

inline constexpr int N = 40;
using A = const Args&;

// A random WAD stream (batch 1's encoder: every token kind, several 8 KB blocks) and the bytes it decodes to.
struct Stream {
    std::vector<uint8_t> bytes;  // header included
    std::vector<uint8_t> plain;
};
Stream make_stream(uint32_t plain_target);
constexpr uint32_t SRC = 0x01c00000u;  // where the batches put a random stream (free RAM)
constexpr uint32_t DST = 0x01d00000u;  // and its output

// The batches (one file each, batch_<N>.cpp), in order.
void batch_1();
void batch_2();
void batch_3();
void batch_4();

}  // namespace rac3::oracle

#endif
