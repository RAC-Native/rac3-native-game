// See world_cull.h.
#include <perf/world_cull.h>

#include <game/dispatch.h>
#include <game/level_map.h>
#include <perf/port_cmp.h>
#include <perf/world_tie_rest_hand.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <string>
#include <utility>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac3 {

namespace perf::world_cull {

namespace {

int g_mode = 1;
uint64_t g_every = 1;
int g_check_level = -1;
int g_notes = 0;

struct Level {
    uint64_t hash = 0;
    uint64_t calls = 0, hand = 0, checked = 0, differ = 0;
};
using PassFn = bool (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float,
                        float, float, eer::TrRet&);
// a pass by hand: its hook point and cull (level 1's addresses: the level map's names), the cull's size (to the next function), the
// FNV-1a (64) of level 1's cull's words in EE memory normalised (norm_hash: the hash of the code, not the code), the addresses the
// port takes through the map, the callees it calls as the level's generated functions
struct Pass {
    const char* name;
    uint32_t pass, cull, words;
    uint64_t hash;
    const uint32_t* addrs;
    const int* naddrs;
    const uint32_t* callees;
    int ncallees;
    TrFn* callee_fns;
    PassFn port;
    HookFn prev = nullptr;
    uint64_t calls = 0, hand = 0, fallback = 0, old = 0, checked = 0, differ = 0;
    uint32_t gen = 0;
    bool same = false;
    Level lv[40];
};
constexpr uint32_t kShrubCallees[] = {0x0040bde0u, 0x004a1f88u};
constexpr uint32_t kTfragCallees[] = {0x0040c5d0u, 0x0040be90u, 0x0040c9b0u, 0x004c1ef0u, 0x004ada10u, 0x0040bde0u, 0x004adc98u};
constexpr uint32_t kTieCallees[] = {0x004af5e0u, 0x004b2aa0u, 0x004b0990u, 0x004b1d60u, 0x004afa28u};
Pass g_passes[] = {
    {"shrub", 0x004a2198u, 0x004a2200u, (0x004a3ad8u - 0x004a2200u) / 4, 0x238b8c44a4ef57d1ull, world_hand::kShrubAddrs, &world_hand::kShrubAddrCount,
     kShrubCallees, 2, world_hand::g_shrub_callee, &world_hand::shrub_pass},
    {"tfrag", 0x004adbc0u, 0x004adc98u, (0x004ae8a0u - 0x004adc98u) / 4, 0x505564b4985979ebull, world_hand::kTfragAddrs, &world_hand::kTfragAddrCount,
     kTfragCallees, 7, world_hand::g_tfrag_callee, &world_hand::tfrag_pass},
    {"tie", 0x004af6d0u, 0x004afa28u, (0x004b0964u - 0x004afa28u) / 4, 0x05c8913340927162ull, world_hand::kTieAddrs, &world_hand::kTieAddrCount,
     kTieCallees, 5, world_hand::g_tie_callee, &world_hand::tie_pass},
};
constexpr int kPasses = sizeof g_passes / sizeof g_passes[0];

// The routine's words hashed with what a relink changes made the same: the jumps' targets as offsets from the routine's start, the
// lui immediates and the immediates of the instructions whose base is a lui-built register or gp (a level address's halves, its
// offsets from the core's gp).
uint64_t norm_hash(uint32_t a, uint32_t words, bool jumps_level1 = false) {
    const uint8_t* p = static_cast<const uint8_t*>(ee_ram_ptr_read(a));
    if (p == nullptr || a + words * 4 > 0x02000000u) return 0;
    bool lui[32] = {};
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint32_t i = 0; i < words; ++i) {
        uint32_t w;
        std::memcpy(&w, p + 4 * i, 4);
        const uint32_t op = w >> 26, rs = (w >> 21) & 31, rt = (w >> 16) & 31;
        int dest = -1;
        bool addr = false;
        const uint32_t jt = ((a + 4 * i + 4) & 0xf0000000u) | ((w & 0x03ffffffu) << 2);
        if ((op == 2 || op == 3) && jumps_level1 && (jt < a || jt >= a + 4 * words)) {
            // (a target outside the routine as level 1's address of it: a callee each level lays out elsewhere)
            const uint32_t t1 = lv_level1(jt);
            w = (w & 0xfc000000u) | (((t1 != 0 ? t1 : 0x0ffffffcu) >> 2) & 0x03ffffffu);
            if (op == 3) dest = 31;
        } else if (op == 2 || op == 3) {
            w = (w & 0xfc000000u) | ((((w & 0x03ffffffu) << 2) - (a & 0x0fffffffu)) & 0x03ffffffu);
            if (op == 3) dest = 31;
        } else if (op == 0x0f) {  // lui
            w &= 0xffff0000u;
            dest = static_cast<int>(rt);
            addr = true;
        } else if ((op >= 0x08 && op <= 0x0e) || op == 0x18 || op == 0x19 || (op >= 0x1a && op <= 0x2f) || op == 0x31 || op == 0x33 ||
                   op == 0x36 || op == 0x37 || op == 0x39 || op == 0x3e || op == 0x3f) {
            const bool store = (op >= 0x28 && op <= 0x2f) || op == 0x1f || op == 0x39 || op == 0x3e || op == 0x3f || op == 0x33 || op == 0x36 || op == 0x31;
            if (lui[rs] || rs == 28) {  // (a lui-built base, or gp: the level's data moves under the core's gp)
                w &= 0xffff0000u;
                addr = op == 0x09 || op == 0x0d || op == 0x19;  // (addiu / ori / daddiu: the result an address too)
            }
            if (!store) dest = static_cast<int>(rt);
        } else if (op == 0 || op == 0x1c) {
            dest = static_cast<int>((w >> 11) & 31);
        } else if (op == 0x12 && (rs == 1 || rs == 2)) {
            dest = static_cast<int>(rt);
        }
        if (dest > 0) lui[dest] = addr;
        for (int k = 0; k < 4; ++k) h = (h ^ ((w >> (8 * k)) & 0xffu)) * 0x100000001b3ull;
    }
    return h;
}

// the level's generated function at a level-1 address (as its callers call it directly): the dispatcher's entry, taken by a hook
// set for the moment over a call from the host (dispatch_hook_call hands the hook the level's function)
TrFn g_taken = nullptr;
eer::TrRet take_hook(TrFn orig, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float,
                     float, float, float) {
    g_taken = orig;
    return eer::TrRet{0, 0.0f};
}
TrFn level_fn(uint32_t a1) {
    const HookFn was = dispatch_hook_of(a1);
    g_taken = nullptr;
    dispatch_set_hook(a1, &take_hook);
    (void)dispatch_hook_call(a1);
    dispatch_set_hook(a1, was);
    return g_taken;
}

// whether the cull in memory is level 1's (once a level change), its callees taken
bool here(Pass& p) {
    const uint32_t g = lv_generation();
    if (g != p.gen) {
        p.gen = g;
        const int ov = dispatch_overlay();
        const uint32_t a = lv_here() ? lv_addr(p.cull) : 0;
        const uint64_t h = a != 0 ? norm_hash(a, p.words) : 0;
        int missing = 0;
        for (int i = 0; i < *p.naddrs; ++i)
            if (lv_addr(p.addrs[i]) == 0) ++missing;
        bool callees = true;
        for (int i = 0; i < p.ncallees; ++i) {
            p.callee_fns[i] = a != 0 ? level_fn(p.callees[i]) : nullptr;
            callees = callees && p.callee_fns[i] != nullptr;
        }
        p.same = a != 0 && missing == 0 && h == p.hash && callees;
        if (ov >= 0 && ov < 40) p.lv[ov].hash = h;
        std::fprintf(stderr, "[wcull] level %d: the %s cull at %08x, hash %016llx, %d addresses missing: %s\n", ov, p.name, a,
                     static_cast<unsigned long long>(h), missing, p.same ? "by hand" : "as before");
    }
    return p.same;
}

template <int I>
eer::TrRet hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12,
                float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    Pass& p = g_passes[I];
    ++p.calls;
    auto before = [&]() {
        return p.prev != nullptr ? p.prev(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                                 : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    };
    if (g_mode == 0 || !here(p)) {
        ++p.old;
        return before();
    }
    const int ov = dispatch_overlay();
    Level* lv = ov >= 0 && ov < 40 ? &p.lv[ov] : nullptr;
    if (lv != nullptr) ++lv->calls;
    auto hand = [&]() {
        eer::TrRet o;
        if (p.port(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19, o)) {
            ++p.hand;
            if (lv != nullptr) ++lv->hand;
            return o;
        }
        ++p.fallback;
        return before();
    };
    if (g_mode != 2 || p.calls % g_every != 0 || (g_check_level >= 0 && ov != g_check_level)) return hand();
    // the check: the level's generated pass (its generated cull) and the port from the same state
    auto gen = [&]() { return orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19); };
    eer::TrRet out;
    const std::string d = port_check(gen, hand, out);
    ++p.checked;
    if (lv != nullptr) ++lv->checked;
    if (!d.empty()) {
        ++p.differ;
        if (lv != nullptr) ++lv->differ;
        if (g_notes++ < 40)
            std::fprintf(stderr, "[wcull] level %d: the %s pass call %llu differs:%s\n", ov, p.name, static_cast<unsigned long long>(p.calls), d.c_str());
    }
    return out;
}
template <int... I>
void install_hooks(std::integer_sequence<int, I...>) {
    ((g_passes[I].prev = dispatch_hook_of(g_passes[I].pass), dispatch_set_hook(g_passes[I].pass, &hook<I>)), ...);
}

}  // namespace

