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

// the copies' entries (the build's vu0l_level1.cpp, tools/vu0local/gen_vu0l.py)
#define VU0L_ENTRY(a)                                                                                                                       \
    eer::TrRet vu0l_lv1_##a(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, \
                            float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19); \
    TrFn vu0l_lv1_raw_##a();
VU0L_ENTRY(439e00)
VU0L_ENTRY(437b48)
VU0L_ENTRY(4a0830)
VU0L_ENTRY(4af6d0)
VU0L_ENTRY(4a2198)
VU0L_ENTRY(4adbc0)
VU0L_ENTRY(405768)
VU0L_ENTRY(45e810)
VU0L_ENTRY(402830)
#undef VU0L_ENTRY

namespace vu0l {
namespace {

int g_mode = 1;        // RAC3_PERF_VU0L
uint64_t g_every = 1;  // RAC3_PERF_VU0L_EVERY
// (the check: 1 inside the generated function's run, 2 inside the copy's: a hook met there runs that one, unchecked)
thread_local int t_in = 0;

struct Root {
    uint32_t addr;
    TrFn copy;
    HookFn prev;
    uint64_t calls, checked, differ;
    TrFn raw = nullptr;  // (the copy's own function, as a copy calling the hook point hands it on)
    TrFn gen = nullptr;  // (the unit's, as its callers hand it on: the check's original)
};
Root g_roots[] = {
    {0x00439e00, &vu0l_lv1_439e00, nullptr, 0, 0, 0}, {0x00437b48, &vu0l_lv1_437b48, nullptr, 0, 0, 0},
    {0x004a0830, &vu0l_lv1_4a0830, nullptr, 0, 0, 0}, {0x004af6d0, &vu0l_lv1_4af6d0, nullptr, 0, 0, 0},
    {0x004a2198, &vu0l_lv1_4a2198, nullptr, 0, 0, 0}, {0x004adbc0, &vu0l_lv1_4adbc0, nullptr, 0, 0, 0},
    {0x00405768, &vu0l_lv1_405768, nullptr, 0, 0, 0}, {0x0045e810, &vu0l_lv1_45e810, nullptr, 0, 0, 0},
    {0x00402830, &vu0l_lv1_402830, nullptr, 0, 0, 0},
};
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
    if (t_in == 2 || g_mode != 2 || rt.calls % g_every != 0) return copy();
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
        if (g_notes++ < 40) std::fprintf(stderr, "[vu0l] %06x call %llu differs:%s\n", rt.addr, static_cast<unsigned long long>(rt.calls), d.c_str());
    }
    return rb;
}

template <size_t I>
eer::TrRet hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12,
                float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    Root& rt = g_roots[I];
    // (the generated function: called from a copy, `orig` is the copy's own; then the unit's as its callers hand it on)
    if (orig != rt.raw) rt.gen = orig;
    const TrFn g = orig == rt.raw && rt.gen != nullptr ? rt.gen : orig;
    auto o = [&]() {
        return rt.prev != nullptr ? rt.prev(g, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                                  : g(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    };
    if (dispatch_overlay() != 1)  // (another level's code: its own function, as the generated caller hands it)
        return rt.prev != nullptr ? rt.prev(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                                  : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    auto c = [&]() { return rt.copy(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19); };
    if (g == rt.raw && t_in == 0) {  // (no generated function seen yet to check against: the copy)
        ++rt.calls;
        return c();
    }
    return run(rt, o, c);
}
template <size_t... I>
void install_hooks(std::index_sequence<I...>) {
    ((I == 0 ? void() : (g_roots[I].prev = dispatch_hook_of(g_roots[I].addr), dispatch_set_hook(g_roots[I].addr, &hook<I>))), ...);
}

}  // namespace

void install() {
    if (const char* e = std::getenv("RAC3_PERF_VU0L")) g_mode = std::atoi(e);
    if (const char* e = std::getenv("RAC3_PERF_VU0L_EVERY")) g_every = std::max<uint64_t>(1, std::strtoull(e, nullptr, 10));
    if (g_mode == 0) return;
    const TrFn raws[] = {vu0l_lv1_raw_439e00(), vu0l_lv1_raw_437b48(), vu0l_lv1_raw_4a0830(), vu0l_lv1_raw_4af6d0(), vu0l_lv1_raw_4a2198(),
                         vu0l_lv1_raw_4adbc0(), vu0l_lv1_raw_405768(), vu0l_lv1_raw_45e810(), vu0l_lv1_raw_402830()};
    static_assert(sizeof raws / sizeof raws[0] == sizeof g_roots / sizeof g_roots[0]);
    for (size_t i = 0; i < sizeof raws / sizeof raws[0]; ++i) g_roots[i].raw = raws[i];
    install_hooks(std::make_index_sequence<sizeof g_roots / sizeof g_roots[0]>{});  // (the pose, [0], is called by moby_pass.cpp)
    std::printf("[vu0l] level 1's VU0 routines on a copy of VU0's registers (%s)\n", g_mode == 2 ? "checked against the generated ones" : "on");
}

bool pose_on() { return g_mode != 0 && dispatch_overlay() == 1; }

eer::TrRet pose(OrigRegs& r, uint32_t ra, uint32_t readback) {
    return r.call(ra, readback, [&] {
        auto o = [&]() {
            return dispatch_tr(0x00439e00, r.r[R_A0].lo, r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo, r.r[R_T1].lo, r.r[R_T2].lo,
                               r.r[R_T3].lo, r.f0, r.fa[0], r.fa[1], r.fa[2], r.fa[3], r.fa[4], r.fa[5], r.fa[6], r.fa[7]);
        };
        auto c = [&]() {
            return vu0l_lv1_439e00(r.r[R_A0].lo, r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo, r.r[R_T1].lo, r.r[R_T2].lo, r.r[R_T3].lo,
                                   r.f0, r.fa[0], r.fa[1], r.fa[2], r.fa[3], r.fa[4], r.fa[5], r.fa[6], r.fa[7]);
        };
        return run(g_roots[0], o, c);
    });
}

void report() {
    if (g_mode == 0) return;
    for (const Root& rt : g_roots)
        std::fprintf(stderr, "[vu0l] %06x: %llu calls, %llu checked, %llu differ\n", rt.addr, static_cast<unsigned long long>(rt.calls),
                     static_cast<unsigned long long>(rt.checked), static_cast<unsigned long long>(rt.differ));
}

}  // namespace vu0l
}  // namespace rac3
