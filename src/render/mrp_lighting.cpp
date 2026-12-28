// The modern lighting (mrp_lighting.h; rac1-native-game's src/game/render/mrp_lighting.cpp, ported and adapted). Host code.
#include <render/mrp_lighting.h>

#include <enhance/graphics.h>
#include <render/render_view.h>
#include <runtime/gs/gs_draw_vk.h>
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>
#include <profiler/host_profiler.h>

#include <rac/look/cascades.h>
#include <rac/look/look.h>
#include <runtime/ee/ps2_fpu.h>
#include <runtime/kernel/mods.h>

#include <glad/glad.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace rac3::mrpw {

namespace {

constexpr GLenum kGlCubeMapArray = 0x9009;  // (GL 4.0's GL_TEXTURE_CUBE_MAP_ARRAY: the loader here is 3.3's)

// ---- small vector / matrix helpers (column-major 4x4, GL's) ----------------------------------------------------------------------
struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 norm(V3 a) {
    const float l = len(a);
    return l > 1e-12f ? a * (1.0f / l) : V3{0, 0, 1};
}
struct M4 {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float& at(int r, int c) { return m[c * 4 + r]; }
    float at(int r, int c) const { return m[c * 4 + r]; }
};
M4 mul(const M4& a, const M4& b) {
    M4 o;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.at(r, k) * b.at(k, c);
            o.at(r, c) = s;
        }
    return o;
}
V3 xform(const M4& a, V3 p) {
    return {a.at(0, 0) * p.x + a.at(0, 1) * p.y + a.at(0, 2) * p.z + a.at(0, 3), a.at(1, 0) * p.x + a.at(1, 1) * p.y + a.at(1, 2) * p.z + a.at(1, 3),
            a.at(2, 0) * p.x + a.at(2, 1) * p.y + a.at(2, 2) * p.z + a.at(2, 3)};
}
// glm::lookAt (right-handed)
M4 look_at(V3 eye, V3 center, V3 up) {
    const V3 f = norm(center - eye), s = norm(cross(f, up)), u = cross(s, f);
    M4 o;
    o.at(0, 0) = s.x, o.at(0, 1) = s.y, o.at(0, 2) = s.z;
    o.at(1, 0) = u.x, o.at(1, 1) = u.y, o.at(1, 2) = u.z;
    o.at(2, 0) = -f.x, o.at(2, 1) = -f.y, o.at(2, 2) = -f.z;
    o.at(0, 3) = -dot(s, eye), o.at(1, 3) = -dot(u, eye), o.at(2, 3) = dot(f, eye);
    return o;
}
// glm::ortho (GL's clip z -1..1)
M4 ortho(float l, float r, float b, float t, float n, float f) {
    M4 o;
    o.at(0, 0) = 2.0f / (r - l), o.at(1, 1) = 2.0f / (t - b), o.at(2, 2) = -2.0f / (f - n);
    o.at(0, 3) = -(r + l) / (r - l), o.at(1, 3) = -(t + b) / (t - b), o.at(2, 3) = -(f + n) / (f - n);
    return o;
}
// glm::perspective (a cube face's: 90 degrees, square)
M4 perspective90(float n, float f) {
    M4 o;
    for (float& x : o.m) x = 0;
    o.at(0, 0) = 1.0f, o.at(1, 1) = 1.0f, o.at(2, 2) = -(f + n) / (f - n), o.at(3, 2) = -1.0f, o.at(2, 3) = -2.0f * f * n / (f - n);
    return o;
}
M4 translate(V3 t) {
    M4 o;
    o.at(0, 3) = t.x, o.at(1, 3) = t.y, o.at(2, 3) = t.z;
    return o;
}

int env_int(const char* n, int def) {
    const char* e = std::getenv(n);
    return e != nullptr ? std::atoi(e) : def;
}

// ---- the state (the GL's thread) -------------------------------------------------------------------------------------------------
constexpr int kCascades = 3;
constexpr float kBack = 400.0f;      // (rac1's) how far toward the sun past a cascade's slice the casters are drawn
constexpr float kPtNear = 0.05f;     // the point lights' cubes' near plane
constexpr int kPtRes = 512;          // their faces
constexpr int kPtShadows = 4;        // their count
constexpr int kMaxPts = 32;          // the point lights per pixel (the shaders' count)
constexpr float kZoneRadius = 10.0f;  // (Secondary Lights All: the level's zone lights' reach, ours: the game's data has none)
constexpr float kZoneGain = 1.0f;
struct Cascade {
    M4 vp, tex;
    float texel = 1, part = 1;
    int res = 0;
    V3 middle;                 // the box's, in the sun's frame
    float side = 1, back = 0;  // half its width; how far toward the sun from its middle it reaches
};
struct State {
    bool active = false;  // this frame lit
    LightingSettings set;
    int res = 0;          // the cascades' layer size
    GLuint map = 0, fbo = 0;
    GLuint cube = 0, cube_fbo = 0;
    float splits[kCascades] = {18.0f, 60.0f, 220.0f};  // (rac1's: the view's slices, units)
    Cascade casc[kCascades];
    V3 sun{0, 0, 1}, key_dir{0, 0, 1};
    float key[4] = {0, 0, 0, -1};
    float sun_k = 0;     // the sun's weight (faded)
    V3 cam;
    int ncasc = 0;
    // the game's point lights per pixel (position, radius; colour, the cube's layer + its weight or -1)
    int npts = 0, ngame = 0;
    bool cube_mobys_only[kPtShadows] = {};
    float pt_pos[kMaxPts][4] = {}, pt_col[kMaxPts][4] = {};
    int ncubes = 0;
    float cube_sphere[kPtShadows][4] = {};
    int32_t level = -1;
    // the sun's smoothing (rac1's: 1 degree a frame, the weight 1 / 30 a frame)
    V3 cur{0, 0, 1};
    float curw = 0;
    float curkey[4] = {0, 0, 0, -1};
    V3 curkey_dir{0, 0, 1};
    uint64_t frames = 0, lit_frames = 0, sun_frames = 0, pt_frames = 0, cube_frames = 0;
    float interior_k = 0;  // 0 outdoors .. 1 inside an interior (faded over kInteriorFade frames)
    uint64_t interior_frames = 0, slot_frames = 0;  // (the frames inside an interior; the frames with a dynamic light's slot in use)
    bool logged = false;
};
State g;

// (M23) the Vulkan form's maps: the cascades' D32 array and the cubes' D32 cube array, a 2D view per layer (the casters' targets);
// views of maps made again (a Lighting change) freed once the frames that used them are done
struct VkMaps {
    vk::GpuImage map, cube;
    std::vector<VkImageView> map_layers, cube_layers;
    std::vector<std::pair<uint64_t, VkImageView>> dead;
    bool pushed = false;  // a caster target of ours on vk_context's stack
} g_vk;
VkImageView vk_layer_view(const vk::GpuImage& img, uint32_t layer) {
    VkImageViewCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ci.image = img.image;
    ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ci.format = img.format;
    ci.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, layer, 1};
    VkImageView v = VK_NULL_HANDLE;
    vkCreateImageView(vk::device(), &ci, nullptr, &v);
    return v;
}
void vk_drop_views(std::vector<VkImageView>& views) {
    for (VkImageView v : views) g_vk.dead.emplace_back(vk::frame_number(), v);
    views.clear();
}
void vk_reap_views(bool all) {
    for (auto it = g_vk.dead.begin(); it != g_vk.dead.end();)
        if (all || it->first + vk::kFramesInFlight + 1 < vk::frame_number()) {
            vkDestroyImageView(vk::device(), it->second, nullptr);
            it = g_vk.dead.erase(it);
        } else {
            ++it;
        }
}
void vk_post_shutdown();
void vk_lighting_shutdown() {
    vk_drop_views(g_vk.map_layers);
    vk_drop_views(g_vk.cube_layers);
    vk_reap_views(true);
    vk::destroy_image_now(g_vk.map);
    vk::destroy_image_now(g_vk.cube);
    g_vk = VkMaps{};
    vk_post_shutdown();
}
void vk_lighting_hook() {
    static bool done = false;
    if (!done) done = true, vk::register_shutdown_callback(vk_lighting_shutdown);
}

// ---- the sun (rac1's set_sun / game_sun) -----------------------------------------------------------------------------------------
struct SetSun {
    V3 dir{0, 0, 1};
    float weight = 0;
    bool ok = false;
    float key[4] = {0, 0, 0, 0};
};
// one light set's sun: of its two directional lights the brightest coming from above (z >= 0.2 of the direction toward it: the set's
// direction negated, the light's travel), with its share of the set's brightest (a dim light, faint shadows); none when both come
// from below or the horizon
SetSun set_sun(const LightSnap& L, uint32_t set) {
    SetSun r;
    if (set > 15) return r;
    const float* s = L.sets[set];
    float lum[2], best = 0;
    V3 dir[2];
    for (int l = 0; l < 2; ++l) {
        const float* c = s + 8 * l;
        lum[l] = std::max({c[0], c[1], c[2], 0.0f});
        dir[l] = V3{-c[4], -c[5], -c[6]};
        best = std::max(best, lum[l]);
    }
    int pick = -1;
    for (int l = 0; l < 2; ++l) {
        const float n = len(dir[l]);
        if (!(n > 1e-3f) || dir[l].z < 0.2f * n || !(lum[l] > 0.0f)) continue;
        if (pick < 0 || lum[l] > lum[pick]) pick = l;
    }
    if (pick < 0 || !(best > 0.0f)) return r;
    r.dir = norm(dir[pick]);
    r.weight = lum[pick] / best;
    r.ok = true;
    const float* c = s + 8 * pick;
    r.key[0] = std::max(c[0], 0.0f), r.key[1] = std::max(c[1], 0.0f), r.key[2] = std::max(c[2], 0.0f), r.key[3] = std::clamp(c[3], 0.0f, 1.0f);
    return r;
}
// the game's key light this frame: the hero's light sets (+0x38 / +0x39 blended by +0x3a / 256); set 0's direction and key light
// whenever set 0 has a sun (rac1's #3: a room's own set does not turn the shadows), the weight the hero's sets'
V3 game_sun(const LightSnap& L, float* weight, float key[4]) {
    *weight = 1.0f;
    key[0] = key[1] = key[2] = key[3] = 0;
    uint32_t a = 0, b = 0;
    float w = 0;
    if (L.hero) {
        a = L.hero_a, b = L.hero_b, w = static_cast<float>(L.hero_w) / 256.0f;
        if (a > 15) a = 0;
        if (b > 15) b = a;
        if (a == 15) a = b = 0;
    }
    if (std::getenv("RAC3_SUN_TRACE") != nullptr) {
        static uint32_t last = 0xffffffffu;
        static int32_t last_level = -2;
        const uint32_t k = a | (b << 8) | (L.hero_w << 16);
        if (k != last || L.level != last_level) {
            last = k;
            last_level = L.level;
            std::printf("[sun] level %d hero %d at %.1f %.1f %.1f: sets %u / %u blend %u\n", L.level, L.hero ? 1 : 0, L.hero_pos[0], L.hero_pos[1], L.hero_pos[2], a, b,
                        L.hero_w);
            for (int i = 0; i < 16; ++i) {
                const float* v = L.sets[i];
                bool any = false;
                for (int j = 0; j < 16; ++j) any = any || v[j] != 0.0f;
                if (any)
                    std::printf("[sun]  set %2d: c1 %.2f %.2f %.2f k1 %.2f d1 %.3f %.3f %.3f | c2 %.2f %.2f %.2f k2 %.2f d2 %.3f %.3f %.3f\n", i, v[0], v[1], v[2], v[3],
                                v[4], v[5], v[6], v[8], v[9], v[10], v[11], v[12], v[13], v[14]);
            }
            for (int i = 0; i < 8; ++i)
                if (L.points[i][4] != 0.0f || L.points[i][5] != 0.0f)
                    std::printf("[sun]  point %d: colour %.2f %.2f %.2f %.2f at %.1f %.1f %.1f r %.1f\n", i, L.points[i][0], L.points[i][1], L.points[i][2],
                                L.points[i][3], L.points[i][4], L.points[i][5], L.points[i][6], L.points[i][7]);
            std::printf("[sun]  flare %d at %.1f %.1f %.1f\n", L.flare, L.flare_pos[0], L.flare_pos[1], L.flare_pos[2]);
            std::printf("[sun]  %d zone lights\n", L.nzone);
            for (int i = 0; i < L.nzone && i < 12; ++i)
                std::printf("[sun]  zone %d: at %.1f %.1f %.1f r %.2f colour %.3f %.3f %.3f %.3f\n", i, L.zone[i][0], L.zone[i][1], L.zone[i][2], L.zone[i][3],
                            L.zone[i][4], L.zone[i][5], L.zone[i][6], L.zone[i][7]);
        }
    }
    const SetSun s0 = set_sun(L, 0), sa = set_sun(L, a), sb = set_sun(L, b);
    if (s0.ok) {
        const float wa = sa.ok ? sa.weight : 0.0f, wb = sb.ok ? sb.weight : 0.0f;
        *weight = wa + (wb - wa) * w;
        std::memcpy(key, s0.key, sizeof s0.key);
        return s0.dir;
    }
    if (sa.ok && sb.ok) {
        *weight = sa.weight + (sb.weight - sa.weight) * w;
        for (int i = 0; i < 4; ++i) key[i] = sa.key[i] + (sb.key[i] - sa.key[i]) * w;
        return norm(sa.dir + (sb.dir - sa.dir) * w);
    }
    if (sa.ok || sb.ok) {
        const SetSun& s1 = sa.ok ? sa : sb;
        *weight = s1.weight * (sa.ok ? 1.0f - w : w);
        std::memcpy(key, s1.key, sizeof s1.key);
        return s1.dir;
    }
    *weight = 0;
    return norm(V3{0.4f, -0.85f, 0.35f});
}

// ---- the level's light file (rac1's, read by the engine's rac::look; docs/lighting.md "The level's light file") ---------------------
// data/lights/levelNN.txt (RAC3_LIGHTS_DIR for another folder) and the mods' look/levelNN.txt over it, read when the level changes:
// lights placed by hand, the level's own sun, its sun rays, and its interiors. A hall, a ship's hold or an underwater station is lit
// by its zone's key light coming from above (RAC3's light sets give no other kind), so the sun's shadow of the roof covers the floor
// and the relighting takes the key light off every wall: there the sun is off and the picture is the original's lighting (the point
// lights and the occlusion on top). Nothing in the game's data says "indoors" (survey: docs/lighting.md), so they are our choice made
// by looking at each level: a box around the camera, or the places where the hero is lit with one of the level's light sets (moby
// +0x38). Our numbers only: nothing from the disc. Read whether or not the lighting is on (the particles ask for the interiors).
rac::look::Look g_look;
int32_t g_look_level = -1;
uint32_t g_look_serial = 0;
std::atomic<bool> g_look_again{false};  // (the debug menu's: read again)
std::string look_dir() {
    const char* dir = std::getenv("RAC3_LIGHTS_DIR");
    return std::string(dir != nullptr ? dir : "data/lights") + "/";
}
void look_ensure(int32_t level) {
    if (g_look_again.exchange(false)) g_look_level = -1;
    if (level == g_look_level) return;
    g_look_level = level;
    ++g_look_serial;
    char name[32];
    std::snprintf(name, sizeof name, "level%02d.txt", level);
    const std::string base = look_dir();
    std::vector<rac::look::File> files{{"the game's", base + name}}, classes{{"the game's", base + "classes.txt"}};
    for (auto& [mod, path] : mods_layers("look", name)) files.push_back({mod, path});
    for (auto& [mod, path] : mods_layers("look", "classes.txt")) classes.push_back({mod, path});
    {
        const ps2fpu::NearestScope nearest;  // (the numbers read as written, whatever the thread's rounding)
        g_look.read(std::move(files), std::move(classes));
        // (classes.txt: every level's lines, here the armors' textures - "moby" class 1 + the armor's file, mrp_materials.cpp table_of -,
        // the same files on every level)
        std::vector<int> armors(61);
        for (int i = 0; i < 61; ++i) armors[static_cast<size_t>(i)] = 1 + i;
        g_look.apply_classes(armors);
    }
    for (const std::string& n : g_look.notes) std::printf("[lights] %s\n", n.c_str());
    g_look.notes.clear();
    for (const rac::look::Look::Layer& l : g_look.level_layers())
        if (l.exists)
            std::printf("[lights] level %d: %s (%s)\n", level, l.file.name.c_str(), l.file.path.c_str());
    if (!g_look.surfaces.empty()) std::printf("[lights] level %d: %zu surfaces with a material or a glow\n", level, g_look.surfaces.size());
    const size_t no = g_look.emits.size() + g_look.particles.size() + g_look.noauto.size();
    if (no > 0) std::printf("[lights] level %d: %zu lines RAC3 does not draw yet (lights on objects, particles)\n", level, no);
}
constexpr float kInteriorFade = 18.0f;  // (rac1's: about 0.3 s)
bool interior_here(const RenderView& v) {
    if (const char* e = std::getenv("RAC3_INTERIORS"); e != nullptr && std::atoi(e) == 0) return false;  // (testing: none)
    const LightSnap& L = v.light;
    look_ensure(L.level);
    for (const rac::look::Interior& b : g_look.interiors) {
        bool in = true;
        for (int k = 0; k < 3; ++k) in = in && v.cam[k] >= b.lo[k] && v.cam[k] <= b.hi[k];
        if (in) return true;
    }
    for (const int n : g_look.interior_sets)
        if (L.hero && n == L.hero_a) return true;
    return false;
}

// the camera's frame: the view (x right, y down, z forward) to the world (render_view.h: the rotation's columns are the axes)
V3 view_to_world(const RenderView& v, V3 p) {
    return V3{v.cam[0] + v.rot[0][0] * p.x + v.rot[0][1] * p.y + v.rot[0][2] * p.z, v.cam[1] + v.rot[1][0] * p.x + v.rot[1][1] * p.y + v.rot[1][2] * p.z,
              v.cam[2] + v.rot[2][0] * p.x + v.rot[2][1] * p.y + v.rot[2][2] * p.z};
}

int cascade_res(int k) { return g.set.lighting >= 3 && k > 0 ? g.res / 2 : g.res; }

bool ensure_maps(int res) {
    if (vk::is_active()) {  // (M23)
        vk_lighting_hook();
        vk_reap_views(false);
        if (g_vk.map.image != VK_NULL_HANDLE && g.res == res) return true;
        vk_drop_views(g_vk.map_layers);
        vk::destroy_image(g_vk.map);
        vk::create_image(static_cast<uint32_t>(res), static_cast<uint32_t>(res), VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                         VK_IMAGE_ASPECT_DEPTH_BIT, g_vk.map, kCascades, 0, VK_IMAGE_VIEW_TYPE_2D_ARRAY, 1);
        for (int k = 0; k < kCascades; ++k) g_vk.map_layers.push_back(vk_layer_view(g_vk.map, static_cast<uint32_t>(k)));
        g.res = res;
        return true;
    }
    if (g.map != 0 && g.res == res) return true;
    if (g.map != 0) glDeleteTextures(1, &g.map);
    if (g.fbo == 0) glGenFramebuffers(1, &g.fbo);
    glGenTextures(1, &g.map);
    glActiveTexture(GL_TEXTURE0 + kShadowUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, g.map);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT32F, res, res, kCascades, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glActiveTexture(GL_TEXTURE0);
    g.res = res;
    return true;
}