void install() {
    if (const char* e = std::getenv("RAC3_PERF_WORLD_CULL_HAND")) g_mode = std::atoi(e);
    if (const char* e = std::getenv("RAC3_PERF_WORLD_CULL_HAND_EVERY")) g_every = std::max<uint64_t>(1, std::strtoull(e, nullptr, 10));
    if (const char* e = std::getenv("RAC3_PERF_WORLD_CULL_HAND_LEVEL")) g_check_level = std::atoi(e);
    if (g_mode == 0) return;
    install_hooks(std::make_integer_sequence<int, kPasses>{});
    std::string names;
    for (const Pass& p : g_passes) names += std::string(names.empty() ? "" : ", ") + p.name;
    std::printf("[wcull] the world culls by hand: %s (%s)\n", names.c_str(), g_mode == 2 ? "checked against the generated ones" : "on");
}

void report() {
    world_hand::tie_rest_report();
    world_hand::tie_decide_report();
    if (g_mode == 0) return;
    for (const Pass& p : g_passes) {
        if (p.calls == 0) continue;
        std::string per;
        for (int l = 0; l < 40; ++l)
            if (p.lv[l].calls != 0) {
                char t[96];
                std::snprintf(t, sizeof t, " l%d %llu/%llu/%llu", l, static_cast<unsigned long long>(p.lv[l].hand), static_cast<unsigned long long>(p.lv[l].checked),
                              static_cast<unsigned long long>(p.lv[l].differ));
                per += t;
            }
        std::fprintf(stderr, "[wcull] %s: %llu calls: %llu by hand, %llu fell back (VU0 busy), %llu as before; %llu checked, %llu differ (per level hand/checked/differ:%s)\n",
                     p.name, static_cast<unsigned long long>(p.calls), static_cast<unsigned long long>(p.hand), static_cast<unsigned long long>(p.fallback),
                     static_cast<unsigned long long>(p.old), static_cast<unsigned long long>(p.checked), static_cast<unsigned long long>(p.differ),
                     per.empty() ? " -" : per.c_str());
        if (p.port == &world_hand::tie_pass)
            std::fprintf(stderr, "[wcull]   tie: %llu calls with the generated cull (VU0 busy at the cull)\n",
                         static_cast<unsigned long long>(world_hand::g_tie_cull_generated));
        if (p.port == &world_hand::tfrag_pass)
            std::fprintf(stderr, "[wcull]   tfrag: %llu calls with the generated cull (VU0 busy after the pass's callees)\n",
                         static_cast<unsigned long long>(world_hand::g_tfrag_cull_generated));
        for (int l = 0; l < 40; ++l)
            if (p.lv[l].hash != 0) std::fprintf(stderr, "[wcull]   %s level %d: hash %016llx\n", p.name, l, static_cast<unsigned long long>(p.lv[l].hash));
    }
}

}  // namespace perf::world_cull

uint64_t world_hand::code_hash(uint32_t a, uint32_t words) { return perf::world_cull::norm_hash(a, words, true); }

}  // namespace rac3
