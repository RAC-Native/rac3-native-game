#pragma once
#include <game/lib/orig_regs.h>
#include <rac/moby/flag.h>
#include <rac/moby/hit_record.h>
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

// L1 443610 clears the vector inline and preserves v0.
inline void init_record(OrigRegs& r) {
    moby::hit_rec_init({r.w(R_A0)}, r.w(R_A1), r.w(R_A2), r.fa[0]);
}

// L1 443628
inline void directed_record(OrigRegs& r) {
    const auto direction = moby::hit_rec_direction(moby::HitRecord{r.w(R_A0)}, r.w(R_A1), r.w(R_A2), r.fa[0], r.w(R_A3));
    r.r[R_V0] = std::bit_cast<eer::Q128>(direction);
    r.set(R_V1, 1);
}

inline void take_hit(OrigRegs& r) {
    const auto hit = moby::moby_take_hit(Object(r.w(R_A0)), ring(), r.w(R_A1), r.w(R_A2) != 0);
    r.set(R_V0, hit.match);
    r.set(R_V1, hit.candidate);
    if (hit.candidate != 0xff) r.set(R_A3, hit.owner);
    r.set(R_T0, 0xff);
}

}  // namespace rac3::contact_bridge
