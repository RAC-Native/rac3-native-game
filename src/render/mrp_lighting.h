// The modern lighting (rac1-native-game's src/game/render/mrp_lighting.{h,cpp} and its shader snippets, ported and adapted to
// RAC3; docs/lighting.md): the sun's cascaded shadow maps cast by the world (tfrag, tie, shrub, with their alpha cut-outs) and the
// mobys onto the world and the mobys, the world relit by the sun (the key light's baked term taken off where the sun is hidden), the
// game's point lights per pixel, the ambient occlusion and the sun's rays. Host code (`// orig: (none)`): none of it is the game's,
// and none of it changes the game's state: it reads the game's lights (render_view.h LightSnap, taken on the game's thread at the
// draw frame's end) and the frame this renderer draws, and writes nothing to EE memory.
//
// Off by default (Options > Graphics > Lighting: Original): then nothing here runs and the world renderer binds its original
// programs unchanged (the lit programs are separate variants: the original ones' source after the preprocessor is the same text).
//
// How it plugs into RAC3's renderer (src/render/mrp_world_renderer.cpp; rac1's ADR 0010 "lighting / shadow modules"):
//  - each vertex shader (tfrag, tie, shrub, mobys, the clipping programs' GS streams) ends with emit(): in the lit variant the vertex's
//    world point is taken back from the VU's screen point and its view depth (the VU's homogeneous w; a stream's from its Q, 1 / w) through
//    the frame's view (render_view.h: the camera's rotation and position, the tangents) - rac1's sh_clip, the world point from the
//    view's clip coordinates; in the shadow pass (uShPass 1) the same vertex into the cascade's light clip space;
//  - the fragment shader takes the sun's term off the vertex colour where the shadow maps hide the sun (rac1's sh_apply, SH_POINTS),
//    before the GS's texture function, and adds the point lights (sh_points);
//  - the shadow pass runs at the frame's first world place (mrp_world_draw_mark), before anything is drawn: every world and moby
//    draw of the frame's scene, depth only, into each cascade; on Vulkan the world and the mobys out of the view from the engine's
//    models in their place (sun_casters.h).
//
// What RAC3 lacks against rac1 (docs/lighting.md "RAC3"): no static cache (every caster drawn each frame), no automatic emitters, no lights on objects (of the level files,
// data/lights/levelNN.txt, the engine's rac::look: the lights placed by hand, the sun, its rays, the interiors, and with mrp_materials.h
// the materials and the glow), the mobys relit as the world is (their colours are the EE skinning's, lit already: rac1's SH_SPLIT needs
// its GPU skinning's two colours, not ported).
#ifndef RAC3_RENDER_MRP_LIGHTING_H
#define RAC3_RENDER_MRP_LIGHTING_H

#include <cstdint>

namespace rac::look {
class Look;
struct Surface;
struct Cascade;
}

