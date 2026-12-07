// src/profiler/host_profiler.h — the host's frame profiler (openly invented tooling, docs/decisions.md decision 3;
// not a port, after rac1-native-game's): where a host
// frame's time goes, stage by stage, on the CPU (the main thread's wall time) and on the GPU (timestamp queries around
// each stage, read back frames later: never a stall), the worker threads' busy time, the threads' CPU time, the process's
// memory and the GPU's memory. Its view is the debug menu's Profiler tab (src/_devtools/dev_profiler.cpp); RAC3_PROFILER_DUMP,
// RAC3_PROFILER_CSV and RAC3_PROFILER_TRACE (src/host/main.cpp's header) use it without the menu.
//
// Off (the tab closed, no overlay, no RAC3_PROFILER_*): every zone is one relaxed atomic load, nothing is queried.
// The zones and frame_mark are for the main (GL) thread, the zones also for the game thread (game_thread_attach: its own stack,
// its stages' times added to the frame's while the main thread waits for it); Job is for the worker threads.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace rac3::prof {

// The stages of a host frame, in the order they usually run. A zone inside another (an MRP drawer inside the GS replica's
// drawing) counts in its own stage only: each stage's time is its "self" time, so the stages add up to the frame.
// RAC3's host (src/host/main.cpp): the game's update on the game thread (src/host/frame_pipe.h) while the main thread draws
// the frame before; the DMA's VIF1 / VU1 / GS replica / MRP batch building on the sink's thread (src/host/gs_display.h);
// the frame drawn by the GS replica with the MRP's batches inside its order (src/mrp). The game's own passes have no
// sub-stages yet: the game code is generated (tools/codegen) and has no hook points for them (rac1's kGame* sub-stages
// come back when the game's update gets its zones).
enum Stage : int {
    kEvents,            // the window's events, the input, the debug menu's poll (the loop's top)
    kGameFrames,        // the game frames' host side: the debug menu's per-frame cheats, the testing hooks, the RAM dumps
    kGameCode,          // the game's own update: the EE code on its coroutine (ee_thread_run), the DMA sent to the sink
    kAudioStep,         // the IOP's mirror and the audio queue stepped
    kSinkDrain,         // the game's code waiting for the DMA sink's thread (a GS -> EE transfer, CSR, the frame's end)
    kFrameTake,         // the frame taken for the drawing (gs_display_take: the replica's primitives, the display)
    kGameThreadWait,    // the main thread waiting for the game thread's update (src/host/frame_pipe.h)
    kGameDrawWait,      // the game thread waiting for the main thread (a GL call it asked, gl_call)
    kSinkTakeWait,      // the main thread waiting for the sink's thread to reach the frame's end (gs_display_wait)
    kSceneWait,         // (M28b) the drawing waiting for the world's scene (its workers' build: mrp_world_renderer.cpp prepare)
    kDraw,              // the frame's drawing: the GS replica's primitives (the 2D, the HUD, what no MRP drawer draws) and the
                        // GPU's time of the MRP's batches (their CPU side in the stages below)
    kMrpTfrag,          // the MRP's terrain batches (src/mrp/tfrag_mrp.cpp): their draws' CPU side
    kMrpTie,            // the MRP's tie batches (tie_mrp.cpp)
    kMrpShrub,          // the MRP's shrub batches (shrub_mrp.cpp)
    kMrpMoby,           // the MRP's moby batches (moby_draw_mrp.cpp)
    // (M28a) the world renderer's GPU passes inside kDraw (src/render/mrp_world_renderer.cpp, both APIs): each a GPU stage of its
    // own, so the GPU's time of a frame is split by pass (what is left in kDraw: the GS replica's own primitives, the 2D, the HUD)
    kGpuShadows,        // the frame's lighting set-up at its first place: the shadow maps' casters (cascades, point cubes); (M34) what
                        // the four stages below (inside it) leave: the set-up, the targets' transitions
    kGpuShadowCasc0,    // (M34) the sun's near cascade's casters (its clear included)
    kGpuShadowCasc1,    // (M34) the middle cascade's
    kGpuShadowCasc2,    // (M34) the far cascade's
    kGpuShadowCubes,    // (M34) the point lights' cube faces' casters (Dynamic Shadows)
    kGpuOrigStore,      // (M42) Original's world (no lighting): the store pass keeping the frame's shrub / tie / moby vertices
    kGpuWorld,          // the world's places (tfrag, tie, shrub runs)
    kGpuMobys,          // the mobys' places
    kGpuEffects,        // the effects' places (the sky, the particles' program, set 8)
    kGpuPost,           // the lighting's post pass after the last moby place (AO, its blurs, the rays, the composite); (M34) what the
                        // stage below leaves: the copies, the rays, the composite
    kGpuPostAo,         // (M34) the post pass's ambient occlusion (its pyramid, the occlusion, its blurs)
    kGpuParticles,      // the ambient particles after it
    // (M41) finer GPU stages, inside the ones above: the uploads and copies only with RAC3_PROF_DETAIL=1 (two timestamps each; off,
    // their time stays in the stage around them); the split's idle always (the profiler's own account, nothing drawn differently)
    kGpuUpload,         // (M41, detail) a texture's upload inside the frame (vk::upload_image_2d: the rendering ended, two barriers)
    kGpuRepCopy,        // (M41, detail) the replica's copies of a target: a run sampling its own target, the screen's, the Z effect's
    kGpuRepDate,        // (M41, detail) the replica's DATE box copies in a render target (M33c)
    kGpuPostCopy,       // (M41, detail) the post pass's colour and depth copies
    kGpuPostRays,       // (M41, detail) the post pass's sun rays (mask, blur)
    kGpuAoPyr,          // (M41, detail) MXAO's pyramid (its level 1 and mips)
    kGpuAoBlur,         // (M41, detail) the occlusion's two blurs
    kGpuSplitGap,       // (M41) the GPU's idle between two parts of a frame (M36's split submit): from the part's last command done
                        // to the next part's first; not in the GPU's busy time (before M41 it was charged to the stage open)
    kSplitSubmit,       // (M56) the main thread handing a part of the frame to the GPU (M36's split: the submit, or OpenGL's flush)
    kDebugMenu,         // the debug menu (ImGui) and this profiler's own view
    kProfiler,          // the profiler's own work: the GPU's results read back, the threads and memory sampled
    kScreenshots,       // testing: screenshots
    kPacing,            // the 60 Hz pacing's wait (src/host/main.cpp Pacer)
    kPresent,           // the swap (the present: the v-sync's wait, the driver's queue full)
    kStageCount
};

