// A hand port checked in place against the generated function (M30a, docs/performance.md "M30a"): both run from the same
// state at the call, what each leaves is compared, the port's is kept. As M25's VU0 copies' check (src/perf/vu0l.cpp): EE RAM
// (32 MB), the scratchpad, VU0 (its registers, flags, data memory, whether it runs), the exchange registers, sp, the result, the
// scratchpad channels' and VIF1's DMA registers. Inside a double run's journal the RAM put back holds the journal's saved pages'
// bytes already. Testing code of the host (RAC3_PERF_*=2).
#ifndef RAC3_PERF_PORT_CMP_H
#define RAC3_PERF_PORT_CMP_H

#include <game/lib/ee_regs.h>
#include <host/ee_run_state.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace rac3::perf {

struct PortSnap {
    std::vector<uint8_t> ram, spr;
    host::EeRunState st;
    eer::TrRet ret{};
    std::array<uint32_t, 15> hw{};
};

inline const std::array<uint32_t, 15>& port_cmp_regs() {
    static const std::array<uint32_t, 15> r = {0x1000d000, 0x1000d010, 0x1000d020, 0x1000d030, 0x1000d080, 0x1000d400, 0x1000d410, 0x1000d420,
                                               0x1000d430, 0x1000d480, 0x10009000, 0x10009010, 0x10009020, 0x10009030, 0x1000e010};
    return r;
}

inline void port_take(PortSnap& s, const eer::TrRet& ret) {
    s.ram.assign(ee_get_ram_base(), ee_get_ram_base() + 0x02000000u);
    s.spr.assign(ee_get_scratchpad_base(), ee_get_scratchpad_base() + 0x4000);
    host::ee_run_save(s.st);
    s.ret = ret;
    for (size_t i = 0; i < port_cmp_regs().size(); ++i) s.hw[i] = hw_read32(port_cmp_regs()[i]);
}

// what differs between the two (empty: nothing)
inline std::string port_compare(const PortSnap& a, const PortSnap& b) {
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
    for (size_t i = 0; i < a.hw.size(); ++i)
        if (a.hw[i] != b.hw[i]) {
            std::snprintf(t, sizeof t, " hw %08x %08x/%08x;", port_cmp_regs()[i], a.hw[i], b.hw[i]);
            d += t;
        }
    return d;
}

// `orig` and `port` from the same state; the port's results kept. Returns what differs (empty: nothing).
template <class Orig, class Port>
std::string port_check(Orig orig, Port port, eer::TrRet& out) {
    host::EeRunState st0;
    host::ee_run_save(st0);
    const std::vector<uint8_t> ram0(ee_get_ram_base(), ee_get_ram_base() + 0x02000000u);
    const std::vector<uint8_t> spr0(ee_get_scratchpad_base(), ee_get_scratchpad_base() + 0x4000);
    PortSnap a, b;
    const eer::TrRet ra = orig();
    port_take(a, ra);
    std::memcpy(ee_get_ram_base(), ram0.data(), ram0.size());
    std::memcpy(ee_get_scratchpad_base(), spr0.data(), spr0.size());
    host::ee_run_restore(st0);
    out = port();
    port_take(b, out);
    return port_compare(a, b);
}

}  // namespace rac3::perf

#endif