bool ensure_cubes() {
    if (vk::is_active()) {  // (M23)
        if (g_vk.cube.image != VK_NULL_HANDLE) return true;
        vk::create_image(kPtRes, kPtRes, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, g_vk.cube,
                         6 * kPtShadows, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT, VK_IMAGE_VIEW_TYPE_CUBE_ARRAY, 1);
        for (int k = 0; k < 6 * kPtShadows; ++k) g_vk.cube_layers.push_back(vk_layer_view(g_vk.cube, static_cast<uint32_t>(k)));
        return true;
    }
    if (g.cube != 0) return true;
    glGenFramebuffers(1, &g.cube_fbo);
    glGenTextures(1, &g.cube);
    glActiveTexture(GL_TEXTURE0 + kCubeUnit);
    glBindTexture(kGlCubeMapArray, g.cube);
    glTexImage3D(kGlCubeMapArray, 0, GL_DEPTH_COMPONENT32F, kPtRes, kPtRes, 6 * kPtShadows, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(kGlCubeMapArray, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(kGlCubeMapArray, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(kGlCubeMapArray, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(kGlCubeMapArray, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(kGlCubeMapArray, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(kGlCubeMapArray, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

// rac1's fit_cascades without the static cache: per slice of the view its bounding sphere, an orthographic box around it in the
// sun's frame, its centre snapped to the texels (no shimmer), reaching kBack toward the sun past the slice
void fit_cascades(const RenderView& v) {
    const V3 up = std::fabs(g.sun.z) > 0.95f ? V3{1, 0, 0} : V3{0, 0, 1};
    float near_d = 0.1f;
    const M4 lv0 = look_at(V3{}, g.sun * -1.0f, up);
    for (int k = 0; k < kCascades; ++k) {
        const float far_d = g.splits[k];
        V3 pts[8], c{};
        int n = 0;
        for (float d : {near_d, far_d})
            for (int sy = -1; sy <= 1; sy += 2)
                for (int sx = -1; sx <= 1; sx += 2) {
                    pts[n] = view_to_world(v, V3{sx * d * v.tx, sy * d * v.ty, d});
                    c = c + pts[n++];
                }
        c = c * (1.0f / 8.0f);
        float r = 0;
        for (const V3& p : pts) r = std::max(r, len(p - c));
        const float R = std::ceil(r * 1.05f);
        const int cres = cascade_res(k);
        const float texel = 2.0f * R / static_cast<float>(cres);
        V3 lc = xform(lv0, c);
        lc.x = std::floor(lc.x / texel) * texel;
        lc.y = std::floor(lc.y / texel) * texel;
        const float back = R + kBack + len(c - g.cam);
        const M4 lv = mul(translate(lc * -1.0f), lv0);
        Cascade& C = g.casc[k];
        C.vp = mul(ortho(-R, R, -R, R, -back, R), lv);
        M4 bias;
        bias.at(0, 0) = bias.at(1, 1) = bias.at(2, 2) = 0.5f;
        bias.at(0, 3) = bias.at(1, 3) = bias.at(2, 3) = 0.5f;
        C.tex = mul(bias, C.vp);
        C.part = static_cast<float>(cres) / static_cast<float>(g.res);
        C.res = cres;
        C.middle = lc, C.side = R, C.back = back;
        C.texel = texel;
        near_d = far_d * 0.9f;
    }
}

// the point lights per pixel this frame (Secondary Lights): the game's dynamic ones (its 8 slots: one in use when its position is not
// 0, as the moby draw loop takes them; the colour, the radius at +0x1c). The game lights the world's and the mobys' vertices with them
// (0x4aec50, 0x4a3d80, the draw loop): they are already in the vertex colours, so the shader takes their per-pixel term only where
// their cube shadow hides them (rac1 holds the world's colours instead, mrp_lighting_points_freeze: RAC3's come lit through the chain
// each frame). rac1's "All" (its automatic emitters, the lights placed by hand): here the level's zone lights (M13: their place and
// colour the game's, their reach ours - the game's data has 0 -, added; their cubes cast by the mobys alone, rac1's rule). With
// Dynamic Shadows the nearest kPtShadows within the middle cascade's reach cast cube shadows, the game's cast by the world and the mobys
void points_update(const RenderView& v) {
    g.npts = 0;
    g.ngame = 0;
    g.ncubes = 0;
    if (g.set.secondary == 0) return;
    const LightSnap& L = v.light;
    struct Cand {
        float pos[4], col[4];
        float dist;
        bool game;
    };
    Cand c[8 + 128 + 256];
    int n = 0;
    for (int i = 0; i < 8; ++i) {
        const float* p = L.points[i];
        uint32_t u0 = 0, u1 = 0;
        std::memcpy(&u0, &p[4], 4);
        std::memcpy(&u1, &p[5], 4);
        if (u0 == 0 && u1 == 0) continue;
        const float r = p[7];
        if (!(r > 0.0f) || !(r < 1e5f) || !(p[0] + p[1] + p[2] > 0.0f)) continue;
        Cand& k = c[n++];
        for (int j = 0; j < 3; ++j) k.pos[j] = p[4 + j], k.col[j] = std::max(p[j], 0.0f);
        k.pos[3] = r;
        k.col[3] = 1.0f;
        k.dist = len(V3{p[4], p[5], p[6]} - g.cam) - r;
        k.game = true;
    }
    const int ngame = n;
    if (g.set.secondary == 2) {  // All: the level's zone lights (their place and colour the game's; the radius ours, theirs is 0)
        static const float zr = [] {
            const char* e = std::getenv("RAC3_ZONE_RADIUS");
            const float f = e != nullptr ? static_cast<float>(std::atof(e)) : kZoneRadius;
            return f > 0.1f && f < 200.0f ? f : kZoneRadius;
        }();
        for (int i = 0; i < L.nzone && n < 8 + 128; ++i) {
            const float* z = L.zone[i];
            if (!(z[4] + z[5] + z[6] > 0.01f)) continue;
            Cand& k = c[n++];
            for (int j = 0; j < 3; ++j) k.pos[j] = z[j], k.col[j] = z[4 + j];
            k.pos[3] = zr;
            k.col[3] = kZoneGain;
            k.dist = len(V3{z[0], z[1], z[2]} - g.cam) - zr;
            k.game = false;
        }
        for (size_t i = 0; i < g_look.lights.size() && n < 8 + 128 + 256; ++i) {  // (and those placed by hand, the level's light file's)
            const rac::look::Light& l = g_look.lights[i];
            if (!l.on || !(l.radius > 0.0f)) continue;
            Cand& k = c[n++];
            float gain = l.intensity;
            if (l.flicker > 0.0f) {  // (a flame's: rac1's two slow waves and a fast one, per light, on the game's frames)
                const double t = static_cast<double>(L.frame) / 60.0, ph = static_cast<double>(i) * 1.7;
                const double w = 0.5 * std::sin(t * 7.3 + ph) + 0.3 * std::sin(t * 13.1 + ph * 2.0) + 0.2 * std::sin(t * 29.7 + ph * 3.0);
                gain *= 1.0f - l.flicker * 0.35f * static_cast<float>(1.0 + w);
            }
            for (int j = 0; j < 3; ++j) k.pos[j] = l.pos[j], k.col[j] = l.col[j];
            k.pos[3] = l.radius;
            k.col[3] = gain;
            k.dist = len(V3{l.pos[0], l.pos[1], l.pos[2]} - g.cam) - l.radius;
            k.game = false;
        }
    }
    std::sort(c + ngame, c + n, [](const Cand& a, const Cand& b) { return a.dist < b.dist; });
    n = std::min(n, kMaxPts);
    for (int i = 0; i < n; ++i) {
        for (int k = 0; k < 4; ++k) g.pt_pos[i][k] = c[i].pos[k];
        for (int k = 0; k < 3; ++k) g.pt_col[i][k] = c[i].col[k] * c[i].col[3];
        g.pt_col[i][3] = -1.0f;
    }
    g.npts = n;
    g.ngame = ngame;
    if (n > 0) ++g.pt_frames;
    if (!g.set.dyn_shadows) return;
    int order[kMaxPts];
    for (int i = 0; i < n; ++i) order[i] = i;
    std::sort(order, order + n, [&](int a, int b) { return c[a].dist < c[b].dist; });
    for (int oi = 0; oi < n && g.ncubes < kPtShadows; ++oi) {
        const int i = order[oi];
        if (c[i].dist > g.splits[1]) break;
        g.pt_col[i][3] = static_cast<float>(g.ncubes) + 0.95f;  // (the cube's layer, its weight: whole)
        for (int k = 0; k < 4; ++k) g.cube_sphere[g.ncubes][k] = g.pt_pos[i][k];
        g.cube_mobys_only[g.ncubes] = !c[i].game;
        ++g.ncubes;
    }
    if (g.ncubes > 0) ++g.cube_frames;
}

}  // namespace

LightingSettings lighting_settings() {
    // (M18) the rows as they act now: none with Graphics Original (enhance::graphics_enhancements, rac1's graphics_enhanced gate);
    // the testing variables over them as before
    const enhance::Enhancements gr = enhance::graphics_enhancements();
    LightingSettings s;
    s.lighting = std::clamp(env_int("RAC3_LIGHTING", gr.lighting), 0, 3);
    s.sun = env_int("RAC3_LIGHTING_SUN", gr.lighting != 0 && !gr.sun ? 0 : 1) != 0;  // (Lighting Original: 0)
    s.strength = std::clamp(env_int("RAC3_SHADOW_STRENGTH", gr.shadow_strength), 0, 100);
    s.distance = std::clamp(env_int("RAC3_SHADOW_DISTANCE", gr.shadow_distance), 0, 3);
    s.dyn_shadows = s.sun && env_int("RAC3_POINT_SHADOWS", gr.dynamic_shadows ? 1 : 0) != 0;
    s.secondary = std::clamp(env_int("RAC3_SECONDARY_LIGHTS", gr.secondary_lights), 0, 2);  // (All: as Game's, no other lights yet)
    s.ao = std::clamp(env_int("RAC3_AO", gr.ao), 0, enhance::kAoModes - 1);
    s.ao_intensity = std::clamp(env_int("RAC3_AO_INTENSITY", gr.ao_intensity), 0, 200);
    s.surface_detail = env_int("RAC3_SURFACE_DETAIL", gr.surface_detail ? 1 : 0) != 0 ? 1 : 0;
    s.pixel_light = s.lighting != 0 && env_int("RAC3_PIXEL_LIGHT", gr.pixel_light ? 1 : 0) != 0 ? 1 : 0;
    s.rays = s.sun ? std::clamp(env_int("RAC3_SUN_RAYS", gr.sun_rays), 0, 3) : 0;
    return s;
}

bool lighting_frame_begin(const RenderView& v) {
    g.active = false;
    ++g.frames;
    g.set = lighting_settings();
    if (g.set.lighting == 0 || !v.ok || !v.light.ok) return false;
    g.active = true;
    ++g.lit_frames;
    g.cam = V3{v.cam[0], v.cam[1], v.cam[2]};
    ensure_maps(g.set.lighting == 1 ? 1024 : 2048 * (g.set.lighting == 3 ? 2 : 1));
    // the zone's sun, turned toward a new zone's at most 1 degree a frame, its weight faded 1 / 30 a frame (rac1's)
    float tw = 0, tkey[4];
    const V3 target = game_sun(v.light, &tw, tkey);
    const V3 tkey_dir = target;  // (the direction the game lit with: what a shadow takes the key light's term off along)
    V3 sun_target = target;
    look_ensure(v.light.level);
    if (g_look.sun.on && tw > 0.0f) {  // (the level's own sun, rac1's: its direction alone, where the game has one)
        const float az = g_look.sun.az * 3.14159265f / 180.0f, el = g_look.sun.el * 3.14159265f / 180.0f;
        sun_target = V3{std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el)};
    }
    if (const char* e = std::getenv("RAC3_SUN_DIR")) {  // (testing: the sun turned, a weight of 1 where the game has none)
        float x = 0, y = 0, z = 0;
        if (std::sscanf(e, "%f,%f,%f", &x, &y, &z) == 3 && x * x + y * y + z * z > 1e-6f) {
            if (!(tw > 0.0f)) tw = 1.0f, tkey[0] = tkey[1] = tkey[2] = 0, tkey[3] = -1;
            sun_target = norm(V3{x, y, z});
        }
    }
    const float want_in = !g.set.sun || interior_here(v) ? 1.0f : 0.0f;  // (M18 Lighting Original: an interior everywhere)
    const bool new_level = v.light.level != g.level;
    g.interior_k = new_level ? want_in : g.interior_k + std::clamp(want_in - g.interior_k, -1.0f / kInteriorFade, 1.0f / kInteriorFade);
    if (g.interior_k > 0.5f) ++g.interior_frames;
    for (int i = 0; i < 8; ++i) {  // (the census: a dynamic light's slot in use, whatever its radius)
        uint32_t u0 = 0, u1 = 0;
        std::memcpy(&u0, &v.light.points[i][4], 4);
        std::memcpy(&u1, &v.light.points[i][5], 4);
        if (u0 != 0 || u1 != 0) {
            if (g.slot_frames < 12 && std::getenv("RAC3_SUN_TRACE") != nullptr)
                std::printf("[sun] dynamic light %d: colour %.3f %.3f %.3f %.3f at %.2f %.2f %.2f r %.3f\n", i, v.light.points[i][0], v.light.points[i][1],
                            v.light.points[i][2], v.light.points[i][3], v.light.points[i][4], v.light.points[i][5], v.light.points[i][6], v.light.points[i][7]);
            ++g.slot_frames;
            break;
        }
    }
    if (new_level) {
        g.level = v.light.level;
        g.cur = sun_target;
        g.curw = tw;
        std::memcpy(g.curkey, tkey, sizeof tkey);
        g.curkey_dir = tkey_dir;
    } else {
        for (int i = 0; i < 4; ++i) g.curkey[i] += (tkey[i] - g.curkey[i]) * 0.1f;
        const V3 kd = g.curkey_dir + (tkey_dir - g.curkey_dir) * 0.1f;
        if (dot(kd, kd) > 1e-6f) g.curkey_dir = norm(kd);
        g.curw += std::clamp(tw - g.curw, -1.0f / 30.0f, 1.0f / 30.0f);
        if (g.curw <= 0.02f) {
            g.cur = sun_target;
        } else {
            const float c = std::clamp(dot(g.cur, sun_target), -1.0f, 1.0f), ang = std::acos(c), step = 1.0f * 3.14159265f / 180.0f;
            if (ang <= step) g.cur = sun_target;
            else g.cur = norm(g.cur * (std::sin(ang - step) / std::sin(ang)) + sun_target * (std::sin(step) / std::sin(ang)));
        }
    }
    g.sun = g.cur;
    g.sun_k = g.curw * (1.0f - g.interior_k);  // (an interior: faded out apart from the zone's own fade, rac1's)
    std::memcpy(g.key, g.curkey, sizeof g.key);
    g.key_dir = g.curkey_dir;
    g.ncasc = g.sun_k > 0.01f ? kCascades : 0;
    if (g.ncasc > 0) ++g.sun_frames;
    fit_cascades(v);
    points_update(v);
    if (std::getenv("RAC3_LIT_PROBE") != nullptr && (g.lit_frames % 200) == 1) {
        const LightSnap& L = v.light;
        int dyn = 0;
        for (int i = 0; i < 8; ++i) dyn += (L.points[i][4] != 0.0f || L.points[i][5] != 0.0f) ? 1 : 0;
        std::printf("[litprobe] frame %llu: level %d, %d dynamic lights set, %d level lights, %d per pixel\n", static_cast<unsigned long long>(g.lit_frames), L.level, dyn,
                    L.nzone, g.npts);
        for (int i = 0; i < L.nzone && i < 4; ++i)
            std::printf("[litprobe]  level light %d: %.1f %.1f %.1f r %.1f colour %.3f %.3f %.3f %.3f\n", i, L.zone[i][0], L.zone[i][1], L.zone[i][2], L.zone[i][3], L.zone[i][4],
                        L.zone[i][5], L.zone[i][6], L.zone[i][7]);
        for (int i = 0; i < 8; ++i)
            if (L.points[i][4] != 0.0f || L.points[i][5] != 0.0f)
                std::printf("[litprobe]  dynamic %d: %.2f %.2f %.2f %.2f at %.1f %.1f %.1f r %.1f\n", i, L.points[i][0], L.points[i][1], L.points[i][2], L.points[i][3],
                            L.points[i][4], L.points[i][5], L.points[i][6], L.points[i][7]);
    }
    if (g.ncubes > 0) ensure_cubes();
    if (!g.logged) {
        g.logged = true;
        std::printf("[lighting] on (Lighting %d, strength %d %%, shadow distance %d, secondary lights %d, dynamic shadows %d, AO %d, sun rays %d): sun (%.3f %.3f %.3f) "
                    "weight %.2f key %.2f %.2f %.2f back %.2f, cascades %.0f / %.0f / %.0f units at %d px\n",
                    g.set.lighting, g.set.strength, g.set.distance, g.set.secondary, g.set.dyn_shadows ? 1 : 0, g.set.ao, g.set.rays, g.sun.x, g.sun.y, g.sun.z,
                    g.sun_k, g.key[0], g.key[1], g.key[2], g.key[3], g.splits[0], g.splits[1], g.splits[2], g.res);
    }
    return true;
}

bool lighting_active() { return g.active; }
int lighting_cascades() { return g.active ? g.ncasc : 0; }
int lighting_point_cubes() { return g.active ? g.ncubes : 0; }

float lighting_moby_distance_of(int setting) {
    static const float d[4] = {40.0f, 80.0f, 140.0f, 0.0f};
    return d[std::clamp(setting, 0, 3)];
}
float lighting_moby_distance() { return lighting_moby_distance_of(g.set.distance); }

bool lighting_cascade_box(int k, rac::look::Cascade& out, uint32_t& format) {
    if (!vk::is_active() || k < 0 || k >= lighting_cascades()) return false;
    const Cascade& C = g.casc[k];
    std::memcpy(out.clip.m, C.vp.m, sizeof out.clip.m);
    std::memcpy(out.to_map.m, C.tex.m, sizeof out.to_map.m);
    out.middle = {C.middle.x, C.middle.y, C.middle.z};
    out.side = C.side, out.back = C.back, out.texel = C.texel, out.part = C.part, out.texels = C.res;
    format = static_cast<uint32_t>(g_vk.map.format);
    return true;
}

namespace {
// orig: (none) (M23) a caster target of the Vulkan form: the map's layer, cleared to the far end, the viewport `vp` x `vp`, no scissor
// (the casters' state - LESS, the offset, the clamp - is their pipelines', mrp_world_renderer.cpp)
void vk_caster_target(vk::GpuImage& img, VkImageView layer, int size, int vp) {
    if (g_vk.pushed) vk::pop_target();
    g_vk.pushed = false;
    gs::vk_unbind();
    if (img.layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) vk::transition_image(vk::cmd(), img, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    vk::RenderTarget t{};
    t.depth_view = layer;
    t.depth_image = img.image;  // (M58)
    t.depth_format = img.format;
    t.width = t.height = static_cast<uint32_t>(size);
    vk::set_scissor(false);
    vk::set_viewport(0, 0, vp, vp);
    vk::push_target_deferred(t, false, nullptr, true, 1.0f);
    g_vk.pushed = true;
}
}  // namespace

void lighting_cascade_begin(int k, float light_vp[16]) {
    // (M34, testing) RAC3_SHADOW_EXP_VP=1: the cascades drawn into a 1 x 1 viewport (the casters' vertex work alone: their pixels
    // gone; the shadows wrong)
    static const bool vp1 = env_int("RAC3_SHADOW_EXP_VP", 0) != 0;
    if (vk::is_active()) {  // (M23)
        vk_caster_target(g_vk.map, g_vk.map_layers[static_cast<size_t>(k)], g.res, vp1 ? 1 : g.casc[k].res);
        std::memcpy(light_vp, g.casc[k].vp.m, sizeof g.casc[k].vp.m);
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, g.fbo);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, g.map, 0, k);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, g.res, g.res);
    glDepthMask(GL_TRUE);
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    const int cres = vp1 ? 1 : g.casc[k].res;
    glViewport(0, 0, cres, cres);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_CLAMP);  // (the casters past the box toward the sun: clamped, rac1's cut plane's job)
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 2.0f);
    std::memcpy(light_vp, g.casc[k].vp.m, sizeof g.casc[k].vp.m);
}

bool lighting_cube_begin(int i, int face, float light_vp[16], float sphere[4]) {
    if (vk::is_active()) {  // (M23)
        vk_caster_target(g_vk.cube, g_vk.cube_layers[static_cast<size_t>(6 * i + face)], kPtRes, kPtRes);
    } else {
    glBindFramebuffer(GL_FRAMEBUFFER, g.cube_fbo);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, g.cube, 0, 6 * i + face);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, kPtRes, kPtRes);
    glDepthMask(GL_TRUE);
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_CLAMP);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 2.0f);
    }
    // GL's cube faces (+x -x +y -y +z -z): the view's forward and up
    static const V3 fwd[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const V3 upv[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};
    const float* s = g.cube_sphere[i];
    const V3 c{s[0], s[1], s[2]};
    const M4 vp = mul(perspective90(kPtNear, s[3]), look_at(c, c + fwd[face], upv[face]));
    std::memcpy(light_vp, vp.m, sizeof vp.m);
    for (int k = 0; k < 4; ++k) sphere[k] = s[k];
    return g.cube_mobys_only[i];
}