struct StageInfo {
    const char* name;
    bool wait;      // the main thread waits there (for another thread, the display or the cap): not its own work
    bool gpu;       // timed on the GPU too
    uint32_t color; // ImGui's ABGR
    bool game = false;  // a part of the game code (kGameCode and its sub-stages): Summary::game_code is their sum
};
const StageInfo& stage_info(int s);

// The worker threads whose jobs are timed (their busy wall time and their CPU time, per frame).
// (kWorkerSink: the DMA sink's thread, its batches of VIF1 / GIF streams; kWorkerGame: the game thread's jobs, the update beside
// the drawing; kWorkerJobs: the job pool's workers, src/jobs, their times summed; (M28c) kWorkerScene: the world scene's worker,
// its builds (the mobys' walk beside it waited for, the batches planned); kWorkerMobyScene: the mobys' walk on its own thread;
// (M45) kWorkerReplicaPrep: the GS replica's primitives prepared for the drawing (gs_draw.cpp, RAC3_PERF_REPLICA_PREP), its threads summed)
enum Worker : int { kWorkerSink, kWorkerGame, kWorkerJobs, kWorkerScene, kWorkerMobyScene, kWorkerReplicaPrep, kWorkerCount };
const char* worker_name(int w);

namespace detail {
extern std::atomic<bool> g_on;
extern uint32_t g_zone_gen;  // (the frame's zones' generation: a zone left open across frames, the EE coroutine suspended in it, is not closed twice)
int zone_begin(Stage s);
void zone_end(int z);
void job_begin(int w, double* t0, double* c0);
void job_end(int w, double t0, double c0, int lane);
}  // namespace detail

// Whether the profiler records this frame.
inline bool on() { return detail::g_on.load(std::memory_order_relaxed); }

// A stage's zone on the main thread (RAII): CPU wall time, and a GPU timestamp pair when the stage has one.
struct Zone {
    int z;
    uint32_t gen;
    explicit Zone(Stage s) : z(on() ? detail::zone_begin(s) : -1), gen(detail::g_zone_gen) {}
    ~Zone() {
        if (z >= 0 && gen == detail::g_zone_gen) detail::zone_end(z);
    }
    Zone(const Zone&) = delete;
    Zone& operator=(const Zone&) = delete;
};
// A worker's job (RAII), on that worker's thread (`lane`: the job pool's worker, src/jobs; 0 for the others).
struct Job {
    int w, lane;
    double t0 = 0, c0 = 0;
    explicit Job(Worker k, int lane_ = 0) : w(on() ? static_cast<int>(k) : -1), lane(lane_) {
        if (w >= 0) detail::job_begin(w, &t0, &c0);
    }
    ~Job() {
        if (w >= 0) detail::job_end(w, t0, c0, lane);
    }
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;
};

