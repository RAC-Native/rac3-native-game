// orig: (none) The MRP world's scene: see mrp_world_scene.h. rac1-native-game's src/game/render/mrp_world_scene.cpp, ported: the
// walker (the private VU1, the set-up starts on the ported programs, the draws found in the asset), adapted to RAC3's frame (the
// capture at the DMA's kick, the replica's dry spans), its tie program (src/mrp/tie_trace.h) and its asset (world.mrpw v2).
#include <render/mrp_world_scene.h>
#include <formats/generated_pack.h>
#include <game/level_map.h>

#include <host/gs_display.h>
#include <mrp/moby_trace.h>
#include <render/level_assets.h>
#include <render/mrp_lighting.h>
#include <render/mrp_moby_normals.h>
#include <render/mrp_moby_renderer.h>
#include <render/mrp_scene.h>
#include <render/mrp_world_renderer.h>
#include <render/sun_casters.h>
#include <mrp/frame_hooks.h>
#include <mrp/tie_trace.h>
#include <mrp/world_assets.h>
#include <mrp/world_mrp.h>
#include <runtime/ee/ps2_fpu.h>
#include <bit>
#include <bitset>
#include <deque>
#include <string>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_hw_observe.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native.h>
#include <game/vu/vu_programs.h>
#include <platform/platform.h>
#include <profiler/host_profiler.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <deque>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <tuple>
#include <unordered_map>

namespace rac3::mrpw {

std::atomic<int> g_world_renderer{0};
std::atomic<int> g_moby_renderer{1};

namespace {

using Q4 = std::array<uint32_t, 4>;
using mrpt::bits;
using mrpt::q4;
using mrpt::w32;

uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h * 0x100000001b3ull;
}
uint64_t r64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
uint32_t r32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
uint64_t ad_data(const Q4& q) { return static_cast<uint64_t>(q[0]) | static_cast<uint64_t>(q[1]) << 32; }

bool g_installed = false;
constexpr uint32_t kLevelId = 0x1685e8;  // (the LEVEL header's level: src/mrp/mrp_asset_check.cpp)

// ---- the game's thread: the notes, the capture -------------------------------------------------------------------------------

struct Note {
    int pass = 0;
    uint32_t first = 0, end = 0;
    int range = -1;  // its CaptureRange in the capture being made
};
std::vector<Note> g_cur, g_pending;  // the draw frame's world ranges; those of the frame drawn last (its packet not sent yet)
std::shared_ptr<Capture> g_cap;      // the capture being made (the pending packet's)
// (RAC3_MRPW_SCENE_CHECK) the stream's world spans the start hook places the real starts in, and the capture they go to
const bool g_check_mode = std::getenv("RAC3_MRPW_SCENE_CHECK") != nullptr;
// (RAC3_MRPM_FALLBACK_CHECK) the same for the moby ranges left to the replica: its starts there against the walker's runs of them
const bool g_fb_check = std::getenv("RAC3_MRPM_FALLBACK_CHECK") != nullptr;
std::shared_ptr<const mrpm::MrpFrame> g_pending_mobys;  // the mobys of the draw frame whose packet is pending
// the moby ranges' decisions (the report)
struct MobyCapStats {
    uint64_t frames = 0, dry = 0, wet_off = 0, wet_assets = 0, wet_class = 0, pieces_no_moby = 0, lacking = 0;
    std::map<int, uint64_t> wet_by_class;
} g_mcs;
std::vector<std::pair<uint32_t, uint32_t>> g_check_spans;
std::vector<Capture*> g_check_span_cap;  // (the check: each span's capture - a stream can carry the effects of the frame drawn before and the next packet's start)
std::shared_ptr<Capture> g_check_target;
uint64_t g_serial = 0;
std::deque<std::shared_ptr<WorldFrame>> g_ready;  // captured, not taken with a frame yet (the game's thread)

}  // namespace

const char* program_name(Program p) {
    static const char* n[kPrograms] = {"tfrag A", "tfrag B", "tie A", "tie B", "shrub A", "shrub B", "mobys", "particles", "set 8"};
    return p == Program::None ? "none" : n[static_cast<int>(p)];
}

uint32_t mark_of(uint64_t serial, int pass) { return static_cast<uint32_t>(((serial & 0x07ffffffu) << 3) | static_cast<uint64_t>(pass & 7)) | 0x40000000u; }

namespace {
std::mutex g_other_m;
std::map<std::pair<int, int>, uint64_t> g_other;  // (a moby's class -> the asset class its draws were found in, when not its own)
}  // namespace

uint32_t moby_mark_of(uint64_t serial, uint32_t k) { return 0x80000000u | static_cast<uint32_t>((serial & 0x3ffffu) << 12) | (k & 0xfffu); }

namespace {
bool moby_note(int pass) { return pass == mrp::kPassMobys || pass == mrp::kPassMobys2 || pass == mrp::kPassMobyDraw; }
// (M6) a frame hook's pass -> the capture's effects range (-1: not one)
int fx_pass_of(int pass) {
    if (pass == mrp::kPassSky) return kPassSkyRange;
    if (pass == mrp::kPassParticles) return kPassParticleRange;
    if (pass == mrp::kPassSet8) return kPassSet8Range;
    return -1;
}
// (M6, RAC3_MRPW_FX=0: the effects left to the replica, as M5)
bool fx_on() {
    static const bool on = std::getenv("RAC3_MRPW_FX") == nullptr || std::atoi(std::getenv("RAC3_MRPW_FX")) != 0;
    return on;
}
// the level and its class pointer tables as the draw frame left them (the packet is sent at the next frame's start: at a level's end
// the level's number and tables are the next level's by then, docs/renderer-port.md M6)
struct DrawnLevel {
    int level = -1;
    std::vector<uint32_t> tie_class_ee, shrub_class_ee;
};
DrawnLevel g_cur_level, g_pending_level;
native::World g_pending_world;
RenderView g_pending_view;  // (the draw frame's view, render_view.h)
uint32_t g_pending_casters = 0;  // (its casters: sun_casters.h)
// (M6) the effects' notes of the packet whose world capture is complete (its frame drawn) while its last transfer is still to come,
// and the frame they go to
struct FxOpen {
    std::shared_ptr<WorldFrame> wf;
    std::vector<Note> notes;
    uint32_t max_end = 0;
};
FxOpen g_fx_open;
void fx_close();
}  // namespace

namespace {
uint64_t g_fx_notes[3] = {}, g_fx_pieces[3] = {};  // (the report: the effects' non-empty notes, the pieces captured)
}
void scene_note_pass(int pass, uint32_t first, uint32_t end) {
    if (end <= first) return;
    if (fx_pass_of(pass) >= 0) ++g_fx_notes[fx_pass_of(pass) - kPassSkyRange];
    if ((pass < mrp::kPassTfrag || pass > mrp::kPassShrub) && !moby_note(pass) && !(fx_on() && fx_pass_of(pass) >= 0)) return;
    if (g_cur.empty()) {  // (the draw frame's first note: its level)
        g_cur_level.level = static_cast<int>(ee_read<uint32_t>(kLevelId));
        g_cur_level.tie_class_ee.clear();
        g_cur_level.shrub_class_ee.clear();
        if (g_cur_level.level == 1) {  // (level 1's class pointer tables: docs/formats/level-core.md)
            for (uint32_t k = 0; k < 78; ++k) g_cur_level.tie_class_ee.push_back(ee_read<uint32_t>(0x23c580 + 4 * k));
            for (uint32_t k = 0; k < 22; ++k) g_cur_level.shrub_class_ee.push_back(ee_read<uint32_t>(0x2384f0 + 4 * k));
        } else if (lv_here()) {  // (another level's, by its map: the counts the passes read, 0x1e0f50 / 0x1e0e40; src/game/level_map.h)
            const uint32_t nt = std::min<uint32_t>(ee_read<uint32_t>(LV(0x1e0f50)), 4096), ns = std::min<uint32_t>(ee_read<uint32_t>(LV(0x1e0e40)), 4096);
            for (uint32_t k = 0; k < nt; ++k) g_cur_level.tie_class_ee.push_back(ee_read<uint32_t>(LV(0x23c580) + 4 * k));
            for (uint32_t k = 0; k < ns; ++k) g_cur_level.shrub_class_ee.push_back(ee_read<uint32_t>(LV(0x2384f0) + 4 * k));
        }
    }
    g_cur.push_back(Note{pass, first & 0x01fffff0u, end & 0x01fffff0u, -1});
}

namespace {
void start_build(std::shared_ptr<WorldFrame> wf);
// the capture made so far finished (the frame's world complete), its build started
void finish_capture() {
    if (!g_cap) return;
    auto wf = std::make_shared<WorldFrame>();
    wf->cap = std::move(g_cap);
    g_cap.reset();
    // (M6) its effects' ranges stay open: the packet's last transfer (the particles, the 2D) comes after the next draw frame
    fx_close();
    g_fx_open.wf = wf;
    for (const Note& r : g_pending)
        if (fx_pass_of(r.pass) >= 0) {
            g_fx_open.notes.push_back(r);
            g_fx_open.max_end = std::max(g_fx_open.max_end, r.end);
        }
    g_pending.clear();
    start_build(wf);
    g_ready.push_back(std::move(wf));
    while (g_ready.size() > 4) g_ready.pop_front();
}
}  // namespace

void scene_frame_drawn() {
    // (a packet noted but never sent: its notes dropped with the next draw frame's)
    if (g_cap) finish_capture();
    g_pending.swap(g_cur);
    g_cur.clear();
    g_pending_level = g_cur_level;
    g_pending_view = render_view_snapshot();
    g_pending_casters = sun_casters_put(g_pending_level.level, g_pending_view);
    unsigned passes = 0;
    for (const auto& note : g_pending)
        if (note.pass >= mrp::kPassTfrag && note.pass <= mrp::kPassShrub) passes |= 1u << note.pass;
    g_pending_world = native::put_world(g_pending_level.level, g_pending_view, passes);
    mrpm::mrp_scene_frame_drawn();
    g_pending_mobys = mrpm::mrp_scene_pending();
}

// orig: (none) (the game's thread, at the capture's start) whether the moby ranges of the pending packet are drawn by this renderer:
// every moby the draw loop drew of a class the assets have, with its textures (the frame's ranges left whole to the replica otherwise:
// the moby program's starts leave state the next ones read, the Q, vi13, the output buffers; mrp_moby_renderer.h)
bool decide_mobys(int level) {
    ++g_mcs.frames;
    if (g_moby_renderer.load(std::memory_order_relaxed) == 0) {
        ++g_mcs.wet_off;
        return false;
    }
    const std::shared_ptr<const mrpm::MobyAssets> MA = mrpm::moby_assets_ready(level);
    if (MA == nullptr || !g_pending_mobys) {
        ++g_mcs.wet_assets;
        return false;
    }
    // (RAC3_MRPM_FALLBACK=replica: the frame's ranges left whole to the replica when a moby's class is not in the assets; by default
    // such a moby's draws are run on their program by the walker, their kicks drawn as GS streams: Build::on_start)
    static const bool frame_fallback = std::getenv("RAC3_MRPM_FALLBACK") != nullptr && std::strcmp(std::getenv("RAC3_MRPM_FALLBACK"), "replica") == 0;
    bool lacking = false;
    for (const mrpm::MrpMoby& m : g_pending_mobys->mobys)
        if (MA->drawable_ids.count(m.class_id) == 0) {
            ++g_mcs.wet_by_class[m.class_id];
            lacking = true;
        }
    if (lacking) ++g_mcs.lacking;
    if (lacking && frame_fallback) {
        ++g_mcs.wet_class;
        return false;
    }
    ++g_mcs.dry;
    return true;
}

// (M24) bytes appended to a vector by resize and memcpy: vector<uint8_t>::insert of a pointer range compiles to a byte loop here
// (GCC 15, -O2), a tenth of the game thread's time on level 1 in the stream captures and the journal
[[maybe_unused]] inline void append_bytes(std::vector<uint8_t>& v, const uint8_t* b, const uint8_t* e) {
    const size_t at = v.size(), n = static_cast<size_t>(e - b);
    v.resize(at + n);
    if (n != 0) std::memcpy(v.data() + at, b, n);
}
// (M31) RAC3_PERF_CAPTURE_SLICES: 1 (the default) the ranges' pieces kept as slices of the transfers' streams (their buffers held:
// ee_hw_observe.h's DmaStream) and copied out by the scene's workers before their walks, not on the game's thread at the kick; 0 copied
// at the kick, as before; 2 both, the workers' copy compared with the kick's. The scene check and the fallback check copy at the kick.
int slices_mode() {
    static const int m = std::getenv("RAC3_PERF_CAPTURE_SLICES") == nullptr ? 1 : std::atoi(std::getenv("RAC3_PERF_CAPTURE_SLICES"));
    return g_check_mode || g_fb_check ? 0 : m;
}
inline void append_cap(CaptureBytes& v, const uint8_t* b, const uint8_t* e) {
    const size_t at = v.size(), n = static_cast<size_t>(e - b);
    v.resize(at + n);
    if (n != 0) std::memcpy(v.data() + at, b, n);
}
std::atomic<uint64_t> g_late_bytes{0}, g_late_ranges{0}, g_late_checked{0}, g_late_differ{0};
// orig: (none) (M31) a range's slices copied into its bytes, in order, the streams' buffers let go (`final`: the range complete, at
// its walk; =2 compared with the bytes copied at the kick)
void capture_bytes(CaptureRange& cr, bool final) {
    if (!cr.slices.empty()) {
        size_t total = cr.bytes.size();
        for (const CaptureRange::Slice& sl : cr.slices) total += sl.o1 - sl.o0;
        size_t at = cr.bytes.size();
        g_late_bytes.fetch_add(total - at, std::memory_order_relaxed);
        g_late_ranges.fetch_add(1, std::memory_order_relaxed);
        cr.bytes.resize(total);
        for (const CaptureRange::Slice& sl : cr.slices) {
            std::memcpy(cr.bytes.data() + at, sl.s->data() + sl.o0, sl.o1 - sl.o0);
            at += sl.o1 - sl.o0;
        }
        cr.slices.clear();
    }
    if (final && slices_mode() == 2) {
        g_late_checked.fetch_add(1, std::memory_order_relaxed);
        const bool same = cr.check.size() == cr.bytes.size() && cr.bytes.size() == cr.size &&
                          (cr.bytes.empty() || std::memcmp(cr.check.data(), cr.bytes.data(), cr.bytes.size()) == 0);
        if (!same && g_late_differ.fetch_add(1, std::memory_order_relaxed) < 10)
            std::fprintf(stderr, "[mrpw] capture slices: a range of pass %d differs (%zu bytes copied at the kick, %zu by the slices, %u counted)\n", cr.pass,
                         cr.check.size(), cr.bytes.size(), cr.size);
        cr.check.clear();
        cr.check.shrink_to_fit();
    }
}
// orig: (none) (M31) the stream's bytes [o0, o1) taken into a range: a slice of the stream's buffer (slices_mode), else copied
void cap_take(CaptureRange& cr, const uint8_t* bytes, uint32_t o0, uint32_t o1) {
    const int mode = slices_mode();
    const DmaStreamRef* now = mode != 0 ? hw_dma_stream_now() : nullptr;
    if (now == nullptr || !*now || (*now)->data() != bytes || (*now)->n < o1) {
        capture_bytes(cr, false);  // (the slices before it first: the bytes in order)
        append_cap(cr.bytes, bytes + o0, bytes + o1);
    } else if (!cr.slices.empty() && cr.slices.back().s == *now && cr.slices.back().o1 == o0) {
        cr.slices.back().o1 = o1;
    } else {
        cr.slices.push_back(CaptureRange::Slice{*now, o0, o1});
    }
    if (mode == 2) append_cap(cr.check, bytes + o0, bytes + o1);
    cr.size += o1 - o0;
}
uint64_t g_stream_serial = 0;  // (the check: the streams seen, for the report)
uint64_t g_level_change_skips = 0;  // (the level-change frames left to the replica)
// (testing, RAC3_MRPW_TFBDBG=<serial>) the captures whose tfrag B starts' VU1 states are kept and compared (15 from that serial)
bool tfb_window(uint64_t serial) {
    static const char* e = std::getenv("RAC3_MRPW_TFBDBG");
    if (e == nullptr) return false;
    const uint64_t a = std::strtoull(e, nullptr, 10);
    return serial >= a && serial < a + 15;
}
void scene_vif1_stream(const uint8_t* bytes, size_t n, const DmaSource* pieces, size_t npieces) {
    scene_preload_level();
    if (g_world_renderer.load(std::memory_order_relaxed) == 0 || (g_pending.empty() && g_fx_open.notes.empty()) || npieces == 0) return;
    std::vector<gs::Gs::DrySpan> spans;
    std::vector<Capture*> span_cap;  // (each span's capture: the check's)
    std::vector<std::pair<uint32_t, uint32_t>> fb_spans;  // (RAC3_MRPM_FALLBACK_CHECK)
    uint32_t max_end = 0;  // (the world's and the mobys' ranges: the effects' complete apart)
    for (const Note& r : g_pending)
        if (fx_pass_of(r.pass) < 0) max_end = std::max(max_end, r.end);
    bool past = false, fx_past = false;
    // (M6) an effects range's piece: into its capture's effects ranges, its span dry with its DIRECT primitives this renderer's
    auto fx_piece = [&](Capture& c, Note& r, uint32_t tag, uint32_t o0, uint32_t o1) {
        bool first = false;
        if (r.range < 0) {
            r.range = static_cast<int>(c.fx.size());
            CaptureRange cr;
            cr.pass = fx_pass_of(r.pass);
            cr.first = r.first;
            cr.end = r.end;
            cr.mark = mark_of(c.serial, cr.pass);
            c.fx.push_back(std::move(cr));
            first = true;
        }
        CaptureRange& cr = c.fx[static_cast<size_t>(r.range)];
        ++g_fx_pieces[cr.pass - kPassSkyRange];
        cr.src.emplace_back(cr.size, 0u);
        (void)tag;
        cap_take(cr, bytes, o0, o1);
        if (!first && !spans.empty() && spans.back().end == o0 && spans.back().gif && span_cap.back() == &c) spans.back().end = o1;
        else {
            spans.push_back(gs::Gs::DrySpan{o0, o1, first ? cr.mark : 0u, false, true});
            span_cap.push_back(&c);
        }
    };
    std::vector<uint32_t> last_end;  // per capture range: the stream offset its last piece ended at (the mobys' dry stretches)
    bool level_skip = false;
    for (size_t i = 0; i < npieces; ++i) {
        const uint32_t tag = pieces[i].tag & 0x01fffff0u;
        const uint32_t o0 = pieces[i].offset, o1 = i + 1 < npieces ? pieces[i + 1].offset : static_cast<uint32_t>(n);
        if (tag >= max_end) past = true;
        if (!g_fx_open.notes.empty() && g_fx_open.wf) {  // (the effects of the packet whose frame was drawn: its last transfer)
            if (tag >= g_fx_open.max_end) fx_past = true;
            Note* fh = nullptr;
            for (Note& r : g_fx_open.notes)
                if (tag >= r.first && tag < r.end) fh = &r;
            if (fh != nullptr) {
                // (sent after the next level is in memory: the replica's, as the level-change frame below)
                if (o1 > o0 && static_cast<int>(hw_dma_view_read32(kLevelId)) == g_fx_open.wf->cap->level) fx_piece(*g_fx_open.wf->cap, *fh, tag, o0, o1);
                continue;
            }
        }
        Note* hit = nullptr;
        Note* moby_outer = nullptr;  // (the moby passes' ranges: the outermost; the draw loop's inside them dry)
        bool in_draw = false;
        Note* fx_hit = nullptr;
        for (Note& r : g_pending) {
            if (tag < r.first || tag >= r.end) continue;
            if (fx_pass_of(r.pass) >= 0) {
                fx_hit = &r;
            } else if (r.pass <= mrp::kPassShrub) {
                hit = &r;
            } else {
                if (moby_outer == nullptr || r.end - r.first > moby_outer->end - moby_outer->first) moby_outer = &r;
                if (r.pass == mrp::kPassMobyDraw) in_draw = true;
            }
        }
        if (fx_hit != nullptr) hit = fx_hit;  // (an effects range inside another: the effects')
        if (hit == nullptr && moby_outer != nullptr && g_moby_renderer.load(std::memory_order_relaxed) != 0) hit = moby_outer;
        if (hit == nullptr || o1 <= o0) continue;
        // (the level-change frame: the packet kicked after the next level is in memory - its notes of the level before no longer
        // the chain's layout; the frame left whole to the replica, as the faithful path draws it)
        // (the effects' ranges too: the sky's comes first, and a capture begun by it let the world's through)
        if (!g_cap && static_cast<int>(hw_dma_view_read32(kLevelId)) != g_pending_level.level) {
            if (!level_skip) ++g_level_change_skips;
            level_skip = true;
        }
        if (level_skip) continue;
        if (!g_cap) {
            g_cap = std::make_shared<Capture>();
            g_cap->serial = ++g_serial;
            g_cap->level = g_pending_level.level;  // (the draw frame's, not the kick's: DrawnLevel)
            g_cap->tie_class_ee = g_pending_level.tie_class_ee;
            g_cap->shrub_class_ee = g_pending_level.shrub_class_ee;
            g_cap->view = g_pending_view;
            g_cap->casters = g_pending_casters;
            g_cap->native_world = g_pending_world;
            g_cap->mobys = g_pending_mobys;
            g_cap->mobys_dry = decide_mobys(g_cap->level);
        }
        if (hit == fx_hit) {
            fx_piece(*g_cap, *hit, tag, o0, o1);
            continue;
        }
        bool first = false;
        if (hit->range < 0) {
            hit->range = static_cast<int>(g_cap->ranges.size());
            CaptureRange cr;
            cr.pass = hit->pass <= mrp::kPassShrub ? hit->pass : kPassMobyRange;
            cr.first = hit->first;
            cr.end = hit->end;
            cr.mark = cr.pass == kPassMobyRange ? 0u : mark_of(g_cap->serial, cr.pass);
            g_cap->ranges.push_back(std::move(cr));
            first = true;
        }
        CaptureRange& cr = g_cap->ranges[static_cast<size_t>(hit->range)];
        if (cr.pass != kPassMobyRange && g_cap->native_world.marker_only) {
            spans.push_back(gs::Gs::DrySpan{o0, o1, first ? cr.mark : 0u});
            span_cap.push_back(g_cap.get());
            continue;
        }
        {  // (a REF at the chain's own level: its data's EE address)
            // (M31: the tag as the walk read it - the widened picture's page where the part's walk reads one beside memory)
            const uint64_t t = static_cast<uint64_t>(hw_dma_view_read32(tag)) | static_cast<uint64_t>(hw_dma_view_read32(tag + 4)) << 32;
            const uint32_t id = static_cast<uint32_t>(t >> 28) & 7, qwc = static_cast<uint32_t>(t & 0xffff);
            const bool ref = (id == 3 || id == 4) && 16u + 16u * qwc == o1 - o0;
            cr.src.emplace_back(cr.size, ref ? static_cast<uint32_t>(t >> 32) & 0x01fffff0u : 0u);
        }
        cap_take(cr, bytes, o0, o1);
        if (cr.pass != kPassMobyRange) {
            if (!first && !spans.empty() && spans.back().end == o0 && !spans.back().gif && span_cap.back() == g_cap.get()) spans.back().end = o1;
            else {
                spans.push_back(gs::Gs::DrySpan{o0, o1, first ? cr.mark : 0u});
                span_cap.push_back(g_cap.get());
            }
            continue;
        }
        // the mobys' range: the draw loops' pieces dry when the frame's mobys are all drawable here, a mark at each dry stretch
        if (last_end.size() <= static_cast<size_t>(hit->range)) last_end.resize(static_cast<size_t>(hit->range) + 1, ~0u);
        CaptureRange::Piece pc;
        pc.moby = g_cap->mobys ? g_cap->mobys->moby_at(tag) : -1;
        pc.dry = in_draw && g_cap->mobys_dry;
        pc.fbcheck = in_draw && !g_cap->mobys_dry && g_fb_check;
        if (in_draw && pc.moby < 0) ++g_mcs.pieces_no_moby;
        const bool cont = !cr.pieces.empty() && cr.pieces.back().dry && last_end[static_cast<size_t>(hit->range)] == o0;
        if (pc.dry && !cont) {
            static uint32_t k = 0;
            pc.mark = moby_mark_of(g_cap->serial, ++k);
        }
        last_end[static_cast<size_t>(hit->range)] = o1;
        cr.pieces.push_back(pc);
        if (pc.dry) {
            if (cont && !spans.empty() && spans.back().end == o0 && span_cap.back() == g_cap.get()) spans.back().end = o1;
            else {
                spans.push_back(gs::Gs::DrySpan{o0, o1, pc.mark, true});
                span_cap.push_back(g_cap.get());
            }
        }
        if (pc.fbcheck) {
            if (!fb_spans.empty() && fb_spans.back().second == o0) fb_spans.back().second = o1;
            else fb_spans.emplace_back(o0, o1);
        }
    }
    if (g_check_mode) {  // (the check: the replica runs the world's programs, their starts in these spans recorded)
        g_check_spans.clear();
        g_check_span_cap = span_cap;
        ++g_stream_serial;
        for (size_t k = 0; k < spans.size(); ++k) {
            g_check_spans.emplace_back(spans[k].first, spans[k].end);
            if (span_cap[k] != nullptr) span_cap[k]->check_spans.push_back(Capture::CheckSpan{g_stream_serial, spans[k].first, spans[k].end});
        }
        g_check_target = g_cap ? g_cap : g_fx_open.wf ? g_fx_open.wf->cap : nullptr;  // (the effects of the frame drawn before: theirs)
    } else {
        if (!spans.empty()) host::gs_display_vif1_dry(spans);
        if (g_fb_check) {  // (the moby ranges left to the replica: its starts there recorded)
            g_check_spans = fb_spans;
            g_check_span_cap.assign(fb_spans.size(), g_cap.get());
            g_check_target = g_cap;
        }
    }
    // (the level change's packet: its notes dropped at once, nothing captured. The loading screen draws without a frame drawn here, in the
    // same buffers: notes kept until a packet as long as the old one went on matching its packets, each counted as another frame)
    if (level_skip) g_pending.clear();
    if (past && g_cap) finish_capture();  // (the stream went past the last world range: the frame's world is complete)
    if (fx_past && !g_check_mode) fx_close();  // (and past the effects of the frame drawn before; the check's: at the take, its starts recorded)
}

std::string world_asset_dir() {
    const char* r = std::getenv("RAC3_MRPW_DIR");
    return r != nullptr ? r : "assets/generated/mrp/world";
}

namespace {
void check_compare(WorldFrame& wf);
}

std::shared_ptr<WorldFrame> scene_take() {
    if (g_cap) finish_capture();
    fx_close();
    for (const auto& w : g_ready)  // (the effects of a frame whose capture was finished here)
        if (!w->fx_started) {
            g_fx_open.wf = w;
            fx_close();
        }
    if (g_ready.empty()) return nullptr;
    auto wf = std::move(g_ready.front());
    g_ready.pop_front();
    if (g_check_mode || g_fb_check) {
        wf->ready();
        check_compare(*wf);
    }
    return wf;
}

// ---- the assets ----------------------------------------------------------------------------------------------------------------

struct WorldAssets {
    int level = -1;
    bool ok = false;
    World w;
    TfragLevel tl;
    // the tfrag images by their first 5 qwords and lod
    std::unordered_multimap<uint64_t, std::pair<int, int>> tfrag_idx;
    // the shrub packets by their header, GIF tags, positions and UVs (as unpacked, before the set-up start)
    std::unordered_multimap<uint64_t, const ShrubPacket*> shrub_idx;
    // the tie draws (each one as each of its starts has it, mrpt::tie_draw_as) by their key (tie_key below), their class and packet
    // (M28c) each with its class and packet and what tie_matches works out of it alone (the index's entries: no lookup per candidate)
    struct TieView {
        TieDraw d;
        const TieClass* cls = nullptr;
        const TiePacket* pk = nullptr;
        std::vector<uint8_t> readq;   // per list qword q (0-based): a kicked vertex reads qword q + 1 (tie_matches' loop past the chain)
        std::vector<uint8_t> skel_ad; // per skel entry: an A+D texture op kicks it (its first two words may differ)
    };
    std::deque<TieView> tie_views;
    std::unordered_multimap<uint64_t, const TieView*> tie_idx;
    std::unordered_map<const TieDraw*, std::pair<const TieClass*, const TiePacket*>> tie_of;
    // the GPU templates, made at their first draw (by the asset record they are of)
    std::unordered_map<const ShrubPacket*, std::unique_ptr<GpuTpl>> shrub_tpl;  // (pass=2: rac3-wscene2)
    std::unordered_map<const TieDraw*, std::unique_ptr<GpuTpl>> tie_tpl;        // (pass=1: rac3-wscene)
    std::unordered_map<const void*, std::unique_ptr<GpuTpl>> moby_tpl;  // (the mobys': their walk's own, on its thread)
    std::shared_ptr<const mrpm::MobyAssets> mobys;                     // the level's moby assets, whose packets moby_tpl is of: held as long
    std::unordered_map<const ShrubPacket*, std::vector<uint8_t>> shrub_wr;  // the qwords each shrub packet's VIF list writes
    std::unordered_map<const ShrubPacket*, int> shrub_class_of;              // its class's position in the core's table
    struct CmpSpan {
        uint32_t q0 = 0, nq = 0;
    };
    std::vector<std::array<std::vector<CmpSpan>, 3>> tfrag_spans;  // (M48) contiguous compare spans per (tfrag, lod)
};

