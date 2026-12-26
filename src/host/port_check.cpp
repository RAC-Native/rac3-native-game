// See port_check.h.
#include <host/port_check.h>
#include <utility>
#include <array>
#include <game/ovl/crate.h>
#include <game/ovl/object_bridge.h>
#include <game/level_map.h>

#include <host/ee_run_state.h>
#include <perf/collision.h>

#include <game/dispatch.h>
#include <game/lib/ee_regs.h>
#include <game/render/render_frame_port.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_hw_observe.h>
#include <runtime/kernel/ee_journal.h>
#include <runtime/kernel/ee_kernel.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/iop/iop_modules.h>
#include <runtime/sif/sif_rpc.h>
#include <game/lib/libmc.h>
#include <runtime/vu/vu0.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace rac3::host {

namespace {

constexpr int kMax = 13 + std::size(object_bridge::kEntries);
constexpr uint32_t kCursor = 0x001e10e8;  // the frame packet's cursor (level 1)

struct Point {
    uint32_t addr = 0;
    const char* name = "";
    HookFn port = nullptr;
    bool checked = false;
    bool query = false;  // (a collision query, src/perf/collision.h: its work is on the host, what it leaves is compared)
    uint64_t calls = 0, outside = 0, bad = 0, bytes = 0, chain = 0, sink = 0, xr_caller_saved = 0;
};
Point g_pts[kMax];
std::map<int, uint64_t> g_level_calls[kMax];
int g_first_object = 0;
int g_n = 0;
bool g_on = false;
int g_depth = 0;
uint64_t g_frame = 0, g_from = 2900, g_to = 4500, g_described = 0, g_describe = 8;

using State = EeRunState;
void save(State& s) { ee_run_save(s); }
void restore(const State& s) { ee_run_restore(s); }
void undo(const std::vector<EeByteRun>& runs) { ee_run_undo(runs); }
struct ByteDiff;
// what a query leaves for the game: not the scratchpad, its part of the stack, the second word of a joint cache's key and the fourth
// lanes left with an old register's value (the hit block's, a triangle list's: engine/docs/shared-collision.md "Not compared")
std::vector<ByteDiff> query_diffs(const std::vector<EeByteRun>& a, const std::vector<EeByteRun>& b);
uint64_t run_bytes(const std::vector<EeByteRun>& runs) {
    uint64_t n = 0;
    for (const EeByteRun& r : runs) n += r.after.size();
    return n;
}
bool same_runs(const std::vector<EeByteRun>& a, const std::vector<EeByteRun>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].addr != b[i].addr || a[i].after != b[i].after) return false;
    return true;
}
// the bytes whose final values differ (the runs' after bytes against the other side's, else the state before)
struct ByteDiff {
    uint32_t addr;
    int orig, port;  // -1: not changed by that side (the value before)
    uint8_t before;
};
std::vector<ByteDiff> byte_diffs(const std::vector<EeByteRun>& a, const std::vector<EeByteRun>& b, size_t max) {
    struct B {
        uint32_t addr;
        uint8_t v, before;
        int side;
    };
    std::vector<B> all;
    for (int side = 0; side < 2; ++side)
        for (const EeByteRun& r : side == 0 ? a : b)
            for (size_t k = 0; k < r.after.size(); ++k) all.push_back({r.addr + static_cast<uint32_t>(k), r.after[k], r.before[k], side});
    std::sort(all.begin(), all.end(), [](const B& x, const B& y) { return x.addr != y.addr ? x.addr < y.addr : x.side < y.side; });
    std::vector<ByteDiff> out;
    for (size_t i = 0; i < all.size() && out.size() < max;) {
        if (i + 1 < all.size() && all[i + 1].addr == all[i].addr) {
            if (all[i].v != all[i + 1].v) out.push_back({all[i].addr, all[i].v, all[i + 1].v, all[i].before});
            i += 2;
        } else {
            out.push_back({all[i].addr, all[i].side == 0 ? all[i].v : -1, all[i].side == 1 ? all[i].v : -1, all[i].before});
            ++i;
        }
    }
    return out;
}
std::vector<ByteDiff> query_diffs(const std::vector<EeByteRun>& a, const std::vector<EeByteRun>& b) {
    std::vector<ByteDiff> out;
    const uint32_t hit = LV(0x001eaa80), keys = ee_read<uint32_t>(hit + 8), list = ee_read<uint32_t>(LV(0x001dfc88)), sp = ee_stack_ptr();
    for (const ByteDiff& d : byte_diffs(a, b, 100000)) {
        const uint32_t x = d.addr;
        if (x >= 0x70000000u || (x < sp && x >= sp - 0x4000)) continue;
        if (x >= keys && x < keys + 0x40 && ((x - keys) & 4) != 0) continue;
        if (x >= hit && x < hit + 0x80 && ((x - hit) & 0xc) == 0xc && (x - hit) >= 0x2c) continue;
        if (x >= list && x < list + 512 * 0x40 && ((x - list) & 0x3c) == 0x2c) continue;
        out.push_back(d);
    }
    return out;
}
std::string hex2(int v) {
    if (v < 0) return "--";
    char t[4];
    std::snprintf(t, sizeof t, "%02x", v);
    return t;
}
std::string vu0_diff(const vu0::Vu0& a, const vu0::Vu0& b) {
    const VUState &x = a.st, &y = b.st;
    std::string d;
    for (int i = 0; i < 32; ++i)
        if (std::memcmp(&x.vf[i], &y.vf[i], 16) != 0) {
            char t[120];
            std::snprintf(t, sizeof t, " vf%d %08x %08x %08x %08x / %08x %08x %08x %08x", i, x.vf[i].u[0], x.vf[i].u[1], x.vf[i].u[2], x.vf[i].u[3],
                          y.vf[i].u[0], y.vf[i].u[1], y.vf[i].u[2], y.vf[i].u[3]);
            d += t;
        }
    if (std::memcmp(x.vi.data(), y.vi.data(), sizeof x.vi) != 0) d += " vi";
    if (std::memcmp(&x.acc, &y.acc, 16) != 0) d += " acc";
    if (std::memcmp(&x.q, &y.q, 4) != 0 || std::memcmp(&x.i, &y.i, 4) != 0 || std::memcmp(&x.r, &y.r, 4) != 0 || std::memcmp(&x.p, &y.p, 4) != 0)
        d += " q/i/r/p";
    if (x.macflag != y.macflag || x.statusflag != y.statusflag || x.clipflag != y.clipflag || x.mac_visible != y.mac_visible ||
        x.status_visible != y.status_visible || x.clip_visible != y.clip_visible)
        d += " flags";
    if (x.mem != y.mem) d += " mem";
    if (a.micro != b.micro) d += " micro";
    if (a.cmsar0 != b.cmsar0 || a.run.running() != b.run.running() || a.run.pc() != b.run.pc()) d += " run";
    return d;
}
std::string hw_diff(const HwState& a, const HwState& b) {
    std::string d;
    for (const auto& [k, v] : a.regs) {
        const auto it = b.regs.find(k);
        if (it == b.regs.end() || it->second != v) {
            char t[48];
            std::snprintf(t, sizeof t, " %08x:%08x/%08x", k, v, it == b.regs.end() ? 0u : it->second);
            d += t;
        }
    }
    for (const auto& [k, v] : b.regs)
        if (a.regs.find(k) == a.regs.end()) {
            char t[48];
            std::snprintf(t, sizeof t, " %08x:-/%08x", k, v);
            d += t;
        }
    if (a.gs_priv != b.gs_priv) d += " gs_priv";
    if (a.dma_pending != b.dma_pending) d += " dma_pending";
    return d;
}