// A zone opened and closed by hand (-1: none), where a scope does not fit.
inline int begin(Stage s) { return on() ? detail::zone_begin(s) : -1; }
inline void end(int z) {
    if (z >= 0) detail::zone_end(z);
}

#define RAC3_PROF_CAT2(a, b) a##b
#define RAC3_PROF_CAT(a, b) RAC3_PROF_CAT2(a, b)
#define RAC3_PROF_ZONE(stage) ::rac3::prof::Zone RAC3_PROF_CAT(rac3_prof_zone_, __LINE__)(::rac3::prof::stage)

// (M41) the frame's Vulkan / GL events counted, by the GPU stage open on the main thread when they happen (none: the frame's
// first segment); summed between two RAC3_PROFILER_DUMP summaries, printed per frame there. Main thread only, recorded frames only.
enum Counter : int { kCntBarrier, kCntRenderBegin, kCntCopy, kCntCopyKpx, kCntUpload, kCntUploadKB, kCntSplit, kCounterCount };
void count(Counter c, uint64_t n = 1);
// (M41) the frame's parts (M36's split submit): the GPU's idle between them, its own segment (before the part ends: true;
// after the next part began: false). Main thread only.
void split_gap(bool before);
// (M41) RAC3_PROF_DETAIL=1: the finer GPU stages (uploads, copies) timed
bool detail_on();

// The calling thread's name in the Threads list (the main thread, the workers, the audio's): once per thread, any time.
void thread_name(const char* name);
// The calling thread is the game thread (runtime/ee/game_thread.h): its zones recorded on a stack of their own. Its jobs run
// only between the main thread's frame_mark calls (the main thread waits for each before the next frame).
void game_thread_attach();

// The host frame's start (the main loop's top): the frame before ends there. Reads back the GPU's results of the frames
// before (when ready), samples the threads and the memory now and then, and decides whether this frame is recorded.
void frame_mark();
// The game frames this host frame runs (its first zone's context).
void frame_steps(int steps);

// The view asks for the profiler this frame (the Profiler tab drawn); `pinned`: the overlay kept on screen.
void request();
void set_pinned(bool on);
bool pinned();
// Recording held (the numbers kept as they are), or going on.
void set_frozen(bool on);
bool frozen();

// ---- What it measured ----

// One host frame, in milliseconds.
struct FrameRec {
    uint64_t index = 0;          // the host frame's number
    double period = 0;           // its start to the next one's
    double cpu[kStageCount] = {};// the main thread's self time per stage
    double cpu_other = 0;        // the main thread's time in no stage
    double gpu[kStageCount] = {};// the GPU's time per stage (self)
    double gpu_other = 0;        // the GPU's time in no GPU-timed stage: idle, or the few commands outside the stages
    double gpu_busy = 0;         // the GPU's time in the stages (with its idle waits inside them, see gpu_boundary)
    double gpu_span = 0;         // the GPU's first to last timestamp of the frame (its idle gaps included)
    bool gpu_ok = false;         // the GPU's results came back
    double main_cpu = 0;         // the main thread's CPU time (the system's account: its waits left out)
    double worker_busy[kWorkerCount] = {}, worker_cpu[kWorkerCount] = {};
    int steps = 0;               // the game frames it ran
};
// The frames recorded, the oldest first (up to history_capacity()).
int history_size();
int history_capacity();
const FrameRec& history_at(int i);  // 0 = the oldest kept

enum class Bound { None, Gpu, MainThread, SinkThread, GameThread, Cap };
struct Summary {
    int frames = 0;
    double fps = 0, period_avg = 0, period_min = 0, period_max = 0, period_p99 = 0, low1_fps = 0;  // low1: the worst 1 % of the frames' mean, as fps
    double cpu[kStageCount] = {}, cpu_max[kStageCount] = {}, cpu_other = 0;
    double gpu[kStageCount] = {}, gpu_max[kStageCount] = {}, gpu_other = 0;
    double gpu_busy = 0, gpu_span = 0;
    int gpu_frames = 0;
    double gpu_kernel = -1;  // the GPU's time a frame by the kernel's account (Linux DRM; -1: none): the check on gpu_busy
    double main_work = 0;   // the main thread's wall time minus its waits
    double waits = 0;       // the main thread's waits (the stages marked wait)
    double game_code = 0, host_work = 0;
    double main_cpu = 0;
    double worker_busy[kWorkerCount] = {}, worker_cpu[kWorkerCount] = {};
    double steps = 0;
    Bound bound = Bound::None;
    std::string bound_text;
};
// The last `frames` frames' statistics.
Summary summarize(int frames);

