// The host's drawing of the GS emulator's primitives (gs_emu.h) with OpenGL: the GS's texture
// functions, alpha test and blending on the game's frame (its display size) scaled to the window.
#ifndef RAC3_RUNTIME_GS_GS_DRAW_H
#define RAC3_RUNTIME_GS_GS_DRAW_H

#include <runtime/gs/gs_emu.h>

#include <map>
#include <set>
#include <vector>

namespace rac3::gs {

void draw_init();
// How the host's depth buffer relates to the GS's Z: window depth = a + b * Z (the host knows
// the game's projection). Without it (or for primitives without the Z test) there is no depth.
struct DepthMap {
    double a = 0.0, b = 0.0;
};
// Where the game's frame goes in the window (pixels from the bottom left) and how much it is
// narrowed about its centre (a host widescreen view: the frame's 2D - HUD, menus - kept 4:3).
// With `xscale_3d` != `xscale` (the game's projection widened to the window) the game's projected
// 3D (the primitives VU1 programs kick, or Z-tested at a depth inside the view: particles, glass)
// is drawn at `xscale_3d` instead, and the 2D covering the frame's whole width or height (fades,
// the menus' darkening) reaches the window's edges; the 2D is cut at the frame's edges.
struct Viewport {
    int x = 0, y = 0, w = 0, h = 0;
    float xscale = 1.0f, xscale_3d = 1.0f;
    // the frame's VU1 primitives are in the game's 4:3 projection though the view is widened (a frame drawn without the draw frame: the
    // flight between two planets, the vendor's and the pause menu's models): narrowed as the 2D
    bool vu_flat = false;
    // with vu_flat, the whole frame is that 3D (the flight): its other primitives (not the sprites) end at the 4:3 picture's sides too,
    // never carried to the view's. false (the vendor, the pause menu): the 2D's fills over the frame still reach the view's sides
    bool flat_frame = false;
    // (M8, Options > Graphics > HUD) a HUD wider than 4:3: its box's width over the 4:3 frame's (1: the frame, the original). The HUD
    // elements anchored to a side (Primitive::hud 1 / 2) are moved toward it by the frame's half width times (min(hud_widen, 1 /
    // xscale) - 1) before the narrowing, in whole window pixels, their scissor with them: to the box's edges
    float hud_widen = 1.0f;
    // (M7, Options > Graphics > Render Resolution) the frame-sized render targets' (the 3D's: FBW the screen's) GL pixels per GS
    // pixel, across and down; 1 (the default): one per GS pixel, as the GS
    float rt_kx = 1.0f, rt_ky = 1.0f;
    int screen_fbp = -1;  // the frame's own page (FRAME's FBP): the screen even when sampled
    // the display's format and width (DISPFB's PSM and FBW; -1 not known): a page drawn as CT16 / CT16S while the display is 24 or
    // 32 bits, or with another width than the display's, is never the screen: drawn into a target even when this frame does not
    // sample it
    int screen_psm = -1, screen_fbw = -1;
    // a page whose primitives are not drawn (-1: none): during the screen fade the render buffer, which is not
    // the buffer shown then (the fade darkens the display buffer, page 0, and clears the render buffer for the next frame)
    int skip_fbp = -1;
    // the frame's picture an IMAGE transfer put back (a type-7 primitive, Gs::set_screen_area) drawn by the host:
    // called with the screen's framebuffer bound, the scissor test off and every colour channel written; nullptr: not drawn
    void (*screen_picture)(const TexImage& img, const Viewport& vp) = nullptr;
    // the projected 3D cut at the frame's 4:3 edges as the 2D (the full-screen menu's mobys: a part of its 4:3 layout)
    bool cut_3d = false;
    // the frame pages from this one up (the z buffer's and the textures' memory: the menus' render targets) are never the
    // screen: drawn into a target even when this frame does not sample them (-1: only the sampled ones)
    int rt_min_fbp = -1;
    // a type-8 primitive (the host's 3D in the primitives' order: Gs::SkipRange::host_3d) drawn into a render target:
    // called with that target bound (`w` x `h` pixels, one per GS pixel, row 0 at its texture's row 0), its depth buffer attached
    // (cleared to the far end when `first`: the first of a run of type-8 primitives into it, after the GS's own drawing there),
    // the viewport the target's, the scissor test off; the GL state set again after it. nullptr, or a type-8 into the screen: not drawn
    void (*host_3d)(const Primitive& p, int w, int h, bool first) = nullptr;
    // the frame's 2D cut to the area a TV showed (the overscan crop, a host presentation choice): the 2D on the
    // screen (not the projected 3D, not a render target, not the 2D covering the frame's whole width or height: fades,
    // darkenings, the letterbox) is cut at these margins, in the game's frame pixels (left, right, top, bottom); 0: the full frame
    int crop[4] = {0, 0, 0, 0};
    // (the modern view; off for the faithful reference) the 2D slivers at the frame's edges not drawn: a textured 2D primitive
    // of which at most 4 frame pixels are inside the frame, the rest past its left, right or top edge (a HUD element parked
    // there as it hides: the Suck Cannon's gauge and the air meter keep their 3 leftmost columns at x 509..511 for 16 frames,
    // which a TV's overscan hid). Not the projected 3D, render targets, untextured fills (a wipe's pieces), the full-span 2D
    bool hide_edge_slivers = false;
    // (the modern view; off for the faithful reference) a font's glyph samples only the texels of its own cell: its bilinear
    // filtering, scaled up, no longer blends in the texels beyond it, the neighbouring glyphs (issue #76; see draw())
    bool sprite_clamp = false;
    // a type-10 primitive (the world renderer's place, gs_emu.h WorldMark) drawn by the host: called with the drawing's context
    // (host_bind sets the GL state for a GS state as the replica would); the GL state set again after it. nullptr: not drawn
    void (*world_3d)(const Primitive& p, const struct HostDrawCtx& c) = nullptr;
    // (testing: the MRP's dual check, g_mrp_dual) 1: the batches drawn, their twins (the kicks' primitives) not; 2: the twins, not
    // the batches; 4: the twins alone; 5: the batches alone; 0: all
    int twins = 0;
};
// (testing: the dual check) the render targets' pictures kept (`restore` false) or put back as kept (true): the second drawing of
// a frame starts from the targets the first started from
void rt_snapshot(bool restore);
// (testing: the dual check) the render targets' pictures (RGBA, rows from the target's row 0) by frame page, with their sizes
struct RtPicture {
    int w = 0, h = 0;
    std::vector<uint8_t> px;
};
void rt_read(std::map<uint32_t, RtPicture>& out);
// (M42) the same targets as rt_read takes: `pixels` false their sizes only (px empty); `only` >= 0 that page's alone (sizes and pixels)
void rt_read(std::map<uint32_t, RtPicture>& out, bool pixels, int only);
// The GS Z of the w x h area at (x, y) of the Z buffer at page `zbp`, as the host drew it (the GS's local -> host transfer of a Z
// format, gs_store.h): the depth buffer of the render target drawn last with that ZBUF, its window depth d mapped back to
// Z = (1 - d) / s (draw(): s 2^-32 / 2^-24 / 2^-16 by ZBUF's PSM), rows from row y, 0 outside the target; false when no target
// was drawn with that Z buffer. On the GL's thread.
bool rt_read_z(uint32_t zbp, int x, int y, int w, int h, std::vector<uint32_t>& z);
// (M36) the frame's drawing so far handed to the GPU without a wait (Vulkan: vk::submit_split, OpenGL: glFlush), so that the GPU works
// while the rest is recorded: a GS -> EE read (rt_read_z, the lens flare's) waits for the frame before's GPU work, which then starts
// earlier. Nothing drawn differently. Called where the drawers bind again: before a world renderer's place and after its lighting.
// Only while the game reads the GS back (a read in the last second: elsewhere each submit's GPU cost for nothing).
// RAC3_PERF_SPLIT_SUBMIT=0: never (one submit a frame); =2 (testing): every frame. On the GL's thread.
void gpu_split();
// (M42, RAC3_PERF_READ_EARLY) the host's GS -> EE Z read (the lens flare's, gs_display.cpp store_z_hook) served inside the frame's
// drawing as soon as nothing after the point drawn can change what it reads: `live` the waiting request's serial (0: none; cheap, every
// primitive), `block` its Z buffer's page (the request's own; asked once a request; 0xffffffff: a read of the render targets' sizes,
// rt_read's without pixels), `serve` runs it there (the drawing's state set
// again after it). Set by the host around the pipelined frame's drawing only (nullptr: none - the request served after the frame as
// before). On the GL's thread
struct ZReadEarly {
    uint64_t (*live)() = nullptr;
    uint32_t (*block)() = nullptr;
    void (*serve)(uint64_t serial) = nullptr;
};
void set_zread_early(const ZReadEarly* hooks);
// (M52, RAC3_PERF_ZREAD_COPY, Vulkan) the host's Z read of the frame drawn (the lens flare's): `live` the waiting request's serial (0
// none), `region` its Z buffer's page and area (false: not a Z read - the targets' sizes). Set by the host around the pipelined frame's
// drawing only (nullptr: none). zread_copy_point (the world renderer, where the frame's last Z writes end: before the lighting's post
// pass of its last moby place) copies that area of the depth there, the frame's commands so far handed to the GPU with a fence; the
// read at the frame's end (rt_read_z) takes it when nothing drawn after it wrote that depth (zread_copy_note_zwrite: the world
// renderer's batches writing depth). =0 never; =2 (testing): made and compared with the frame end's read, which the game is given.
// Counts at exit (zread_copy_report). On the GL's thread
struct ZReadCopy {
    uint64_t (*live)() = nullptr;
    bool (*region)(uint32_t& zbp, int& x, int& y, int& w, int& h) = nullptr;
};
void set_zread_copy(const ZReadCopy* hooks);
void zread_copy_point();
void zread_copy_note_zwrite();
void zread_copy_report();
// (testing) set by the MRP when its batches come with their kicks' primitives (Primitive::twin): the host draws the frame
// both ways and compares the pictures
extern bool g_mrp_dual;
// The primitives over the current frame, the game's fb_w x fb_h frame onto the viewport
// (`vp`, else the whole win_w x win_h); with `depth`, the Z-tested ones against the host's
// depth buffer (GEQUAL / GREATER as the host's LEQUAL / LESS, Z written unless ZMSK).
// only the primitives [from, to) of the list; those the MRP draws (Primitive::fx with Gs::fx_external()) never.
void gpulog_frame();  // testing (RAC3_GS_GPULOG)
void draw(const Gs& gs, int win_w, int win_h, float fb_w, float fb_h, const DepthMap* depth = nullptr, const Viewport* vp = nullptr, int prim_filter = 0,
          size_t from = 0, size_t to = SIZE_MAX);
// (host, the pipelined frame: src/host/gs_display.h) the same with a frame's primitives the replica handed over (Gs::take_primitives),
// drawn while the game's thread fills the replica again: `fx_external` the replica's Gs::fx_external() and `tex` its texture work
// (Gs::take_tex_stats, RAC3_FRAME_PROF) as they were when the list was taken; the replica (`gs`) only read for a primitive without
// its texture (none: every textured kick has its image)
void draw(const Gs& gs, const std::vector<Primitive>& prims, bool fx_external, const Gs::TexStats& tex, int win_w, int win_h, float fb_w, float fb_h,
          const DepthMap* depth = nullptr, const Viewport* vp = nullptr);

// (M44, testing, OpenGL: with RAC3_FBHASH_REF or RAC3_INTER_AT) the last frame drawn: the target its last world place drew into, as
// that place left it (before the 2D; copied on the GPU every frame), and the primitives after that place (their kind, state, vertices,
// texture ids, hashed every frame; their textures' texels) - a line `[flake] <frame> ...` (main.cpp calls it where a picture differs from a
// reference run's and at RAC3_INTER_AT's frames)
void flake_debug_hash(uint64_t frame);

// (host) The MRP's batches (Primitive type 9, gs_emu.h HostBatch). A drawer per HostBatch::kind: its program (batch_program:
// its vertex shader with the GS's fragment shader) and `draw`, called for each segment of a
// batch in the primitives' order with its group's GS state set as for the replica's own triangles of that state (the
// textures bound, the blend, the alpha test, the depth, the scissor and the viewport, the uniforms of the GS state on the
// program `program`, which is in use; the segments of a run of one state drawn together with the replica's triangles of that
// state, as the replica draws a run: the AFAIL split's Z pass for all of them, then the colour). It binds its own vertex array
// and buffers and draws the segment's triangles;
// it must leave the textures and the rest of the GL state as they are. Not supported (the MRP does not batch them): a
// state that reads the frame (DATE, the frame sampled as a texture); the 2D's full-span stretching (a narrowed frame).
struct BatchDrawer {
    unsigned program = 0;
    void (*draw)(const HostBatch& b, size_t seg, unsigned program) = nullptr;
};
void set_batch_drawer(uint32_t kind, const BatchDrawer& d);
// A program of `vs` (GLSL 4.30 or later) and the GS's fragment shader (the replica's, the same source): the vertex shader writes
// what the replica's does (out vec4 vColor: the colour, bytes / 255, 0x80 = 0.5, a flat triangle's (PRIM IIP 0) its last
// vertex's at all three; out vec3 vTex: s, t, q; out float vFog: the F byte; flat out vec4 vClamp: (1, 1, 0, 0), no clamp;
// vClamp not a constant the compiler could fold into the fragment shader, which must stay the replica's code) and gl_Position from the GS pixel position as the replica's vertex shader does
// (uniform vec2 uFb, int uRt, float uScaleX; invariant gl_Position, as the replica's), its window depth as the replica's from
// the vertex's GS Z (uniform int uDepthMode, vec4 uDepthAB): 0, 0.5 (no Z test); 1, the screen's a + b Z clamped to [0, 1]
// (uDepthAB: a's high and low float parts, b's); 2, a render target's 1 - Z s (s = uDepthAB.x, 2^-32 / 2^-24 / 2^-16), the
// float toward zero as the drawing's thread rounds. 0 when it does not link.
unsigned batch_program(const char* vs);

// (host, the world renderer: src/render/mrp_world_renderer.h) what a type-10 primitive's drawer is given: the drawing's frame
struct HostDrawCtx {
    Viewport v;
    float fb_w = 640, fb_h = 448;
    int screen_fbo = 0;
    const std::set<uint32_t>* sampled = nullptr;  // (the frame pages sampled as textures this frame: render targets)
    const DepthMap* depth = nullptr;
};
// The GL state of a GS state as the replica draws its own triangles of it (draw()): the target, its size and kind (the uniforms
// uFb, uRt, uScaleX of the replica's vertex shader), the window depth's mode (as a batch's: 0 none, 0.5; 1 the screen's a + b Z;
// 2 a render target's 1 - Z s, dab[0] s), the depth test, the AFAIL split (`split`: a Z pass with the colour masked, then the
// colour with no Z writes and LEQUAL) and RGB_ONLY's kept alpha, the GS's fog on (RAC3_GS_FOG).
struct HostState {
    bool to_rt = false, ztest = false, zwrite = false, split = false, rgb_only = false, fog = false;
    int ztst = 0, rt = 0, depth_mode = 0;
    uint32_t fbmsk = 0;
    float fbw = 0, fbh = 0, sx = 1.0f;
    float dab[4] = {0, 0, 0, 0};
    // (M23, Vulkan: host_bind leaves the GL state alone and names it here, gs_draw_vk.h vk_pipeline_state) the blend (on; VkBlendFactor of
    // the source and the destination colour, VkBlendOp; the constant alpha FIX for vkCmdSetBlendConstants), the colour write mask
    // (VkColorComponentFlags), the depth compare (VkCompareOp; the test on: ztest, the writes: zwrite)
    bool vk_blend = false;
    int vk_sf = 1, vk_df = 0, vk_op = 0;
    float vk_fix = 0.0f;
    uint32_t vk_mask = 0xf;
    int vk_cmp = 7;
};
// Binds the target and sets what the replica sets for a primitive of state `st` (framebuffer and viewport, scissor, colour mask,
// blending, the depth test and writes); false: the replica would not draw it (a page skipped)
bool host_bind(const HostDrawCtx& c, const DrawState& st, HostState& out);
// (M59) whether a fast path that Graphics Original alone takes is taken by the frame drawn now (its Graphics setting as vk_targets_original
// was given it, with either renderer), from its switch's value: 1 with Original, 0 never; testing: 2 with Original, on Vulkan by turns, a frame
// each (with RAC3_REDRAW the same frame drawn both ways and its images compared), 3 with Enhanced too
bool perf_original_on(int mode);
// (M59) what those paths did: the Z passes left out (RAC3_PERF_FAIL_ZPASS), the draws made with a program that discards (RAC3_PERF_FX_DROP)
struct FxCounts {
    uint64_t zpass = 0, drop = 0;
};
FxCounts& fx_counts();

uint32_t field(uint64_t v, int lo, int n);
uint32_t texture_for(const Gs& gs, uint64_t tex0, uint64_t texa, const TexImage* img);
void blend_state(const DrawState& st, bool to_rt = false);

}  // namespace rac3::gs

#endif
