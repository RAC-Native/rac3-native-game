#pragma once
#include "translated_calls.h"
#include <game/lib/orig_regs.h>
#include <rac/moby/anim_record.h>
#include <rac/moby/animation.h>
#include <rac/moby/set_anim.h>
#include <rac/moby/relocate.h>
#include <rac/moby/layout.h>

namespace rac3::animation_bridge {

using Object = moby::Moby<moby::Rac3>;

// L1 423db8. No general registers exchanged beyond the return value.
inline void relocate(OrigRegs& r) {
    moby::moby_seq_relocate(r.w(R_A0), r.w(R_A1));
    r.set(R_V0, 0);
}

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

// orig: L1 0x00437108, first step 0x00436d30.
inline void start(OrigRegs& r) {
    TranslatedCalls calls(r);
    TranslatedCalls::Frame frame(calls, 16, 0, 0);
    const auto publish = [&](moby::AnimationStart s) {
        r.set(R_AT, 0x3f800000);
        r.set(R_V0, s.sequence);
        r.set(R_V1, s.key);
        r.f0 = s.rate;
    };
    const bool step = r.r[R_T1].lo != 0;
    const auto result = moby::moby_anim_rec_start(Object(r.w(R_A0)), moby::AnimationRecord(r.w(R_A1)),
        r.w(R_A2), r.w(R_A3), int32_t(r.w(R_T0)), step, [&](auto, auto state) {
            publish(state);
            calls.translated(0x436d30, LV(0x437108) + 0x58, 0, false, TranslatedCalls::Exchange::PreserveArgs);
        });
    if (!step) publish(result);
}

// orig: L1 0x00441ba0. This caller does not read the frame
// selector's volatile registers back from the exchange.
inline void select_animation(OrigRegs& r) {
    TranslatedCalls calls(r);
    TranslatedCalls::Frame frame(calls, 32, 0, 2);
    const auto result = moby::moby_set_anim(Object(r.w(R_A0)), r.w(R_A1), int64_t(r.r[R_A2].lo), LV(0x001f4bc0));
    r.move(R_A3, R_A1);
    r.set(R_A2, result.sequence);
    r.set(R_A1, result.slot);
    r.set(R_A0, result.root);
    r.set(R_V1, result.sequence);
    r.set(R_V0, result.slot);
    r.f0 = result.time;
}

}  // namespace rac3::animation_bridge
