// See pose.h.
#include <perf/pose.h>

#include <game/dispatch.h>
#include <game/level_map.h>
#include <perf/vu0l.h>
#include <rac/anim/pose.h>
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
int g_check_level = -1;  // (RAC3_PERF_POSE_LEVEL: the check on that level only)
uint64_t g_calls = 0, g_old = 0, g_checked = 0, g_differ = 0;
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
                     g_same ? "the engine's" : "as before");
    }
    return g_same;
}

}  // namespace

void install() {
    if (const char* e = std::getenv("RAC3_PERF_POSE")) g_mode = std::atoi(e);
    if (const char* e = std::getenv("RAC3_PERF_POSE_EVERY")) g_every = std::max<uint64_t>(1, std::strtoull(e, nullptr, 10));
    if (const char* e = std::getenv("RAC3_PERF_POSE_LEVEL")) g_check_level = std::atoi(e);
    if (g_mode != 0) std::printf("[pose] the pose 0x439e00 by the engine (%s)\n", g_mode == 2 ? "checked against the generated one" : "on");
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
    const uint32_t job = r.w(R_A0);
    auto* joints = reinterpret_cast<math::Mat4*>(ee_get_scratchpad_base());  // where the skinning reads them
    if (g_mode != 2 || g_calls % g_every != 0 || (g_check_level >= 0 && ov != g_check_level)) {
        anim::pose_joints(job, joints);
        return {r.r[R_V0].lo, r.f0};  // (no one reads an answer: the caller takes the next record from the skinning)
    }
    const eer::TrRet o = r.tr(kPose, ra, readback);
    static math::Mat4 m[anim::kMaxJoints];
    const int32_t n = anim::pose_joints(job, m);
    ++g_checked;
    if (std::memcmp(m, joints, static_cast<size_t>(n) * sizeof m[0]) != 0) {
        ++g_differ;
        int32_t at = 0;
        while (std::memcmp(&m[at], &joints[at], sizeof m[0]) == 0) ++at;
        if (g_notes++ < 40)
            std::fprintf(stderr, "[pose] level %d call %llu (record %08x) differs from joint %d of %d on\n", ov, static_cast<unsigned long long>(g_calls), job,
                         at, n);
    }
    return o;
}

bool no_transfer() { return g_mode == 1 && g_same; }

void report() {
    if (g_calls == 0) return;
    std::fprintf(stderr, "[pose] %llu calls: %llu as before; %llu checked, %llu differ\n", static_cast<unsigned long long>(g_calls),
                 static_cast<unsigned long long>(g_old), static_cast<unsigned long long>(g_checked), static_cast<unsigned long long>(g_differ));
    for (int l = 0; l < 40; ++l)
        if (g_level[l].calls != 0 || g_level[l].hash != 0)
            std::fprintf(stderr, "[pose]   level %d: hash %016llx, %llu by the engine\n", l, static_cast<unsigned long long>(g_level[l].hash),
                         static_cast<unsigned long long>(g_level[l].calls));
}

}  // namespace rac3::perf::pose
