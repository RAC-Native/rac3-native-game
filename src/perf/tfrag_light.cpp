// See tfrag_light.h.
#include <perf/tfrag_light.h>

#include <game/dispatch.h>
#include <game/level_map.h>
#include <perf/port_cmp.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

namespace rac3::perf::tfrag_light {

namespace {

constexpr uint32_t kLight = 0x004aec50u;   // (level 1's addresses: the level map's names)
constexpr uint32_t kNewMobys = 0x0045b1a8u;
constexpr uint32_t kWords = 0x700u / 4;    // the routine's size (the level map's copies: the same on every level)
// FNV-1a (64) of level 1's routine's words in EE memory normalised (norm_hash: the hash of the code, not the code)
constexpr uint64_t kHash = 0xce60476741603c02ull;
// the level's addresses the port reads (tfrag_light_hand.cpp: the instances' table's pointer, vf21's constant, the matrices,
// the point lights, the normals' table)
constexpr uint32_t kAddrs[] = {0x001e0f10u, 0x001d6cc0u, 0x001f17c0u, 0x001f1bc0u, 0x002bf5a0u};

int g_mode = 1;
uint64_t g_every = 1;
int g_check_level = -1;
bool g_log = false;
int g_notes = 0;
HookFn g_prev = nullptr, g_prev_new = nullptr;
uint64_t g_calls = 0, g_hand = 0, g_fallback = 0, g_old = 0, g_checked = 0, g_differ = 0, g_frame_calls = 0, g_load_calls = 0;
uint32_t g_gen = 0;
bool g_same = false;
struct Level {
    uint64_t hash = 0, calls = 0, hand = 0, checked = 0, differ = 0;
};
Level g_level[40];

// The routine's words hashed with what a relink changes made the same (M29a's world_cull.cpp norm_hash): the jumps' targets as
// offsets from the routine's start, the lui immediates and the immediates of the instructions whose base is a lui-built register
// or gp (a level address's halves, its offsets from the core's gp).
uint64_t norm_hash(uint32_t a, uint32_t words) {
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
        if (op == 2 || op == 3) {
            w = (w & 0xfc000000u) | ((((w & 0x03ffffffu) << 2) - (a & 0x0fffffffu)) & 0x03ffffffu);
            if (op == 3) dest = 31;
        } else if (op == 0x0f) {  // lui
            w &= 0xffff0000u;
            dest = static_cast<int>(rt);
            addr = true;
        } else if ((op >= 0x08 && op <= 0x0e) || op == 0x18 || op == 0x19 || (op >= 0x1a && op <= 0x2f) || op == 0x31 || op == 0x33 ||
                   op == 0x36 || op == 0x37 || op == 0x39 || op == 0x3e || op == 0x3f) {
            const bool store = (op >= 0x28 && op <= 0x2f) || op == 0x1f || op == 0x39 || op == 0x3e || op == 0x3f || op == 0x33 || op == 0x36 || op == 0x31;
            if (lui[rs] || rs == 28) {
                w &= 0xffff0000u;
                addr = op == 0x09 || op == 0x0d || op == 0x19;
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

// whether the routine in memory is level 1's and its addresses are mapped (once a level change)
bool here() {
    const uint32_t g = lv_generation();
    if (g != g_gen) {
        g_gen = g;
        const int ov = dispatch_overlay();
        const uint32_t a = lv_here() ? lv_addr(kLight) : 0;
        const uint64_t h = a != 0 ? norm_hash(a, kWords) : 0;
        int missing = 0;
        for (const uint32_t x : kAddrs)
            if (lv_addr(x) == 0) ++missing;
        g_same = a != 0 && missing == 0 && (kHash == 0 ? ov == 1 : h == kHash);
        if (ov >= 0 && ov < 40) g_level[ov].hash = h;
        std::fprintf(stderr, "[tlight] level %d: the routine at %08x, hash %016llx, %d addresses missing: %s\n", ov, a,
                     static_cast<unsigned long long>(h), missing, g_same ? "by hand" : "as before");
    }
    return g_same;
}

double now_ms(clockid_t c) {
    timespec ts;
    clock_gettime(c, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) / 1e6;
}
// (RAC3_LOAD_LOG, testing) a call timed
template <class F>
eer::TrRet timed(const char* what, uint64_t a0, F f) {
    if (!g_log) return f();
    const double w0 = now_ms(CLOCK_MONOTONIC), c0 = now_ms(CLOCK_THREAD_CPUTIME_ID);
    const eer::TrRet r = f();
    const double w = now_ms(CLOCK_MONOTONIC) - w0, c = now_ms(CLOCK_THREAD_CPUTIME_ID) - c0;
    if (c > 0.2) std::printf("[load] %s a0 %08x wall %.3f cpu %.3f ms\n", what, static_cast<uint32_t>(a0), w, c);
    return r;
}

// a call of the routine, the generated one given as `gen`
template <class Gen>
eer::TrRet light(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, Gen gen) {
    ++g_calls;
    if (g_mode == 0 || !here()) {
        ++g_old;
        return gen();
    }
    const int ov = dispatch_overlay();
    Level* lv = ov >= 0 && ov < 40 ? &g_level[ov] : nullptr;
    if (lv != nullptr) ++lv->calls;
    auto hand = [&]() {
        eer::TrRet o;
        if (tfrag_light_hand::run(a0, a1, a2, a3, t0, t1, t2, t3, f0, o)) {
            ++g_hand;
            if (lv != nullptr) ++lv->hand;
            return o;
        }
        ++g_fallback;
        return gen();
    };
    if (g_mode != 2 || g_calls % g_every != 0 || (g_check_level >= 0 && ov != g_check_level)) return hand();
    eer::TrRet out;
    const std::string d = port_check(gen, hand, out);
    ++g_checked;
    if (lv != nullptr) ++lv->checked;
    if (!d.empty()) {
        ++g_differ;
        if (lv != nullptr) ++lv->differ;
        if (g_notes++ < 40)
            std::fprintf(stderr, "[tlight] level %d call %llu (list %08x) differs:%s\n", ov, static_cast<unsigned long long>(g_calls),
                         static_cast<uint32_t>(a0), d.c_str());
    }
    return out;
}

// the hook point (a load's calls from the generated code)
eer::TrRet hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12,
                float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    auto gen = [&]() {
        return g_prev != nullptr ? g_prev(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                                 : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    };
    ++g_load_calls;
    return timed("tfrag_light", a0, [&] { return light(a0, a1, a2, a3, t0, t1, t2, t3, f0, gen); });
}

// (RAC3_LOAD_LOG, testing) the new mobys' first update, timed
eer::TrRet hook_new(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12,
                    float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    return timed("new_mobys", a0, [&] {
        return g_prev_new != nullptr ? g_prev_new(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                                     : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    });
}

}  // namespace

void install() {
    if (const char* e = std::getenv("RAC3_PERF_TFRAG_LIGHT")) g_mode = std::atoi(e);
    if (const char* e = std::getenv("RAC3_PERF_TFRAG_LIGHT_EVERY")) g_every = std::max<uint64_t>(1, std::strtoull(e, nullptr, 10));
    if (const char* e = std::getenv("RAC3_PERF_TFRAG_LIGHT_LEVEL")) g_check_level = std::atoi(e);
    if (const char* e = std::getenv("RAC3_LOAD_LOG")) g_log = std::atoi(e) != 0;
    if (g_log) {
        g_prev_new = dispatch_hook_of(kNewMobys);
        dispatch_set_hook(kNewMobys, &hook_new);
    }
    if (g_mode == 0 && !g_log) return;
    g_prev = dispatch_hook_of(kLight);
    dispatch_set_hook(kLight, &hook);
    if (g_mode != 0)
        std::printf("[tlight] tfrag's lighting 0x4aec50 by hand (%s)\n", g_mode == 2 ? "checked against the generated one" : "on");
}

eer::TrRet call(OrigRegs& r, uint32_t ra, uint32_t readback) {
    if (g_mode == 0 && !g_log) return r.tr(kLight, ra, readback);
    ++g_frame_calls;
    return r.hook(kLight, ra, readback);
}

void report() {
    if (g_calls == 0) return;
    std::string per;
    for (int l = 0; l < 40; ++l)
        if (g_level[l].calls != 0) {
            char t[96];
            std::snprintf(t, sizeof t, " l%d %llu/%llu/%llu", l, static_cast<unsigned long long>(g_level[l].hand),
                          static_cast<unsigned long long>(g_level[l].checked), static_cast<unsigned long long>(g_level[l].differ));
            per += t;
        }
    std::fprintf(stderr,
                 "[tlight] %llu calls (%llu the draw frame's, %llu the generated code's): %llu by hand, %llu fell back (VU0 busy), %llu as before; "
                 "%llu checked, %llu differ (per level hand/checked/differ:%s)\n",
                 static_cast<unsigned long long>(g_calls), static_cast<unsigned long long>(g_frame_calls),
                 static_cast<unsigned long long>(g_load_calls - std::min(g_load_calls, g_frame_calls)), static_cast<unsigned long long>(g_hand),
                 static_cast<unsigned long long>(g_fallback), static_cast<unsigned long long>(g_old), static_cast<unsigned long long>(g_checked),
                 static_cast<unsigned long long>(g_differ), per.empty() ? " -" : per.c_str());
    for (int l = 0; l < 40; ++l)
        if (g_level[l].hash != 0) std::fprintf(stderr, "[tlight]   level %d: hash %016llx\n", l, static_cast<unsigned long long>(g_level[l].hash));
}

}  // namespace rac3::perf::tfrag_light