const TfragLevel& world_assets_tfrag(const WorldAssets& a) { return a.tl; }

namespace {

LevelAssets<WorldAssets>& g_assets = *new LevelAssets<WorldAssets>("world asset");

uint64_t tfrag_key(const uint8_t* q5, int lod) {
    uint64_t h = 0x9e3779b97f4a7c15ull;
    for (int i = 0; i < 20; ++i) h = mix(h, r32(q5 + 4 * i));
    return mix(h, static_cast<uint64_t>(lod));
}
// a tie draw's key from what the start finds: its registers, the list's place and its first four qwords' w
uint64_t tie_key(const std::vector<uint32_t>& regs, uint32_t l0, const uint8_t* list4, uint32_t nq) {
    uint64_t h = 0x9ce484222325cbf2ull;
    for (uint32_t r : regs) h = mix(h, r);
    h = mix(h, l0);
    for (uint32_t q = 0; q < 4 && q < nq; ++q) h = mix(h, r32(list4 + 16 * q + 12));
    return h;
}
// a shrub packet's key: its header and GIF tags (not its texture prims, which the load and the frame rewrite)
uint64_t shrub_key(const uint8_t* img, size_t bytes) {
    uint64_t h = 0x84222325cbf29ce4ull;
    const uint32_t ntags = bytes >= 16 ? std::min<uint32_t>(r32(img + 4), 6) : 0;
    for (size_t o = 0; o + 4 <= bytes && o < 16 * (1 + static_cast<size_t>(ntags)); o += 4) h = mix(h, r32(img + o));
    return h;
}

}  // namespace

namespace {
std::shared_ptr<const WorldAssets> load_assets(int level) {
    const auto slot = std::make_shared<WorldAssets>();
    WorldAssets& A = *slot;
    A.level = level;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<uint8_t> bytes;  // (loose, or the setup's pack: formats/generated_pack.h)
    if (!generated::read(world_asset_dir() + "/" + level_dir_name(level) + "/world.mrpw", bytes) || !load_world(bytes, A.w)) {
        std::fprintf(stderr, "[mrpw] no MRP world asset for level %d (%s/%s/world.mrpw): run setup.sh\n", level, world_asset_dir().c_str(), level_dir_name(level).c_str());
        return nullptr;
    }
    tfrag_level_build(A.tl, A.w);
    A.tfrag_spans.resize(A.w.tfrags.size());
    for (size_t c = 0; c < A.w.tfrags.size(); ++c)
        for (int l = 0; l < 3; ++l) {
            const TfragEntry& te = A.w.tfrags[c];
            const TfragImage& im = te.lods[static_cast<size_t>(l)];
            if (im.image.size() >= 80) {
                A.tfrag_idx.insert({tfrag_key(im.image.data(), l), {static_cast<int>(c), l}});
                const uint32_t texaddr = r32(im.image.data() + 16 * 4 + 12) & 0xffff;
                const size_t tex0 = texaddr, tex1 = tex0 + 5 * te.textures.size();
                auto& spans = A.tfrag_spans[c][static_cast<size_t>(l)];
                size_t cur_q0 = 0;
                bool in_span = false;
                for (size_t q = 0; q < im.written.size(); ++q) {
                    const bool keep = im.written[q] != 0 && !(q >= tex0 && q < tex1) &&
                                      !(q >= im.colour_addr && q < im.colour_addr + 2u * im.colour_count && ((q - im.colour_addr) & 1) == 0) &&
                                      !(q >= 5 && q <= 8);
                    if (keep && !in_span) {
                        cur_q0 = q;
                        in_span = true;
                    } else if (!keep && in_span) {
                        spans.push_back({static_cast<uint32_t>(cur_q0), static_cast<uint32_t>(q - cur_q0)});
                        in_span = false;
                    }
                }
                if (in_span) spans.push_back({static_cast<uint32_t>(cur_q0), static_cast<uint32_t>(im.written.size() - cur_q0)});
            }
        }
    for (const ShrubClass& c : A.w.shrubs)
        for (const ShrubPacket& p : c.packets)
            if (!p.image.empty()) {
                A.shrub_idx.insert({shrub_key(p.image.data(), p.image.size()), &p});
                A.shrub_wr[&p] = shrub_written(p);
                A.shrub_class_of[&p] = static_cast<int>(c.index);
            }
    for (const TieClass& c : A.w.ties)
        for (const TiePacket& p : c.packets)
            for (const TieDraw& d : p.draws) {
                if (!d.kick_ok) continue;
                for (uint32_t start : {0x000u, 0x002u}) {
                    if ((d.starts & (start == 0 ? 1 : 2)) == 0) continue;
                    WorldAssets::TieView& tv = A.tie_views.emplace_back();
                    tv.d = mrpt::tie_draw_as(d, start);
                    tv.cls = &c;
                    tv.pk = &p;
                    const TieDraw* v = &tv.d;
                    {  // (M28c) tie_matches' per-draw facts: the qwords some kicked vertex reads (s = q + 1), the skel entries an A+D op kicks
                        const size_t nq = v->list.size() / 16;
                        tv.readq.assign(nq, 0);
                        auto mark = [&](uint32_t s) {
                            if (s >= 1 && s - 1 < nq) tv.readq[s - 1] = 1;
                        };
                        for (const TieKickVertex& kv : v->verts) {
                            mark(kv.pos), mark(kv.q), mark(kv.q1), mark(kv.uv);
                            if ((kv.morph & 1) != 0 && kv.pos >= 1) mark(kv.pos - 1u);
                            if ((kv.morph & 2) != 0 && kv.q >= 1) mark(kv.q - 1u);
                            if ((kv.morph & 4) != 0 && kv.q1 >= 1) mark(kv.q1 - 1u);
                        }
                        tv.skel_ad.assign(v->skel.size(), 0);
                        for (size_t k = 0; k < v->skel.size(); ++k)
                            for (const Op& o : v->ops)
                                if (o.kind == OpKind::Texture && (o.index & 0x3ffu) == v->skel[k].off) tv.skel_ad[k] = 1;
                    }
                    A.tie_idx.insert({tie_key(v->regs, v->l0, v->list.data(), static_cast<uint32_t>(v->list.size() / 16)), &tv});
                    A.tie_of[v] = {&c, &p};
                }
            }
    A.ok = true;
    std::fprintf(stderr, "[mrpw] level %d's world asset: %zu tfrags, %zu shrub classes, %zu tie classes (%zu draws) in %.0f ms\n", level, A.w.tfrags.size(), A.w.shrubs.size(),
                 A.w.ties.size(), A.tie_views.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    return slot;
}
}  // namespace

std::shared_ptr<const WorldAssets> world_assets_for(int level) { return g_assets.get(level, load_assets); }

namespace {

// ---- the GPU templates (shrub A, tie A: the asset's kick programs, as the GS reads their kicks) ----

// their words (the renderer binds them), a template's its own (GpuTpl::words); never destroyed: the templates give them back to the end
mrp::GpuWords& g_tw = *new mrp::GpuWords;

// orig: (none) the template's runs: the kick program's stream read as the replica reads the kicks (PRIM of the tags with PRE, the
// A+D writes, the vertex queue of triangles, strips and fans), a run per stretch of triangles with no register write between
struct PlanBuild {
    explicit PlanBuild(GpuTpl& tp) : t(tp) {}
    GpuTpl& t;
    std::vector<GpuTpl::W> writes;
    uint64_t prim = 0;
    bool prim_set = false;
    std::vector<uint16_t> queue;
    std::vector<std::vector<uint32_t>> corners;
    bool fail = false;
    void write(const GpuTpl::W& w) {
        writes.push_back(w);
        if (w.reg == 0x00 && !w.ad) {
            prim = w.v & 0x7ff;
            prim_set = true;
            queue.clear();
        }
    }
    void vertex(uint16_t kv, bool adc) {
        const uint32_t type = prim & 7;
        if (!prim_set || type < 3 || type > 5) {
            fail = true;
            return;
        }
        queue.push_back(kv);
        if (queue.size() < 3) return;
        if (!adc) {
            if (corners.empty() || !writes.empty()) {
                t.writes.push_back(std::move(writes));
                writes.clear();
                corners.emplace_back();
            }
            corners.back().insert(corners.back().end(), queue.end() - 3, queue.end());
        }
        if (type == 3) queue.clear();
        else if (type == 4) queue.erase(queue.begin());
        else queue.erase(queue.begin() + 1);
    }
    void finish() {
        t.tail_writes = std::move(writes);
        for (auto& c : corners) {
            GpuTpl::Run r;
            r.n = static_cast<uint32_t>(c.size());
            r.first = c.empty() ? 0 : t.words.append(g_tw, c.data(), c.size());
            t.runs.push_back(r);
        }
        t.ok = !fail && !t.runs.empty();
    }
};

std::unique_ptr<GpuTpl> make_shrub_tpl(const ShrubPacket& p, const ShrubClass& c, const World& w) {
    auto t = std::make_unique<GpuTpl>();
    t->kind = 1;
    t->shrub = &p;
    const uint32_t n = static_cast<uint32_t>(p.pos.size());
    std::vector<uint32_t> words;
    for (uint32_t k = 0; k < n; ++k)
        for (int l = 0; l < 4; ++l) words.push_back(vun::u_of(static_cast<float>(p.pos[k][static_cast<size_t>(l)])));
    t->pos = t->words.append(g_tw, words.data(), words.size());
    words.clear();
    for (uint32_t k = 0; k < n; ++k) {
        for (int l = 0; l < 3; ++l) words.push_back(vun::u_of(static_cast<float>(p.uv[k][static_cast<size_t>(l)]) * (1.0f / 4096.0f)));
        words.push_back(static_cast<uint32_t>(static_cast<int32_t>(p.uv[k][3])));
    }
    t->uv = t->words.append(g_tw, words.data(), words.size());
    words.clear();
    for (const ShrubKickVertex& v : p.verts) {
        if (v.colour >= 24 || v.pos >= n || v.q >= n || v.uv >= n) return t;  // (not ok)
        words.push_back(v.pos | (static_cast<uint32_t>(v.q) << 8) | (static_cast<uint32_t>(v.uv) << 16) | (static_cast<uint32_t>(v.colour) << 24));
    }
    if (words.empty()) words.push_back(0);
    t->kv = t->words.append(g_tw, words.data(), words.size());
    t->nad = 4 * static_cast<uint32_t>(p.textures.size());
    for (size_t k = 0; k < p.textures.size(); ++k)
        for (int j = 0; j < 4; ++j) {
            int32_t tex = p.textures[k].texture;
            if (tex < 0 && p.textures[k].local_texture >= 0 && p.textures[k].local_texture < 16) {
                const uint8_t r = c.texture_remap[static_cast<size_t>(p.textures[k].local_texture)];
                tex = r == 0xff ? -1 : r;
            }
            t->slot_tex.push_back(tex == 0xff ? -1 : tex);
        }
    (void)w;
    PlanBuild pb(*t);
    for (const Op& o : p.ops) {
        if (o.kind == OpKind::Tag) {
            if (bits(o.tag[0], 46, 1) != 0) pb.write(GpuTpl::W{0x00, false, 0, bits(o.tag[0], 47, 11)});
        } else if (o.kind == OpKind::Texture) {
            for (uint32_t j = 0; j < 4; ++j) pb.write(GpuTpl::W{0xff, true, 4u * o.index + j, 0});
        } else if (o.kind == OpKind::Vertex) {
            pb.vertex(o.index, false);
        }
    }
    pb.finish();
    return t;
}

mrpt::KV kv_of(const TieKickVertex& v) {
    mrpt::KV k;
    k.pos = v.pos;
    k.q = v.q;
    k.q1 = v.q1;
    k.uv = v.uv;
    k.col = v.colour;
    k.pm = (v.morph & 1) != 0;
    k.qm = (v.morph & 2) != 0;
    k.q1m = (v.morph & 4) != 0;
    return k;
}

std::unique_ptr<GpuTpl> make_tie_tpl(const TieDraw& d, const TieClass& c, const TiePacket& p) {
    auto t = std::make_unique<GpuTpl>();
    t->kind = 2;
    t->tie = &d;
    std::vector<uint32_t> words;
    for (const TieKickVertex& v : d.verts) {
        mrpt::KV k;
        k.pos = v.pos;
        k.q = v.q;
        k.q1 = v.q1;
        k.uv = v.uv;
        k.col = v.colour;
        k.pm = (v.morph & 1) != 0;
        k.qm = (v.morph & 2) != 0;
        k.q1m = (v.morph & 4) != 0;
        words.insert(words.end(), {k.w0(), k.w1(), k.w2(), (v.cull & 1u) | (v.cull & 2u) | static_cast<uint32_t>(v.cull_bits) << 16,
                                   v.cull_a | static_cast<uint32_t>(v.cull_b) << 16});
    }
    if (words.empty()) words.push_back(0);
    t->kv = t->words.append(g_tw, words.data(), words.size());
    words.clear();
    const uint32_t ext = static_cast<uint32_t>(d.list.size() / 16);
    for (uint32_t q = 0; q < ext; ++q)
        for (int l = 0; l < 3; ++l) words.push_back(r32(d.list.data() + 16 * q + 4 * static_cast<uint32_t>(l)));
    if (words.empty()) words.push_back(0);
    t->lw = t->words.append(g_tw, words.data(), words.size());
    t->ext = ext;
    // the A+D slots: each A+D qword the kick sends from the buffer; a TEX0's texture by its prim (VU1 1 + 5 k, k the packet's texture)
    uint32_t at = 0;
    for (const Op& o : d.ops) {
        if (o.kind == OpKind::Vertex) {
            t->rgbaq.emplace_back(static_cast<uint16_t>((at + 1u) & 0x3ff), d.verts[o.index].colour);
            at += 3;
            continue;
        }
        at = (o.index & 0x3ffu) + 1u;
        if (o.kind == OpKind::Texture) t->ad_off.push_back(static_cast<uint16_t>(o.index & 0x3ffu));
    }
    t->nad = static_cast<uint32_t>(t->ad_off.size());
    t->slot_tex.assign(t->nad, -1);
    t->prim_tex.clear();
    for (size_t k = 0; k < p.prims.size(); ++k) {
        int32_t tex = -1;
        const int32_t ci = p.prims[k];
        if (ci >= 0 && static_cast<size_t>(ci) < c.textures.size()) {
            tex = c.textures[static_cast<size_t>(ci)].texture;
            const int32_t lt = c.textures[static_cast<size_t>(ci)].local_texture;
            if (tex < 0 && lt >= 0 && lt < 16) tex = c.texture_remap[static_cast<size_t>(lt)] == 0xff ? -1 : c.texture_remap[static_cast<size_t>(lt)];
        }
        t->prim_tex.push_back(tex == 0xff ? -1 : tex);
    }
    PlanBuild pb(*t);
    uint32_t slot = 0;
    for (const Op& o : d.ops) {
        if (o.kind == OpKind::Tag) {
            if (bits(o.tag[0], 46, 1) != 0) pb.write(GpuTpl::W{0x00, false, 0, bits(o.tag[0], 47, 11)});
        } else if (o.kind == OpKind::Texture) {
            pb.write(GpuTpl::W{static_cast<uint8_t>(o.tag[1] & 0xff), true, slot++, 0});
        } else {
            pb.vertex(o.index, false);
        }
    }
    pb.finish();
    return t;
}

}  // namespace
}  // namespace rac3::mrpw

namespace rac3::mrpm {
// The CPU's side of a moby template (the check's kicks, skip_state): the asset's kick program in the batch MRP's terms
struct MobyTplX {
    std::vector<KV> kv;
    std::vector<std::array<uint32_t, 3>> uvf;  // per slot 1..ns its ITOF12'd UV (the words the program read)
    std::vector<Op> ops;                       // the kicks: tags and A+D as the setup's trace kicked them, the vertices
    std::vector<int32_t> op_slot;              // per op: its A+D slot (the draw's value from VU1 memory; -1: none)
    std::vector<std::array<uint32_t, 2>> ad_hi;  // per A+D slot its register lanes as kicked (z w)
    uint32_t ns = 0, kicks = 0;
    uint8_t endq = 0, endq_ord = 0;
    std::vector<std::array<uint8_t, 3>> corners;  // its triangles' slots, 0 based
    // (Per-Pixel Lighting, mrp_moby_normals.h) made at the first draw with the option on, by the mobys' walk, the only one to read it
    mutable std::optional<MobyTris> tris;
};
}  // namespace rac3::mrpm

namespace rac3::mrpw {
namespace {

// orig: (none) a moby packet's GPU template (the asset's kick program of the draw start 0x00e, as the GS reads its kicks: the batch
// MRP's moby_draw_mrp.cpp plan_of), its A+D qwords placed in the buffer (the texture prims, from the header's y), their textures
std::unique_ptr<GpuTpl> fail(std::unique_ptr<GpuTpl>& t, const char* why) {
    static std::map<std::string, int> seen;
    if (std::getenv("RAC3_MRPW_DEBUG") != nullptr && seen[why]++ < 3)
        std::fprintf(stderr, "[mrpm dbg] a moby template not made: %s (packet lod %u index %u, %zu ops)\n", why, t->moby->lod, t->moby->index_in_lod, t->moby->ops.size());
    t->ok = false;
    return std::move(t);
}
std::unique_ptr<GpuTpl> make_moby_tpl(const mrp::Packet& p, const mrpm::MobyClassAsset& ca) {
    auto t = std::make_unique<GpuTpl>();
    t->kind = 3;
    t->moby = &p;
    t->table = static_cast<uint8_t>(std::max(ca.table, 0));
    auto X = std::make_shared<mrpm::MobyTplX>();
    for (const mrp::KickVertex& v : p.verts) {
        mrpm::KV k;
        k.pos = v.pos;
        k.pord = v.pord;
        k.q = v.q;
        k.qord = v.qord;
        k.col = v.col;
        k.uv = v.uv;
        k.q1 = v.q1;
        k.q1ord = v.q1ord;
        k.q2 = v.q2;
        k.q2ord = v.q2ord;
        k.two = v.two;
        k.adc = v.adc;
        if (k.pos == 0 || k.col == 0 || k.uv == 0 || k.pos > mrpm::kSlots || k.col > mrpm::kSlots || k.uv > mrpm::kSlots) return fail(t, "a kicked vertex's slot");
        X->ns = std::max<uint32_t>({X->ns, k.pos, k.q, k.col, k.uv, k.q1, k.q2});
        X->kv.push_back(k);
    }
    X->ns = std::max<uint32_t>(X->ns, p.endq);
    X->kicks = p.kicks;
    X->endq = p.endq;
    X->endq_ord = p.endq_ord;
    std::map<uint16_t, const mrp::Dep*> dq;
    for (const mrp::Dep& d : p.deps) dq[d.qw] = &d;
    X->uvf.assign(X->ns, {0, 0, 0});
    for (uint32_t s2 = 1; s2 <= X->ns; ++s2) {
        const auto it = dq.find(static_cast<uint16_t>(mrpm::kUvs + s2));
        if (it != dq.end())
            for (int l = 0; l < 3; ++l) X->uvf[s2 - 1][static_cast<size_t>(l)] = mrpm::itof12(it->second->w[static_cast<size_t>(l)]);
    }
    std::vector<uint32_t> words;
    for (const mrpm::KV& v : X->kv) words.insert(words.end(), {v.w0(), v.w1()});
    if (words.empty()) words.push_back(0);
    t->kv = t->words.append(g_tw, words.data(), words.size());
    words.clear();
    for (const auto& u : X->uvf) words.insert(words.end(), u.begin(), u.end());
    if (words.empty()) words.push_back(0);
    t->uv = t->words.append(g_tw, words.data(), words.size());
    // the A+D qwords: each the next qword of the prims region the image holds it at (the prims in the order the switches take them)
    const uint32_t pa = mrpm::moby_prims_at(p);
    const uint32_t nq = static_cast<uint32_t>(p.image.size() / 16);
    uint32_t cursor = pa;
    auto img_q = [&](uint32_t q) {
        Q4 v;
        std::memcpy(v.data(), p.image.data() + 16 * q, 16);
        return v;
    };
    PlanBuild pb(*t);
    for (const mrp::KickOp& o : p.ops) {
        mrpm::Op op;
        op.kind = o.kind == mrp::KickKind::Tag ? mrpm::OpKind::Tag : o.kind == mrp::KickKind::Ad ? mrpm::OpKind::Ad : mrpm::OpKind::Vertex;
        op.first = o.first;
        op.kv = o.vertex;
        op.w = o.qword;
        int32_t slot = -1;
        if (o.kind == mrp::KickKind::Tag) {
            const uint64_t lo = o.qword[0] | static_cast<uint64_t>(o.qword[1]) << 32;
            if (bits(lo, 46, 1) != 0) pb.write(GpuTpl::W{0x00, false, 0, bits(lo, 47, 11)});
        } else if (o.kind == mrp::KickKind::Ad) {
            const uint32_t reg = o.qword[2] & 0xff;
            if (reg <= 0x05 || reg == 0x0a || reg == 0x0c || reg == 0x0d || (reg >= 0x50 && reg <= 0x54) || reg >= 0x60 || pa == 0) return fail(t, "an A+D write the plan does not take");
            // (its data lanes the qword's; its register lanes as kicked: the program writes the register of a prim's first qword itself)
            auto same = [&](uint32_t x) {
                const Q4 v = img_q(x);
                return v[0] == o.qword[0] && v[1] == o.qword[1] && v[3] == o.qword[3] && ((v[2] & 0xff) == reg || (x - pa) % 4 == 0);
            };
            uint32_t q = cursor;
            while (q < nq && !same(q)) ++q;
            if (q >= nq) {
                q = pa;
                while (q < nq && !same(q)) ++q;
            }
            if (q >= nq) {
                static int shown = 0;
                if (std::getenv("RAC3_MRPW_DEBUG") != nullptr && shown++ < 4) {
                    std::fprintf(stderr, "[mrpm dbg] A+D %08x %08x %08x %08x; prims at %03x:", o.qword[0], o.qword[1], o.qword[2], o.qword[3], pa);
                    for (uint32_t x = pa; x < nq && x < pa + 12; ++x) {
                        const Q4 v = img_q(x);
                        std::fprintf(stderr, " [%08x %08x %08x %08x]", v[0], v[1], v[2], v[3]);
                    }
                    std::fprintf(stderr, "\n");
                }
                return fail(t, "an A+D qword not in the prims");
            }
            cursor = q + 1;
            slot = static_cast<int32_t>(t->ad_off.size());
            t->ad_off.push_back(static_cast<uint16_t>(q));
            X->ad_hi.push_back({o.qword[2], o.qword[3]});
            int32_t tex = -1;
            if (reg == 0x06 || reg == 0x07) {
                const uint32_t k = (q - pa) / 4;
                if (k < p.textures.size()) tex = mrpm::moby_prim_texture(ca, p.textures[k]);
            }
            t->slot_tex.push_back(tex);
            pb.write(GpuTpl::W{static_cast<uint8_t>(reg), true, static_cast<uint32_t>(slot), 0});
        } else {
            if (o.vertex >= X->kv.size()) return fail(t, "a vertex op past the kicked vertices");
            pb.vertex(o.vertex, X->kv[o.vertex].adc);
        }
        X->ops.push_back(op);
        X->op_slot.push_back(slot);
    }
    t->nad = static_cast<uint32_t>(t->ad_off.size());
    for (const auto& run : pb.corners)
        for (size_t i = 0; i + 2 < run.size(); i += 3) {
            std::array<uint8_t, 3> s{};
            for (size_t k = 0; k < 3; ++k) s[k] = static_cast<uint8_t>(X->kv[run[i + k]].pos - 1);
            X->corners.push_back(s);
        }
    pb.finish();
    t->mx = std::move(X);
    if (!t->ok) return fail(t, "the plan");
    return t;
}

// ---- the scene's worker ----------------------------------------------------------------------------------------------------------

// the walker's private VU1 (persistent: the chain's VIF state and the programs' constants carry over between frames, as on the real VU1)
struct Walker {
    vu1::Vu1 vu;
    bool micro_dirty = true;
    Program prog = Program::None;
    vu1::ProgramFn fn = nullptr;
    int level = -1;
    std::shared_ptr<const WorldAssets> assets;  // its level's, which the pointers below are into (held: the level's while this walker is)
    std::map<uint32_t, const ShrubPacket*> shrub_at;  // the packet the last shrub set-up start found at a buffer base
    std::unordered_map<uint64_t, int32_t> tie_tex;     // the tie A draws' TEX0s (TBP .. TH) -> their level textures
    std::array<uint32_t, 0x400> unpack_src{};          // per VU1 qword the EE address its last UNPACK read (0: not known), as rac1's walker
    struct Seen {  // the micro memories the programs were identified in (the passes upload theirs each frame)
        std::vector<uint64_t> micro;
        vu1::ProgramFn fn;
        Program prog;
    };
    std::vector<Seen> seen;
    // (M6) the last start a skipped tfrag A draw: the state it started from, its program and start (tfrag B reads the flags it leaves)
    // (the tfrag A draws drawn by the GPU since the last start run on the program: each one's program, start and the state it
    // started from; a tfrag B start after them gets the state those draws would have left - their registers, flags and the
    // memory they write (their output buffers, which tfrag B's last strip reads past its data), replayed on copies)
    struct TfaDraw {
        vu1::ProgramFn fn = nullptr;
        uint32_t start = 0;
        std::unique_ptr<VUState> st;
        std::bitset<0x400> vif;      // the qwords the VIF's UNPACKs wrote between the draw before and this one's start
        std::bitset<0x400> vif_chk;  // (=2 check) legacy vif_dirty
    };
    std::bitset<0x400> vif_dirty;      // (the qwords the VIF wrote since the last A draw's start)
    std::bitset<0x400> vif_dirty_chk;  // (=2 check) legacy vif_dirty
    std::vector<TfaDraw> tfa;  // (a pool: tfa_n in use)
    size_t tfa_n = 0;
    std::unique_ptr<VUState> tfa_c, tfa_d;  // (the replay's copies)
    bool tfa_last = false;
    // (M48, RAC3_PERF_WSCENE_FAST) per-walker sorted class tables & direct-mapped lookup/tex caches
    const Capture* cls_cap = nullptr;
    std::vector<uint32_t> cls_tie_src, cls_shrub_src;
    std::vector<std::pair<uint32_t, int>> cls_tie_sorted, cls_shrub_sorted;
    struct TfragCacheEntry {
        const WorldAssets* assets = nullptr;
        uint64_t key = 0;
        int lod = -1;
        int cls = -1;
    };
    std::array<TfragCacheEntry, 1024> tfrag_cache{};
    struct TieCacheEntry {
        const WorldAssets* assets = nullptr;
        uint64_t key = 0;
        int want = -2;
        const void* tv = nullptr;
    };
    std::array<TieCacheEntry, 4096> tie_cache{};
    struct TieTexCacheEntry {
        uint64_t key = UINT64_MAX;
        int32_t tex = -1;
    };
    std::array<TieTexCacheEntry, 256> tie_tex_cache{};
    void sync_classes(const Capture* c) {
        if (cls_cap == c) return;
        cls_cap = c;
        if (c == nullptr) return;
        auto build_sorted = [](const std::vector<uint32_t>& src, std::vector<uint32_t>& cached, std::vector<std::pair<uint32_t, int>>& out) {
            if (cached == src) return;
            cached = src;
            out.clear();
            out.reserve(src.size());
            for (size_t k = 0; k < src.size(); ++k)
                if (src[k] != 0) out.emplace_back(src[k], static_cast<int>(k));
            std::sort(out.begin(), out.end());
        };
        build_sorted(c->tie_class_ee, cls_tie_src, cls_tie_sorted);
        build_sorted(c->shrub_class_ee, cls_shrub_src, cls_shrub_sorted);
    }
    Program prev_prog = Program::None;  // (testing, RAC3_MRPW_TFBDBG) the start before
    uint32_t prev_start = 0;
    std::deque<std::string> trail;  // (testing, the check) the last starts walked, for a differing draw's report
};
Walker* g_walker = nullptr;
int wscene_fast_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_WSCENE_FAST");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
std::atomic<uint64_t> g_ws_chk_class{0}, g_ws_bad_class{0};
std::atomic<uint64_t> g_ws_chk_tfrag{0}, g_ws_bad_tfrag{0};
std::atomic<uint64_t> g_ws_chk_tie{0}, g_ws_bad_tie{0};
std::atomic<uint64_t> g_ws_chk_tietex{0}, g_ws_bad_tietex{0};
std::atomic<uint64_t> g_ws_chk_vif{0}, g_ws_bad_vif{0};
std::atomic<uint64_t> g_ws_tfrag_hits{0}, g_ws_tie_hits{0}, g_ws_tietex_skips{0};
std::atomic<uint64_t> g_tfa_flag_runs{0}, g_tfa_flag_changed{0}, g_tfa_replayed{0};  // (the report: tfrag B starts given the state of the A draws before them)
// (M56) RAC3_PERF_SCENE_TAIL: the build's tail after the tie walk (the scene's last part before the drawing may start). 1 (default):
// the tie places' plan made after the scene is handed over (worker_loop, WorldFrame::late; the drawing waits for it at those places,
// WorldFrame::plan_wait), the merged vectors reserved once at their sizes, the draw commands made by ranges on rac3-wscene,
// rac3-wscene2 and rac3-mscene side by side, the kept vertices' slots made with them (mrp_world_plan_commands_end); 0 as before (the
// tie plan on rac3-wscene before the merges, the commands in one loop, the slots at the drawing); 2 (testing) 1, with the tie plan
// also made before the merges and the commands in one loop, compared (`[perf] scene tail`; the slots at the drawing, prepare)
int scene_tail_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_SCENE_TAIL");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
std::atomic<uint64_t> g_st_frames{0}, g_st_late{0}, g_st_plan_cmp{0}, g_st_plan_other{0}, g_st_plan_bad{0}, g_st_cmd_cmp{0}, g_st_cmd_bad{0};
int wscene_mt_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_WSCENE_MT");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
std::atomic<uint64_t> g_wsmt_frames{0}, g_wsmt_parallel{0}, g_wsmt_checked{0}, g_wsmt_differ{0};
size_t tfa_max() {  // (RAC3_MRPW_TFA_REPLAY: the A draws kept for the replay, the oldest dropped past it; 0 none)
    static const size_t n = [] {
        const char* e = std::getenv("RAC3_MRPW_TFA_REPLAY");
        return e != nullptr ? static_cast<size_t>(std::atoi(e)) : size_t{16};
    }();
    return n;
}
// (M32) the table made once, at the first call, by a function-local static (its initialisation thread-safe): the world's worker and the
// mobys' helper make their first starts at once, at a process's first world frame - the table was filled there by whichever came first,
// with no lock, while the other read or filled it too (ThreadSanitizer: a data race on every run; a corrupted tree, a crash)
const std::map<uint64_t, Program>& prog_hash() {
    static const std::map<uint64_t, Program> m = [] {
        std::map<uint64_t, Program> r;
        int n = 0;
        const Vu1Program* progs = vu1_programs(n);
        const std::pair<const char*, Program> names[] = {{"tfrag A", Program::TfragA}, {"tfrag B", Program::TfragB}, {"tie A", Program::TieA},
                                                         {"tie B", Program::TieB},     {"shrub A", Program::ShrubA}, {"shrub B", Program::ShrubB},
                                                         {"mobys", Program::Moby},     {"particles", Program::Particles}, {"set 8", Program::Set8}};
        for (int i = 0; i < n; ++i)
            for (const auto& [nm, p] : names)
                if (std::strcmp(progs[i].name, nm) == 0) r[progs[i].hash] = p;
        return r;
    }();
    return m;
}

Program program_of(uint64_t hash) {
    const std::map<uint64_t, Program>& m = prog_hash();
    const auto it = m.find(hash);
    return it != m.end() ? it->second : Program::None;
}

const bool g_check_on = std::getenv("RAC3_MRPW_SCENE_CHECK") != nullptr;
// orig: (none) (M28c) tie A's draws matched by tie_matches_view (1, the default: the draw's facts worked out at the asset's load),
// tie_matches (0, as before), or both, compared (2: the report counts the candidates whose answers differ - it must be 0)
int tie_fast_mode() {
    static const int m = std::getenv("RAC3_PERF_TIE_MATCH") != nullptr ? std::atoi(std::getenv("RAC3_PERF_TIE_MATCH")) : 1;
    return m;
}
std::atomic<uint64_t> g_tie_fast_checked{0}, g_tie_fast_bad{0};
// (testing, RAC3_MRPW_RUN=1: every world draw start run on its program, its kicks the scene's: the walker's own reference)
const bool g_run_all = std::getenv("RAC3_MRPW_RUN") != nullptr && std::atoi(std::getenv("RAC3_MRPW_RUN")) != 0;

// (RAC3_MRPW_LINES=1) the lines of the ranges this renderer draws: off until a run shows which they are (docs/rendering.md)
bool lines_on() {
    static const bool on = std::getenv("RAC3_MRPW_LINES") != nullptr && std::atoi(std::getenv("RAC3_MRPW_LINES")) != 0;
    return on;
}

// (a count's PRIM, FxLines: none written before the vertex)
constexpr uint32_t kNoPrim = 0x800;

// The GS side of the kicks the walker's programs send (and of the ranges' DIRECT packets: their register writes): the replica's
// gs_emu.cpp Gs::gif / packed / write_reg / vertex_kick, its register writes into the scene's writes, its triangles into stream runs
struct GsSide {
    SceneFrame& f;
    // the texture of a TEX0 the stream writes: the draw's own prims (TEX0 data -> level texture), set by the draw start
    std::vector<std::pair<uint64_t, int32_t>> tex_of;
    uint8_t table = 0;
    // the vertex side
    struct V {
        uint32_t x, y, z, f;
        float s, t, q;
        uint32_t rgba;
    };
    std::vector<V> queue;
    float cs = 0, ct = 0, cq = 1.0f;
    float cu = 0, cv = 0;      // (UV, texels: an FST primitive's)
    uint64_t tex0r[2] = {0, 0};  // (TEX0_1 / TEX0_2: an FST primitive's texture size)
    uint32_t crgba = 0, cfog = 0;
    uint64_t prim = 0, prmodecont = 1, prmode = 0;
    bool open = false;  // a stream run takes triangles (no write since)
    uint32_t left = 0, flg = 0, nreg = 1, reg = 0;
    uint64_t regs = 0;
    bool draw = true;  // (a DIRECT's: its register writes only; the replica draws its vertices)
    bool prim_set = false;  // (a PRIM written since this side began: without one the vertices are taken for points, whatever they were)
    int range = -1;    // (the effects: 0 the sky, 1 the particles, 2 set 8; the report's lines and points)