namespace {
// orig: (none) (M34, testing) RAC3_SHADOW_HASH=n: every n-th frame with casters drawn, the shadow maps read back and hashed - each sun
// cascade's drawn square (its res x res corner of its layer), each point cube's six faces - a line `[shhash]` a frame (slow: a wait
// and up to 96 MB read each time). The proof of a caster change: the maps the same, frame by frame (sampled by the lighting's frame
// number, the line written whole)
void shadow_hash() {
    static const int every = env_int("RAC3_SHADOW_HASH", 0);
    if (every <= 0 || g.frames % static_cast<uint64_t>(every) != 0) return;
    static std::vector<float> buf;
    auto h64 = [](const std::vector<float>& b) {
        uint64_t h = 0xcbf29ce484222325ull;
        const uint32_t* w = reinterpret_cast<const uint32_t*>(b.data());
        for (size_t i = 0; i < b.size(); ++i) h = (h ^ w[i]) * 0x100000001b3ull;
        return h;
    };
    std::string line = "[shhash] frame " + std::to_string(g.frames);
    char hx[40];
    const bool vkon = vk::is_active();
    for (int k = 0; k < g.ncasc; ++k) {
        const int r = g.casc[k].res;
        buf.assign(static_cast<size_t>(r) * static_cast<size_t>(r), 0.0f);
        if (vkon) {
            vk::read_image_region(g_vk.map, VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, r, r, 4, buf.data(), static_cast<uint32_t>(k));
        } else {
            glBindFramebuffer(GL_FRAMEBUFFER, g.fbo);
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, g.map, 0, k);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glReadPixels(0, 0, r, r, GL_DEPTH_COMPONENT, GL_FLOAT, buf.data());
        }
        std::snprintf(hx, sizeof hx, " c%d %016llx", k, static_cast<unsigned long long>(h64(buf)));
        line += hx;
    }
    for (int i = 0; i < g.ncubes; ++i) {
        uint64_t hc = 0;
        for (int f = 0; f < 6; ++f) {
            buf.assign(static_cast<size_t>(kPtRes) * kPtRes, 0.0f);
            if (vkon) {
                vk::read_image_region(g_vk.cube, VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, kPtRes, kPtRes, 4, buf.data(), static_cast<uint32_t>(6 * i + f));
            } else {
                glBindFramebuffer(GL_FRAMEBUFFER, g.cube_fbo);
                glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, g.cube, 0, 6 * i + f);
                glPixelStorei(GL_PACK_ALIGNMENT, 4);
                glReadPixels(0, 0, kPtRes, kPtRes, GL_DEPTH_COMPONENT, GL_FLOAT, buf.data());
            }
            hc = (hc ^ h64(buf)) * 0x100000001b3ull + static_cast<uint64_t>(f);
        }
        std::snprintf(hx, sizeof hx, " p%d %016llx", i, static_cast<unsigned long long>(hc));
        line += hx;
    }
    line += "\n";
    std::fputs(line.c_str(), stderr);
}
}  // namespace

