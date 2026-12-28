#pragma once
#include <array>
#include <cstdlib>
#include <initializer_list>
#include <game/lib/orig_regs.h>
#include <rac/ps2/dispatch_replace.h>

namespace rac3 {

// A pointer port must keep the original per overlay for the checker.
template <uint32_t Address> struct OverlayPort {
    // The level's own copy of the class entry, before the pointer override.
    inline static std::array<TrFn, kFrontAgain> originals{};
    static eer::TrRet entry(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3,
                            float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
        return dispatch_hook(Address, originals[dispatch_overlay()], a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16,
                             f17, f18, f19);
    }

    static void install(HookFn hook) {
        // The checker can wrap this hook after installation. Normal play enters it directly.
        dispatch_set_hook(Address, hook);
        auto install = [](uint32_t addr, int level) {
            originals.at(level) = dispatch_replace_tr(addr, level, entry);
            if (!originals[level]) std::abort();
        };
        install(Address, 1);
        for (int i = 0; i < lvmap::kLevelTableCount; ++i) {
            const auto& table = lvmap::kLevelTables[i];
            for (int j = 0; j < table.ncopies; ++j) {
                if (table.copies[j].a1 == Address) {
                    install(table.copies[j].an, table.level);
                    break;
                }
            }
        }
    }
};

// Temporary ABI for ports calling translated children. Only the port knows
// the call sites, register liveness and frame sizes.
struct TranslatedCalls {
    OrigRegs& r;
    uint32_t sp;
    explicit TranslatedCalls(OrigRegs& regs) : r(regs), sp(ee_stack_ptr()) {}
    // Each adapter owns its transient EE frame. The behaviour itself is
    // stateless.
    struct Frame {
        TranslatedCalls& c;
        EeFrame frame;
        uint32_t parent;
        int offset, count;
        Frame(TranslatedCalls& calls, int size, int base, int n) : c(calls), frame(size), parent(c.sp), offset(base), count(n) {
            c.sp = frame.sp;
            for (int i = 0; i < n; ++i)
                frame.save(base + 8 * i, c.r.r[R_S0 + i]);
            frame.save(base + 8 * n, c.r.r[R_RA]);
        }
        ~Frame() {
            for (int i = 0; i < count; ++i)
                c.r.set64(R_S0 + i, ee_read<uint64_t>(c.sp + offset + 8 * i));
            c.r.set64(R_RA, ee_read<uint64_t>(c.sp + offset + 8 * count));
            c.sp = parent;
            c.r.set(R_SP, parent);
        }
    };
    void args(std::initializer_list<uint32_t> words) {
        int i = R_A0;
        for (auto word : words)
            r.set(i++, word);
    }

    eer::TrRet invoke(uint32_t addr, bool hook = false) {
        const auto dispatch = hook ? dispatch_hook_call : dispatch_tr;
        return dispatch(addr, r.r[R_A0].lo, r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo, r.r[R_T1].lo, r.r[R_T2].lo,
                        r.r[R_T3].lo, r.f0, r.fa[0], r.fa[1], r.fa[2], r.fa[3], r.fa[4], r.fa[5], r.fa[6], r.fa[7]);
    }
    // Some generated callers publish only the live inputs of a math
    // helper. Keep the rest of the exchange intact across the call.
    void selective(uint32_t fn, uint32_t ra, uint32_t inputs, uint32_t outputs, bool hook = false) {
        std::array<eer::Q128, 32> saved;
        for (int i = 1; i < 32; ++i)
            if (!(inputs & (1u << i))) saved[i] = eer::g_xr[i];
        r.call(ra, outputs, [&] {
            for (int i = 1; i < 32; ++i)
                if (!(inputs & (1u << i))) eer::g_xr[i] = saved[i];
            return invoke(hook ? fn : lv_addr(fn), hook);
        });
    }
    enum class Exchange { Publish, PreserveArgs };
    uint32_t translated(uint32_t fn, uint32_t ra, uint32_t mask, bool hook, Exchange exchange) {
        if (exchange == Exchange::Publish) {
            if (hook)
                r.hook(fn, ra, mask);
            else
                r.tr(fn, ra, mask);
        } else {
            // a0..t3 travel as arguments. Their exchange slots stay live across
            // the call, including native group iterators and collision queries.
            std::array<eer::Q128, 8> saved;
            for (int i = 0; i < 8; ++i)
                saved[i] = eer::g_xr[R_A0 + i];
            r.call(ra, mask, [&] {
                for (int i = 0; i < 8; ++i)
                    eer::g_xr[R_A0 + i] = saved[i];
                return invoke(hook ? fn : lv_addr(fn), hook);
            });
        }
        return r.w(R_V0);
    }
};

} // namespace rac3
