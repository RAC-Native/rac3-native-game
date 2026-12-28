#pragma once
#include "translated_calls.h"
#include <rac/moby/init.h>
#include <rac/moby/spawn.h>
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

// 435f98 publishes at, v1 and the argument registers up through t2.
// The call to the frame selector only returns v0 and f0 to this caller.
struct InitCalls : TranslatedCalls {
    explicit InitCalls(OrigRegs& regs) : TranslatedCalls(regs) {}
    void clear(uint32_t p, uint32_t size) {
        args({p, 0, size});
        translated(0x40bba8, LV(0x00435f98) + 0x24, 0, false, Exchange::PreserveArgs);
    }
    void frames(Object m) {
        r.set(R_A0, m.address());
        r.set(R_V1, ee_read<uint32_t>(m.class_record() + 0x48));
        r.f0 = ee_read<float>(m.address() + 0x2c);
        translated(0x436350, LV(0x00435f98) + 0x1f4, 0, true, Exchange::PreserveArgs);
    }
};

inline void init(OrigRegs& r) {
    InitCalls calls(r);
    TranslatedCalls::Frame frame(calls, 32, 0, 2);
    const Object m(r.w(R_A0));
    const moby::ClassTables tables{LV(0x001e009c), LV(0x001fdc50), LV(0x001fd200),
                                   LV(0x001fd5c0), LV(0x001fda70), LV(0x001ffc50)};
    moby::moby_init(m, r.w(R_A1), tables, calls);
    const auto slot = ee_read<uint8_t>(m.address() + 0x22);
    r.set(R_T0, 0x7f80);
    r.set(R_T1, 0x7f);
    r.set(R_T2, slot);
    r.set(R_A2, 0x80);
    r.set64(R_A3, 0x0040404000000000ull);
    const auto model = m.class_record();
    if (!model) {
        const auto update = ee_read<uint32_t>(m.address() + 0x64);
        r.set(R_V0, update ? tables.fallback + 4 * slot : 7);
        r.set(R_V1, update);
        r.set(R_A0, tables.fallback);
        r.set(R_A1, 5);
        return;
    }
    r.set(R_AT, 0x3f800000);
    r.f0 = ee_read<float>(m.address() + 0x2c);
    r.set(R_V0, model);
    r.set(R_V1, ee_read<uint8_t>(m.address() + 0x7e));
    r.set(R_A0, ee_read<uint8_t>(model + 0x47));
    r.set(R_A1, model);
}

// L1 435e70. Unlike the fixed blocks, a nonzero request may fail
// independently of the object list. Keep the two failure paths distinct.
inline moby::SpawnPool pool() {
    return {{LV(0x001e00a0), LV(0x001dfbc0)}, LV(0x001e00a4), LV(0x001dffc0), 0};
}

struct SpawnCalls : TranslatedCalls {
    explicit SpawnCalls(OrigRegs& regs) : TranslatedCalls(regs) {}
    uint32_t reserve(Object m, uint32_t bytes) {
        r.set(R_V0, 0);
        r.set(R_V1, moby::reuse_frame(m));
        r.set(R_A0, bytes);
        return translated(0x438ce8, LV(0x435e70) + 0x7c, 0x7ffa, false, Exchange::PreserveArgs);
    }
    void init(Object m, uint32_t kind) {
        if (!r.w(R_S2)) r.set(R_V1, moby::reuse_frame(m));
        r.set(R_V0, ee_read<uint8_t>(m.address() + 0x20));
        args({m.address(), kind});
        translated(0x435f98, LV(0x435e70) + 0xa8, 0x7f2, true, Exchange::PreserveArgs);
    }
    void clear(uint32_t p, uint32_t size) {
        args({p, 0, size});
        translated(0x40bba8, LV(0x435e70) + 0xc0, 0x50, false, Exchange::PreserveArgs);
    }
    void exhausted() {
        if (ee_read<uint8_t>(LV(0x001d7b98)))
            translated(0x4388a8, LV(0x435e70) + 0x100, 0, false, Exchange::PreserveArgs);
    }
};

inline void spawn(OrigRegs& r) {
    SpawnCalls calls(r);
    TranslatedCalls::Frame frame(calls, 48, 0, 5);
    const auto slots = pool();
    const auto count = ee_read<uint32_t>(slots.available);
    r.move(R_S3, R_A0);
    r.move(R_S2, R_A1);
    r.set(R_A0, ee_read<uint32_t>(slots.end));
    const auto result = moby::moby_spawn<moby::Rac3>(r.w(R_S3), r.w(R_S2), slots, calls);
    if (result && count) r.set(R_AT, LVHI(0x001dffc0));
    r.set(R_V0, result);
}

// The scan leaves the first address past the tail and the last counted
// state in the caller's registers, even when no end marker was found.
inline void count_slots(OrigRegs& r) {
    const auto slots = pool();
    const auto first = ee_read<uint32_t>(slots.slots.first_dynamic);
    const auto scan = moby::moby_free_slots_count<moby::Rac3>(slots);
    r.set(R_V0, 0);
    r.set(R_V1, scan.end);
    r.set(R_A0, scan.next);
    r.set(R_A1, scan.past_end);
    if (first < scan.end) {
        r.set(R_A2, scan.end);
        r.set(R_A3, scan.frame);
        r.set(R_T0, 1);
    }
    if (scan.last_counted) {
        r.set(R_AT, (slots.available + 0x8000) & 0xffff0000u);
        r.set(R_V1, ee_read<uint8_t>(scan.last_counted + 0x20) ^ 0xff);
    }
}

}  // namespace rac3::lifetime_bridge
