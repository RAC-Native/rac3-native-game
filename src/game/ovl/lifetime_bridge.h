#pragma once
#include "translated_calls.h"
#include <rac/moby/layout.h>
#include <rac/moby/lifetime.h>

namespace rac3::lifetime_bridge {

using Object = moby::Moby<moby::Rac3>;

// 436220 owns the EE frame and the live exchange across these three calls.
struct RetireCalls : TranslatedCalls {
    // The folded grid and unlink functions return the exchange slot for
    // v0. Only unlink publishes a new value there. The pool release
    // returns a local result and leaves this slot alone.
    eer::Q128 grid_result = eer::g_xr[R_V0];
    explicit RetireCalls(OrigRegs& regs) : TranslatedCalls(regs) {}
    moby::NodePool node_pool() {
        const auto first = ee_read<uint32_t>(LV(0x001e00b0));
        r.set(R_V1, first);
        return {first, ee_read<uint32_t>(LV(0x001e00b4))};
    }
    void release(uint32_t p) {
        r.set(R_A0, p);
        translated(0x438e58, LV(0x00436220) + 0x74, 0x1eea, false, Exchange::PreserveArgs);
    }
    void unlink(Object m, uint32_t node) {
        r.set(R_V0, node);
        grid_result = r.r[R_V0];
        args({m.address(), node});
        translated(0x4373d8, LV(0x00436220) + 0x88, 0x48, false, Exchange::PreserveArgs);
    }
    void move_grid(Object m, uint32_t rect, uint32_t) {
        r.r[R_V0] = grid_result;
        args({m.address(), rect});
        translated(0x439330, LV(0x00436220) + 0xb8, 1u << R_V0, false, Exchange::PreserveArgs);
    }
};

inline void retire(OrigRegs& r) {
    RetireCalls calls(r);
    TranslatedCalls::Frame frame(calls, 16, 0, 1);
    r.move(R_S0, R_A0);
    moby::moby_retire(Object(r.w(R_A0)), {LV(0x001e00a0), LV(0x001dfbc0)}, calls);
}

}  // namespace rac3::lifetime_bridge