template <int I>
eer::TrRet check_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3,
                      float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    Point& p = g_pts[I];
    auto port = [&] { return p.port(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19); };
    if (!p.checked || g_depth > 0 || !lv_here() || ee_journal_active()) return port();
    if (g_frame < g_from || g_frame > g_to) {
        ++p.outside;
        return port();
    }
    ++g_depth;
    hw_dma_flush();  // (the transfers started before: sent now, not by one of the two runs)
    State before;
    save(before);
    mc_snapshot_take();
    const uint32_t cur0 = ee_read<uint32_t>(LV(kCursor));
    const uint64_t sink0 = g_dma_sink_transfers, hash0 = g_dma_sink_hash;
    // the original
    std::vector<EeByteRun> ro, rp;
    ee_journal_begin();
    const eer::TrRet o = orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    ee_journal_commit(ro);
    State after_o;
    save(after_o);
    const uint32_t cur_o = ee_read<uint32_t>(LV(kCursor));
    const uint64_t sink_o = g_dma_sink_transfers - sink0, hash_o = g_dma_sink_hash;
    g_dma_sink_hash = hash0;
    undo(ro);
    restore(before);
    mc_snapshot_restore();
    // the port
    ee_journal_begin();
    const eer::TrRet q = port();
    ee_journal_commit(rp);
    const uint32_t cur_p = ee_read<uint32_t>(LV(kCursor));
    const uint64_t sink_p = g_dma_sink_transfers - sink0 - sink_o, hash_p = g_dma_sink_hash;
    State after_p;
    save(after_p);
    --g_depth;

    ++p.calls;
    if (I >= g_first_object) ++g_level_calls[I][dispatch_overlay()];
    p.bytes += run_bytes(ro);
    p.chain += cur_o - cur0;
    p.sink += sink_o + sink_p;
    const bool mem_same = same_runs(ro, rp);
    const std::string vd = vu0_diff(after_o.vu0, after_p.vu0), hd = hw_diff(after_o.hw, after_p.hw);
    const uint32_t xm = dispatch_xmask(I >= g_first_object ? lv_addr(p.addr) : p.addr);
    std::string xd;
    for (int r = 1; r < 32; ++r) {
        if ((xm >> r & 1u) == 0 || std::memcmp(&after_o.xr[r], &after_p.xr[r], 16) == 0) continue;
        const bool callee_saved = (r >= 16 && r <= 23) || r == 28 || r == 30;
        if (!callee_saved) ++p.xr_caller_saved;
        char t[96];
        std::snprintf(t, sizeof t, " r%d %016llx:%016llx/%016llx:%016llx", r, static_cast<unsigned long long>(after_o.xr[r].hi),
                      static_cast<unsigned long long>(after_o.xr[r].lo), static_cast<unsigned long long>(after_p.xr[r].hi),
                      static_cast<unsigned long long>(after_p.xr[r].lo));
        xd += t;
    }
    if (p.query) {
        const std::vector<ByteDiff> diffs = query_diffs(ro, rp);
        std::string vf;
        for (int i = 25; i < 30; ++i)
            if (std::memcmp(&after_o.vu0.st.vf[i], &after_p.vu0.st.vf[i], 12) != 0) vf += " vf" + std::to_string(i);
        if (diffs.empty() && vf.empty() && static_cast<uint32_t>(o.v0) == static_cast<uint32_t>(q.v0)) return q;
        ++p.bad;
        if (g_described++ < g_describe) {
            std::fprintf(stderr, "[port check] %s frame %llu: DIFFERS (v0 %x / %x, %zu bytes;%s; flags %x %x)\n", p.name, static_cast<unsigned long long>(g_frame),
                         static_cast<uint32_t>(o.v0), static_cast<uint32_t>(q.v0), diffs.size(), vf.c_str(), static_cast<uint32_t>(a1), static_cast<uint32_t>(a2));
            for (size_t i = 0; i < diffs.size() && i < 24; ++i)
                std::fprintf(stderr, "[port check]   %08x: before %02x, orig %s, port %s\n", diffs[i].addr, diffs[i].before, hex2(diffs[i].orig).c_str(), hex2(diffs[i].port).c_str());
        }
        return q;
    }
    const bool ret_same = o.v0 == q.v0 && std::memcmp(&o.f0, &q.f0, 4) == 0;
    if (mem_same && vd.empty() && hd.empty() && xd.empty() && ret_same && cur_o == cur_p && sink_o == sink_p && hash_o == hash_p) return q;
    ++p.bad;
    if (g_described++ < g_describe) {
        std::fprintf(stderr, "[port check] %s frame %llu: DIFFERS (memory %s: %zu / %zu runs, %llu / %llu bytes; chain %08x..%08x / %08x; v0 %llx / %llx%s%s%s%s%s)\n",
                     p.name, static_cast<unsigned long long>(g_frame), mem_same ? "same" : "differs", ro.size(), rp.size(),
                     static_cast<unsigned long long>(run_bytes(ro)), static_cast<unsigned long long>(run_bytes(rp)), cur0, cur_o, cur_p,
                     static_cast<unsigned long long>(o.v0), static_cast<unsigned long long>(q.v0), vd.empty() ? "" : "; vu0:", vd.c_str(),
                     hd.empty() ? "" : "; hw:", hd.substr(0, 400).c_str(), xd.empty() ? "" : (" ; regs:" + xd).c_str());
        if (std::memcmp(&o.f0, &q.f0, 4) != 0)
            std::fprintf(stderr, "[port check]   f0 %a / %a\n", double(o.f0), double(q.f0));
        if (sink_o != sink_p || hash_o != hash_p)
            std::fprintf(stderr, "[port check]   the transfers to the sink differ: %llu / %llu\n", static_cast<unsigned long long>(sink_o), static_cast<unsigned long long>(sink_p));
        if (!mem_same)
            for (const ByteDiff& d : byte_diffs(ro, rp, 24))
                std::fprintf(stderr, "[port check]   %08x: before %02x, orig %s, port %s\n", d.addr, d.before, hex2(d.orig).c_str(), hex2(d.port).c_str());
    }
    return q;
}