// The threads, sampled about twice a second while the profiler is on: CPU % of one core (100 = one core busy).
struct ThreadRow {
    uint64_t tid = 0;
    std::string name;  // ours ("main", "GS chain worker" ...) or the system's
    bool ours = false;
    double cpu_pct = 0;
};
struct Resources {
    double sampled_at = 0;            // (steady clock, s; 0 = not yet)
    std::vector<ThreadRow> threads;   // busiest first
    double process_cpu_pct = 0;       // of one core
    int cpus = 1;
    uint64_t rss = 0, rss_peak = 0, virt = 0;
    // the GPU: the kernel's account (Linux DRM) and the GL driver's (NVX / ATI meminfo), bytes
    bool drm = false;
    std::string drm_driver;
    uint64_t drm_vram = 0, drm_gtt = 0, dev_vram_total = 0, dev_vram_used = 0, dev_gtt_total = 0, dev_gtt_used = 0;
    double gpu_busy_pct = -1;         // the kernel's GPU time of this process over the last sample (-1: not given)
    bool nvx = false, ati = false;
    uint64_t nvx_total = 0, nvx_dedicated = 0, nvx_available = 0, nvx_evicted = 0;
    uint64_t ati_tex_free = 0, ati_vbo_free = 0, ati_rb_free = 0;
    std::string gl_renderer, gl_vendor;  // (the renderer's device and driver: OpenGL's strings, or Vulkan's - api)
    std::string api = "OpenGL";
    // (M23) Vulkan (VK_EXT_memory_budget): the device-local heaps' size, the driver's budget for this process and its use of them
    bool vk_budget = false;
    uint64_t vk_heap_size = 0, vk_heap_budget = 0, vk_heap_usage = 0;
};
const Resources& resources();

// The GL objects counted (a scan of the texture, buffer and renderbuffer names: main thread, a few ms), per owner.
struct GlOwnerRow {
    std::string owner;
    int textures = 0, buffers = 0, renderbuffers = 0;
    uint64_t tex_bytes = 0, buf_bytes = 0, rb_bytes = 0;
};
void gl_scan(std::vector<GlOwnerRow>* out);
// An allocation's owner for gl_scan (kind: kGlTexture / kGlBuffer / kGlRenderbuffer; any thread with the context: the main).
enum GlKind : int { kGlTexture, kGlBuffer, kGlRenderbuffer };
void gl_track(GlKind kind, unsigned name, const char* owner);
void gl_track_n(GlKind kind, int n, const unsigned* names, const char* owner);

// (M23, rac1's) The GPU side when the game draws with Vulkan (runtime/vk sets it when it starts, docs/vulkan.md); none: OpenGL's
// queries. Its timestamps go in the frame's command buffer (a slot's `per_slot` of them a frame, kept until read); gl_scan then
// counts the renderer's own allocations (images and buffers by use) instead of the GL objects.
struct GpuApi {
    const char* name;                                // ("Vulkan")
    bool (*alloc)(int slots, int per_slot);          // the timestamps' pool (false: none, no GPU timings)
    void (*slot_reset)(int slot);                    // the slot's timestamps made writable again (before its first write)
    void (*write)(int slot, int q);                  // a timestamp at this point of the GPU's stream
    bool (*read)(int slot, int n, uint64_t* ns);     // the slot's n timestamps (ns), false while the last is not there; never waits
    double (*now_ms)();                              // the GPU's clock now, ms (the trace's calibration; may be null)
    void (*resources)(Resources* r);                 // the device's names and memory figures
    void (*scan)(std::vector<GlOwnerRow>* out);      // the allocations, by use
};
void set_gpu_api(const GpuApi* api);


// ---- Exports ----
// The last `frames` frames as CSV (a row a frame, the stages' CPU and GPU ms). False when the file cannot be written.
bool export_csv(const char* path, int frames);
// A Chrome trace (chrome://tracing, ui.perfetto.dev) of the next `frames` frames: the main thread's zones, the GPU's,
// the workers' jobs; written when they are done (trace_status says where).
bool trace_start(const char* path, int frames);
bool trace_active();
std::string trace_status();

// The text summary of the last `frames` frames (RAC3_PROFILER_DUMP), with the threads and the memory.
void dump(std::FILE* f, int frames, bool with_gl_scan);
// At exit: a pending trace written, the CSV closed.
void shutdown();

}  // namespace rac3::prof