void lighting_casters_end() {
    if (vk::is_active()) {  // (M23) our target popped, the maps in the shaders' layout for the receivers
        if (g_vk.pushed) vk::pop_target();
        g_vk.pushed = false;
        for (vk::GpuImage* m : {&g_vk.map, &g_vk.cube})
            if (m->image != VK_NULL_HANDLE && m->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                vk::transition_image(vk::cmd(), *m, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (g.ncasc > 0 || g.ncubes > 0) shadow_hash();
        return;
    }
    if (g.ncasc > 0 || g.ncubes > 0) shadow_hash();
    glDisable(GL_DEPTH_CLAMP);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(0.0f, 0.0f);
    glEnable(GL_SCISSOR_TEST);
    // the maps on their units for the receivers
    glActiveTexture(GL_TEXTURE0 + kShadowUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, g.map);
    if (g.cube != 0) {
        glActiveTexture(GL_TEXTURE0 + kCubeUnit);
        glBindTexture(kGlCubeMapArray, g.cube);
    }
    glActiveTexture(GL_TEXTURE0);
}

void lighting_frame_off() { g.active = false; }

LitLocs lighting_locs(unsigned prog) {
    const GLuint p = prog;
    auto u = [p](const char* n) { return glGetUniformLocation(p, n); };
    LitLocs l;
    l.pass = u("uShPass"), l.rot = u("uShRot"), l.campos = u("uShCamPos"), l.tan = u("uShScr"), l.light = u("uShLight"), l.moby_dist = u("uShMobyDist");
    l.cube = u("uShCube"), l.zab = u("uShZAB");
    l.on = u("uShOn"), l.map = u("uShMap"), l.casc = u("uShCasc"), l.cam = u("uShCam"), l.sun = u("uShSun"), l.param = u("uShParam"), l.texel = u("uShTexel");
    l.part = u("uShPart"), l.sun_k = u("uShSunK"), l.key = u("uShKey"), l.key_dir = u("uShKeyDir"), l.strength = u("uShStrength"), l.debug = u("uShDebug");
    l.pt_n = u("uPtN"), l.pt_game = u("uPtGame"), l.pt_pos = u("uPtPos"), l.pt_col = u("uPtCol"), l.pt_map = u("uPtMap"), l.pt_near = u("uPtNear");
    glUseProgram(p);
    if (l.map >= 0) glUniform1i(l.map, kShadowUnit);
    if (l.pt_map >= 0) glUniform1i(l.pt_map, kCubeUnit);
    return l;
}

namespace {
float g_zab[2] = {-480.0f, 401082.0f};  // (the frame's GS Z of a view depth w: Z = A + B / w; lighting_set_depth)
float g_focal[2] = {0.0f, 0.0f};         // (the frame's screen scale: X = offx + Fx x / z, Y = offy + Fy y / z, GS pixels; 0 not known)
void bind_view(const LitLocs& l, const RenderView& v) {
    glUniform2f(l.zab, g_zab[0], g_zab[1]);
    float rot[9];  // (mat3, column-major: column r the view's axis r in the world: the rotation's column r)
    for (int r = 0; r < 3; ++r)
        for (int i = 0; i < 3; ++i) rot[r * 3 + i] = v.rot[i][r];
    glUniformMatrix3fv(l.rot, 1, GL_FALSE, rot);
    glUniform3f(l.campos, v.cam[0], v.cam[1], v.cam[2]);
    // (the screen's centre and scales: the record's when known, else the tangents over the 4:3 frame's half extents, 256 x 208)
    const float fx = g_focal[0] > 0.0f ? g_focal[0] : 256.0f / v.tx, fy = g_focal[1] > 0.0f ? g_focal[1] : 208.0f / v.ty;
    glUniform4f(l.tan, v.offx, v.offy, fx, fy);
}
}  // namespace
// (testing, M28b) the frame's lighting inputs hashed (the cascades, the sun, the lights, the depth mapping)
uint64_t lighting_debug_hash() {
    uint64_t h = 0xcbf29ce484222325ull;
    auto mix = [&h](const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    };
    for (const Cascade& c : g.casc) mix(&c.vp, sizeof c.vp), mix(&c.tex, sizeof c.tex), mix(&c.texel, 4), mix(&c.part, 4), mix(&c.res, 4);
    mix(&g.sun, sizeof g.sun), mix(&g.key_dir, sizeof g.key_dir), mix(g.key, sizeof g.key), mix(&g.sun_k, 4), mix(&g.cam, sizeof g.cam), mix(&g.ncasc, 4);
    mix(&g.npts, 4), mix(&g.ngame, 4), mix(g.pt_pos, sizeof g.pt_pos), mix(g.pt_col, sizeof g.pt_col), mix(&g.ncubes, 4), mix(g.cube_sphere, sizeof g.cube_sphere);
    mix(g_zab, sizeof g_zab), mix(g_focal, sizeof g_focal);
    return h;
}

void lighting_bind_receiver(const LitLocs& l, const RenderView& v) {
    glUniform1i(l.pass, 0);
    glUniform1i(l.on, g.active ? 1 : 0);
    bind_view(l, v);
    if (!g.active) return;
    float m[kCascades * 16];
    for (int k = 0; k < kCascades; ++k) std::memcpy(m + 16 * k, g.casc[k].tex.m, 64);
    glUniformMatrix4fv(l.casc, kCascades, GL_FALSE, m);
    glUniform3f(l.cam, g.cam.x, g.cam.y, g.cam.z);
    glUniform3f(l.sun, g.sun.x, g.sun.y, g.sun.z);
    glUniform4f(l.param, 1.0f, static_cast<float>(g.ncasc), 0.08f, 1.0f);
    glUniform3f(l.texel, g.casc[0].texel, g.casc[1].texel, g.casc[2].texel);
    glUniform3f(l.part, g.casc[0].part, g.casc[1].part, g.casc[2].part);
    glUniform1f(l.sun_k, g.sun_k);
    glUniform1f(l.strength, static_cast<float>(g.set.strength) / 100.0f);
    glUniform3f(l.key_dir, g.key_dir.x, g.key_dir.y, g.key_dir.z);
    const float* k = g.key;
    if (!(k[0] + k[1] + k[2] > 0.0f)) glUniform4f(l.key, 0.0f, 0.0f, 0.0f, -1.0f);
    else glUniform4f(l.key, k[0] * (128.0f / 255.0f), k[1] * (128.0f / 255.0f), k[2] * (128.0f / 255.0f), k[3]);
    static const int dbg = env_int("RAC3_SHADOW_DEBUG", 0);
    glUniform1i(l.debug, dbg);
    glUniform1i(l.pt_n, g.npts);
    glUniform1i(l.pt_game, g.ngame);
    glUniform1f(l.pt_near, kPtNear);
    if (g.npts > 0) {
        glUniform4fv(l.pt_pos, g.npts, &g.pt_pos[0][0]);
        glUniform4fv(l.pt_col, g.npts, &g.pt_col[0][0]);
    }
}

void lighting_bind_caster(const LitLocs& l, const RenderView& v, const float* light_vp, const float* cube) {
    glUniform1i(l.pass, cube != nullptr ? 2 : 1);
    glUniform1i(l.on, 0);
    bind_view(l, v);
    glUniformMatrix4fv(l.light, 1, GL_FALSE, light_vp);
    glUniform1f(l.moby_dist, cube != nullptr ? 0.0f : lighting_moby_distance());
    if (cube != nullptr) glUniform4f(l.cube, cube[0], cube[1], cube[2], cube[3]);
}

// orig: (none) (M23) lighting_bind_receiver / lighting_bind_caster's values in the lit programs' block (vk_shaders.h ubo::kLit_*):
// the receivers' (`light_vp` null) or a caster pass's
void lighting_vk_block(uint8_t* b, const RenderView& v, const float* light_vp, const float* cube) {
    namespace U = vk::shaders::ubo;
    auto f = [b](uint32_t o, float x) { std::memcpy(b + o, &x, 4); };
    auto i = [b](uint32_t o, int32_t x) { std::memcpy(b + o, &x, 4); };
    auto fv = [b](uint32_t o, const float* x, int n) { std::memcpy(b + o, x, static_cast<size_t>(n) * 4); };
    // bind_view's
    f(U::kLit_uShZAB, g_zab[0]), f(U::kLit_uShZAB + 4, g_zab[1]);
    for (int r = 0; r < 3; ++r)  // (mat3: three columns of a vec4's stride; column r the view's axis r in the world)
        for (int k = 0; k < 3; ++k) f(U::kLit_uShRot + 16 * r + 4 * k, v.rot[k][r]);
    f(U::kLit_uShCamPos, v.cam[0]), f(U::kLit_uShCamPos + 4, v.cam[1]), f(U::kLit_uShCamPos + 8, v.cam[2]);
    const float fx = g_focal[0] > 0.0f ? g_focal[0] : 256.0f / v.tx, fy = g_focal[1] > 0.0f ? g_focal[1] : 208.0f / v.ty;
    f(U::kLit_uShScr, v.offx), f(U::kLit_uShScr + 4, v.offy), f(U::kLit_uShScr + 8, fx), f(U::kLit_uShScr + 12, fy);
    if (light_vp != nullptr) {  // (lighting_bind_caster's)
        i(U::kLit_uShPass, cube != nullptr ? 2 : 1);
        i(U::kLit_uShOn, 0);
        fv(U::kLit_uShLight, light_vp, 16);
        f(U::kLit_uShMobyDist, cube != nullptr ? 0.0f : lighting_moby_distance());
        if (cube != nullptr) fv(U::kLit_uShCube, cube, 4);
        return;
    }
    i(U::kLit_uShPass, 0);  // (lighting_bind_receiver's)
    i(U::kLit_uShOn, g.active ? 1 : 0);
    if (!g.active) return;
    for (int k = 0; k < kCascades; ++k) fv(U::kLit_uShCasc + 64 * k, g.casc[k].tex.m, 16);
    f(U::kLit_uShCam, g.cam.x), f(U::kLit_uShCam + 4, g.cam.y), f(U::kLit_uShCam + 8, g.cam.z);
    f(U::kLit_uShSun, g.sun.x), f(U::kLit_uShSun + 4, g.sun.y), f(U::kLit_uShSun + 8, g.sun.z);
    f(U::kLit_uShParam, 1.0f), f(U::kLit_uShParam + 4, static_cast<float>(g.ncasc)), f(U::kLit_uShParam + 8, 0.08f), f(U::kLit_uShParam + 12, 1.0f);
    for (int k = 0; k < 3; ++k) f(U::kLit_uShTexel + 4 * k, g.casc[k].texel), f(U::kLit_uShPart + 4 * k, g.casc[k].part);
    f(U::kLit_uShSunK, g.sun_k);
    f(U::kLit_uShStrength, static_cast<float>(g.set.strength) / 100.0f);
    f(U::kLit_uShKeyDir, g.key_dir.x), f(U::kLit_uShKeyDir + 4, g.key_dir.y), f(U::kLit_uShKeyDir + 8, g.key_dir.z);
    const float* k = g.key;
    if (!(k[0] + k[1] + k[2] > 0.0f)) {
        const float kk[4] = {0.0f, 0.0f, 0.0f, -1.0f};
        fv(U::kLit_uShKey, kk, 4);
    } else {
        const float kk[4] = {k[0] * (128.0f / 255.0f), k[1] * (128.0f / 255.0f), k[2] * (128.0f / 255.0f), k[3]};
        fv(U::kLit_uShKey, kk, 4);
    }
    static const int dbg = env_int("RAC3_SHADOW_DEBUG", 0);
    i(U::kLit_uShDebug, dbg);
    i(U::kLit_uPtN, g.npts);
    i(U::kLit_uPtGame, g.ngame);
    f(U::kLit_uPtNear, kPtNear);
    for (int p = 0; p < g.npts; ++p) fv(U::kLit_uPtPos + 16 * p, g.pt_pos[p], 4), fv(U::kLit_uPtCol + 16 * p, g.pt_col[p], 4);
}
// orig: (none) (M23) the maps' views for the lit programs' set (VkImageView handles; a dummy's where none was made)
void lighting_vk_maps(uint64_t* map, uint64_t* cube) {
    *map = reinterpret_cast<uint64_t>(g_vk.map.image != VK_NULL_HANDLE ? g_vk.map.view : vk::dummy_depth_array().view);
    *cube = reinterpret_cast<uint64_t>(g_vk.cube.image != VK_NULL_HANDLE ? g_vk.cube.view : vk::dummy_depth_cube_array().view);
}

void lighting_world_depth(double z, double inverse) {
    g_zab[0] = static_cast<float>(z);
    g_zab[1] = static_cast<float>(inverse);
    g_focal[0] = g_focal[1] = 0;  // use the frame's view tangents
}

void lighting_set_depth(const float* f) {
    // the record's rows R0 R1 R2 T (each x y z w: the moby's axes and origin in the projection's frame; w the view depth), the offset
    // (x y z), the numerator: P2 = alpha w + beta (the projection's z row), Z = off_z + num P2 / w = (off_z + num alpha) + num beta / w
    int best = -1;
    for (int i = 0; i < 3; ++i)
        if (std::fabs(f[4 * i + 3]) > 1e-12f && (best < 0 || std::fabs(f[4 * i + 3]) > std::fabs(f[4 * best + 3]))) best = i;
    if (best < 0) return;
    const double alpha = static_cast<double>(f[4 * best + 2]) / static_cast<double>(f[4 * best + 3]);
    const double beta = static_cast<double>(f[14]) - alpha * static_cast<double>(f[15]);
    const double num = f[19], off = f[18];
    {  // the screen's scales: X = off_x + num P0 / w, the rows' columns the moby's axes in the view (times its scale): Fx = |num| |col 0| / |col 3|
        double s0 = 0, s1 = 0, s3 = 0;
        for (int i = 0; i < 3; ++i) {
            s0 += static_cast<double>(f[4 * i]) * f[4 * i];
            s1 += static_cast<double>(f[4 * i + 1]) * f[4 * i + 1];
            s3 += static_cast<double>(f[4 * i + 3]) * f[4 * i + 3];
        }
        if (s3 > 0.0 && s0 > 0.0 && s1 > 0.0) {
            g_focal[0] = static_cast<float>(std::fabs(num) * std::sqrt(s0 / s3));
            g_focal[1] = static_cast<float>(std::fabs(num) * std::sqrt(s1 / s3));
        }
    }
    const double A = off + num * alpha, B = num * beta;
    if (!std::isfinite(A) || !std::isfinite(B) || B == 0.0) return;
    // (the sign: w as the drawing takes it, |P3|; the record's w may be negative, the depth then B / (Z - A) with B's sign turned)
    g_zab[0] = static_cast<float>(A);
    g_zab[1] = static_cast<float>(f[15] < 0.0f ? -B : B);
    static int shown = 0;
    if (std::getenv("RAC3_LIT_PROBE") != nullptr && shown++ < 3)
        std::printf("[litprobe] depth: alpha %.6g beta %.6g num %.6g off %.6g: Z = %.3f + %.3f / w; Fx %.2f Fy %.2f\n", alpha, beta, num, off, A, g_zab[1], g_focal[0],
                    g_focal[1]);
}

// ---- the post pass: ambient occlusion (rac1's SSAO, depth only) and the sun's rays (rac1's sun_rays_pass, simplified) -------------
namespace {
const char* const kPostVs = R"(#version 460 core
noperspective out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
// the view point of a target pixel: its GS pixel, the view's x / z and y / z (the screen's centre and scales), the view depth from the
// window depth (Z = (1 - d) / s, w = B / (Z - A)); depth 1: nothing drawn there (the sky)
const char* const kPostCommon = R"(
uniform sampler2D uDepth;
uniform vec4 uGs;     // the target's size in GS pixels (lw, lh), the XYOFFSET / 16
uniform vec4 uScr;    // the screen's centre (GS pixels), its scales
uniform vec3 uZ;      // the window depth's scale s, A, B
float view_w(float d) {
    float Z = (1.0 - d) / uZ.x;
    float dz = Z - uZ.y;
    return dz > 1.0 ? uZ.z / dz : 1e4;
}
vec2 gs_of(vec2 uv) { return uv * uGs.xy + uGs.zw; }
vec3 view_at(vec2 uv, float d) {
    float w = view_w(d);
    vec2 n = (gs_of(uv) - uScr.xy) / uScr.zw;
    return vec3(n * w, w);
}
vec2 uv_of(vec3 v) { return ((v.xy / v.z) * uScr.zw + uScr.xy - uGs.zw) / uGs.xy; }
)";
// the occlusion: 12 taps on a disc around the point in the view (rac1's reach: 2.5 units, wider far away, at most 12 % of the view's
// height), each occluding by its direction to the face's normal past a bias, faded to the reach; R8 at the target's or half its size
const char* const kAoFs = R"(
noperspective in vec2 vUv;
out float AO;
void main() {
    float d = texture(uDepth, vUv).r;
    if (d >= 1.0) { AO = 1.0; return; }
    vec3 P = view_at(vUv, d);
    vec2 px = 1.0 / vec2(textureSize(uDepth, 0));
    vec3 Px = view_at(vUv + vec2(px.x, 0.0), texture(uDepth, vUv + vec2(px.x, 0.0)).r);
    vec3 Py = view_at(vUv + vec2(0.0, px.y), texture(uDepth, vUv + vec2(0.0, px.y)).r);
    vec3 Pmx = view_at(vUv - vec2(px.x, 0.0), texture(uDepth, vUv - vec2(px.x, 0.0)).r);
    vec3 Pmy = view_at(vUv - vec2(0.0, px.y), texture(uDepth, vUv - vec2(0.0, px.y)).r);
    vec3 dx = abs(Px.z - P.z) < abs(Pmx.z - P.z) ? Px - P : P - Pmx;
    vec3 dy = abs(Py.z - P.z) < abs(Pmy.z - P.z) ? Py - P : P - Pmy;
    vec3 N = normalize(cross(dx, dy));
    if (dot(N, P) > 0.0) N = -N;
    float reach = clamp(2.5 * (1.0 + P.z / 120.0), 2.5, 5.0);
    reach = min(reach, 0.12 * P.z * 2.0 * 208.0 / uScr.w);
    float occ = 0.0;
    float ang = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453) * 6.2831853;
    const int N_TAPS = 12;
    for (int i = 0; i < N_TAPS; ++i) {
        float r = sqrt((float(i) + 0.5) / float(N_TAPS));
        float a = ang + float(i) * 2.39996323;
        vec3 off = vec3(cos(a), sin(a), 0.0) * r * reach;
        vec3 S = P + off;
        vec2 suv = uv_of(S);
        if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) continue;
        float sd = texture(uDepth, suv).r;
        if (sd >= 1.0) continue;
        vec3 Q = view_at(suv, sd);
        vec3 v = Q - P;
        float l = length(v);
        if (l < 1e-4) continue;
        float c = dot(v / l, N) - 0.3;
        occ += max(c, 0.0) / 0.7 * clamp(1.0 - l / reach, 0.0, 1.0);
    }
    AO = clamp(1.0 - occ / float(N_TAPS) * 2.5, 0.0, 1.0);
    AO = mix(AO, 1.0, clamp((P.z - 120.0) / 80.0, 0.0, 1.0));
}
)";
// (M18) rac1's other modes (its kAoFs, modes 2..4: SSAO+, HBAO, GTAO), in the view's space as this pass has it (view_at, uv_of: the
// camera at the origin, the view's depth w along z) instead of rac1's world and view-projection; rac1's radius, strength (times AO
// Intensity) and bias in uParam. The face's normal from the depth's neighbours (the smaller step per axis, as SSAO+'s)
const char* const kAoModesFs = R"(
noperspective in vec2 vUv;
uniform vec4 uParam;  // radius (units), strength, bias, mode (2 SSAO+, 3 HBAO, 4 GTAO)
out float AO;
bool tap(vec3 S, out vec2 suv, out float sd) {
    sd = 1.0;
    suv = vec2(0.0);
    if (S.z <= 0.05) return false;
    suv = uv_of(S);
    if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) return false;
    sd = texture(uDepth, suv).r;
    return true;
}
void main() {
    float d = texture(uDepth, vUv).r;
    if (d >= 1.0) { AO = 1.0; return; }
    vec3 P = view_at(vUv, d);
    vec2 px = 1.0 / vec2(textureSize(uDepth, 0));
    float dr = texture(uDepth, vUv + vec2(px.x, 0.0)).r, dl = texture(uDepth, vUv - vec2(px.x, 0.0)).r;
    float du = texture(uDepth, vUv + vec2(0.0, px.y)).r, dd = texture(uDepth, vUv - vec2(0.0, px.y)).r;
    vec3 dPx = (abs(dr - d) < abs(d - dl) && dr < 1.0) ? view_at(vUv + vec2(px.x, 0.0), dr) - P
                                                        : (dl < 1.0 ? P - view_at(vUv - vec2(px.x, 0.0), dl) : vec3(0.0));
    vec3 dPy = (abs(du - d) < abs(d - dd) && du < 1.0) ? view_at(vUv + vec2(0.0, px.y), du) - P
                                                        : (dd < 1.0 ? P - view_at(vUv - vec2(0.0, px.y), dd) : vec3(0.0));
    vec3 N = cross(dPx, dPy);
    if (dot(N, N) < 1e-12) { AO = 1.0; return; }
    N = normalize(N);
    if (dot(N, P) > 0.0) N = -N;  // (toward the camera, at the origin)
    int mode = int(uParam.w + 0.5);
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float noise2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 31.0), vec2(0.06711056, 0.00583715))));
    vec3 t = normalize(abs(N.z) < 0.9 ? cross(N, vec3(0.0, 0.0, 1.0)) : cross(N, vec3(1.0, 0.0, 0.0)));
    vec3 b = cross(N, t);
    float R = uParam.x;
    {  // (rac1's cap: a surface near the camera looks no further than 4 % of the view)
        float f = length(uv_of(P + b * R) - uv_of(P));
        if (f > 0.04) R *= 0.04 / f;
    }
    float invR2 = 1.0 / max(R * R, 1e-4);
    vec2 suv;
    float sd;
    if (mode <= 2) {  // SSAO+: 12 points of a hemisphere around the normal, each one behind the depth stored there occluding
        float a = 6.2831853 * noise;
        vec3 T = t * cos(a) + b * sin(a), B = cross(N, T);
        float occ = 0.0;
        const int K = 12;
        for (int i = 0; i < K; ++i) {
            float fi = (float(i) + 0.5) / float(K);
            float z = sqrt(1.0 - fi);
            float r = sqrt(fi), ph = float(i) * 2.3999632;
            vec3 h = T * (r * cos(ph)) + B * (r * sin(ph)) + N * z;
            float s = mix(0.15, 1.0, fi * fi) * R;
            vec3 S = P + N * uParam.z + h * s;
            if (!tap(S, suv, sd) || sd >= 1.0) continue;
            float sw = view_w(sd);
            if (sw < S.z - 0.002 * S.z) {
                float dist = length(view_at(suv, sd) - S);
                occ += smoothstep(0.0, 1.0, R * 1.5 / max(dist, 1e-3) - 0.5);
            }
        }
        AO = 1.0 - uParam.y * occ / float(K);
    } else if (mode == 3) {  // HBAO: 4 directions x 3 steps, the horizon's sine with a quadratic distance falloff
        const int D = 4, S = 3;
        float occ = 0.0;
        for (int d_i = 0; d_i < D; ++d_i) {
            float phi = (float(d_i) + noise) * (6.2831853 / float(D));
            vec3 dir = t * cos(phi) + b * sin(phi);
            float max_sin_h = 0.12, best_att = 0.0;
            for (int s_i = 1; s_i <= S; ++s_i) {
                float frac_r = (float(s_i) - 0.5 + 0.5 * noise2) / float(S);
                if (!tap(P + N * uParam.z + dir * (frac_r * R), suv, sd) || sd >= 1.0) continue;
                vec3 H = view_at(suv, sd) - P;
                float d2 = dot(H, H);
                if (d2 < 1e-5 || d2 > R * R * 1.44) continue;
                float sin_h = dot(H, N) * inversesqrt(d2);
                if (sin_h > max_sin_h) {
                    best_att += (sin_h - max_sin_h) * clamp(1.0 - d2 * invR2, 0.0, 1.0);
                    max_sin_h = sin_h;
                }
            }
            occ += clamp(best_att, 0.0, 1.0);
        }
        AO = clamp(1.0 - uParam.y * 1.25 * (occ / float(D)), 0.0, 1.0);
    } else {  // GTAO: 3 slices x 2 sides x 3 steps, the cosine-weighted horizon integral, the multi-bounce approximation
        const int D = 3, S = 3;
        float vis = 0.0;
        for (int d_i = 0; d_i < D; ++d_i) {
            float phi = (float(d_i) + noise) * (3.14159265 / float(D));
            vec3 dir = t * cos(phi) + b * sin(phi);
            float h1 = -1.0, h2 = -1.0;
            for (int s_i = 1; s_i <= S; ++s_i) {
                float step_r = ((float(s_i) - 0.5 + 0.5 * noise2) / float(S)) * R;
                for (int side = 0; side < 2; ++side) {
                    vec3 Q = P + N * uParam.z + dir * (side == 0 ? step_r : -step_r);
                    if (!tap(Q, suv, sd) || sd >= 1.0) continue;
                    vec3 H = view_at(suv, sd) - P;
                    float d2 = dot(H, H);
                    if (d2 <= 1e-5) continue;
                    float c_h = mix(-1.0, dot(H, N) * inversesqrt(d2), clamp(1.0 - d2 * invR2, 0.0, 1.0));
                    if (side == 0) h1 = max(h1, c_h);
                    else h2 = max(h2, c_h);
                }
            }
            vis += clamp(0.5 * ((1.0 - max(h1, 0.0)) + (1.0 - max(h2, 0.0))), 0.0, 1.0);
        }
        vis /= float(D);
        float mb = vis / (vis * 0.6 + 0.4);
        AO = clamp(mix(1.0, mix(vis, mb, 0.35), uParam.y * 1.15), 0.0, 1.0);
    }
    AO = mix(AO, 1.0, clamp((P.z - 120.0) / 80.0, 0.0, 1.0));  // (faded far away, as this pass's SSAO)
}
)";
// (M18) rac1's MXAO (its kMxaoCommon, kMxaoPyrBody, kMxaoBody), the camera's rays from this pass's view: ray(uv) the view's point at
// depth 1 (the view's centre at length 1, as rac1's), ray_t the view's depth w. Level 0 (the occlusion's size) never stored; the
// pyramid's levels 1..4 the normals' and distances' averages (RGBA16F)
const char* const kMxaoCommon = R"(
noperspective in vec2 vUv;
uniform sampler2D uPyr;
uniform vec4 uParam;   // radius (units), strength, bias, mode
uniform vec4 uParam2;  // the bounce, the pyramid's last level, level 0's texel
uniform vec4 uLin;     // zw level 0's size
vec3 ray(vec2 uv) { return vec3((gs_of(uv) - uScr.xy) / uScr.zw, 1.0); }
float ray_t(float d) { return view_w(d); }
vec2 g_dsz, g_dtx, g_dpp;
void depth_init() {
    g_dsz = vec2(textureSize(uDepth, 0));
    g_dtx = 1.0 / g_dsz;
    g_dpp = g_dsz / uLin.zw;
}
struct L0 { vec2 uv; float d, dr, dl, du, dd; vec3 P; };
L0 l0_read(vec2 p) {
    L0 s;
    vec2 c = floor((p + 0.5) * g_dpp - 0.25);
    vec4 g1 = textureGather(uDepth, (c + 1.0) * g_dtx), g0 = textureGather(uDepth, c * g_dtx);
    s.d = g1.w;
    s.dr = g1.z;
    s.du = g1.x;
    s.dl = g0.x;
    s.dd = g0.z;
    s.uv = (c + 0.5) * g_dtx;
    s.P = ray(s.uv) * ray_t(s.d);
    return s;
}
vec4 q16(vec4 v) { return vec4(unpackHalf2x16(packHalf2x16(v.xy)), unpackHalf2x16(packHalf2x16(v.zw))); }
float q16(float x) { return unpackHalf2x16(packHalf2x16(vec2(x, 0.0))).x; }
vec4 face(L0 s, vec3 fdx, vec3 fdy) {
    if (s.d >= 1.0) return vec4(0.0, 0.0, 0.0, 60000.0);
    vec2 tx = g_dtx, uv = s.uv;
    float d = s.d;
    bool r = abs(s.dr - d) < abs(d - s.dl) && s.dr < 1.0, u = abs(s.du - d) < abs(d - s.dd) && s.du < 1.0;
    float sx = r ? 1.0 : -1.0, sy = u ? 1.0 : -1.0, nx = r ? s.dr : s.dl, ny = u ? s.du : s.dd;
    vec3 dPx = nx < 1.0 ? (ray(uv + vec2(sx * tx.x, 0.0)) * ray_t(nx) - s.P) * sx : fdx;
    vec3 dPy = ny < 1.0 ? (ray(uv + vec2(0.0, sy * tx.y)) * ray_t(ny) - s.P) * sy : fdy;
    vec3 N = cross(dPx, dPy);
    if (dot(N, N) < 1e-12) return vec4(0.0, 0.0, 0.0, 60000.0);
    N = normalize(N);
    if (dot(N, ray(uv)) > 0.0) N = -N;
    return vec4(N, ray_t(d));
}
)";
const char* const kMxaoPyrBody = R"(
out vec4 Pyr;
void main() {
    depth_init();
    vec2 p = floor(vUv * floor(uLin.zw * 0.5)) * 2.0;
    L0 s[4];
    for (int i = 0; i < 4; ++i) s[i] = l0_read(p + vec2(i & 1, i >> 1));
    vec3 fdx0 = s[1].P - s[0].P, fdx1 = s[3].P - s[2].P, fdy0 = s[2].P - s[0].P, fdy1 = s[3].P - s[1].P;
    Pyr = (q16(face(s[0], fdx0, fdy0)) + q16(face(s[1], fdx0, fdy1)) + q16(face(s[2], fdx1, fdy0)) + q16(face(s[3], fdx1, fdy1))) * 0.25;
}
)";
const char* const kMxaoBody = R"(
out float AO;
float l0_dist(float d) { return d >= 1.0 ? 60000.0 : q16(ray_t(d)); }
float l0_dist_at(vec2 uv) {
    vec2 f = uv * uLin.zw - 0.5, i0 = floor(f), fr = f - i0;
    vec4 g;
    if (g_dpp.x == 1.0 && g_dpp.y == 1.0) {
        g = textureGather(uDepth, (i0 + 1.0) * g_dtx);
    } else {
        vec2 hi = uLin.zw - 1.0, a = clamp(i0, vec2(0.0), hi), b = clamp(i0 + 1.0, vec2(0.0), hi);
        a = (floor((a + 0.5) * g_dpp - 0.25) + 0.5) * g_dtx;
        b = (floor((b + 0.5) * g_dpp - 0.25) + 0.5) * g_dtx;
        g = vec4(texture(uDepth, vec2(a.x, b.y)).r, texture(uDepth, b).r, texture(uDepth, vec2(b.x, a.y)).r, texture(uDepth, a).r);
    }
    return mix(mix(l0_dist(g.w), l0_dist(g.z), fr.x), mix(l0_dist(g.x), l0_dist(g.y), fr.x), fr.y);
}
void main() {
    depth_init();
    L0 s0 = l0_read(floor(vUv * uLin.zw));
    vec3 fdx = dFdx(s0.P), fdy = dFdy(s0.P);
    vec4 c0 = q16(face(s0, fdx, fdy));
    float dist = c0.a;
    if (dist > 50000.0 || dot(c0.rgb, c0.rgb) < 0.25) { AO = 1.0; return; }
    vec3 Nf = normalize(c0.rgb);
    vec3 dir0 = ray(vUv);
    vec3 P = dir0 * dist;
    dir0 = normalize(dir0);
    float R = uParam.x * mix(1.0, 2.0, clamp(dist / 120.0, 0.0, 1.0));
    vec2 tx = uParam2.zw;
    // the reach on the screen in pixels of level 0 (capped: 12 % of the view's height)
    vec3 side = normalize(cross(dir0, abs(dir0.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0)));
    float rpx = length((uv_of(P + side * R) - uv_of(P)) / tx);
    rpx = min(rpx, 0.12 / tx.y);
    if (rpx < 1.5) { AO = 1.0; return; }
    float s1 = clamp(rpx * 0.25, 4.0, 64.0);
    float lod1 = clamp(floor(log2(s1)) - 1.0, 1.0, max(uParam2.y - 1.0, 1.0));
    vec3 Ns = Nf;
    float R2 = R * R;
    for (int i = 0; i < 8; ++i) {
        float lod = i < 4 ? lod1 : lod1 + 1.0;
        float o1 = i < 4 ? s1 * 0.7071 : s1 * 2.0;
        vec2 o = i < 4 ? vec2((i & 1) != 0 ? o1 : -o1, (i & 2) != 0 ? o1 : -o1)
                       : vec2(i == 4 ? o1 : i == 5 ? -o1 : 0.0, i == 6 ? o1 : i == 7 ? -o1 : 0.0);
        vec2 uv = vUv + o * tx;
        vec4 s = textureLod(uPyr, uv, lod - 1.0);
        float ls2 = dot(s.rgb, s.rgb);
        if (ls2 < 0.09 || s.a > 50000.0) continue;
        vec3 v = ray(uv) * s.a - P;
        float lv2 = dot(v, v);
        float off_plane = abs(dot(v, Nf)) * inversesqrt(max(lv2, 1e-8));
        float w = smoothstep(0.45, 0.85, dot(s.rgb, Nf) * inversesqrt(ls2)) * (1.0 - smoothstep(0.35, 0.6, off_plane)) * step(lv2, R2);
        Ns += s.rgb * w;
    }
    Ns = normalize(Ns);
    int K = clamp(int(rpx * tx.y * 135.0), 4, 12);
    float rot = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float inv_r2 = 1.0 / (R * R);
    float bias = mix(uParam.z, 0.65, smoothstep(0.3, 0.05, abs(dot(Ns, dir0))));
    float occ = 0.0, wsum = 0.0, ib = 1.0 / (1.0 - bias);
    for (int i = 0; i < 12; ++i) {
        if (i >= K) break;
        float r = sqrt((float(i) + 0.5) / float(K)) * rpx;
        float a = float(i) * 2.3999632 + rot;
        vec2 uv = vUv + vec2(cos(a), sin(a)) * r * tx;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) continue;
        float lod = clamp(log2(r) - 2.0, 0.0, uParam2.y);
        float sd = lod <= 0.5 ? l0_dist_at(uv) : textureLod(uPyr, uv, ceil(lod + 0.5) - 2.0).a;
        wsum += 1.0;
        if (sd > 50000.0) continue;
        vec3 v = ray(uv) * sd - P;
        float l2 = dot(v, v);
        float il = inversesqrt(max(l2, 1e-6));
        occ += clamp((dot(v, Ns) * il - bias) * ib, 0.0, 1.0) * clamp(1.0 - l2 * inv_r2, 0.0, 1.0);
    }
    float vis = clamp(1.0 - uParam.y * occ / max(wsum, 1.0), 0.0, 1.0);
    vis = mix(vis, vis / (vis * 0.6 + 0.4), uParam2.x);
    AO = mix(vis, 1.0, clamp((dist - 120.0) / 80.0, 0.0, 1.0));  // (faded far away, as this pass's SSAO)
}
)";
// (M18) rac1's 9-tap separable bilateral blur (its kAoBlurSepFs) for the modes after SSAO: horizontal (the occlusion's size to the
// target's: the upsample of a half-size one), then vertical; the depths compared by the view's depth (relative), not rac1's window depth
const char* const kAoBlurSepFs = R"(
noperspective in vec2 vUv;
uniform sampler2D uAo;
uniform vec2 uTexel;
out float AO;
void main() {
    float d0 = texture(uDepth, vUv).r;
    if (d0 >= 1.0) { AO = 1.0; return; }
    float w0 = view_w(d0);
    const float gw[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    float sum = texture(uAo, vUv).r * gw[0], w = gw[0];
    for (int i = 1; i <= 4; ++i) {
        vec2 off = uTexel * float(i);
        vec2 uv1 = vUv + off, uv2 = vUv - off;
        float k1 = gw[i] * exp(-abs(view_w(texture(uDepth, uv1).r) - w0) / w0 * 40.0);
        float k2 = gw[i] * exp(-abs(view_w(texture(uDepth, uv2).r) - w0) / w0 * 40.0);
        sum += texture(uAo, uv1).r * k1 + texture(uAo, uv2).r * k2;
        w += k1 + k2;
    }
    AO = w > 1e-5 ? sum / w : 1.0;
}
)";
// the rays' mask (a quarter of the target): the sky's texels (depth 1) near the sun's place, half tinted by the key light's colour
const char* const kRaysMaskFs = R"(
noperspective in vec2 vUv;
uniform sampler2D uColor;
uniform vec4 uSun;     // the sun's place (uv), how far it reaches (uv), 1 when in front
uniform vec3 uTint;
out vec4 Mask;
void main() {
    float d = texture(uDepth, vUv).r;
    vec3 c = texture(uColor, vUv).rgb;
    float f = d >= 1.0 ? 1.0 : 0.0;
    float r = length((vUv - uSun.xy) * vec2(uGs.x / uGs.y, 1.0));
    f *= clamp(1.0 - r / uSun.z, 0.0, 1.0);
    Mask = vec4(c * mix(vec3(1.0), uTint, 0.5) * f, 1.0);
}
)";
// the radial blur toward the sun (each tap weaker than the one before: 0.945 ^ (40 / taps), weight 4 / taps)
const char* const kRaysBlurFs = R"(
noperspective in vec2 vUv;
uniform sampler2D uMask;
uniform vec4 uSun;
uniform int uTaps;
out vec4 Rays;
void main() {
    vec2 step = (vUv - uSun.xy) / float(uTaps);
    vec2 uv = vUv;
    float decay = pow(0.945, 40.0 / float(uTaps)), w = 4.0 / float(uTaps), k = 1.0;
    vec3 acc = vec3(0.0);
    for (int i = 0; i < uTaps; ++i) {
        uv -= step;
        acc += texture(uMask, uv).rgb * k * w;
        k *= decay;
    }
    Rays = vec4(acc, 1.0);
}
)";
// the picture: its colour times the occlusion (blurred over 3 x 3 by depth), the rays added as a screen with a soft limit; alpha kept
const char* const kCompFs = R"(
noperspective in vec2 vUv;
uniform sampler2D uColor;
uniform sampler2D uAo;
uniform sampler2D uRays;
uniform vec4 uMode;   // x the occlusion on (1 SSAO, blurred here; 2 the other modes, blurred before), y its intensity, z the rays on, w their gain
uniform float uRaysMax;
out vec4 Out;
void main() {
    vec4 c = texture(uColor, vUv);
    vec3 o = c.rgb;
    if (uMode.x > 1.5) {
        o *= max(mix(1.0, texture(uAo, vUv).r, uMode.y), 0.0);  // (M18: the intensity in the occlusion's strength, rac1's)
    } else if (uMode.x > 0.0) {
        float d0 = view_w(texture(uDepth, vUv).r);
        vec2 px = 1.0 / vec2(textureSize(uAo, 0));
        float s = 0.0, ws = 0.0;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                vec2 uv = vUv + vec2(x, y) * px;
                float dw = view_w(texture(uDepth, uv).r);
                float wt = 1.0 / (1.0 + abs(dw - d0) * 4.0);
                s += texture(uAo, uv).r * wt;
                ws += wt;
            }
        float ao = s / max(ws, 1e-4);
        o *= max(mix(1.0, ao, uMode.y), 0.0);  // (uMode.y AO Intensity: 0.75 the default; above 1 the occlusion deepened)
    }
    if (uMode.z > 0.0) {
        vec3 r = min(texture(uRays, vUv).rgb * uMode.w, vec3(uRaysMax));
        o = 1.0 - (1.0 - o) * (1.0 - r);
    }
    Out = vec4(o, c.a);
}
)";

