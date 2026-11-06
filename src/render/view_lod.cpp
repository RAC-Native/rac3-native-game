// Level of Detail (view_lod.h). Host code.
#include <render/view_lod.h>

#include <game/level_map.h>
#include <game/common.h>
#include <game/dispatch.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdlib>

namespace rac3::mrpw {

namespace {
std::atomic<float> g_scale{1.0f};

bool ram(uint32_t a) { return a != 0 && a < 0x02000000u; }
float lwf(uint32_t a) { return std::bit_cast<float>(lw(a)); }
void swf(uint32_t a, float v) { sw(a, std::bit_cast<uint32_t>(v)); }
// a distance times s, at most `far` (the distances that make bands keep their order: Maximum is x16, not one value for all)
float scaled(float d, float s, float far) { return std::min(d * s, far); }
uint32_t scaled_u(uint32_t d, float s, uint32_t far) {
    const double v = static_cast<double>(d) * static_cast<double>(s);
    return v > static_cast<double>(far) ? far : static_cast<uint32_t>(v);
}
constexpr float kMax = 16.0f;  // (Maximum)

constexpr float kFar = 1.0e5f;  // (units: past every level's far plane)

// tfrag: the bands' distances, then the bands and the morph's terms made again from them (0x4ad818, as the projection's set-up runs it)
void patch_tfrag(float s) {
    for (uint32_t k = 0; k < 3; ++k) swf(LV(0x001e0f20) + 4 * k, scaled(lwf(LV(0x001e0f20) + 4 * k), s, 0x100000 / 1024.0f));  // (x 1024: integers)
    dispatch_tr(LV(0x004ad818), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
}
// tie: the classes' LOD distances, their instances' draw distance bytes (x 16 units), the pass's maximum
void patch_tie(float s, float sd) {
    if (sd != 1.0f) sw(LV(0x001e0f94), scaled_u(lw(LV(0x001e0f94)), sd, 0xff0));
    const uint32_t n = lw(LV(0x001e0f50)), inst = lw(LV(0x001e0f54));
    for (uint32_t c = 0; c < n && c < 4096; ++c) {
        const uint32_t r = lw(LV(0x0023c580) + 4 * c);
        if (!ram(r)) continue;
        for (uint32_t k = 0; k < 3; ++k) swf(r + 0x10 + 4 * k, scaled(lwf(r + 0x10 + 4 * k), s, kFar));
        if (!ram(inst) || sd == 1.0f) continue;
        const uint32_t first = lw(r + 0x20), m = lhu(r + 0x3e);
        for (uint32_t i = 0; i < m && i < 0x10000; ++i) {
            const uint32_t a = inst + 0x20 * (first + i) + 0x1c;
            if (!ram(a)) break;
            sb(a, scaled_u(lbu(a), sd, 0xff));
        }
    }
}
// shrub: the instances' draw distances, their far variants' switch, the pass's maximum
void patch_shrub(float s, float sd) {
    if (sd != 1.0f) swf(LV(0x001e0e58), scaled(lwf(LV(0x001e0e58)), sd, kFar));
    const uint32_t n = lw(LV(0x001e0e40));
    for (uint32_t c = 0; c < n && c < 4096; ++c) {
        const uint32_t r = lw(LV(0x002384f0) + 4 * c);
        if (!ram(r)) continue;
        const uint32_t b = lw(r + 0x18), m = lhu(r + 0x16);
        if (!ram(b)) continue;
        if (sd != 1.0f)
            for (uint32_t i = 0; i < m && i < 0x10000; ++i) swf(b + 0x20 * i + 0x10, scaled(lwf(b + 0x20 * i + 0x10), sd, kFar));
        if (lw(r + 0x1c) == 0) continue;
        if (s >= kMax) {  // (Maximum: the shrub itself at any distance)
            sw(r + 0x1c, 0);
            continue;
        }
        for (uint32_t i = 0; i < m && i < 0x10000; ++i) sb(b + 0x20 * i + 0x17, scaled_u(lbu(b + 0x20 * i + 0x17), s, 0xff));
    }
}
// the mobys: their draw distances (the minimum with the draw loop's maximum) and far models' distances
void patch_moby(float s, float sd) {
    if (sd != 1.0f) sw(LV(0x001e00d0), scaled_u(lw(LV(0x001e00d0)), sd, 0x7fff));
    uint32_t m = lw(LV(0x001e009c));
    for (int k = 0; k < 4096 && ram(m); ++k, m += 0x100) {
        if (lbu(m + 0x20) == 0xff) break;
        if (lw(m + 0x24) == 0) continue;  // (no class loaded: the game's distances)
        const int32_t d = lh(m + 0x32);
        if (d > 0 && sd != 1.0f) sh(m + 0x32, scaled_u(static_cast<uint32_t>(d), sd, 0x7fff));
        sb(m + 0x62, scaled_u(lbu(m + 0x62), s, 0xff));
    }
}
}  // namespace

float view_lod_scale(int lod) {
    switch (lod) {
    case 25: return 2.0f;
    case 50: return 4.0f;
    case 75: return 8.0f;
    case 100: return kMax;
    default: return 1.0f;
    }
}
void view_lod_set(float scale) { g_scale.store(scale, std::memory_order_relaxed); }
float view_lod() { return g_scale.load(std::memory_order_relaxed); }

void view_lod_patch(float s) {
    if (s == 1.0f || !lv_here()) return;  // (level 1, or a level with a map: src/game/level_map.h)
    // (testing) RAC3_LOD_PARTS: the parts scaled (bits: 1 tfrag, 2 tie, 4 shrub, 8 the mobys; all by default); RAC3_LOD_DRAW=<x>: the
    // draw distances too, by x (1 by default: the frame's packet has room for the game's own count of instances and mobys only - the
    // passes drop what does not fit, the moby pass the mobys at its list's end, the hero among them)
    static const int parts = std::getenv("RAC3_LOD_PARTS") != nullptr ? std::atoi(std::getenv("RAC3_LOD_PARTS")) : 15;
    static const float sd = std::getenv("RAC3_LOD_DRAW") != nullptr ? static_cast<float>(std::atof(std::getenv("RAC3_LOD_DRAW"))) : 1.0f;
    if (parts & 1) patch_tfrag(s);
    if (parts & 2) patch_tie(s, sd);
    if (parts & 4) patch_shrub(s, sd);
    if (parts & 8) patch_moby(s, sd);
}

}  // namespace rac3::mrpw
