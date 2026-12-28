// The MRP world's scene (rac1-native-game's src/game/render/mrp_world_scene.h, ported and adapted; docs/renderer-port.md M4, and
// M5: the moby passes' ranges the same way, their draws found in the moby assets, mrp_moby_renderer.h / mrp_scene.h):
// what the frame's world passes (tfrag 0x4adbc0, tie 0x4af6d0, shrub 0x4a2198) asked VU1 to draw, decoded from the VU1 chain
// they built - so the visibility, the LODs, the instances' rows, lit colours, fog and the LOD morphs are exactly the passes'
// decisions - without running the world's draw programs. Host code (`// orig: (none)`), outside src/game/.
//
// RAC3's frame (docs/rendering.md):
//  - the game's thread: the frame hooks (src/mrp/frame_hooks.h) note each world pass's range of the frame's packet
//    (scene_note_pass); the draw frame done, its ranges wait for the packet's kick (the next frame's 0x4c1d30). At the kick the
//    DMA's walk of the chain (runtime/kernel/ee_hw.cpp) hands the VIF1 stream and its pieces to scene_vif1_stream (ee_hw_observe.h):
//    the pieces of the world ranges are copied (the capture: the bytes the DMA reads) and marked dry for the GS replica
//    (gs_emu.h Gs::set_stream_dry: their VU1 side not run; a type-10 primitive, WorldMark, where each range starts: the place the
//    world is drawn in the replica's order, with the GS's registers then);
//  - the scene's worker: the capture walked on a private VU1 (runtime/vu: the same VIF unpacking), the set-up / constants starts
//    run on the ported programs; at a draw start the VU1 memory is matched against the level's world asset
//    (src/formats/world_mrp.h): tfrag A's draws for the GPU program (mrp_tfrag_gpu.h), shrub A's instances and tie A's
//    (RAC3's own program: src/mrp/tie_trace.h's model) as records of the asset's kick programs, what the draw leaves in VU1
//    memory / registers for the next starts applied by hand (the batch MRP's skip_state, src/mrp/*_mrp.cpp, shown by its draw
//    check); the clipping programs (tfrag B, shrub B, tie B), tie A's colour-replacing starts and any draw the asset does not
//    have run on the ported program on the private VU1, their kicks kept as GS streams. The GS register writes of the ranges'
//    DIRECT packets kept in order.
#ifndef RAC3_RENDER_MRP_WORLD_SCENE_H
#define RAC3_RENDER_MRP_WORLD_SCENE_H

#include <formats/moby_mrp.h>
#include <formats/mrp_textures.h>
#include <formats/world_mrp.h>
#include <mrp/mrp_batch.h>
#include <render/mrp_tfrag_gpu.h>
#include <native/world_draw.h>
#include <render/render_view.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace rac3 {
struct DmaSource;
struct DmaStream;  // (runtime/kernel/ee_hw_observe.h)
struct VUState;
}
namespace rac3::mrpm {
struct MrpFrame;
struct MobyTplX;
}