GLuint post_compile(GLenum type, const std::string& src) {
    const GLuint sh = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(sh, 1, &p, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(sh, sizeof log, nullptr, log);
        std::fprintf(stderr, "[lighting] post shader: %s\n", log);
    }
    return sh;
}
GLuint post_link(const char* fs) {
    const GLuint p = glCreateProgram();
    glAttachShader(p, post_compile(GL_VERTEX_SHADER, kPostVs));
    glAttachShader(p, post_compile(GL_FRAGMENT_SHADER, std::string("#version 460 core\n") + kPostCommon + fs));
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        std::fprintf(stderr, "[lighting] post program: %s\n", log);
        return 0;
    }
    return p;
}
struct Post {
    bool tried = false, ok = false;
    GLuint ao = 0, mask = 0, blur = 0, comp = 0, vao = 0;
    GLuint ao_modes = 0, mx_pyr = 0, mx_ao = 0, blur_sep = 0;  // (M18: rac1's other modes, MXAO's two programs, the separable blur)
    GLuint fbo_b = 0, b_tex = 0, fbo_c = 0, c_tex = 0;          // (the blur's two passes, the target's size, R8)
    GLuint fbo_p = 0, p_tex = 0;                                // (MXAO's pyramid, levels 1..4, RGBA16F)
    int bw = 0, bh = 0, pw = 0, ph = 0, plevels = 0;
    GLuint fbo_copy = 0, color = 0, depth = 0;
    GLuint fbo_ao = 0, ao_tex = 0, fbo_mask = 0, mask_tex = 0, fbo_rays = 0, rays_tex = 0;
    int w = 0, h = 0, aw = 0, ah = 0, rw = 0, rh = 0;
    uint64_t frames = 0;
} g_post;
struct PostSnap {  // (M43, testing) the post pass's picture, copied each frame (lighting_debug_hash)
    GLuint fbo = 0, tex = 0;
    int w = 0, h = 0;
} g_post_snap;

void tex2d(GLuint& t, GLenum ifmt, GLenum fmt, GLenum type, int w, int h, GLenum filter) {
    if (t == 0) glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(ifmt), w, h, 0, fmt, type, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}
void fbo_color(GLuint& f, GLuint tex) {
    if (f == 0) glGenFramebuffers(1, &f);
    glBindFramebuffer(GL_FRAMEBUFFER, f);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    const GLenum db = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &db);
}
bool post_init() {
    if (g_post.tried) return g_post.ok;
    g_post.tried = true;
    g_post.ao = post_link(kAoFs);
    g_post.mask = post_link(kRaysMaskFs);
    g_post.blur = post_link(kRaysBlurFs);
    g_post.comp = post_link(kCompFs);
    glGenVertexArrays(1, &g_post.vao);
    g_post.ok = g_post.ao != 0 && g_post.mask != 0 && g_post.blur != 0 && g_post.comp != 0;
    return g_post.ok;
}
// (M18) the other modes' programs, made the first time one is chosen (a failed one: that mode draws no occlusion)
bool post_init_modes() {
    static bool tried = false;
    if (tried) return g_post.ao_modes != 0 && g_post.mx_pyr != 0 && g_post.mx_ao != 0 && g_post.blur_sep != 0;
    tried = true;
    g_post.ao_modes = post_link(kAoModesFs);
    g_post.mx_pyr = post_link((std::string(kMxaoCommon) + kMxaoPyrBody).c_str());
    g_post.mx_ao = post_link((std::string(kMxaoCommon) + kMxaoBody).c_str());
    g_post.blur_sep = post_link(kAoBlurSepFs);
    return g_post.ao_modes != 0 && g_post.mx_pyr != 0 && g_post.mx_ao != 0 && g_post.blur_sep != 0;
}
// (M18) the Ambient Occlusion row's value as the passes take it (rac1's ao_mode): 1 SSAO, 2 SSAO+, 3 HBAO, 4 GTAO, 5 MXAO; `half`
// at half the target's size (5 GTAO 1/2, 6 SSAO 1/2, 7 SSAO+ 1/2, 8 HBAO 1/2, 10 MXAO 1/2)
int ao_mode(int ao, bool* half) {
    if (ao >= 9) {
        *half = ao >= 10;
        return 5;
    }
    *half = ao >= 5;
    return ao <= 4 ? std::max(ao, 1) : ao == 5 ? 4 : std::clamp(ao - 5, 1, 3);
}
// (M18) the pyramid's levels at the occlusion's size: level 0 and four halvings, fewer for a tiny view (rac1's mxao_levels)
int mxao_levels(int w, int h) {
    int l = 1;
    while (l < 5 && (std::min(w, h) >> l) >= 1) ++l;
    return l;
}
void post_uniforms(GLuint p, const PostTarget& t, const RenderView& v, int w, int h) {
    glUseProgram(p);
    auto u = [p](const char* n) { return glGetUniformLocation(p, n); };
    glUniform1i(u("uDepth"), kPostUnit + 1);
    glUniform1i(u("uColor"), kPostUnit);
    glUniform1i(u("uAo"), kPostUnit + 2);
    glUniform1i(u("uRays"), kPostUnit + 3);
    glUniform1i(u("uMask"), kPostUnit + 3);
    glUniform4f(u("uGs"), t.lw, t.lh, t.xyoff[0], t.xyoff[1]);
    const float fx = g_focal[0] > 0.0f ? g_focal[0] : 256.0f / v.tx, fy = g_focal[1] > 0.0f ? g_focal[1] : 208.0f / v.ty;
    glUniform4f(u("uScr"), v.offx, v.offy, fx, fy);
    glUniform3f(u("uZ"), t.zscale, g_zab[0], g_zab[1]);
    (void)w, (void)h;
}
}  // namespace

bool lighting_post_wanted() { return g.active && (g.set.ao != 0 || (g.set.rays != 0 && !g_look.sun_rays_off && g.sun_k > 0.01f)); }

namespace {
// (M50, RAC3_PERF_POST_FAST) Vulkan zero-copy depth/colour post pass with fused compute blur+composite:
// 1 (default): zero copy + kLitPostBlurHCs + kLitPostCompBlurCs / kLitPostCompCs; 0: legacy raster + copies; 2: live pixel compare
int post_fast_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_POST_FAST");
        return e == nullptr ? 1 : std::clamp(std::atoi(e), 0, 2);
    }();
    return m;
}
uint64_t g_vp_fast_frames = 0, g_vp_cmp_frames = 0, g_vp_cmp_pixels = 0, g_vp_cmp_diff = 0, g_vp_cmp_gt1 = 0, g_vp_cmp_max_lsb = 0;

