#pragma once
#include <game/lib/orig_regs.h>
#include <rac/moby/flag.h>
#include <rac/moby/layout.h>
#include <rac/moby/lookup.h>

namespace rac3::contact_bridge {

using Object = moby::Moby<moby::Rac3>;

inline moby::HitRing ring() {
    return {LV(0x1eed00), LV(0x1eaa80) + 0x14};
}

inline void collision_flag(OrigRegs& r) {
    r.set(R_V0, moby::moby_coll_flag8(Object(r.w(R_A0))));
}

inline void take_hit(OrigRegs& r) {
    const auto hit = moby::moby_take_hit(Object(r.w(R_A0)), ring(), r.w(R_A1), r.w(R_A2) != 0);
    r.set(R_V0, hit.match);
    r.set(R_V1, hit.candidate);
    if (hit.candidate != 0xff) r.set(R_A3, hit.owner);
    r.set(R_T0, 0xff);
}

}  // namespace rac3::contact_bridge