template <int... I> constexpr auto checks(std::integer_sequence<int, I...>) {
    return std::array<HookFn, sizeof...(I)>{&check_hook<I>...};
}
constexpr auto kHooks = checks(std::make_integer_sequence<int, kMax>{});

bool wanted(const char* list, const char* name) {
    if (std::strcmp(list, "all") == 0 || std::strcmp(list, "1") == 0) return true;
    const size_t n = std::strlen(name);
    for (const char* s = list; *s != 0;) {
        const char* e = std::strchr(s, ',');
        const size_t k = e != nullptr ? static_cast<size_t>(e - s) : std::strlen(s);
        if (k == n && std::strncmp(s, name, n) == 0) return true;
        if (e == nullptr) break;
        s = e + 1;
    }
    return false;
}

}  // namespace

bool port_check_install() {
    const char* list = std::getenv("RAC3_PORT_CHECK");
    if (list == nullptr || list[0] == 0 || !render_ports_on()) return false;
    if (const char* e = std::getenv("RAC3_PORT_CHECK_FROM")) g_from = std::strtoull(e, nullptr, 10);
    if (const char* e = std::getenv("RAC3_PORT_CHECK_TO")) g_to = std::strtoull(e, nullptr, 10);
    if (const char* e = std::getenv("RAC3_PORT_CHECK_DIFFS")) g_describe = std::strtoull(e, nullptr, 10);
    int n = 0;
    const PortPoint* pts = render_port_points(&n);
    for (int i = 0; i < n && i < kMax; ++i) {
        g_pts[i].addr = pts[i].addr;
        g_pts[i].name = pts[i].name;
        g_pts[i].port = pts[i].hook;
        g_pts[i].checked = wanted(list, pts[i].name);
        dispatch_set_hook(pts[i].addr, kHooks[i]);
    }
    g_n = n < kMax ? n : kMax;
    const perf::collision::Query* queries = perf::collision::queries(&n);
    for (int i = 0; i < n && g_n < kMax; ++i, ++g_n) {
        Point& p = g_pts[g_n];
        p.addr = queries[i].addr, p.name = queries[i].name, p.port = queries[i].hook, p.query = true;
        p.checked = wanted(list, p.name);
        dispatch_set_hook(p.addr, kHooks[g_n]);
    }
    g_first_object = g_n;
    auto object = [&](uint32_t addr, const char* name, HookFn port) {
        if (g_n >= kMax) std::abort();
        Point& p = g_pts[g_n];
        p.addr = addr;
        p.name = name;
        p.port = port;
        p.checked = wanted(list, name);
        dispatch_set_hook(addr, kHooks[g_n++]);
    };
    object(kCrateUpdate, "crate_update", kCrateHook);
    for (const auto& entry : object_bridge::kEntries) object(entry.addr, entry.name, entry.hook);
    g_on = true;
    g_dma_sink_hash_on = true;  // (M24: the sink's hash made for the check only)
    std::fprintf(stderr, "[port check] on: frames %llu..%llu\n", static_cast<unsigned long long>(g_from), static_cast<unsigned long long>(g_to));
    return true;
}

void port_check_frame(uint64_t frame) { g_frame = frame; }

uint64_t port_check_report() {
    if (!g_on) return 0;
    uint64_t bad = 0;
    for (int i = 0; i < g_n; ++i) {
        const Point& p = g_pts[i];
        if (!p.checked) continue;
        bad += p.bad;
        std::fprintf(stderr, "[port check] %-16s %llu calls checked, %llu differ; %llu bytes changed, %llu bytes of chain; %llu sink transfers; %llu "
                             "caller-saved registers handed back differently; %llu calls outside the frames\n",
                     p.name, static_cast<unsigned long long>(p.calls), static_cast<unsigned long long>(p.bad), static_cast<unsigned long long>(p.bytes),
                     static_cast<unsigned long long>(p.chain), static_cast<unsigned long long>(p.sink), static_cast<unsigned long long>(p.xr_caller_saved),
                     static_cast<unsigned long long>(p.outside));
    }
    for (int i = g_first_object; i < g_n; ++i)
        for (const auto& [level, count] : g_level_calls[i])
            std::fprintf(stderr, "[port check] %s level %d: %llu calls checked\n", g_pts[i].name, level, static_cast<unsigned long long>(count));
    return bad;
}

}  // namespace rac3::host