    explicit GsSide(SceneFrame& fr) : f(fr) {}
    int32_t tex_default = -1;  // (a TEX0 the draw's prims do not name: a moby's, the GS's picture: mrpm::kSpecialTexture)
    int32_t tex_for(uint64_t tex0) const {
        for (const auto& [t, x] : tex_of)
            if ((t & 0x3fffffffffull) == (tex0 & 0x3fffffffffull)) return x;  // (TBP, TBW, PSM, TW, TH: the texture; not TCC / TFX / CLUT)
        return tex_default;
    }
    void write(uint32_t r, uint64_t v) {
        r &= 0x7f;
        SceneWrite w;
        w.reg = static_cast<uint8_t>(r);
        w.v = v;
        if (r == 0x06 || r == 0x07) {
            w.tex = tex_for(v);
            w.table = table;
        }
        f.writes.push_back(w);
        open = false;
        switch (r) {
        case 0x00: prim = v; prim_set = true; queue.clear(); break;
        case 0x01: crgba = static_cast<uint32_t>(v); cq = vun::f_of(static_cast<uint32_t>(v >> 32)); break;
        case 0x02: cs = vun::f_of(static_cast<uint32_t>(v)); ct = vun::f_of(static_cast<uint32_t>(v >> 32)); break;
        case 0x03: cu = static_cast<float>(bits(v, 0, 14)) / 16.0f; cv = static_cast<float>(bits(v, 16, 14)) / 16.0f; break;
        case 0x06: case 0x07: tex0r[r - 0x06] = v; break;
        case 0x1a: prmodecont = v; break;
        case 0x1b: prmode = v; break;
        case 0x0a: cfog = bits(v, 56, 8); break;
        case 0x04: case 0x0c: vertex(bits(v, 0, 16), bits(v, 16, 16), bits(v, 32, 24), bits(v, 56, 8), r == 0x04); break;
        case 0x05: case 0x0d: vertex(bits(v, 0, 16), bits(v, 16, 16), bits(v, 32, 32), cfog, r == 0x05); break;
        default: break;
        }
    }
    void stream_run() {  // the stream run taking triangles, begun when none is open
        if (open) return;
        SceneRun r;
        r.kind = RunKind::Stream;
        r.wend = static_cast<uint32_t>(f.writes.size());
        r.a = static_cast<uint32_t>(f.sverts.size());
        r.b = 0;
        f.runs.push_back(r);
        open = true;
    }
    // (RAC3_MRPW_LINES=1) a line as two triangles, one GS pixel thick across its longer axis (the pixels the GS lights: one for
    // each step of that axis)
    void line(const V& a, const V& b, bool flat) {
        const int32_t dx = static_cast<int32_t>(b.x) - static_cast<int32_t>(a.x), dy = static_cast<int32_t>(b.y) - static_cast<int32_t>(a.y);
        if (dx == 0 && dy == 0) return;
        const bool wide = std::abs(dx) >= std::abs(dy);
        stream_run();
        auto put = [&](const V& v, int32_t o) {
            StreamVertex sv;
            sv.x = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(v.x) + (wide ? 0 : o), 0, 0xffff));
            sv.y = static_cast<uint32_t>(std::clamp(static_cast<int32_t>(v.y) + (wide ? o : 0), 0, 0xffff));
            sv.z = v.z;
            sv.f = v.f;
            sv.s = v.s;
            sv.t = v.t;
            sv.q = v.q;
            sv.rgba = flat ? b.rgba : v.rgba;
            f.sverts.push_back(sv);
        };
        put(a, -8);
        put(b, -8);
        put(a, 8);
        put(b, -8);
        put(b, 8);
        put(a, 8);
        f.runs.back().b += 6;
        ++f.fx_lines_drawn;
    }
    void vertex(uint32_t x, uint32_t y, uint32_t z, uint32_t fog, bool kick) {
        if (!draw) return;
        // (XYZF2's writes are vertices: not a state write, the run stays open)
        float vs = cs, vt = ct, vq = cq;
        if (bits(bits(prmodecont, 0, 1) ? prim : prmode, 8, 1) != 0) {  // FST: UV over the texture's size, Q 1 (gs_draw.cpp mk)
            const uint64_t t0 = tex0r[bits(bits(prmodecont, 0, 1) ? prim : prmode, 9, 1)];
            vs = cu / static_cast<float>(1u << std::min(10u, bits(t0, 26, 4)));
            vt = cv / static_cast<float>(1u << std::min(10u, bits(t0, 30, 4)));
            vq = 1.0f;
        }
        queue.push_back(V{x, y, z, fog, vs, vt, vq, crgba});
        const int type = static_cast<int>(prim & 7);
        size_t need = 0;
        switch (type) {
        case 0: need = 1; break;
        case 1: case 2: case 6: need = 2; break;
        case 3: case 4: case 5: need = 3; break;
        default: queue.clear(); return;
        }
        if (queue.size() < need) return;
        if (kick && type == 6) {  // a sprite: two triangles as the replica draws it (gs_draw.cpp: the second vertex's colour, Z, F, Q)
            stream_run();
            const V& a = queue[queue.size() - 2];
            const V& b = queue.back();
            auto sv_of = [&](uint32_t x, uint32_t y, float s, float t) {
                StreamVertex sv;
                sv.x = x;
                sv.y = y;
                sv.z = b.z;
                sv.f = b.f;
                sv.s = s;
                sv.t = t;
                sv.q = b.q;
                sv.rgba = b.rgba;
                return sv;
            };
            const float aq = a.q != 0.0f ? a.q : 1.0f, bq = b.q != 0.0f ? b.q : 1.0f;
            const float s0 = a.s / aq * bq, t0 = a.t / aq * bq;
            const StreamVertex c0 = sv_of(a.x, a.y, s0, t0), c1 = sv_of(b.x, a.y, b.s, t0), c2 = sv_of(a.x, b.y, s0, b.t), c3 = sv_of(b.x, b.y, b.s, b.t);
            for (const StreamVertex& c : {c0, c1, c2, c1, c3, c2}) f.sverts.push_back(c);
            f.runs.back().b += 6;
            ++f.fx_sprites;
        } else if (kick && need == 3) {
            stream_run();
            const uint64_t p = bits(prmodecont, 0, 1) ? prim : ((prmode & ~7ull) | (prim & 7));
            const bool flat = bits(p, 3, 1) == 0;
            for (size_t k = queue.size() - 3; k < queue.size(); ++k) {
                const V& q = queue[k];
                StreamVertex sv;
                sv.x = q.x;
                sv.y = q.y;
                sv.z = q.z;
                sv.f = q.f;
                sv.s = q.s;
                sv.t = q.t;
                sv.q = q.q;
                sv.rgba = flat ? queue.back().rgba : q.rgba;
                f.sverts.push_back(sv);
            }
            f.runs.back().b += 3;
        } else if (kick) {
            ++f.stream_other;  // (points, lines: none seen in a world range; the effects' counted)
            ++f.fx_lines;
            const uint64_t p = bits(prmodecont, 0, 1) ? prim : ((prmode & ~7ull) | (prim & 7));
            if (range >= 0) {
                FxLines& n = f.fx_line_kinds[{range, static_cast<uint32_t>(p & 0x7ff) | (prim_set ? 0u : kNoPrim)}];
                if (n.count++ == 0) {
                    const V &a = queue[queue.size() - need], &b = queue.back();
                    n.first = {a.x, a.y, b.x, b.y, b.z, b.rgba};
                }
            }
            if (need == 2 && lines_on()) line(queue[queue.size() - 2], queue.back(), bits(p, 3, 1) == 0);
        }
        switch (type) {
        case 2: queue.erase(queue.begin(), queue.end() - 1); break;
        case 4: queue.erase(queue.begin()); break;
        case 5: queue.erase(queue.begin() + 1); break;
        default: queue.clear(); break;
        }
    }
    void packed(const uint8_t* q, uint32_t d) {
        const uint32_t w0 = r32(q), w1 = r32(q + 4), w2 = r32(q + 8), w3 = r32(q + 12);
        switch (d) {
        case 0x0: write(0x00, w0 & 0x7ff); break;
        case 0x1: crgba = (w0 & 0xff) | ((w1 & 0xff) << 8) | ((w2 & 0xff) << 16) | ((w3 & 0xffu) << 24); break;
        case 0x2: cs = vun::f_of(w0); ct = vun::f_of(w1); cq = vun::f_of(w2); break;
        case 0x3: cu = static_cast<float>(w0 & 0x3fff) / 16.0f; cv = static_cast<float>(w1 & 0x3fff) / 16.0f; break;
        case 0x4: case 0xc: vertex(w0 & 0xffff, w1 & 0xffff, (w2 >> 4) & 0xffffff, (w3 >> 4) & 0xff, d == 0x4 && !((w3 >> 15) & 1)); break;
        case 0x5: case 0xd: vertex(w0 & 0xffff, w1 & 0xffff, w2, cfog, d == 0x5 && !((w3 >> 15) & 1)); break;
        case 0xa: cfog = (w3 >> 4) & 0xff; break;
        case 0xe: write(q[8], r64(q)); break;
        case 0xf: break;
        default: write(d, r64(q)); break;
        }
    }
    // GIF data (a kick's packet; a DIRECT's, its tag in progress kept across them)
    void gif(const uint8_t* p, uint32_t qwc) {
        for (uint32_t i = 0; i < qwc; ++i) {
            const uint8_t* q = p + 16 * i;
            if (left == 0) {
                const uint64_t lo = r64(q), hi = r64(q + 8);
                const uint32_t nloop = bits(lo, 0, 15);
                flg = bits(lo, 58, 2);
                nreg = bits(lo, 60, 4);
                if (nreg == 0) nreg = 16;
                regs = hi;
                reg = 0;
                if (flg == 0 && bits(lo, 46, 1)) write(0x00, bits(lo, 47, 11));
                left = flg == 0 ? nloop * nreg : flg == 1 ? nloop * nreg : nloop;
                continue;
            }
            if (flg == 0) {
                packed(q, bits(regs, static_cast<int>(4 * reg), 4));
                reg = (reg + 1) % nreg;
                --left;
            } else if (flg == 1) {
                for (int h = 0; h < 2 && left != 0; ++h) {
                    const uint32_t d = bits(regs, static_cast<int>(4 * reg), 4);
                    if (d != 0xe && d != 0xf) write(d, r64(q + 8 * h));
                    reg = (reg + 1) % nreg;
                    --left;
                }
            } else {  // (an IMAGE's data: the replica's upload, nothing of the scene's)
                const uint32_t take = std::min(left, qwc - i);
                left -= take;
                i += take - 1;
            }
        }
    }
};

struct Build {
    const WorldAssets* A = nullptr;
    const mrpm::MobyAssets* MA = nullptr;  // (M5) the level's moby assets
    SceneFrame& f;
    Walker& W;
    GsSide gs;
    int pass = 0;
    const CaptureRange::Piece* piece = nullptr;  // (a moby range's) the piece the code being walked is in
    bool rec_check = g_check_on;                 // the start being walked recorded for the check
    explicit Build(SceneFrame& fr, Walker& w) : f(fr), W(w), gs(fr) {}

