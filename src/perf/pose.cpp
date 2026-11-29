// See pose.h.
#include <perf/pose.h>

#include <game/dispatch.h>
#include <game/level_map.h>
#include <perf/port_cmp.h>
#include <perf/vu0l.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac3::perf::pose {

namespace {

constexpr uint32_t kPose = 0x00439e00u;  // (level 1's address: the level map's name for it)
constexpr uint32_t kWords = 0xcf4u / 4;  // the routine's size (the level map's copies: the same on every level)
// FNV-1a (64) of level 1's routine's words in EE memory, its jumps' targets made offsets (the hash of the code, not the code)
constexpr uint64_t kHash = 0xd8552ced58005d44ull;

int g_mode = 1;
uint64_t g_every = 1;
int g_check_level = -1;  // (RAC3_PERF_POSE_HAND_LEVEL: the check on that level only)
uint64_t g_calls = 0, g_hand = 0, g_fallback = 0, g_old = 0, g_checked = 0, g_differ = 0;
uint32_t g_gen = 0;
bool g_same = false;
int g_notes = 0;
struct Level {
    uint64_t hash = 0;
    uint64_t calls = 0;
};
Level g_level[40];

uint64_t hash_at(uint32_t a) {
    const uint8_t* p = static_cast<const uint8_t*>(ee_ram_ptr_read(a));
    if (p == nullptr || a + kWords * 4 > 0x02000000u) return 0;
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint32_t i = 0; i < kWords; ++i) {
        uint32_t w;
        std::memcpy(&w, p + 4 * i, 4);
        if ((w >> 26) == 2 || (w >> 26) == 3)  // (j / jal: the target as an offset from the routine's start, the relink's only change)
            w = (w & 0xfc000000u) | ((((w & 0x03ffffffu) << 2) - (a & 0x0fffffffu)) & 0x03ffffffu);
        for (int k = 0; k < 4; ++k) h = (h ^ ((w >> (8 * k)) & 0xffu)) * 0x100000001b3ull;
    }
    return h;
}

// whether the routine in memory is level 1's (once a level change)
bool here() {
    const uint32_t g = lv_generation();
    if (g != g_gen) {
        g_gen = g;
        const int ov = dispatch_overlay();
        const uint32_t a = lv_here() ? lv_addr(kPose) : 0;
        const uint64_t h = a != 0 ? hash_at(a) : 0;
        g_same = a != 0 && (kHash == 0 ? ov == 1 : h == kHash);
        if (ov >= 0 && ov < 40) g_level[ov].hash = h;
        std::fprintf(stderr, "[pose] level %d: the routine at %08x, hash %016llx: %s\n", ov, a, static_cast<unsigned long long>(h),
                     g_same ? "the hand port" : "as before");
    }
    return g_same;
}

}  // namespace

void install() {
    if (const char* e = std::getenv("RAC3_PERF_POSE_HAND")) g_mode = std::atoi(e);
    if (const char* e = std::getenv("RAC3_PERF_POSE_HAND_EVERY")) g_every = std::max<uint64_t>(1, std::strtoull(e, nullptr, 10));
    if (const char* e = std::getenv("RAC3_PERF_POSE_HAND_LEVEL")) g_check_level = std::atoi(e);
    if (g_mode != 0) std::printf("[pose] the pose 0x439e00 by hand (%s)\n", g_mode == 2 ? "checked against the generated one" : "on");
}

eer::TrRet call(OrigRegs& r, uint32_t ra, uint32_t readback) {
    ++g_calls;
    if (g_mode == 0 || !here()) {
        ++g_old;
        if (vu0l::pose_on()) return vu0l::pose(r, ra, readback);
        return r.tr(kPose, ra, readback);
    }
    const int ov = dispatch_overlay();
    if (ov >= 0 && ov < 40) ++g_level[ov].calls;
    return r.call(ra, readback, [&] {
        auto gen = [&]() {
            return dispatch_tr(ov > 1 ? lv_addr(kPose) : kPose, r.r[R_A0].lo, r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo, r.r[R_T1].lo,
                               r.r[R_T2].lo, r.r[R_T3].lo, r.f0, r.fa[0], r.fa[1], r.fa[2], r.fa[3], r.fa[4], r.fa[5], r.fa[6], r.fa[7]);
        };
        auto hand = [&]() {
            eer::TrRet o;
            if (pose_hand::run(r.r[R_A0].lo, r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo, r.r[R_T1].lo, r.r[R_T2].lo, r.r[R_T3].lo, r.f0, o)) {
                ++g_hand;
                return o;
            }
            ++g_fallback;
            return gen();
        };
        if (g_mode != 2 || g_calls % g_every != 0 || (g_check_level >= 0 && ov != g_check_level)) return hand();
        eer::TrRet out;
        const std::string d = port_check(gen, hand, out);
        ++g_checked;
        if (!d.empty()) {
            ++g_differ;
            if (g_notes++ < 40)
                std::fprintf(stderr, "[pose] level %d call %llu (record %08x) differs:%s\n", ov, static_cast<unsigned long long>(g_calls),
                             static_cast<uint32_t>(r.r[R_A0].lo), d.c_str());
        }
        return out;
    });
}

void report() {
    if (g_calls == 0) return;
    std::fprintf(stderr, "[pose] %llu calls: %llu by hand, %llu fell back (VU0 busy), %llu as before; %llu checked, %llu differ\n",
                 static_cast<unsigned long long>(g_calls), static_cast<unsigned long long>(g_hand), static_cast<unsigned long long>(g_fallback),
                 static_cast<unsigned long long>(g_old), static_cast<unsigned long long>(g_checked), static_cast<unsigned long long>(g_differ));
    for (int l = 0; l < 40; ++l)
        if (g_level[l].calls != 0 || g_level[l].hash != 0)
            std::fprintf(stderr, "[pose]   level %d: hash %016llx, %llu by hand\n", l, static_cast<unsigned long long>(g_level[l].hash),
                         static_cast<unsigned long long>(g_level[l].calls));
}

}  // namespace rac3::perf::pose
