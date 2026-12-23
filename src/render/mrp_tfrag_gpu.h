// The MRP world's terrain (tfrag) on the GPU: rac1-native-game's src/game/render/mrp_tfrag_gpu.h, ported (docs/renderer-port.md
// M4). Host code (`// orig: (none)`). tfrag A and B are Ratchet & Clank 1's programs word for word, so the plans and the compute
// program are rac1's.
//
// The tfrag A / B programs are not static per packet like the tie / shrub ones: per frame they transform the entry's records
// through the view, morph the finer LODs' vertices toward their parents by the view depth (`p' = (P1 + P2) f.x + p f.y`),
// substitute a parent's vertex info for a vertex past the band, fix up the lists, and send the strips with ADC near the guard band.
// The CPU reference (src/mrp/world_mrp.h tfrag_kick / tfrag_b_kick) runs them on a copy of VU1 memory. Here:
//
//  - Load once (a level): every entry's three images (far / mid / near: the VU1 memory its lists leave, derived from the world
//    asset, src/mrp/world_assets.h), and per image and start its *plan*: the program's steps (transform, morph, morph with
//    substitutions, fix-up: their lists, counts, bands; whether a step must run in order) and the emission's static walk (per sent
//    vertex its vertex info address, its strip position, whether its clip flags count for ADC; the strips' triangles, the texture
//    switches).
//  - Per frame the CPU sends only the pass's decisions: per visible entry its image / start (the LOD code), the view (VU1 5..8),
//    the pass's 14 constants (0x290..0x29d) and the entry's lit colours, as VU1 memory holds them (rac1 keeps them resident: later);
//    a compute shader runs the steps on a copy of the image in shared memory (the same float operations in the same order, the
//    EE's rounding toward zero) and writes the vertices the program kicks (XYZF2's words, STQ, RGBA: projection 1, the GS's frame)
//    and the strips' triangles (a triangle whose closing vertex has ADC: degenerate).
// RAC3: no host decisions (LOD > 0, widescreen) and no Vulkan yet (M7); the colours per draw.
#ifndef RAC3_RENDER_MRP_TFRAG_GPU_H
#define RAC3_RENDER_MRP_TFRAG_GPU_H