    void check_draw(Program prog, uint32_t start, bool run) {
        if (!rec_check) return;
        CheckDraw c;
        c.prog = prog;
        c.start = start;
        c.run = run;
        if (prog == Program::TfragB) {
            for (const std::string& t : W.trail) c.dbg += t;
            if (std::getenv("RAC3_MRPW_TFBDBG") != nullptr) c.st = std::make_shared<VUState>(W.vu.st);
        }
        f.check.push_back(std::move(c));
    }
    // orig: (none) a start run on the program, its kicks the scene's GS stream (the walker's own kicks: what the replica would draw)
    void run(uint32_t start, bool kicks_drawn) {
        if (W.fn == nullptr) {
            ++f.unknown_program;
            return;
        }
        VUState& st = W.vu.st;
        bool any = false;
        uint32_t kicks = 0;
        const size_t ck = f.check.size();
        if (rec_check) check_draw(W.prog, start, true);
        W.fn(st, start, [&](uint32_t addr) {
            const uint32_t qwc = vu1::gif_packet_qwc(st, addr);
            std::vector<uint8_t> buf(static_cast<size_t>(qwc) * 16);
            for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&buf[q * 16], &st.mem[((addr + q) & 0x3ff) << 4], 16);
            any = true;
            if (rec_check) {
                std::vector<Q4> k(qwc);
                std::memcpy(k.data(), buf.data(), buf.size());
                f.check[ck].kicks.push_back(std::move(k));
            }
            if (kicks_drawn) {
                gs.left = 0;  // (a PATH1 packet starts with its tag)
                gs.gif(buf.data(), qwc);
            }
            ++kicks;
        });
        st.xgkick_hook = nullptr;
        if (rec_check && !any) f.check.resize(ck);  // (a start that kicks nothing: a set-up)
        (void)kicks;
        if (W.prog != Program::None) ++f.programs_run[static_cast<int>(W.prog)];
    }

    // the class (its position in the core's table) whose data holds EE address `a`, by the capture's pointer table; -1 not known
    static int class_at(const std::vector<uint32_t>& tbl, uint32_t a) {
        int best = -1;
        uint32_t lo = 0;
        for (size_t k = 0; k < tbl.size(); ++k)
            if (tbl[k] != 0 && tbl[k] <= a && tbl[k] >= lo) {
                lo = tbl[k];
                best = static_cast<int>(k);
            }
        return best;
    }
    static int class_at_sorted(const std::vector<std::pair<uint32_t, int>>& sorted, uint32_t a) {
        if (sorted.empty()) return -1;
        auto it = std::upper_bound(sorted.begin(), sorted.end(), std::pair<uint32_t, int>{a, std::numeric_limits<int>::max()});
        return it == sorted.begin() ? -1 : (--it)->second;
    }
    int class_at_use(bool is_tie, uint32_t a) {
        if (cap == nullptr) return -1;
        const auto& tbl = is_tie ? cap->tie_class_ee : cap->shrub_class_ee;
        const int mode = wscene_fast_mode();
        if (mode == 0) return class_at(tbl, a);
        W.sync_classes(cap);
        const int r = class_at_sorted(is_tie ? W.cls_tie_sorted : W.cls_shrub_sorted, a);
        if (mode == 2) {
            const int r0 = class_at(tbl, a);
            ++g_ws_chk_class;
            if (r != r0) ++g_ws_bad_class;
        }
        return r;
    }
    const Capture* cap = nullptr;

    // ---- tfrag A ----
    static bool tfrag_matches_legacy(const TfragEntry& te, const TfragImage& im, const uint8_t* mem, uint32_t base) {
        const uint32_t texaddr = r32(im.image.data() + 16 * 4 + 12) & 0xffff;
        const size_t tex0 = texaddr, tex1 = tex0 + 5 * te.textures.size();
        for (size_t q = 0; q < im.written.size(); ++q) {
            if (im.written[q] == 0) continue;
            if (q >= tex0 && q < tex1) continue;  // (the texture prims' A+D: the frame rewrites them)
            if (q >= im.colour_addr && q < im.colour_addr + 2u * im.colour_count && ((q - im.colour_addr) & 1) == 0) continue;  // (the colours)
            if (q >= 5 && q <= 8) continue;  // (the view matrix)
            if (std::memcmp(im.image.data() + 16 * q, mem + (((base + q) & 0x3ff) << 4), 16) != 0) return false;
        }
        return true;
    }
    static bool tfrag_matches_spans(const TfragImage& im, const std::vector<WorldAssets::CmpSpan>& spans, const uint8_t* mem, uint32_t base) {
        for (const WorldAssets::CmpSpan& sp : spans) {
            uint32_t q = sp.q0, rem = sp.nq;
            while (rem > 0) {
                const uint32_t dst = (base + q) & 0x3ff;
                const uint32_t chunk = std::min(rem, 0x400u - dst);
                if (std::memcmp(im.image.data() + 16u * q, mem + (dst << 4), 16u * chunk) != 0) return false;
                q += chunk;
                rem -= chunk;
            }
        }
        return true;
    }
    bool find_tfrag_legacy(const uint8_t* mem, uint32_t base, int lod, int& cls) const {
        uint8_t q5[80];
        for (uint32_t q = 0; q < 5; ++q) std::memcpy(q5 + 16 * q, mem + (((base + q) & 0x3ff) << 4), 16);
        auto [a, b] = A->tfrag_idx.equal_range(tfrag_key(q5, lod));
        for (auto it = a; it != b; ++it) {
            if (it->second.second != lod) continue;
            const TfragEntry& te = A->w.tfrags[static_cast<size_t>(it->second.first)];
            const TfragImage& im = te.lods[static_cast<size_t>(lod)];
            if (tfrag_matches_legacy(te, im, mem, base)) {
                cls = it->second.first;
                return true;
            }
        }
        return false;
    }
    bool find_tfrag(const uint8_t* mem, uint32_t base, int lod, int& cls) {
        const int mode = wscene_fast_mode();
        if (mode == 0) return find_tfrag_legacy(mem, base, lod, cls);
        uint8_t q5[80];
        if ((base & 0x3ff) + 5 <= 0x400) {
            std::memcpy(q5, mem + ((base & 0x3ff) << 4), 80);
        } else {
            for (uint32_t q = 0; q < 5; ++q) std::memcpy(q5 + 16 * q, mem + (((base + q) & 0x3ff) << 4), 16);
        }
        const uint64_t hk = tfrag_key(q5, lod);
        bool ok = false;
        int fast_cls = -1;
        Walker::TfragCacheEntry& ce = W.tfrag_cache[hk & 1023u];
        if (ce.assets == A && ce.key == hk && ce.lod == lod && ce.cls >= 0) {
            const size_t ci = static_cast<size_t>(ce.cls);
            const TfragImage& im = A->w.tfrags[ci].lods[static_cast<size_t>(lod)];
            if (tfrag_matches_spans(im, A->tfrag_spans[ci][static_cast<size_t>(lod)], mem, base)) {
                fast_cls = ce.cls;
                ok = true;
                ++g_ws_tfrag_hits;
            }
        }
        if (!ok) {
            auto [a, b] = A->tfrag_idx.equal_range(hk);
            for (auto it = a; it != b; ++it) {
                if (it->second.second != lod) continue;
                const size_t ci = static_cast<size_t>(it->second.first);
                const TfragImage& im = A->w.tfrags[ci].lods[static_cast<size_t>(lod)];
                if (tfrag_matches_spans(im, A->tfrag_spans[ci][static_cast<size_t>(lod)], mem, base)) {
                    fast_cls = it->second.first;
                    ok = true;
                    ce = {A, hk, lod, fast_cls};
                    break;
                }
            }
        }
        if (mode == 2) {
            int cls0 = -1;
            const bool ok0 = find_tfrag_legacy(mem, base, lod, cls0);
            ++g_ws_chk_tfrag;
            if (ok != ok0 || (ok && fast_cls != cls0)) ++g_ws_bad_tfrag;
        }
        if (ok) cls = fast_cls;
        return ok;
    }
    bool draw_tfrag(uint32_t start) {
        VUState& st = W.vu.st;
        const uint8_t* mem = st.mem.data();
        const int lod = tfrag_lod_of(false, start);
        const uint32_t base = st.xtop & 0x3ff;
        int cls = -1;
        if (lod < 0 || !find_tfrag(mem, base, lod, cls)) return false;
        const TfragEntryGpu& e = A->tl.entries[static_cast<size_t>(cls)];
        const TfragPlan* pl = e.ok ? e.plan(lod, start, false) : nullptr;
        if (pl == nullptr) return false;
        TfragFrame& T = f.tfrag;
        std::array<float, 16> view;
        for (uint32_t r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) view[4 * r + static_cast<uint32_t>(l)] = vun::f_of(w32(mem, base + 5 + r, l));
        std::array<uint32_t, 4 * 14> consts;
        for (uint32_t c = 0; c < 14; ++c)
            for (int l = 0; l < 4; ++l) consts[4 * c + static_cast<uint32_t>(l)] = w32(mem, 0x290 + c, l);
        {  // the GIF tags the plans assume: 0x292 the strips' (PACKED, PRE: PRIM, ST / RGBAQ / XYZF2), 0x294 the texture's (5 A+D)
            const uint64_t s0 = static_cast<uint64_t>(consts[8]) | static_cast<uint64_t>(consts[9]) << 32, s1 = static_cast<uint64_t>(consts[10]);
            const uint64_t t0 = static_cast<uint64_t>(consts[16]) | static_cast<uint64_t>(consts[17]) << 32, t1 = static_cast<uint64_t>(consts[18]);
            const bool strip_ok = ((s0 >> 58) & 3) == 0 && ((s0 >> 46) & 1) == 1 && ((s0 >> 60) & 0xf) == 3 && (s1 & 0xfff) == 0x412;
            const bool tex_ok = ((t0 >> 58) & 3) == 0 && ((t0 >> 46) & 1) == 0 && ((t0 >> 60) & 0xf) == 1 && (t1 & 0xf) == 0xe && (t0 & 0x7fff) == 5;
            if (!strip_ok || !tex_ok) return false;
        }
        const TfragEntry& te = A->w.tfrags[static_cast<size_t>(cls)];
        if (T.views.empty() || T.views.back() != view) T.views.push_back(view);
        if (T.consts.empty() || T.consts.back() != consts) T.consts.push_back(consts);
        TfragDraw d;
        d.entry = static_cast<uint32_t>(cls);
        d.lod = static_cast<uint8_t>(lod);
        d.code = static_cast<uint8_t>(start);
        d.view = static_cast<uint32_t>(T.views.size() - 1);
        d.consts = static_cast<uint32_t>(T.consts.size() - 1);
        d.colour = static_cast<uint32_t>(T.colours.size());
        const uint32_t ca = e.colour_addr[static_cast<size_t>(lod)], cn = e.colour_count[static_cast<size_t>(lod)];
        d.vopq = cn != 0;
        for (uint32_t k = 0; k < cn; ++k) {
            const uint32_t q = base + ca + 2 * k;
            T.colours.push_back((w32(mem, q, 0) & 0xff) | (w32(mem, q, 1) & 0xff) << 8 | (w32(mem, q, 2) & 0xff) << 16 | (w32(mem, q, 3) & 0xffu) << 24);
            if ((w32(mem, q, 3) & 0xffu) < 0x80u) d.vopq = false;
        }
        d.texaddr = r32(e.image[static_cast<size_t>(lod)].data() + 16 * 4 + 12) & 0xffff;
        d.ad = static_cast<uint32_t>(T.ad.size());
        d.nad = 5 * static_cast<uint32_t>(te.textures.size());
        for (uint32_t q = 0; q < d.nad; ++q) T.ad.push_back(q4(mem, base + d.texaddr + q));
        const uint32_t di = static_cast<uint32_t>(T.draws.size());
        T.draws.push_back(d);
        static const bool verify = std::getenv("RAC3_MRPW_TFRAG_VERIFY") != nullptr;
        std::vector<Kicked> ks;
        if (verify || g_check_on) tfrag_kick(mem, base, start, ks, false);
        if (verify) {  // (the CPU reference's vertices, in the plan's order: the j-th XYZF2 kicked)
            f.tf_expect_at.push_back(static_cast<uint32_t>(f.tf_expect.size()));
            for (const Kicked& k : ks)
                for (size_t i = 2; i < k.q.size(); ++i)
                    if (k.part[i] == 4) f.tf_expect.push_back({k.q[i - 2], k.q[i - 1], k.q[i]});
        }
        // the runs: a texture switch (its 5 A+D, then the strips' PRIM) before each
        const uint64_t tag = static_cast<uint64_t>(consts[8]) | static_cast<uint64_t>(consts[9]) << 32;
        const uint64_t prim = (tag >> 47) & 0x7ff;
        for (size_t r = 0; r < pl->runs.size(); ++r) {
            const uint32_t at = pl->events[r].at;
            const uint32_t k = at >= d.texaddr ? (at - d.texaddr) / 5 : 0;
            for (uint32_t j = 0; j < 5; ++j) {
                const Q4 q = at - d.texaddr + j < d.nad ? T.ad[d.ad + at - d.texaddr + j] : q4(mem, base + at + j);
                SceneWrite w;
                w.reg = static_cast<uint8_t>(q[2] & 0x7f);
                w.v = ad_data(q);
                if (w.reg == 0x06 || w.reg == 0x07) {
                    w.tex = k < te.textures.size() ? te.textures[k].texture : -1;
                    w.table = 0;
                }
                f.writes.push_back(w);
            }
            f.writes.push_back(SceneWrite{0x00, prim, -1, 0});
            if (pl->runs[r].ntri == 0) continue;
            SceneRun sr;
            sr.kind = RunKind::Tfrag;
            sr.wend = static_cast<uint32_t>(f.writes.size());
            sr.a = di;
            sr.b = pl->runs[r].first_tri;
            sr.c = pl->runs[r].ntri;
            f.runs.push_back(sr);
        }
        gs.open = false;
        gs.queue.clear();  // (the strips' last vertices: only the GPU knows them; every later packet sets PRIM)
        gs.prim = prim;
        // what the draw leaves (tfrag_mrp.cpp skip_state): the clip flag cleared (the strip change's FCSET 0)
        st.clipflag = 0;
        st.clip_visible = 0;
        if (g_check_on) {
            check_draw(Program::TfragA, start, false);
            for (const Kicked& k : ks) f.check.back().kicks.push_back(k.q);
        }
        return true;
    }

    // ---- shrub A ----
    void shrub_setup(uint32_t start) {
        // the packet the set-up start finds: at 122 - vi11 (world_mrp.h kShrubBufferSum), its image before the set-up converts it
        const VUState& st = W.vu.st;
        const uint32_t base = (kShrubBufferSum - static_cast<uint32_t>(static_cast<uint16_t>(st.vi[11]))) & 0x3ff;
        const uint8_t* mem = st.mem.data();
        uint8_t img[16 * 8];
        for (uint32_t q = 0; q < 8; ++q) std::memcpy(img + 16 * q, mem + (((base + q) & 0x3ff) << 4), 16);
        const ShrubPacket* hit = nullptr;
        const int want = class_at_use(false, W.unpack_src[base]);
        auto [a, b] = A->shrub_idx.equal_range(shrub_key(img, sizeof img));
        for (auto it = a; it != b && (hit == nullptr || (want >= 0 && A->shrub_class_of.at(hit) != want)); ++it) {
            const ShrubPacket& p = *it->second;
            const std::vector<uint8_t>& wr = A->shrub_wr.at(&p);
            const uint32_t tex = 1 + static_cast<uint32_t>(p.header[1]);
            bool same = true;
            for (size_t q = 0; q < wr.size() && same; ++q) {
                if (wr[q] == 0) continue;
                if (q >= tex && q < tex + 4 * p.textures.size()) continue;  // (the texture prims' A+D: the load and the frame rewrite them)
                same = std::memcmp(p.image.data() + 16 * q, mem + (((base + q) & 0x3ff) << 4), 16) == 0;
            }
            if (same && (hit == nullptr || want < 0 || A->shrub_class_of.at(&p) == want)) hit = &p;
        }
        W.shrub_at[base] = hit;
        (void)start;
    }
    bool draw_shrub(uint32_t start) {
        VUState& st = W.vu.st;
        uint8_t* mem = st.mem.data();
        const uint32_t base = static_cast<uint32_t>(st.vi[11]) & 0x3ff;
        const auto it = W.shrub_at.find(base);
        const ShrubPacket* p = it != W.shrub_at.end() ? it->second : nullptr;
        if (p == nullptr || !p->kick_ok) return false;
        for (int l = 0; l < 4; ++l)
            if (static_cast<int32_t>(w32(mem, base, l)) != p->header[l]) return false;
        const uint32_t n = static_cast<uint32_t>(p->header[2]);
        if (static_cast<uint32_t>(static_cast<uint16_t>(st.vi[12])) != n) return false;
        const uint32_t block = (0x269u - (w32(mem, 1, 1) & 0xffff)) & 0x3ff;
        const uint32_t count = w32(mem, block, 0) & 0xffff;
        if (count == 0 || count > 32 || block + 0x1c * count + 5 >= 0x400) return false;
        const GpuTpl* t = tpl_for(p);
        if (t == nullptr || !t->ok) return false;
        // the texture prims' A+D as VU1 memory holds them; their TEX0's textures (the stream's of this draw, if any)
        GpuDraw gd;
        gd.tpl = t;
        gd.shrub = p;
        gd.ad = static_cast<uint32_t>(f.ad.size());
        gd.nad = t->nad;
        const uint32_t ntags = static_cast<uint32_t>(p->header[1]);
        for (uint32_t q = 0; q < t->nad; ++q) f.ad.push_back(q4(mem, base + 1 + ntags + q));
        const uint32_t fz = st.vf[30].u[2], fw = st.vf[30].u[3], lo = st.vf[29].u[0], hi = st.vf[29].u[1];
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t b = block + 0x1c * i;
            GpuDraw g = gd;
            g.rec = static_cast<uint32_t>(f.recs.size());
            g.nrec = kShrubRec;
            f.recs.resize(f.recs.size() + kShrubRec, 0);
            uint32_t* r = &f.recs[g.rec];
            for (uint32_t k = 0; k < 4; ++k)
                for (int l = 0; l < 4; ++l) r[4 * k + static_cast<uint32_t>(l)] = w32(mem, b + 1 + k, l);
            const uint32_t alpha = w32(mem, b + 5, 3);
            for (uint32_t c = 0; c < 24; ++c) {
                const Q4 q = q4(mem, b + 5 + c);
                r[16 + c] = (q[0] & 0xff) | ((q[1] & 0xff) << 8) | ((q[2] & 0xff) << 16) | ((alpha & 0xff) << 24);
            }
            // the fog: T.w x vf30.z + vf30.w, MAX vf29.x, MINI vf29.y, FTOI4 (0x06e..0x078)
            uint32_t fg = mrpt::mulr(r[15], fz);
            fg = mrpt::madd(fg, fw, mrpt::kOne);
            fg = vun::fmax_u(fg, lo);
            fg = vun::fmin_u(fg, hi);
            fg = vun::ftoi(fg, 16.0f);
            r[40] = (fg >> 4) & 0xff;
            r[41] = (fg >> 15) & 1;  // (ADC: the instance's vertices draw nothing)
            g.inst = i;
            const uint32_t gi = static_cast<uint32_t>(f.gdraws.size());
            f.gdraws.push_back(std::move(g));
            add_tpl_runs(*t, gi, RunKind::Shrub, 2);
        }
        if (g_check_on) {  // (the check: the CPU reference's kicks, world_mrp.h shrub_kick, per instance)
            check_draw(Program::ShrubA, start, false);
            ShrubConsts c;
            c.fog_scale = st.vf[30].f[2];
            c.fog_offset = st.vf[30].f[3];
            c.fog_min = st.vf[29].f[0];
            c.fog_max = st.vf[29].f[1];
            const std::vector<Q4> tex(f.ad.begin() + gd.ad, f.ad.begin() + gd.ad + gd.nad);
            for (uint32_t i = 0; i < count; ++i) {
                ShrubInstance in;
                in.block = block + 0x1c * i;
                in.vu_mem = mem;
                for (int r = 0; r < 4; ++r)
                    for (int l = 0; l < 4; ++l) in.rows[r][l] = vun::f_of(w32(mem, in.block + 1 + static_cast<uint32_t>(r), l));
                for (uint32_t cc = 0; cc < 24; ++cc)
                    for (int l = 0; l < 4; ++l) in.colour[cc][l] = static_cast<int32_t>(w32(mem, in.block + 5 + cc, l));
                in.alpha = static_cast<int32_t>(w32(mem, in.block + 5, 3));
                Kicked k;
                shrub_kick(*p, in, c, tex, k);
                f.check.back().kicks.push_back(std::move(k.q));
            }
        }
        // what the draw leaves (shrub_mrp.cpp skip_state)
        uint32_t* m1 = reinterpret_cast<uint32_t*>(&st.mem[1 * 16]);
        m1[1] = static_cast<uint16_t>(block);
        for (uint32_t i = 0; i < count % 4; ++i) {
            const VUVector o = st.vf[17];
            st.vf[17].u[0] = o.u[1];
            st.vf[17].u[1] = o.u[2];
            st.vf[17].u[2] = o.u[3];
            st.vf[17].u[3] = o.u[0];
        }
        st.vf[28].u[0] = mrpt::res(vun::cop(st.vf[0].u[0]) + vun::cop(st.vf[28].u[1]));
        const uint32_t rr = block + 0x1c * count;
        for (int k = 0; k < 4; ++k)
            for (int l = 0; l < 4; ++l) st.vf[18 + k].u[l] = w32(st.mem.data(), rr + 1 + static_cast<uint32_t>(k), l);
        st.vf[22].u[3] = w32(st.mem.data(), rr + 5, 3);
        return true;
    }

    // ---- tie A ----
    bool tie_matches(const TieDraw& d, const uint8_t* m, const mrpt::Layout& L, bool& dyn) const {
        dyn = false;
        if (d.l0 != L.l0 || d.n != L.n) return false;
        for (uint32_t q = 0; 16 * q < d.list.size(); ++q) {
            const uint8_t* a = d.list.data() + 16 * q;
            const uint8_t* b = m + (((L.l0 + q) & 0x3ff) << 4);
            if (std::memcmp(a, b, 16) == 0) continue;
            if (q >= d.chain) {  // (past the chain's: the packets' before; read by no kicked vertex but the Q the draw leaves)
                const uint32_t s = q + 1;
                for (const TieKickVertex& v : d.verts)
                    if (v.pos == s || v.q == s || v.q1 == s || v.uv == s || ((v.morph & 1) != 0 && v.pos == s + 1) || ((v.morph & 2) != 0 && v.q == s + 1) ||
                        ((v.morph & 4) != 0 && v.q1 == s + 1))
                        return false;
                continue;
            }
            if (std::memcmp(a + 12, b + 12, 4) != 0) return false;
            if (q + 1 < d.wonly.size() && d.wonly[q + 1] != 0) continue;  // (its x y z read by no kick)
            dyn = true;
        }
        for (const TieSkel& k : d.skel) {
            const Q4 v = q4(m, L.buf + k.off);
            if (v[2] != k.w[2] || v[3] != k.w[3]) return false;
            if (v[0] != k.w[0] || v[1] != k.w[1]) {
                bool ad = false;
                for (const Op& o : d.ops)
                    if (o.kind == OpKind::Texture && (o.index & 0x3ffu) == k.off) ad = true;
                if (!ad || (k.w[2] & 0xff) == 0x00) return false;
            }
        }
        for (size_t k = 0; k < d.cullq.size(); ++k)
            for (int l = 0; l < 4; ++l) {
                if ((k == 0 && l != 0) || (k + 1 == d.cullq.size() && k != 0) || l == 1) continue;  // (the words the loop reads)
                if (((w32(m, 30 + static_cast<uint32_t>(k), l) ^ d.cullq[k][static_cast<size_t>(l)]) & 0xffff) != 0) return false;
            }
        return true;
    }
    // orig: (none) (M28c) tie_matches with what it works out of the draw alone taken from the asset's view (TieView): the same answer
    bool tie_matches_view(const WorldAssets::TieView& tv, const uint8_t* m, const mrpt::Layout& L, bool& dyn) const {
        const TieDraw& d = tv.d;
        dyn = false;
        if (d.l0 != L.l0 || d.n != L.n) return false;
        const size_t nq = d.list.size() / 16;
        if (wscene_mt_mode() != 0 && (L.l0 & 0x3ff) + nq <= 0x400 &&
            std::memcmp(d.list.data(), m + ((L.l0 & 0x3ff) << 4), nq * 16) == 0) {
            // (all qwords match contiguously: dyn remains false; fall through to skel/cullq checks)
        } else {
            for (uint32_t q = 0; q < nq; ++q) {
                const uint8_t* a = d.list.data() + 16 * q;
                const uint8_t* b = m + (((L.l0 + q) & 0x3ff) << 4);
                uint64_t a0, a1, b0, b1;
                std::memcpy(&a0, a, 8), std::memcpy(&a1, a + 8, 8), std::memcpy(&b0, b, 8), std::memcpy(&b1, b + 8, 8);
                if (a0 == b0 && a1 == b1) continue;
                if (q >= d.chain) {
                    if (tv.readq[q] != 0) return false;
                    continue;
                }
                if ((a1 >> 32) != (b1 >> 32)) return false;
                if (q + 1 < d.wonly.size() && d.wonly[q + 1] != 0) continue;
                dyn = true;
            }
        }
        for (size_t i = 0; i < d.skel.size(); ++i) {
            const TieSkel& k = d.skel[i];
            const Q4 v = q4(m, L.buf + k.off);
            if (v[2] != k.w[2] || v[3] != k.w[3]) return false;
            if ((v[0] != k.w[0] || v[1] != k.w[1]) && (tv.skel_ad[i] == 0 || (k.w[2] & 0xff) == 0x00)) return false;
        }
        for (size_t k = 0; k < d.cullq.size(); ++k)
            for (int l = 0; l < 4; ++l) {
                if ((k == 0 && l != 0) || (k + 1 == d.cullq.size() && k != 0) || l == 1) continue;
                if (((w32(m, 30 + static_cast<uint32_t>(k), l) ^ d.cullq[k][static_cast<size_t>(l)]) & 0xffff) != 0) return false;
            }
        return true;
    }
    bool draw_tie(uint32_t start) {
        VUState& st = W.vu.st;
        const uint8_t* m = st.mem.data();
        mrpt::Layout L;
        const char* why = nullptr;
        if (!mrpt::layout_of(st, L, why)) return false;
        if (w32(m, L.inst + 4, 1) != 0x80) return false;  // (0x15f: the colours rewritten with the alpha first: the program's)
        const int ws_fast = wscene_fast_mode();
        static thread_local std::vector<uint32_t> tls_regs;
        std::vector<uint32_t> local_regs;
        std::vector<uint32_t>& regs = ws_fast == 0 ? local_regs : tls_regs;
        regs.clear();
        mrpt::key_regs(st, start, regs);
        uint8_t l4[64] = {};
        if ((L.l0 & 0x3ff) + 4 <= 0x400) {
            std::memcpy(l4, m + ((L.l0 & 0x3ff) << 4), 64);
        } else {
            for (uint32_t q = 0; q < 4; ++q) std::memcpy(l4 + 16 * q, m + (((L.l0 + q) & 0x3ff) << 4), 16);
        }
        const uint64_t tkey = tie_key(regs, L.l0, l4, 4);
        const TieDraw* hit = nullptr;
        bool dyn = false;
        // (the same draw in two classes, their textures apart: the class whose data the list's UNPACK read)
        const uint32_t src = W.unpack_src[L.l0 & 0x3ff];
        const int want = class_at_use(true, src);
        // (and two packets of one class, the same but for the positions (`dyn`) and the textures: level 2's has 84 such pairs, the big
        // tree's bark and the domes' round windows among them. The packet is the one whose data the UNPACK read; RAC3_MRPW_TIE_PACKET=0
        // the class alone, as before)
        static const bool by_packet = std::getenv("RAC3_MRPW_TIE_PACKET") == nullptr || std::atoi(std::getenv("RAC3_MRPW_TIE_PACKET")) != 0;
        const uint32_t src_off = want >= 0 ? src - cap->tie_class_ee[static_cast<size_t>(want)] : 0;
        auto own_packet = [&](const TieClass& c, const TiePacket& p) {
            if (want < 0) return true;
            if (static_cast<int>(c.index) != want) return false;
            if (!by_packet || c.header.size() < 12) return true;
            const uint32_t at = r32(c.header.data() + 4 * (p.lod % 3)) + r32(p.entry.data());
            return src_off >= at && src_off - at < p.data.size();
        };
        const int fast = tie_fast_mode();
        const TieClass* cls = nullptr;
        const TiePacket* pk = nullptr;
        auto match_tv = [&](const WorldAssets::TieView& tv, bool& dy) -> bool {
            if (fast == 0) return tie_matches(tv.d, m, L, dy);
            const bool yes = tie_matches_view(tv, m, L, dy);
            if (fast == 2) {  // (the check: the same answer and the same dyn as tie_matches')
                bool dy0 = false;
                const bool yes0 = tie_matches(tv.d, m, L, dy0);
                ++g_tie_fast_checked;
                if (yes0 != yes || (yes && dy0 != dy)) ++g_tie_fast_bad;
            }
            return yes;
        };
        Walker::TieCacheEntry* tce = nullptr;
        if (ws_fast != 0) {
            const uint32_t slot = static_cast<uint32_t>((tkey ^ (static_cast<uint64_t>(static_cast<uint32_t>(want)) * 0x9e3779b97f4a7c15ull)) & 4095u);
            tce = &W.tie_cache[slot];
            if (tce->assets == A && tce->key == tkey && tce->want == want && tce->tv != nullptr) {
                const WorldAssets::TieView& tv = *static_cast<const WorldAssets::TieView*>(tce->tv);
                bool dy = false;
                if (tv.d.regs == regs && tv.d.list.size() >= 64 && own_packet(*tv.cls, *tv.pk) && match_tv(tv, dy)) {
                    hit = &tv.d;
                    dyn = dy;
                    cls = tv.cls;
                    pk = tv.pk;
                    ++g_ws_tie_hits;
                }
            }
        }
        auto scan_tie = [&](const TieDraw*& out_hit, bool& out_dyn, const TieClass*& out_cls, const TiePacket*& out_pk, bool use_legacy) {
            auto [a, b] = A->tie_idx.equal_range(tkey);
            for (auto it = a; it != b; ++it) {
                const WorldAssets::TieView& tv = *it->second;
                const TieDraw& d = tv.d;
                if (d.regs != regs || d.list.size() < 64) continue;
                bool dy = false;
                if (use_legacy) {
                    if (fast == 0) {
                        if (!tie_matches(d, m, L, dy)) continue;
                    } else {
                        if (!tie_matches_view(tv, m, L, dy)) continue;
                    }
                } else if (!match_tv(tv, dy)) {
                    continue;
                }
                const TieClass* tcls = (use_legacy && fast == 0) ? A->tie_of.at(&d).first : tv.cls;
                const TiePacket* tpk = (use_legacy && fast == 0) ? A->tie_of.at(&d).second : tv.pk;
                const bool right = own_packet(*tcls, *tpk);
                if (out_hit == nullptr || right || (static_cast<int>(tcls->index) == want && static_cast<int>(out_cls->index) != want)) {
                    out_hit = &d;
                    out_dyn = dy;
                    out_cls = tcls;
                    out_pk = tpk;
                }
                if (right) {
                    if (!use_legacy && tce != nullptr) *tce = {A, tkey, want, &tv};
                    break;
                }
            }
        };
        if (hit == nullptr) scan_tie(hit, dyn, cls, pk, false);
        if (ws_fast == 2) {
            const TieDraw* hit0 = nullptr;
            bool dyn0 = false;
            const TieClass* cls0 = nullptr;
            const TiePacket* pk0 = nullptr;
            scan_tie(hit0, dyn0, cls0, pk0, true);
            ++g_ws_chk_tie;
            if (hit != hit0 || (hit != nullptr && (dyn != dyn0 || cls != cls0 || pk != pk0))) ++g_ws_bad_tie;
        }
        if (hit == nullptr) return false;
        const GpuTpl* t = tpl_for(hit, cls, pk);
        if (t == nullptr || !t->ok) return false;
        mrpt::Consts k;
        mrpt::consts_at(st, L.inst, k);
        if ((k.f & 0x8000) != 0) return false;  // (a fog with ADC: the program's)
        GpuDraw g;
        g.tpl = t;
        g.tie = hit;
        g.ad = static_cast<uint32_t>(f.ad.size());
        g.nad = t->nad;
        for (uint16_t off : t->ad_off) f.ad.push_back(q4(m, L.buf + off));
        // a TEX0's texture: the packet's prim whose TEX0 (VU1 1 + 5 k, as the chain sent it) it is
        g.tex0 = static_cast<uint32_t>(f.draw_tex.size());
        g.ntex = t->nad;
        f.draw_tex.resize(static_cast<size_t>(g.tex0) + g.ntex, -1);
        int32_t* gtex = g.ntex != 0 ? &f.draw_tex[g.tex0] : nullptr;
        for (uint32_t s = 0; s < t->nad; ++s) {
            const Q4& q = f.ad[g.ad + s];
            if ((q[2] & 0xff) != 0x06 && (q[2] & 0xff) != 0x07) continue;
            if (ws_fast == 0) {
                for (size_t kk = 0; kk < t->prim_tex.size(); ++kk)
                    for (uint32_t j = 0; j < 5; ++j) {
                        const Q4 v = q4(m, 1 + 5 * static_cast<uint32_t>(kk) + j);
                        if (v[2] == q[2] && v[0] == q[0] && v[1] == q[1] && gtex[s] < 0) gtex[s] = t->prim_tex[kk];
                    }
            } else {
                int32_t found = -1;
                for (size_t kk = 0; kk < t->prim_tex.size() && found < 0; ++kk) {
                    const int32_t ptex = t->prim_tex[kk];
                    if (ptex < 0) continue;
                    const uint32_t base_q = 1 + 5 * static_cast<uint32_t>(kk);
                    for (uint32_t j = 0; j < 5; ++j) {
                        const uint8_t* qp = m + (((base_q + j) & 0x3ff) << 4);
                        if (r32(qp + 8) == q[2] && r32(qp) == q[0] && r32(qp + 4) == q[1]) {
                            found = ptex;
                            break;
                        }
                    }
                }
                gtex[s] = found;
                if (ws_fast == 2) {
                    int32_t leg = -1;
                    for (size_t kk = 0; kk < t->prim_tex.size(); ++kk)
                        for (uint32_t j = 0; j < 5; ++j) {
                            const Q4 v = q4(m, 1 + 5 * static_cast<uint32_t>(kk) + j);
                            if (v[2] == q[2] && v[0] == q[0] && v[1] == q[1] && leg < 0) leg = t->prim_tex[kk];
                        }
                    ++g_ws_chk_tietex;
                    if (found != leg) ++g_ws_bad_tietex;
                }
            }
        }
        for (uint32_t s2 = 0; s2 < t->nad; ++s2) {
            if (gtex[s2] < 0) continue;
            const uint64_t tk = ad_data(f.ad[g.ad + s2]) & 0x3fffffffffull;
            if (ws_fast == 0) {
                W.tie_tex[tk] = gtex[s2];
            } else {
                const uint32_t ci = static_cast<uint32_t>((tk ^ (tk >> 16) ^ (tk >> 31)) & 255u);
                Walker::TieTexCacheEntry& tc = W.tie_tex_cache[ci];
                if (tc.key == tk && tc.tex == gtex[s2]) {
                    ++g_ws_tietex_skips;
                    if (ws_fast == 2) {
                        const auto it = W.tie_tex.find(tk);
                        ++g_ws_chk_tietex;
                        if (it == W.tie_tex.end() || it->second != gtex[s2]) ++g_ws_bad_tietex;
                    }
                } else {
                    tc = {tk, gtex[s2]};
                    W.tie_tex[tk] = gtex[s2];
                }
            }
        }
        g.rec = static_cast<uint32_t>(f.recs.size());
        const uint32_t ncol = hit->ncol;
        g.nrec = kTieRecHead + ncol + (dyn ? 3 * t->ext : 0);
        f.recs.resize(f.recs.size() + g.nrec, 0);
        uint32_t* r = &f.recs[g.rec];
        std::memcpy(r, k.rows, 64);
        r[16] = k.m, r[17] = k.f, r[18] = k.startq, r[19] = k.cs;
        thread_local std::vector<Q4> col;
        col.resize(ncol);
        for (uint32_t c = 0; c < ncol; ++c) {
            col[c] = q4(m, L.inst + mrpt::kInstColours + c);
            r[kTieRecHead + c] = (col[c][0] & 0xff) | ((col[c][1] & 0xff) << 8) | ((col[c][2] & 0xff) << 16) | ((col[c][3] & 0xffu) << 24);
        }
        // the list's x y z (the template's, or the draw's where the game wrote them anew)
        thread_local std::vector<uint32_t> lw;
        lw.clear();
        if (dyn || g_check_on) {
            lw.resize(3 * t->ext);
            for (uint32_t q = 0; q < t->ext; ++q)
                for (int l = 0; l < 3; ++l) lw[3 * q + static_cast<uint32_t>(l)] = dyn ? w32(m, L.l0 + q, l) : r32(hit->list.data() + 16 * q + 4 * static_cast<uint32_t>(l));
        }
        if (dyn) std::memcpy(r + kTieRecHead + ncol, lw.data(), lw.size() * 4);
        g.dyn = dyn;
        const uint32_t gi = static_cast<uint32_t>(f.gdraws.size());
        f.gdraws.push_back(std::move(g));
        add_tpl_runs(*t, gi, RunKind::Tie, 1);
        if (g_check_on) {  // (the check: the kicks the template makes, as tie_mrp.cpp build_kicks)
            check_draw(Program::TieA, start, false);
            auto& out = f.check.back().kicks;
            const mrpt::SlotData sd{lw.data(), col.data()};
            std::vector<uint64_t> xy(hit->verts.size(), ~0ull);
            auto xy_of = [&](uint32_t kv, uint32_t& x, uint32_t& y) {
                if (xy[kv] == ~0ull) {
                    const mrpt::KV v = kv_of(hit->verts[kv]);
                    uint32_t pp[3], P[4];
                    mrpt::pos_of(k, sd, v.pos, v.pm, pp);
                    mrpt::xform(k.rows, pp, P);
                    const uint32_t q = v.q == v.pos && v.qm == v.pm ? mrpt::divq(mrpt::kOne, P[3]) : mrpt::q_of(k, sd, v.q, v.qm);
                    xy[kv] = mrpt::ftoi4(mrpt::mulr(P[0], q)) | static_cast<uint64_t>(mrpt::ftoi4(mrpt::mulr(P[1], q))) << 32;
                }
                x = static_cast<uint32_t>(xy[kv]);
                y = static_cast<uint32_t>(xy[kv] >> 32);
            };
            for (const Op& o : hit->ops) {
                if (o.kind != OpKind::Vertex) {
                    if ((o.index & 0x8000u) != 0 || out.empty()) out.emplace_back();
                    out.back().push_back(q4(m, L.buf + (o.index & 0x3ffu)));
                    continue;
                }
                const TieKickVertex& tv = hit->verts[o.index];
                mrpt::VOut v{};
                mrpt::kick_vertex(kv_of(tv), k, sd, v);
                if (start == 0x002 && (tv.cull & 1) != 0) {
                    uint32_t xa, ya, xb, yb, xc, yc;
                    xy_of(tv.cull_a, xa, ya);
                    xy_of(tv.cull_b, xb, yb);
                    xy_of(o.index, xc, yc);
                    if (mrpt::cull_test((tv.cull & 2) != 0, mrpt::cull_bits(k.cs, tv.cull_bits), xa, ya, xb, yb, xc, yc)) v.xyzf[3] = mrpt::adc_word(k.f);
                }
                if (out.empty()) out.emplace_back();
                out.back().push_back({v.stq[0], v.stq[1], v.stq[2], 0});
                out.back().push_back({v.rgba[0], v.rgba[1], v.rgba[2], v.rgba[3]});
                out.back().push_back({v.xyzf[0], v.xyzf[1], v.xyzf[2], v.xyzf[3]});
            }
        }
        // what the draw leaves (tie_mrp.cpp skip_state)
        const uint32_t buf = st.vf[21].u[1] & 0x3ffu;
        for (const auto& [off, c] : t->rgbaq)
            if (c >= 1 && c <= ncol) std::memcpy(&st.mem[((buf + off) & 0x3ffu) << 4], col[c - 1u].data(), 16);
        const VUVector o21 = st.vf[21];
        st.vf[21].u[0] = o21.u[1];
        st.vf[21].u[1] = o21.u[2];
        st.vf[21].u[2] = o21.u[3];
        st.vf[21].u[3] = o21.u[0];
        const int16_t bas = static_cast<int16_t>(st.vf[21].u[0] & 0xffff);
        const int16_t dd = static_cast<int16_t>(bas - st.vi[15]);
        st.vi[15] = bas;
        for (int i : {4, 6, 7, 8}) st.vi[static_cast<size_t>(i)] = static_cast<int16_t>(st.vi[static_cast<size_t>(i)] + dd);
        for (int l = 0; l < 4; ++l) st.vf[27].u[l] = w32(m, L.inst + 4, l);
        st.vf[30].u[2] = w32(m, L.inst + 5, 2);
        st.vf[30].u[3] = 0;
        st.vi[9] = static_cast<int16_t>(w32(m, L.inst + 4, 1));
        st.vi[12] = 0;
        st.vi[1] = bas;
        const VUVector o22 = st.vf[22];
        st.vf[22].u[0] = o22.u[1];
        st.vf[22].u[1] = o22.u[2];
        st.vf[22].u[2] = o22.u[3];
        st.vf[22].u[3] = o22.u[0];
        st.vf[23].u[1] = 0;
        st.vi[2] = 48;
        st.vi[3] = static_cast<int16_t>(st.vf[22].u[0]);
        {
            // the Q the draw leaves (its last DIV's): of the list as VU1 memory has it (past the chain's too)
            thread_local std::vector<uint32_t> lwm;
            lwm.assign(3 * (static_cast<size_t>(hit->endq) + 1), 0);
            for (uint32_t q = hit->endq >= 2 ? hit->endq - 2 : 0; 3 * q < lwm.size(); ++q)
                for (int l = 0; l < 3; ++l) lwm[3 * q + static_cast<uint32_t>(l)] = w32(m, L.l0 + q, l);
            const mrpt::SlotData sd{lwm.data(), col.data()};
            st.q = vun::f_of(mrpt::q_of(k, sd, hit->endq, hit->endq_morph != 0));
        }
        if (start == 0x002) {
            const uint32_t cnt = hit->cullq.empty() ? 0 : hit->cullq[0][0] & 0xffff;
            const Q4 last = cnt < hit->cullq.size() ? hit->cullq[cnt] : Q4{};
            st.vf[30].u[3] = 1;
            st.vi[13] = static_cast<int16_t>(31 + cnt);
            st.vi[12] = static_cast<int16_t>(32 + cnt);
            for (int l = 0; l < 4; ++l) st.vf[9].u[l] = w32(m, 31 + cnt, l);
            st.vi[10] = st.vi[11] = static_cast<int16_t>(bas + static_cast<int16_t>(last[0] & 0xffff));
            st.vi[9] = static_cast<int16_t>(mrpt::cull_bits(k.cs, last[3] & 0xffff));
            st.vf[10].u[0] = static_cast<uint32_t>(static_cast<int32_t>(st.vi[4]));
            st.vf[10].u[3] = mrpt::adc_word(k.f);
        }
        return true;
    }

    const GpuTpl* tpl_for(const ShrubPacket* p) {
        WorldAssets& WA = const_cast<WorldAssets&>(*A);
        auto& slot = WA.shrub_tpl[p];
        if (!slot) {
            const ShrubClass* cls = nullptr;
            for (const ShrubClass& c : WA.w.shrubs)
                for (const ShrubPacket& q : c.packets)
                    if (&q == p) cls = &c;
            slot = make_shrub_tpl(*p, *cls, WA.w);
        }
        return slot.get();
    }
    const GpuTpl* tpl_for(const TieDraw* d, const TieClass* c, const TiePacket* p) {
        WorldAssets& WA = const_cast<WorldAssets&>(*A);
        auto& slot = WA.tie_tpl[d];
        if (!slot) slot = make_tie_tpl(*d, *c, *p);
        return slot.get();
    }
    const GpuTpl* tpl_for(const mrp::Packet* p, const mrpm::MobyClassAsset& ca) {
        WorldAssets& WA = const_cast<WorldAssets&>(*A);
        auto& slot = WA.moby_tpl[p];
        if (!slot) slot = make_moby_tpl(*p, ca);
        return slot.get();
    }

    // ---- the mobys (M5) ----
    mrpm::MobyNormals normals;  // (SceneFrame::moby_normals) the moby being drawn, and its rows
    std::vector<uint32_t> normals_rows;
    bool normals_asked = false;
    // orig: (none) the asset's packet the moby program's buffer at `b` holds: in the class of the scene's moby whose chain the start is
    // in, else in any class (each candidate checked word for word against what the program reads)
    const mrp::Packet* moby_packet(uint32_t b, const mrpm::MobyClassAsset** cls) {
        if (MA == nullptr) return nullptr;
        const uint8_t* mem = W.vu.st.mem.data();
        int cid = -1;
        if (piece != nullptr && piece->moby >= 0 && cap != nullptr && cap->mobys && static_cast<size_t>(piece->moby) < cap->mobys->mobys.size())
            cid = cap->mobys->mobys[static_cast<size_t>(piece->moby)].class_id;
        const uint32_t ea = W.unpack_src[(b + mrpm::kHeader) & 0x3ff];
        const mrp::Packet* p = mrpm::moby_find_packet(*MA, mem, b, cid, ea);
        if (p == nullptr && cid >= 0) {
            p = mrpm::moby_find_packet(*MA, mem, b, -1, ea);
            if (p != nullptr) {
                ++f.moby_other_class;
                {
                    std::lock_guard<std::mutex> lk(g_other_m);
                    ++g_other[{cid, MA->classes[static_cast<size_t>(MA->class_of.at(p))]->c.o_class}];
                }
                static int shown = std::getenv("RAC3_MRPW_DEBUG") != nullptr ? 0 : 100;
                if (shown++ < 30) {
                    const mrpm::MrpMoby& mm = cap->mobys->mobys[static_cast<size_t>(piece->moby)];
                    std::fprintf(stderr, "[mrpm dbg] a draw of moby %08x (class %d, chain %08x..%08x) found in class %d (ea %08x)\n", mm.moby, cid, mm.chain_begin, mm.chain_end,
                                 MA->classes[static_cast<size_t>(MA->class_of.at(p))]->c.o_class, ea);
                }
            }
        }
        if (p != nullptr) *cls = MA->classes[static_cast<size_t>(MA->class_of.at(p))].get();
        return p;
    }
    // orig: (none) a plain draw start of the moby program (0x00e: the buffer at XTOP; 0x00c: at 0x164) from the asset: its template, its
    // record (the constants, the slots' positions and colours the skinning left in the chain), its A+D values; what it leaves in VU1
    // (the batch MRP's skip_state, shown by its draw check)
    bool draw_moby(uint32_t start) {
        VUState& st = W.vu.st;
        uint8_t* mem = st.mem.data();
        const uint32_t b = start == 0x00c ? 0x164u : st.xtop & 0x3ff;
        const mrpm::MobyClassAsset* ca = nullptr;
        const mrp::Packet* p = moby_packet(b, &ca);
        if (p == nullptr || ca == nullptr || ca->table < 0) {
            ++f.moby_lacking;  // (a packet the assets lack: class 71's on level 1, its mesh not in the core)
            return false;
        }
        const GpuTpl* t = tpl_for(p, *ca);
        if (t == nullptr || !t->ok || !t->mx) {
            ++f.moby_tpl_bad;
            return false;
        }
        const mrpm::MobyTplX& X = *t->mx;
        mrpm::Consts k;
        mrpm::consts_at(st, b, k);
        const uint32_t ns = X.ns;
        GpuDraw g;
        g.tpl = t;
        g.rec = static_cast<uint32_t>(f.recs.size());
        g.nrec = kMobyRecHead + (f.moby_normals ? 5 : 4) * ns;
        f.recs.resize(f.recs.size() + g.nrec, 0);
        uint32_t* r = &f.recs[g.rec];
        std::memcpy(r, k.rows, 64);
        r[16] = k.off[0], r[17] = k.off[1], r[18] = k.off[2];
        r[19] = k.proj, r[20] = k.f, r[21] = k.f_adc, r[22] = k.startq, r[23] = kMobyRecHead + 3 * ns;
        std::vector<uint32_t> pos(3 * static_cast<size_t>(ns));
        std::vector<Q4> col(ns);
        for (uint32_t s2 = 1; s2 <= ns; ++s2) {
            for (int l = 0; l < 3; ++l) pos[3 * (s2 - 1) + static_cast<uint32_t>(l)] = mrpm::itof0(w32(mem, b + s2 - 1, l));
            col[s2 - 1] = q4(mem, b + mrpm::kColours + s2);
            const Q4& c = col[s2 - 1];
            r[kMobyRecHead + 3 * ns + s2 - 1] = (c[0] & 0xff) | ((c[1] & 0xff) << 8) | ((c[2] & 0xff) << 16) | ((c[3] & 0xff) << 24);
        }
        std::memcpy(r + kMobyRecHead, pos.data(), 12 * static_cast<size_t>(ns));
        if (f.moby_normals) {  // (the draws of one moby follow each other, its rows theirs all)
            if (!normals_rows.empty() && std::memcmp(normals_rows.data(), r, 64) != 0) normals.finish(f.recs.data());
            normals_rows.assign(r, r + 16);
            if (!X.tris) X.tris = mrpm::moby_tris(ca->c, static_cast<size_t>(p - ca->c.packets.data()), X.corners, ns);
            normals.add(*X.tris, ns, g.rec + kMobyRecHead, g.rec + kMobyRecHead + 4 * ns);
        }
        g.ad = static_cast<uint32_t>(f.ad.size());
        g.nad = t->nad;
        for (uint32_t q = 0; q < t->nad; ++q) {
            Q4 v = q4(mem, b + t->ad_off[q]);
            v[2] = X.ad_hi[q][0];
            v[3] = X.ad_hi[q][1];
            f.ad.push_back(v);
        }
        const uint32_t gi = static_cast<uint32_t>(f.gdraws.size());
        f.gdraws.push_back(std::move(g));
        add_tpl_runs(*t, gi, RunKind::Moby, t->table);
        const mrpm::SlotData sd{pos.data(), col.data(), X.uvf.data()};
        if (rec_check) {  // (the check: the kicks the CPU makes of the template, moby_trace.h kick_vertex; the A+D values the draw's)
            check_draw(Program::Moby, start, false);
            auto& out = f.check.back().kicks;
            const uint32_t gad = f.gdraws[gi].ad;
            for (size_t i = 0; i < X.ops.size(); ++i) {
                const mrpm::Op& o = X.ops[i];
                if (o.first || out.empty()) out.emplace_back();
                auto& pk = out.back();
                if (o.kind == mrpm::OpKind::Tag) {
                    pk.push_back(o.w);
                } else if (o.kind == mrpm::OpKind::Ad) {
                    pk.push_back(f.ad[gad + static_cast<uint32_t>(X.op_slot[i])]);
                } else {
                    mrpm::VOut v{};
                    mrpm::kick_vertex(X.kv[o.kv], k, sd, v);
                    pk.push_back({v.stq[0], v.stq[1], v.stq[2], 0});
                    pk.push_back({v.rgba[0], v.rgba[1], v.rgba[2], v.rgba[3]});
                    pk.push_back({v.xyzf[0], v.xyzf[1], v.xyzf[2], v.xyzf[3]});
                }
            }
        }
        // what the draw leaves (moby_draw_mrp.cpp skip_state): vi13 the base - 356 and its copy at 0x3d0.x; the header's first index
        // the secret one when it was 0; vf27 (the output buffers) rotated once per kick; Q the last DIV's
        const uint16_t base = static_cast<uint16_t>(b - 356);
        st.vi[13] = static_cast<int16_t>(base);
        mrpm::put(st, 0x3d0, 0, base);
        if ((w32(mem, b + mrpm::kHeader + 1, 0) & 0xffff) == 0) mrpm::put(st, b + mrpm::kHeader + 1, 0, w32(mem, b + mrpm::kHeader, 2) & 0xffff);
        for (uint32_t i = 0; i < X.kicks % 4; ++i) {
            const VUVector o = st.vf[27];
            st.vf[27].u[0] = o.u[1];
            st.vf[27].u[1] = o.u[2];
            st.vf[27].u[2] = o.u[3];
            st.vf[27].u[3] = o.u[0];
        }
        st.q = vun::f_of(mrpm::q_of(k, sd, X.endq, X.endq_ord));
        return true;
    }
    // the draw's runs: per template run its writes (the draw's A+D values) then its triangles
    void add_tpl_runs(const GpuTpl& t, uint32_t gi, RunKind kind, uint8_t table) {
        const GpuDraw& g = f.gdraws[gi];
        for (size_t r = 0; r < t.runs.size(); ++r) {
            SceneRun sr;
            sr.kind = kind;
            for (const GpuTpl::W& w : t.writes[r]) put_write(t, g, w, table);
            sr.wend = static_cast<uint32_t>(f.writes.size());
            sr.a = gi;
            sr.b = static_cast<uint32_t>(r);
            f.runs.push_back(sr);
        }
        for (const GpuTpl::W& w : t.tail_writes) put_write(t, g, w, table);
        gs.open = false;
        gs.queue.clear();
    }
    void put_write(const GpuTpl& t, const GpuDraw& g, const GpuTpl::W& w, uint8_t table) {
        SceneWrite o;
        if (!w.ad) {
            o.reg = w.reg;
            o.v = w.v;
            gs.prim = w.v;
        } else {
            const Q4& q = f.ad[g.ad + w.slot];
            o.reg = static_cast<uint8_t>(q[2] & 0x7f);
            o.v = ad_data(q);
            if (o.reg == 0x06 || o.reg == 0x07) {
                o.tex = g.ntex != 0 ? f.draw_tex[g.tex0 + w.slot] : (w.slot < t.slot_tex.size() ? t.slot_tex[w.slot] : -1);
                o.table = table;
            }
        }
        f.writes.push_back(o);
    }
    // the level texture of the tie class's prim (its ad-gif table, +0x1c) that the EE address `src` is in: -1 none, -2 not such an address
    int32_t tie_prim_texture(uint32_t src) {
        static const bool on = std::getenv("RAC3_MRPW_TIE_PACKET") == nullptr || std::atoi(std::getenv("RAC3_MRPW_TIE_PACKET")) != 0;
        const int ci = on && src != 0 ? class_at_use(true, src) : -1;
        if (ci < 0) return -2;
        for (const TieClass& c : A->w.ties) {
            if (static_cast<int>(c.index) != ci || c.header.size() < 0x20) continue;
            const uint32_t off = src - cap->tie_class_ee[static_cast<size_t>(ci)], at = r32(c.header.data() + 0x1c);
            if (off < at || (off - at) / 0x50 >= c.textures.size()) return -2;
            const int32_t tex = c.textures[(off - at) / 0x50].texture;
            return tex == 0xff ? -1 : tex;
        }
        return -2;
    }
    // the TEX0 values of the packet the draw start finds (its prims as VU1 memory holds them) -> the level texture, for its kicks
    void stream_textures(uint32_t start) {
        gs.tex_of.clear();
        gs.tex_default = W.prog == Program::Moby || W.prog == Program::Particles || W.prog == Program::Set8 ? mrpm::kSpecialTexture : -1;
        const VUState& st = W.vu.st;
        const uint8_t* m = st.mem.data();
        if (W.prog == Program::TfragA || W.prog == Program::TfragB) {
            gs.table = 0;
            const uint32_t base = st.xtop & 0x3ff;
            const int lod = W.prog == Program::TfragB ? 2 : tfrag_lod_of(false, start);
            int cls = -1;
            if (lod >= 0 && find_tfrag(m, base, lod, cls)) {
                const TfragEntry& te = A->w.tfrags[static_cast<size_t>(cls)];
                const uint32_t texaddr = r32(te.lods[static_cast<size_t>(lod)].image.data() + 16 * 4 + 12) & 0xffff;
                for (size_t k = 0; k < te.textures.size(); ++k)
                    for (uint32_t j = 0; j < 5; ++j) {
                        const Q4 q = q4(m, base + texaddr + 5 * static_cast<uint32_t>(k) + j);
                        if ((q[2] & 0xff) == 0x06) gs.tex_of.emplace_back(ad_data(q), te.textures[k].texture);
                    }
            }
        } else if (W.prog == Program::ShrubA || W.prog == Program::ShrubB) {
            gs.table = 2;
            const uint32_t base = static_cast<uint32_t>(st.vi[11]) & 0x3ff;
            const auto it = W.shrub_at.find(base);
            const ShrubPacket* p = it != W.shrub_at.end() ? it->second : nullptr;
            if (p != nullptr) {
                const GpuTpl* t = tpl_for(p);
                const uint32_t ntags = static_cast<uint32_t>(p->header[1]);
                for (uint32_t q = 0; t != nullptr && q < t->nad; ++q) {
                    const Q4 v = q4(m, base + 1 + ntags + q);
                    if ((v[2] & 0xff) == 0x06) gs.tex_of.emplace_back(ad_data(v), t->slot_tex[q]);
                }
            }
        } else if (W.prog == Program::Moby) {
            // (the packet the buffer holds, XTOP's or the fixed base's: its prims' TEX0s -> their level textures)
            for (const uint32_t b : {static_cast<uint32_t>(st.xtop & 0x3ff), 0x164u}) {
                const mrpm::MobyClassAsset* ca = nullptr;
                const mrp::Packet* p = moby_packet(b, &ca);
                if (p == nullptr || ca == nullptr) continue;
                gs.table = static_cast<uint8_t>(std::max(ca->table, 0));
                const uint32_t pa = mrpm::moby_prims_at(*p);
                for (size_t k = 0; pa != 0 && k < p->textures.size(); ++k)
                    for (uint32_t j = 0; j < 4; ++j) {
                        const Q4 q = q4(m, b + pa + 4 * static_cast<uint32_t>(k) + j);
                        if ((q[2] & 0xff) == 0x06) gs.tex_of.emplace_back(ad_data(q), mrpm::moby_prim_texture(*ca, p->textures[k]));
                    }
                break;
            }
        } else if (W.prog == Program::TieA || W.prog == Program::TieB) {
            gs.table = 1;
            // (the packet's prims the chain sent, VU1 1 + 5 k: their TEX0s as the walker's tie A draws found them, this frame or before;
            // a texture's TEX0 is where the game placed it, the same for every draw of its class meanwhile)
            // first by the packet itself: the class whose data the vertices' UNPACK (VU1 48) read, the packet there (the class's LOD
            // table + the packet's entry), its prims' textures
            const TiePacket* pk = nullptr;
            const TieClass* tc = nullptr;
            const int ci = class_at_use(true, W.unpack_src[48]);
            if (ci >= 0)
                for (const TieClass& c : A->w.ties)
                    if (static_cast<int>(c.index) == ci && c.header.size() >= 12) {
                        tc = &c;
                        const uint32_t off = W.unpack_src[48] - cap->tie_class_ee[static_cast<size_t>(ci)];
                        for (const TiePacket& p2 : c.packets) {
                            const uint32_t base = r32(c.header.data() + 4 * (p2.lod % 3)) + r32(p2.entry.data()) + 16u * p2.entry[8];
                            if (off == base) pk = &p2;
                        }
                    }
            for (uint32_t k = 0; k < 16; ++k)
                for (uint32_t j = 0; j < 5; ++j) {
                    const Q4 q = q4(m, 1 + 5 * k + j);
                    if ((q[2] & 0xff) != 0x06) continue;
                    // (the class's prim the chain's UNPACK read: a shiny tie's reflection pass, 0x012, sends the class's last one, the
                    // reflection's, over the packet's, whose own list does not name it)
                    const int32_t own = tie_prim_texture(W.unpack_src[(1 + 5 * k + j) & 0x3ff]);
                    if (own != -2) {
                        gs.tex_of.emplace_back(ad_data(q), own);
                        continue;
                    }
                    if (pk != nullptr && k < pk->prims.size()) {
                        const int32_t pi2 = pk->prims[k];
                        int32_t tex = -1;
                        if (pi2 >= 0 && static_cast<size_t>(pi2) < tc->textures.size()) tex = tc->textures[static_cast<size_t>(pi2)].texture;
                        if (tex == 0xff) tex = -1;
                        gs.tex_of.emplace_back(ad_data(q), tex);
                        continue;
                    }
                    const auto it = W.tie_tex.find(ad_data(q) & 0x3fffffffffull);
                    if (it != W.tie_tex.end()) gs.tex_of.emplace_back(ad_data(q), it->second);
                }
        }
    }
    const GpuTpl* last_tie = nullptr;

    // orig: (none) a VU1 program start on the private VU1 (vu1.cpp start_program's double buffer), as the scene takes it
    void on_start(uint32_t start) {
        vu1::Vu1& vu = W.vu;
        vu.top = vu.tops;
        vu.itop = vu.itops;
        vu.dbf = !vu.dbf;
        vu.tops = (vu.base + (vu.dbf ? vu.ofst : 0)) & 0x3ff;
        vu.st.xtop = vu.top;
        if (W.micro_dirty) {  // (the passes upload their program each frame: the same code, known again by its bytes)
            bool known = false;
            for (const Walker::Seen& sn : W.seen)
                if (std::memcmp(sn.micro.data(), vu.micro.data(), vu.micro.size() * 8) == 0) {
                    W.fn = sn.fn;
                    W.prog = sn.prog;
                    known = true;
                    break;
                }
            if (!known) {
                uint64_t hash = 0;
                W.fn = vu1::program_in(vu.micro.data(), nullptr, &hash);
                W.prog = W.fn != nullptr ? program_of(hash) : Program::None;
                if (W.seen.size() >= 8) W.seen.erase(W.seen.begin());
                W.seen.push_back(Walker::Seen{std::vector<uint64_t>(vu.micro.begin(), vu.micro.end()), W.fn, W.prog});
            }
            W.micro_dirty = false;
        }
        const int pi = static_cast<int>(W.prog);
        const bool moby_draw_start = W.prog == Program::Moby && (start == 0x00e || start == 0x00c || start == 0x00a || start == 0x008);
        if (piece != nullptr && !piece->dry) {  // (a moby range's piece the replica runs: its starts run here for the state alone)
            rec_check = !g_check_on && g_fb_check && piece->fbcheck;
            if (moby_draw_start) ++f.moby_left;
            if (W.prog != Program::None) ++f.programs_run[pi];
            run(start, false);
            rec_check = g_check_on;
            return;
        }
        rec_check = g_check_on;
        const size_t runs0 = f.runs.size(), checks0 = f.check.size();
        struct TagRuns {  // (the check: the runs this start made, with its draw start)
            SceneFrame& f;
            size_t r0, c0;
            ~TagRuns() {
                if (f.check.size() > c0)
                    for (size_t i = r0; i < f.runs.size(); ++i) f.runs[i].check = static_cast<uint32_t>(f.check.size() - 1);
            }
        } tag_runs{f, runs0, checks0};
        // (M6) a tfrag B start right after a tfrag A draw drawn by the GPU: the flags that draw leaves (its last strip change's FCSET, the
        // MAC / status / clip flags of the instructions in flight; tfrag_mrp.cpp skip_state leaves them cleared), from that draw run on
        // the program on a copy of the state it started from - tfrag B's first strip vertices' ADC reads the clip flags
        const bool tfa_prev = W.tfa_last;
        W.tfa_last = false;
        static const char* tfb_dbg = std::getenv("RAC3_MRPW_TFBDBG");
        if (tfb_dbg != nullptr && W.prog == Program::TfragB && f.serial >= static_cast<uint64_t>(std::atoll(tfb_dbg)) && f.serial < static_cast<uint64_t>(std::atoll(tfb_dbg)) + 15)
            std::fprintf(stderr, "[tfbdbg] frame %llu check %zu: tfrag B %03x after %s %03x (an A draw skipped just before: %d) clip %06x\n", static_cast<unsigned long long>(f.serial),
                         f.check.size(), start, program_name(W.prev_prog), W.prev_start, tfa_prev ? 1 : 0, W.vu.st.clipflag);
        W.prev_prog = W.prog;
        W.prev_start = start;
        if (g_check_on) {
            char tb[96];
            std::snprintf(tb, sizeof tb, " [%llu %s %03x clip %06x mac %04x st %03x%s]", static_cast<unsigned long long>(f.serial), program_name(W.prog), start,
                          W.vu.st.clipflag, W.vu.st.macflag, W.vu.st.statusflag, tfa_prev ? " A-gpu before" : "");
            if (W.trail.size() >= 6) W.trail.pop_front();
            W.trail.emplace_back(tb);
        }
        if (W.prog == Program::TfragB && tfa_prev && W.tfa_n != 0) tfa_replay();
        if (W.prog != Program::TfragA) W.tfa_n = 0;
        if (W.prog == Program::TfragB && g_check_on && tfb_window(f.serial)) {
            CheckDraw b;
            b.prog = W.prog;
            b.start = start;
            b.st = std::make_shared<VUState>(W.vu.st);
            for (const std::string& t : W.trail) b.dbg += t;
            f.bstates.push_back(std::move(b));
        }
        bool done = false;
        if (!g_run_all) switch (W.prog) {
            case Program::TfragA:
                if (tfrag_lod_of(false, start) >= 0 && tfrag_gpu_enabled()) {
                    const size_t mx = tfa_max();
                    if (mx != 0 && W.tfa_n == mx) {  // (the oldest dropped)
                        std::rotate(W.tfa.begin(), W.tfa.begin() + 1, W.tfa.begin() + static_cast<std::ptrdiff_t>(mx));
                        --W.tfa_n;
                    }
                    if (mx != 0) {
                        if (W.tfa.size() <= W.tfa_n) W.tfa.emplace_back();
                        Walker::TfaDraw& td = W.tfa[W.tfa_n];
                        if (!td.st) td.st = std::make_unique<VUState>();
                        *td.st = W.vu.st;
                        if (wscene_fast_mode() == 2 && W.tfa_n > 0) {
                            ++g_ws_chk_vif;
                            if (W.vif_dirty != W.vif_dirty_chk) ++g_ws_bad_vif;
                        }
                        td.vif = W.vif_dirty;
                        W.vif_dirty.reset();
                        if (wscene_fast_mode() == 2) {
                            td.vif_chk = W.vif_dirty_chk;
                            W.vif_dirty_chk.reset();
                        }
                    }
                    done = draw_tfrag(start);
                    if (done && mx != 0) {
                        W.tfa[W.tfa_n].fn = W.fn;
                        W.tfa[W.tfa_n].start = start;
                        ++W.tfa_n;
                        W.tfa_last = true;
                    }
                }
                break;
            case Program::ShrubA:
                if (start == 0x063) done = draw_shrub(start);
                break;
            case Program::TieA:
                if (start == 0x000 || start == 0x002) {
                    done = draw_tie(start);
                    if (done) last_tie = static_cast<const GpuTpl*>(f.gdraws.back().tpl);
                }
                break;
            case Program::Moby:
                if (start == 0x00e || start == 0x00c) done = draw_moby(start);
                else if (moby_draw_start) ++f.moby_clip;  // (0x00a / 0x008: the clipping draws, their program's)
                break;
            default: break;
            }
        if (done) {
            ++f.draws[pi];
            ++f.draw_starts;
            return;
        }
        if (W.prog == Program::ShrubA || W.prog == Program::ShrubB)
            if (start == 0x011 || start == 0x015) shrub_setup(start);
        const bool draw_start = W.prog != Program::None &&
                                (((W.prog == Program::TfragA || W.prog == Program::TfragB) && tfrag_lod_of(W.prog == Program::TfragB, start) >= 0) ||
                                 ((W.prog == Program::ShrubA || W.prog == Program::ShrubB) && start == 0x063) ||
                                 ((W.prog == Program::TieA || W.prog == Program::TieB) && (start == 0x000 || start == 0x002 || start == 0x012 || start == 0x014)) ||
                                 moby_draw_start || W.prog == Program::Particles || W.prog == Program::Set8);
        if (draw_start) {
            ++f.unknown[pi];  // (left to the program: its kicks drawn as the replica would)
            stream_textures(start);
            ++f.draw_starts;
        } else if (W.prog != Program::None) {
            ++f.setups;
        }
        W.tfa_n = 0;  // (the state exact again from here: what the A draws before left is the walker's)
        W.tfa_last = false;
        gs.draw = true;
        run(start, true);
        gs.open = false;
    }

    // orig: (none) the tfrag A draws drawn by the GPU since the last start run (W.tfa), replayed on their program on copies of the
    // state each started from: each copy takes the registers and flags the replay before it left and, where the VIF wrote nothing
    // between the two draws (the memory the same at their starts), that replay's memory; then the walker's state likewise
    void tfa_replay() {
        auto merge = [](VUState& dst, const std::bitset<0x400>& vif, const VUState& c) {
            // dst: the state at a start (`vif`: the qwords the VIF wrote since the draw before); `c` the replay's state after that draw
            dst.vf = c.vf;
            dst.vi = c.vi;
            dst.acc = c.acc;
            dst.q = c.q;
            dst.i = c.i;
            dst.r = c.r;
            dst.p = c.p;
            dst.macflag = c.macflag;
            dst.statusflag = c.statusflag;
            dst.clipflag = c.clipflag;
            dst.mac_visible = c.mac_visible;
            dst.status_visible = c.status_visible;
            dst.clip_visible = c.clip_visible;
            for (size_t q = 0; q < 0x400; ++q)
                if (!vif[q]) std::memcpy(&dst.mem[q * 16], &c.mem[q * 16], 16);
        };
        if (!W.tfa_c) W.tfa_c = std::make_unique<VUState>();
        if (!W.tfa_d) W.tfa_d = std::make_unique<VUState>();
        VUState& c = *W.tfa_c;
        c = *W.tfa[0].st;
        c.xgkick_hook = nullptr;
        W.tfa[0].fn(c, W.tfa[0].start, [](uint32_t) {});
        for (size_t k = 1; k < W.tfa_n; ++k) {
            if (wscene_fast_mode() == 2) {
                ++g_ws_chk_vif;
                if (W.tfa[k].vif != W.tfa[k].vif_chk) ++g_ws_bad_vif;
            }
            VUState& d = *W.tfa_d;
            d = *W.tfa[k].st;
            d.xgkick_hook = nullptr;
            merge(d, W.tfa[k].vif, c);
            W.tfa[k].fn(d, W.tfa[k].start, [](uint32_t) {});
            std::swap(W.tfa_c, W.tfa_d);
        }
        VUState& st = W.vu.st;
        const VUState& fin = *W.tfa_c;
        if (fin.clipflag != st.clipflag || fin.clip_visible != st.clip_visible || fin.macflag != st.macflag || fin.statusflag != st.statusflag) ++g_tfa_flag_changed;
        if (wscene_fast_mode() == 2) {
            ++g_ws_chk_vif;
            if (W.vif_dirty != W.vif_dirty_chk) ++g_ws_bad_vif;
        }
        merge(st, W.vif_dirty, fin);
        ++g_tfa_flag_runs;
        g_tfa_replayed += W.tfa_n;
        W.tfa_n = 0;
    }

    // orig: (none) a range's VIF codes (rac1's walk, on the bytes the DMA sent)
    void walk(const CaptureRange& cr) {
        vu1::Vu1& vu = W.vu;
        const uint8_t* p = cr.bytes.data();
        const uint32_t n = static_cast<uint32_t>(cr.bytes.size());
        GsSide direct(f);  // (the DIRECT packets: their register writes; their vertices the replica's)
        direct.range = gs.range;
        size_t sp = 0;     // (the piece the code is in: cr.src)
        // (the mobys' range: a scene pass per dry stretch, at its mark; the pieces the replica runs walked for the state alone)
        const bool moby = cr.pass == kPassMobyRange;
        if (moby && !normals_asked) {
            normals_asked = true;  // (once a scene: its records are all of one form)
            f.moby_normals = lighting_settings().pixel_light != 0;
        }
        size_t pc = 0;
        bool open = false;
        ScenePass cur;
        auto close = [&] {
            if (!open) return;
            cur.run_count = static_cast<uint32_t>(f.runs.size()) - cur.run_first;
            f.passes.push_back(cur);
            open = false;
        };
        for (uint32_t i = 0; i + 4 <= n;) {
            if (moby) {
                while (pc + 1 < cr.src.size() && cr.src[pc + 1].first <= i) ++pc;
                piece = pc < cr.pieces.size() ? &cr.pieces[pc] : nullptr;
                if (piece != nullptr && piece->mark != 0 && (!open || cur.mark != piece->mark)) {
                    close();
                    cur = ScenePass{};
                    cur.pass = kPassMobyRange;
                    cur.mark = piece->mark;
                    cur.run_first = static_cast<uint32_t>(f.runs.size());
                    cur.wfirst = static_cast<uint32_t>(f.writes.size());
                    open = true;
                    gs.open = false;
                }
                if (piece != nullptr && !piece->dry) close();
            }
            const uint32_t code = r32(p + i);
            i += 4;
            const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
            if (cmd == 0x50 || cmd == 0x51) {
                const uint32_t q = imm == 0 ? 65536 : imm;
                i = (i + 15) & ~15u;
                const uint32_t take = std::min(q * 16, n - std::min(n, i));
                if (moby && piece != nullptr && !piece->dry) {
                    direct.left = 0;  // (the replica's: its writes are in the GS registers the next mark carries)
                } else {
                    // (an effects range's: its primitives drawn here too, their textures the replica's pictures, gs_emu.h DrySpan::gif)
                    direct.draw = fx_range(cr.pass);
                    direct.tex_of.clear();
                    direct.tex_default = direct.draw ? mrpm::kSpecialTexture : -1;
                    direct.table = 0;
                    direct.gif(p + i, take / 16);
                }
                gs.open = false;
                i += q * 16;
                continue;
            }
            const uint32_t nb = vu1::vif_data_bytes(vu, code);
            if (nb != 0 && i + nb > n) break;
            if (cmd == 0x14 || cmd == 0x15) {
                on_start(imm);
                vu.next_pc = imm;
                direct.open = false;
            } else if (cmd == 0x17) {
                on_start(vu.next_pc);
                direct.open = false;
            } else {
                if (cmd == 0x4a) W.micro_dirty = true;
                if (cmd >= 0x60) {  // (the EE address the data came from, per destination qword: the class data's)
                    while (sp + 1 < cr.src.size() && cr.src[sp + 1].first <= i) ++sp;
                    const auto& [po, pa] = sp < cr.src.size() ? cr.src[sp] : std::pair<uint32_t, uint32_t>{0, 0};
                    const uint32_t d = ((imm & 0x3ff) + ((imm & 0x8000) != 0 ? vu.tops : 0)) & 0x3ff;
                    W.unpack_src[d] = pa != 0 && i >= po + 16 ? pa + (i - po - 16) : 0;
                    // (the qwords it writes: the tfrag A draws' replay keeps the VIF's writes, tfa_replay; when tfa_n == 0, TfragA's first
                    // draw resets vif_dirty before any merge reads it, so tracking only while tfa_n != 0 is exact)
                    const uint32_t num = ((code >> 16) & 0xff) != 0 ? (code >> 16) & 0xff : 256;
                    const uint32_t cl = vu.cl, wl = vu.wl != 0 ? vu.wl : 1;
                    const int ws_fast = wscene_fast_mode();
                    if (ws_fast == 0 || W.tfa_n != 0) {
                        if (ws_fast != 0 && cl <= wl) {
                            for (uint32_t k = 0; k < num; ++k) W.vif_dirty.set((d + k) & 0x3ff);
                        } else {
                            for (uint32_t k = 0; k < num; ++k) W.vif_dirty.set((d + (cl >= wl ? (k / wl) * cl + k % wl : k)) & 0x3ff);
                        }
                    }
                    if (ws_fast == 2) {
                        for (uint32_t k = 0; k < num; ++k) W.vif_dirty_chk.set((d + (cl >= wl ? (k / wl) * cl + k % wl : k)) & 0x3ff);
                    }
                }
                vu1::vif1_command(vu, code, p + i, nullptr);
            }
            i += nb;
        }
        if (moby) close();
        if (moby && f.moby_normals) {
            normals.finish(f.recs.data());
            normals_rows.clear();
        }
        piece = nullptr;
    }
};

