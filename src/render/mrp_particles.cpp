// The ambient particles (mrp_particles.h; docs/particles.md): rac1-native-game's src/game/render/mrp_particles.cpp, ported and
// adapted to RAC3. Host code, an enhancement: nothing here is the game's, and nothing here writes to EE memory.
#include <render/mrp_particles.h>

#include <enhance/graphics.h>
#include <render/mrp_lighting.h>
#include <render/render_view.h>
#include <runtime/gs/gs_draw_vk.h>
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>

#include <glad/glad.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <cstring>
#include <string>
#include <vector>

namespace rac3::mrpw {

namespace {

int env_int(const char* name, int def) {
    const char* e = std::getenv(name);
    return e != nullptr ? std::atoi(e) : def;
}

// ---- the kinds (rac1's, as they are: our art choices) -------------------------------------------------------------------------
enum PartKind : int { kDust, kAsh, kEmbers, kFireflies, kMotes, kRain, kSnow, kPartKinds };
constexpr const char* kKindNames[kPartKinds] = {"dust", "ash", "embers", "fireflies", "motes", "rain", "snow"};
struct V3f {
    float x, y, z;
};
struct Kind {
    int count;           // particles in the volume (High, density 1; Low half)
    V3f box;             // the camera's volume (x, y, z units)
    float fall;          // vertical speed, units a second (negative: falling)
    float drift;         // the slow wander's amplitude (units)
    float size, spread;  // the size (units), its spread (0..1)
    V3f col;             // the colour
    float alpha;
    bool additive;  // glows: added to the picture (embers, fireflies, motes)
    bool emissive;  // their own light: not dimmed by the zone's (embers, fireflies)
    bool outdoors;  // what falls from the sky: not drawn in the interiors (mrp_interiors.inc)
    float streak;   // rain: the streak's length in seconds of its motion
    float min_px;   // the smallest drawn size, pixels (smaller: the alpha lowered instead)
    float soft;     // the distance over which a particle fades into the surface behind it (units)
    float wander;   // the drift's pace
};
constexpr int kMaxCount = 24000;
const Kind kKinds[kPartKinds] = {
    // count  box                   fall    drift  size    spread colour                 alpha  add    emit   out    streak  min_px soft  wander
    {2600, {30.0f, 30.0f, 16.0f}, -0.04f, 0.70f, 0.022f, 0.50f, {0.86f, 0.80f, 0.68f}, 0.70f, false, false, false, 0.0f, 1.8f, 0.5f, 1.0f},     // dust
    {2400, {32.0f, 32.0f, 20.0f}, -0.45f, 0.90f, 0.030f, 0.50f, {0.58f, 0.56f, 0.54f}, 0.80f, false, false, true, 0.0f, 1.6f, 0.5f, 1.0f},      // ash
    {2000, {30.0f, 30.0f, 16.0f}, 1.60f, 0.80f, 0.040f, 0.40f, {1.00f, 0.42f, 0.10f}, 1.00f, true, true, false, 0.0f, 2.0f, 0.4f, 1.0f},        // embers
    {400, {32.0f, 32.0f, 8.0f}, 0.00f, 1.60f, 0.060f, 0.30f, {0.72f, 1.00f, 0.32f}, 1.00f, true, true, false, 0.0f, 2.5f, 0.4f, 1.0f},          // fireflies
    {3000, {24.0f, 24.0f, 12.0f}, -0.02f, 0.45f, 0.020f, 0.50f, {1.00f, 0.95f, 0.82f}, 0.90f, true, false, false, 0.0f, 2.0f, 0.4f, 1.0f},      // motes
    {9000, {32.0f, 32.0f, 22.0f}, -22.0f, 0.00f, 0.010f, 0.30f, {0.72f, 0.77f, 0.86f}, 0.30f, false, false, true, 0.028f, 1.1f, 0.6f, 1.0f},   // rain
    {9000, {30.0f, 30.0f, 20.0f}, -0.75f, 0.30f, 0.026f, 0.45f, {1.00f, 1.00f, 1.00f}, 0.85f, false, false, true, 0.0f, 1.2f, 0.5f, 0.45f},    // snow
};
constexpr double kTimePeriod = 1200.0;  // (the particles' time wraps every 20 minutes: the floats stay exact)
constexpr float kInteriorFade = 18.0f;  // (frames: the lighting's)

// ---- the levels' lines (rac1's "particles <kind> <density> [wind x y] [gust g]" lines; ours: mrp_particles.inc) ---------------
struct Line {
    int level;
    int kind;
    float density;
    float wind_x, wind_y;
    float gust;
    float fog_tint;  // the level's fog colour's share in the colour (the air's colour: dust in a haze takes it)
};
constexpr Line kLines[] = {
#include "mrp_particles.inc"
};

// (testing) RAC3_PARTICLES_LINES="kind density [wx wy gust tint];..." in place of the table's lines, on every level
std::vector<Line> env_lines() {
    std::vector<Line> out;
    const char* e = std::getenv("RAC3_PARTICLES_LINES");
    if (e == nullptr) return out;
    std::string s = e;
    size_t p = 0;
    while (p <= s.size()) {
        const size_t q = std::min(s.find(';', p), s.size());
        const std::string item = s.substr(p, q - p);
        char name[32] = {};
        Line l{-1, -1, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        if (std::sscanf(item.c_str(), "%31s %f %f %f %f %f", name, &l.density, &l.wind_x, &l.wind_y, &l.gust, &l.fog_tint) >= 1)
            for (int k = 0; k < kPartKinds; ++k)
                if (std::strcmp(name, kKindNames[k]) == 0) l.kind = k;
        if (l.kind >= 0) out.push_back(l);
        p = q + 1;
    }
    return out;
}
const std::vector<Line>& lines_for(int level) {
    static const std::vector<Line> env = env_lines();
    static const bool use_env = std::getenv("RAC3_PARTICLES_LINES") != nullptr;
    static std::vector<Line> cur;
    static int cur_level = -1000;
    if (use_env) return env;
    if (level != cur_level) {
        cur_level = level;
        cur.clear();
        for (const Line& l : kLines)
            if (l.level == level) cur.push_back(l);
    }
    return cur;
}

// ---- the shaders ---------------------------------------------------------------------------------------------------------------
// A particle's world point through the frame's VU projection (the world renderer's emit, projection 0): the view (the camera's
// rotation rows: x right, y down, z forward), the GS pixel (the screen's centre and scales: X = offx + Fx x / z), the target's
// pixel (less the XYOFFSET), its NDC (the replica's: the target's GS size, its horizontal scale, the widened view's NDC scale), the
// GS Z = A + B / w as the shared depth's window depth 1 - Z s; w the view depth (the GS's interpolation: noperspective outputs)
const char* const kCommon = R"(
uniform mat3 uRot;    // columns: the view's axes in the world (the rotation's columns)
uniform vec4 uCam;    // xyz the camera, w the time (s)
uniform vec4 uScr;    // the screen's centre (GS pixels), its scales Fx Fy
uniform vec3 uZ;      // the window depth's scale s, A, B
uniform vec4 uTgt;    // the target's GS size, its XYOFFSET (GS pixels)
uniform vec4 uMap;    // x the target's horizontal scale, yz projection 0's NDC scale, w the target's pixels a GS pixel
uniform vec4 uBox;    // xyz the volume, w the count
uniform vec4 uVel;    // xyz the base velocity, w the kind
uniform vec4 uCol;    // rgb the colour (lit), a the alpha
uniform vec4 uSize;   // x size, y spread, z streak (s), w the soft distance
uniform vec3 uCamVel; // the camera's velocity (units / s)
uniform vec4 uSun;    // xyz toward the sun, w the forward scatter's weight
uniform vec4 uMisc;   // x drift, y the seed, z the smallest size (pixels), w the drift's pace
uniform vec4 uFogC;   // rgb the fog's colour, a 1 when the fog is on
uniform vec4 uFogR;   // the fog's near and far (view depth), its strength there
float view_w(float d) {
    float Z = (1.0 - d) / uZ.x;
    float dz = Z - uZ.y;
    return dz > 1.0 ? uZ.z / dz : 1e4;
}
)";
const char* const kVs = R"(
noperspective out vec2 vQ;
noperspective out float vA;
noperspective out float vW;
noperspective out vec3 vC;
uint pcg(uint v) {
    uint s = v * 747796405u + 2891336453u;
    uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return (w >> 22u) ^ w;
}
float rnd(inout uint s) {
    s = pcg(s);
    return float(s) * (1.0 / 4294967296.0);
}
vec3 to_view(vec3 wp) {
    vec3 d = wp - uCam.xyz;
    return vec3(dot(d, uRot[0]), dot(d, uRot[1]), dot(d, uRot[2]));
}
vec2 gs_of(vec3 v) { return uScr.xy + uScr.zw * v.xy / v.z; }
vec4 clip_of(vec2 gs, float w) {
    vec2 px = gs - uTgt.zw;
    vec2 n = vec2((px.x / uTgt.x * 2.0 - 1.0) * uMap.x * uMap.y, (px.y / uTgt.y * 2.0 - 1.0) * uMap.z);
    float Z = uZ.y + uZ.z / w;
    float d = clamp(1.0 - uZ.x * Z, 0.0, 1.0);
    return vec4(n * w, (d * 2.0 - 1.0) * w, w);
}
void main() {
    int id = gl_VertexID;
    int pi = id / 6, c = id - pi * 6;
    vec2 q = vec2((c == 1 || c == 2 || c == 4) ? 1.0 : -1.0, (c == 2 || c == 4 || c == 5) ? 1.0 : -1.0);
    vQ = q;
    vA = 0.0;
    vW = 1.0;
    vC = uCol.rgb;
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);  // (culled)
    int kind = int(uVel.w + 0.5);
    uint s = uint(pi) * 9781u + uint(uMisc.y);
    vec3 r0 = vec3(rnd(s), rnd(s), rnd(s));
    float r3 = rnd(s), r4 = rnd(s), r5 = rnd(s);
    float t = uCam.w;
    vec3 vel = uVel.xyz * (0.75 + 0.5 * r3);
    float ph = r4 * 6.2832;
    float tw = t * uMisc.w;
    vec3 drift = uMisc.x * vec3(sin(tw * (0.31 + 0.4 * r5) + ph), cos(tw * (0.27 + 0.35 * r3) + ph * 1.7), 0.5 * sin(tw * (0.23 + 0.3 * r4) + ph * 2.3));
    // the particle's place in the world, wrapped into the volume around the camera
    vec3 rel = r0 * uBox.xyz + vel * t + drift - uCam.xyz;
    rel = (fract(rel / uBox.xyz) - 0.5) * uBox.xyz;
    vec3 wp = uCam.xyz + rel;
    vec3 e = abs(rel) / (0.5 * uBox.xyz);
    float a = uCol.a * smoothstep(1.0, 0.75, max(max(e.x, e.y), e.z));  // (faded toward the volume's faces: no popping where it wraps)
    if (kind == 2) {  // embers: a life, flickering
        float life = fract(t * (0.18 + 0.2 * r5) + r4);
        a *= sin(life * 3.14159) * (0.6 + 0.4 * sin(t * (9.0 + 6.0 * r3) + ph));
    } else if (kind == 3) {  // fireflies: blinking
        a *= smoothstep(0.35, 1.0, 0.5 + 0.5 * sin(t * (1.1 + 1.4 * r5) + ph * 3.0));
    } else if (kind == 4) {  // motes: bright looking toward the sun (forward scatter), twinkling
        vec3 vd = normalize(rel);
        float sc = pow(max(dot(vd, uSun.xyz), 0.0), 3.0);
        a *= mix(1.0, 0.6 + 2.4 * sc, uSun.w) * (0.7 + 0.3 * sin(t * (2.0 + 3.0 * r5) + ph));
    }
    if (a <= 0.003) return;
    vec3 v = to_view(wp);
    if (v.z < 0.3) return;
    a *= smoothstep(0.4, kind == 5 ? 1.0 : 2.0, v.z);  // (none right at the lens)
    if (uFogC.a > 0.5) {  // the game's fog: toward its colour (lit ones), fainter (glows)
        float f = clamp((v.z - uFogR.x) / max(uFogR.y - uFogR.x, 1e-3), 0.0, 1.0);
        f = mix(uFogR.z, uFogR.w, f);
        vC = mix(uCol.rgb, uFogC.rgb, f);
        if (kind == 2 || kind == 3 || kind == 4) a *= 1.0 - f;
    }
    float size = uSize.x * (1.0 + uSize.y * (r5 * 2.0 - 1.0));
    vec2 g0 = gs_of(v);
    vec2 half_gs = size * uScr.zw / v.z;  // (half the size, GS pixels)
    float k = max(uMisc.z * 0.5 / max(half_gs.x * uMap.w, 1e-4), 1.0);  // (at least the smallest size: its alpha lowered instead)
    if (kind == 5) {  // rain: a streak along its motion as the camera sees it (the camera's own taken off)
        vec3 v1 = to_view(wp - (vel - uCamVel) * uSize.z);
        if (v1.z < 0.3) return;
        vec2 g1 = gs_of(v1);
        vec2 dir = g1 - g0;
        float len = length(dir) * uMap.w;
        dir = len > 1e-3 ? normalize(dir) : vec2(0.0, 1.0);
        vec2 nrm = vec2(-dir.y, dir.x);
        float along = q.y * 0.5 + 0.5;
        float w = mix(v.z, v1.z, along);
        gl_Position = clip_of(mix(g0, g1, along) + nrm * (q.x * half_gs.x * k), w);
        vW = w;
        a /= k;
        a *= clamp(len / 3.0, 0.25, 1.0);
    } else {
        gl_Position = clip_of(g0 + q * half_gs * k, v.z);
        vW = v.z;
        a /= k;
    }
    vA = a;
}
)";
const char* const kFs = R"(
uniform sampler2D uDepth;
noperspective in vec2 vQ;
noperspective in float vA;
noperspective in float vW;
noperspective in vec3 vC;
out vec4 FragColor;
void main() {
    int kind = int(uVel.w + 0.5);
    float r2 = dot(vQ, vQ);
    float shape;
    if (kind == 5) {
        shape = (1.0 - abs(vQ.x)) * smoothstep(-1.0, -0.4, vQ.y) * (0.45 + 0.55 * (vQ.y * 0.5 + 0.5));
    } else {
        if (r2 >= 1.0) discard;
        shape = (kind == 2 || kind == 3 || kind == 4) ? exp(-r2 * 3.5) : smoothstep(1.0, 0.25, r2);
    }
    float a = vA * shape;
    // soft against the scene: faded in front of the surface behind it, hidden behind it
    float zs = view_w(texelFetch(uDepth, ivec2(gl_FragCoord.xy), 0).r);
    a *= clamp((zs - vW) / uSize.w, 0.0, 1.0);
    if (a <= 0.002) discard;
    FragColor = vec4(vC, min(a, 1.0));
}
)";

