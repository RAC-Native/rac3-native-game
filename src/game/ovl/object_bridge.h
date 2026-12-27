#pragma once
#include "animation_bridge.h"
#include "colour_bridge.h"

namespace rac3::object_bridge {

struct Entry {
    uint32_t addr;
    const char* name;
    HookFn hook;
};
// Level 1. The getter preserves the upper halves of at and v1.
inline constexpr Entry kEntries[] = {
    {0x437108, "moby_anim_rec_start", &port_hook<animation_bridge::start, 1, 0x03f0f00a>},
    {0x441ba0, "moby_set_anim", &port_hook<animation_bridge::select_animation, 1, 1u << R_V1>},
    {0x436350, "moby_anim_frames", &port_hook<animation_bridge::frames, 1, 1u << R_V1>},
    {0x438968, "palette_blend", &port_hook<colour_bridge::palette, 1, (1u << R_AT) | (1u << R_V1)>},
    {0x4388e8, "moby_set_color_packed", &port_hook<colour_bridge::packed, 1, 0>},
    {0x438908, "moby_set_color_hi", &port_hook<colour_bridge::set_high, 1, 0>},
    {0x438938, "moby_get_color_hi", &port_hook<colour_bridge::get_high, 1, (1u << R_AT) | (1u << R_V1)>},
};

inline void install() {
    for (const auto& entry : kEntries) dispatch_set_hook(entry.addr, entry.hook);
}

}  // namespace rac3::object_bridge