// ---- the worker ----

struct Worker {
    std::thread th;
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::shared_ptr<WorldFrame>> q;
    bool busy = false, quit = false;
};
Worker* g_worker = nullptr;
std::mutex g_done_m;
std::condition_variable g_done_cv;

struct Totals {
    uint64_t frames = 0, draws[kPrograms] = {}, unknown[kPrograms] = {}, programs_run[kPrograms] = {}, setups = 0, unknown_program = 0, runs = 0, writes = 0, svert = 0, other = 0;
    uint64_t moby_left = 0, moby_other_class = 0, moby_passes = 0, moby_clip = 0, moby_lacking = 0, moby_tpl_bad = 0;
    uint64_t fx_sprites = 0, fx_lines = 0, fx_lines_drawn = 0, fx_passes[3] = {}, fx_verts = 0;
    std::map<std::pair<int, uint32_t>, FxLines> fx_line_kinds;
    double moby_ms = 0;
    double ms = 0, ms_max = 0;
};
Totals g_tot;
std::mutex g_tot_m;

// (M5) the mobys' range walked on a VU1 of its own, on a thread of its own, while the world's are (RAC3_MRPM_PARALLEL=0: after them,
// on the world's VU1): the moby program reads nothing the world's ranges leave (the scene check, the ranges walked apart: 0
// differences), and the moby range uploads its program and constants itself
Walker* g_moby_walker = nullptr;
Walker* g_w2_walker = nullptr;
Walker* g_wseq_walker = nullptr;
struct Helper {
    std::thread th;
    std::mutex m;
    std::condition_variable cv;
    std::function<void()> job;
    bool busy = false;
};
Helper* g_helper = nullptr;
Helper* g_w2_helper = nullptr;
void start_helper(Helper*& hp, const char* name, const char* err_msg) {
    if (hp != nullptr) return;
    hp = new Helper;
    Helper* h = hp;
    hp->th = std::thread([h, name, err_msg] {
        platform::set_thread_name(name);
        platform::place_thread(platform::ThreadKind::Scene);  // (M39: its cores, RAC3_PERF_AFFINITY)
        ps2fpu::enter_ee_rounding();
        for (;;) {
            std::function<void()> j;
            {
                std::unique_lock<std::mutex> lk(h->m);
                h->cv.wait(lk, [h] { return static_cast<bool>(h->job); });
                j = std::move(h->job);
                h->job = nullptr;
            }
            try {
                j();
            } catch (...) {
                std::fprintf(stderr, "%s\n", err_msg);
            }
            {
                std::lock_guard<std::mutex> lk(h->m);
                h->busy = false;
            }
            h->cv.notify_all();
        }
    });
    hp->th.detach();
}
void helper_run(std::function<void()> job) {
    start_helper(g_helper, "rac3-mscene", "[mrpw] the mobys' scene build failed");
    std::lock_guard<std::mutex> lk(g_helper->m);
    g_helper->busy = true;
    g_helper->job = std::move(job);
    g_helper->cv.notify_all();
}
void helper_wait() {
    if (g_helper == nullptr) return;
    std::unique_lock<std::mutex> lk(g_helper->m);
    g_helper->cv.wait(lk, [] { return !g_helper->busy; });
}
void w2_run(std::function<void()> job) {
    start_helper(g_w2_helper, "rac3-wscene2", "[mrpw] the tfrag/shrub scene build failed");
    std::lock_guard<std::mutex> lk(g_w2_helper->m);
    g_w2_helper->busy = true;
    g_w2_helper->job = std::move(job);
    g_w2_helper->cv.notify_all();
}
void w2_wait() {
    if (g_w2_helper == nullptr) return;
    std::unique_lock<std::mutex> lk(g_w2_helper->m);
    g_w2_helper->cv.wait(lk, [] { return !g_w2_helper->busy; });
}

