// See mrp_prof.h.
#include <mrp/mrp_prof.h>

#include <game/vu/vu_programs.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/vu/vu1.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace rac3::mrp {

namespace {

bool g_on = false;
uint64_t g_from = 2500, g_frame = 0, g_first = 0, g_last = 0;
vu1::StartHook g_prev;
struct Cell {
    uint64_t runs = 0, ns = 0, kick_ns = 0, kicks = 0, qwords = 0;
};
std::map<std::pair<std::string, uint32_t>, Cell> g_cells;
std::map<uint64_t, std::string> g_names;
uint64_t g_sink_ns[3] = {}, g_sink_bytes[3] = {};
uint64_t g_prims[3] = {}, g_prim_frames = 0;  // the replica's primitives of the frames timed: kicked by VU1, by the EE's packets, MRP batches
int g_depth = 0;

uint64_t now_ns() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// orig: (none) the outermost start hook: the start timed, its kicks' time in the GS replica apart
bool on_start(vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick) {
    if (g_frame < g_from || g_depth != 0) return g_prev ? g_prev(vu, start, hash, fn, kick) : false;
    if (g_first == 0) g_first = g_frame;
    g_last = g_frame;
    const auto it = g_names.find(hash);
    Cell& c = g_cells[{it != g_names.end() ? it->second : std::string("?"), start}];
    uint64_t kns = 0;
    const std::function<void(uint32_t)> timed = [&](uint32_t addr) {
        const uint64_t t = now_ns();
        ++c.kicks;
        c.qwords += vu1::gif_packet_qwc(vu.st, addr);
        kick(addr);
        kns += now_ns() - t;
    };
    ++g_depth;
    const uint64_t t0 = now_ns();
    const bool took = g_prev ? g_prev(vu, start, hash, fn, timed) : false;
    if (!took) fn(vu.st, start, timed);
    c.ns += now_ns() - t0;
    --g_depth;
    c.kick_ns += kns;
    ++c.runs;
    return true;
}

}  // namespace

// orig: (none)
void prof_install() {
    g_on = std::getenv("RAC3_MRP_PROF") != nullptr;
    if (!g_on) return;
    if (const char* f = std::getenv("RAC3_MRP_PROF_FROM")) g_from = std::strtoull(f, nullptr, 10);
    int n = 0;
    const Vu1Program* progs = vu1_programs(n);
    for (int i = 0; i < n; ++i) g_names[progs[i].hash] = progs[i].name;
    g_prev = vu1::g_start_hook;
    vu1::g_start_hook = &on_start;
}

// orig: (none)
void prof_frame(uint64_t frame) { g_frame = frame; }

// orig: (none)
void prof_prims() {
    if (!g_on || g_frame < g_from) return;
    ++g_prim_frames;
    for (const gs::Primitive& p : gs::gs_global().primitives()) ++g_prims[p.type == 9 ? 2 : p.vu ? 0 : 1];
}

// orig: (none)
void prof_sink(int channel, uint64_t bytes, uint64_t ns) {
    if (!g_on || g_frame < g_from || channel < 1 || channel > 2) return;
    g_sink_ns[channel] += ns;
    g_sink_bytes[channel] += bytes;
}

// orig: (none)
void prof_report() {
    if (!g_on || g_first == 0) return;
    const double frames = static_cast<double>(g_last - g_first + 1);
    std::vector<std::pair<std::pair<std::string, uint32_t>, Cell>> v(g_cells.begin(), g_cells.end());
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.ns > b.second.ns; });
    double tot = 0;
    std::map<std::string, double> by_prog;
    for (const auto& [k, c] : v) {
        tot += static_cast<double>(c.ns);
        by_prog[k.first] += static_cast<double>(c.ns);
    }
    std::fprintf(stderr, "[mrp prof] frames %llu..%llu: the VU1 starts %.2f ms per frame\n", static_cast<unsigned long long>(g_first),
                 static_cast<unsigned long long>(g_last), tot / 1e6 / frames);
    std::fprintf(stderr, "[mrp prof] the DMA's sink: VIF1 %.3f ms per frame (%.0f KB; the VU1 starts in it), GIF path 3 %.3f ms (%.0f KB)\n",
                 static_cast<double>(g_sink_ns[1]) / 1e6 / frames, static_cast<double>(g_sink_bytes[1]) / 1024.0 / frames, static_cast<double>(g_sink_ns[2]) / 1e6 / frames,
                 static_cast<double>(g_sink_bytes[2]) / 1024.0 / frames);
    if (g_prim_frames != 0)
        std::fprintf(stderr, "[mrp prof] the replica's primitives per frame: %.0f kicked by VU1, %.0f of the EE's own packets, %.0f MRP batches\n",
                     static_cast<double>(g_prims[0]) / static_cast<double>(g_prim_frames), static_cast<double>(g_prims[1]) / static_cast<double>(g_prim_frames),
                     static_cast<double>(g_prims[2]) / static_cast<double>(g_prim_frames));
    for (const auto& [p, ns] : by_prog) std::fprintf(stderr, "[mrp prof]   %-8s %7.3f ms per frame\n", p.c_str(), ns / 1e6 / frames);
    for (const auto& [k, c] : v)
        std::fprintf(stderr, "[mrp prof]   %-8s %03x: %8.1f starts, %7.3f ms per frame (the GS replica %7.3f; %7.1f kicks, %8.1f qwords)\n", k.first.c_str(), k.second,
                     static_cast<double>(c.runs) / frames, static_cast<double>(c.ns) / 1e6 / frames, static_cast<double>(c.kick_ns) / 1e6 / frames,
                     static_cast<double>(c.kicks) / frames, static_cast<double>(c.qwords) / frames);
}

}  // namespace rac3::mrp
