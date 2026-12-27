// See frame_hooks.h.
#include <mrp/frame_hooks.h>
#include <native/world_check.h>
#include <native/world_draw.h>

#include <game/level_map.h>
#include <game/dispatch.h>
#include <game/vu/vu_programs.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu1.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>

namespace rac3::mrp {

PassObserver g_pass_observer = nullptr;
MobyPoseObserver g_moby_pose_observer = nullptr;
FrameObserver g_frame_observer = nullptr;
FrameObserver g_after_camera = nullptr;

namespace {

constexpr uint32_t kCursor = 0x1e10e8;  // the frame packet's cursor (level 1: `gp` + 0x4838)
constexpr int kPose = -1, kCamera = -2;

struct Point {
    uint32_t addr;
    int kind;  // a Pass, kPose, kCamera
};
// (tools/codegen/gen/hooks.txt: level 1's addresses)
constexpr Point kPoints[] = {
    {0x004010d0, kPassFrame},       {0x00405768, kPassSky},         {0x004adbc0, kPassTfrag},      {0x004af6d0, kPassTie},
    {0x004a2198, kPassShrub},       {0x00438120, kPassMobys},       {0x004009b8, kPassMobys2},     {0x0043ea78, kPassMobyDraw},
    {0x00437b48, kPassMobyShadows}, {0x004a0830, kPassDropShadows}, {0x0045e810, kPassParticles},  {0x00402830, kPassDecals},
    {0x003f4068, kPassLensFlare},   {0x003f4fe0, kPassScreenFx},    {0x004051b8, kPassSet8},       {0x004024e8, kPassList8500},
    {0x004025b0, kPassList8900},    {0x00402628, kPassList8b00},    {0x004026f0, kPassList8700},   {0x004027b8, kPassListFa18},
    {0x00433370, kPassHud},         {0x003f6ff0, kPose},            {0x003f3660, kCamera},
};
constexpr size_t kN = sizeof kPoints / sizeof kPoints[0];

const char* const kPassNames[kPassCount] = {"tfrag",        "tie",          "shrub",      "sky",         "mobys",       "mobys (mode 2)",
                                            "moby draw",    "moby shadows", "drop shadows", "particles", "decals",      "lens flare",
                                            "screen fx",    "set 8 setup",  "list 0x1e8500", "list 0x1e8900", "list 0x1e8b00",
                                            "list 0x1e8700", "list 0x1dfa18", "hud",       "frame"};

bool g_on = false, g_check = false;
bool g_quiet = false;  // (frame_hooks_quiet)
HookFn g_prev[kN] = {};
uint64_t g_calls[kN] = {}, g_other_overlay = 0;
std::vector<PassRange> g_cur, g_last;  // the ranges being noted; those of the last draw frame completed
std::vector<Pose> g_cur_poses, g_last_poses;
std::atomic<uint64_t> g_frame{0};

// ---- the check ----
uint64_t g_from = 2000, g_to = 3000;
// the ranges of the frames the chains being sent were built in: [0] this host frame's, [1] the one before, [2] before it
std::array<std::vector<PassRange>, 3> g_sets;
uint64_t g_set_frame = ~0ull;
vu1::StartHook g_prev_start;
std::map<uint64_t, std::string> g_names;
// per program: the starts by the innermost range they are in (kPassCount: in none; kPassCount + 1: no tag known)
std::map<std::string, std::array<uint64_t, kPassCount + 2>> g_by_pass;
// per program, the frame's starts: inside the ranges of its pass (A), all (B: the batch MRP's start hooks see them all)
struct Tally {
    uint64_t a = 0, b = 0;
};
std::map<std::string, Tally> g_frame_tally;
std::map<std::string, std::array<uint64_t, 3>> g_frames;  // per program: frames compared, frames A != B, starts
int g_notes = 0;
uint64_t g_boot_starts = 0;  // the starts while the boot module's code is in memory (not checked)

uint32_t cursor() { return ee_read<uint32_t>(LV(kCursor)); }  // (the level in memory's: src/game/level_map.h)

// the pass of a program (its starts belong inside that pass's ranges), -1: none the check asserts
int program_pass(const std::string& name) {
    if (name.rfind("tfrag", 0) == 0) return kPassTfrag;
    if (name.rfind("tie", 0) == 0) return kPassTie;
    if (name.rfind("shrub", 0) == 0) return kPassShrub;
    if (name == "mobys") return kPassMobyDraw;
    return -1;
}
bool pass_is(int range_pass, int want) {
    if (want == kPassMobyDraw) return range_pass == kPassMobyDraw || range_pass == kPassMobys || range_pass == kPassMobys2;
    return range_pass == want;
}

void rotate(uint64_t f) {
    if (f == g_set_frame) return;
    g_set_frame = f;
    for (const auto& [name, t] : g_frame_tally) {  // (the frame before's starts compared)
        auto& fr = g_frames[name];
        ++fr[0];
        fr[2] += t.b;
        if (t.a != t.b) {
            ++fr[1];
            if (g_notes < 30) {
                ++g_notes;
                std::fprintf(stderr, "[frame hooks] frame %llu: %s: %llu starts inside its pass's ranges, %llu in all\n",
                             static_cast<unsigned long long>(f - 1), name.c_str(), static_cast<unsigned long long>(t.a),
                             static_cast<unsigned long long>(t.b));
            }
        }
    }
    g_frame_tally.clear();
    g_sets[2] = std::move(g_sets[1]);
    g_sets[1] = std::move(g_sets[0]);
    g_sets[0].clear();
}

// orig: (none) the outermost VU1 start hook (the check): the start placed in the chain, then handed on
bool on_start(vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick) {
    const uint64_t f = g_frame.load(std::memory_order_relaxed);
    if (g_check && f >= g_from && f <= g_to && !lv_here()) {
        ++g_boot_starts;  // (the boot module's code in memory: its own draws, the loading screen's mobys; no level 1 hook saw them)
    } else if (g_check && f >= g_from && f <= g_to) {
        rotate(f);
        const auto it = g_names.find(hash);
        const std::string name = it != g_names.end() ? it->second : std::string("?");
        // the tag the start's MSCAL came with: the last piece of the stream at or before the code
        const int64_t at = gs::gs_global().vif1_code_at();
        const std::vector<DmaSource>& src = hw_dma_sources();
        int inner = kPassCount + 1;
        bool in_own = false;
        const int want = program_pass(name);
        if (at >= 0 && !src.empty()) {
            const auto s = std::upper_bound(src.begin(), src.end(), static_cast<uint32_t>(at), [](uint32_t o, const DmaSource& d) { return o < d.offset; });
            if (s != src.begin()) {
                const uint32_t tag = std::prev(s)->tag & 0x01fffff0u;
                inner = kPassCount;
                uint32_t best = ~0u;
                // the sets from the frame the chain was built in (the one before this one) on; the innermost range holding the tag
                for (int k : {1, 0, 2}) {
                    bool found = false;
                    for (const PassRange& r : g_sets[static_cast<size_t>(k)]) {
                        if (tag < (r.first & 0x01fffff0u) || tag >= (r.end & 0x01fffff0u)) continue;
                        found = true;
                        if (r.pass != kPassFrame && r.end - r.first < best) {
                            best = r.end - r.first;
                            inner = r.pass;
                        }
                        if (want >= 0 && pass_is(r.pass, want)) in_own = true;
                    }
                    if (found) break;
                }
                if (inner == kPassCount && best == ~0u) {  // (only the frame's whole range, or none)
                    for (const auto& set : g_sets)
                        for (const PassRange& r : set)
                            if (r.pass == kPassFrame && tag >= (r.first & 0x01fffff0u) && tag < (r.end & 0x01fffff0u)) inner = kPassFrame;
                }
            }
        }
        static uint64_t noted_frame = ~0ull;
        if (inner >= kPassCount && g_notes < 30 && noted_frame != f) {  // (a start in no noted range: where its tag is, once a frame)
            ++g_notes;
            noted_frame = f;
            uint32_t tag = 0;
            if (at >= 0 && !src.empty()) {
                const auto s = std::upper_bound(src.begin(), src.end(), static_cast<uint32_t>(at), [](uint32_t o, const DmaSource& d) { return o < d.offset; });
                if (s != src.begin()) tag = std::prev(s)->tag;
            }
            uint32_t lo = ~0u, hi = 0;
            for (const auto& set : g_sets)
                for (const PassRange& r : set)
                    if (r.pass == kPassFrame) lo = std::min(lo, r.first), hi = std::max(hi, r.end);
            std::fprintf(stderr, "[frame hooks] frame %llu: a %s start (micro %03x) in no noted range: stream offset %lld, tag %08x (the frames' ranges %08x..%08x)\n",
                         static_cast<unsigned long long>(f), name.c_str(), start, static_cast<long long>(at), tag, lo, hi);
        }
        ++g_by_pass[name][static_cast<size_t>(inner)];
        if (want >= 0) {
            Tally& t = g_frame_tally[name];
            ++t.b;
            if (in_own) ++t.a;
        }
    }
    return g_prev_start ? g_prev_start(vu, start, hash, fn, kick) : false;
}

// orig: (none) a call at a hook point: the generated function (or the hook before this one), around it the notes
eer::TrRet on_call(size_t i, TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                   uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    auto run = [&]() {
        return g_prev[i] != nullptr ? g_prev[i](orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                                    : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    };
    if (!lv_here()) {  // (the boot module's code, a level without a map: not these functions; src/game/level_map.h)
        ++g_other_overlay;
        return run();
    }
    if (g_quiet) return run();
    ++g_calls[i];
    const int kind = kPoints[i].kind;
    if (kind == kPose) {
        const Pose p{static_cast<uint32_t>(a0), static_cast<uint32_t>(a1)};
        g_cur_poses.push_back(p);
        if (g_moby_pose_observer != nullptr) g_moby_pose_observer(p.rec, p.work);
        return run();
    }
    if (kind == kCamera) {
        const eer::TrRet r = run();
        if (g_after_camera != nullptr) g_after_camera();
        return r;
    }
    const bool check_world = kind == kPassFrame && native::checking();
    if (kind == kPassFrame) native::marker_only = native::can_omit_chains();
    if (check_world) native::check_begin();
    const uint32_t first = cursor();
    const eer::TrRet r = run();
    if (native::marker_only && kind >= kPassTfrag && kind <= kPassShrub && cursor() > first) {
        // A CNT with one quadword of VIF NOPs keeps the pass in the game's DMA
        // stream. No geometry, REF or VU1 start crosses the render-thread boundary.
        ee_write<uint64_t>(first, 0x10000001u);
        ee_write<uint64_t>(first + 8, 0);
        ee_write<uint64_t>(first + 16, 0);
        ee_write<uint64_t>(first + 24, 0);
        ee_write<uint32_t>(LV(kCursor), first + 32);
    }
    const uint32_t end = cursor();
    const PassRange pr{kind, first, end};
    g_cur.push_back(pr);
    if (g_check) {
        rotate(g_frame.load(std::memory_order_relaxed));
        g_sets[0].push_back(pr);
    }
    if (g_pass_observer != nullptr) g_pass_observer(kind, first, end);
    if (kind == kPassFrame) {  // (the draw frame done: its notes complete)
        g_last.swap(g_cur);
        g_cur.clear();
        g_last_poses.swap(g_cur_poses);
        g_cur_poses.clear();
        if (check_world) native::check_end();
        if (g_frame_observer != nullptr) g_frame_observer();
        native::marker_only = false;
    } else if (g_cur.size() > 65536) {  // (a mode drawing without the draw frame: bounded)
        g_cur.clear();
        g_cur_poses.clear();
    }
    return r;
}

template <size_t I>
eer::TrRet hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0,
                float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    return on_call(I, orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
}
template <size_t... I>
constexpr std::array<HookFn, kN> hook_table(std::index_sequence<I...>) {
    return {&hook<I>...};
}
constexpr std::array<HookFn, kN> kHooks = hook_table(std::make_index_sequence<kN>{});

}  // namespace

const char* pass_name(int pass) { return pass >= 0 && pass < kPassCount ? kPassNames[pass] : "?"; }
const std::vector<PassRange>& frame_passes() { return g_last; }
const std::vector<Pose>& frame_poses() { return g_last_poses; }
bool frame_hooks_on() { return g_on; }
void frame_hooks_quiet(bool quiet) { g_quiet = quiet; }
void frame_hooks_frame(uint64_t frame) { g_frame.store(frame, std::memory_order_relaxed); }

// orig: (none)
bool frame_hooks_install(bool force) {
    auto set = [](const char* v) {
        const char* e = std::getenv(v);
        return e != nullptr && std::atoi(e) != 0;
    };
    g_check = set("RAC3_FRAME_HOOKS_CHECK");
    g_on = g_check || set("RAC3_FRAME_HOOKS") || force;
    if (!g_on) return false;
    for (size_t i = 0; i < kN; ++i) {
        g_prev[i] = dispatch_hook_of(kPoints[i].addr);  // (the MRP's skinning at 0x3f6ff0: called from inside)
        dispatch_set_hook(kPoints[i].addr, kHooks[i]);
    }
    if (g_check) {
        if (const char* e = std::getenv("RAC3_FRAME_HOOKS_FROM")) g_from = std::strtoull(e, nullptr, 10);
        if (const char* e = std::getenv("RAC3_FRAME_HOOKS_TO")) g_to = std::strtoull(e, nullptr, 10);
        int n = 0;
        const Vu1Program* progs = vu1_programs(n);
        for (int i = 0; i < n; ++i) g_names[progs[i].hash] = progs[i].name;
        hw_dma_sources_keep(true);
        g_prev_start = vu1::g_start_hook;
        vu1::g_start_hook = &on_start;
    }
    std::fprintf(stderr, "[frame hooks] on: %zu hook points observed%s\n", kN,
                 g_check ? ", the VU1 starts placed in the noted ranges (the check)" : "");
    return true;
}

// orig: (none)
void frame_hooks_report() {
    if (!g_on) return;
    std::fprintf(stderr, "[frame hooks] calls:");
    for (size_t i = 0; i < kN; ++i)
        std::fprintf(stderr, " %06x %s %llu%s", kPoints[i].addr,
                     kPoints[i].kind == kPose ? "poses" : kPoints[i].kind == kCamera ? "camera" : pass_name(kPoints[i].kind),
                     static_cast<unsigned long long>(g_calls[i]), i + 1 < kN ? "," : "");
    std::fprintf(stderr, "; in another overlay %llu\n", static_cast<unsigned long long>(g_other_overlay));
    if (!g_check) return;
    rotate(g_set_frame + 1);  // (the last frame's starts compared)
    std::fprintf(stderr, "[frame hooks] check, frames %llu..%llu: the VU1 starts by program and the innermost noted range they are in:\n",
                 static_cast<unsigned long long>(g_from), static_cast<unsigned long long>(g_to));
    for (const auto& [name, row] : g_by_pass) {
        std::fprintf(stderr, "    %-10s", name.c_str());
        for (int p = 0; p < kPassCount + 2; ++p)
            if (row[static_cast<size_t>(p)] != 0)
                std::fprintf(stderr, " %s %llu,", p < kPassCount ? pass_name(p) : p == kPassCount ? "(no range)" : "(no tag)",
                             static_cast<unsigned long long>(row[static_cast<size_t>(p)]));
        std::fprintf(stderr, "\n");
    }
    std::fprintf(stderr, "[frame hooks] check: %llu starts while the boot module's code was in memory, left out\n", static_cast<unsigned long long>(g_boot_starts));
    for (const auto& [name, fr] : g_frames)
        std::fprintf(stderr, "[frame hooks] check %s: %llu frames, %llu starts; frames whose starts inside the %s ranges differ from all its starts: %llu\n",
                     name.c_str(), static_cast<unsigned long long>(fr[0]), static_cast<unsigned long long>(fr[2]), pass_name(program_pass(name)),
                     static_cast<unsigned long long>(fr[1]));
}

}  // namespace rac3::mrp