// orig: (none) (M56, RAC3_PERF_SCENE_TAIL) the vectors merge_scene appends to reserved at once for the scenes `parts` (null: none) and
// some room more (an eighth, at least 1024) for the effects' scene merged at the drawing: the merges copy each part once
void reserve_merged(SceneFrame& f, std::initializer_list<const SceneFrame*> parts) {
    size_t w = f.writes.size(), r = f.runs.size(), g = f.gdraws.size(), rc = f.recs.size(), ad = f.ad.size(), dt = f.draw_tex.size(), sv = f.sverts.size(),
           ps = f.passes.size(), ck = f.check.size();
    for (const SceneFrame* m : parts) {
        if (m == nullptr) continue;
        w += m->writes.size(), r += m->runs.size(), g += m->gdraws.size(), rc += m->recs.size(), ad += m->ad.size(), dt += m->draw_tex.size();
        sv += m->sverts.size(), ps += m->passes.size(), ck += m->check.size();
    }
    auto room = [](size_t n) { return n + std::max<size_t>(n / 8, 1024); };
    f.writes.reserve(room(w));
    f.runs.reserve(room(r));
    f.gdraws.reserve(room(g));
    f.recs.reserve(room(rc));
    f.ad.reserve(room(ad));
    f.draw_tex.reserve(room(dt));
    f.sverts.reserve(room(sv));
    f.passes.reserve(room(ps));
    f.check.reserve(ck);
}
// orig: (none) the mobys' scene (`m`) appended to the world's (`f`): its indices moved past the world's
void merge_scene(SceneFrame& f, SceneFrame& m) {
    const uint32_t bw = static_cast<uint32_t>(f.writes.size()), bg = static_cast<uint32_t>(f.gdraws.size()), bsv = static_cast<uint32_t>(f.sverts.size()),
                   brec = static_cast<uint32_t>(f.recs.size()), bad = static_cast<uint32_t>(f.ad.size()), btex = static_cast<uint32_t>(f.draw_tex.size()),
                   bruns = static_cast<uint32_t>(f.runs.size()), bck = static_cast<uint32_t>(f.check.size());
    f.writes.insert(f.writes.end(), m.writes.begin(), m.writes.end());
    for (SceneRun r : m.runs) {
        r.wend += bw;
        if (r.kind == RunKind::Stream) r.a += bsv;
        else if (r.kind != RunKind::Tfrag) r.a += bg;
        if (r.check != ~0u) r.check += bck;
        f.runs.push_back(r);
    }
    for (GpuDraw g : m.gdraws) {
        g.rec += brec;
        g.ad += bad;
        if (g.ntex != 0) g.tex0 += btex;
        f.gdraws.push_back(std::move(g));
    }
    f.recs.insert(f.recs.end(), m.recs.begin(), m.recs.end());
    f.ad.insert(f.ad.end(), m.ad.begin(), m.ad.end());
    f.draw_tex.insert(f.draw_tex.end(), m.draw_tex.begin(), m.draw_tex.end());
    f.sverts.insert(f.sverts.end(), m.sverts.begin(), m.sverts.end());
    for (ScenePass sp : m.passes) {
        sp.run_first += bruns;
        sp.wfirst += bw;
        f.passes.push_back(sp);
    }
    for (CheckDraw& c : m.check) f.check.push_back(std::move(c));
    for (int k = 0; k < kPrograms; ++k) {
        f.draws[k] += m.draws[k];
        f.unknown[k] += m.unknown[k];
        f.programs_run[k] += m.programs_run[k];
    }
    f.setups += m.setups;
    f.unknown_program += m.unknown_program;
    f.draw_starts += m.draw_starts;
    f.tex_unknown += m.tex_unknown;
    f.stream_other += m.stream_other;
    f.moby_left += m.moby_left;
    f.moby_other_class += m.moby_other_class;
    f.moby_clip += m.moby_clip;
    f.moby_normals |= m.moby_normals;
    f.moby_lacking += m.moby_lacking;
    f.moby_tpl_bad += m.moby_tpl_bad;
}

bool scenes_equal(const SceneFrame& a, const SceneFrame& b, std::string& why) {
    auto f32 = [](float x) { return std::bit_cast<uint32_t>(x); };
    if (a.passes.size() != b.passes.size()) { why = "passes size"; return false; }
    for (size_t i = 0; i < a.passes.size(); ++i) {
        const auto &x = a.passes[i], &y = b.passes[i];
        if (x.pass != y.pass || x.mark != y.mark || x.run_first != y.run_first || x.run_count != y.run_count || x.wfirst != y.wfirst) {
            why = "pass " + std::to_string(i);
            return false;
        }
    }
    if (a.runs.size() != b.runs.size()) { why = "runs size"; return false; }
    for (size_t i = 0; i < a.runs.size(); ++i) {
        const auto &x = a.runs[i], &y = b.runs[i];
        if (x.kind != y.kind || x.wend != y.wend || x.a != y.a || x.b != y.b || x.c != y.c || x.check != y.check) {
            why = "run " + std::to_string(i);
            return false;
        }
    }
    if (a.writes.size() != b.writes.size()) { why = "writes size"; return false; }
    for (size_t i = 0; i < a.writes.size(); ++i) {
        const auto &x = a.writes[i], &y = b.writes[i];
        if (x.reg != y.reg || x.v != y.v || x.tex != y.tex || x.table != y.table) {
            why = "write " + std::to_string(i);
            return false;
        }
    }
    if (a.gdraws.size() != b.gdraws.size()) { why = "gdraws size"; return false; }
    for (size_t i = 0; i < a.gdraws.size(); ++i) {
        const auto &x = a.gdraws[i], &y = b.gdraws[i];
        if (x.tpl != y.tpl || x.shrub != y.shrub || x.tie != y.tie || x.rec != y.rec || x.nrec != y.nrec || x.inst != y.inst ||
            x.ad != y.ad || x.nad != y.nad || x.tex0 != y.tex0 || x.ntex != y.ntex || x.dyn != y.dyn) {
            why = "gdraw " + std::to_string(i);
            return false;
        }
    }
    if (a.recs != b.recs) {
        if (a.recs.size() != b.recs.size()) {
            why = "recs size";
            return false;
        }
        size_t g_hint = 0;
        for (size_t i = 0; i < a.recs.size(); ++i) {
            if (a.recs[i] == b.recs[i]) continue;
            int gd_idx = -1, gd_off = -1, gd_kind = -1;
            if (g_hint < a.gdraws.size() && i < a.gdraws[g_hint].rec) g_hint = 0;
            while (g_hint < a.gdraws.size() && i >= a.gdraws[g_hint].rec + a.gdraws[g_hint].nrec) ++g_hint;
            if (g_hint < a.gdraws.size() && i >= a.gdraws[g_hint].rec) {
                gd_idx = static_cast<int>(g_hint);
                gd_off = static_cast<int>(i - a.gdraws[g_hint].rec);
                gd_kind = a.gdraws[g_hint].tie != nullptr ? 2 : a.gdraws[g_hint].shrub != nullptr ? 1 : 0;
            }
            if (gd_kind == 2 && a.gdraws[gd_idx].tie != nullptr) {
                const TieDraw* td = a.gdraws[gd_idx].tie;
                // (unread r[18] k.startq when no vertex references s==0 and endq!=0)
                if (gd_off == 18 && td->endq != 0) {
                    bool uses_q0 = false;
                    for (const auto& kv : td->verts)
                        if (kv.q == 0 || kv.q1 == 0) { uses_q0 = true; break; }
                    if (!uses_q0) continue;
                }
                // (unread x/y/z in dynamic Tie list: wonly[s]!=0 or never read by any vertex/morph — e.g. trailing endq_morph past chain)
                const int lw_off = gd_off - static_cast<int>(kTieRecHead + td->ncol);
                if (lw_off >= 0) {
                    const size_t uq = static_cast<size_t>(lw_off / 3);
                    if (uq + 1 < td->wonly.size() && td->wonly[uq + 1] != 0) continue;
                    const uint32_t s = static_cast<uint32_t>(uq + 1);
                    bool slot_read = false;
                    for (const auto& kv : td->verts) {
                        if (kv.pos == s || kv.q == s || kv.q1 == s || kv.uv == s ||
                            ((kv.morph & 1) != 0 && kv.pos == s + 1) ||
                            ((kv.morph & 2) != 0 && kv.q == s + 1) ||
                            ((kv.morph & 4) != 0 && kv.q1 == s + 1)) {
                            slot_read = true;
                            break;
                        }
                    }
                    if (!slot_read) continue;
                }
            }
            char buf[160];
            std::snprintf(buf, sizeof buf, "recs[%zu/%zu] gd=%d(kind=%d,off=%d) %08x!=%08x",
                          i, a.recs.size(), gd_idx, gd_kind, gd_off, a.recs[i], b.recs[i]);
            why = buf;
            return false;
        }
    }
    if (a.ad != b.ad) { why = "ad"; return false; }
    if (a.draw_tex != b.draw_tex) { why = "draw_tex"; return false; }
    if (a.sverts.size() != b.sverts.size()) { why = "sverts size"; return false; }
    for (size_t i = 0; i < a.sverts.size(); ++i) {
        const auto &x = a.sverts[i], &y = b.sverts[i];
        if (x.x != y.x || x.y != y.y || x.z != y.z || x.f != y.f || x.rgba != y.rgba ||
            f32(x.s) != f32(y.s) || f32(x.t) != f32(y.t) || f32(x.q) != f32(y.q)) {
            why = "svert " + std::to_string(i);
            return false;
        }
    }
    if (a.tfrag.draws.size() != b.tfrag.draws.size()) { why = "tfrag draws size"; return false; }
    for (size_t i = 0; i < a.tfrag.draws.size(); ++i) {
        const auto &x = a.tfrag.draws[i], &y = b.tfrag.draws[i];
        if (x.entry != y.entry || x.lod != y.lod || x.code != y.code || x.b != y.b || x.view != y.view || x.consts != y.consts ||
            x.colour != y.colour || x.ad != y.ad || x.nad != y.nad || x.texaddr != y.texaddr || x.vopq != y.vopq) {
            why = "tfrag draw " + std::to_string(i);
            return false;
        }
    }
    if (a.tfrag.views.size() != b.tfrag.views.size() ||
        (!a.tfrag.views.empty() && std::memcmp(a.tfrag.views.data(), b.tfrag.views.data(), a.tfrag.views.size() * sizeof(a.tfrag.views[0])) != 0)) {
        why = "tfrag views";
        return false;
    }
    if (a.tfrag.consts != b.tfrag.consts || a.tfrag.colours != b.tfrag.colours || a.tfrag.ad != b.tfrag.ad) {
        why = "tfrag data";
        return false;
    }
    if (a.tf_expect != b.tf_expect || a.tf_expect_at != b.tf_expect_at || a.stream_other != b.stream_other ||
        a.setups != b.setups || a.unknown_program != b.unknown_program || a.draw_starts != b.draw_starts || a.tex_unknown != b.tex_unknown) {
        why = "scalars";
        return false;
    }
    for (int k = 0; k < kPrograms; ++k)
        if (a.draws[k] != b.draws[k] || a.unknown[k] != b.unknown[k] || a.programs_run[k] != b.programs_run[k]) {
            why = "prog counts";
            return false;
        }
    return true;
}

