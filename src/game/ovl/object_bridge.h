#pragma once
#include "animation_bridge.h"
#include <game/hand_ports.h>
#include "colour_bridge.h"
#include "chain_bridge.h"
#include "world_bridge.h"
#include "contact_bridge.h"
#include "lifetime_bridge.h"
#include <rac/moby/properties.h>

namespace rac3::object_bridge {

using Object = moby::Moby<moby::Rac3>;

inline void class_test(OrigRegs& r) {
    r.set(R_V0, moby::moby_is_class_0x47(Object(r.w(R_A0))));
}

inline void copy_hero_color(OrigRegs& r) {
    const uint32_t slot = LV(0x1a71a0);
    const uint32_t hero = ee_read<uint32_t>(slot);
    r.set(R_V0, (slot + 0x8000) & 0xffff0000);
    r.set(R_V1, hero);
    r.set64(R_A1, moby::moby_copy_hero_color(Object(r.w(R_A0)), Object(hero)));
}

struct Entry {
    uint32_t addr;
    const char* name;
    HookFn hook;
};
// Level 1. The getter preserves the upper halves of at and v1.
inline constexpr Entry kEntries[] = {
    {0x4ea1d8, "moby_is_class_0x47", &port_hook<class_test, 1, 0>},
    {0x4475d0, "moby_copy_hero_color", &port_hook<copy_hero_color, 1, 0>},
    {0x423db8, "moby_seq_relocate", &port_hook<animation_bridge::relocate, 1, 0>},
    {0x4435e8, "moby_coll_flag8", &port_hook<contact_bridge::collision_flag, 1, 0>},
    {0x443610, "hit_rec_init", &port_hook<contact_bridge::init_record, 1, 1u << R_V0>},
    {0x443628, "hit_rec_direction", &port_hook<contact_bridge::directed_record, 1, 1u << R_V1>},
    {0x444358, "moby_take_hit", &port_hook<contact_bridge::take_hit, 1, 0x188>},
    {0x435de0, "moby_free_slots_count", &port_hook<lifetime_bridge::count_slots, 1, 0xa>},
    {0x435e70, "moby_spawn", &port_hook<lifetime_bridge::spawn, 1, 0x8000700a>},
    {0x435f98, "moby_init", &port_hook<lifetime_bridge::init, 1, 0xe>},
    {0x436220, "moby_retire", &port_hook<lifetime_bridge::retire, 1, 0x8300f00a>},
    {0x437108, "moby_anim_rec_start", &port_hook<animation_bridge::start, 1, 0x03f0f00a>},
    {0x437600, "moby_chain_world_one", &port_hook<world_bridge::single<false>, 1, 0x03f0ffda>},
    {0x437698, "moby_chain_point", &port_hook<world_bridge::single<true>, 1, 0x03f0ffda>},
    {0x437780, "moby_joint_positions", &port_hook<world_bridge::list<true>, 1, 0x03f0fffa>},
    {0x437818, "moby_chain_world", &port_hook<world_bridge::list<false>, 1, 0x03e0fffa>},
    {0x43ce28, "moby_chain_matrices", &port_hook<chain_bridge::pose<moby::ChainOutput::Matrix>, 1, chain_bridge::kLive>},
    {0x43ccd0, "moby_joint_positions_local", &port_hook<chain_bridge::pose<moby::ChainOutput::Position>, 1, chain_bridge::kLive>},
    {0x441ba0, "moby_set_anim", &port_hook<animation_bridge::select_animation, 1, 1u << R_V1>},
    {0x436350, "moby_anim_frames", &port_hook<animation_bridge::frames, 1, 1u << R_V1>},
    {0x438968, "palette_blend", &port_hook<colour_bridge::palette, 1, (1u << R_AT) | (1u << R_V1)>},
    {0x4388e8, "moby_set_color_packed", &port_hook<colour_bridge::packed, 1, 0>},
    {0x438908, "moby_set_color_hi", &port_hook<colour_bridge::set_high, 1, 0>},
    {0x438938, "moby_get_color_hi", &port_hook<colour_bridge::get_high, 1, (1u << R_AT) | (1u << R_V1)>},
};

inline void install() {
    for (const auto& entry : kEntries)
        if (!hand_ports::generated(entry.name)) dispatch_set_hook(entry.addr, entry.hook);
}

}  // namespace rac3::object_bridge