namespace rac3::mrpw {

struct RenderView;
struct LightSnap;

// orig: (none) the settings this frame (enhance::graphics(); RAC3_LIGHTING .. testing overrides): the Lighting row (0 Original, 1..3
// Low .. High), the shadows' strength (percent), the mobys' shadow distance (0 Low .. 3 Maximum), the point lights' shadows, the
// secondary lights (0 Off, 1 the game's, 2 all), the ambient occlusion (0 Off, 1 SSAO, 2 SSAO 1/2), the sun's rays (0 Off .. 3 High)
struct LightingSettings {
    int lighting = 0, strength = 70, distance = 3, ao = 0, rays = 0, secondary = 0;
    int ao_intensity = 75;  // (M17) percent: the occlusion's weight in the picture (rac1's AO Intensity)
    int surface_detail = 0;  // the surfaces' materials (mrp_materials.h): 0 Off, 1 On
    int pixel_light = 0;     // Per-Pixel Lighting, the mobys' (mrp_moby_normals.h): 0 Off, 1 On
    bool dyn_shadows = false;
    bool sun = true;  // (M18) false: Lighting Original (the game's light, the sun off everywhere as in an interior)
};
LightingSettings lighting_settings();

// orig: (none) (the GL's thread, at the frame's first world place) the frame's lighting: the sun from the hero's light sets, the
// cascades fitted to the view, the point lights; true when this frame is lit (Lighting not Original, projection 0, the view and the
// lights known). The shadow maps are drawn after it (lighting_cascades / lighting_cascade_begin / lighting_casters_end)
bool lighting_frame_begin(const RenderView& v);
uint64_t lighting_debug_hash();  // (testing, M28b)
// orig: (none) the frame being drawn not lit (projection 1, no view)
void lighting_frame_off();
// orig: (none) whether the frame being drawn is lit (lighting_frame_begin's answer)
bool lighting_active();
// orig: (none) the cascades to draw this frame (0: no sun)
int lighting_cascades();
// orig: (none) cascade k's target bound (its layer, viewport, cleared depth, the casters' GL state) and its light view-projection
// (column-major); lighting_casters_end puts the GL state back for the replica (the framebuffer is bound again by host_bind)
void lighting_cascade_begin(int k, float light_vp[16]);
void lighting_casters_end();
// orig: (none) (Vulkan) cascade k as the engine's casters take it (sun_casters.h) and its map's format; false: there is none this frame
bool lighting_cascade_box(int k, rac::look::Cascade& out, uint32_t& format);
// orig: (none) the point lights' cube shadows: how many cubes to draw, cube i's face f's target and view-projection
int lighting_point_cubes();
// (true: the mobys alone cast into it)
bool lighting_cube_begin(int i, int face, float light_vp[16], float sphere[4]);
// orig: (none) how far (the moby's origin's view depth) the mobys cast into the sun's shadows (0: no limit; Shadow Distance)
float lighting_moby_distance();
float lighting_moby_distance_of(int setting);  // (Shadow Distance's row: LightingSettings::distance)

// The lit programs' uniforms (the snippets below)
struct LitLocs {
    int zab = -1, pass = -1, rot = -1, campos = -1, tan = -1, light = -1, moby_dist = -1, cube = -1;
    int on = -1, map = -1, casc = -1, cam = -1, sun = -1, param = -1, texel = -1, part = -1, sun_k = -1, key = -1, key_dir = -1, strength = -1, debug = -1;
    int pt_n = -1, pt_game = -1, pt_pos = -1, pt_col = -1, pt_map = -1, pt_near = -1;
};
// orig: (none) a linked lit program's locations, its samplers' units set (the program bound)
LitLocs lighting_locs(unsigned prog);
// orig: (none) the receivers' uniforms for this frame (the program bound): the shadows, the sun, the lights; the maps on their units
void lighting_bind_receiver(const LitLocs& l, const RenderView& v);
// orig: (none) the casters' uniforms (the program bound): the view, the light's view-projection; `cube` the point light's sphere
// (x, y, z, far) for a cube's face (its depth the distance), null for a cascade
void lighting_bind_caster(const LitLocs& l, const RenderView& v, const float* light_vp, const float* cube);
// orig: (none) (M23, Vulkan) the lit programs' uniform block (std140, tools/gen_vk_shaders_world.py: vk_shaders.h ubo::kLit_*, zeroed
// by the caller) as lighting_bind_receiver (`light_vp` null) or lighting_bind_caster sets the GL's; the maps' image views (VkImageView
// handles) for the lit programs' samplers
void lighting_vk_block(uint8_t* block, const RenderView& v, const float* light_vp, const float* cube);
void lighting_vk_maps(uint64_t* map, uint64_t* cube);
// orig: (none) the frame's depth: the GS Z of a view depth w (Z = A + B / w, shared by every program: their pictures meet in one Z
// buffer) from a moby record (mrp_world_scene.h kMobyRecHead's: the rows, the offset, the numerator), whose w is the view's; the
// lit programs take the depth of a GS stream's, shrub A's and tie A's vertices from their Z (their w is in their own scale)
void lighting_set_depth(const float* rec24);
// The scene camera already has the GS projection in world units.
void lighting_world_depth(double z, double inverse);
// orig: (none) the texture units the maps are bound to (the replica's are 0..7)
constexpr int kShadowUnit = 9, kCubeUnit = 10, kPostUnit = 11;

// The frame's 3D target as the post pass takes it: its framebuffer (a colour texture, a depth renderbuffer: the GS's Z as window depth
// 1 - Z s), its size in GS pixels (the replica's lw x lh) and the XYOFFSET its 3D was drawn with
struct PostTarget {
    unsigned fbo = 0;
    float lw = 0, lh = 0;
    float xyoff[2] = {0, 0};
    float zscale = 1.0f / 16777216.0f;
    float sx = 1.0f;  // (M14, the particles: the replica's horizontal scale of the target, gs_draw.h HostState::sx)
    int vk_page = -1;  // (M23, Vulkan: the render target's frame page, gs_draw_vk.h vk_rt_color / vk_rt_depth; fbo is it + 1)
};
// orig: (none) after the 3D (the world and the mobys drawn, before the effects and the 2D: at the frame's last moby place): the
// ambient occlusion and the sun's rays over it (nothing unless this frame is lit and they are on); the GL state the replica's again
// after it (host_bind)
void lighting_post_pass(const PostTarget& t, const RenderView& v);
// orig: (none) whether the post pass has anything to do this frame
bool lighting_post_wanted();
// orig: (none) (M41, Vulkan) the post pass's copy of the target's depth (its image, SHADER_READ_ONLY) when this Vulkan frame's post pass
// made it from page `vk_page`'s depth at `w` x `h` and nothing was drawn since (the post's own passes draw colour only); nullptr else.
// The ambient particles, right after the post pass, read it instead of a copy of their own (RAC3_PERF_DEPTH_SHARE=0: their own)
void* lighting_vk_post_depth(int vk_page, int w, int h);
void lighting_vk_post_depth_forget();  // (M41) no longer valid (each world place's start: the replica draws between places)

// (M14) what the ambient particles (mrp_particles.h) read of the lighting, with the lighting on or off (read only: nothing drawn):
// whether the camera or the hero is in one of the interiors of the level's light file; the zone's light (the hero's light sets' two
// lights' colours summed, blended by +0x3a: rac1's mrp_lighting_zone_light) and the direction toward the game's sun (game_sun's;
// weight 0: none); the frame's depth mapping and screen scales (lighting_set_depth's: Z = A + B / w, Fx, Fy; 0 not known)
bool lighting_interior_here(const RenderView& v);
// orig: (none) the light file of level `level` (data/lights/levelNN.txt, classes.txt and the mods' over them: the engine's rac::look),
// read when the level changes (the drawing thread); its serial, another at each reading; lighting_look_reload: read again at the next frame
const rac::look::Look& lighting_look(int32_t level);
uint32_t lighting_look_serial();
void lighting_look_reload();
// (the debug menu's) a surface's line written into the level's own light file (a moby's of an armor: classes.txt), in place of the line its
// texture had, and the files read again; false: not written
bool lighting_look_write(int32_t level, const rac::look::Surface& s);
void lighting_zone_light(const LightSnap& L, float rgb[3], float sun[3], float* sun_weight);
void lighting_depth_map(float zab[2], float focal[2]);

// orig: (none) the totals at the run's end
void lighting_report();
// orig: (none) (M43, testing, OpenGL) the last frame's post pass textures and shadow maps hashed, a line `[inter] <frame> ...` (the
// host calls it where a picture differs from a reference run's, RAC3_FBHASH_REF, and at RAC3_INTER_AT's frames)
void lighting_debug_hash(uint64_t frame);

}  // namespace rac3::mrpw

// The GLSL (spliced into the world renderer's lit programs, after their declarations: the vertex part before emit, the fragment
// part before main; the lit programs alone define MRP_LIT)
namespace rac3::mrpw {
extern const char* const kLitVs;
extern const char* const kLitFs;
}  // namespace rac3::mrpw

#endif