// (M56, testing: RAC3_WSCENE_TIMES=1) the build's parts timed, summed, a line `[wst]` every 300 builds: where a frame's scene goes
const bool g_wst_on = std::getenv("RAC3_WSCENE_TIMES") != nullptr;
enum { kWsTie, kWsTfrag, kWsShrub, kWsW2Wait, kWsMobys, kWsHelperWait, kWsMerge, kWsCommands, kWsTotal, kWsW2Start, kWsTiePlan, kWsMerge3, kWsN };
std::atomic<uint64_t> g_ready_ns{0}, g_ready_n{0};
struct WsTimes {
    std::mutex m;
    uint64_t n = 0;
    double v[kWsN] = {};
} g_wst;
inline double ws_ms(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}
void build(WorldFrame& wf) {
    const auto t0 = std::chrono::steady_clock::now();
    double wst[kWsN] = {};
    SceneFrame& f = wf.scene;
    f.serial = wf.cap->serial;
    wf.assets = world_assets_for(wf.cap->level);
    const WorldAssets* A = wf.assets.get();
    if (A == nullptr) return;
    auto fresh = [&](Walker*& w) {
        if (w == nullptr || w->level != wf.cap->level) {
            delete w;
            w = new Walker();
            w->vu.st.vf[0].f[3] = 1.0f;  // (vf0 = (0, 0, 0, 1), as the hardware's)
            w->level = wf.cap->level;
            w->assets = wf.assets;
        }
    };
    fresh(g_walker);
    static const bool parallel = std::getenv("RAC3_MRPM_PARALLEL") == nullptr || std::atoi(std::getenv("RAC3_MRPM_PARALLEL")) != 0;
    const std::shared_ptr<const mrpm::MobyAssets> mobys = wf.cap->mobys ? mrpm::moby_assets_for(wf.cap->level) : nullptr;
    if (mobys != nullptr) const_cast<WorldAssets&>(*A).mobys = mobys;  // (this thread's to write)
    const mrpm::MobyAssets* MA = mobys.get();
    // the mobys' range, apart
    SceneFrame mf;
    mf.serial = wf.cap->serial;
    double moby_ms = 0;
    bool any_moby = false;
    for (const CaptureRange& cr : wf.cap->ranges) any_moby = any_moby || cr.pass == kPassMobyRange;
    auto walk_mobys = [&](SceneFrame& into, Walker& w) {
        const auto m0 = std::chrono::steady_clock::now();
        Build mb(into, w);
        mb.A = A;
        mb.cap = wf.cap.get();
        mb.MA = MA;
        for (CaptureRange& cr : wf.cap->ranges) {
            if (cr.pass != kPassMobyRange) continue;
            capture_bytes(cr, true);  // (M31: the slices copied out, here)
            mb.pass = cr.pass;  // (its scene passes the walk's: one per dry stretch)
            mb.gs.open = false;
            mb.walk(cr);
        }
        moby_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m0).count();
    };
    // (M28c, RAC3_PERF_PLAN_THREAD) the batches planned on the workers: each scene's places after its walk (the mobys' on their
    // thread, beside the world's), the draw commands once merged
    const bool plan = mrp_world_plan_on();
    std::shared_ptr<WorldPlan> wplan = plan ? mrp_world_plan_new() : nullptr, mplan;
    // (M32) the mobys' job holds this frame's locals by reference (mf, mplan, walk_mobys): should the world's walk below throw, the
    // locals are not left while it runs (the worker's catch would have it read them gone); on the way out the wait is already done
    struct HelperJoin {
        bool on = false;
        ~HelperJoin() {
            if (on) helper_wait();
        }
    } helper_join;
    if (any_moby && parallel) {
        fresh(g_moby_walker);
        if (plan) mplan = mrp_world_plan_new();
        helper_join.on = true;
        helper_run([&] {
            const prof::Job pj(prof::kWorkerMobyScene);
            const auto a = std::chrono::steady_clock::now();
            walk_mobys(mf, *g_moby_walker);
            if (mplan) mrp_world_plan_passes(*mplan, mf, 0, mf.passes.size());
            if (g_wst_on) wst[kWsMobys] = ws_ms(a, std::chrono::steady_clock::now());
        });
    }
    const int mt = wscene_mt_mode();
    ++g_wsmt_frames;
    bool can_parallel = mt != 0 && !g_check_on && !wf.cap->native_world.marker_only;
    bool has_tfrag = false, has_tie = false, has_shrub = false;
    if (can_parallel) {
        int stage = 0;
        for (const CaptureRange& cr : wf.cap->ranges) {
            if (cr.pass == kPassMobyRange) continue;
            if (cr.pass == 0) {
                if (stage > 0) { can_parallel = false; break; }
                has_tfrag = true;
            } else if (cr.pass == 1) {
                if (stage > 1) { can_parallel = false; break; }
                stage = 1;
                has_tie = true;
            } else if (cr.pass == 2) {
                stage = 2;
                has_shrub = true;
            } else {
                can_parallel = false;
                break;
            }
        }
        can_parallel = can_parallel && has_tie && (has_tfrag || has_shrub);
    }
    auto walk_one = [&](Build& b, SceneFrame& into, CaptureRange& cr, bool cap) {
        if (cap) capture_bytes(cr, true);  // (M31: the slices copied out, here)
        ScenePass sp;
        sp.pass = cr.pass;
        sp.mark = cr.mark;
        sp.run_first = static_cast<uint32_t>(into.runs.size());
        sp.wfirst = static_cast<uint32_t>(into.writes.size());
        b.pass = cr.pass;
        b.gs.open = false;
        b.walk(cr);
        sp.run_count = static_cast<uint32_t>(into.runs.size()) - sp.run_first;
        into.passes.push_back(sp);
    };
    const int tail = scene_tail_mode();
    ++g_st_frames;
    if (can_parallel) {
        ++g_wsmt_parallel;
        fresh(g_w2_walker);
        SceneFrame f_tf, f_sh;
        // (M56: the tie scene kept by its late plan, RAC3_PERF_SCENE_TAIL, after the build's end)
        const std::shared_ptr<SceneFrame> f_tie_sp = std::make_shared<SceneFrame>();
        SceneFrame& f_tie = *f_tie_sp;
        f_tf.serial = f_tie.serial = f_sh.serial = wf.cap->serial;
        std::shared_ptr<WorldPlan> p_tf = plan && has_tfrag ? mrp_world_plan_new() : nullptr;
        std::shared_ptr<WorldPlan> p_tie = plan ? mrp_world_plan_new() : nullptr;
        std::shared_ptr<WorldPlan> p_sh = plan && has_shrub ? mrp_world_plan_new() : nullptr;
        const bool late = tail != 0 && has_tfrag && p_tie != nullptr;  // (M56: the tie places planned after the hand-over)
        struct W2Join {
            bool on = false;
            ~W2Join() {
                if (on) w2_wait();
            }
        } w2_join;
        w2_join.on = true;
        w2_run([&] {
            const auto a = std::chrono::steady_clock::now();
            if (g_wst_on) wst[kWsW2Start] = ws_ms(t0, a);
            if (has_tfrag) {
                Build bt(f_tf, *g_w2_walker);
                bt.A = A;
                bt.cap = wf.cap.get();
                bt.MA = MA;
                for (CaptureRange& cr : wf.cap->ranges)
                    if (cr.pass == 0) walk_one(bt, f_tf, cr, true);
                if (p_tf) mrp_world_plan_passes(*p_tf, f_tf, 0, f_tf.passes.size());
            }
            const auto b = std::chrono::steady_clock::now();
            if (g_wst_on) wst[kWsTfrag] = ws_ms(a, b);
            if (has_shrub) {
                Build bs(f_sh, *g_w2_walker);
                bs.A = A;
                bs.cap = wf.cap.get();
                bs.MA = MA;
                for (CaptureRange& cr : wf.cap->ranges)
                    if (cr.pass == 2) walk_one(bs, f_sh, cr, true);
                if (p_sh) mrp_world_plan_passes(*p_sh, f_sh, 0, f_sh.passes.size());
            }
            if (g_wst_on) wst[kWsShrub] = ws_ms(b, std::chrono::steady_clock::now());
        });
        const auto ty0 = std::chrono::steady_clock::now();
        {
            Build by(f_tie, *g_walker);
            by.A = A;
            by.cap = wf.cap.get();
            by.MA = MA;
            for (CaptureRange& cr : wf.cap->ranges)
                if (cr.pass == 1) walk_one(by, f_tie, cr, true);
            const auto tp = std::chrono::steady_clock::now();
            if (p_tie && !late) mrp_world_plan_passes(*p_tie, f_tie, 0, f_tie.passes.size());
            if (g_wst_on) wst[kWsTiePlan] = ws_ms(tp, std::chrono::steady_clock::now());
        }
        const auto ty1 = std::chrono::steady_clock::now();
        w2_wait();
        w2_join.on = false;
        const auto tm3 = std::chrono::steady_clock::now();
        if (g_wst_on) wst[kWsTie] = ws_ms(ty0, ty1), wst[kWsW2Wait] = ws_ms(ty1, tm3);
        if (has_tfrag) {
            if (late) ++g_st_late;
            // (M56: the tie scene's plan made with RAC3_PERF_SCENE_TAIL=2's check: before the merges, as =0 makes it, compared with the late one)
            std::shared_ptr<WorldPlan> p_tie_ref;
            if (late && tail == 2) {
                p_tie_ref = mrp_world_plan_new();
                mrp_world_plan_passes(*p_tie_ref, f_tie, 0, f_tie.passes.size());
            }
            f = std::move(f_tf);
            if (plan) wplan = std::move(p_tf);
            if (tail != 0) {  // (M56: the merged vectors at their sizes once - the mobys' and, roughly, the effects' room included)
                if (any_moby && parallel) helper_wait();
                reserve_merged(f, {&f_tie, has_shrub ? &f_sh : nullptr, any_moby ? &mf : nullptr});
            }
            const size_t n1 = f.passes.size();
            const uint32_t r1 = static_cast<uint32_t>(f.runs.size());
            merge_scene(f, f_tie);
            if (plan && !late) mrp_world_plan_append(*wplan, std::move(*p_tie), n1, r1);
            if (late) mrp_world_plan_size(*wplan, f.passes.size());  // (the tie places' plans: empty until the late plan fills them)
            if (has_shrub) {
                const size_t n2 = f.passes.size();
                const uint32_t r2 = static_cast<uint32_t>(f.runs.size());
                merge_scene(f, f_sh);
                if (plan) mrp_world_plan_append(*wplan, std::move(*p_sh), n2, r2);
            }
            if (late) {
                // (M56) the tie places' plans made once the scene is handed over (the build's end, worker_loop): they are needed only at the
                // tie places, after the frame's first places and its lighting; the drawing waits for them there (WorldFrame::plan_wait).
                // Made from the tie scene (kept: the merge copied it), their runs moved by the merge's shift, into the places' slots
                const size_t lo = n1, n = f_tie.passes.size();
                wf.plan_late_lo = lo;
                wf.plan_late_hi = lo + n;
                const std::shared_ptr<WorldPlan> P = wplan;  // (held by the job: the frame takes it at the build's end)
                const uint64_t serial = wf.cap->serial;
                wf.late = [f_tie_sp, p_tie, p_tie_ref, P, lo, n, r1, serial] {
                    mrp_world_plan_passes(*p_tie, *f_tie_sp, 0, n);
                    if (p_tie_ref) {  // (=2: the late plan against the one made before the merges)
                        uint64_t cmp = 0, other = 0;
                        const int bad = mrp_world_plans_same(*p_tie, *p_tie_ref, 0, n, cmp, other);
                        g_st_plan_cmp += cmp;
                        g_st_plan_other += other;
                        if (bad != 0 && g_st_plan_bad.fetch_add(static_cast<uint64_t>(bad)) < 5)
                            std::fprintf(stderr, "[perf] scene tail: frame %llu: %d tie places' plans differ\n", static_cast<unsigned long long>(serial), bad);
                    }
                    mrp_world_plan_move(*P, std::move(*p_tie), lo, n, r1);
                };
                wf.plan_late_done.store(false);  // (after the job is set: worker_loop runs it, then marks it done)
            }
        } else {
            f = std::move(f_tie);
            if (plan) wplan = std::move(p_tie);
            const size_t n2 = f.passes.size();
            const uint32_t r2 = static_cast<uint32_t>(f.runs.size());
            merge_scene(f, f_sh);
            if (plan) mrp_world_plan_append(*wplan, std::move(*p_sh), n2, r2);
        }
        if (g_wst_on) wst[kWsMerge3] = ws_ms(tm3, std::chrono::steady_clock::now());
        if (mt == 2) {
            fresh(g_wseq_walker);
            SceneFrame f_ref;
            f_ref.serial = wf.cap->serial;
            Build bs(f_ref, *g_wseq_walker);
            bs.A = A;
            bs.cap = wf.cap.get();
            bs.MA = MA;
            for (CaptureRange& cr : wf.cap->ranges)
                if (cr.pass != kPassMobyRange) walk_one(bs, f_ref, cr, false);
            ++g_wsmt_checked;
            std::string why;
            if (!scenes_equal(f, f_ref, why)) {
                const uint64_t n = g_wsmt_differ.fetch_add(1) + 1;
                if (n <= 5)
                    std::fprintf(stderr, "[perf] wscene mt differ frame %llu: %s\n", static_cast<unsigned long long>(wf.cap->serial), why.c_str());
            }
        }
    } else {
        Build b(f, *g_walker);
        b.A = A;
        b.cap = wf.cap.get();
        b.MA = MA;
        for (CaptureRange& cr : wf.cap->ranges) {
            if (cr.pass == kPassMobyRange) continue;
            if (wf.cap->native_world.marker_only) f.passes.push_back({cr.pass, cr.mark});
            else walk_one(b, f, cr, true);
        }
        if (plan) mrp_world_plan_passes(*wplan, f, 0, f.passes.size());
    }
    const auto th0 = std::chrono::steady_clock::now();
    if (any_moby && parallel) helper_wait();
    else if (any_moby) walk_mobys(mf, *g_walker);
    const auto th1 = std::chrono::steady_clock::now();
    const size_t npass = f.passes.size();
    const uint32_t nrun = static_cast<uint32_t>(f.runs.size());
    if (any_moby) merge_scene(f, mf);
    const auto th2 = std::chrono::steady_clock::now();
    if (plan) {
        if (mplan) mrp_world_plan_append(*wplan, std::move(*mplan), npass, nrun);
        else mrp_world_plan_passes(*wplan, f, npass, f.passes.size());
        if (tail == 0) {
            mrp_world_plan_commands(*wplan, f, wf.cap->level);
        } else if (mrp_world_plan_commands_begin(*wplan, f, wf.cap->level)) {
            // (M56) the commands by ranges: a third on rac3-wscene2, a third on rac3-mscene, the rest here (each run's words its own)
            const size_t n = f.runs.size(), a = n / 3, b = 2 * n / 3;
            WorldPlan& P = *wplan;
            const SceneFrame& S = f;
            struct Join {
                bool w2 = false, h = false;
                ~Join() {
                    if (w2) w2_wait();
                    if (h) helper_wait();
                }
            } join;
            if (a != 0) {
                join.w2 = true;
                w2_run([&P, &S, a] { mrp_world_plan_commands_range(P, S, 0, a); });
                join.h = true;
                helper_run([&P, &S, a, b] { mrp_world_plan_commands_range(P, S, a, b); });
            }
            mrp_world_plan_commands_range(P, S, a != 0 ? b : 0, n);  // (under three runs: all here)
            if (join.w2) w2_wait(), join.w2 = false;
            if (join.h) helper_wait(), join.h = false;
            mrp_world_plan_commands_end(P, S);
            if (tail == 2) {  // (testing: the commands made again in one loop, compared)
                std::shared_ptr<WorldPlan> r = mrp_world_plan_new();
                mrp_world_plan_commands(*r, f, wf.cap->level);
                ++g_st_cmd_cmp;
                if (!mrp_world_plan_cmds_same(P, *r) && g_st_cmd_bad.fetch_add(1) < 5)
                    std::fprintf(stderr, "[perf] scene tail: frame %llu: the commands differ\n", static_cast<unsigned long long>(wf.cap->serial));
            }
        }
        wf.plan = std::move(wplan);
    }
    f.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (g_wst_on) {
        wst[kWsHelperWait] = ws_ms(th0, th1);
        wst[kWsMerge] = ws_ms(th1, th2);
        wst[kWsCommands] = ws_ms(th2, std::chrono::steady_clock::now());
        wst[kWsTotal] = f.ms;
        const std::lock_guard<std::mutex> lk(g_wst.m);
        ++g_wst.n;
        for (int k = 0; k < kWsN; ++k) g_wst.v[k] += wst[k];
        if (g_wst.n == 300) {  // (a line every 300 builds: the last capture's serial and level)
            const double n = static_cast<double>(g_wst.n);
            std::fprintf(stderr, "[wst] serial %llu level %d: 300 builds, ms each: tie %.3f (its plan %.3f), tfrag %.3f, shrub %.3f (w2 started at %.3f), w2 wait %.3f, "
                                 "merges %.3f, mobys %.3f, their wait %.3f, merge %.3f, commands %.3f, total %.3f\n", static_cast<unsigned long long>(wf.cap->serial),
                         wf.cap->level, g_wst.v[kWsTie] / n, g_wst.v[kWsTiePlan] / n, g_wst.v[kWsTfrag] / n, g_wst.v[kWsShrub] / n, g_wst.v[kWsW2Start] / n,
                         g_wst.v[kWsW2Wait] / n, g_wst.v[kWsMerge3] / n, g_wst.v[kWsMobys] / n, g_wst.v[kWsHelperWait] / n, g_wst.v[kWsMerge] / n,
                         g_wst.v[kWsCommands] / n, g_wst.v[kWsTotal] / n);
            const uint64_t rn = g_ready_n.exchange(0), rns = g_ready_ns.exchange(0);
            std::fprintf(stderr, "[wst] the effects' merge on the drawing's thread: %.3f ms (%llu)\n", rn != 0 ? static_cast<double>(rns) / 1e6 / static_cast<double>(rn) : 0.0,
                         static_cast<unsigned long long>(rn));
            g_wst.n = 0;
            for (double& x : g_wst.v) x = 0;
        }
    }
    f.ok = true;
    std::lock_guard<std::mutex> lk(g_tot_m);
    ++g_tot.frames;
    g_tot.moby_ms += moby_ms;
    g_tot.moby_left += f.moby_left;
    g_tot.moby_other_class += f.moby_other_class;
    g_tot.moby_clip += f.moby_clip;
    g_tot.moby_lacking += f.moby_lacking;
    g_tot.moby_tpl_bad += f.moby_tpl_bad;
    for (const ScenePass& sp : f.passes) g_tot.moby_passes += sp.pass == kPassMobyRange ? 1 : 0;
    for (int k = 0; k < kPrograms; ++k) {
        g_tot.draws[k] += f.draws[k];
        g_tot.unknown[k] += f.unknown[k];
        g_tot.programs_run[k] += f.programs_run[k];
    }
    g_tot.setups += f.setups;
    g_tot.unknown_program += f.unknown_program;
    g_tot.runs += f.runs.size();
    g_tot.writes += f.writes.size();
    g_tot.svert += f.sverts.size();
    g_tot.other += f.stream_other;
    g_tot.ms += f.ms;
    g_tot.ms_max = std::max(g_tot.ms_max, f.ms);
}

void worker_loop() {
    platform::set_thread_name("rac3-wscene");
    platform::place_thread(platform::ThreadKind::Scene);  // (M39: its cores, RAC3_PERF_AFFINITY)
    ps2fpu::enter_ee_rounding();  // (the ported programs and the CPU references round as the game's thread)
    Worker& w = *g_worker;
    for (;;) {
        std::shared_ptr<WorldFrame> wf;
        {
            std::unique_lock<std::mutex> lk(w.m);
            w.cv.wait(lk, [&w] { return w.quit || !w.q.empty(); });
            if (w.q.empty()) return;
            wf = std::move(w.q.front());
            w.q.pop_front();
            w.busy = true;
        }
        try {
            const prof::Job pj(prof::kWorkerScene);
            build(*wf);
        } catch (...) {
            std::fprintf(stderr, "[mrpw] the scene's build failed\n");
            wf->late = nullptr;  // (M56: no late plan of a failed build)
            wf->plan_late_done.store(true);
        }
        {
            std::lock_guard<std::mutex> lk(g_done_m);
            wf->done.store(true);
        }
        g_done_cv.notify_all();
        if (wf->late) {  // (M56: the tie places' plans, after the scene is handed over; a failure leaves them unplanned - drawn as before M28c)
            try {
                const prof::Job pj(prof::kWorkerScene);
                wf->late();
            } catch (...) {
                std::fprintf(stderr, "[mrpw] the tie places' late plan failed\n");
            }
            wf->late = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_done_m);
                wf->plan_late_done.store(true);
            }
            g_done_cv.notify_all();
        }
        {
            std::lock_guard<std::mutex> lk(w.m);
            w.busy = false;
        }
        w.cv.notify_all();
    }
}

void start_build(std::shared_ptr<WorldFrame> wf) {
    if (g_worker == nullptr) {
        g_worker = new Worker;
        g_worker->th = std::thread(worker_loop);
    }
    {
        std::lock_guard<std::mutex> lk(g_worker->m);
        g_worker->q.push_back(std::move(wf));
    }
    g_worker->cv.notify_all();
}

// ---- (M6) the effects' scene: their ranges walked on a VU1 of their own, on a thread of their own, once the packet's last
// transfer is in (fx_close)

Walker* g_fx_walker = nullptr;
struct FxThread {
    std::thread th;
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::shared_ptr<WorldFrame>> q;
    bool busy = false;
};
FxThread* g_fx_thread = nullptr;
struct FxTotals {
    uint64_t frames = 0;
    double ms = 0;
} g_fx_tot;

void fx_build(WorldFrame& wf) {
    const auto t0 = std::chrono::steady_clock::now();
    SceneFrame& f = wf.fx;
    f.serial = wf.cap->serial;
    wf.fx_assets = world_assets_for(wf.cap->level);
    if (g_fx_walker == nullptr || g_fx_walker->level != wf.cap->level) {
        delete g_fx_walker;
        g_fx_walker = new Walker();
        g_fx_walker->vu.st.vf[0].f[3] = 1.0f;
        g_fx_walker->level = wf.cap->level;
        g_fx_walker->assets = wf.fx_assets;
    }
    Build b(f, *g_fx_walker);
    b.A = wf.fx_assets.get();
    b.cap = wf.cap.get();
    for (CaptureRange& cr : wf.cap->fx) {
        capture_bytes(cr, true);  // (M31: the slices copied out, here)
        ScenePass sp;
        sp.pass = cr.pass;
        sp.mark = cr.mark;
        sp.run_first = static_cast<uint32_t>(f.runs.size());
        sp.wfirst = static_cast<uint32_t>(f.writes.size());
        b.pass = cr.pass;
        b.gs.range = cr.pass - kPassSkyRange;
        b.gs.open = false;
        b.walk(cr);
        sp.run_count = static_cast<uint32_t>(f.runs.size()) - sp.run_first;
        f.passes.push_back(sp);
    }
    f.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    f.ok = true;
    std::lock_guard<std::mutex> lk(g_tot_m);
    ++g_fx_tot.frames;
    g_fx_tot.ms += f.ms;
    for (int k = 0; k < kPrograms; ++k) {
        g_tot.unknown[k] += f.unknown[k];
        g_tot.programs_run[k] += f.programs_run[k];
    }
    g_tot.fx_sprites += f.fx_sprites;
    g_tot.fx_lines += f.fx_lines;
    g_tot.fx_lines_drawn += f.fx_lines_drawn;
    for (const auto& [k, n] : f.fx_line_kinds) {
        FxLines& t = g_tot.fx_line_kinds[k];
        if (t.count == 0) t = {0, f.serial, wf.cap->level, n.first};
        t.count += n.count;
    }
    for (const ScenePass& sp : f.passes) {
        ++g_tot.fx_passes[sp.pass - kPassSkyRange];
        for (uint32_t r = sp.run_first; r < sp.run_first + sp.run_count; ++r)
            if (f.runs[r].kind == RunKind::Stream) g_tot.fx_verts += f.runs[r].b;
    }
}

void fx_thread_loop() {
    platform::set_thread_name("rac3-fxscene");
    platform::place_thread(platform::ThreadKind::Scene);  // (M39: its cores, RAC3_PERF_AFFINITY)
    ps2fpu::enter_ee_rounding();
    FxThread& t = *g_fx_thread;
    for (;;) {
        std::shared_ptr<WorldFrame> wf;
        {
            std::unique_lock<std::mutex> lk(t.m);
            t.cv.wait(lk, [&t] { return !t.q.empty(); });
            wf = std::move(t.q.front());
            t.q.pop_front();
            t.busy = true;
        }
        try {
            fx_build(*wf);
        } catch (...) {
            std::fprintf(stderr, "[mrpw] the effects' scene build failed\n");
        }
        {
            std::lock_guard<std::mutex> lk(g_done_m);
            wf->fx_done.store(true);
        }
        g_done_cv.notify_all();
        {
            std::lock_guard<std::mutex> lk(t.m);
            t.busy = false;
        }
        t.cv.notify_all();
    }
}

// orig: (none) the open effects capture complete: its build started (the game's thread)
void fx_close() {
    std::shared_ptr<WorldFrame> wf = std::move(g_fx_open.wf);
    g_fx_open = FxOpen{};
    if (!wf || wf->fx_started) return;
    wf->fx_started = true;
    if (wf->cap->fx.empty()) return;
    wf->fx_done.store(false);
    if (g_fx_thread == nullptr) {
        g_fx_thread = new FxThread;
        g_fx_thread->th = std::thread(fx_thread_loop);
        g_fx_thread->th.detach();
    }
    {
        std::lock_guard<std::mutex> lk(g_fx_thread->m);
        g_fx_thread->q.push_back(std::move(wf));
    }
    g_fx_thread->cv.notify_all();
}

}  // namespace

void WorldFrame::plan_wait() const {
    if (plan_late_done.load()) return;
    std::unique_lock<std::mutex> lk(g_done_m);
    g_done_cv.wait(lk, [this] { return plan_late_done.load(); });
}
void WorldFrame::wait() const {
    std::unique_lock<std::mutex> lk(g_done_m);
    g_done_cv.wait(lk, [this] { return done.load() && fx_done.load(); });
}

void WorldFrame::ready() {
    wait();
    if (merged.load()) return;
    const auto t0 = std::chrono::steady_clock::now();
    if (scene.ok && fx.ok) merge_scene(scene, fx);
    merged.store(true);
    if (g_wst_on) {  // (M56, testing: the effects' merge on the drawing's thread)
        g_ready_ns += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
        ++g_ready_n;
    }
}

mrp::GpuWords& tpl_words() { return g_tw; }

namespace {
std::mutex g_pre_mu;
std::shared_ptr<PreloadedTextures> g_pre_tex;
int g_pre_level = -1;
int g_pre_running = 0;  // (g_pre_mu) the read-ahead threads not done: scene_sync waits for them, the game closed during a level's load
std::condition_variable& g_pre_cv = *new std::condition_variable;
}  // namespace

void scene_preload_level() {
    if (g_world_renderer.load(std::memory_order_relaxed) == 0) return;
    const uint32_t level = hw_dma_view_read32(kLevelId);  // (M31: as the walk going on reads memory, outside one memory's)
    if (static_cast<int>(level) == g_pre_level || level > 63) return;
    g_pre_level = static_cast<int>(level);
    {  // (a level the setup exported: its world asset's directory)
        if (!generated::is_dir(world_asset_dir() + "/" + level_dir_name(static_cast<int>(level)))) return;
    }
    // (on a thread of its own: the world's asset, the mobys', the textures' files; the GL's part at the first frame drawn)
    {
        std::lock_guard<std::mutex> lk(g_pre_mu);
        ++g_pre_running;
    }
    std::thread([lv = static_cast<int>(level)] {
        platform::set_thread_name("rac3-preload");
        platform::place_thread(platform::ThreadKind::Other);  // (M39: its cores, RAC3_PERF_AFFINITY)
        const auto t0 = std::chrono::steady_clock::now();
        const bool w = world_assets_for(lv) != nullptr;
        const bool m = mrpm::moby_assets_for(lv) != nullptr;
        std::shared_ptr<PreloadedTextures> pt = read_level_textures(lv);
        {
            std::lock_guard<std::mutex> lk(g_pre_mu);
            g_pre_tex = pt;
        }
        std::fprintf(stderr, "[mrpw] level %d's assets read ahead at its load in %.0f ms (world %s, mobys %s, textures %.0f ms)\n", lv,
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), w ? "yes" : "no", m ? "yes" : "no", pt->ms);
        pt.reset();
        {
            std::lock_guard<std::mutex> lk(g_pre_mu);
            --g_pre_running;
        }
        g_pre_cv.notify_all();
    }).detach();
}

std::shared_ptr<PreloadedTextures> scene_preloaded_textures(int level) {
    std::lock_guard<std::mutex> lk(g_pre_mu);
    if (!g_pre_tex || g_pre_tex->level != level) return nullptr;
    auto t = std::move(g_pre_tex);
    g_pre_tex.reset();
    return t;
}

void scene_sync() {
    {
        std::unique_lock<std::mutex> lk(g_pre_mu);
        g_pre_cv.wait(lk, [] { return g_pre_running == 0; });
    }
    if (g_fx_thread != nullptr) {
        std::unique_lock<std::mutex> lk(g_fx_thread->m);
        g_fx_thread->cv.wait(lk, [] { return g_fx_thread->q.empty() && !g_fx_thread->busy; });
    }
    w2_wait();
    helper_wait();
    if (g_worker == nullptr) return;
    std::unique_lock<std::mutex> lk(g_worker->m);
    g_worker->cv.wait(lk, [] { return g_worker->q.empty() && !g_worker->busy; });
}

