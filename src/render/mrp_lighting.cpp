// The modern lighting (mrp_lighting.h; rac1-native-game's src/game/render/mrp_lighting.cpp, ported and adapted). Host code.
#include <render/mrp_lighting.h>

#include <enhance/graphics.h>
#include <render/render_view.h>

#include <glad/glad.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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
struct Cascade {
    M4 vp, tex;
    float texel = 1, part = 1;
    int res = 0;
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
    bool logged = false;
};
State g;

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
        const uint32_t k = a | (b << 8) | (L.hero_w << 16);
        if (k != last) {
            last = k;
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

// the camera's frame: the view (x right, y down, z forward) to the world (render_view.h: the rotation's columns are the axes)
V3 view_to_world(const RenderView& v, V3 p) {
    return V3{v.cam[0] + v.rot[0][0] * p.x + v.rot[0][1] * p.y + v.rot[0][2] * p.z, v.cam[1] + v.rot[1][0] * p.x + v.rot[1][1] * p.y + v.rot[1][2] * p.z,
              v.cam[2] + v.rot[2][0] * p.x + v.rot[2][1] * p.y + v.rot[2][2] * p.z};
}

int cascade_res(int k) { return g.set.lighting >= 3 && k > 0 ? g.res / 2 : g.res; }

bool ensure_maps(int res) {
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
        C.texel = texel;
        near_d = far_d * 0.9f;
    }
}

// the point lights per pixel this frame (Secondary Lights): the game's dynamic ones (its 8 slots: one in use when its position is not
// 0, as the moby draw loop takes them; the colour, the radius at +0x1c). The game lights the world's and the mobys' vertices with them
// (0x4aec50, 0x4a3d80, the draw loop): they are already in the vertex colours, so the shader takes their per-pixel term only where
// their cube shadow hides them (rac1 holds the world's colours instead, mrp_lighting_points_freeze: RAC3's come lit through the chain
// each frame). rac1's "All" (its automatic emitters, the lights placed by hand) has no RAC3 data: the list's other entries (the
// mobys-only rule of their cubes) wait for it. With Dynamic Shadows the nearest kPtShadows within the middle cascade's reach cast cube
// shadows, cast by the world and the mobys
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
    Cand c[8 + 128];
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
    const enhance::Graphics& gr = enhance::graphics();
    LightingSettings s;
    s.lighting = std::clamp(env_int("RAC3_LIGHTING", gr.lighting), 0, 3);
    s.strength = std::clamp(env_int("RAC3_SHADOW_STRENGTH", gr.shadow_strength), 0, 100);
    s.distance = std::clamp(env_int("RAC3_SHADOW_DISTANCE", gr.shadow_distance), 0, 3);
    s.dyn_shadows = env_int("RAC3_POINT_SHADOWS", gr.dynamic_shadows ? 1 : 0) != 0;
    s.secondary = std::clamp(env_int("RAC3_SECONDARY_LIGHTS", gr.secondary_lights), 0, 2);  // (All: as Game's, no other lights yet)
    s.ao = std::clamp(env_int("RAC3_AO", gr.ao), 0, 2);
    s.rays = std::clamp(env_int("RAC3_SUN_RAYS", gr.sun_rays), 0, 3);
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
    if (const char* e = std::getenv("RAC3_SUN_DIR")) {  // (testing: the sun turned, a weight of 1 where the game has none)
        float x = 0, y = 0, z = 0;
        if (std::sscanf(e, "%f,%f,%f", &x, &y, &z) == 3 && x * x + y * y + z * z > 1e-6f) {
            if (!(tw > 0.0f)) tw = 1.0f, tkey[0] = tkey[1] = tkey[2] = 0, tkey[3] = -1;
            sun_target = norm(V3{x, y, z});
        }
    }
    if (v.light.level != g.level) {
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
    g.sun_k = g.curw;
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

float lighting_moby_distance() {
    static const float d[4] = {40.0f, 80.0f, 140.0f, 0.0f};
    return d[std::clamp(g.set.distance, 0, 3)];
}

void lighting_cascade_begin(int k, float light_vp[16]) {
    glBindFramebuffer(GL_FRAMEBUFFER, g.fbo);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, g.map, 0, k);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, g.res, g.res);
    glDepthMask(GL_TRUE);
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    const int cres = g.casc[k].res;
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

void lighting_casters_end() {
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

void lighting_post_pass(unsigned, const int*, unsigned, unsigned, int, int, double, double) {}

void lighting_report() {
    if (g.frames == 0 || g.lit_frames == 0) return;
    std::fprintf(stderr, "[lighting] frames %llu lit, %llu with the sun's cascades, %llu with point lights per pixel, %llu with their cube shadows\n",
                 static_cast<unsigned long long>(g.lit_frames), static_cast<unsigned long long>(g.sun_frames), static_cast<unsigned long long>(g.pt_frames),
                 static_cast<unsigned long long>(g.cube_frames));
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
void sh_vertex(uint X, uint Y, uint z, inout vec4 p) {
    // (the view depth: the VU's w where it is the view's - tfrag A, the mobys -; else the GS Z's, Z = A + B / w: the GS streams, shrub A
    // and tie A, whose w is in their own scale)
    float dz = float(z) - uShZAB.x;
    float wz = dz > 1.0 ? uShZAB.y / dz : 1e4;
    float wv = (MRP_KIND == 1 || MRP_KIND == 4) ? gW : wz;
    if (!(wv > 1e-6 && wv < 1e30)) wv = 1.0;
    vec2 nd = (vec2(float(X & 0xffffu), float(Y & 0xffffu)) / 16.0 - uShScr.xy) / uShScr.zw;  // (the view's x / z, y / z)
    vec3 wp = uShCamPos + uShRot * vec3(nd.x * wv, nd.y * wv, wv);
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
        float ndg = dot(sh_n, uShKeyDir), nds = dot(sh_n, uShSun);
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
