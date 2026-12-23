#include "stage_ends.h"

#include <game/common.h>
#include <game/dispatch.h>
#include <game/level_map.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <vector>

namespace rac3::mrpw {

namespace {
constexpr uint32_t kHero = 0x001a4c60;  // (his place, in every image)
constexpr uint32_t kBackground = 0x001e785c;  // (docs/lighting.md)
float lwf(uint32_t a) { return std::bit_cast<float>(lw(a)); }

// Where a stage ends, from a height up (to the level's next row): along the picture's right axis, and how far from the camera the layer is
// that ends there (measured in the pictures at RAC3_STAGE_AT's places, and from the ground's own vertices). The levels with a backdrop
// behind everything (31..34) have no ends to see.
struct End {
    int level;
    float from, left, left_far, right, right_far;
};
constexpr End kEnds[] = {
    {30, -1000, 48.5f, 27.9f, 900.9f, 14}, {30, 112, 803, 14, 879, 14},
    {35, -1000, 33, 26, 285.7f, 18.5f}, {35, 90, 119.4f, 18.5f, 290.8f, 18.5f}, {35, 105, 222.4f, 18.5f, 290.8f, 18.5f},
    {35, 120, 260.6f, 18.5f, 296.8f, 18.5f}, {35, 135, 260.6f, 18.5f, 302.5f, 18.5f}, {35, 150, 260.6f, 18.5f, 317.9f, 18.5f},
    {35, 195, 286.9f, 18.5f, 317.9f, 18.5f}, {35, 225, 278.3f, 18.5f, 333.2f, 18.5f}, {35, 285, 278.3f, 18.5f, 411.4f, 18.5f},
    {35, 300, 278.3f, 18.5f, 487, 18.5f}, {35, 315, 296, 18.5f, 576, 18.5f}, {35, 330, 363.6f, 18.5f, 578.8f, 18.5f},
    {35, 345, 410.5f, 18.5f, 578.8f, 18.5f}, {35, 360, 506, 18.5f, 578.8f, 18.5f}, {35, 375, 531.6f, 18.5f, 578.8f, 18.5f},
    {36, -1000, 97.9f, 14, 457.1f, 14.3f},
};

// Where the camera at `u`, `z` goes for this row: the wide picture between the ends, or around their middle when it is wider than the
// stage. Where the 4:3 picture (`tx`) is already past an end, its own side is the limit: the hero stays in the picture.
float row_place(const End& e, float u, float tx, float widen) {
    const float lo = std::min(e.left, u - e.left_far * tx) + e.left_far * tx * widen, hi = std::max(e.right, u + e.right_far * tx) - e.right_far * tx * widen;
    return lo > hi ? (lo + hi) * 0.5f : std::clamp(u, lo, hi);
}

// The rows over the picture's height, each by the part of it that it takes: the camera moves smoothly from one to the next
float stage_place(int level, float u, float z, float tx, float widen) {
    constexpr float kHalf = 9;
    float sum = 0, all = 0;
    for (std::size_t i = 0; i < std::size(kEnds); ++i) {
        const End& e = kEnds[i];
        if (e.level != level || u < e.left || u > e.right) continue;
        const float top = i + 1 < std::size(kEnds) && kEnds[i + 1].level == level ? kEnds[i + 1].from : 1000.0f;
        const float part = std::min(top, z + kHalf) - std::max(e.from, z - kHalf);
        if (part > 0) sum += part * row_place(e, u, tx, widen), all += part;
    }
    return all > 0 ? sum / all : u;
}

// testing: RAC3_STAGE_AT="<along>:<height>,...": the drawn camera at each of these places for 40 frames, in the log
struct Places {
    std::vector<std::array<float, 2>> at;
    Places() {
        const char* e = std::getenv("RAC3_STAGE_AT");
        for (float x, z; e != nullptr && std::sscanf(e, "%f:%f", &x, &z) == 2; e = std::strchr(e, ',') != nullptr ? std::strchr(e, ',') + 1 : nullptr)
            at.push_back({x, z});
    }
};
}  // namespace

StageCamera::StageCamera(float tx, float widen) {
    const int level = dispatch_overlay();
    if (level < 30 || level > 36) return;
    const uint32_t cam = LV(0x001e2a40), side = LV(0x001e2a70);  // (the camera's place; its left axis)
    float right[3], u = 0;
    for (int i = 0; i < 3; ++i) right[i] = -lwf(side + 4 * i), u += right[i] * lwf(cam + 4 * i);
    float d = 0;
    float up = 0;
    static const Places places;
    if (!places.at.empty()) {
        static uint32_t n = 0;
        const std::size_t k = std::min<std::size_t>(n / 40, places.at.size() - 1);
        d = places.at[k][0] - u, up = places.at[k][1] - lwf(cam + 8);
        if (n++ % 40 == 0)
            std::printf("[stage] level %d place %zu: the game's camera %.2f %.2f %.2f, right %.3f %.3f %.3f, the drawn one at %.2f, height %.2f, tangent %.4f x %.3f\n", level, k,
                        lwf(cam), lwf(cam + 4), lwf(cam + 8), right[0], right[1], right[2], places.at[k][0], places.at[k][1], tx, widen);
    } else if (widen > 1.0f) {
        d = stage_place(level, u, lwf(cam + 8), tx, widen) - u;
        // (the hero no nearer to the picture's side than this: at the very end a strip past the stage stays, black)
        constexpr float kHeroSide = 0.85f;
        float hero = 0, far2 = 0;  // along the right axis, and from the camera's plane (the axis is level: the stages are seen from the front)
        for (int i = 0; i < 3; ++i) hero += right[i] * lwf(kHero + 4 * i);
        for (int i = 0; i < 2; ++i) far2 += (lwf(kHero + 4 * i) - lwf(cam + 4 * i)) * (lwf(kHero + 4 * i) - lwf(cam + 4 * i));
        const float half = kHeroSide * tx * widen * std::sqrt(std::max(0.0f, far2 - (hero - u) * (hero - u)));
        d = std::clamp(d, std::min(0.0f, hero - half - u), std::max(0.0f, hero + half - u));
    }
    const bool ends = widen > 1.0f && std::any_of(std::begin(kEnds), std::end(kEnds), [&](const End& e) { return e.level == level; });
    if (!ends && d == 0 && up == 0) return;
    moved_ = true;
    for (int i = 0; i < 3; ++i) {
        put(i, cam + 4 * i, std::bit_cast<uint32_t>(lwf(cam + 4 * i) + right[i] * d + (i == 2 ? up : 0.0f)));
        // (the background's colour, r g b: black beside a stage narrower than the picture, level 35's is a grey never seen in 4:3)
        put(3 + i, LV(kBackground) + 4 * i, ends ? 0 : lw(LV(kBackground) + 4 * i));
    }
}

bool StageCamera::own_place(uint32_t* to) const {
    if (!moved_) return false;
    for (int i = 0; i < 3; ++i) to[i] = std::bit_cast<uint32_t>(std::bit_cast<float>(words_[i].own) * 1024.0f);  // (the draw loop's units)
    to[3] = lw(words_[0].at + 12);
    return true;
}

void StageCamera::zones(void (*make)(), uint32_t* own) {
    if (!moved_) return make();
    const uint32_t mask = LV(0x001ea8c0);
    for (int i = 0; i < 3; ++i) sw(words_[i].at, words_[i].own);
    make();
    for (uint32_t i = 0; i < 32; ++i) own[i] = zones_own_[i] = lw(mask + 4 * i);
    for (int i = 0; i < 3; ++i) sw(words_[i].at, words_[i].set);
    make();
    for (uint32_t i = 0; i < 32; ++i) sw(mask + 4 * i, zones_set_[i] = lw(mask + 4 * i) | zones_own_[i]);
    zones_made_ = true;
}

void StageCamera::back() {
    if (!moved_) return;
    moved_ = false;
    for (uint32_t i = 0; zones_made_ && i < 32; ++i) {
        const uint32_t at = LV(0x001ea8c0) + 4 * i;
        if (lw(at) == zones_set_[i]) sw(at, zones_own_[i]);
    }
    for (const Word& w : words_)
        if (lw(w.at) == w.set) sw(w.at, w.own);
}

void StageCamera::put(int i, uint32_t at, uint32_t value) {
    words_[i] = {at, lw(at), value};
    sw(at, value);
}

StageCamera::~StageCamera() { back(); }

}  // namespace rac3::mrpw