namespace {
struct CheckTotals {
    uint64_t frames = 0, frames_count_differ = 0, draws = 0, gpu = 0, run = 0, differ = 0, qwords = 0, qwords_differ = 0, out_of_step = 0;
    uint64_t by_prog[kPrograms] = {}, differ_by_prog[kPrograms] = {};
    int notes = 0;
} g_ck;
vu1::StartHook g_prev_start;

bool check_start(vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick) {
    const Program pr = program_of(hash);
    const int64_t at = gs::gs_global().vif1_code_at();
    Capture* target = nullptr;  // (the capture of the span the start is in)
    if (pr != Program::None && at >= 0)
        for (size_t k = 0; k < g_check_spans.size(); ++k)
            if (static_cast<uint32_t>(at) >= g_check_spans[k].first && static_cast<uint32_t>(at) < g_check_spans[k].second)
                target = k < g_check_span_cap.size() && g_check_span_cap[k] != nullptr ? g_check_span_cap[k] : g_check_target.get();
    if (target == nullptr) return g_prev_start ? g_prev_start(vu, start, hash, fn, kick) : false;
    CheckDraw d;
    d.prog = pr;
    d.start = start;
    d.prim_first = static_cast<uint32_t>(gs::gs_global().primitives().size());
    d.at = at;
    d.stream = g_stream_serial;
    static const bool st_dbg = std::getenv("RAC3_MRPW_TFBDBG") != nullptr;
    if (st_dbg && pr == Program::TfragB) d.st = std::make_shared<VUState>(vu.st);
    if (pr == Program::TfragB && tfb_window(target->serial)) {
        CheckDraw b;
        b.prog = pr;
        b.start = start;
        b.st = std::make_shared<VUState>(vu.st);
        target->real_bstates.push_back(std::move(b));
    }
    const std::function<void(uint32_t)> tap = [&](uint32_t addr) {
        const uint32_t qwc = vu1::gif_packet_qwc(vu.st, addr);
        std::vector<Q4> k(qwc);
        for (uint32_t q = 0; q < qwc; ++q) k[q] = q4(vu.st.mem.data(), addr + q);
        d.kicks.push_back(std::move(k));
        kick(addr);
    };
    bool r = true;
    if (g_prev_start && g_prev_start(vu, start, hash, fn, tap)) r = true;
    else fn(vu.st, start, tap);
    d.prim_end = static_cast<uint32_t>(gs::gs_global().primitives().size());
    if (!d.kicks.empty()) target->real.push_back(std::move(d));
    return r;
}

// orig: (none) a kicked packet as the GS reads it: per PACKED qword the bits its register takes (RGBA's bytes, STQ's S T Q, XYZF2's
// X Y Z F and ADC, XYZ2's X Y Z, A+D's data and register), the tags whole
void gs_view(const std::vector<Q4>& pk, std::vector<Q4>& out) {
    size_t i = 0;
    while (i < pk.size()) {
        const Q4& t = pk[i];
        const uint64_t lo = t[0] | static_cast<uint64_t>(t[1]) << 32, hi = t[2] | static_cast<uint64_t>(t[3]) << 32;
        const uint32_t nloop = bits(lo, 0, 15), flg = bits(lo, 58, 2), nreg = bits(lo, 60, 4) == 0 ? 16 : bits(lo, 60, 4);
        // (the tag as the GS reads it: REGS' descriptors past NREG unread - the moby program's A+D tag's high half is what its buffer held)
        Q4 tv = t;
        if (nreg <= 8) tv[3] = 0;
        if (nreg < 8) tv[2] &= static_cast<uint32_t>((1ull << (4 * nreg)) - 1);
        out.push_back(tv);
        ++i;
        const size_t n = flg == 0 ? static_cast<size_t>(nloop) * nreg : flg == 1 ? (static_cast<size_t>(nloop) * nreg + 1) / 2 : nloop;
        for (size_t k = 0; k < n && i < pk.size(); ++k, ++i) {
            Q4 q = pk[i];
            if (flg == 0) {
                switch (bits(hi, static_cast<int>(4 * (k % nreg)), 4)) {
                case 0x1: for (auto& w : q) w &= 0xff; break;
                case 0x2: q[3] = 0; break;
                case 0x4: q = {q[0] & 0xffff, q[1] & 0xffff, (q[2] >> 4) & 0xffffff, ((q[3] >> 4) & 0xff) | (q[3] & 0x8000)}; break;
                case 0x5: q = {q[0] & 0xffff, q[1] & 0xffff, q[2], q[3] & 0x8000}; break;
                case 0xe: q[2] &= 0xff; q[3] = 0; break;
                default: break;
                }
            }
            out.push_back(q);
        }
        if (bits(lo, 15, 1) != 0) break;
    }
    for (; i < pk.size(); ++i) out.push_back(pk[i]);
}

std::string state_diff_text(const VUState& x, const VUState& y) {
    std::string o;
    char t[160];
    for (int r = 0; r < 32; ++r)
        if (std::memcmp(&x.vf[r], &y.vf[r], 16) != 0) {
            std::snprintf(t, sizeof t, " vf%d %08x %08x %08x %08x / %08x %08x %08x %08x", r, x.vf[r].u[0], x.vf[r].u[1], x.vf[r].u[2], x.vf[r].u[3], y.vf[r].u[0], y.vf[r].u[1],
                          y.vf[r].u[2], y.vf[r].u[3]);
            o += t;
        }
    for (int r = 0; r < 16; ++r)
        if (x.vi[r] != y.vi[r]) {
            std::snprintf(t, sizeof t, " vi%d %04x / %04x", r, x.vi[r] & 0xffff, y.vi[r] & 0xffff);
            o += t;
        }
    if (std::memcmp(&x.acc, &y.acc, 16) != 0) o += " acc";
    if (std::memcmp(&x.q, &y.q, 4) != 0) o += " q";
    if (x.clipflag != y.clipflag || x.macflag != y.macflag || x.statusflag != y.statusflag || x.clip_visible != y.clip_visible) {
        std::snprintf(t, sizeof t, " flags clip %06x/%06x mac %04x/%04x st %03x/%03x", x.clipflag, y.clipflag, x.macflag, y.macflag, x.statusflag, y.statusflag);
        o += t;
    }
    int runs = 0;
    for (uint32_t qa = 0; qa < 0x400 && runs < 12;) {
        if (std::memcmp(&x.mem[qa * 16], &y.mem[qa * 16], 16) == 0) {
            ++qa;
            continue;
        }
        uint32_t qb = qa;
        while (qb < 0x400 && std::memcmp(&x.mem[qb * 16], &y.mem[qb * 16], 16) != 0) ++qb;
        std::snprintf(t, sizeof t, " mem %03x..%03x", qa, qb - 1);
        o += t;
        ++runs;
        qa = qb;
    }
    return o;
}

void check_compare(WorldFrame& wf) {
    const std::vector<CheckDraw>& real = wf.cap->real;
    const std::vector<CheckDraw>& mine = wf.scene.check;
    if (!wf.cap->real_bstates.empty() || !wf.scene.bstates.empty()) {  // (RAC3_MRPW_TFBDBG) the tfrag B starts' states, in order
        const auto& ra = wf.cap->real_bstates;
        const auto& sb = wf.scene.bstates;
        std::fprintf(stderr, "[tfbdbg] frame %llu: %zu real tfrag B starts, the scene %zu\n", static_cast<unsigned long long>(wf.cap->serial), ra.size(), sb.size());
        for (size_t i = 0; i < std::min(ra.size(), sb.size()); ++i) {
            const std::string d = state_diff_text(*ra[i].st, *sb[i].st);
            if (!d.empty()) std::fprintf(stderr, "[tfbdbg]   %zu: B %03x / %03x:%s\n[tfbdbg]     after:%s\n", i, ra[i].start, sb[i].start, d.c_str(), sb[i].dbg.c_str());
        }
    }
    CheckTotals& c = g_ck;
    ++c.frames;
    if (real.size() != mine.size()) {
        ++c.frames_count_differ;
        static int count_notes = 0;
        if (count_notes++ < 10) {
            std::fprintf(stderr, "[mrpw check] frame %llu: %zu real draw starts, the scene %zu (level %d, moby ranges %s)\n", static_cast<unsigned long long>(wf.cap->serial),
                         real.size(), mine.size(), wf.cap->level, wf.cap->mobys_dry ? "dry" : "the replica's");
            size_t k = 0;
            while (k < real.size() && k < mine.size() && real[k].prog == mine[k].prog && real[k].start == mine[k].start) ++k;
            if (k < real.size()) std::fprintf(stderr, "[mrpw check]   first apart at %zu: real %s %03x\n", k, program_name(real[k].prog), real[k].start);
            for (size_t j = k > 2 ? k - 2 : 0; j < real.size() && j < k + 10; ++j)
                std::fprintf(stderr, "[mrpw check]   real %zu: %s %03x at stream %llu offset %lld\n", j, program_name(real[j].prog), real[j].start,
                             static_cast<unsigned long long>(real[j].stream), static_cast<long long>(real[j].at));
            for (const Capture::CheckSpan& sp : wf.cap->check_spans)
                std::fprintf(stderr, "[mrpw check]   span: stream %llu [%u, %u)\n", static_cast<unsigned long long>(sp.stream), sp.first, sp.end);
            for (const CaptureRange& cr : wf.cap->ranges)
                std::fprintf(stderr, "[mrpw check]   range: pass %d tags [%06x, %06x) %zu bytes, %zu pieces (%zu moby pieces, %d dry)\n", cr.pass, cr.first, cr.end, cr.bytes.size(),
                             cr.src.size(), cr.pieces.size(), static_cast<int>(std::count_if(cr.pieces.begin(), cr.pieces.end(), [](const CaptureRange::Piece& p) { return p.dry; })));
            if (k < mine.size()) std::fprintf(stderr, "[mrpw check]   first apart at %zu: the scene %s %03x\n", k, program_name(mine[k].prog), mine[k].start);
        }
    }
    const size_t n = std::min(real.size(), mine.size());
    for (size_t i = 0; i < n; ++i) {
        const CheckDraw &a = real[i], &b = mine[i];
        if (a.prog != b.prog || a.start != b.start) {
            ++c.out_of_step;
            if (c.notes++ < 20)
                std::fprintf(stderr, "[mrpw check] frame %llu draw %zu: real %s %03x, the scene %s %03x\n", static_cast<unsigned long long>(wf.cap->serial), i, program_name(a.prog),
                             a.start, program_name(b.prog), b.start);
            break;
        }
        ++c.draws;
        ++(b.run ? c.run : c.gpu);
        const int pi = static_cast<int>(a.prog);
        ++c.by_prog[pi];
        std::vector<Q4> qa, qb;
        for (const auto& k : a.kicks) gs_view(k, qa);
        for (const auto& k : b.kicks) gs_view(k, qb);
        c.qwords += qa.size();
        uint64_t bad = qa.size() != qb.size() ? 1 : 0;
        for (size_t q = 0; q < std::min(qa.size(), qb.size()); ++q) bad += qa[q] != qb[q] ? 1 : 0;
        if (bad != 0) {
            ++c.differ;
            ++c.differ_by_prog[pi];
            c.qwords_differ += bad;
            if (c.notes++ < 20) {
                size_t q = 0;
                while (q < std::min(qa.size(), qb.size()) && qa[q] == qb[q]) ++q;
                const Q4 x = q < qa.size() ? qa[q] : Q4{}, y = q < qb.size() ? qb[q] : Q4{};
                std::fprintf(stderr, "[mrpw check] frame %llu draw %zu (%s %03x, %s): %zu / %zu qwords, %llu differ; first at %zu: real %08x %08x %08x %08x scene %08x %08x %08x %08x\n",
                             static_cast<unsigned long long>(wf.cap->serial), i, program_name(a.prog), a.start, b.run ? "run" : "asset", qa.size(), qb.size(),
                             static_cast<unsigned long long>(bad), q, x[0], x[1], x[2], x[3], y[0], y[1], y[2], y[3]);
                if (!b.dbg.empty()) std::fprintf(stderr, "[mrpw check]   before it:%s\n", b.dbg.c_str());
                if (a.st && b.st) {  // (RAC3_MRPW_TFBDBG) where the VU1's states at the start differ
                    const VUState &x = *a.st, &y = *b.st;
                    std::string o;
                    char t[160];
                    for (int r = 0; r < 32; ++r)
                        if (std::memcmp(&x.vf[r], &y.vf[r], 16) != 0) {
                            std::snprintf(t, sizeof t, " vf%d %08x %08x %08x %08x / %08x %08x %08x %08x", r, x.vf[r].u[0], x.vf[r].u[1], x.vf[r].u[2], x.vf[r].u[3], y.vf[r].u[0],
                                          y.vf[r].u[1], y.vf[r].u[2], y.vf[r].u[3]);
                            o += t;
                        }
                    for (int r = 0; r < 16; ++r)
                        if (x.vi[r] != y.vi[r]) {
                            std::snprintf(t, sizeof t, " vi%d %04x / %04x", r, x.vi[r] & 0xffff, y.vi[r] & 0xffff);
                            o += t;
                        }
                    if (std::memcmp(&x.acc, &y.acc, 16) != 0) o += " acc";
                    if (std::memcmp(&x.q, &y.q, 4) != 0) o += " q";
                    if (std::memcmp(&x.p, &y.p, 4) != 0) o += " p";
                    std::snprintf(t, sizeof t, " flags clip %06x/%06x vis %06x/%06x mac %04x/%04x vis %04x/%04x st %03x/%03x vis %03x/%03x", x.clipflag, y.clipflag, x.clip_visible,
                                  y.clip_visible, x.macflag, y.macflag, x.mac_visible, y.mac_visible, x.statusflag, y.statusflag, x.status_visible, y.status_visible);
                    o += t;
                    int runs = 0;
                    for (uint32_t qa = 0; qa < 0x400 && runs < 12;) {
                        if (std::memcmp(&x.mem[qa * 16], &y.mem[qa * 16], 16) == 0) { ++qa; continue; }
                        uint32_t qb = qa;
                        while (qb < 0x400 && std::memcmp(&x.mem[qb * 16], &y.mem[qb * 16], 16) != 0) ++qb;
                        std::snprintf(t, sizeof t, " mem %03x..%03x", qa, qb - 1);
                        o += t;
                        ++runs;
                        qa = qb;
                    }
                    std::fprintf(stderr, "[mrpw check]   state (real / scene):%s\n", o.c_str());
                }
            }
        }
    }
}
}  // namespace

bool scene_install() {
    // the default (M6's end): this renderer when the setup exported the assets, the batch MRP for its own checks (RAC3_WORLD_MRP_CHECK,
    // RAC3_MRP_<drawer>=2.., which check the batch MRP's draws); RAC3_RENDERER=batch|mrp1 (and the debug menu) choose
    {
        auto check_var = [](const char* n) {
            const char* e = std::getenv(n);
            return e != nullptr && std::atoi(e) >= 2;
        };
        const bool assets = generated::is_dir(world_asset_dir());
        const bool batch_checks = std::getenv("RAC3_WORLD_MRP_CHECK") != nullptr || check_var("RAC3_MRP_TIE") || check_var("RAC3_MRP_TFRAG") ||
                                  check_var("RAC3_MRP_SHRUB") || check_var("RAC3_MRP_MOBY");
        g_world_renderer.store(assets && !batch_checks ? 1 : 0);
    }
    // (M23: RAC3_RENDERER's words vulkan / opengl / auto choose the graphics API, main.cpp; batch / mrp1 this renderer, comma-separated)
    if (const char* e = std::getenv("RAC3_RENDERER")) {
        const std::string r = std::string(",") + e + ",";
        if (r.find(",mrp1,") != std::string::npos) g_world_renderer.store(1);
        else if (r.find(",batch,") != std::string::npos) g_world_renderer.store(0);
    }
    if (const char* e = std::getenv("RAC3_MRPM")) g_moby_renderer.store(std::atoi(e) != 0 ? 1 : 0);
    g_vif1_stream_observer = &scene_vif1_stream;
    mrpm::mrp_scene_install();
    if (g_check_mode || g_fb_check) {
        g_prev_start = vu1::g_start_hook;
        vu1::g_start_hook = &check_start;
        g_world_renderer.store(1);
    }
    g_installed = true;
    std::fprintf(stderr, "[mrpw] the world renderer installed (%s)\n", g_world_renderer.load() != 0 ? "on (RAC3_RENDERER=batch: the batch MRP)" : "off: the batch MRP draws the world");
    return true;
}
bool scene_installed() { return g_installed; }

void scene_report() {
    if (!g_installed) return;
    scene_sync();
    if (g_wst_on && g_wst.n != 0) {
        const double n = static_cast<double>(g_wst.n);
        std::fprintf(stderr, "[wst] %llu builds, ms each: tie %.3f, tfrag %.3f, shrub %.3f (w2 started at %.3f), w2 wait %.3f, mobys %.3f, their wait %.3f, "
                             "merge %.3f, commands %.3f, total %.3f\n", static_cast<unsigned long long>(g_wst.n), g_wst.v[kWsTie] / n, g_wst.v[kWsTfrag] / n,
                     g_wst.v[kWsShrub] / n, g_wst.v[kWsW2Start] / n, g_wst.v[kWsW2Wait] / n, g_wst.v[kWsMobys] / n, g_wst.v[kWsHelperWait] / n,
                     g_wst.v[kWsMerge] / n, g_wst.v[kWsCommands] / n, g_wst.v[kWsTotal] / n);
    }
    if (tie_fast_mode() == 2)
        std::fprintf(stderr, "[mrpw] tie match check (RAC3_PERF_TIE_MATCH=2): %llu candidates compared, %llu differ\n",
                     static_cast<unsigned long long>(g_tie_fast_checked.load()), static_cast<unsigned long long>(g_tie_fast_bad.load()));
    std::fprintf(stderr, "[perf] scene tail (M56, RAC3_PERF_SCENE_TAIL=%d): %llu builds, %llu with the tie places planned after the hand-over; =2: %llu tie places' plans "
                         "compared (%llu from other registers), %llu differ; %llu frames' commands compared, %llu differ\n",
                 scene_tail_mode(), static_cast<unsigned long long>(g_st_frames.load()), static_cast<unsigned long long>(g_st_late.load()),
                 static_cast<unsigned long long>(g_st_plan_cmp.load()), static_cast<unsigned long long>(g_st_plan_other.load()),
                 static_cast<unsigned long long>(g_st_plan_bad.load()), static_cast<unsigned long long>(g_st_cmd_cmp.load()),
                 static_cast<unsigned long long>(g_st_cmd_bad.load()));
    std::fprintf(stderr,
                 "[perf] wscene mt (M50, RAC3_PERF_WSCENE_MT=%d): %llu frames (%llu parallel), %llu checked, %llu differ\n",
                 wscene_mt_mode(), static_cast<unsigned long long>(g_wsmt_frames.load()),
                 static_cast<unsigned long long>(g_wsmt_parallel.load()),
                 static_cast<unsigned long long>(g_wsmt_checked.load()),
                 static_cast<unsigned long long>(g_wsmt_differ.load()));
    {
        const uint64_t cc = g_ws_chk_class.load(), bc = g_ws_bad_class.load();
        const uint64_t ct = g_ws_chk_tfrag.load(), bt = g_ws_bad_tfrag.load();
        const uint64_t cy = g_ws_chk_tie.load(), by = g_ws_bad_tie.load();
        const uint64_t cx = g_ws_chk_tietex.load(), bx = g_ws_bad_tietex.load();
        const uint64_t cv = g_ws_chk_vif.load(), bv = g_ws_bad_vif.load();
        const uint64_t tot_c = cc + ct + cy + cx + cv, tot_b = bc + bt + by + bx + bv;
        std::fprintf(stderr,
                     "[perf] wscene fast (M48, RAC3_PERF_WSCENE_FAST=%d): %llu checked, %llu differ "
                     "(class %llu/%llu, tfrag %llu/%llu, tie %llu/%llu, tietex %llu/%llu, vif %llu/%llu); "
                     "hits: tfrag %llu, tie %llu, tie_tex dedup %llu\n",
                     wscene_fast_mode(), static_cast<unsigned long long>(tot_c), static_cast<unsigned long long>(tot_b),
                     static_cast<unsigned long long>(cc), static_cast<unsigned long long>(bc),
                     static_cast<unsigned long long>(ct), static_cast<unsigned long long>(bt),
                     static_cast<unsigned long long>(cy), static_cast<unsigned long long>(by),
                     static_cast<unsigned long long>(cx), static_cast<unsigned long long>(bx),
                     static_cast<unsigned long long>(cv), static_cast<unsigned long long>(bv),
                     static_cast<unsigned long long>(g_ws_tfrag_hits.load()),
                     static_cast<unsigned long long>(g_ws_tie_hits.load()),
                     static_cast<unsigned long long>(g_ws_tietex_skips.load()));
    }
    if (g_check_mode) {
        const CheckTotals& c = g_ck;
        std::fprintf(stderr, "[mrpw check] %llu frames (%llu with another count of draw starts, %llu out of step): %llu draw starts compared (%llu drawn from the "
                             "assets, %llu run on their program), %llu qwords: %llu draws differ (%llu qwords); by program: tfrag A %llu/%llu, tfrag B %llu/%llu, tie A "
                             "%llu/%llu, tie B %llu/%llu, shrub A %llu/%llu, shrub B %llu/%llu (differ / compared)\n",
                     static_cast<unsigned long long>(c.frames), static_cast<unsigned long long>(c.frames_count_differ), static_cast<unsigned long long>(c.out_of_step),
                     static_cast<unsigned long long>(c.draws), static_cast<unsigned long long>(c.gpu), static_cast<unsigned long long>(c.run),
                     static_cast<unsigned long long>(c.qwords), static_cast<unsigned long long>(c.differ), static_cast<unsigned long long>(c.qwords_differ),
                     static_cast<unsigned long long>(c.differ_by_prog[0]), static_cast<unsigned long long>(c.by_prog[0]), static_cast<unsigned long long>(c.differ_by_prog[1]),
                     static_cast<unsigned long long>(c.by_prog[1]), static_cast<unsigned long long>(c.differ_by_prog[2]), static_cast<unsigned long long>(c.by_prog[2]),
                     static_cast<unsigned long long>(c.differ_by_prog[3]), static_cast<unsigned long long>(c.by_prog[3]), static_cast<unsigned long long>(c.differ_by_prog[4]),
                     static_cast<unsigned long long>(c.by_prog[4]), static_cast<unsigned long long>(c.differ_by_prog[5]), static_cast<unsigned long long>(c.by_prog[5]));
        std::fprintf(stderr, "[mrpw check] mobys: %llu/%llu (differ / compared)%s; particles %llu/%llu, set 8 %llu/%llu\n", static_cast<unsigned long long>(c.differ_by_prog[6]),
                     static_cast<unsigned long long>(c.by_prog[6]), g_fb_check ? " (RAC3_MRPM_FALLBACK_CHECK: the starts the replica ran in the moby ranges left to it)" : "",
                     static_cast<unsigned long long>(c.differ_by_prog[7]), static_cast<unsigned long long>(c.by_prog[7]), static_cast<unsigned long long>(c.differ_by_prog[8]),
                     static_cast<unsigned long long>(c.by_prog[8]));
    }
    if (g_fb_check && !g_check_mode) {
        const CheckTotals& c = g_ck;
        std::fprintf(stderr, "[mrpm fallback check] %llu frames (%llu with another count, %llu out of step): %llu moby starts the replica ran against the walker's, %llu "
                             "qwords, %llu differ (%llu qwords)\n",
                     static_cast<unsigned long long>(c.frames), static_cast<unsigned long long>(c.frames_count_differ), static_cast<unsigned long long>(c.out_of_step),
                     static_cast<unsigned long long>(c.draws), static_cast<unsigned long long>(c.qwords), static_cast<unsigned long long>(c.differ),
                     static_cast<unsigned long long>(c.qwords_differ));
    }
    if (g_mcs.frames != 0) {
        std::fprintf(stderr, "[mrpm] the moby ranges of %llu frames: %llu drawn here, left to the replica: %llu (switched off), %llu (the assets not loaded), %llu (a "
                             "class not in the assets, RAC3_MRPM_FALLBACK=replica); %llu frames with mobys of classes the assets lack (by class and frames:",
                     static_cast<unsigned long long>(g_mcs.frames), static_cast<unsigned long long>(g_mcs.dry), static_cast<unsigned long long>(g_mcs.wet_off),
                     static_cast<unsigned long long>(g_mcs.wet_assets), static_cast<unsigned long long>(g_mcs.wet_class), static_cast<unsigned long long>(g_mcs.lacking));
        int shown = 0;
        for (const auto& [id, nn] : g_mcs.wet_by_class)
            if (shown++ < 16) std::fprintf(stderr, " %d x%llu", id, static_cast<unsigned long long>(nn));
        std::fprintf(stderr, "); draw loop pieces of no moby the scene has: %llu\n", static_cast<unsigned long long>(g_mcs.pieces_no_moby));
    }
    if (g_late_ranges.load() != 0 || g_late_checked.load() != 0)
        std::fprintf(stderr, "[mrpw] capture slices (M31, mode %d): %llu ranges' bytes copied by the scene's workers (%.1f MB); checked %llu, %llu differ\n", slices_mode(),
                     static_cast<unsigned long long>(g_late_ranges.load()), static_cast<double>(g_late_bytes.load()) / 1048576.0,
                     static_cast<unsigned long long>(g_late_checked.load()), static_cast<unsigned long long>(g_late_differ.load()));
    std::lock_guard<std::mutex> lk(g_tot_m);
    const Totals& t = g_tot;
    if (t.frames == 0) return;
    std::fprintf(stderr, "[mrpw] scene: %llu frames built (%.2f ms a frame, the longest %.2f); draws by the assets: tfrag A %llu, tie A %llu, shrub A %llu; draw starts "
                         "left to their program: tfrag A %llu, tfrag B %llu, tie A %llu, tie B %llu, shrub A %llu, shrub B %llu; starts run (set-ups included): tfrag A %llu, "
                         "tfrag B %llu, tie A %llu, tie B %llu, shrub A %llu, shrub B %llu; %llu runs, %llu writes, %llu stream vertices a frame; unknown program %llu, other "
                         "primitives %llu\n",
                 static_cast<unsigned long long>(t.frames), t.ms / static_cast<double>(t.frames), t.ms_max, static_cast<unsigned long long>(t.draws[0]),
                 static_cast<unsigned long long>(t.draws[2]), static_cast<unsigned long long>(t.draws[4]), static_cast<unsigned long long>(t.unknown[0]),
                 static_cast<unsigned long long>(t.unknown[1]), static_cast<unsigned long long>(t.unknown[2]), static_cast<unsigned long long>(t.unknown[3]),
                 static_cast<unsigned long long>(t.unknown[4]), static_cast<unsigned long long>(t.unknown[5]), static_cast<unsigned long long>(t.programs_run[0]),
                 static_cast<unsigned long long>(t.programs_run[1]), static_cast<unsigned long long>(t.programs_run[2]), static_cast<unsigned long long>(t.programs_run[3]),
                 static_cast<unsigned long long>(t.programs_run[4]), static_cast<unsigned long long>(t.programs_run[5]), static_cast<unsigned long long>(t.runs / t.frames),
                 static_cast<unsigned long long>(t.writes / t.frames), static_cast<unsigned long long>(t.svert / t.frames), static_cast<unsigned long long>(t.unknown_program),
                 static_cast<unsigned long long>(t.other));
    std::fprintf(stderr, "[mrpw] scene: mobys: %llu draws by the assets, %llu draw starts left to their program (%llu the clipping's 0x00a / 0x008, %llu packets "
                         "the assets lack, %llu templates not made), %llu run for the state in the replica's pieces; %llu packets found in another class than their "
                         "moby's; %.1f dry stretches a frame; their walk %.2f ms a frame (%s)\n",
                 static_cast<unsigned long long>(t.draws[6]), static_cast<unsigned long long>(t.unknown[6]), static_cast<unsigned long long>(t.moby_clip),
                 static_cast<unsigned long long>(t.moby_lacking), static_cast<unsigned long long>(t.moby_tpl_bad), static_cast<unsigned long long>(t.moby_left),
                 static_cast<unsigned long long>(t.moby_other_class), static_cast<double>(t.moby_passes) / static_cast<double>(t.frames),
                 t.moby_ms / static_cast<double>(t.frames), std::getenv("RAC3_MRPM_PARALLEL") != nullptr && std::atoi(std::getenv("RAC3_MRPM_PARALLEL")) == 0 ? "after the world's" : "beside the world's");
    std::fprintf(stderr, "[mrpw] scene: effects (M6): notes (not empty): the sky %llu, the particles %llu, set 8's setup %llu; pieces captured %llu, %llu, %llu\n",
                 static_cast<unsigned long long>(g_fx_notes[0]), static_cast<unsigned long long>(g_fx_notes[1]), static_cast<unsigned long long>(g_fx_notes[2]),
                 static_cast<unsigned long long>(g_fx_pieces[0]), static_cast<unsigned long long>(g_fx_pieces[1]), static_cast<unsigned long long>(g_fx_pieces[2]));
    if (g_level_change_skips != 0)
        std::fprintf(stderr, "[mrpw] scene: level-change frames left to the replica (their packet kicked after the next level loaded): %llu\n",
                     static_cast<unsigned long long>(g_level_change_skips));
    std::fprintf(stderr, "[mrpw] scene: tfrag B starts after tfrag A draws given the state those draws leave (replayed on copies): %llu, %llu draws replayed "
                 "(the flags other than skip_state's: %llu)\n",
                 static_cast<unsigned long long>(g_tfa_flag_runs.load()), static_cast<unsigned long long>(g_tfa_replayed.load()),
                 static_cast<unsigned long long>(g_tfa_flag_changed.load()));
    if (g_fx_tot.frames != 0)
        std::fprintf(stderr, "[mrpw] scene: effects (M6): %llu frames' effects walked apart, %.3f ms a frame\n", static_cast<unsigned long long>(g_fx_tot.frames),
                     g_fx_tot.ms / static_cast<double>(g_fx_tot.frames));
    std::fprintf(stderr, "[mrpw] scene: effects (M6): ranges walked: the sky %llu, the particles %llu, set 8's setup %llu; starts: particles %llu, set 8 %llu; %llu "
                         "stream vertices (%llu sprites as two triangles), %llu lines / points, %llu of them drawn (RAC3_MRPW_LINES); the replica's DIRECT kicks left to this renderer %llu, a "
                         "TEX0's picture changed within a frame %llu\n",
                 static_cast<unsigned long long>(t.fx_passes[0]), static_cast<unsigned long long>(t.fx_passes[1]), static_cast<unsigned long long>(t.fx_passes[2]),
                 static_cast<unsigned long long>(t.programs_run[7]), static_cast<unsigned long long>(t.programs_run[8]), static_cast<unsigned long long>(t.fx_verts),
                 static_cast<unsigned long long>(t.fx_sprites), static_cast<unsigned long long>(t.fx_lines),
                 static_cast<unsigned long long>(t.fx_lines_drawn),
                 static_cast<unsigned long long>(gs::gs_global().dry_gif_kicks()), static_cast<unsigned long long>(gs::gs_global().dry_tex_changed()));
    static const char* const kRange[3] = {"the sky", "the particles", "set 8's setup"};
    static const char* const kPrim[3] = {"points", "lines", "line strips"};
    for (const auto& [k, n] : t.fx_line_kinds)
        std::fprintf(stderr, "[mrpw] scene: effects (M6): %s in %s: %llu (PRIM 0x%03x%s); the first on level %d, frame %llu: %.1f %.1f to %.1f %.1f, Z 0x%x, RGBA 0x%08x\n",
                     kPrim[std::min(k.second & 7u, 2u)], kRange[std::clamp(k.first, 0, 2)], static_cast<unsigned long long>(n.count), k.second & 0x7ff,
                     (k.second & kNoPrim) != 0 ? ", none written: not known to be points" : "", n.level,
                     static_cast<unsigned long long>(n.serial), n.first[0] / 16.0, n.first[1] / 16.0, n.first[2] / 16.0, n.first[3] / 16.0, n.first[4], n.first[5]);
    {
        std::lock_guard<std::mutex> lk(g_other_m);
        if (!g_other.empty()) {
            std::fprintf(stderr, "[mrpw] scene: mobys whose draws were found in another class (the moby's -> the asset's: draws):");
            for (const auto& [k, n] : g_other) std::fprintf(stderr, " %d -> %d: %llu;", k.first, k.second, static_cast<unsigned long long>(n));
            std::fprintf(stderr, "\n");
        }
    }
    mrpm::mrp_scene_report();
    mrpm::moby_assets_report();
}

}  // namespace rac3::mrpw
