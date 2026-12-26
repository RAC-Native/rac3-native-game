#pragma once
#include <game/lib/orig_regs.h>
#include <rac/moby/animation.h>
#include <rac/moby/layout.h>

namespace rac3::animation_bridge {

using Object = moby::Moby<moby::Rac3>;

// orig: L1 0x00436350
inline void frames(OrigRegs& r) {
    const auto p = moby::moby_anim_frames(Object(r.w(R_A0)), LV(0x001f4bc0));
    r.set64(R_T0, r.r[R_A0].lo);
    r.set(R_V0, p.second_entry);
    r.set(R_V1, p.second);
    r.set(R_A0, p.second_slot);
    r.set(R_A1, p.second_offset);
    if (!p.captured) {
        r.set(R_A2, p.first_offset);
        r.set(R_A3, p.first);
    }
}

}  // namespace rac3::animation_bridge