// ---- (M23) the post pass with Vulkan: the same passes (tools/gen_vk_shaders_world.py: the programs above in Vulkan's form, one
// layout - set 0 the block of their uniforms, vk_shaders.h ubo::kPost_*, and their six samplers by name), the same images (Vulkan
// ones), each pass drawn into its image as a target of ours pushed on vk_context's stack; the GL's texture units' bindings as the
// passes' descriptors
enum VkPostProg { kVpAo, kVpAoModes, kVpMxPyr, kVpMxAo, kVpBlurSep, kVpRaysMask, kVpRaysBlur, kVpComp, kVpProgs };
enum VkPostCs { kVpCsBlurH, kVpCsCompBlur, kVpCsComp, kVpCsCount };
struct VkPost {
    bool tried = false, ok = false, cs_ok = false;
    VkShaderModule vs = VK_NULL_HANDLE, fs[kVpProgs] = {};
    VkShaderModule cs[kVpCsCount] = {}, cmp_cs = VK_NULL_HANDLE;
    VkDescriptorSetLayout set = VK_NULL_HANDLE, cs_set = VK_NULL_HANDLE, cmp_set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE, cs_layout = VK_NULL_HANDLE, cmp_layout = VK_NULL_HANDLE;
    std::map<std::tuple<int, int, int>, VkPipeline> pipes;  // (program, the target's format, the colour mask)
    VkPipeline cs_pipes[kVpCsCount] = {}, cmp_pipe = VK_NULL_HANDLE;
    vk::GpuImage color, depth, mask, rays, ao, b, c, pyr, cmp_c;
    vk::GpuBuffer cmp_buf;
    VkImageView pyr0 = VK_NULL_HANDLE;  // (the pyramid's level 0 alone: its target)
    int w = 0, h = 0, aw = 0, ah = 0, rw = 0, rh = 0, bw = 0, bh = 0, pw = 0, ph = 0, plevels = 0;
    int dpage = -1;          // (M41) the page whose depth `depth` holds, copied in Vulkan frame `dframe` (lighting_vk_post_depth)
    uint64_t dframe = ~0ull;
    bool dzero = false;      // (M50) true when `td` itself stays in SHADER_READ_ONLY_OPTIMAL for lighting_vk_post_depth
} g_vp;
void vk_post_shutdown() {
    const VkDevice d = vk::device();
    for (auto& [k, p] : g_vp.pipes) vkDestroyPipeline(d, p, nullptr);
    for (VkPipeline p : g_vp.cs_pipes)
        if (p != VK_NULL_HANDLE) vkDestroyPipeline(d, p, nullptr);
    if (g_vp.cmp_pipe != VK_NULL_HANDLE) vkDestroyPipeline(d, g_vp.cmp_pipe, nullptr);
    if (g_vp.vs != VK_NULL_HANDLE) vkDestroyShaderModule(d, g_vp.vs, nullptr);
    for (VkShaderModule m : g_vp.fs)
        if (m != VK_NULL_HANDLE) vkDestroyShaderModule(d, m, nullptr);
    for (VkShaderModule m : g_vp.cs)
        if (m != VK_NULL_HANDLE) vkDestroyShaderModule(d, m, nullptr);
    if (g_vp.cmp_cs != VK_NULL_HANDLE) vkDestroyShaderModule(d, g_vp.cmp_cs, nullptr);
    if (g_vp.layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vp.layout, nullptr);
    if (g_vp.set != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(d, g_vp.set, nullptr);
    if (g_vp.cs_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vp.cs_layout, nullptr);
    if (g_vp.cs_set != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(d, g_vp.cs_set, nullptr);
    if (g_vp.cmp_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vp.cmp_layout, nullptr);
    if (g_vp.cmp_set != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(d, g_vp.cmp_set, nullptr);
    if (g_vp.pyr0 != VK_NULL_HANDLE) vkDestroyImageView(d, g_vp.pyr0, nullptr);
    for (vk::GpuImage* i : {&g_vp.color, &g_vp.depth, &g_vp.mask, &g_vp.rays, &g_vp.ao, &g_vp.b, &g_vp.c, &g_vp.pyr, &g_vp.cmp_c})
        vk::destroy_image_now(*i);
    vk::destroy_buffer_now(g_vp.cmp_buf);
    g_vp = VkPost{};
}
bool vk_post_init() {
    if (g_vp.tried) return g_vp.ok;
    g_vp.tried = true;
    vk_lighting_hook();
    namespace sh = vk::shaders;
    auto mod = [](const uint32_t* c, size_t n) { return vk::create_shader_module(c, n); };
    g_vp.vs = mod(sh::kLitPostVs, sizeof sh::kLitPostVs);
    g_vp.fs[kVpAo] = mod(sh::kLitPostAoFs, sizeof sh::kLitPostAoFs);
    g_vp.fs[kVpAoModes] = mod(sh::kLitPostAoModesFs, sizeof sh::kLitPostAoModesFs);
    g_vp.fs[kVpMxPyr] = mod(sh::kLitPostMxPyrFs, sizeof sh::kLitPostMxPyrFs);
    g_vp.fs[kVpMxAo] = mod(sh::kLitPostMxAoFs, sizeof sh::kLitPostMxAoFs);
    g_vp.fs[kVpBlurSep] = mod(sh::kLitPostBlurSepFs, sizeof sh::kLitPostBlurSepFs);
    g_vp.fs[kVpRaysMask] = mod(sh::kLitPostRaysMaskFs, sizeof sh::kLitPostRaysMaskFs);
    g_vp.fs[kVpRaysBlur] = mod(sh::kLitPostRaysBlurFs, sizeof sh::kLitPostRaysBlurFs);
    g_vp.fs[kVpComp] = mod(sh::kLitPostCompFs, sizeof sh::kLitPostCompFs);
    VkDescriptorSetLayoutBinding b[7]{};
    b[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    for (uint32_t i = 1; i < 7; ++i) b[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    sci.bindingCount = 7;
    sci.pBindings = b;
    vkCreateDescriptorSetLayout(vk::device(), &sci, nullptr, &g_vp.set);
    VkPipelineLayoutCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pci.setLayoutCount = 1;
    pci.pSetLayouts = &g_vp.set;
    vkCreatePipelineLayout(vk::device(), &pci, nullptr, &g_vp.layout);
    g_vp.ok = g_vp.vs != VK_NULL_HANDLE && g_vp.layout != VK_NULL_HANDLE;
    for (VkShaderModule m : g_vp.fs) g_vp.ok = g_vp.ok && m != VK_NULL_HANDLE;
    if (g_vp.ok && vk::has_post_storage()) {
        g_vp.cs[kVpCsBlurH] = mod(sh::kLitPostBlurHCs, sizeof sh::kLitPostBlurHCs);
        g_vp.cs[kVpCsCompBlur] = mod(sh::kLitPostCompBlurCs, sizeof sh::kLitPostCompBlurCs);
        g_vp.cs[kVpCsComp] = mod(sh::kLitPostCompCs, sizeof sh::kLitPostCompCs);
        g_vp.cmp_cs = mod(sh::kLitPostCmpCs, sizeof sh::kLitPostCmpCs);
        VkDescriptorSetLayoutBinding cb[6]{};
        cb[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        for (uint32_t i = 1; i <= 4; ++i) cb[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        cb[5] = {5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo csci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 6, cb};
        vkCreateDescriptorSetLayout(vk::device(), &csci, nullptr, &g_vp.cs_set);
        VkPipelineLayoutCreateInfo cpci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &g_vp.cs_set, 0, nullptr};
        vkCreatePipelineLayout(vk::device(), &cpci, nullptr, &g_vp.cs_layout);
        bool cs_ok = g_vp.cs_set != VK_NULL_HANDLE && g_vp.cs_layout != VK_NULL_HANDLE;
        for (int i = 0; i < kVpCsCount; ++i) {
            g_vp.cs_pipes[i] = g_vp.cs[i] != VK_NULL_HANDLE ? vk::create_compute_pipeline(g_vp.cs_layout, g_vp.cs[i]) : VK_NULL_HANDLE;
            cs_ok = cs_ok && g_vp.cs_pipes[i] != VK_NULL_HANDLE;
        }
        VkDescriptorSetLayoutBinding mb[3]{
            {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
            {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        };
        VkDescriptorSetLayoutCreateInfo msci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 3, mb};
        vkCreateDescriptorSetLayout(vk::device(), &msci, nullptr, &g_vp.cmp_set);
        VkPipelineLayoutCreateInfo mpci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &g_vp.cmp_set, 0, nullptr};
        vkCreatePipelineLayout(vk::device(), &mpci, nullptr, &g_vp.cmp_layout);
        g_vp.cmp_pipe = g_vp.cmp_cs != VK_NULL_HANDLE ? vk::create_compute_pipeline(g_vp.cmp_layout, g_vp.cmp_cs) : VK_NULL_HANDLE;
        if (post_fast_mode() == 2)
            vk::create_buffer(16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, vk::readback_memory_flags(), g_vp.cmp_buf, true);
        g_vp.cs_ok = cs_ok && g_vp.cmp_set != VK_NULL_HANDLE && g_vp.cmp_layout != VK_NULL_HANDLE && g_vp.cmp_pipe != VK_NULL_HANDLE &&
                     (post_fast_mode() != 2 || g_vp.cmp_buf.buffer != VK_NULL_HANDLE);
    }
    return g_vp.ok;
}
// an image the passes draw into and sample (tex2d's), made again at another size
void vk_post_image(vk::GpuImage& img, VkFormat fmt, int w, int h, uint32_t mips = 1, VkImageUsageFlags extra = 0) {
    vk::destroy_image(img);
    vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), fmt, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | extra,
                     VK_IMAGE_ASPECT_COLOR_BIT, img, 1, 0, VK_IMAGE_VIEW_TYPE_2D, mips);
}
// the samplers of the GL's textures: the depth NEAREST, the colours LINEAR, the pyramid LINEAR_MIPMAP_NEAREST
VkSampler vk_post_sampler(bool linear, bool mips = false) {
    const VkFilter f = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    return vk::get_sampler(f, f, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, false, VK_COMPARE_OP_LESS_OR_EQUAL, 1.0f,
                           VK_SAMPLER_MIPMAP_MODE_NEAREST, mips ? 16.0f : 0.0f);
}
struct VkPostIn {  // what the pass samples (the GL's units: uDepth, uColor, uAo, uRays, uMask, uPyr)
    vk::GpuImage* img[6] = {};
};
// one pass: `prog` drawn over `w` x `h` of `target` (its view `view`, else the image's), its block filled by `fill`
template <typename F>
void vk_post_draw(int prog, vk::GpuImage& target, VkImageView view, int w, int h, uint32_t mask, const VkPostIn& in, F&& fill) {
    for (vk::GpuImage* i : in.img)
        if (i != nullptr && i->image != VK_NULL_HANDLE && i->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            vk::transition_image(vk::cmd(), *i, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (target.layout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) vk::transition_image(vk::cmd(), target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    vk::RenderTarget t{};
    t.color_view = view != VK_NULL_HANDLE ? view : target.view;
    t.color_image = target.image;  // (M58)
    t.color_format = target.format;
    t.width = static_cast<uint32_t>(std::max(1, w));
    t.height = static_cast<uint32_t>(std::max(1, h));
    vk::push_target(t);
    vk::set_viewport(0, 0, w, h);
    vk::set_scissor(false);
    const auto key = std::make_tuple(prog, static_cast<int>(target.format), static_cast<int>(mask));
    VkPipeline& pipe = g_vp.pipes[key];
    if (pipe == VK_NULL_HANDLE) {
        vk::GraphicsPipelineDesc d{};
        d.layout = g_vp.layout;
        d.vs = g_vp.vs;
        d.fs = g_vp.fs[prog];
        d.depth_test = false;
        d.depth_write = false;
        d.has_depth_attachment = false;
        d.has_stencil_attachment = false;
        d.blend_enable = false;
        d.color_write_mask = mask;
        pipe = vk::create_graphics_pipeline(d);
    }
    const vk::RingAlloc ra = vk::alloc_ring(vk::shaders::ubo::kPost_size, 256);
    std::memset(ra.ptr, 0, vk::shaders::ubo::kPost_size);
    fill(static_cast<uint8_t*>(ra.ptr));
    const VkDescriptorSet set = vk::alloc_descriptor_set(g_vp.set);
    const VkDescriptorBufferInfo bi{ra.buffer, ra.offset, vk::shaders::ubo::kPost_size};
    VkDescriptorImageInfo ii[6]{};
    for (int i = 0; i < 6; ++i) {
        vk::GpuImage* im = in.img[i];
        const bool ok = im != nullptr && im->image != VK_NULL_HANDLE;
        ii[i].imageView = ok ? im->view : vk::white_texture().view;
        ii[i].sampler = vk_post_sampler(i != 0, i == 5 && ok && im->mip_levels > 1);
        ii[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    VkWriteDescriptorSet wr[7]{};
    for (uint32_t i = 0; i < 7; ++i) {
        wr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr[i].dstSet = set;
        wr[i].dstBinding = i;
        wr[i].descriptorCount = 1;
        wr[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        if (i == 0) wr[i].pBufferInfo = &bi;
        else wr[i].pImageInfo = &ii[i - 1];
    }
    vkUpdateDescriptorSets(vk::device(), 7, wr, 0, nullptr);
    vk::ensure_rendering();
    const VkCommandBuffer cb = vk::cmd();
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vp.layout, 0, 1, &set, 0, nullptr);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vk::pop_target();
}
// the pyramid's levels 1.. from level 0 (glGenerateMipmap's: each level the one above it halved, a linear filter)
void vk_post_mips(vk::GpuImage& img) {
    vk::end_rendering();
    vk::transition_image(vk::cmd(), img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const VkCommandBuffer cb = vk::cmd();
    auto barrier = [&](uint32_t level, VkImageLayout from, VkImageLayout to) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = img.image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        prof::count(prof::kCntBarrier);  // (M41)
    };
    // (from the layout level 0 was drawn in: its texels kept)
    for (uint32_t l = 1; l < img.mip_levels; ++l) {
        barrier(l - 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkImageBlit r{};
        r.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l - 1, 0, 1};
        r.srcOffsets[1] = {std::max(1, static_cast<int>(img.width >> (l - 1))), std::max(1, static_cast<int>(img.height >> (l - 1))), 1};
        r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1};
        r.dstOffsets[1] = {std::max(1, static_cast<int>(img.width >> l)), std::max(1, static_cast<int>(img.height >> l)), 1};
        vkCmdBlitImage(cb, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r, VK_FILTER_LINEAR);
        barrier(l - 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    }
    vk::transition_image(cb, img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

template <typename F>
void vk_post_cs_draw(int prog, vk::GpuImage& target, uint32_t gx, uint32_t gy, const VkPostIn& in, F&& fill) {
    vk::end_rendering();
    const VkCommandBuffer cb = vk::cmd();
    vk::GpuImage* pending[4]{};
    int np = 0;
    for (int i = 0; i < 4; ++i) {
        vk::GpuImage* im = in.img[i];
        if (im != nullptr && im != &target && im->image != VK_NULL_HANDLE && im->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            pending[np++] = im;
    }
    for (int i = 0; i < np - 1; ++i) vk::transition_image(cb, *pending[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (np > 0 && target.layout != VK_IMAGE_LAYOUT_GENERAL)
        vk::transition_pair(cb, *pending[np - 1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, target, VK_IMAGE_LAYOUT_GENERAL);
    else {
        if (np > 0) vk::transition_image(cb, *pending[np - 1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (target.layout != VK_IMAGE_LAYOUT_GENERAL) vk::transition_image(cb, target, VK_IMAGE_LAYOUT_GENERAL);
    }
    const vk::RingAlloc ra = vk::alloc_ring(vk::shaders::ubo::kPost_size, 256);
    std::memset(ra.ptr, 0, vk::shaders::ubo::kPost_size);
    fill(static_cast<uint8_t*>(ra.ptr));
    const VkDescriptorSet set = vk::alloc_descriptor_set(g_vp.cs_set);
    const VkDescriptorBufferInfo bi{ra.buffer, ra.offset, vk::shaders::ubo::kPost_size};
    VkDescriptorImageInfo ii[4]{};
    for (int i = 0; i < 4; ++i) {
        vk::GpuImage* im = in.img[i];
        const bool ok = im != nullptr && im != &target && im->image != VK_NULL_HANDLE;
        ii[i].imageView = ok ? im->view : vk::white_texture().view;
        ii[i].sampler = vk_post_sampler(i != 0, false);
        ii[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    const VkDescriptorImageInfo out_ii{VK_NULL_HANDLE, target.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet wr[6]{};
    for (uint32_t i = 0; i < 6; ++i) {
        wr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr[i].dstSet = set;
        wr[i].dstBinding = i;
        wr[i].descriptorCount = 1;
        wr[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : i == 5 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        if (i == 0) wr[i].pBufferInfo = &bi;
        else if (i == 5) wr[i].pImageInfo = &out_ii;
        else wr[i].pImageInfo = &ii[i - 1];
    }
    vkUpdateDescriptorSets(vk::device(), 6, wr, 0, nullptr);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vp.cs_pipes[prog]);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vp.cs_layout, 0, 1, &set, 0, nullptr);
    vkCmdDispatch(cb, gx, gy, 1);
}

// orig: (none) (M23) lighting_post_pass's Vulkan form: the same decisions, sizes and uniforms
void vk_post_pass(const PostTarget& t, const RenderView& v) {
    if (t.vk_page < 0 || !vk_post_init()) return;
    vk::GpuImage* tc = gs::vk_rt_color(static_cast<uint32_t>(t.vk_page));
    vk::GpuImage* td = gs::vk_rt_depth(static_cast<uint32_t>(t.vk_page));
    if (tc == nullptr || td == nullptr) return;
    const int w = static_cast<int>(tc->width), h = static_cast<int>(tc->height);
    if (w <= 0 || h <= 0) return;
    ++g_post.frames;
    VkPost& P = g_vp;
    const int fmode = post_fast_mode();
    const bool fast = fmode != 0 && vk::has_post_storage() && P.cs_ok;
    const bool cmp = fast && fmode == 2;
    bool half = false;
    const int mode = g.set.ao != 0 ? ao_mode(g.set.ao, &half) : 0;
    const bool other = mode >= 2;
    if (P.w != w || P.h != h) {
        P.w = w, P.h = h;
        if (!fast || cmp) {
            vk::destroy_image(P.color);
            vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, P.color);
            vk::destroy_image(P.depth);
            vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_D32_SFLOAT,
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, P.depth);
        } else {
            vk::destroy_image(P.color);
            vk::destroy_image(P.depth);
        }
        if (cmp) vk_post_image(P.cmp_c, VK_FORMAT_R8G8B8A8_UNORM, w, h, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        else vk::destroy_image(P.cmp_c);
        P.aw = 0;
        P.rw = std::max(1, w / 4), P.rh = std::max(1, h / 4);
        vk_post_image(P.mask, VK_FORMAT_R16G16B16A16_SFLOAT, P.rw, P.rh);
        vk_post_image(P.rays, VK_FORMAT_R16G16B16A16_SFLOAT, P.rw, P.rh);
    }
    const int aw = half ? std::max(1, w / 2) : w, ah = half ? std::max(1, h / 2) : h;
    if (P.aw != aw || P.ah != ah) {
        P.aw = aw, P.ah = ah;
        vk_post_image(P.ao, VK_FORMAT_R8_UNORM, aw, ah);
    }
    int sc[4];
    const bool sc_on = vk::get_scissor(sc);
    int vp[4];
    vk::get_viewport(vp);
    gs::vk_unbind();
    if (fast && !cmp) {
        // (M50) Zero-copy: keep tc and td in place in SHADER_READ_ONLY_OPTIMAL; lighting_vk_post_depth returns td directly.
        vk::transition_pair(vk::cmd(), *tc, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, *td, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        P.dzero = true;
        ++g_vp_fast_frames;
    } else {
        const int cz = prof::detail_on() ? prof::begin(prof::kGpuPostCopy) : -1;  // (M41)
        vk::copy_image(*tc, 0, 0, P.color, 0, 0, w, h, VK_IMAGE_ASPECT_COLOR_BIT,
                       cmp ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (cmp)
            vk::copy_image(*tc, 0, 0, P.cmp_c, 0, 0, w, h, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        vk::copy_image(*td, 0, 0, P.depth, 0, 0, w, h, VK_IMAGE_ASPECT_DEPTH_BIT,
                       cmp ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        prof::end(cz);
        P.dzero = cmp;
    }
    P.dpage = t.vk_page;  // (M41: the depth kept for the ambient particles after this pass)
    P.dframe = vk::frame_number();
    namespace U = vk::shaders::ubo;
    const float fx = g_focal[0] > 0.0f ? g_focal[0] : 256.0f / v.tx, fy = g_focal[1] > 0.0f ? g_focal[1] : 208.0f / v.ty;
    auto common = [&](uint8_t* b) {  // (post_uniforms')
        const float gs4[4] = {t.lw, t.lh, t.xyoff[0], t.xyoff[1]}, scr[4] = {v.offx, v.offy, fx, fy}, z[3] = {t.zscale, g_zab[0], g_zab[1]};
        std::memcpy(b + U::kPost_uGs, gs4, 16);
        std::memcpy(b + U::kPost_uScr, scr, 16);
        std::memcpy(b + U::kPost_uZ, z, 12);
    };
    auto f4 = [](uint8_t* b, uint32_t o, float x, float y, float z, float w4) {
        const float a[4] = {x, y, z, w4};
        std::memcpy(b + o, a, 16);
    };
    VkPostIn in;
    in.img[0] = (fast && P.dzero) ? td : &P.depth;
    in.img[1] = (fast && !cmp) ? tc : (fast ? tc : &P.color);
    in.img[2] = &P.ao;
    in.img[3] = &P.rays;
    vk::GpuImage* ao_final = &P.ao;  // (unit + 2 as the picture takes it)
    const int ao_zone = mode != 0 ? prof::begin(prof::kGpuPostAo) : -1;  // (M34: the occlusion's GPU time)
    if (mode == 1) {
        vk_post_draw(kVpAo, P.ao, VK_NULL_HANDLE, aw, ah, 0xf, in, common);
    } else if (other) {
        static const float kRadius[6] = {0.0f, 1.5f, 1.5f, 3.0f, 3.0f, 2.5f}, kStrength[6] = {0.0f, 1.0f, 1.2f, 2.0f, 2.5f, 2.8f};
        const float strength = kStrength[mode] * static_cast<float>(g.set.ao_intensity) / 100.0f;
        if (mode == 5) {
            const int levels = mxao_levels(aw, ah), pw = std::max(1, aw / 2), ph = std::max(1, ah / 2), plevels = std::max(1, levels - 1);
            if (P.pw != pw || P.ph != ph || P.pyr.image == VK_NULL_HANDLE) {
                P.pw = pw, P.ph = ph, P.plevels = plevels;
                if (P.pyr0 != VK_NULL_HANDLE) {  // (its view freed with the image: the frames using it done first)
                    vk::wait_idle();
                    vkDestroyImageView(vk::device(), P.pyr0, nullptr);
                    P.pyr0 = VK_NULL_HANDLE;
                }
                vk_post_image(P.pyr, VK_FORMAT_R16G16B16A16_SFLOAT, pw, ph, static_cast<uint32_t>(plevels), VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
                VkImageViewCreateInfo ci{};
                ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
                ci.image = P.pyr.image;
                ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
                ci.format = P.pyr.format;
                ci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                vkCreateImageView(vk::device(), &ci, nullptr, &P.pyr0);
            }
            auto mx = [&](uint8_t* b) {
                common(b);
                f4(b, U::kPost_uParam, kRadius[5], strength, 0.3f, 5.0f);
                f4(b, U::kPost_uParam2, 0.0f, static_cast<float>(levels - 1), 1.0f / static_cast<float>(aw), 1.0f / static_cast<float>(ah));
                f4(b, U::kPost_uLin, 0.0f, 0.0f, static_cast<float>(aw), static_cast<float>(ah));
            };
            in.img[5] = nullptr;  // (the pyramid's pass: not sampling itself)
            const int pz = prof::detail_on() ? prof::begin(prof::kGpuAoPyr) : -1;  // (M41)
            vk_post_draw(kVpMxPyr, P.pyr, P.pyr0, pw, ph, 0xf, in, mx);
            if (plevels > 1) vk_post_mips(P.pyr);
            prof::end(pz);
            in.img[5] = &P.pyr;
            vk_post_draw(kVpMxAo, P.ao, VK_NULL_HANDLE, aw, ah, 0xf, in, mx);
        } else {
            vk_post_draw(kVpAoModes, P.ao, VK_NULL_HANDLE, aw, ah, 0xf, in, [&](uint8_t* b) {
                common(b);
                f4(b, U::kPost_uParam, kRadius[mode], strength, 0.02f, static_cast<float>(mode));
            });
        }
        if (P.bw != w || P.bh != h) {
            P.bw = w, P.bh = h;
            vk_post_image(P.b, VK_FORMAT_R8_UNORM, w, h, 1, fast ? VK_IMAGE_USAGE_STORAGE_BIT : 0);
            if (!fast || cmp) vk_post_image(P.c, VK_FORMAT_R8_UNORM, w, h);
            else vk::destroy_image(P.c);
        }
        if (fast && !cmp) {
            in.img[2] = &P.ao;
            const int bz = prof::detail_on() ? prof::begin(prof::kGpuAoBlur) : -1;  // (M41)
            vk_post_cs_draw(kVpCsBlurH, P.b, static_cast<uint32_t>((w + 31) / 32), static_cast<uint32_t>((h + 3) / 4), in, [&](uint8_t* b) {
                common(b);
                const float tx[2] = {1.0f / static_cast<float>(aw), 0.0f};
                std::memcpy(b + U::kPost_uTexel, tx, 8);
            });
            prof::end(bz);
            ao_final = &P.b;
        } else {
            VkPostIn leg_in = in;
            if (cmp) leg_in.img[0] = &P.depth, leg_in.img[1] = &P.color;
            leg_in.img[2] = &P.ao;
            const int bz = prof::detail_on() ? prof::begin(prof::kGpuAoBlur) : -1;  // (M41)
            vk_post_draw(kVpBlurSep, P.b, VK_NULL_HANDLE, w, h, 0xf, leg_in, [&](uint8_t* b) {
                common(b);
                const float tx[2] = {1.0f / static_cast<float>(aw), 0.0f};
                std::memcpy(b + U::kPost_uTexel, tx, 8);
            });
            leg_in.img[2] = &P.b;
            vk_post_draw(kVpBlurSep, P.c, VK_NULL_HANDLE, w, h, 0xf, leg_in, [&](uint8_t* b) {
                common(b);
                const float tx[2] = {0.0f, 1.0f / static_cast<float>(h)};
                std::memcpy(b + U::kPost_uTexel, tx, 8);
            });
            prof::end(bz);
            ao_final = &P.c;
        }
    }
    prof::end(ao_zone);
    in.img[2] = ao_final;
    bool rays = g.set.rays != 0 && !g_look.sun_rays_off && g.sun_k > 0.01f;
    float sun_uv[2] = {0, 0};
    if (rays) {
        float vv[3];
        for (int r = 0; r < 3; ++r) vv[r] = v.rot[0][r] * g.sun.x + v.rot[1][r] * g.sun.y + v.rot[2][r] * g.sun.z;
        rays = vv[2] > 0.05f;
        if (rays) {
            sun_uv[0] = (v.offx + fx * vv[0] / vv[2] - t.xyoff[0]) / t.lw;
            sun_uv[1] = (v.offy + fy * vv[1] / vv[2] - t.xyoff[1]) / t.lh;
        }
    }
    static const int kTaps[4] = {0, 24, 32, 48};
    static const float kGain[4] = {0, 3.5f, 5.0f, 7.0f}, kMax[4] = {0, 0.28f, 0.36f, 0.45f};
    const int rs = std::clamp(g.set.rays, 0, 3);
    const int rz = rays && prof::detail_on() ? prof::begin(prof::kGpuPostRays) : -1;  // (M41)
    if (rays) {
        in.img[3] = nullptr;
        vk_post_draw(kVpRaysMask, P.mask, VK_NULL_HANDLE, P.rw, P.rh, 0xf, in, [&](uint8_t* b) {
            common(b);
            f4(b, U::kPost_uSun, sun_uv[0], sun_uv[1], 0.6f, 1.0f);
            const float tint[3] = {std::min(1.0f, g.key[0]), std::min(1.0f, g.key[1]), std::min(1.0f, g.key[2])};
            std::memcpy(b + U::kPost_uTint, tint, 12);
        });
        in.img[4] = &P.mask;
        vk_post_draw(kVpRaysBlur, P.rays, VK_NULL_HANDLE, P.rw, P.rh, 0xf, in, [&](uint8_t* b) {
            common(b);
            f4(b, U::kPost_uSun, sun_uv[0], sun_uv[1], 0.6f, 1.0f);
            const int32_t taps = kTaps[rs];
            std::memcpy(b + U::kPost_uTaps, &taps, 4);
        });
        in.img[4] = nullptr;
    }
    prof::end(rz);
    in.img[3] = &P.rays;
    in.img[5] = nullptr;
    auto fill_comp = [&](uint8_t* b) {
        common(b);
        f4(b, U::kPost_uMode, mode == 1 ? 1.0f : other ? 2.0f : 0.0f, other ? 1.0f : static_cast<float>(g.set.ao_intensity) / 100.0f,
           rays ? 1.0f : 0.0f, kGain[rs] * g_look.sun_rays_strength * g.sun_k);
        const float mx = kMax[rs];
        std::memcpy(b + U::kPost_uRaysMax, &mx, 4);
    };
    if (fast && !cmp) {
        if (other) {
            vk_post_cs_draw(kVpCsCompBlur, *tc, static_cast<uint32_t>((w + 7) / 8), static_cast<uint32_t>((h + 31) / 32), in, fill_comp);
        } else {
            vk_post_cs_draw(kVpCsComp, *tc, static_cast<uint32_t>((w + 15) / 16), static_cast<uint32_t>((h + 15) / 16), in, fill_comp);
        }
        vk::transition_image(vk::cmd(), *tc, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    } else if (cmp) {
        // Legacy reference result into P.cmp_c from P.depth / P.color / P.c (or P.ao)
        VkPostIn leg_in = in;
        leg_in.img[0] = &P.depth;
        leg_in.img[1] = &P.color;
        vk_post_draw(kVpComp, P.cmp_c, VK_NULL_HANDLE, w, h, VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT, leg_in,
                     fill_comp);
        // Fast compute result into *tc from *td / P.ao / P.rays
        if (other) {
            in.img[2] = &P.ao;
            vk_post_cs_draw(kVpCsBlurH, P.b, static_cast<uint32_t>((w + 31) / 32), static_cast<uint32_t>((h + 3) / 4), in, [&](uint8_t* b) {
                common(b);
                const float tx[2] = {1.0f / static_cast<float>(aw), 0.0f};
                std::memcpy(b + U::kPost_uTexel, tx, 8);
            });
            in.img[2] = &P.b;
            vk_post_cs_draw(kVpCsCompBlur, *tc, static_cast<uint32_t>((w + 7) / 8), static_cast<uint32_t>((h + 31) / 32), in, fill_comp);
        } else {
            vk_post_cs_draw(kVpCsComp, *tc, static_cast<uint32_t>((w + 15) / 16), static_cast<uint32_t>((h + 15) / 16), in, fill_comp);
        }
        vk::end_rendering();
        const VkDescriptorSet cset = vk::alloc_descriptor_set(P.cmp_set);
        const VkDescriptorImageInfo ia{VK_NULL_HANDLE, tc->view, VK_IMAGE_LAYOUT_GENERAL};
        const VkDescriptorImageInfo ib{VK_NULL_HANDLE, P.cmp_c.view, VK_IMAGE_LAYOUT_GENERAL};
        const VkDescriptorBufferInfo cbi{P.cmp_buf.buffer, 0, 16};
        VkWriteDescriptorSet cwr[3]{};
        for (uint32_t i = 0; i < 3; ++i) {
            cwr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            cwr[i].dstSet = cset;
            cwr[i].dstBinding = i;
            cwr[i].descriptorCount = 1;
            cwr[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            if (i == 0) cwr[i].pImageInfo = &ia;
            else if (i == 1) cwr[i].pImageInfo = &ib;
            else cwr[i].pBufferInfo = &cbi;
        }
        vkUpdateDescriptorSets(vk::device(), 3, cwr, 0, nullptr);
        vk::submit_immediate([&](VkCommandBuffer cb) {
            vk::transition_pair(cb, *tc, VK_IMAGE_LAYOUT_GENERAL, P.cmp_c, VK_IMAGE_LAYOUT_GENERAL);
            vkCmdFillBuffer(cb, P.cmp_buf.buffer, 0, 16, 0u);
            const VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                                     VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
                                 &mb, 0, nullptr, 0, nullptr);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, P.cmp_pipe);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, P.cmp_layout, 0, 1, &cset, 0, nullptr);
            vkCmdDispatch(cb, static_cast<uint32_t>((w + 15) / 16), static_cast<uint32_t>((h + 15) / 16), 1);
            const VkMemoryBarrier rb{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &rb, 0, nullptr, 0, nullptr);
            vk::transition_image(cb, *tc, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        });
        const VkMappedMemoryRange mr{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, P.cmp_buf.memory, 0, VK_WHOLE_SIZE};
        vkInvalidateMappedMemoryRanges(vk::device(), 1, &mr);
        uint32_t cnt[4] = {};
        std::memcpy(cnt, P.cmp_buf.mapped, sizeof cnt);
        ++g_vp_cmp_frames;
        g_vp_cmp_pixels += cnt[0];
        g_vp_cmp_diff += cnt[1];
        g_vp_cmp_gt1 += cnt[2];
        g_vp_cmp_max_lsb = std::max<uint64_t>(g_vp_cmp_max_lsb, cnt[3]);
    } else {
        // the picture over the target's colour (its alpha kept)
        vk_post_draw(kVpComp, *tc, VK_NULL_HANDLE, w, h, VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT, in,
                     fill_comp);
    }
    vk::set_viewport(vp[0], vp[1], vp[2], vp[3]);
    vk::set_scissor(sc_on, sc[0], sc[1], sc[2], sc[3]);
}
}  // namespace

void lighting_vk_post_depth_forget() { g_vp.dpage = -1; }
void* lighting_vk_post_depth(int vk_page, int w, int h) {
    const VkPost& P = g_vp;
    if (vk_page < 0 || P.dpage != vk_page || P.dframe != vk::frame_number() || P.w != w || P.h != h) return nullptr;
    if (P.dzero) {
        vk::GpuImage* td = gs::vk_rt_depth(static_cast<uint32_t>(vk_page));
        if (td == nullptr || td->image == VK_NULL_HANDLE || static_cast<int>(td->width) != w || static_cast<int>(td->height) != h ||
            td->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            return nullptr;
        return td;
    }
    if (P.depth.image == VK_NULL_HANDLE || P.depth.layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return nullptr;
    return const_cast<vk::GpuImage*>(&P.depth);
}

void lighting_post_pass(const PostTarget& t, const RenderView& v) {
    if (vk::is_active()) {  // (M23)
        if (lighting_post_wanted() && t.fbo != 0) vk_post_pass(t, v);
        return;
    }
    if (!lighting_post_wanted() || t.fbo == 0 || !post_init()) return;
    // the target's colour texture and size
    GLint type = 0, name = 0;
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &type);
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &name);
    if (type != GL_TEXTURE || name == 0) return;
    GLint dtype = 0;
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &dtype);
    if (dtype == GL_NONE) return;
    GLint w = 0, h = 0;
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(name));
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
    if (w <= 0 || h <= 0) return;
    ++g_post.frames;
    Post& P = g_post;
    bool half = false;
    const int mode = g.set.ao != 0 ? ao_mode(g.set.ao, &half) : 0;
    const bool other = mode >= 2 && post_init_modes();  // (M18: rac1's other modes; SSAO as before)
    if (P.w != w || P.h != h) {
        P.w = w, P.h = h;
        glActiveTexture(GL_TEXTURE0 + kPostUnit);
        tex2d(P.color, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, w, h, GL_LINEAR);
        tex2d(P.depth, GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, w, h, GL_NEAREST);
        if (P.fbo_copy == 0) glGenFramebuffers(1, &P.fbo_copy);
        glBindFramebuffer(GL_FRAMEBUFFER, P.fbo_copy);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, P.color, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, P.depth, 0);
        P.aw = 0;
        P.rw = std::max(1, w / 4), P.rh = std::max(1, h / 4);
        tex2d(P.mask_tex, GL_RGBA16F, GL_RGBA, GL_FLOAT, P.rw, P.rh, GL_LINEAR);
        fbo_color(P.fbo_mask, P.mask_tex);
        tex2d(P.rays_tex, GL_RGBA16F, GL_RGBA, GL_FLOAT, P.rw, P.rh, GL_LINEAR);
        fbo_color(P.fbo_rays, P.rays_tex);
    }
    const int aw = half ? std::max(1, w / 2) : w, ah = half ? std::max(1, h / 2) : h;
    if (P.aw != aw || P.ah != ah) {
        P.aw = aw, P.ah = ah;
        glActiveTexture(GL_TEXTURE0 + kPostUnit + 2);
        tex2d(P.ao_tex, GL_R8, GL_RED, GL_UNSIGNED_BYTE, aw, ah, GL_LINEAR);
        fbo_color(P.fbo_ao, P.ao_tex);
    }
    // the colour and the depth copied (the depth is a renderbuffer: blitted into a texture)
    glBindFramebuffer(GL_READ_FRAMEBUFFER, t.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, P.fbo_copy);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glBindVertexArray(P.vao);
    glActiveTexture(GL_TEXTURE0 + kPostUnit);
    glBindTexture(GL_TEXTURE_2D, P.color);
    glActiveTexture(GL_TEXTURE0 + kPostUnit + 1);
    glBindTexture(GL_TEXTURE_2D, P.depth);
    glActiveTexture(GL_TEXTURE0 + kPostUnit + 2);
    glBindTexture(GL_TEXTURE_2D, P.ao_tex);
    glActiveTexture(GL_TEXTURE0 + kPostUnit + 3);
    glBindTexture(GL_TEXTURE_2D, P.rays_tex);
    const int ao_zone = mode != 0 ? prof::begin(prof::kGpuPostAo) : -1;  // (M34: the occlusion's GPU time)
    if (mode == 1) {
        glBindFramebuffer(GL_FRAMEBUFFER, P.fbo_ao);
        glViewport(0, 0, aw, ah);
        post_uniforms(P.ao, t, v, aw, ah);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    } else if (other) {
        // rac1's radius (units) and strength per mode (2 SSAO+, 3 HBAO, 4 GTAO, 5 MXAO), the strength times AO Intensity; the bias
        // along the normal 0.02 (MXAO's: the cosine to the smooth normal, 0.3)
        static const float kRadius[6] = {0.0f, 1.5f, 1.5f, 3.0f, 3.0f, 2.5f}, kStrength[6] = {0.0f, 1.0f, 1.2f, 2.0f, 2.5f, 2.8f};
        const float strength = kStrength[mode] * static_cast<float>(g.set.ao_intensity) / 100.0f;
        glBindFramebuffer(GL_FRAMEBUFFER, P.fbo_ao);
        glViewport(0, 0, aw, ah);
        if (mode == 5) {
            const int levels = mxao_levels(aw, ah), pw = std::max(1, aw / 2), ph = std::max(1, ah / 2), plevels = std::max(1, levels - 1);
            glActiveTexture(GL_TEXTURE0 + kPostUnit + 4);
            if (P.pw != pw || P.ph != ph || P.p_tex == 0) {
                P.pw = pw, P.ph = ph, P.plevels = plevels;
                if (P.p_tex != 0) glDeleteTextures(1, &P.p_tex);
                glGenTextures(1, &P.p_tex);
                glBindTexture(GL_TEXTURE_2D, P.p_tex);
                for (int l = 0; l < plevels; ++l)
                    glTexImage2D(GL_TEXTURE_2D, l, GL_RGBA16F, std::max(1, pw >> l), std::max(1, ph >> l), 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, plevels - 1);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                fbo_color(P.fbo_p, P.p_tex);
            }
            glBindTexture(GL_TEXTURE_2D, P.p_tex);
            auto mx_uniforms = [&](GLuint prog) {
                post_uniforms(prog, t, v, aw, ah);
                glUniform1i(glGetUniformLocation(prog, "uPyr"), kPostUnit + 4);
                glUniform4f(glGetUniformLocation(prog, "uParam"), kRadius[5], strength, 0.3f, 5.0f);
                glUniform4f(glGetUniformLocation(prog, "uParam2"), 0.0f, static_cast<float>(levels - 1), 1.0f / static_cast<float>(aw), 1.0f / static_cast<float>(ah));
                glUniform4f(glGetUniformLocation(prog, "uLin"), 0.0f, 0.0f, static_cast<float>(aw), static_cast<float>(ah));
            };
            // the pyramid's level 1 (its texel the average of level 0's 2 x 2), its mips, then the occlusion
            glBindFramebuffer(GL_FRAMEBUFFER, P.fbo_p);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, P.p_tex, 0);
            glViewport(0, 0, pw, ph);
            mx_uniforms(P.mx_pyr);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glActiveTexture(GL_TEXTURE0 + kPostUnit + 4);
            if (plevels > 1) glGenerateMipmap(GL_TEXTURE_2D);
            glBindFramebuffer(GL_FRAMEBUFFER, P.fbo_ao);
            glViewport(0, 0, aw, ah);
            mx_uniforms(P.mx_ao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        } else {
            post_uniforms(P.ao_modes, t, v, aw, ah);
            glUniform4f(glGetUniformLocation(P.ao_modes, "uParam"), kRadius[mode], strength, 0.02f, static_cast<float>(mode));
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        // the separable blur: horizontal into b (the target's size), vertical into c, which the picture takes
        if (P.bw != w || P.bh != h) {
            P.bw = w, P.bh = h;
            glActiveTexture(GL_TEXTURE0 + kPostUnit + 4);
            tex2d(P.b_tex, GL_R8, GL_RED, GL_UNSIGNED_BYTE, w, h, GL_LINEAR);
            fbo_color(P.fbo_b, P.b_tex);
            tex2d(P.c_tex, GL_R8, GL_RED, GL_UNSIGNED_BYTE, w, h, GL_LINEAR);
            fbo_color(P.fbo_c, P.c_tex);
        }
        glViewport(0, 0, w, h);
        glActiveTexture(GL_TEXTURE0 + kPostUnit + 2);
        glBindTexture(GL_TEXTURE_2D, P.ao_tex);
        glBindFramebuffer(GL_FRAMEBUFFER, P.fbo_b);
        post_uniforms(P.blur_sep, t, v, w, h);
        glUniform2f(glGetUniformLocation(P.blur_sep, "uTexel"), 1.0f / static_cast<float>(aw), 0.0f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindTexture(GL_TEXTURE_2D, P.b_tex);
        glBindFramebuffer(GL_FRAMEBUFFER, P.fbo_c);
        glUniform2f(glGetUniformLocation(P.blur_sep, "uTexel"), 0.0f, 1.0f / static_cast<float>(h));
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindTexture(GL_TEXTURE_2D, P.c_tex);  // (unit + 2: the picture's uAo)
    }
    prof::end(ao_zone);
    // the rays: the sun's place on the screen (in front of the camera only)
    bool rays = g.set.rays != 0 && !g_look.sun_rays_off && g.sun_k > 0.01f;
    float sun_uv[2] = {0, 0};
    if (rays) {
        float vv[3];
        for (int r = 0; r < 3; ++r) vv[r] = v.rot[0][r] * g.sun.x + v.rot[1][r] * g.sun.y + v.rot[2][r] * g.sun.z;
        const float fx = g_focal[0] > 0.0f ? g_focal[0] : 256.0f / v.tx, fy = g_focal[1] > 0.0f ? g_focal[1] : 208.0f / v.ty;
        rays = vv[2] > 0.05f;
        if (rays) {
            sun_uv[0] = (v.offx + fx * vv[0] / vv[2] - t.xyoff[0]) / t.lw;
            sun_uv[1] = (v.offy + fy * vv[1] / vv[2] - t.xyoff[1]) / t.lh;
        }
    }
    static const int kTaps[4] = {0, 24, 32, 48};
    static const float kGain[4] = {0, 3.5f, 5.0f, 7.0f}, kMax[4] = {0, 0.28f, 0.36f, 0.45f};
    const int rs = std::clamp(g.set.rays, 0, 3);
    if (rays) {
        glActiveTexture(GL_TEXTURE0 + kPostUnit + 3);
        glBindTexture(GL_TEXTURE_2D, P.mask_tex);
        glBindFramebuffer(GL_FRAMEBUFFER, P.fbo_mask);
        glViewport(0, 0, P.rw, P.rh);
        post_uniforms(P.mask, t, v, P.rw, P.rh);
        glUniform4f(glGetUniformLocation(P.mask, "uSun"), sun_uv[0], sun_uv[1], 0.6f, 1.0f);
        glUniform3f(glGetUniformLocation(P.mask, "uTint"), std::min(1.0f, g.key[0]), std::min(1.0f, g.key[1]), std::min(1.0f, g.key[2]));
        glActiveTexture(GL_TEXTURE0 + kPostUnit + 3);
        glBindTexture(GL_TEXTURE_2D, P.rays_tex);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindTexture(GL_TEXTURE_2D, P.mask_tex);
        glBindFramebuffer(GL_FRAMEBUFFER, P.fbo_rays);
        post_uniforms(P.blur, t, v, P.rw, P.rh);
        glUniform4f(glGetUniformLocation(P.blur, "uSun"), sun_uv[0], sun_uv[1], 0.6f, 1.0f);
        glUniform1i(glGetUniformLocation(P.blur, "uTaps"), kTaps[rs]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindTexture(GL_TEXTURE_2D, P.rays_tex);
    }
    // the picture: drawn over the target's colour (its alpha kept: the frame's alpha the GS's blending reads)
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glViewport(0, 0, w, h);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    post_uniforms(P.comp, t, v, w, h);
    glUniform4f(glGetUniformLocation(P.comp, "uMode"), mode == 1 ? 1.0f : other ? 2.0f : 0.0f, other ? 1.0f : static_cast<float>(g.set.ao_intensity) / 100.0f, rays ? 1.0f : 0.0f, kGain[rs] * g_look.sun_rays_strength * g.sun_k);
    glUniform1f(glGetUniformLocation(P.comp, "uRaysMax"), kMax[rs]);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    // (M43, testing: with RAC3_FBHASH_REF or RAC3_INTER_AT) the picture the post pass leaves copied on the GPU every frame (no read back):
    // lighting_debug_hash reads it at a frame whose picture differs
    static const bool s_snap = std::getenv("RAC3_FBHASH_REF") != nullptr || std::getenv("RAC3_INTER_AT") != nullptr;
    if (s_snap) {
        if (g_post_snap.w != w || g_post_snap.h != h) {
            g_post_snap.w = w, g_post_snap.h = h;
            glActiveTexture(GL_TEXTURE0 + kPostUnit + 5);
            tex2d(g_post_snap.tex, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, w, h, GL_NEAREST);
            fbo_color(g_post_snap.fbo, g_post_snap.tex);
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, t.fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_post_snap.fbo);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    }
    static const bool s_hash = std::getenv("RAC3_POST_HASH") != nullptr;  // (testing, M28b: the post pass's textures hashed, a line a frame)
    if (s_hash) {
        auto th = [](GLuint tex, GLenum fmt, GLenum type, int bpp, int lw, int lh, int level) -> unsigned long long {
            if (tex == 0 || lw <= 0 || lh <= 0) return 0;
            std::vector<uint8_t> b(static_cast<size_t>(lw) * lh * bpp);
            glBindTexture(GL_TEXTURE_2D, tex);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glGetTexImage(GL_TEXTURE_2D, level, fmt, type, b.data());
            uint64_t h = 0xcbf29ce484222325ull;
            for (uint8_t c : b) h = (h ^ c) * 0x100000001b3ull;
            return static_cast<unsigned long long>(h);
        };
        glActiveTexture(GL_TEXTURE0 + kPostUnit + 5);
        std::fprintf(stderr, "[posthash] %llu %dx%d a %dx%d color %016llx depth %016llx pyr %016llx ao %016llx b %016llx c %016llx mask %016llx rays %016llx\n",
                     static_cast<unsigned long long>(P.frames), w, h, aw, ah, th(P.color, GL_RGBA, GL_UNSIGNED_BYTE, 4, w, h, 0),
                     th(P.depth, GL_DEPTH_COMPONENT, GL_FLOAT, 4, w, h, 0), th(P.p_tex, GL_RGBA, GL_HALF_FLOAT, 8, P.pw, P.ph, 0),
                     th(P.ao_tex, GL_RED, GL_UNSIGNED_BYTE, 1, aw, ah, 0), th(P.b_tex, GL_RED, GL_UNSIGNED_BYTE, 1, w, h, 0), th(P.c_tex, GL_RED, GL_UNSIGNED_BYTE, 1, w, h, 0),
                     th(P.mask_tex, GL_RGBA, GL_FLOAT, 16, P.rw, P.rh, 0), th(P.rays_tex, GL_RGBA, GL_FLOAT, 16, P.rw, P.rh, 0));
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glBindVertexArray(0);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_SCISSOR_TEST);
}

// orig: (none) (M43, testing) see mrp_lighting.h
void lighting_debug_hash(uint64_t frame) {
    if (vk::is_active()) return;
    GLint rfb = 0, at = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfb);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &at);
    glActiveTexture(GL_TEXTURE0 + kPostUnit + 5);
    GLint tb = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tb);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    auto mix = [](const std::vector<uint8_t>& b) {
        uint64_t h = 0xcbf29ce484222325ull;
        for (uint8_t c : b) h = (h ^ c) * 0x100000001b3ull;
        return static_cast<unsigned long long>(h);
    };
    auto th = [&](GLuint tex, GLenum fmt, GLenum type, int bpp, int lw, int lh, int level) -> unsigned long long {
        if (tex == 0 || lw <= 0 || lh <= 0) return 0;
        std::vector<uint8_t> b(static_cast<size_t>(lw) * lh * bpp);
        glBindTexture(GL_TEXTURE_2D, tex);
        glGetTexImage(GL_TEXTURE_2D, level, fmt, type, b.data());
        return mix(b);
    };
    const Post& P = g_post;
    std::string l;
    char t[64];
    auto add = [&](const char* n, unsigned long long h) {
        std::snprintf(t, sizeof t, " %s %016llx", n, h);
        l += t;
    };
    add("color", th(P.color, GL_RGBA, GL_UNSIGNED_BYTE, 4, P.w, P.h, 0));
    add("depth", th(P.depth, GL_DEPTH_COMPONENT, GL_FLOAT, 4, P.w, P.h, 0));
    for (int lv = 0; lv < P.plevels; ++lv) {
        std::snprintf(t, sizeof t, "pyr%d", lv);
        const std::string n = t;
        add(n.c_str(), th(P.p_tex, GL_RGBA, GL_HALF_FLOAT, 8, std::max(1, P.pw >> lv), std::max(1, P.ph >> lv), lv));
    }
    add("ao", th(P.ao_tex, GL_RED, GL_UNSIGNED_BYTE, 1, P.aw, P.ah, 0));
    add("b", th(P.b_tex, GL_RED, GL_UNSIGNED_BYTE, 1, P.bw, P.bh, 0));
    add("c", th(P.c_tex, GL_RED, GL_UNSIGNED_BYTE, 1, P.bw, P.bh, 0));
    add("mask", th(P.mask_tex, GL_RGBA, GL_FLOAT, 16, P.rw, P.rh, 0));
    add("rays", th(P.rays_tex, GL_RGBA, GL_FLOAT, 16, P.rw, P.rh, 0));
    add("post", th(g_post_snap.tex, GL_RGBA, GL_UNSIGNED_BYTE, 4, g_post_snap.w, g_post_snap.h, 0));
    if (g.map != 0 && g.res > 0) {  // (the cascades, a layer at a time through a framebuffer of their own)
        static GLuint fbo = 0;
        if (fbo == 0) glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        std::vector<uint8_t> b(static_cast<size_t>(g.res) * g.res * 4);
        for (int k = 0; k < kCascades; ++k) {
            glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, g.map, 0, k);
            glReadPixels(0, 0, g.res, g.res, GL_DEPTH_COMPONENT, GL_FLOAT, b.data());
            std::snprintf(t, sizeof t, "casc%d", k);
            const std::string n = t;
            add(n.c_str(), mix(b));
        }
        glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, 0, 0, 0);
    }
    std::fprintf(stderr, "[inter] %llu%s\n", static_cast<unsigned long long>(frame), l.c_str());
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tb));
    glActiveTexture(static_cast<GLenum>(at));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(rfb));
}

bool lighting_interior_here(const RenderView& v) { return interior_here(v); }

const rac::look::Look& lighting_look(int32_t level) {
    look_ensure(level);
    return g_look;
}
uint32_t lighting_look_serial() { return g_look_serial; }
void lighting_look_reload() { g_look_again = true; }
bool lighting_look_write(int32_t level, const rac::look::Surface& s) {
    char name[32];
    std::snprintf(name, sizeof name, "level%02d.txt", level);
    const bool every = s.kind == 3 && s.o_class > 0;  // (an armor's: the same file on every level)
    rac::look::Look file;
    file.level_header = "# The level's light file (docs/lighting.md)\n";
    file.classes_header = "# Every level's lines (docs/lighting.md)\n";
    file.read({{"the game's", look_dir() + name}}, {{"the game's", look_dir() + "classes.txt"}});
    file.apply_classes({s.o_class});
    rac::look::Surface n = s;
    n.global = every;
    auto at = std::find_if(file.surfaces.begin(), file.surfaces.end(), [&](const rac::look::Surface& o) {
        return o.kind == n.kind && o.o_class == n.o_class && o.tex == n.tex && o.global == every;
    });
    if (at != file.surfaces.end()) {
        n.src = at->src;
        *at = n;
    } else {
        file.surfaces.push_back(n);
    }
    const bool ok = file.save();
    for (const std::string& t : file.notes) std::printf("[lights] %s\n", t.c_str());
    lighting_look_reload();
    return ok;
}

void lighting_zone_light(const LightSnap& L, float rgb[3], float sun[3], float* sun_weight) {
    float w = 0, key[4];
    const V3 s = game_sun(L, &w, key);
    sun[0] = s.x, sun[1] = s.y, sun[2] = s.z;
    *sun_weight = w;
    uint32_t a = 0, b = 0;
    float t = 0;
    if (L.hero) {
        a = L.hero_a, b = L.hero_b, t = static_cast<float>(L.hero_w) / 256.0f;
        if (a > 15) a = 0;
        if (b > 15) b = a;
        if (a == 15) a = b = 0;
    }
    for (int i = 0; i < 3; ++i) {
        const float ca = std::max(L.sets[a][i], 0.0f) + std::max(L.sets[a][8 + i], 0.0f);
        const float cb = std::max(L.sets[b][i], 0.0f) + std::max(L.sets[b][8 + i], 0.0f);
        const float c = ca + (cb - ca) * t;
        rgb[i] = std::isfinite(c) ? std::min(c, 4.0f) : 0.0f;
    }
}

void lighting_depth_map(float zab[2], float focal[2]) {
    zab[0] = g_zab[0], zab[1] = g_zab[1];
    focal[0] = g_focal[0], focal[1] = g_focal[1];
}

void lighting_report() {
    if (g_post.frames != 0 && (g_vp_fast_frames != 0 || g_vp_cmp_frames != 0 || vk::is_active()))
        std::fprintf(stderr, "[perf] post fast (M50, RAC3_PERF_POST_FAST=%d): %llu frames (%llu zero-copy), %llu checked, %llu differ (%llu > 1 LSB)\n",
                     post_fast_mode(), static_cast<unsigned long long>(g_post.frames), static_cast<unsigned long long>(g_vp_fast_frames),
                     static_cast<unsigned long long>(g_vp_cmp_pixels), static_cast<unsigned long long>(g_vp_cmp_diff),
                     static_cast<unsigned long long>(g_vp_cmp_gt1));
    if (g.frames == 0 || g.lit_frames == 0) return;
    if (g_post.frames != 0) std::fprintf(stderr, "[lighting] post pass (occlusion, rays): %llu frames\n", static_cast<unsigned long long>(g_post.frames));
    std::fprintf(stderr, "[lighting] frames %llu lit, %llu with the sun's cascades, %llu with point lights per pixel, %llu with their cube shadows\n",
                 static_cast<unsigned long long>(g.lit_frames), static_cast<unsigned long long>(g.sun_frames), static_cast<unsigned long long>(g.pt_frames),
                 static_cast<unsigned long long>(g.cube_frames));
    std::fprintf(stderr, "[lighting] frames %llu inside an interior, %llu with a dynamic light's slot in use\n", static_cast<unsigned long long>(g.interior_frames),
                 static_cast<unsigned long long>(g.slot_frames));
}

// ---- the GLSL --------------------------------------------------------------------------------------------------------------------
// The vertex part (before emit): the vertex's world point from the VU's screen point (the frame buffer's pixels: the game's NDC, y
// down, as render_view_ndc_scale takes them) and its view depth (gW: the VU's homogeneous w; gWl, a GS stream's, 1 / Q), through the
// frame's view; interpolated as w x the point and 1 / w (noperspective: the screen's, the rasteriser's own w being a power of two),
// taken back per pixel. The casters: the same point into the light's clip space (1 a cascade's, 2 a point light's cube face: its
// depth the distance over the far plane)
const char* const kLitVs = R"(
uniform int uShPass;
uniform mat3 uShRot;
uniform vec3 uShCamPos;
uniform vec4 uShScr;
uniform mat4 uShLight;
uniform float uShMobyDist;
uniform vec4 uShCube;
uniform vec2 uShZAB;
noperspective out vec4 vShW;
flat out int vShKind;
#ifdef MRP_PX
noperspective out vec3 vShNormalP;  // (Per-Pixel Lighting) the vertex's normal in the world over its w, as vShW; 0: none
noperspective out vec3 vShNormalG;  // the same as the game's colour goes between the vertices: for its own light in that colour
#endif
#ifdef MRP_CAST
vec3 gShWp;  // (M34) the vertex's world point, kept for the frame's other caster passes (mrp_world_renderer.cpp sh_store)
#endif
void sh_vertex(uint X, uint Y, uint z, inout vec4 p) {
    // (the view depth: the VU's w where it is the view's - tfrag A, the mobys -; else the GS Z's, Z = A + B / w: the GS streams, shrub A
    // and tie A, whose w is in their own scale)
    float dz = float(z) - uShZAB.x;
    float wz = dz > 1.0 ? uShZAB.y / dz : 1e4;
    float wv = (MRP_KIND == 1 || MRP_KIND == 4) ? gW : wz;
    if (!(wv > 1e-6 && wv < 1e30)) wv = 1.0;
    vec2 nd = (vec2(float(X & 0xffffu), float(Y & 0xffffu)) / 16.0 - uShScr.xy) / uShScr.zw;  // (the view's x / z, y / z)
    vec3 wp = uShCamPos + uShRot * vec3(nd.x * wv, nd.y * wv, wv);
#ifdef MRP_CAST
    gShWp = wp;
#endif
    vShW = vec4(wp / wv, 1.0 / wv);
    vShKind = MRP_KIND;
    if (uShPass == 1) {
        p = uShLight * vec4(wp, 1.0);
    } else if (uShPass == 2) {
        vec4 c = uShLight * vec4(wp, 1.0);
        p = c;
    }
}
)";

// The fragment part: rac1's RAC1_SHADOW_FS (sh_tap, sh_inside, sh_prepare, sh_points, sh_apply with SH_POINTS's relighting): the
// colour the vertex was lit with, its key light's term (from the direction the game lit with) taken off, the same light from the
// sun's direction put back times its visibility; the point lights added (the game's, per pixel)
const char* const kLitFs = R"(
uniform int uShPass;
uniform int uShOn;
uniform int uShDebug;
uniform sampler2DArrayShadow uShMap;
uniform mat4 uShCasc[3];
uniform vec3 uShCam;
uniform vec3 uShSun;
uniform vec4 uShParam;
uniform vec3 uShTexel;
uniform vec3 uShPart;
uniform float uShSunK;
uniform vec4 uShKey;
uniform vec3 uShKeyDir;
uniform float uShStrength;
uniform int uPtN;
uniform int uPtGame;
uniform vec4 uPtPos[32];
uniform vec4 uPtCol[32];
uniform samplerCubeArrayShadow uPtMap;
uniform float uPtNear;
noperspective in vec4 vShW;
flat in int vShKind;
vec3 vShWorld;
float sh_vis = 1.0;
float sh_tap(int k, vec3 p) {
    vec4 q = uShCasc[k] * vec4(p, 1.0);
    float r = uShParam.w / (float(textureSize(uShMap, 0).x) * uShPart[k]);
    float s = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            s += texture(uShMap, vec4((q.xy + vec2(x, y) * r) * uShPart[k], float(k), q.z));
    return s / 9.0;
}
bool sh_inside(int k, vec3 p, float m) {
    vec4 q = uShCasc[k] * vec4(p, 1.0);
    return all(greaterThan(q.xy, vec2(m))) && all(lessThan(q.xy, vec2(1.0 - m))) && q.z < 1.0;
}
vec4 sh_state;
vec4 sh_dbg = vec4(-1.0);  // (testing, RAC3_SHADOW_DEBUG 4 / 5: the pixel's colour, untextured)
vec3 sh_n = vec3(0.0, 0.0, 1.0);
void sh_prepare() {
    sh_state = vec4(1.0, 0.0, -1.0, 0.0);
    vShWorld = vShW.xyz / vShW.w;
    if (uShPass != 0 || uShOn == 0) return;
    vec3 dx = dFdx(vShWorld), dy = dFdy(vShWorld);
    vec3 n = cross(dx, dy);
    float nl = length(n);
    n = nl > 0.0 ? n / nl : vec3(0.0, 0.0, 1.0);
    if (dot(n, uShCam - vShWorld) < 0.0) n = -n;
    sh_n = n;
    float ndl = dot(n, uShSun);
    float facing = smoothstep(0.0, 0.25, ndl);
    if (facing <= 0.0 && uShDebug == 0) {
        sh_state = vec4(1.0, 0.0, -1.0, 1.0);
        return;
    }
    int count = int(uShParam.y);
    float vis = 1.0;
    int casc = -1;
    for (int k = 0; k < count; ++k) {
        vec3 p = vShWorld + n * (uShTexel[k] * 1.5) + uShSun * (uShTexel[k] * 1.0);
        if (!sh_inside(k, p, 0.02)) continue;
        vis = sh_tap(k, p);
        casc = k;
        if (k + 1 < count && !sh_inside(k, p, 0.02 + uShParam.z)) {
            vec3 p2 = vShWorld + n * (uShTexel[k + 1] * 1.5) + uShSun * uShTexel[k + 1];
            vec4 q = uShCasc[k] * vec4(p, 1.0);
            vec2 e = min(q.xy - 0.02, 0.98 - q.xy);
            float t = clamp(min(e.x, e.y) / uShParam.z, 0.0, 1.0);
            vis = mix(sh_tap(k + 1, p2), vis, t);
        }
        break;
    }
    vis = 1.0 - (1.0 - vis) * uShStrength;
    sh_vis = vis;
    vis = 1.0 - (1.0 - vis) * uShSunK;
    sh_state = vec4(vis, facing, float(casc), 1.0);
}
#ifdef MRP_PX
noperspective in vec3 vShNormalP;
noperspective in vec3 vShNormalG;
vec3 vShNormal, sh_ng, sh_nk;  // (px_world: the normal between the vertices; the one in the game's colour; the pixel's for the sun)
#endif
vec3 sh_points(vec3 c) {
    if (uShOn == 0 || uPtN <= 0) return c;
    vec3 add = vec3(0.0);
    for (int i = 0; i < uPtN; ++i) {
        vec3 L = uPtPos[i].xyz - vShWorld;
        float r = uPtPos[i].w, d2 = dot(L, L);
        if (d2 >= r * r || d2 <= 0.0) continue;
        float inv_d = inversesqrt(d2), d = d2 * inv_d;
        float ndl_p = dot(sh_n, L) * inv_d;
        if (ndl_p <= 0.0) continue;
        float att = 1.0 - d / r;
        float sv = 1.0;
        if (uPtCol[i].w >= 0.0) {
            float layer = floor(uPtCol[i].w), kw = clamp((fract(uPtCol[i].w) - 0.05) / 0.9, 0.0, 1.0);
            vec3 v = vShWorld + sh_n * (0.04 + 0.03 * d) - uPtPos[i].xyz;
            float f = r, nn = uPtNear;
            vec3 a = abs(v);
            float z = max(max(a.x, a.y), a.z);
            float ref = 0.5 * ((f + nn) / (f - nn) - (2.0 * f * nn) / ((f - nn) * z)) + 0.5 - 0.0002;
            float o = 0.015 * z;
            sv = 0.25 * (texture(uPtMap, vec4(v + vec3(o, o, 0.0), layer), ref)
                 + texture(uPtMap, vec4(v + vec3(-o, 0.0, o), layer), ref)
                 + texture(uPtMap, vec4(v + vec3(0.0, -o, -o), layer), ref)
                 + texture(uPtMap, vec4(v + vec3(o, -o, o), layer), ref));
            sv = mix(1.0, sv, kw);
        }
        // (a light the game already put in this vertex colour - its dynamic ones -: only what its shadow hides taken off; another: added)
        bool baked = i < uPtGame;
        add += uPtCol[i].rgb * (ndl_p * att * 0.5) * (baked ? sv - 1.0 : sv);
    }
    if (uShDebug == 3) return add + 0.5;
    return max(c + add, vec3(0.0));
}
vec3 sh_apply(vec3 c) {
    if (uShOn == 0) return c;
    if (uShDebug == 4) sh_dbg = vec4(fract(vShWorld / 4.0), 1.0);
    if (uShDebug == 6) sh_dbg = vec4(vShKind == 0 ? vec3(1.0, 0.0, 0.0) : vShKind == 1 ? vec3(0.0, 1.0, 0.0) : vShKind == 2 ? vec3(0.0, 0.0, 1.0) : vShKind == 3 ? vec3(1.0, 1.0, 0.0) : vec3(1.0, 0.0, 1.0), 1.0);
    if (uShDebug == 5) sh_dbg = vec4(vec3(clamp(length(vShWorld - uShCam) / 64.0, 0.0, 1.0)), 1.0);
    if (sh_state.w == 0.0) return sh_points(c);
    if (uShDebug == 2) return vec3(sh_state.x * max(sh_state.y, 0.15));
    vec3 o = c;
    if (uShKey.w >= 0.0) {
#ifdef MRP_PX
        float ndg = dot(sh_ng, uShKeyDir), nds = dot(sh_nk, uShSun);
#else
        float ndg = dot(sh_n, uShKeyDir), nds = dot(sh_n, uShSun);
#endif
        vec3 kg = uShKey.rgb * max(ndg, uShKey.w * ndg), ks = uShKey.rgb * max(nds, uShKey.w * nds);
        o = max(c + uShSunK * (ks * sh_vis - kg), vec3(0.0));
    } else {
        o = c * (1.0 - 0.7 * (1.0 - sh_state.x) * sh_state.y);
    }
    if (uShDebug == 1) {
        int ci = int(sh_state.z);
        o *= ci == 0 ? vec3(1.0, 0.6, 0.6) : ci == 1 ? vec3(0.6, 1.0, 0.6) : ci == 2 ? vec3(0.6, 0.6, 1.0) : vec3(1.0);
    }
    return sh_points(o);
}
)";

}  // namespace rac3::mrpw
