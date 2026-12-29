#pragma once
#include "translated_calls.h"
#include <rac/moby/chains.h>
#include <rac/moby/layout.h>

namespace rac3::chain_bridge {

// Both callers retain their own registers across the masked evaluation.
// Only the return values come back through the call.
inline constexpr uint32_t kLive = 0x83f0f00a;

template <moby::ChainOutput output> void pose(OrigRegs& r) {
    constexpr bool points = output == moby::ChainOutput::Position;
    const auto object = moby::Moby<moby::Rac3>(r.w(R_A0));
    const int32_t count = int32_t(r.w(R_A1));
    const moby::JointMask mask(LV(0x001fccc0));
    const auto ra = r.r[R_RA].lo;
    const auto result = moby::moby_chain_matrices<output>(object, count, r.w(R_A2), r.w(R_A3), mask,
        [&](auto, auto, moby::ChainSelection selected) {
            r.set(R_AT, 0xff);
            r.set(R_V0, selected.highest + 1);
            r.set(R_V1, mask.address() + 0x80 + (count > 0 ? count : 1));
            r.set(R_A1, mask.address());
            r.set(R_A2, selected.empty ? -1 : 0);
            r.set(R_A3, selected.last);
            r.set(R_T0, mask.address() + selected.last);
            r.r[R_T6] = eer::pmaxw(r.r[R_T6], r.r[R_A3]);
            r.set(R_T6, mask.address() + selected.highest);
            r.set(R_T7, mask.address());
            r.set(R_T8, selected.table);
            TranslatedCalls calls(r);
            const uint32_t next = (points ? LV(0x0043ccd0) : LV(0x0043ce28)) + 0xe8;
            calls.translated(0x43cf90, next, 0, false, TranslatedCalls::Exchange::PreserveArgs);
        });
    r.set(R_AT, uint32_t(count) - result.count);
    r.set(R_V0, result.destination);
    r.set(R_V1, mask.address() + 0x80 + result.count);
    r.set(R_A0, result.source);
    const int rows = points ? 1 : 4;
    for (int i = 0; i < rows; ++i) r.r[R_A1 + i] = eer::lq(result.destination + i * 16);
    r.set(R_T6, 0x70000000);
    for (int i = R_S4; i <= R_S7; ++i) r.r[i].hi = 0;
    r.r[R_RA] = eer::Q128{ra, 0};
}

}  // namespace rac3::chain_bridge
