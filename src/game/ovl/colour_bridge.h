#pragma once
#include <game/lib/orig_regs.h>
#include <rac/moby/colour.h>
#include <rac/moby/palette.h>

namespace rac3::colour_bridge {

inline auto field(const OrigRegs& r) {
    return moby::Moby<moby::ObjectFields>(r.w(R_A0)).colour();
}

inline void packed(OrigRegs& r) {
    const auto parts = moby::moby_set_color_packed(field(r), r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo);
    r.set64(R_A1, parts.first);
    r.set64(R_A3, parts.second);
    r.set64(R_T0, parts.third);
    r.set64(R_V0, parts.word());
}

inline void publish_high(OrigRegs& r, moby::ColourParts parts) {
    r.set64(R_A1, parts.first);
    r.set64(R_A2, parts.second);
    r.set64(R_A3, parts.third);
    r.set64(R_V0, parts.word());
}

inline void set_high(OrigRegs& r) {
    const auto parts = moby::moby_set_color_hi(field(r), r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo);
    publish_high(r, parts);
}

inline void get_high(OrigRegs& r) {
    const auto hi = moby::moby_get_color_hi(field(r));
    hi.store(r.w(R_A1), r.w(R_A2), r.w(R_A3));
    r.set64(R_A0, hi.word);
    r.set(R_AT, hi.first());
    r.set(R_V0, hi.second());
    r.set(R_V1, hi.third());
}

inline void palette(OrigRegs& r) {
    const uint32_t table = LV(0x001f17c0);
    const auto sample = moby::palette_blend(field(r), table, 16, vu0::global().st, [] {}, r.r[R_V1].hi);
    eer::sqc2_(r.w(R_A1), 1);
    r.set(R_AT, sample.first);
    r.set(R_V0, sample.second);
    r.set(R_V1, sample.weight);
    r.set64(R_A0, sample.colour);
    r.set(R_A2, table);
}

}  // namespace rac3::colour_bridge
