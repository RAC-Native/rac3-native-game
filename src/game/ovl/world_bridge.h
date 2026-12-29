#pragma once
#include "translated_calls.h"
#include "vu0_macro.h"
#include <rac/moby/layout.h>
#include <rac/moby/world.h>

namespace rac3::world_bridge {

using Object = moby::Moby<moby::Rac3>;

// Live input and result registers differ even at calls of the same
// math helper. Keep them here with the return addresses.
struct Math {
    TranslatedCalls& calls;
    uint32_t scale_pc, scale_result;
    uint32_t copy_pc, copy_result, mul_pc, mul_result, rotate_pc;

    void basis(uint32_t src) {
        calls.args({calls.sp, src});
        calls.selective(0x40c8a0, copy_pc, 0xa, copy_result);
    }
    void multiply(uint32_t dst) {
        calls.args({dst, calls.sp, dst});
        calls.selective(0x40c9b0, mul_pc, 4, mul_result);
    }
    uint32_t translation(uint32_t dst) { return dst + 48; }
    void scale(uint32_t dst, uint32_t src, float k) {
        calls.args({dst, src});
        calls.r.fa[0] = k;
        calls.selective(0x40be90, scale_pc, 6, scale_result);
    }
    void rotate(uint32_t dst, uint32_t src) {
        calls.args({dst, dst, src});
        calls.selective(0x40c2d0, rotate_pc, 4, 0);
    }
    void add(uint32_t dst, uint32_t pos) {
        vu0m::lqc2(1, dst);
        vu0m::lqc2(2, pos);
        vu0m::add<vu0m::XYZ, 1, 1, 2>();
        vu0m::sqc2(dst, 1);
    }
};

inline constexpr uint32_t kPoseInputs = 0x83f0f00a;
template <bool point> void single(OrigRegs& r) {
    const auto base = point ? LV(0x00437698) : LV(0x00437600);
    const Object m(r.w(R_A0));
    const auto dst = r.w(R_A2);
    TranslatedCalls calls(r);
    TranslatedCalls::Frame frame(calls, 128, 80, 2);
    ee_write(calls.sp + 112, 0u);  // incoming f20 is local to this translation
    ee_write(calls.sp + 64, r.w(R_A1));
    r.f0 = moby::kJointScale;
    r.set(R_AT, eer::f2u(r.f0));
    auto evaluate = [&] {
        calls.args({m.address(), 1, calls.sp + 64, point ? calls.sp : dst});
        calls.selective(0x43ce28, base + 0x40, kPoseInputs, point ? 0xfc2 : 0xfca, true);
        return calls.sp + 48;
    };
    if constexpr (point) {
        Math ops{calls, base + 0x50, 0, 0, 0, 0, 0, base + 0x60};
        moby::moby_chain_point(m, ops, evaluate, dst);
    } else {
        Math ops{calls, base + 0x50, 2, base + 0x5c, 0, base + 0x6c, 0, 0};
        moby::moby_chain_world_one(m, ops, evaluate, dst);
    }
}

template <bool points> void list(OrigRegs& r) {
    const auto base = points ? LV(0x00437780) : LV(0x00437818);
    const Object m(r.w(R_A0));
    const auto n = r.w(R_A1), ids = r.w(R_A2), dst = r.w(R_A3);
    TranslatedCalls calls(r);
    TranslatedCalls::Frame frame(calls, points ? 48 : 128, points ? 0 : 64, points ? 3 : 5);
    ee_write(calls.sp + (points ? 32 : 112), 0u);
    r.set(R_AT, eer::f2u(moby::kJointScale));
    r.f0 = points ? moby::object_scale(m) : moby::kJointScale;
    auto evaluate = [&] {
        calls.args({m.address(), n, ids, dst});
        calls.selective(points ? 0x43ccd0 : 0x43ce28, base + (points ? 0x38 : 0x60), kPoseInputs,
                        points ? 0xfc2 : 0x100f82, true);
    };
    if constexpr (points) {
        Math ops{calls, base + 0x54, 2, 0, 0, 0, 0, base + 0x64};
        moby::moby_joint_positions(m, int32_t(n), ops, evaluate, [=](int i) { return dst + 16u * i; });
    } else {
        Math ops{calls, base + 0x98, 2, base + 0x4c, 0xa, base + 0x84, 0xc0, 0};
        moby::moby_chain_world(m, int32_t(n), ops, evaluate, [=](int i) { return dst + 64u * i; });
    }
}

}  // namespace rac3::world_bridge