namespace rac3::mrpw {

// The world programs and the mobys' (M5), by the hash of their instructions.
// (M6) the particles' program and set 8 (rac1's program 7) too: run on the walker's VU1, their kicks drawn as GS streams.
enum class Program : int { None = -1, TfragA = 0, TfragB = 1, TieA = 2, TieB = 3, ShrubA = 4, ShrubB = 5, Moby = 6, Particles = 7, Set8 = 8 };
constexpr int kPrograms = 9;
const char* program_name(Program p);
// The capture's range of the mobys (CaptureRange::pass; frame_hooks.h's 0..2 the world's)
constexpr int kPassMobyRange = 3;
// (M6) the effects' ranges: the sky 0x405768 (the EE's GIF streams), the particles 0x45e810 (the particles' program and its GIF
// streams), set 8's setup 0x4051b8 (its program's upload and constants). Their DIRECT packets' primitives are this renderer's too
// (gs_emu.h DrySpan::gif): drawn from the walk's GS streams, their textures the GS replica's pictures at the kick (WorldMark::textures)
constexpr int kPassSkyRange = 4, kPassParticleRange = 5, kPassSet8Range = 6;
inline bool fx_range(int pass) { return pass >= kPassSkyRange && pass <= kPassSet8Range; }

// ---- the capture (the game's thread) ----

// (M31) a capture's bytes: grown without being zero-filled first (every byte appended is written by the copy that follows)
template <class T>
struct CaptureAlloc : std::allocator<T> {
    template <class U>
    struct rebind {
        using other = CaptureAlloc<U>;
    };
    CaptureAlloc() = default;
    template <class U>
    CaptureAlloc(const CaptureAlloc<U>&) noexcept {}
    template <class U>
    void construct(U* p) noexcept {
        ::new (static_cast<void*>(p)) U;
    }
    template <class U, class... A>
    void construct(U* p, A&&... a) {
        ::new (static_cast<void*>(p)) U(std::forward<A>(a)...);
    }
};
using CaptureBytes = std::vector<uint8_t, CaptureAlloc<uint8_t>>;

// One world pass's range of the frame's chain as the DMA sent it: its VIF stream (the tags' VIF codes and data, in order)
struct CaptureRange {
    int pass = 0;               // 0 tfrag, 1 tie, 2 shrub (frame_hooks.h's numbers)
    uint32_t first = 0, end = 0;  // the range's tags [first, end)
    uint32_t mark = 0;          // the WorldMark's id of its place in the replica's primitives
    CaptureBytes bytes;
    // (M31, RAC3_PERF_CAPTURE_SLICES) the bytes taken at the kick but not copied yet: slices of the transfers' streams (their buffers
    // held, ee_hw_observe.h's DmaStream), after `bytes` in order; copied into `bytes` by the scene's worker before its walk
    // (capture_bytes). `size`: the range's bytes with its slices (the pieces' offsets in `src` count from the range's first byte)
    struct Slice {
        std::shared_ptr<DmaStream> s;
        uint32_t o0 = 0, o1 = 0;
    };
    std::vector<Slice> slices;
    uint32_t size = 0;
    CaptureBytes check;  // (RAC3_PERF_CAPTURE_SLICES=2: the bytes copied at the kick too, compared with the slices' copy)
    // per piece of it: its first byte in `bytes`, and the EE address its data (from its 17th byte) was read from (a REF's; 0: not known)
    std::vector<std::pair<uint32_t, uint32_t>> src;
    // (the mobys' range, M5) per piece: drawn by this renderer (the replica runs it dry) or left to the replica; the mark of the dry
    // stretch it begins (0: none); the scene's moby whose chain it is (-1: none); (RAC3_MRPM_FALLBACK_CHECK) a start in it checked
    struct Piece {
        uint32_t mark = 0;
        int32_t moby = -1;
        bool dry = false, fbcheck = false;
    };
    std::vector<Piece> pieces;
};
struct CheckDraw {
    Program prog = Program::None;
    uint32_t start = 0;
    std::vector<std::vector<std::array<uint32_t, 4>>> kicks;
    bool run = false;  // (the scene's) run on the program: its kicks the walker's own
    uint32_t prim_first = 0, prim_end = 0;  // (the real's) the replica's primitives its kicks made
    std::string dbg;  // (the scene's, testing) the starts walked before it, for the report
    std::shared_ptr<const VUState> st;  // (testing, RAC3_MRPW_TFBDBG: tfrag B) the VU1's state at the start
    int64_t at = -1;    // (the real's, testing) the VIF code's offset in its stream and that stream's number (g_stream_serial)
    uint64_t stream = 0;
};
struct Capture {
    native::World native_world;
    uint64_t serial = 0;  // the capture's number (its marks: serial << 3 | pass, see mark_of)
    std::vector<CaptureRange> ranges;
    int level = -1;
    RenderView view;  // (M6) the game's view as the draw frame left it (render_view.h: projection 0)
    // the level's tie / shrub class data in EE memory as the class pointer tables give them (level 1's tables,
    // docs/formats/level-core.md: in the core's index order), each class's first address; for the draws the asset has twice (the
    // same packet in two classes, their textures apart)
    std::vector<uint32_t> tie_class_ee, shrub_class_ee;
    // (M5) the scene of the draw frame whose packet this is (mrp_scene.h: the mobys the draw loop drew, their classes); the moby
    // ranges drawn by this renderer (every moby's class in the assets) or left to the replica
    std::shared_ptr<const mrpm::MrpFrame> mobys;
    bool mobys_dry = false;
    uint32_t casters = 0;  // what casts into the sun's maps besides what it draws (sun_casters.h); 0: nothing
    std::vector<CheckDraw> real_bstates;  // (testing, RAC3_MRPW_TFBDBG) the real tfrag B starts' VU1 states, in order
    std::vector<CheckDraw> real;  // (RAC3_MRPW_SCENE_CHECK) the real passes' draw starts in the ranges, with their kicks
    // (RAC3_MRPW_SCENE_CHECK, for the report) the spans of the streams this capture took: stream number, [first, end) offsets, its range's pass
    struct CheckSpan {
        uint64_t stream;
        uint32_t first, end;
    };
    std::vector<CheckSpan> check_spans;
    // (M6) the effects' ranges (kPassSkyRange..): captured apart, as they come - the packet's last transfer (the particles, the 2D)
    // is sent after the next draw frame is done, when the world's capture is complete and its build under way - and walked apart
    // (WorldFrame::fx), on a VU1 of their own; filled on the game's thread until the frame is taken (scene_take) or the stream went
    // past them
    std::vector<CaptureRange> fx;
};
uint32_t mark_of(uint64_t serial, int pass);
uint32_t moby_mark_of(uint64_t serial, uint32_t k);  // (a moby range's dry stretch k)

// ---- the scene (the worker) ----

// A GS register write of the ranges (a DIRECT's A+D / PRIM / REGLIST, a template's A+D, a stream's), in order; a TEX0's level
// texture (`tex` in table `table`: 0 tfrag, 1 tie, 2 shrub; -1 not known)
struct SceneWrite {
    uint8_t reg = 0;
    uint64_t v = 0;
    int32_t tex = -1;
    uint8_t table = 0;
};
// What a run of triangles is made of: the GPU program's tfrag draw (TfragFrame), an instance draw of a shrub / tie template
// (SceneFrame::gdraws), a GS stream's triangles (SceneFrame::sverts, 3 a triangle); the writes up to `wend` applied before them
enum class RunKind : uint8_t { Tfrag = 0, Shrub = 1, Tie = 2, Stream = 3, Moby = 4 };
struct SceneRun {
    RunKind kind = RunKind::Stream;
    uint32_t wend = 0;
    uint32_t a = 0, b = 0, c = 0;  // tfrag: the draw, its first triangle, triangles; shrub / tie / moby: the draw, the template run; stream: first vertex, vertices
    uint32_t check = ~0u;          // (RAC3_MRPW_SCENE_CHECK) its draw start in SceneFrame::check
};
// A GPU template (shrub A's packet, tie A's draw): the asset's kick program as the GS reads its kicks, in runs (each its writes
// before it: a constant PRIM, or the draw's A+D value `slot`), its words in tpl_words(): per kicked vertex its sources (`kv`), the
// shrub's positions and UVs (as the set-up start converts them: ITOF0, ITOF12), the tie's list x y z; the corners of each run
struct GpuTpl {
    int kind = 0;  // 1 shrub, 2 tie, 3 moby
    bool ok = false;
    const ShrubPacket* shrub = nullptr;
    const TieDraw* tie = nullptr;
    struct W {
        uint8_t reg = 0;
        bool ad = false;
        uint32_t slot = 0;
        uint64_t v = 0;
    };
    struct Run {
        uint32_t first = 0, n = 0;  // (corner words in tpl_words())
    };
    std::vector<Run> runs;
    std::vector<std::vector<W>> writes;  // per run
    std::vector<W> tail_writes;          // after the last triangle
    uint32_t kv = 0, lw = 0, pos = 0, uv = 0, ext = 0;
    uint32_t nad = 0;                    // the draw's A+D values (shrub: 4 per texture prim; tie: per A+D qword it kicks)
    std::vector<int32_t> slot_tex;       // per A+D slot its level texture (shrub)
    std::vector<int32_t> prim_tex;       // (tie) per packet texture k (VU1 1 + 5 k) its level texture
    std::vector<uint16_t> ad_off;        // (tie) per A+D slot its buffer offset
    std::vector<std::pair<uint16_t, uint16_t>> rgbaq;  // (tie) per kicked vertex its RGBAQ qword in the buffer and its colour (skip_state)
    // (moby) the asset's packet, its class's texture table; the CPU's side of the kick program (mrp_world_scene.cpp: the check's kicks,
    // skip_state); ad_off and slot_tex above per A+D qword the kicks send (its buffer qword, the level texture of a TEX0)
    const mrp::Packet* moby = nullptr;
    uint8_t table = 0;
    std::shared_ptr<const mrpm::MobyTplX> mx;
    mrp::OwnedWords words;  // its words in tpl_words(), given back with it
};
mrp::GpuWords& tpl_words();
// the records: shrub rows (16), colours (24 RGBA8), F, ADC, 2 spare; tie rows (16), m, F, the Q found, the culling's bits, the
// colours (RGBA8), then (a draw whose list the game wrote anew) the list's x y z
constexpr uint32_t kShrubRec = 44;
constexpr uint32_t kTieRecHead = 20;
// the moby records (the batch MRP's, moby_draw_mrp.cpp): R0 R1 R2 T (16), the offset (x y z), the numerator, F, F with ADC, the Q
// found, the colours' offset, then per slot its ITOF0'd position (3), then per slot its colour (RGBA8), then with SceneFrame::moby_normals per slot its normal (mrp_moby_normals.h)
constexpr uint32_t kMobyRecHead = 24;
struct GpuDraw {
    const GpuTpl* tpl = nullptr;
    const ShrubPacket* shrub = nullptr;
    const TieDraw* tie = nullptr;
    uint32_t rec = 0, nrec = 0;   // its record's words (SceneFrame::recs)
    uint32_t inst = 0;            // (shrub) the instance in its packet's block
    uint32_t ad = 0, nad = 0;     // its A+D values (SceneFrame::ad)
    uint32_t tex0 = 0, ntex = 0;  // (tie) per A+D slot the level texture of a TEX0 (SceneFrame::draw_tex)
    bool dyn = false;             // (tie) its list from the record
};
// A GS stream vertex (a kick's XYZF2 with the STQ / RGBAQ before it, as the GS registers took them)
struct StreamVertex {
    uint32_t x = 0, y = 0, z = 0, f = 0;  // XYZF2 / XYZ2: X, Y (16.4), Z (24 / 32 bits), F
    float s = 0, t = 0, q = 1;            // ST, RGBAQ's Q
    uint32_t rgba = 0;
};
struct ScenePass {
    int pass = 0;
    uint32_t mark = 0;
    uint32_t run_first = 0, run_count = 0;
    uint32_t wfirst = 0;  // its first write
};
// (M6) the effects' lines and points of one kind (its range and PRIM): how many, and the first's frame, level and place (GS 12.4)
struct FxLines {
    uint64_t count = 0, serial = 0;
    int level = -1;
    std::array<uint32_t, 6> first{};  // X0 Y0 X1 Y1 Z RGBA
};
struct SceneFrame {
    uint64_t serial = 0;
    std::vector<ScenePass> passes;
    std::vector<SceneRun> runs;
    std::vector<SceneWrite> writes;
    std::vector<GpuDraw> gdraws;
    std::vector<uint32_t> recs;
    std::vector<std::array<uint32_t, 4>> ad;
    std::vector<int32_t> draw_tex;
    std::vector<StreamVertex> sverts;
    TfragFrame tfrag;
    // (RAC3_MRPW_TFRAG_VERIFY) per tfrag draw the CPU reference's vertices (tfrag_kick on the walker's VU1 memory): STQ, RGBA, XYZF2
    std::vector<std::array<std::array<uint32_t, 4>, 3>> tf_expect;
    std::vector<uint32_t> tf_expect_at;  // per draw its first
    uint64_t stream_other = 0;
    // the counts (the report)
    uint64_t draws[kPrograms] = {}, unknown[kPrograms] = {}, programs_run[kPrograms] = {}, setups = 0, unknown_program = 0, draw_starts = 0;
    uint64_t moby_left = 0;         // (the mobys' draw starts in the replica's pieces: run here for the state, drawn by the replica)
    uint64_t moby_other_class = 0;  // (a moby draw's packet found in another class than its moby's)
    uint64_t moby_clip = 0, moby_lacking = 0, moby_tpl_bad = 0;  // (the moby draw starts left to their program: why)
    uint64_t tex_unknown = 0;
    uint64_t fx_sprites = 0, fx_lines = 0;  // (M6) the effects' sprites (two triangles each) and lines / points (drawn with
    uint64_t fx_lines_drawn = 0;            // RAC3_MRPW_LINES=1 only: the lines, as two triangles)
    std::map<std::pair<int, uint32_t>, FxLines> fx_line_kinds;  // (by range, PRIM)
    double ms = 0;
    bool ok = false;
    bool moby_normals = false;  // (Per-Pixel Lighting) the moby records have their normals
    // (the check, RAC3_MRPW_SCENE_CHECK) per draw start in order: its program, start, and the kicks the CPU makes of it
    std::vector<CheckDraw> check;
    std::vector<CheckDraw> bstates;  // (testing, RAC3_MRPW_TFBDBG) each tfrag B start's VU1 state (set-ups included), in order
};

// ---- the frame (the host) ----

// orig: (none) the world drawn by this renderer: RAC3_RENDERER=mrp1 (the debug menu's Rendering tab switches it); batch: the
// batch MRP's (src/mrp/*_mrp.cpp, docs/mrp.md), the default
extern std::atomic<int> g_world_renderer;  // 0 the batch MRP, 1 this renderer
// orig: (none) (M5) the mobys drawn by this renderer too when it draws the world (RAC3_MRPM=0: the batch MRP's, as M4)
extern std::atomic<int> g_moby_renderer;
// orig: (none) installed (the host, after the frame hooks): the pass notes, the VIF1 stream observer. False: no assets.
bool scene_install();
bool scene_installed();
// orig: (none) the frame hooks' pass notes (the game's thread)
void scene_note_pass(int pass, uint32_t first, uint32_t end);
void scene_frame_drawn();
// orig: (none) the VIF1 stream observer (the game's thread, ee_hw_observe.h)
void scene_vif1_stream(const uint8_t* bytes, size_t n, const DmaSource* pieces, size_t npieces);

// orig: (none) the frame's scene, built on the scene's worker: taken with the frame (gs_display_take, the game's thread),
// waited for by the drawing (the GL's thread) when it meets the frame's first WorldMark
struct WorldPlan;  // (M28c: mrp_world_renderer.cpp's)
struct WorldAssets;
struct WorldFrame {
    std::shared_ptr<Capture> cap;
    // the level's assets `scene` and `fx` point into (each build's own), held until the frame is drawn and gone
    std::shared_ptr<const WorldAssets> assets, fx_assets;
    SceneFrame scene;
    std::atomic<bool> done{false};
    // (M6) the effects' scene (Capture::fx walked), merged into `scene` once both are built (ready())
    SceneFrame fx;
    std::atomic<bool> fx_done{true};
    bool fx_started = false;  // (the game's thread: its build started)
    std::atomic<bool> merged{false};
    // (M28c, RAC3_PERF_PLAN_THREAD) its batches and draw commands made by the scene's workers (mrp_world_renderer.h)
    std::shared_ptr<WorldPlan> plan;
    // (M56, RAC3_PERF_SCENE_TAIL) the places [plan_late_lo, plan_late_hi) (the tie places) planned by the scene's worker after the
    // scene is handed over (`late`, its job): their plans read only once done (plan_wait)
    size_t plan_late_lo = 0, plan_late_hi = 0;
    std::atomic<bool> plan_late_done{true};
    std::function<void()> late;
    void plan_wait() const;
    void wait() const;
    // orig: (none) both scenes built and the effects' merged into `scene` (the drawing's thread, or the check's: one at a time)
    void ready();
};
std::shared_ptr<WorldFrame> scene_take();
// orig: (none) the worker's builds waited for (the reports, the end)
void scene_sync();
// orig: (none) the summary to stderr (the host, at exit)
void scene_report();
// orig: (none) the level's assets (the world's, the mobys', their textures' files) read on a thread of their own as soon as the
// level is known (the game's thread, each frame: the LEVEL header's level 0x1685e8), not at its first frame drawn
void scene_preload_level();
// the textures read ahead (the world renderer takes them at its level's first frame: null, not read yet / another level): per table
// (0..2 the world's tfrag / tie / shrub, mrpm::kTableMoby the level's mobys', kTableArmor + k armor file k's) its textures
struct PreloadedTextures {
    int level = -1;
    std::vector<std::vector<formats::Texture>> tables;
    double ms = 0;
};
std::shared_ptr<PreloadedTextures> scene_preloaded_textures(int level);
// orig: (none) (mrp_world_renderer.cpp) the level's texture files read
std::shared_ptr<PreloadedTextures> read_level_textures(int level);

// the level's world asset with its index and templates (loaded at its first use, any thread; the last levels' kept, an older one while
// someone holds it: hold it for as long as a pointer into it is used); the directory (RAC3_MRPW_DIR)
std::shared_ptr<const WorldAssets> world_assets_for(int level);
std::string world_asset_dir();
const TfragLevel& world_assets_tfrag(const WorldAssets& a);

}  // namespace rac3::mrpw

#endif
