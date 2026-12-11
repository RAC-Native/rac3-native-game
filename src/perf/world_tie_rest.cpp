// See world_tie_rest_hand.h: the switch and the per-level check of the tie pass's remaining routines by hand.
// Host code (no address of the game is declared here).
#include <perf/world_tie_rest_hand.h>

#include <game/level_map.h>

#include <cstdio>
#include <cstdlib>

namespace rac3::world_hand {

namespace {
// level 1's hashes of the routines that have their own copy (size != 0), in kTieRestRoutines' order (0: not known yet - the run
// prints them on level 1, to be written here)
constexpr uint64_t kLevel1Hash[] = {0xf8b49716fd69a281ull, 0x03f37022e2331d29ull, 0x9faa2924d66fe2e0ull, 0xb90ca16a76f96163ull, 0x041d7e6d3fbd2924ull, 0x1df2aa8e10fc43a8ull, 0x6b40e5fff46e175full, 0x041d7e6d3fbd2924ull, 0x1df2aa8e10fc43a8ull, 0x041a3c6d3fba8327ull, 0x33309268f3fd6472ull, 0x2b7ae7cb433b0afbull, 0x6fc0054b2f9d0a9eull};
uint32_t g_gen = 0;
bool g_here = false;
uint64_t g_levels_hand = 0, g_levels_not = 0;
}  // namespace

bool tie_rest_on() {
    static const bool on = std::getenv("RAC3_PERF_TIE_REST_HAND") != nullptr && std::atoi(std::getenv("RAC3_PERF_TIE_REST_HAND")) != 0;
    return on;
}

bool tie_rest_here() {
    const uint32_t g = lv_generation();
    if (g == g_gen) return g_here;
    g_gen = g;
    g_here = false;
    if (!lv_here()) return false;
    int missing = 0;
    for (int i = 0; i < kTieRestAddrCount; ++i)
        if (lv_addr(kTieRestAddrs[i]) == 0 && ++missing <= 8) std::fprintf(stderr, "[tie rest] level %d lacks %08x\n", dispatch_overlay(), kTieRestAddrs[i]);
    constexpr int kKnown = sizeof kLevel1Hash / sizeof kLevel1Hash[0];
    bool same = missing == 0;
    int k = 0;
    for (int i = 0; i < kTieRestRoutineCount; ++i) {
        const TieRestRoutine& r = kTieRestRoutines[i];
        if (r.size == 0) continue;
        const uint32_t a = lv_addr(r.a1);
        const uint64_t h = a != 0 ? code_hash(a, r.size / 4) : 0;
        const uint64_t want = k < kKnown ? kLevel1Hash[k] : 0;
        if (want == 0 || h != want) {
            same = false;
            std::fprintf(stderr, "[tie rest] level %d: routine %08x (here %08x): hash 0x%016llxull%s\n", dispatch_overlay(), r.a1, a, static_cast<unsigned long long>(h),
                         want == 0 ? "" : ", not level 1's");
        }
        ++k;
    }
    g_here = same;
    (same ? g_levels_hand : g_levels_not) += 1;
    std::fprintf(stderr, "[tie rest] level %d: %d addresses missing, the routines %s\n", dispatch_overlay(), missing, same ? "by hand" : "as generated");
    return g_here;
}

TrFn tie_rest_fn(uint32_t a1) {
    for (int i = 0; i < kTieRestRoutineCount; ++i)
        if (kTieRestRoutines[i].a1 == a1) return kTieRestRoutines[i].fn;
    return nullptr;
}

void tie_rest_report() {
    if (tie_rest_on())
        std::fprintf(stderr, "[tie rest] levels by hand %llu, as generated %llu\n", static_cast<unsigned long long>(g_levels_hand),
                     static_cast<unsigned long long>(g_levels_not));
}

}  // namespace rac3::world_hand
