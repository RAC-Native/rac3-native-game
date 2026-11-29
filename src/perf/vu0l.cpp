// See vu0l.h.
#include <perf/vu0l.h>

#include <game/dispatch.h>
#include <game/level_map.h>
#include <host/ee_run_state.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_hw_observe.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace rac3 {

namespace vu0l {
namespace {

int g_mode = 1;           // RAC3_PERF_VU0L
uint64_t g_every = 1;     // RAC3_PERF_VU0L_EVERY
int g_check_level = -1;   // RAC3_PERF_VU0L_LEVEL
// (the check: 1 inside the generated function's run, 2 inside the copy's: a hook met there runs that one, unchecked)
thread_local int t_in = 0;

// the roots, by level 1's address (the pose, [0], is called by moby_pass.cpp; the others are hook points)
constexpr uint32_t kAddrs[] = {0x00439e00, 0x00437b48, 0x004a0830, 0x004af6d0, 0x004a2198, 0x004adbc0, 0x00405768, 0x0045e810, 0x00402830};
constexpr size_t kN = sizeof kAddrs / sizeof kAddrs[0];
constexpr int kLevels = 40;  // (the overlays' numbers: 1..36)

struct Root {  // a root on a level
    uint32_t addr = 0;
    int level = 0;
    TrFn copy = nullptr;  // (nullptr: the level has no copy of it: the generated function)
    TrFn raw = nullptr;   // (the copy's own function, as a copy calling the hook point hands it on)
    TrFn gen = nullptr;   // (the unit's, as its callers hand it on: the check's original)
    uint64_t calls = 0, checked = 0, differ = 0;
};
Root g_roots[kLevels][kN];
HookFn g_prev[kN] = {};
int g_notes = 0;

struct Snap {
    std::vector<uint8_t> ram, spr;
    host::EeRunState st;
    eer::TrRet ret{};
};
void take(Snap& s, const eer::TrRet& ret) {
    s.ram.assign(ee_get_ram_base(), ee_get_ram_base() + 0x02000000u);
    s.spr.assign(ee_get_scratchpad_base(), ee_get_scratchpad_base() + 0x4000);
    host::ee_run_save(s.st);
    s.ret = ret;
}
std::string compare(const Snap& a, const Snap& b) {
    std::string d;
    char t[160];
    for (uint32_t o = 0; o < 0x02000000u && d.size() < 400; o += 16)
        if (std::memcmp(&a.ram[o], &b.ram[o], 16) != 0) {
            uint32_t e = o;
            while (e < 0x02000000u && std::memcmp(&a.ram[e], &b.ram[e], 16) != 0) e += 16;
            std::snprintf(t, sizeof t, " ram %06x..%06x;", o, e);
            d += t;
            o = e;
        }
    for (uint32_t o = 0; o < 0x4000 && d.size() < 600; o += 16)
        if (std::memcmp(&a.spr[o], &b.spr[o], 16) != 0) {
            std::snprintf(t, sizeof t, " spr %04x;", o);
            d += t;
        }
    const VUState &x = a.st.vu0.st, &y = b.st.vu0.st;
    for (int i = 0; i < 32; ++i)
        if (std::memcmp(&x.vf[static_cast<size_t>(i)], &y.vf[static_cast<size_t>(i)], 16) != 0) {
            std::snprintf(t, sizeof t, " vf%d;", i);
            d += t;
        }
    if (std::memcmp(&x.acc, &y.acc, 16) != 0) d += " acc;";
    if (x.vi != y.vi) d += " vi;";
    if (std::memcmp(&x.q, &y.q, 4) != 0 || std::memcmp(&x.i, &y.i, 4) != 0 || std::memcmp(&x.r, &y.r, 4) != 0 || std::memcmp(&x.p, &y.p, 4) != 0)
        d += " q/i/r/p;";
    if (x.macflag != y.macflag || x.statusflag != y.statusflag || x.clipflag != y.clipflag) {
        std::snprintf(t, sizeof t, " flags %x/%x/%x vs %x/%x/%x;", x.macflag, x.statusflag, x.clipflag, y.macflag, y.statusflag, y.clipflag);
        d += t;
    }
    if (std::memcmp(x.mem.data(), y.mem.data(), 4096) != 0) d += " vu0 mem;";
    if (a.st.vu0.run.running() != b.st.vu0.run.running()) d += " vu0 running;";
    for (int i = 1; i < 32; ++i)
        if (std::memcmp(&a.st.xr[i], &b.st.xr[i], 16) != 0) {
            std::snprintf(t, sizeof t, " xr%d;", i);
            d += t;
        }
    if (a.st.sp != b.st.sp || a.st.sa != b.st.sa) d += " sp/sa;";
    if (a.ret.v0 != b.ret.v0 || std::memcmp(&a.ret.f0, &b.ret.f0, 4) != 0) d += " result;";
    return d;
}

template <typename Orig, typename Copy>
eer::TrRet run(Root& rt, Orig orig, Copy copy) {
    ++rt.calls;
    if (t_in == 1) return orig();
    if (t_in == 2 || g_mode != 2 || rt.calls % g_every != 0 || (g_check_level >= 0 && rt.level != g_check_level)) return copy();
    // the check: both from the same state
    static const std::array<uint32_t, 15> regs = {0x1000d000, 0x1000d010, 0x1000d020, 0x1000d030, 0x1000d080, 0x1000d400, 0x1000d410, 0x1000d420,
                                                  0x1000d430, 0x1000d480, 0x10009000, 0x10009010, 0x10009020, 0x10009030, 0x1000e010};
    host::EeRunState st0;
    host::ee_run_save(st0);
    const std::vector<uint8_t> ram0(ee_get_ram_base(), ee_get_ram_base() + 0x02000000u);
    const std::vector<uint8_t> spr0(ee_get_scratchpad_base(), ee_get_scratchpad_base() + 0x4000);
    Snap a, b;
    std::array<uint32_t, 15> ha{}, hb{};
    t_in = 1;
    eer::TrRet ra = orig();
    t_in = 0;
    for (size_t i = 0; i < regs.size(); ++i) ha[i] = hw_read32(regs[i]);
    take(a, ra);
    std::memcpy(ee_get_ram_base(), ram0.data(), ram0.size());  // (inside a journal: the pages it saved hold these bytes already)
    std::memcpy(ee_get_scratchpad_base(), spr0.data(), spr0.size());
    host::ee_run_restore(st0);
    t_in = 2;
    eer::TrRet rb = copy();
    t_in = 0;
    for (size_t i = 0; i < regs.size(); ++i) hb[i] = hw_read32(regs[i]);
    take(b, rb);
    ++rt.checked;
    std::string d = compare(a, b);
    for (size_t i = 0; i < regs.size(); ++i)
        if (ha[i] != hb[i]) {
            char t[80];
            std::snprintf(t, sizeof t, " hw %08x %08x/%08x;", regs[i], ha[i], hb[i]);
            d += t;
        }
    if (!d.empty()) {
        ++rt.differ;
        if (g_notes++ < 40) std::fprintf(stderr, "[vu0l] level %d: %06x call %llu differs:%s\n", rt.level, rt.addr, static_cast<unsigned long long>(rt.calls),
                         d.c_str());
    }
    return rb;
}

template <size_t I>
eer::TrRet hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12,
                float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    const HookFn prev = g_prev[I];
    const int ov = dispatch_overlay();
    Root* rp = ov > 0 && ov < kLevels ? &g_roots[ov][I] : nullptr;
    if (rp == nullptr || rp->copy == nullptr)  // (a level with no copy: its own function, as the generated caller hands it)
        return prev != nullptr ? prev(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                               : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    Root& rt = *rp;
    // (the generated function: called from a copy, `orig` is the copy's own; then the unit's as its callers hand it on)
    if (orig != rt.raw) rt.gen = orig;
    const TrFn g = orig == rt.raw && rt.gen != nullptr ? rt.gen : orig;
    auto o = [&]() {
        return prev != nullptr ? prev(g, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                               : g(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    };
    auto c = [&]() { return rt.copy(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19); };
    if (g == rt.raw && t_in == 0) {  // (no generated function seen yet to check against: the copy)
        ++rt.calls;
        return c();
    }
    return run(rt, o, c);
}
template <size_t... I>
void install_hooks(std::index_sequence<I...>) {
    ((I == 0 ? void() : (g_prev[I] = dispatch_hook_of(kAddrs[I]), dispatch_set_hook(kAddrs[I], &hook<I>))), ...);
}

}  // namespace

void install() {
    if (const char* e = std::getenv("RAC3_PERF_VU0L")) g_mode = std::atoi(e);
    if (const char* e = std::getenv("RAC3_PERF_VU0L_EVERY")) g_every = std::max<uint64_t>(1, std::strtoull(e, nullptr, 10));
    if (const char* e = std::getenv("RAC3_PERF_VU0L_LEVEL")) g_check_level = std::atoi(e);
    if (g_mode == 0) return;
    int levels = 0, roots = 0;
    for (int k = 0; k < kLevelCopyCount; ++k) {
        const LevelCopies& lc = *kLevelCopies[k];
        if (lc.level <= 0 || lc.level >= kLevels) continue;
        ++levels;
        for (int j = 0; j < lc.n; ++j)
            for (size_t i = 0; i < kN; ++i)
                if (kAddrs[i] == lc.roots[j].addr) {
                    Root& rt = g_roots[lc.level][i];
                    rt.copy = lc.roots[j].entry;
                    rt.raw = lc.roots[j].raw;
                    ++roots;
                }
    }
    for (int l = 0; l < kLevels; ++l)
        for (size_t i = 0; i < kN; ++i) {
            g_roots[l][i].addr = kAddrs[i];
            g_roots[l][i].level = l;
        }
    install_hooks(std::make_index_sequence<kN>{});
    std::printf("[vu0l] the VU0 routines on a copy of VU0's registers: %d levels, %d roots (%s)\n", levels, roots,
                g_mode == 2 ? "checked against the generated ones" : "on");
}

bool pose_on() {
    const int ov = dispatch_overlay();
    return g_mode != 0 && ov > 0 && ov < kLevels && g_roots[ov][0].copy != nullptr;
}

eer::TrRet pose(OrigRegs& r, uint32_t ra, uint32_t readback) {
    Root& rt = g_roots[dispatch_overlay()][0];
    const uint32_t a = rt.level > 1 ? lv_addr(kAddrs[0]) : kAddrs[0];
    return r.call(ra, readback, [&] {
        auto o = [&]() {
            return dispatch_tr(a, r.r[R_A0].lo, r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo, r.r[R_T1].lo, r.r[R_T2].lo, r.r[R_T3].lo, r.f0,
                               r.fa[0], r.fa[1], r.fa[2], r.fa[3], r.fa[4], r.fa[5], r.fa[6], r.fa[7]);
        };
        auto c = [&]() {
            return rt.copy(r.r[R_A0].lo, r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo, r.r[R_T1].lo, r.r[R_T2].lo, r.r[R_T3].lo, r.f0, r.fa[0],
                           r.fa[1], r.fa[2], r.fa[3], r.fa[4], r.fa[5], r.fa[6], r.fa[7]);
        };
        return run(rt, o, c);
    });
}

void report() {
    if (g_mode == 0) return;
    for (size_t i = 0; i < kN; ++i) {
        uint64_t c = 0, k = 0, d = 0;
        std::string per;
        for (int l = 0; l < kLevels; ++l) {
            const Root& rt = g_roots[l][i];
            c += rt.calls;
            k += rt.checked;
            d += rt.differ;
            if (rt.calls != 0) {
                char t[96];
                std::snprintf(t, sizeof t, " l%d %llu/%llu/%llu", l, static_cast<unsigned long long>(rt.calls), static_cast<unsigned long long>(rt.checked),
                              static_cast<unsigned long long>(rt.differ));
                per += t;
            }
        }
        std::fprintf(stderr, "[vu0l] %06x: %llu calls, %llu checked, %llu differ (per level calls/checked/differ:%s)\n", kAddrs[i],
                     static_cast<unsigned long long>(c), static_cast<unsigned long long>(k), static_cast<unsigned long long>(d), per.empty() ? " -" : per.c_str());
    }
}

}  // namespace vu0l
}  // namespace rac3