#include <formats/world_mrp.h>

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace rac3::mrpw {

// ---- the static part ----------------------------------------------------------------------------------------------------------

// One image's start, as the program runs it (tfrag_kick / tfrag_b_kick). Steps: 0 T (records `a`, `n` of them), 1 M (vertex infos `a`,
// parent indices `b`, `n`, band `band`), 2 MS (the same with substitutions), 3 F (list `a`, second indices `b`, `n`, the band whose w
// is the threshold). `serial`: a step whose iterations read what another iteration writes (run in order).
struct TfragStep {
    uint8_t kind = 0;
    bool serial = false;
    uint16_t a = 0, b = 0, n = 0, band = 0;
};
// One sent vertex (the emission's walk, tf_emit): its vertex info (image-relative qword), its position in its strip (0, 1, 2 = 2 or
// more), whether its clip flags count for ADC (not the first vertex after a strip change 1.3's quirk), its run.
struct TfragPlanVertex {
    uint16_t via = 0;
    uint8_t pos = 0;
    bool counts = false;
    uint16_t run = 0;
};
// The GS state changes along the emission: a texture switch (the 5 A+D qwords at image qword `at`), a strip's GIF tag (the constant
// 0x292: PRIM, the queue restarted), or a run of strips' triangles.
struct TfragEvent {
    uint8_t kind = 0;  // 0 texture, 1 strip tag, 2 run
    uint16_t at = 0;   // texture: its first qword; run: the run's index
};
struct TfragRun {
    uint32_t first_tri = 0, ntri = 0;
};
struct TfragPlan {
    bool ok = false;
    int form = 0;  // the emission (tf_emit): 0 the morphed records, 1 the same with the guard band, 2 the raw records, 3 the raw records with the guard band, 4 tfrag B
    std::vector<TfragStep> steps;
    std::vector<TfragPlanVertex> verts;
    std::vector<TfragEvent> events;
    std::vector<TfragRun> runs;
    uint32_t ntris = 0;
    uint32_t gpu_first = 0;  // (the GPU copy: its first word)
};
// The plans of an entry: per image (0 far, 1 mid, 2 near) per start (the code; 2 on the near image: tfrag B)
struct TfragEntryGpu {
    bool ok = false;
    uint32_t colour_n = 0;
    std::array<std::vector<uint8_t>, 3> image;  // the images (the asset's)
    std::array<uint32_t, 3> gpu_image{};        // (the GPU copy: first qword)
    std::array<uint16_t, 3> colour_addr{}, colour_count{};
    TfragPlan far6, mid8, mida, neare, near10, near14, nearb;
    const TfragPlan* plan(int lod, uint32_t code, bool b) const;
};
struct TfragLevel {
    bool ok = false;
    std::vector<TfragEntryGpu> entries;  // by the asset's tfrag index
    uint32_t plans = 0, serial_steps = 0, plan_fail = 0;
    // the GPU copies (built at the level load, uploaded once by the renderer)
    std::vector<std::array<uint32_t, 4>> images;
    std::vector<uint32_t> plan_words;
    uint64_t generation = 0;  // a new value at every build: the GPU copies are uploaded again when it changes
};
// orig: (none) at the level's load: `w` the level's MRP world asset (its images derived)
bool tfrag_level_build(TfragLevel& L, const World& w);

// ---- the frame ----------------------------------------------------------------------------------------------------------------

// One visible entry's draw (the walker's): its image / start, the frame's view, constants and colours.
struct TfragDraw {
    uint32_t entry = 0;
    uint8_t lod = 0;
    uint8_t code = 0;
    bool b = false;           // the clipping program (tfrag B, start 0x002)
    uint32_t view = 0;        // TfragFrame::views
    uint32_t consts = 0;      // TfragFrame::consts
    uint32_t colour = 0;      // TfragFrame::colours (colour_count words)
    uint32_t ad = 0, nad = 0;  // its texture prims' A+D qwords as VU1 memory holds them (TfragFrame::ad: 5 per texture, from the image's texture prims)
    uint32_t texaddr = 0;     // the image's texture prims' qword (header qword 4 w)
    bool vopq = false;        // (host, RAC3_PERF_OPAQUE) every colour it draws with has an alpha >= 0x80 (mrp_world_renderer.cpp alpha_state)
};
struct TfragFrame {
    std::vector<TfragDraw> draws;
    std::vector<std::array<float, 16>> views;            // the VU1 view (5..8: R0, R1, R2, T)
    std::vector<std::array<uint32_t, 4 * 14>> consts;    // VU1 0x290..0x29d
    std::vector<uint32_t> colours;                       // the draws' lit colours (RGBA8 per colour, from VU1 memory's V4_8 qwords)
    std::vector<std::array<uint32_t, 4>> ad;
    void clear() {
        draws.clear();
        views.clear();
        consts.clear();
        colours.clear();
        ad.clear();
    }
};

// What the GPU program needs of the frame's draws (the renderer lays them out: vertices, triangle slots, runs).
struct TfragGpuDraw {  // (std430, 16 words)
    uint32_t image, nq, plan, colour;
    uint32_t col_addr, col_count, view, consts;
    uint32_t vbase, ibase, rbase, flags;
    uint32_t wview;
    uint32_t pad[3];
};
// The compute program's output vertex (std430: 18 words): the position before the projection (P), XYZF2's words (as floats'
// bits), the kicked STQ, the GS's Q, RGBA, F, the run's words
struct TfragGpuVertex {
    float hp[4];
    uint32_t xyzf[4];
    float s, t, q, lodq;
    uint32_t rgba;
    float fog;
    uint32_t word, layer, st0, st1;
};
static_assert(sizeof(TfragGpuVertex) == 72);

// orig: (none) the CPU form of the GPU program (testing: the proof that the plan's semantics are the reference's): one draw's sent
// vertices - per vertex its position before the projection, the kicked STQ / RGBA / XYZF2 qwords
struct TfragCpuVertex {
    std::array<float, 4> hp{};
    std::array<uint32_t, 4> stq{}, rgba{}, xyzf{};
};
bool tfrag_exec_cpu(const TfragEntryGpu& e, const TfragPlan& p, int lod, const uint32_t* colours, const float view[16], const uint32_t consts[4 * 14],
                    std::vector<TfragCpuVertex>& out, std::vector<uint8_t>* adc = nullptr);
// orig: (none) the same draw by the reference (tfrag_kick / tfrag_b_kick) on VU1 memory - `vu_mem` (16 KB, the image at `base`: the
// walker's, as the frame's chain left it), or made from the same inputs when null - compared: the vertices differing (testing)
uint32_t tfrag_selfcheck(const TfragEntryGpu& e, const TfragPlan& p, int lod, uint32_t code, bool b, const uint32_t* colours, const float view[16],
                         const uint32_t consts[4 * 14], uint64_t& compared, const uint8_t* vu_mem = nullptr, uint32_t base = 0);

// ---- the GPU program ----------------------------------------------------------------------------------------------------------

struct TfragGpuFrame {
    std::vector<TfragGpuDraw> draws;
    std::vector<float> vu_views;   // per view the 16 floats of the VU1 view
    std::vector<uint32_t> consts;  // per constants set 56 words
    std::vector<uint32_t> colours;
    std::vector<uint32_t> runs;    // per run: 4 words (the renderer's)
    uint32_t nverts = 0, nidx = 0;
};
bool tfrag_gpu_init();
bool tfrag_gpu_ready();  // (the program compiled: no GL call, any thread)
void tfrag_gpu_level(const TfragLevel& L);
uint32_t tfrag_gpu_vbo();
uint32_t tfrag_gpu_ibo();
// (M23) the same buffers with Vulkan: the VkBuffers' handles (the vertices: a storage buffer; the triangles: an index buffer)
uint64_t tfrag_gpu_vk_vbo();
uint64_t tfrag_gpu_vk_ibo();
uint64_t tfrag_gpu_vk_indices();  // (how many indices the triangles' buffer holds; 0 without one)
void tfrag_gpu_dispatch(const TfragGpuFrame& f, uint32_t vertex_bytes);
// orig: (none) testing: the vertices / indices the last dispatch wrote, read back
void tfrag_gpu_readback(const TfragGpuFrame& f, uint32_t vertex_bytes, std::vector<uint8_t>& verts, std::vector<uint32_t>& idx);

// RAC3_MRPW_TFRAG_GPU=0: the tfrag draws on the CPU reference (their kicks as GS streams) instead.
bool tfrag_gpu_enabled();

}  // namespace rac3::mrpw

#endif