GLuint compile(GLenum type, const std::string& src) {
    const GLuint sh = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(sh, 1, &p, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(sh, sizeof log, nullptr, log);
        std::fprintf(stderr, "[particles] shader: %s\n", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

struct Gl {
    bool tried = false, ok = false;
    GLuint prog = 0, vao = 0, fbo = 0, depth = 0;
    int w = 0, h = 0;
    GLint loc[18] = {};
} g_gl;
enum Loc { L_ROT, L_CAM, L_SCR, L_Z, L_TGT, L_MAP, L_BOX, L_VEL, L_COL, L_SIZE, L_CAMVEL, L_SUN, L_MISC, L_FOGC, L_FOGR, L_DEPTH, L_COUNT };
constexpr const char* kLocNames[L_COUNT] = {"uRot", "uCam", "uScr", "uZ", "uTgt", "uMap", "uBox", "uVel", "uCol", "uSize", "uCamVel", "uSun", "uMisc", "uFogC", "uFogR", "uDepth"};
constexpr int kDepthUnit = 15;  // (the replica's units are 0..7, the lighting's 9..14)

bool gl_init() {
    if (g_gl.tried) return g_gl.ok;
    g_gl.tried = true;
    const std::string head = std::string("#version 460 core\n") + kCommon;
    const GLuint vs = compile(GL_VERTEX_SHADER, head + kVs), fs = compile(GL_FRAGMENT_SHADER, head + kFs);
    if (vs == 0 || fs == 0) return false;
    const GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        std::fprintf(stderr, "[particles] program: %s\n", log);
        return false;
    }
    g_gl.prog = p;
    for (int i = 0; i < L_COUNT; ++i) g_gl.loc[i] = glGetUniformLocation(p, kLocNames[i]);
    glGenVertexArrays(1, &g_gl.vao);
    glGenFramebuffers(1, &g_gl.fbo);
    g_gl.ok = true;
    return true;
}

// ---- (M23) the Vulkan form: the same program (tools/gen_vk_shaders_world.py: kCommon + kVs / kFs in Vulkan's form; set 0 the block
// of the uniforms, vk_shaders.h ubo::kPart_*, and the depth's copy), drawn into the target's colour as a target of ours (its alpha
// kept, the blend per line as the GL's), the 3D's scissor kept as the GL's is
struct Vk {
    bool tried = false, ok = false;
    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    std::map<std::pair<int, int>, VkPipeline> pipes;  // (additive, the target's format)
    vk::GpuImage depth;
    uint64_t share[2] = {0, 0};  // (M41) the draws that read the post pass's depth copy, that made their own
    vk::GpuImage* dsrc = nullptr;  // (M41) the depth this frame's particles read: `depth` (their copy) or the post pass's (set each draw)
    int w = 0, h = 0;
} g_vk;
void vk_shutdown() {
    const VkDevice d = vk::device();
    for (auto& [k, p] : g_vk.pipes) vkDestroyPipeline(d, p, nullptr);
    for (VkShaderModule m : {g_vk.vs, g_vk.fs})
        if (m != VK_NULL_HANDLE) vkDestroyShaderModule(d, m, nullptr);
    if (g_vk.layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vk.layout, nullptr);
    if (g_vk.set != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(d, g_vk.set, nullptr);
    vk::destroy_image_now(g_vk.depth);
    g_vk = Vk{};
}
bool vk_init() {
    if (g_vk.tried) return g_vk.ok;
    g_vk.tried = true;
    vk::register_shutdown_callback(vk_shutdown);
    g_vk.vs = vk::create_shader_module(vk::shaders::kPartVs, sizeof vk::shaders::kPartVs);
    g_vk.fs = vk::create_shader_module(vk::shaders::kPartFs, sizeof vk::shaders::kPartFs);
    VkDescriptorSetLayoutBinding b[2]{};
    b[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    b[1] = {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    sci.bindingCount = 2;
    sci.pBindings = b;
    vkCreateDescriptorSetLayout(vk::device(), &sci, nullptr, &g_vk.set);
    VkPipelineLayoutCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pci.setLayoutCount = 1;
    pci.pSetLayouts = &g_vk.set;
    vkCreatePipelineLayout(vk::device(), &pci, nullptr, &g_vk.layout);
    g_vk.ok = g_vk.vs != VK_NULL_HANDLE && g_vk.fs != VK_NULL_HANDLE && g_vk.layout != VK_NULL_HANDLE;
    return g_vk.ok;
}
VkPipeline vk_pipe(bool additive) {
    const vk::RenderTarget& t = vk::current_target();
    VkPipeline& p = g_vk.pipes[{additive ? 1 : 0, static_cast<int>(t.color_format)}];
    if (p != VK_NULL_HANDLE) return p;
    vk::GraphicsPipelineDesc d{};
    d.layout = g_vk.layout;
    d.vs = g_vk.vs;
    d.fs = g_vk.fs;
    d.depth_test = false;
    d.depth_write = false;
    d.has_depth_attachment = false;
    d.has_stencil_attachment = false;
    d.blend_enable = true;
    d.src_color_blend = VK_BLEND_FACTOR_SRC_ALPHA;
    d.dst_color_blend = additive ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    d.color_blend_op = VK_BLEND_OP_ADD;
    d.src_alpha_blend = VK_BLEND_FACTOR_ZERO;
    d.dst_alpha_blend = VK_BLEND_FACTOR_ONE;
    d.alpha_blend_op = VK_BLEND_OP_ADD;
    d.color_write_mask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    p = vk::create_graphics_pipeline(d);
    return p;
}

// ---- the state -----------------------------------------------------------------------------------------------------------------
struct State {
    uint32_t frame = 0xffffffffu;  // (the game's frame counter last drawn)
    V3f cam{0, 0, 0}, cam_vel{0, 0, 0};
    float interior_k = 0;
    int32_t level = -1;
    uint64_t frames = 0, draws = 0, particles = 0;
    double cpu_ms = 0;
} g;

}  // namespace

int particles_setting() {
    static const int env = env_int("RAC3_PARTICLES", -1);
    return std::clamp(env >= 0 ? env : enhance::graphics_enhancements().ambient_particles, 0, 2);
}

bool particles_wanted(const RenderView& v) { return particles_setting() > 0 && v.ok && v.light.ok && !lines_for(v.light.level).empty(); }

void particles_draw(const PostTarget& t, const RenderView& v, const float zab[2], const float focal[2], const float ndc[2]) {
    const bool vkon = vk::is_active();  // (M23)
    if (!particles_wanted(v) || t.fbo == 0 || (vkon ? !vk_init() : !gl_init())) return;
    const auto t0 = std::chrono::steady_clock::now();
    const LightSnap& L = v.light;
    const std::vector<Line>& lines = lines_for(L.level);
    vk::GpuImage* vtc = nullptr;  // (M23: the target's colour image)
    int vk_vp[4] = {}, vk_sc[4] = {};
    bool vk_sc_on = false;
    GLint w = 0, h = 0;
    if (vkon) {  // (M23) the target's size, its depth copied (the GL's blit), the target ours: its colour alone
        vtc = t.vk_page >= 0 ? gs::vk_rt_color(static_cast<uint32_t>(t.vk_page)) : nullptr;
        vk::GpuImage* vtd = t.vk_page >= 0 ? gs::vk_rt_depth(static_cast<uint32_t>(t.vk_page)) : nullptr;
        if (vtc == nullptr || vtd == nullptr) return;
        w = static_cast<GLint>(vtc->width), h = static_cast<GLint>(vtc->height);
        if (w <= 0 || h <= 0) return;
        // (M41) the post pass's copy of the same depth, made just before (its passes draw colour only), read instead of another copy:
        // the same bytes. RAC3_PERF_DEPTH_SHARE=0: the particles' own copy as before
        static const bool s_share = std::getenv("RAC3_PERF_DEPTH_SHARE") == nullptr || std::atoi(std::getenv("RAC3_PERF_DEPTH_SHARE")) != 0;
        g_vk.dsrc = s_share ? static_cast<vk::GpuImage*>(lighting_vk_post_depth(t.vk_page, w, h)) : nullptr;
        ++g_vk.share[g_vk.dsrc != nullptr ? 0 : 1];
        vk_sc_on = vk::get_scissor(vk_sc);
        vk::get_viewport(vk_vp);
        gs::vk_unbind();
        if (g_vk.dsrc == nullptr) {
        if (g_vk.w != w || g_vk.h != h) {
            g_vk.w = w, g_vk.h = h;
            vk::destroy_image(g_vk.depth);
            vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                             VK_IMAGE_ASPECT_DEPTH_BIT, g_vk.depth);
        }
        vk::copy_image(*vtd, 0, 0, g_vk.depth, 0, 0, w, h, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        g_vk.dsrc = &g_vk.depth;
        }
        if (vtc->layout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) vk::transition_image(vk::cmd(), *vtc, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        vk::RenderTarget rt{};
        rt.color_view = vtc->view;
        rt.color_format = vtc->format;
        rt.width = vtc->width;
        rt.height = vtc->height;
        vk::push_target(rt);
        vk::set_viewport(0, 0, w, h);
    } else {
    // the target's size (its colour texture's), its depth copied (a renderbuffer: blitted into a texture the shader samples)
    GLint type = 0, name = 0, dtype = 0;
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &type);
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &name);
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &dtype);
    if (type != GL_TEXTURE || name == 0 || dtype == GL_NONE) return;
    glActiveTexture(GL_TEXTURE0 + kDepthUnit);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(name));
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
    if (w <= 0 || h <= 0) return;
    if (g_gl.w != w || g_gl.h != h) {
        g_gl.w = w, g_gl.h = h;
        if (g_gl.depth == 0) glGenTextures(1, &g_gl.depth);
        glBindTexture(GL_TEXTURE_2D, g_gl.depth);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, w, h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        glBindFramebuffer(GL_FRAMEBUFFER, g_gl.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_gl.depth, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
    }
    // (the drawing keeps the 3D's scissor box, the last batch's: the target's rows past the frame are never cleared by the game, and
    // a particle drawn there stays - a GS -> EE read back of the frame, the pause menu's, would hold it; the blit wants none)
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, t.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_gl.fbo);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glBindTexture(GL_TEXTURE_2D, g_gl.depth);
    }

    // the frame's time (the game's frame counter: the same in every run of a test), the camera and its velocity (rain's streaks)
    const V3f cam{v.cam[0], v.cam[1], v.cam[2]};
    if (L.frame != g.frame) {
        const V3f d{(cam.x - g.cam.x) * 60.0f, (cam.y - g.cam.y) * 60.0f, (cam.z - g.cam.z) * 60.0f};
        const bool next = g.frame + 1 == L.frame && std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z) < 60.0f;
        g.cam_vel = next ? d : V3f{0, 0, 0};
        g.cam = cam;
        // the interiors: what falls from the sky faded out there (the lighting's fade; at once on a new level)
        const float want = lighting_interior_here(L) ? 1.0f : 0.0f;
        g.interior_k = L.level != g.level ? want : g.interior_k + std::clamp(want - g.interior_k, -1.0f / kInteriorFade, 1.0f / kInteriorFade);
        g.level = L.level;
        g.frame = L.frame;
    }
    const float time = static_cast<float>(std::fmod(static_cast<double>(L.frame) / 60.0, kTimePeriod));
    // the zone's light (rac1's: the sum of its two lights, about 0.5 a light in daylight), its tint softened
    float light[3], sun[3], sun_w = 0;
    lighting_zone_light(L, light, sun, &sun_w);
    float lit0[3], lum = 0;
    for (int i = 0; i < 3; ++i) {
        lit0[i] = std::clamp(0.22f + light[i] * 0.85f, 0.12f, 1.25f);
        lum += lit0[i] / 3.0f;
    }
    float lit[3];
    for (int i = 0; i < 3; ++i) lit[i] = lum + (lit0[i] - lum) * 0.35f;
    // the fog the frame draws with (its colour, its near and far - units x 1024 -, the GS FOG there: 255 none, 0 the fog's colour)
    const float fog_rgb[3] = {L.fog_rgb[0] / 255.0f, L.fog_rgb[1] / 255.0f, L.fog_rgb[2] / 255.0f};
    const bool fog_ok = std::isfinite(L.fog[0]) && std::isfinite(L.fog[1]) && L.fog[1] > L.fog[0] && L.fog[0] >= 0.0f && env_int("RAC3_PARTICLES_FOG", 1) != 0;
    const float fog_near_k = fog_ok ? std::clamp(1.0f - L.fog[2] / 255.0f, 0.0f, 1.0f) : 0.0f, fog_far_k = fog_ok ? std::clamp(1.0f - L.fog[3] / 255.0f, 0.0f, 1.0f) : 0.0f;

    // (M23) the uniforms' block of the Vulkan form (vk_shaders.h ubo::kPart_*): what the GL's calls below set, by their offsets
    namespace U = vk::shaders::ubo;
    uint8_t vblk[U::kPart_size] = {};
    auto v4 = [&vblk](uint32_t o, float a, float b, float c, float d) {
        const float x[4] = {a, b, c, d};
        std::memcpy(vblk + o, x, 16);
    };
    const float fx = focal[0] > 0.0f ? focal[0] : 256.0f / v.tx, fy = focal[1] > 0.0f ? focal[1] : 208.0f / v.ty;
    const GLint* u = g_gl.loc;
    GLint prev_prog = 0, prev_vao = 0, prev_vp[4];
    if (vkon) {
        for (int r = 0; r < 3; ++r)  // (mat3: three columns of a vec4's stride)
            v4(U::kPart_uRot + 16 * r, v.rot[0][r], v.rot[1][r], v.rot[2][r], 0.0f);
        v4(U::kPart_uCam, cam.x, cam.y, cam.z, time);
        v4(U::kPart_uScr, v.offx, v.offy, fx, fy);
        v4(U::kPart_uZ, t.zscale, zab[0], zab[1], 0.0f);
        v4(U::kPart_uTgt, t.lw, t.lh, t.xyoff[0], t.xyoff[1]);
        v4(U::kPart_uMap, t.sx, ndc[0], ndc[1], static_cast<float>(w) / std::max(t.lw, 1.0f));
        v4(U::kPart_uCamVel, g.cam_vel.x, g.cam_vel.y, g.cam_vel.z, 0.0f);
        v4(U::kPart_uSun, sun[0], sun[1], sun[2], std::clamp(sun_w, 0.0f, 1.0f));
        v4(U::kPart_uFogC, fog_rgb[0], fog_rgb[1], fog_rgb[2], fog_ok ? 1.0f : 0.0f);
        v4(U::kPart_uFogR, L.fog[0] / 1024.0f, L.fog[1] / 1024.0f, fog_near_k, fog_far_k);
    } else {
    // the GL state (the replica's again after it: host_bind)
    glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prev_vao);
    glGetIntegerv(GL_VIEWPORT, prev_vp);
    glViewport(0, 0, w, h);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);  // (the target's alpha kept: the GS's blending reads it)
    glUseProgram(g_gl.prog);
    glBindVertexArray(g_gl.vao);
    float rot[9];
    for (int r = 0; r < 3; ++r)
        for (int i = 0; i < 3; ++i) rot[r * 3 + i] = v.rot[i][r];
    glUniformMatrix3fv(u[L_ROT], 1, GL_FALSE, rot);
    glUniform4f(u[L_CAM], cam.x, cam.y, cam.z, time);
    glUniform4f(u[L_SCR], v.offx, v.offy, fx, fy);
    glUniform3f(u[L_Z], t.zscale, zab[0], zab[1]);
    glUniform4f(u[L_TGT], t.lw, t.lh, t.xyoff[0], t.xyoff[1]);
    glUniform4f(u[L_MAP], t.sx, ndc[0], ndc[1], static_cast<float>(w) / std::max(t.lw, 1.0f));
    glUniform3f(u[L_CAMVEL], g.cam_vel.x, g.cam_vel.y, g.cam_vel.z);
    glUniform4f(u[L_SUN], sun[0], sun[1], sun[2], std::clamp(sun_w, 0.0f, 1.0f));
    glUniform4f(u[L_FOGC], fog_rgb[0], fog_rgb[1], fog_rgb[2], fog_ok ? 1.0f : 0.0f);
    glUniform4f(u[L_FOGR], L.fog[0] / 1024.0f, L.fog[1] / 1024.0f, fog_near_k, fog_far_k);
    glUniform1i(u[L_DEPTH], kDepthUnit);
    }
    const float q = particles_setting() >= 2 ? 1.0f : 0.5f;
    int seed = 0, total = 0, draws = 0;
    for (const Line& ln : lines) {
        ++seed;
        if (ln.kind < 0 || ln.kind >= kPartKinds || !(ln.density > 0.0f)) continue;
        const Kind& K = kKinds[ln.kind];
        float alpha = K.alpha;
        if (K.outdoors) alpha *= 1.0f - g.interior_k;
        const int count = std::clamp(static_cast<int>(static_cast<float>(K.count) * ln.density * q), 0, kMaxCount);
        if (count <= 0 || alpha <= 0.0f) continue;
        if (vkon) v4(U::kPart_uBox, K.box.x, K.box.y, K.box.z, static_cast<float>(count));
        else glUniform4f(u[L_BOX], K.box.x, K.box.y, K.box.z, static_cast<float>(count));
        const float gust = 1.0f + 0.25f * ln.gust * std::sin(time * 0.37f) * std::sin(time * 0.13f + 1.0f);
        if (vkon) v4(U::kPart_uVel, ln.wind_x * gust, ln.wind_y * gust, K.fall, static_cast<float>(ln.kind));
        else glUniform4f(u[L_VEL], ln.wind_x * gust, ln.wind_y * gust, K.fall, static_cast<float>(ln.kind));
        // the colour: the kind's, toward the fog's by the line's share (the air's colour), lit by the zone (glows their own light)
        float base[3] = {K.col.x, K.col.y, K.col.z};
        if (L.fog_rgb[0] + L.fog_rgb[1] + L.fog_rgb[2] != 0 && ln.fog_tint > 0.0f)
            for (int i = 0; i < 3; ++i) base[i] += (fog_rgb[i] - base[i]) * std::clamp(ln.fog_tint, 0.0f, 1.0f);
        float c[3];
        for (int i = 0; i < 3; ++i) c[i] = K.emissive ? base[i] : base[i] * lit[i];
        if (ln.kind == kFireflies) alpha *= std::clamp(1.35f - lum, 0.25f, 1.0f);  // (in the dark: brighter)
        if (ln.kind == kMotes)
            for (int i = 0; i < 3; ++i) c[i] = base[i] * std::clamp(lit[i] * 1.1f, 0.3f, 1.2f);
        if (vkon) {  // (M23) the block in the frame's ring, the line's blend in its pipeline
            v4(U::kPart_uCol, c[0], c[1], c[2], alpha);
            v4(U::kPart_uSize, K.size, K.spread, K.streak, K.soft);
            v4(U::kPart_uMisc, K.drift, static_cast<float>(seed * 7919), K.min_px, K.wander);
            const vk::RingAlloc ra = vk::alloc_ring(U::kPart_size, 256);
            std::memcpy(ra.ptr, vblk, U::kPart_size);
            const VkDescriptorSet set = vk::alloc_descriptor_set(g_vk.set);
            const VkDescriptorBufferInfo bi{ra.buffer, ra.offset, U::kPart_size};
            VkDescriptorImageInfo ii{};
            ii.imageView = g_vk.dsrc->view;
            ii.sampler = vk::get_sampler(VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
            ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkWriteDescriptorSet wr[2]{};
            for (uint32_t k = 0; k < 2; ++k) {
                wr[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                wr[k].dstSet = set;
                wr[k].dstBinding = k;
                wr[k].descriptorCount = 1;
            }
            wr[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            wr[0].pBufferInfo = &bi;
            wr[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            wr[1].pImageInfo = &ii;
            vkUpdateDescriptorSets(vk::device(), 2, wr, 0, nullptr);
            const VkPipeline pipe = vk_pipe(K.additive);
            vk::ensure_rendering();
            const VkCommandBuffer cb = vk::cmd();
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vk.layout, 0, 1, &set, 0, nullptr);
            vkCmdDraw(cb, static_cast<uint32_t>(count * 6), 1, 0, 0);
        } else {
        glUniform4f(u[L_COL], c[0], c[1], c[2], alpha);
        glUniform4f(u[L_SIZE], K.size, K.spread, K.streak, K.soft);
        glUniform4f(u[L_MISC], K.drift, static_cast<float>(seed * 7919), K.min_px, K.wander);
        glBlendFuncSeparate(GL_SRC_ALPHA, K.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        glDrawArrays(GL_TRIANGLES, 0, count * 6);
        }
        total += count;
        ++draws;
    }
    if (vkon) {  // (M23) our target popped, the viewport and the scissor the replica's again
        vk::pop_target();
        vk::set_viewport(vk_vp[0], vk_vp[1], vk_vp[2], vk_vp[3]);
        vk::set_scissor(vk_sc_on, vk_sc[0], vk_sc[1], vk_sc[2], vk_sc[3]);
    } else {
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
    glBindVertexArray(static_cast<GLuint>(prev_vao));
    glUseProgram(static_cast<GLuint>(prev_prog));
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    }
    ++g.frames;
    g.draws += static_cast<uint64_t>(draws);
    g.particles += static_cast<uint64_t>(total);
    g.cpu_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    static const bool trace = std::getenv("RAC3_PARTICLES_TRACE") != nullptr;  // (testing: what is drawn, every 120 frames)
    if (trace && L.frame % 120 == 0)
        std::printf("[particles] frame %u level %d mode %d: %d draws, %d particles, light %.2f %.2f %.2f (sun %.2f), interior %.2f, fog %02x%02x%02x %.1f..%.1f "
                    "%.1f..%.1f, target %dx%d (GS %gx%g sx %g), Z = %.1f + %.1f / w, F %.1f %.1f, ndc %.3f %.3f\n",
                    L.frame, L.level, L.mode, draws, total, lit[0], lit[1], lit[2], sun_w, g.interior_k, L.fog_rgb[0], L.fog_rgb[1], L.fog_rgb[2], L.fog[0], L.fog[1],
                    L.fog[2], L.fog[3], w, h, t.lw, t.lh, t.sx, zab[0], zab[1], fx, fy, ndc[0], ndc[1]);
}

void particles_report() {
    if (g.frames == 0) return;
    std::fprintf(stderr, "[particles] %llu frames drawn, %.1f draws and %.0f particles a frame, CPU %.3f ms a frame\n", static_cast<unsigned long long>(g.frames),
                 static_cast<double>(g.draws) / static_cast<double>(g.frames), static_cast<double>(g.particles) / static_cast<double>(g.frames),
                 g.cpu_ms / static_cast<double>(g.frames));
    if (g_vk.share[0] + g_vk.share[1] != 0)
        std::fprintf(stderr, "[particles] the depth (M41, Vulkan, RAC3_PERF_DEPTH_SHARE): %llu draws read the post pass's copy, %llu made their own\n",
                     static_cast<unsigned long long>(g_vk.share[0]), static_cast<unsigned long long>(g_vk.share[1]));
}

}  // namespace rac3::mrpw
