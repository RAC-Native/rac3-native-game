// See gs_draw.h.
#include <runtime/gs/gs_draw.h>
#include <runtime/gs/gs_draw_vk.h>

#include <glad/glad.h>
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>
#include <profiler/host_profiler.h>
#include <platform/platform.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cfenv>
#include <condition_variable>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <vector>

#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#define RAC3_PREP_MXCSR 1
#endif

namespace rac3::gs {

namespace {

const char* VS = R"(
#version 330 core
layout (location = 0) in vec2 aPos;
layout (location = 1) in vec4 aColor;
layout (location = 2) in vec3 aTex;
layout (location = 3) in float aDepth;
layout (location = 4) in float aFog;
layout (location = 5) in vec4 aClamp;
uniform vec2 uFb;
uniform int uRt;
uniform float uScaleX;
out vec4 vColor;
out vec3 vTex;
out float vFog;
flat out vec4 vClamp;
// (the same position from the same values in another program: the MRP's batch programs, gs_draw.h batch_program)
invariant gl_Position;
void main() {
    vColor = aColor;
    vFog = aFog;
    vClamp = aClamp;
    vTex = aTex;
    // a render target: its row 0 at the texture's row 0 (sampled later)
    float y = uRt != 0 ? aPos.y / uFb.y * 2.0 - 1.0 : 1.0 - aPos.y / uFb.y * 2.0;
    gl_Position = vec4((aPos.x / uFb.x * 2.0 - 1.0) * uScaleX, y, aDepth * 2.0 - 1.0, 1.0);
}
)";

// the GS's texture functions (colours as bytes / 255, 0x80 = 1.0) and alpha test
const char* FS = R"(
#version 430 core
in vec4 vColor;
in vec3 vTex;
in float vFog;
// a glyph's sampling kept inside its own cell (Viewport::sprite_clamp): s, t clamped to xy..zw (x > z: none)
flat in vec4 vClamp;
uniform sampler2D uTexture;
// the fogging (testing, RAC3_GS_FOG=1): PRIM FGE with FOGCOL and the vertices' F bytes
uniform int uFge;
uniform vec3 uFogCol;
uniform int uTme, uTfx, uTcc, uAte, uAtst, uAref, uAfail, uRt;
// a batch whose alpha test's fail mode writes one of colour / Z only (AFAIL FB_ONLY / RGB_ONLY / ZB_ONLY) with Z writes on is
// drawn twice: 0 the colour (Z not written), 1 the Z (colour masked): each pass keeps the pixels the GS writes that buffer for
uniform int uPass;
// the frame itself (a copy of the screen around the primitive): sampled as its texture (uScrTex,
// window position = uScrMap.xz + uScrMap.yw * texture coordinates) and for the destination alpha
// test (uDate, DATM uDatm: the pixel's alpha bit 7 = the screen's alpha 1.0)
uniform sampler2D uScreen;
uniform int uScrTex, uDate, uDatm;
// mipmapping: the level per pixel from the interpolated Q (TEX1 LCM / L / K, MXL), the texture of
// level uMipLo on uTexture, the next uMipN levels on uMip1..3
uniform sampler2D uMip1, uMip2, uMip3;
uniform int uMipN, uMipLo, uMipLcm, uMipMxl;
uniform float uMipK, uMipL;
uniform vec4 uScrMap;
layout(location = 0, index = 0) out vec4 FragColor;
// the blend's source alpha, the GS's 0x80 = 1.0 (a render target keeps the raw alpha in FragColor: its blend reads this one)
layout(location = 0, index = 1) out vec4 FragFactor;
void main() {
    if (uDate != 0) {
        // (a render target's copy holds the GS's raw alpha, 0x80 = 128 / 255: bit 7 is 0x80 and above; the screen's 0x80 = 1.0)
        float da = texelFetch(uScreen, ivec2(gl_FragCoord.xy), 0).a;
        bool b7 = uRt != 0 ? da > 127.5 / 255.0 : da > 254.0 / 255.0;
        if ((uDatm == 0) == b7) discard;
    }
    vec4 c = vColor;
    vec4 o = c;
    if (uTme != 0) {
        vec2 st = vTex.xy / vTex.z;
        vec4 t;
        if (uScrTex != 0) {  // the screen's alpha back to the GS's (0x80 = 1.0 there)
            t = texelFetch(uScreen, ivec2(uScrMap.x + uScrMap.y * st.x, uScrMap.z + uScrMap.w * st.y), 0);
            t.a = t.a * (128.0 / 255.0);
        } else {
            int idx = 0;
            if (uMipN > 0) {
                float lod = uMipLcm != 0 ? uMipK : log2(1.0 / max(abs(vTex.z), 1e-20)) * uMipL + uMipK;
                int level = lod <= 0.0 ? 0 : min(int(floor(lod + 0.5)), uMipMxl);
                idx = clamp(level - uMipLo, 0, uMipN);
            }
            if (vClamp.x <= vClamp.z) st = clamp(st, vClamp.xy, vClamp.zw);
            if (idx == 0) t = texture(uTexture, st);
            else if (idx == 1) t = texture(uMip1, st);
            else if (idx == 2) t = texture(uMip2, st);
            else t = texture(uMip3, st);
        }
        if (uTfx == 0) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = uTcc != 0 ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (uTfx == 1) { o.rgb = t.rgb; o.a = uTcc != 0 ? t.a : c.a; }
        else if (uTfx == 2) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = uTcc != 0 ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = uTcc != 0 ? t.a : c.a; }
    }
    o = clamp(o, 0.0, 1.0);
    if (uFge != 0) {  // Cv F + FOGCOL (1 - F), F the byte / 255
        float f = vFog / 255.0;
        o.rgb = o.rgb * f + uFogCol * (1.0 - f);
    }
    float a = o.a * 255.0;
    if (uAte != 0) {
        bool pass = true;
        if (uAtst == 0) pass = false;
        else if (uAtst == 2) pass = a < float(uAref);
        else if (uAtst == 3) pass = a <= float(uAref);
        else if (uAtst == 4) pass = abs(a - float(uAref)) < 0.5;
        else if (uAtst == 5) pass = a >= float(uAref);
        else if (uAtst == 6) pass = a > float(uAref);
        else if (uAtst == 7) pass = abs(a - float(uAref)) >= 0.5;
        // a failed pixel: AFAIL 0 KEEP / 2 ZB_ONLY write no colour; 1 FB_ONLY / 3 RGB_ONLY do; only ZB_ONLY writes its Z
        if (!pass && uPass == 0 && (uAfail == 0 || uAfail == 2)) discard;
        if (!pass && uPass == 1 && uAfail != 2) discard;
    }
    // a render target keeps the GS's raw alpha (0x80 = 1), as the textures read from its memory
    FragColor = uRt != 0 ? o : vec4(o.rgb, min(o.a * (255.0 / 128.0), 1.0));
    FragFactor = vec4(min(o.a * (255.0 / 128.0), 1.0));
}
)";

GLuint g_prog = 0, g_vao = 0, g_vbo = 0;
// The GS's drawing into its own memory (a FRAME other than the screen's, sampled afterwards as
// a texture, e.g. the menus' render-to-texture): a GL framebuffer per frame base page.
struct RenderTarget {
    GLuint fbo = 0, tex = 0;
    int w = 0, h = 0;      // its texture's size (the GL's pixels)
    int lw = 0, lh = 0;    // its size in GS pixels (the GS's frame: FBW x 64, at least 512 high)
    float kx = 1, ky = 1;  // (M7, Viewport::rt_kx / rt_ky) the GL's pixels per GS pixel: 1 but for a frame-sized target drawn at a higher resolution
    GLuint depth = 0;  // a depth buffer, attached when the host draws its 3D into the target (Viewport::host_3d)
    int depth_w = 0, depth_h = 0;
    // the Z buffer its Z-tested primitives last used (ZBUF's ZBP and PSM), and when (rt_read_z: the target drawn last with a ZBP)
    int zbp = -1;
    uint32_t zpsm = 0;
    uint64_t zuse = 0;
    // (M23, Vulkan: docs/vulkan.md) its colour image (RGBA8) and depth image (D32): `fbo`, `tex` and `depth` are then 1 when made (the
    // GL code's tests of them hold), the images these
    vk::GpuImage vc, vd;
    bool plain = false;  // (M58) vc made without the driver's compression
    bool zplain = false;  // (M57) vd made without it
};
uint64_t g_zuse = 0;
// (M23) the Vulkan target bound by the replica's drawing (vk_bind): -1 the frame's own (the screen), else a render target's page
int g_vk_bound = -1;
RenderTarget* g_vk_bound_rt = nullptr;
bool g_vk_bound_lr = false;
uint64_t g_rt_gen = 1;
uint64_t g_sampled_gen = 1;
// (M52, RAC3_PERF_ZREAD_COPY, Vulkan) the game's Z read of the frame drawn here (the lens flare's, gs_display.cpp store_z_hook): its area
// of the target's depth copied where the frame's last Z writes end (the world renderer: before the lighting's post pass of the frame's
// last moby place, zread_copy_point), the frame's commands so far handed to the GPU with a fence of their own; taken by the read at the
// frame's end (rt_read_z) when nothing drawn after the copy wrote that depth: the GPU's post pass, particles and 2D not waited for.
// What may write it after the copy - each makes the copy not taken (`valid` false; the read then waits for the frame as before): a
// replica batch writing depth into that target over the area (each primitive's box, 2 pixels' margin; vk_flush_draw), a Z buffer view
// (zfx_draw_vk), a target's depth made or cleared (render_target_depth), a world batch writing depth (zread_copy_note_zwrite); and at
// the read the target it would read checked the same (page, image, sizes, Z format), the area the same
struct ZCopy {
    bool armed = false, valid = false;
    uint32_t zbp = 0;
    int x = 0, y = 0, w = 0, h = 0;          // the request's area (the target's GS pixels)
    uint32_t page = 0;
    VkImage img = VK_NULL_HANDLE;
    int tw = 0, th = 0, lw = 0, lh = 0;
    float kx = 1, ky = 1;
    uint32_t zpsm = 0;
    int rx = 0, ry = 0, rw = 0, rh = 0;      // the depth image's texels copied
    vk::FencedRead fr;
    uint64_t made = 0, used = 0, unused = 0, missed = 0, compared = 0, differ = 0, why[5] = {};
};
ZCopy g_zc;
bool g_zc_drawing = false;  // (the pipelined frame's whole drawing in progress: the copy made there only)
int zread_copy_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_ZREAD_COPY");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
void zcopy_invalidate(int why) {
    if (!g_zc.armed || !g_zc.valid) return;
    g_zc.valid = false;
    ++g_zc.why[why];
}
uint64_t g_vk_blend_rpid = 0;
float g_vk_blend_fix = -1.0f;
void vk_bind(int want, bool want_lr = false);
// (M23) a new image cleared whole (colour 0, depth 1), left in `final`
void vk_clear_new(vk::GpuImage& img, bool depth, VkImageLayout final) {
    if (img.image == VK_NULL_HANDLE) return;  // (none was made: a size of 0, or no memory for it)
    vk::end_rendering();
    vk::transition_image(vk::cmd(), img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (depth) {
        const VkClearDepthStencilValue dv = {1.0f, 0};
        const VkImageSubresourceRange sr = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        vkCmdClearDepthStencilImage(vk::cmd(), img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dv, 1, &sr);
    } else {
        const VkClearColorValue cc = {{0.0f, 0.0f, 0.0f, 0.0f}};
        const VkImageSubresourceRange sr = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(vk::cmd(), img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &sr);
    }
    vk::transition_image(vk::cmd(), img, final);
}
// orig: (none) the bound framebuffer's buffers `what` cleared whole (colour 0, depth 1), whatever the drawing's scissor test and
// masks; those restored
void clear_whole(GLbitfield what) {
    GLboolean sc = glIsEnabled(GL_SCISSOR_TEST), cm[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE}, dm = GL_TRUE;
    glGetBooleanv(GL_COLOR_WRITEMASK, cm);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &dm);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glClearColor(0, 0, 0, 0);
    glClearDepth(1.0);
    glClear(what);
    if (sc) glEnable(GL_SCISSOR_TEST);
    glColorMask(cm[0], cm[1], cm[2], cm[3]);
    glDepthMask(dm);
}
std::map<uint32_t, RenderTarget>& g_rt_all();
// the target's depth buffer, its size the target's (attached to its framebuffer; the framebuffer left bound)
// (M28b, RAC3_PERF_RT_POOL, Vulkan) a render target made again at another size (a page drawn at two sizes in a frame: level 4's and
// 14's openings, every frame) destroyed its image and made a new one each time: a tenth of the main thread's time there (the
// allocation, the view, the deferred destruction at the frame's start). Its images are kept instead, and one of the same size and
// format taken again once the frames that may have used it are done (kFramesInFlight + 2 frames later: the frame's own commands and
// the uploads' batch submitted at the next frame's start). A target made again is cleared whole as before (vk_clear_new), so the
// image's old texels are never seen: the same picture. At most 24 kept; the oldest destroyed past that.
struct PooledImage {
    vk::GpuImage img;
    uint64_t freed = 0;
    bool plain = false;  // (M58) a colour image made without the driver's compression: taken for such a target alone
};
std::vector<PooledImage> g_rt_pool;
// (M44, testing: RAC3_IMAGE_STATS=1) the pool's takes, misses (none kept of that size and format, or none old enough) and the
// images it destroyed past its cap; at exit
struct RtPoolStats {
    uint64_t take = 0, miss_none = 0, miss_young = 0, evict = 0, release = 0, most = 0, most_mb = 0;
    ~RtPoolStats() {
        if (take + miss_none + miss_young + evict + release != 0 && std::getenv("RAC3_IMAGE_STATS") != nullptr)
            std::fprintf(stderr, "[image stats] render targets' pool: %llu released, %llu taken, %llu missed (none of the size %llu, too young %llu), %llu destroyed past the cap; at most %llu kept, %llu MB\n",
                         static_cast<unsigned long long>(release), static_cast<unsigned long long>(take), static_cast<unsigned long long>(miss_none + miss_young),
                         static_cast<unsigned long long>(miss_none), static_cast<unsigned long long>(miss_young), static_cast<unsigned long long>(evict),
                         static_cast<unsigned long long>(most), static_cast<unsigned long long>(most_mb));
    }
} g_rt_pool_st;
bool rt_pool_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_RT_POOL");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
// (M44, RAC3_PERF_RT_KEEP) the pool's cap of 24 images was below what it needs where a page is drawn at two sizes several times a
// frame (levels 4, 12, 17, 29: about 5 colour and 5 depth images made again a frame): an image waits kFramesInFlight + 2 frames before
// it may be taken again, so some 40 are released meanwhile and the oldest were destroyed at the cap before they were old enough - 16,780
// of 16,980 misses on level 12, each a new image (allocation, view, clear) and a destroy (6 to 12 % of the main thread). Kept now while
// freed less than kRtKeepFrames ago, at most kRtKeepMost images and kRtKeepBytes; the same wait before an image is taken again, the
// same whole clear of a target made again: the same pictures. `=0`: the cap of 24 as before.
constexpr size_t kRtKeepMost = 160;
constexpr uint64_t kRtKeepBytes = 768ull << 20;
constexpr uint64_t kRtKeepFrames = 60;
bool rt_keep_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_RT_KEEP");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
void rt_image_release(vk::GpuImage& img, bool plain = false) {
    if (!rt_pool_on() || img.image == VK_NULL_HANDLE) {
        vk::destroy_image(img);
        return;
    }
    g_rt_pool.push_back({img, vk::frame_number(), plain});
    ++g_rt_pool_st.release;
    img = vk::GpuImage{};
    if (rt_keep_on()) {  // (M44) kept while young enough to be taken again, within a count and a size
        const uint64_t now = vk::frame_number();
        uint64_t bytes = 0;
        for (const PooledImage& p : g_rt_pool) bytes += static_cast<uint64_t>(p.img.width) * p.img.height * 4u;
        g_rt_pool_st.most = std::max<uint64_t>(g_rt_pool_st.most, g_rt_pool.size());
        g_rt_pool_st.most_mb = std::max<uint64_t>(g_rt_pool_st.most_mb, bytes >> 20);
        while (!g_rt_pool.empty() && (g_rt_pool.size() > kRtKeepMost || bytes > kRtKeepBytes || g_rt_pool.front().freed + kRtKeepFrames < now)) {
            ++g_rt_pool_st.evict;
            bytes -= static_cast<uint64_t>(g_rt_pool.front().img.width) * g_rt_pool.front().img.height * 4u;
            vk::destroy_image(g_rt_pool.front().img);
            g_rt_pool.erase(g_rt_pool.begin());
        }
        return;
    }
    if (g_rt_pool.size() > 24) {
        ++g_rt_pool_st.evict;
        vk::destroy_image(g_rt_pool.front().img);
        g_rt_pool.erase(g_rt_pool.begin());
    }
}
// an image of the pool of that size and format no frame in flight may still use, or none
bool rt_image_take(uint32_t w, uint32_t h, VkFormat fmt, vk::GpuImage& out, bool plain = false) {
    if (!rt_pool_on()) return false;
    const uint64_t now = vk::frame_number();
    bool young = false;
    for (size_t i = 0; i < g_rt_pool.size(); ++i) {
        const PooledImage& p = g_rt_pool[i];
        if (p.img.width == w && p.img.height == h && p.img.format == fmt && p.plain == plain && now >= p.freed + vk::kFramesInFlight + 2) {
            out = p.img;
            g_rt_pool.erase(g_rt_pool.begin() + static_cast<std::ptrdiff_t>(i));
            ++g_rt_pool_st.take;
            return true;
        }
        if (p.img.width == w && p.img.height == h && p.img.format == fmt && p.plain == plain) young = true;
    }
    ++(young ? g_rt_pool_st.miss_young : g_rt_pool_st.miss_none);
    return false;
}
// orig: (none) (M57) the render targets' depth images made without the driver's compression on AMD's GPUs. With it (RADV's HTILE, the
// Radeon 890M) an 8 x 8 tile's depth was left now and then as one triangle's plane over the whole tile, and what was drawn there after it
// failed the depth test: ties with pieces missing, other ones in every run. The draws are in one rendering instance, where Vulkan keeps
// their order, and the same each time (RAC3_REDRAW): the driver's fault or the GPU's (docs/rendering.md "M57"). The shadow maps keep it:
// theirs was not looked at, and without any level 1 Enhanced loses a quarter of its frame rate, not a fifteenth.
// With Graphics Original the targets wider than kDepthPlainMost keep the compression (Daino's choice, 2026-12-14: at 5120 x 1440 most of
// the frame's lost time was the two compressions being off). The fault was only ever seen on targets 960 wide and less; those go without,
// and Enhanced's at every size, as M57 left them. RAC3_DEPTH_COMPRESSION=1 (testing): all compressed; =0: none, on any GPU that can
constexpr int kDepthPlainMost = 1280;
bool g_color_original = false;  // (vk_targets_original: the Graphics setting of the frame drawn; M59: perf_original_on's too)
bool depth_plain(int w) {
    static const int env = std::getenv("RAC3_DEPTH_COMPRESSION") != nullptr ? std::atoi(std::getenv("RAC3_DEPTH_COMPRESSION")) : -1;
    static const bool can = [] {
        const bool c = vk::has_compression_control();
        if (!c && (env == 0 || (env < 0 && vk::vendor_id() == 0x1002)))
            std::fprintf(stderr, "[gs] the driver has no VK_EXT_image_compression_control: the depth targets are compressed\n");
        return c;
    }();
    return can && (env >= 0 ? env == 0 : vk::vendor_id() == 0x1002 && (!g_color_original || w <= kDepthPlainMost));
}
// a target's depth image of its size (r.w x r.h), from the pool or made; its texels undefined
void vk_target_depth(RenderTarget& r) {
    r.zplain = depth_plain(r.w);
    const uint32_t w = static_cast<uint32_t>(r.w), h = static_cast<uint32_t>(r.h);
    if (rt_image_take(w, h, VK_FORMAT_D32_SFLOAT, r.vd, r.zplain)) return;
    const VkImageUsageFlags use = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (r.zplain) vk::create_image_uncompressed(w, h, VK_FORMAT_D32_SFLOAT, use, VK_IMAGE_ASPECT_DEPTH_BIT, r.vd);
    else vk::create_image(w, h, VK_FORMAT_D32_SFLOAT, use, VK_IMAGE_ASPECT_DEPTH_BIT, r.vd);
}
void render_target_depth(RenderTarget& r) {
    if (vk::is_active()) {  // (M23) a D32 image, cleared to the far end; a target bound gets it at once
        r.depth = 1;
        if (r.depth_w == r.w && r.depth_h == r.h && r.vd.image != VK_NULL_HANDLE) return;
        int page = -1;
        for (const auto& [pg, t] : g_rt_all()) if (&t == &r) page = static_cast<int>(pg);
        const bool bound = page >= 0 && g_vk_bound == page;
        if (bound) vk_bind(-1);
        rt_image_release(r.vd, r.zplain);  // (M28b: kept for a later target of its size, RAC3_PERF_RT_POOL)
        vk_target_depth(r);
        vk_clear_new(r.vd, true, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        zcopy_invalidate(2);  // (M52)
        r.depth_w = r.w;
        r.depth_h = r.h;
        ++g_rt_gen;
        if (bound) vk_bind(page);
        return;
    }
    if (r.depth == 0) glGenRenderbuffers(1, &r.depth);
    glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
    if (r.depth_w != r.w || r.depth_h != r.h) {
        glBindRenderbuffer(GL_RENDERBUFFER, r.depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, r.w, r.h);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, r.depth);
        r.depth_w = r.w;
        r.depth_h = r.h;
        ++g_rt_gen;
        clear_whole(GL_DEPTH_BUFFER_BIT);  // (a new renderbuffer's contents are undefined, as a new texture's)
    }
}
std::map<uint32_t, RenderTarget> g_rt;
std::map<uint32_t, RenderTarget>& g_rt_all() { return g_rt; }
// (M7) the frame-sized targets' resolution (Viewport::rt_kx / rt_ky, set by draw()) and the frame's width in 64 pixels (the targets of
// that width are scaled: the 3D's, the screen's copies; the half-size ones - the bloom's - and the menus' are not)
float g_rt_kx = 1.0f, g_rt_ky = 1.0f;
int g_rt_fbw = -1;
// orig: (none) the scale a target `w` x `h` GS pixels gets now
void rt_scale_of(int w, float& kx, float& ky) {
    const bool sc = g_rt_fbw > 0 && w == g_rt_fbw * 64;
    kx = sc ? g_rt_kx : 1.0f;
    ky = sc ? g_rt_ky : 1.0f;
}
// orig: (none) whether the target at `fbp` must be (re)made for `w` x `h` GS pixels at the scale now
bool rt_stale(const RenderTarget& r, int w, int h) {
    float kx = 1, ky = 1;
    rt_scale_of(w, kx, ky);
    return r.fbo == 0 || r.lw != w || r.lh != h || r.kx != kx || r.ky != ky;
}
// (M51) VK_KHR_dynamic_rendering_local_read for DATE in a render target: off by default (0) because on immediate-mode RADV/Radeon 890M
// RENDERING_LOCAL_READ_KHR + in-pass COLOR_ATTACHMENT_OUTPUT -> FRAGMENT_SHADER barrier forces CB flush and DCC disable/decompress,
// costing more than the eliminated DATE copy; keep =1 for TBDR/tiler GPUs where local read stays on-tile.
int perf_date_local_read() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_DATE_LOCAL_READ");
        return e == nullptr ? 0 : std::atoi(e);
    }();
    return m;
}
// orig: (none) (M58) the render targets' colour images made without the driver's compression on AMD's GPUs, with Graphics Original. With it
// (RADV's DCC, the Radeon 890M) a draw now and then left 2 x 2 to 4 x 4 pixels of a target unwritten, as they were before it, the same
// draw of the same data many times over (docs/rendering.md "M58"): the driver's fault or the GPU's. Graphics Enhanced keeps the
// compression and with it those rare pixels; so does Original since 2026-12-14 (Daino's choice: at 5120 x 1440 a frame in two missed 60 Hz
// without it, one in a thousand with it; the fault seen there twice in 26,700 redraws of level 2, 12 and 20 pixels).
// RAC3_COLOR_COMPRESSION=1 (testing): compressed; =0: with neither Graphics setting, on any GPU that can
bool color_plain() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_COLOR_COMPRESSION");
        const bool want = e != nullptr && std::atoi(e) == 0;
        if (want && !vk::has_compression_control())
            std::fprintf(stderr, "[gs] the driver has no VK_EXT_image_compression_control: the colour targets are compressed\n");
        return want && vk::has_compression_control();
    }();
    return on;
}
// a target's colour image of its size (r.w x r.h), from the pool or made; its texels undefined
void vk_target_color(RenderTarget& r) {
    r.plain = color_plain();
    const uint32_t w = static_cast<uint32_t>(r.w), h = static_cast<uint32_t>(r.h);
    if (rt_image_take(w, h, VK_FORMAT_R8G8B8A8_UNORM, r.vc, r.plain)) return;
    const VkImageUsageFlags use = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                  (vk::has_post_storage() ? VK_IMAGE_USAGE_STORAGE_BIT : 0) |
                                  (perf_date_local_read() != 0 && vk::has_local_read() ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : 0);
    if (r.plain) vk::create_image_uncompressed(w, h, VK_FORMAT_R8G8B8A8_UNORM, use, VK_IMAGE_ASPECT_COLOR_BIT, r.vc);
    else vk::create_image(w, h, VK_FORMAT_R8G8B8A8_UNORM, use, VK_IMAGE_ASPECT_COLOR_BIT, r.vc);
}
RenderTarget& render_target(uint32_t fbp, int w, int h) {
    RenderTarget& r = g_rt[fbp];
    if (!rt_stale(r, w, h)) return r;
    ++g_rt_gen;
    if (vk::is_active()) {  // (M23) its colour image made (again), cleared whole; its depth image with it
        if (g_vk_bound == static_cast<int>(fbp)) vk_bind(-1);
        r.fbo = 1;
        r.tex = 1;
        rt_scale_of(w, r.kx, r.ky);
        r.lw = w;
        r.lh = h;
        r.w = r.kx == 1.0f ? w : static_cast<int>(std::lround(static_cast<float>(w) * r.kx));
        r.h = r.ky == 1.0f ? h : static_cast<int>(std::lround(static_cast<float>(h) * r.ky));
        rt_image_release(r.vc, r.plain);  // (M28b: kept for a later target of its size, RAC3_PERF_RT_POOL)
        vk_target_color(r);
        vk_clear_new(r.vc, false, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (r.depth != 0) render_target_depth(r);
        return r;
    }
    if (r.fbo == 0) {
        glGenFramebuffers(1, &r.fbo);
        glGenTextures(1, &r.tex);
    }
    rt_scale_of(w, r.kx, r.ky);
    r.lw = w;
    r.lh = h;
    r.w = r.kx == 1.0f ? w : static_cast<int>(std::lround(static_cast<float>(w) * r.kx));
    r.h = r.ky == 1.0f ? h : static_cast<int>(std::lround(static_cast<float>(h) * r.ky));
    glBindTexture(GL_TEXTURE_2D, r.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, r.w, r.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, r.tex, 0);
    if (r.depth != 0) render_target_depth(r);  // (the depth buffer resized with it, the framebuffer stays complete)
    // orig: (none) cleared whole: made while drawing, the scissor test (the last primitive's box) and the colour mask (an FBMSK) are
    // the drawing's, and a clear under them left the rest of the new texture as the GPU's memory was (other textures' texels, a
    // different garbage each time it is made: the bloom's half-size target, sampled past what it is drawn, showed it as a coloured
    // band across the frame's bottom, one run in a few, and drawn twice by the MRP's dual check, the two pictures differed there)
    clear_whole(GL_COLOR_BUFFER_BIT);
    return r;
}
// orig: (none) an untextured sprite (its six vertices) ending in the last half pixel of the frame or of its scissor's last row carried to
// the edge, as the copies' strips are (draw_list, M9): the pause menu's darkening ends at x 511.5 and left the last half column bright,
// 10 pixels of 5120. The screen and the frame-sized target only (the caller's test)
template <class V>
void flat_sprite_to_edge(V* q, size_t n, float fb_w, float fb_h, const DrawState& st) {
    float x0 = q[0].x, x1 = x0, y0 = q[0].y, y1 = y0;
    for (size_t i = 1; i < n; ++i) x0 = std::min(x0, q[i].x), x1 = std::max(x1, q[i].x), y0 = std::min(y0, q[i].y), y1 = std::max(y1, q[i].y);
    const float ye = std::min(fb_h, static_cast<float>(field(st.scissor, 48, 11) + 1));
    const bool ex = x1 >= fb_w - 0.5f && x1 < fb_w && x1 > x0, ey = y1 >= ye - 0.5f && y1 < ye && y1 > y0;
    for (size_t i = 0; i < n && (ex || ey); ++i) {
        if (ex && q[i].x == x1) q[i].x = fb_w;
        if (ey && q[i].y == y1) q[i].y = ye;
    }
}
// orig: (none) whether what is drawn into a target `rw` GS pixels wide is moved by half a pixel: the GS takes a pixel's values at its
// integer coordinates, the GPU at its centre. The pixels covered are the same either way, the texels read are not: the glow of the
// lights (0x1d0a50 / 0x1d2a50: the frame's bright part halved to 64 x 64 and back, each blur step two copies a texel apart, half a
// texel one way and half the other on the GS) read a whole texel off at each step, so it came out 45 x 40 pixels up and left of its
// light. Not the frame-sized target: the screen's own rules hold there. RAC3_GS_RT_PIXEL=0 (testing): as before
bool rt_pixel_at_corner(const Viewport& v, int rw) {
    static const bool on = std::getenv("RAC3_GS_RT_PIXEL") == nullptr || std::atoi(std::getenv("RAC3_GS_RT_PIXEL")) != 0;
    return on && v.screen_fbw > 0 && rw != v.screen_fbw * 64;
}
// A copy of the screen (the window) around the primitives that read the frame they draw into.
GLuint g_screen_copy = 0;
int g_screen_w = 0, g_screen_h = 0;
struct TexEntry {
    GLuint id = 0;
    uint64_t gen = ~0ull;
    vk::GpuImage img;  // (M23, Vulkan: the texture's image)
    bool made() const { return id != 0 || img.image != VK_NULL_HANDLE; }
};
std::unordered_map<std::pair<uint64_t, uint64_t>, TexEntry, TexKeyHash> g_tex;

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, 512, nullptr, log);
        std::fprintf(stderr, "[gs_draw] shader: %s\n", log);
    }
    return s;
}

}  // namespace

bool g_mrp_dual = false;

namespace {
// A render target's copy, read by the primitives that sample the target they draw into (draw(): feedback)
struct RtRead {
    GLuint fbo = 0, tex = 0;
    int w = 0, h = 0;
    vk::GpuImage img;  // (M23, Vulkan)
};
std::map<uint32_t, RtRead> g_rt_read;
// (M41, Vulkan) a run of DATE primitives in a render target (gs_draw's loop: consecutive primitives, each in a box of the target no
// other primitive of the run covers) reads one copy made at the run's first: their copies' pixels are the target's as each finds it,
// no draw of the run having touched another's pixels. RAC3_PERF_DATE_RUN=0: a copy of each primitive's box as before (M33c)
struct DateRun {
    const void* list = nullptr;  // (the frame's primitives' vector: a run never crosses frames)
    uint64_t frame = ~0ull;
    size_t last_pi = 0;          // (the run's last primitive: the next must be the one after it)
    uint32_t fbp = 0;
    int w = 0, h = 0;
    int rx0 = 0, ry0 = 0, rx1 = 0, ry1 = 0;  // (what the copy holds)
    std::vector<std::array<int, 4>> px;      // (the pixels each primitive of the run may cover: x0, y0, x1, y1 inclusive)
    bool on = false;
    bool lr = false;
};
DateRun g_date_run;
uint64_t g_date_run_st[3] = {0, 0, 0};  // (primitives: whose copy was taken from the run's; copies made whole; made as a box)
// (M53) RAC3_PERF_DATE_BOX: 1 (default) a run's copy (above: "whole") of the box its primitives cover, not of the whole target; 0 the whole
// target as M41
int perf_date_box() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_DATE_BOX");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
constexpr size_t kDateBoxAhead = 256;  // (the run's next primitives looked at for the box)
// (M53) RAC3_PERF_FB_BOX (Vulkan): 1 (default) a run sampling its own target (feedback) copies the texels its primitives may read - each
// one's texture coordinates' box (s / q over its vertices: every pixel's coordinates lie between them, q of one sign), the filter's
// neighbours and two texels more each side, with its own pixels (the DATE test reads the copy there) - not the whole target; a later
// primitive of the run whose box the copy does not hold has the copy's box and its own copied again (the third, the whole target), before
// the run is drawn (the target as the run found it, as the whole copy held it). A box not worked out (q of both signs, a repeat that
// wraps) copies the whole target. 0: the whole target as before
int perf_fb_box() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_FB_BOX");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
struct FbCopy {
    bool on = false;
    uint32_t fbp = 0;
    int w = 0, h = 0;
    int misses = 0;  // (the run's later primitives that needed more: the second copies its box with the run's, the third the whole)
    std::vector<std::array<int, 4>> rects;  // (x0, y0, x1, y1: what the run's copy holds)
};
FbCopy g_fbc;
constexpr size_t kFbBoxAhead = 1u << 16;  // (the run's next primitives looked at for its box)
constexpr uint64_t kFbTex0Mask = (0x3fffull) | (0xfull << 26) | (0xfull << 30);  // (TEX0's TBP0, TW, TH: the target sampled, its texel scale)
// orig: (none) RAC3_PERF_FB_SWAP (Vulkan): a run of sprites side by side that samples its own target and writes all of every pixel it covers,
// most of the target (the game's filter of the whole frame, each frame): the target's image becomes the copy the run reads and the copy's
// image the target, only what the run leaves uncovered copied back, not the whole target before. 0: the copy as before; the same pixels
int perf_fb_swap() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_FB_SWAP");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
uint64_t g_fb_swap_n = 0;
struct FbSwapReport {
    ~FbSwapReport() {
        if (g_fb_swap_n != 0) std::fprintf(stderr, "[perf] target swapped with its copy (RAC3_PERF_FB_SWAP): %llu runs\n", static_cast<unsigned long long>(g_fb_swap_n));
    }
} g_fb_swap_report;
uint64_t g_fb_box_st[5] = {0, 0, 0, 0, 0};  // (runs' first copies as a box; as the whole target; made whole later; px copied as boxes; boxes widened later)
struct FbBoxReport {
    ~FbBoxReport() {
        if (g_fb_box_st[0] + g_fb_box_st[1] + g_fb_box_st[2] != 0)
            std::fprintf(stderr, "[perf] fb box (M53, RAC3_PERF_FB_BOX=%d): %llu runs' copies as a box, %llu whole, %llu widened later, %llu made whole later; %llu Kpx copied as first boxes\n",
                         perf_fb_box(), static_cast<unsigned long long>(g_fb_box_st[0]), static_cast<unsigned long long>(g_fb_box_st[1]),
                         static_cast<unsigned long long>(g_fb_box_st[4]), static_cast<unsigned long long>(g_fb_box_st[2]), static_cast<unsigned long long>(g_fb_box_st[3] / 1000));
    }
} g_fb_box_report;
// a texel box of a w x h target from coordinates s0..s1 / t0..t1 (normalised) and pixels px0..px1 / py0..py1 (false: the whole)
bool fb_rect(float s0, float s1, float t0, float t1, float px0, float px1, float py0, float py1, bool rep_s, bool rep_t, int w, int h, std::array<int, 4>& o) {
    if (!(s0 <= s1 && t0 <= t1 && px0 <= px1 && py0 <= py1)) return false;  // (NaN, none)
    const float fw = static_cast<float>(w), fh = static_cast<float>(h);
    if (rep_s && (s0 * fw < 2.0f || s1 * fw > fw - 2.0f)) return false;  // (a repeat that may wrap: its far edge read)
    if (rep_t && (t0 * fh < 2.0f || t1 * fh > fh - 2.0f)) return false;
    const float lim = 1e5f;  // (coordinates past this: the whole target; their texels as ints without overflow)
    if (!(std::abs(s0) < lim && std::abs(s1) < lim && std::abs(t0) < lim && std::abs(t1) < lim)) return false;
    auto cl = [](float v, int hi) { return std::clamp(static_cast<int>(v), 0, hi); };
    const int x0 = std::min(cl(std::floor(s0 * fw) - 2.0f, w), cl(std::floor(px0) - 2.0f, w)), x1 = std::max(cl(std::ceil(s1 * fw) + 2.0f, w), cl(std::ceil(px1) + 2.0f, w));
    const int y0 = std::min(cl(std::floor(t0 * fh) - 2.0f, h), cl(std::floor(py0) - 2.0f, h)), y1 = std::max(cl(std::ceil(t1 * fh) + 2.0f, h), cl(std::ceil(py1) + 2.0f, h));
    o = {x0, y0, x1, y1};
    return x1 > x0 && y1 > y0;
}

uint64_t g_date_box_n = 0;  // (the runs' copies made as their primitives' box: counted among the "whole" ones)
uint64_t g_date_lr_st[4] = {0, 0, 0, 0};  // (local read: in-run no barrier, in-pass barrier, pass-entry transition; legacy copies)
bool g_date_lr_vk = false;
struct DateRunReport {
    ~DateRunReport() {
        if (g_date_run_st[0] + g_date_run_st[1] + g_date_run_st[2] != 0)
            std::fprintf(stderr, "[gs_draw] DATE in a render target (M41, Vulkan): %llu primitives read their run's copy, %llu copies of the whole target (M53: %llu of them its run's box), %llu of a box\n",
                         static_cast<unsigned long long>(g_date_run_st[0]), static_cast<unsigned long long>(g_date_run_st[1]), static_cast<unsigned long long>(g_date_box_n),
                         static_cast<unsigned long long>(g_date_run_st[2]));
        if (g_date_lr_vk)
            std::fprintf(stderr, "[perf] DATE local read (M51, RAC3_PERF_DATE_LOCAL_READ=%d): %llu in-run without barrier, %llu in-pass barriers, %llu pass-entry transitions, %llu legacy copies\n",
                         perf_date_local_read(), static_cast<unsigned long long>(g_date_lr_st[0]),
                         static_cast<unsigned long long>(g_date_lr_st[1]), static_cast<unsigned long long>(g_date_lr_st[2]),
                         static_cast<unsigned long long>(g_date_lr_st[3]));
    }
} g_date_run_report;
// orig: (none) RAC3_PERF_SHADOW_MARK (Vulkan): the drop shadows' two DATE fills of the whole frame without copying the whole frame for either.
// The first gives 0x80 to the alpha whose bit 7 is clear and leaves the colour (DATM 0, FIX 0): the larger of the two alphas, a blend.
// From there to the second, which darkens the pixels whose bit 7 is clear, only what was drawn in between can have cleared it: the second
// is drawn, and the target copied for its test, in that box alone. Anything the replica does not draw itself in between (a host's place,
// a batch, a picture) undoes this: the second as before. 0: both as before; the same pixels
int perf_shadow_mark() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_SHADOW_MARK");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
uint64_t g_shadow_mark_st[4] = {0, 0, 0, 0};  // (first fills' primitives by the blend; second ones' not drawn; drawn in the box; after something else)
struct ShadowMarkReport {
    ~ShadowMarkReport() {
        const auto* s = g_shadow_mark_st;
        if (s[0] != 0)
            std::fprintf(stderr, "[perf] shadow fills (RAC3_PERF_SHADOW_MARK): %llu primitives marked by the blend; of the darkening's %llu not drawn, %llu in their shadows' box; undone %llu times\n",
                         static_cast<unsigned long long>(s[0]), static_cast<unsigned long long>(s[1]), static_cast<unsigned long long>(s[2]), static_cast<unsigned long long>(s[3]));
    }
} g_shadow_mark_report;
int perf_date_run() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_DATE_RUN");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}

const RtRead& rt_read_copy(uint32_t page, const RenderTarget& r) {
    RtRead& c = g_rt_read[page];
    if (vk::is_active()) {  // (M23) an RGBA8 image of the target's size
        if (c.img.image == VK_NULL_HANDLE || c.w != r.w || c.h != r.h) {
            vk::destroy_image(c.img);
            if (perf_fb_swap() != 0) {  // (an image as the target's own: the two may change places)
                RenderTarget like;
                like.w = r.w, like.h = r.h;
                vk_target_color(like);
                c.img = like.vc;
            } else vk::create_image(static_cast<uint32_t>(r.w), static_cast<uint32_t>(r.h), VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                 (std::getenv("RAC3_REDRAW") != nullptr ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0),  // (M58, testing: read back)
                             VK_IMAGE_ASPECT_COLOR_BIT, c.img);
            vk_clear_new(c.img, false, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            c.w = r.w;
            c.h = r.h;
            c.fbo = 1;
            c.tex = 1;
        }
        return c;
    }
    if (c.fbo == 0 || c.w != r.w || c.h != r.h) {
        if (c.fbo == 0) {
            glGenFramebuffers(1, &c.fbo);
            glGenTextures(1, &c.tex);
        }
        GLint fb = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fb);
        glBindTexture(GL_TEXTURE_2D, c.tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, r.w, r.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindFramebuffer(GL_FRAMEBUFFER, c.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, c.tex, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fb));
        c.w = r.w;
        c.h = r.h;
    }
    return c;
}
}  // namespace

namespace {
std::chrono::steady_clock::time_point g_read_at;  // (M36) the last GS -> EE read (rt_read, rt_read_z): gpu_split's
struct RtCopy {
    GLuint fbo = 0, tex = 0, depth = 0;
    int w = 0, h = 0;
    int dw = 0, dh = 0;
};
std::map<uint32_t, RtCopy> g_rt_copy;
}  // namespace

void rt_read(std::map<uint32_t, RtPicture>& out) { rt_read(out, true, -1); }
void rt_read(std::map<uint32_t, RtPicture>& out, bool pixels, int only) {
    g_read_at = std::chrono::steady_clock::now();
    if (vk::is_active()) {  // (M23) the targets' colour images read back (waited for), rows from row 0 as GL's
        for (auto& [page, r] : g_rt) {
            if (r.vc.image == VK_NULL_HANDLE) continue;
            if (only >= 0 && page != static_cast<uint32_t>(only)) continue;
            RtPicture& p = out[page];
            p.w = r.lw;
            p.h = r.lh;
            if (!pixels) continue;
            std::vector<uint8_t> phys(static_cast<size_t>(r.w) * static_cast<size_t>(r.h) * 4);
            vk::read_image_region(r.vc, VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, r.w, r.h, 4, phys.data());
            if (r.w == r.lw && r.h == r.lh) {
                p.px = std::move(phys);
                continue;
            }
            p.px.resize(static_cast<size_t>(r.lw) * static_cast<size_t>(r.lh) * 4);
            for (int y = 0; y < r.lh; ++y)
                for (int x = 0; x < r.lw; ++x) {
                    const int px = std::min(r.w - 1, static_cast<int>((static_cast<float>(x) + 0.5f) * r.kx)), py = std::min(r.h - 1, static_cast<int>((static_cast<float>(y) + 0.5f) * r.ky));
                    std::memcpy(&p.px[(static_cast<size_t>(y) * static_cast<size_t>(r.lw) + static_cast<size_t>(x)) * 4], &phys[(static_cast<size_t>(py) * static_cast<size_t>(r.w) + static_cast<size_t>(px)) * 4], 4);
                }
        }
        return;
    }
    GLint fb = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &fb);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    for (const auto& [page, r] : g_rt) {
        if (r.fbo == 0) continue;
        if (only >= 0 && page != static_cast<uint32_t>(only)) continue;
        RtPicture& p = out[page];
        p.w = r.lw;
        p.h = r.lh;
        if (!pixels) continue;
        std::vector<uint8_t> phys(static_cast<size_t>(r.w) * static_cast<size_t>(r.h) * 4);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fbo);
        glReadPixels(0, 0, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE, phys.data());
        if (r.w == r.lw && r.h == r.lh) {
            p.px = std::move(phys);
            continue;
        }
        p.px.resize(static_cast<size_t>(r.lw) * static_cast<size_t>(r.lh) * 4);  // (a scaled target: its GS pixels, the nearest)
        for (int y = 0; y < r.lh; ++y)
            for (int x = 0; x < r.lw; ++x) {
                const int px = std::min(r.w - 1, static_cast<int>((static_cast<float>(x) + 0.5f) * r.kx)), py = std::min(r.h - 1, static_cast<int>((static_cast<float>(y) + 0.5f) * r.ky));
                std::memcpy(&p.px[(static_cast<size_t>(y) * static_cast<size_t>(r.lw) + static_cast<size_t>(x)) * 4], &phys[(static_cast<size_t>(py) * static_cast<size_t>(r.w) + static_cast<size_t>(px)) * 4], 4);
            }
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(fb));
}

// orig: (none) the target rt_read_z reads for the Z buffer at page `zbp`: the one drawn last with that ZBUF, its depth its size
const RenderTarget* zread_target(uint32_t zbp, uint32_t* page_out = nullptr) {
    const RenderTarget* t = nullptr;
    for (const auto& [page, r] : g_rt)
        if (r.fbo != 0 && r.depth != 0 && r.depth_w == r.w && r.depth_h == r.h && r.zbp == static_cast<int>(zbp) && (t == nullptr || r.zuse > t->zuse)) {
            t = &r;
            if (page_out != nullptr) *page_out = page;
        }
    return t;
}
// orig: (none) the depth image's texels rt_read_z reads for the area w x h at (x, y) of target `t`: the part inside the target (its GS
// pixels x0..x1, y0..y1) and, for a scaled target, the image's pixels around it (px0..px1, py0..py1); false: none inside
struct ZRect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool scaled = false;
    int px0 = 0, py0 = 0, px1 = 0, py1 = 0;
};
bool zread_rect(const RenderTarget& t, int x, int y, int w, int h, ZRect& o) {
    o.x0 = std::max(x, 0), o.y0 = std::max(y, 0), o.x1 = std::min(x + w, t.lw), o.y1 = std::min(y + h, t.lh);
    if (o.x1 <= o.x0 || o.y1 <= o.y0) return false;
    o.scaled = !(t.w == t.lw && t.h == t.lh);
    if (!o.scaled) {
        o.px0 = o.x0, o.py0 = o.y0, o.px1 = o.x1, o.py1 = o.y1;
        return true;
    }
    o.px0 = static_cast<int>(static_cast<float>(o.x0) * t.kx), o.py0 = static_cast<int>(static_cast<float>(o.y0) * t.ky);
    o.px1 = std::min(t.w, static_cast<int>(std::ceil(static_cast<float>(o.x1) * t.kx))), o.py1 = std::min(t.h, static_cast<int>(std::ceil(static_cast<float>(o.y1) * t.ky)));
    return true;
}
// orig: (none) (M52) the depth texels of rect `q` of target `t` (page `page`) from the copy made where the frame's Z writes ended, when it
// is this read's: 1 taken into `out`, 0 not (the read as before). `=2` (testing): never taken - read as before, then compared with the
// copy (`chk`: 1 the copy was this read's)
int zcopy_take(uint32_t zbp, int x, int y, int w, int h, const RenderTarget& t, uint32_t page, const ZRect& q, float* out) {
    if (!g_zc.armed) return 0;
    const bool same = g_zc.valid && g_zc.zbp == zbp && g_zc.x == x && g_zc.y == y && g_zc.w == w && g_zc.h == h && g_zc.page == page && g_zc.img == t.vd.image &&
                      g_zc.tw == t.w && g_zc.th == t.h && g_zc.lw == t.lw && g_zc.lh == t.lh && g_zc.kx == t.kx && g_zc.ky == t.ky && g_zc.zpsm == t.zpsm &&
                      g_zc.rx == q.px0 && g_zc.ry == q.py0 && g_zc.rw == q.px1 - q.px0 && g_zc.rh == q.py1 - q.py0;
    if (!same) {
        if (g_zc.valid) ++g_zc.why[4];
        vk::read_fenced_wait(g_zc.fr);
        g_zc.armed = false;
        ++g_zc.unused;
        return 0;
    }
    vk::read_fenced_take(g_zc.fr, out);
    g_zc.armed = false;
    return 1;
}
bool rt_read_z(uint32_t zbp, int x, int y, int w, int h, std::vector<uint32_t>& z) {
    g_read_at = std::chrono::steady_clock::now();
    uint32_t tpage = 0;
    const RenderTarget* t = zread_target(zbp, &tpage);
    if (t == nullptr || w <= 0 || h <= 0) return false;
    z.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
    // (the part inside the target; the rest 0)
    ZRect q;
    if (!zread_rect(*t, x, y, w, h, q)) return true;
    const int x0 = q.x0, y0 = q.y0, x1 = q.x1, y1 = q.y1;
    std::vector<float> d(static_cast<size_t>(x1 - x0) * static_cast<size_t>(y1 - y0));
    const bool vkon = vk::is_active();  // (M23: the depth image read back)
    // (M52) the texels read back, or taken from the copy made where the frame's Z writes ended (not inside the frame's drawing: the read
    // early's serve, RAC3_PERF_READ_EARLY); =2 both, compared
    auto vk_read = [&](int rx, int ry, int rw, int rh, float* out) {
        const int mode = zread_copy_mode();
        if (!g_zc_drawing && mode == 1 && zcopy_take(zbp, x, y, w, h, *t, tpage, q, out) != 0) {
            ++g_zc.used;
            return;
        }
        vk::read_image_region(const_cast<RenderTarget*>(t)->vd, VK_IMAGE_ASPECT_DEPTH_BIT, rx, ry, rw, rh, 4, out);
        if (!g_zc_drawing && mode == 2) {
            std::vector<float> c(static_cast<size_t>(rw) * static_cast<size_t>(rh));
            if (zcopy_take(zbp, x, y, w, h, *t, tpage, q, c.data()) != 0) {
                ++g_zc.compared;
                if (std::memcmp(c.data(), out, c.size() * sizeof(float)) != 0) ++g_zc.differ;
            }
        }
    };
    GLint fb = 0;
    if (!vkon) {
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &fb);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, t->fbo);
    }
    if (!q.scaled) {
        if (vkon) vk_read(x0, y0, x1 - x0, y1 - y0, d.data());
        else glReadPixels(x0, y0, x1 - x0, y1 - y0, GL_DEPTH_COMPONENT, GL_FLOAT, d.data());
    } else {  // (a scaled target: each GS pixel's depth the nearest of its pixels)
        const int px0 = q.px0, py0 = q.py0, px1 = q.px1, py1 = q.py1;
        std::vector<float> pd(static_cast<size_t>(px1 - px0) * static_cast<size_t>(py1 - py0));
        if (vkon) vk_read(px0, py0, px1 - px0, py1 - py0, pd.data());
        else glReadPixels(px0, py0, px1 - px0, py1 - py0, GL_DEPTH_COMPONENT, GL_FLOAT, pd.data());
        for (int yy = y0; yy < y1; ++yy)
            for (int xx = x0; xx < x1; ++xx) {
                const int px = std::clamp(static_cast<int>((static_cast<float>(xx) + 0.5f) * t->kx), px0, px1 - 1), py = std::clamp(static_cast<int>((static_cast<float>(yy) + 0.5f) * t->ky), py0, py1 - 1);
                d[static_cast<size_t>(yy - y0) * static_cast<size_t>(x1 - x0) + static_cast<size_t>(xx - x0)] = pd[static_cast<size_t>(py - py0) * static_cast<size_t>(px1 - px0) + static_cast<size_t>(px - px0)];
            }
    }
    if (!vkon) glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(fb));
    // window depth d = 1 - Z s (draw(): s 2^-32 / 2^-24 / 2^-16 by ZBUF's PSM): Z = (1 - d) / s, the nearest, within the format
    const double s = t->zpsm == 0 ? 1.0 / 4294967296.0 : t->zpsm == 1 ? 1.0 / 16777216.0 : 1.0 / 65536.0;
    const double zmax = t->zpsm == 0 ? 4294967295.0 : t->zpsm == 1 ? 16777215.0 : 65535.0;
    for (int yy = y0; yy < y1; ++yy)
        for (int xx = x0; xx < x1; ++xx) {
            const double v = std::clamp(std::nearbyint((1.0 - static_cast<double>(d[static_cast<size_t>(yy - y0) * static_cast<size_t>(x1 - x0) + static_cast<size_t>(xx - x0)])) / s), 0.0, zmax);
            z[static_cast<size_t>(yy - y) * static_cast<size_t>(w) + static_cast<size_t>(xx - x)] = static_cast<uint32_t>(v);
        }
    return true;
}

// orig: (none) (M36) see gs_draw.h
void gpu_split() {
    static const int mode = [] {
        const char* e = std::getenv("RAC3_PERF_SPLIT_SUBMIT");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    if (mode == 0) return;
    // (1: only while the game reads the GS back - a read in the last second; 2, testing: every frame)
    if (mode == 1 && (g_read_at.time_since_epoch().count() == 0 || std::chrono::steady_clock::now() - g_read_at > std::chrono::seconds(1))) return;
    prof::split_gap(true);  // (M41: the GPU's idle until the next part begins, a segment of its own in the profiler)
    {
        RAC3_PROF_ZONE(kSplitSubmit);  // (M56: the submit's CPU time and moment, the trace's)
        if (vk::is_active()) vk::submit_split();
        else glFlush();
    }
    prof::split_gap(false);
}

namespace {
const ZReadEarly* g_zre = nullptr;  // (M42) the host's early Z read, while the pipelined frame is drawn
}  // namespace
void set_zread_early(const ZReadEarly* hooks) { g_zre = hooks; }

namespace {
const ZReadCopy* g_zcp = nullptr;  // (M52) the host's Z read waiting, its area
}  // namespace
void set_zread_copy(const ZReadCopy* hooks) { g_zcp = hooks; }

// orig: (none) (M52) see gs_draw.h
void zread_copy_point() {
    if (zread_copy_mode() == 0 || !vk::is_active() || !g_zc_drawing || g_zcp == nullptr || g_zc.armed) return;
    if (g_zcp->live() == 0) {
        ++g_zc.missed;
        return;
    }
    uint32_t zbp = 0;
    int x = 0, y = 0, w = 0, h = 0;
    if (!g_zcp->region(zbp, x, y, w, h) || w <= 0 || h <= 0) return;
    uint32_t page = 0;
    const RenderTarget* t = zread_target(zbp, &page);
    ZRect q;
    if (t == nullptr || !zread_rect(*t, x, y, w, h, q)) return;
    if (g_vk_bound == static_cast<int>(page)) vk_bind(-1);  // (the target left as its drawing leaves it: bound again by the next key)
    prof::split_gap(true);  // (as gpu_split: the GPU's idle until the next part begins)
    const bool ok = vk::read_image_region_fenced(const_cast<RenderTarget*>(t)->vd, VK_IMAGE_ASPECT_DEPTH_BIT, q.px0, q.py0, q.px1 - q.px0, q.py1 - q.py0, 4, g_zc.fr);
    prof::split_gap(false);
    if (!ok) return;
    g_zc.armed = g_zc.valid = true;
    g_zc.zbp = zbp, g_zc.x = x, g_zc.y = y, g_zc.w = w, g_zc.h = h;
    g_zc.page = page, g_zc.img = t->vd.image, g_zc.tw = t->w, g_zc.th = t->h, g_zc.lw = t->lw, g_zc.lh = t->lh, g_zc.kx = t->kx, g_zc.ky = t->ky, g_zc.zpsm = t->zpsm;
    g_zc.rx = q.px0, g_zc.ry = q.py0, g_zc.rw = q.px1 - q.px0, g_zc.rh = q.py1 - q.py0;
    ++g_zc.made;
}
void zread_copy_note_zwrite() { zcopy_invalidate(3); }
void zread_copy_report() {
    if (g_zc.made == 0 && g_zc.missed == 0) return;
    std::fprintf(stderr, "[perf] the Z read's copy (M52, RAC3_PERF_ZREAD_COPY=%d): %llu made where the frame's Z writes end (%llu frames the read not yet asked there), "
                         "%llu taken by the read, %llu not (%llu replica batches over its area after it, %llu Z buffer views, %llu depths made, %llu world batches "
                         "writing depth, %llu the read not the copy's)",
                 zread_copy_mode(), static_cast<unsigned long long>(g_zc.made), static_cast<unsigned long long>(g_zc.missed), static_cast<unsigned long long>(g_zc.used),
                 static_cast<unsigned long long>(g_zc.unused), static_cast<unsigned long long>(g_zc.why[0]), static_cast<unsigned long long>(g_zc.why[1]),
                 static_cast<unsigned long long>(g_zc.why[2]), static_cast<unsigned long long>(g_zc.why[3]), static_cast<unsigned long long>(g_zc.why[4]));
    if (zread_copy_mode() == 2) std::fprintf(stderr, "; the check: %llu compared, %llu differ", static_cast<unsigned long long>(g_zc.compared), static_cast<unsigned long long>(g_zc.differ));
    std::fprintf(stderr, "\n");
}

void rt_snapshot(bool restore) {
    if (vk::is_active()) return;  // (M23: the dual check is OpenGL's only)
    GLint fb = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fb);
    glDisable(GL_SCISSOR_TEST);
    // (the screen's copy too: the parts of it a primitive's copy does not cover are what an earlier one left)
    static RenderTarget scr;
    std::map<uint32_t, RenderTarget> all = g_rt;
    if (g_screen_copy != 0) {
        if (scr.fbo == 0) glGenFramebuffers(1, &scr.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, scr.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_screen_copy, 0);
        scr.w = g_screen_w;
        scr.h = g_screen_h;
        all[0xffffffffu] = scr;
    }
    struct Kept {
        int w = 0, h = 0;
        bool depth = false;
    };
    static std::map<uint32_t, Kept> kept;  // (the targets kept: their sizes, a depth buffer of theirs)
    if (!restore) kept.clear();
    for (auto& [page, r] : all) {
        if (r.fbo == 0) continue;
        RtCopy& c = g_rt_copy[page];
        if (restore) {
            const auto k = kept.find(page);
            if (page != 0xffffffffu && (k == kept.end() || k->second.w != r.w || k->second.h != r.h)) {  // (made, or made again, since: made anew)
                RenderTarget& t = g_rt[page];
                glDeleteFramebuffers(1, &t.fbo);
                glDeleteTextures(1, &t.tex);
                if (t.depth != 0) glDeleteRenderbuffers(1, &t.depth);
                g_rt.erase(page);
                ++g_rt_gen;
                continue;
            }
            if (page != 0xffffffffu && !k->second.depth && r.depth != 0) {  // (its depth buffer made since: made anew)
                RenderTarget& t = g_rt[page];
                glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
                glDeleteRenderbuffers(1, &t.depth);
                t.depth = 0;
                t.depth_w = t.depth_h = 0;
                r.depth = 0;
            }
        } else {
            kept[page] = {r.w, r.h, r.depth != 0 && r.depth_w == r.w && r.depth_h == r.h};
        }
        if (c.fbo == 0 || c.w != r.w || c.h != r.h) {
            if (restore) continue;
            if (c.fbo == 0) {
                glGenFramebuffers(1, &c.fbo);
                glGenTextures(1, &c.tex);
            }
            glBindTexture(GL_TEXTURE_2D, c.tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, r.w, r.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glBindFramebuffer(GL_FRAMEBUFFER, c.fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, c.tex, 0);
            c.w = r.w;
            c.h = r.h;
        }
        // (and the depth buffer of a target that has one: the 3D drawn into it is Z-tested)
        GLbitfield what = GL_COLOR_BUFFER_BIT;
        if (r.depth != 0 && r.depth_w == r.w && r.depth_h == r.h) {
            if (c.depth == 0 || c.dw != r.w || c.dh != r.h) {
                if (restore) goto blit;
                if (c.depth == 0) glGenRenderbuffers(1, &c.depth);
                glBindRenderbuffer(GL_RENDERBUFFER, c.depth);
                glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, r.w, r.h);
                glBindRenderbuffer(GL_RENDERBUFFER, 0);
                glBindFramebuffer(GL_FRAMEBUFFER, c.fbo);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, c.depth);
                c.dw = r.w;
                c.dh = r.h;
            }
            what |= GL_DEPTH_BUFFER_BIT;
        }
    blit:
        glBindFramebuffer(GL_READ_FRAMEBUFFER, restore ? c.fbo : r.fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, restore ? r.fbo : c.fbo);
        glBlitFramebuffer(0, 0, r.w, r.h, 0, 0, r.w, r.h, what, GL_NEAREST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fb));
}

uint32_t field(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

namespace {
// (M37) RAC3_PERF_PICTURE_SCALE: 1 (default) scaled_picture's columns worked out once and a row's copy reused by the rows that read the
// same picture row; 0 every pixel's own (as before); 2 (testing) both, compared ([gs picscale] at the first difference, every 500)
int picture_scale_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_PICTURE_SCALE");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
// orig: (none)
// (host) a picture put into a scaled render target (a type-7 primitive: the memory's picture over its pixels): each of the pw x ph
// pixels the picture's GS pixel it lies in, (x / kx, y / ky) clamped to the lw x lh picture
void scaled_picture(const TexImage& t, int lw, int lh, float kx, float ky, int pw, int ph, uint32_t* up) {
    const int mode = picture_scale_mode();
    auto pixel_by_pixel = [&](uint32_t* o) {
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x) {
                const int sx2 = std::min(lw - 1, static_cast<int>(static_cast<float>(x) / kx)), sy2 = std::min(lh - 1, static_cast<int>(static_cast<float>(y) / ky));
                std::memcpy(&o[static_cast<size_t>(y) * static_cast<size_t>(pw) + static_cast<size_t>(x)], &t.px[static_cast<size_t>(sy2) * static_cast<size_t>(t.w) + static_cast<size_t>(sx2)], 4);
            }
    };
    if (mode == 0) {
        pixel_by_pixel(up);
        return;
    }
    static thread_local std::vector<int> cols;
    cols.resize(static_cast<size_t>(pw));
    for (int x = 0; x < pw; ++x) cols[static_cast<size_t>(x)] = std::min(lw - 1, static_cast<int>(static_cast<float>(x) / kx));
    int last = -1;
    for (int y = 0; y < ph; ++y) {
        const int sy2 = std::min(lh - 1, static_cast<int>(static_cast<float>(y) / ky));
        uint32_t* o = up + static_cast<size_t>(y) * static_cast<size_t>(pw);
        if (sy2 == last) {  // (the row before read the same picture row)
            std::memcpy(o, o - pw, static_cast<size_t>(pw) * 4);
            continue;
        }
        const uint32_t* src = t.px.data() + static_cast<size_t>(sy2) * static_cast<size_t>(t.w);
        for (int x = 0; x < pw; ++x) o[x] = src[cols[static_cast<size_t>(x)]];
        last = sy2;
    }
    if (mode == 2) {
        struct Tally {
            uint64_t checks = 0, bad = 0;
            ~Tally() {
                if (checks != 0) std::fprintf(stderr, "[gs picscale] at exit: %llu checked, %llu differ\n", static_cast<unsigned long long>(checks), static_cast<unsigned long long>(bad));
            }
        };
        static Tally tally;
        std::vector<uint32_t> ref(static_cast<size_t>(pw) * static_cast<size_t>(ph));
        pixel_by_pixel(ref.data());
        ++tally.checks;
        if (std::memcmp(ref.data(), up, ref.size() * 4) != 0 && tally.bad++ == 0) std::fprintf(stderr, "[gs picscale] a scaled picture differs (%dx%d)\n", pw, ph);
        if (tally.checks % 500 == 0) std::fprintf(stderr, "[gs picscale] %llu pictures checked, %llu differ\n", static_cast<unsigned long long>(tally.checks), static_cast<unsigned long long>(tally.bad));
    }
}
}  // namespace

namespace {
uint64_t g_draw_calls = 0;  // (testing, RAC3_TEX_HASH=<file>: each upload's texels hashed, with the draw() it was made in)
uint64_t g_stat_gl_up = 0, g_stat_gl_px = 0;  // RAC3_FRAME_PROF: the texture uploads to the GL
// orig: (none)
// (host) g_tex's entry for a key; the last one remembered (texture_stale then texture_for look the same key up; the entries
// do not move)
TexEntry& tex_entry(uint64_t key0, uint64_t texa) {
    static std::pair<uint64_t, uint64_t> s_key{~0ull, ~0ull};
    static TexEntry* s_entry = nullptr;
    if (s_entry == nullptr || s_key.first != key0 || s_key.second != texa) {
        s_key = {key0, texa};
        s_entry = &g_tex[s_key];
    }
    return *s_entry;
}
}  // namespace
uint32_t texture_for(const Gs& gs, uint64_t tex0, uint64_t texa, const TexImage* img) {
    const uint64_t key0 = tex0 & 0x1fffffffffffffffull;  // CLD not part of the image
    TexEntry& e = tex_entry(key0, texa);
    // the image the primitive sampled (its id), or the memory as it is now (its generation)
    const uint64_t ver = img != nullptr ? img->id : gs.generation() | (1ull << 63);
    if (e.made() && e.gen == ver) return e.id;
    // Host UI atlases keep logical GS coordinates at any pixel density.
    // Upload the immutable snapshot at its physical dimensions on both APIs.
    const bool host_ui = img && (img->id >> 63) != 0;
    const int tw = host_ui ? img->w : 1 << std::min(10u, field(tex0, 26, 4));
    const int th = host_ui ? img->h : 1 << std::min(10u, field(tex0, 30, 4));
    std::vector<uint32_t> px;
    if (img == nullptr) {
        px.resize(static_cast<size_t>(tw) * th);
        for (int y = 0; y < th; ++y)
            for (int x = 0; x < tw; ++x) px[static_cast<size_t>(y) * tw + x] = gs.texel(tex0, texa, x, y);
    }
    if (vk::is_active()) {  // (M23) the texture's image (made again for another size), uploaded in the frame's commands
        if (e.img.image == VK_NULL_HANDLE || e.img.width != static_cast<uint32_t>(tw) || e.img.height != static_cast<uint32_t>(th)) {
            vk::destroy_image(e.img);
            vk::create_image(static_cast<uint32_t>(tw), static_cast<uint32_t>(th), VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT, e.img);
        }
        vk::upload_image_2d(e.img, img != nullptr ? static_cast<const void*>(img->px.data()) : static_cast<const void*>(px.data()), static_cast<size_t>(tw) * static_cast<size_t>(th) * 4, 0, 0, tw, th);
    } else {
        if (e.id == 0) glGenTextures(1, &e.id);
        glBindTexture(GL_TEXTURE_2D, e.id);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, img != nullptr ? img->px.data() : px.data());
    }
    ++g_stat_gl_up;
    static FILE* s_hash = [] { const char* f = std::getenv("RAC3_TEX_HASH"); return f != nullptr ? std::fopen(f, "w") : nullptr; }();
    if (s_hash != nullptr) {  // testing: a hash of each upload's texels, with the draw() it was made in
        const uint32_t* q = img != nullptr ? img->px.data() : px.data();
        uint64_t h = 1469598103934665603ull;
        for (size_t i = 0; i < static_cast<size_t>(tw) * th; ++i) h = (h ^ q[i]) * 1099511628211ull;
        std::fprintf(s_hash, "%llu %016llx %016llx %d %d %016llx\n", static_cast<unsigned long long>(g_draw_calls), static_cast<unsigned long long>(key0), static_cast<unsigned long long>(texa), tw, th, static_cast<unsigned long long>(h));
    }
    g_stat_gl_px += static_cast<uint64_t>(tw) * th;
    e.gen = ver;
    return e.id;
}

namespace {
uint64_t g_stat_calls = 0, g_stat_prims = 0, g_stat_draws = 0, g_stat_stale = 0;
double g_stat_draw_ms = 0;  // RAC3_FRAME_PROF: the draw's primitives and GL draws
// true when texture_for() would upload (so it changes the texture the GL has under its id)
bool texture_stale(const Gs& gs, uint64_t tex0, uint64_t texa, const TexImage* img) {
    const uint64_t key0 = tex0 & 0x1fffffffffffffffull;
    const TexEntry& e = tex_entry(key0, texa);
    const uint64_t ver = img != nullptr ? img->id : gs.generation() | (1ull << 63);
    return !(e.made() && e.gen == ver);
}

// testing (RAC3_GS_GPULOG=<drawn frame>,..): those frames' GPU time by the replica's flushes: a timestamp before and after each,
// gpulog_frame() reads them back some frames later
struct GpuLog {
    VkQueryPool pool = VK_NULL_HANDLE;
    std::vector<std::string> what;  // (one a timestamp; empty: the end of the one before)
    bool on = false;
    uint64_t frame = 0, at = 0;
} g_gpulog;
constexpr uint32_t kGpuLogMax = 8192;
bool gpulog_on() { return g_gpulog.on && g_gpulog.what.size() + 2 < kGpuLogMax; }
void gpulog_mark(const char* what) {
    vkCmdWriteTimestamp(vk::cmd(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_gpulog.pool, static_cast<uint32_t>(g_gpulog.what.size()));
    g_gpulog.what.emplace_back(what != nullptr ? what : "");
}
struct V {
    float x, y;
    float r, g, b, a;
    float s, t, q;
    float d;  // window depth (0.5 without depth)
    float f;  // the vertex's fog byte (XYZF2's F)
    float c0 = 1.0f, c1 = 1.0f, c2 = 0.0f, c3 = 0.0f;  // a glyph's sampling clamp (s0, t0, s1, t1; s0 > s1: none)
};
struct DrawLocs {
    GLint fb = -1, rt = -1, scale_x = -1, fge = -1, fog_col = -1;
    GLint tme = -1, tfx = -1, tcc = -1, ate = -1, atst = -1, aref = -1, afail = -1, pass = -1;
    GLint scr_tex = -1, date = -1, datm = -1, scr_map = -1;
    GLint mip_n = -1, mip_lo = -1, mip_lcm = -1, mip_mxl = -1, mip_k = -1, mip_l = -1;
    GLint depth_mode = -1, depth_ab = -1;  // (a batch program's: the window depth of the GS's Z, mode 0 none: 0.5)
} g_loc;
// (host) the MRP's batch programs (batch_program): their uniforms' locations; the drawers by kind
std::map<GLuint, DrawLocs> g_prog_locs;
std::map<uint32_t, BatchDrawer> g_drawers;
uint64_t g_stat_segs = 0, g_stat_seg_skip = 0;
void find_locs(GLuint prog, DrawLocs& l) {
    l.fb = glGetUniformLocation(prog, "uFb");
    l.rt = glGetUniformLocation(prog, "uRt");
    l.scale_x = glGetUniformLocation(prog, "uScaleX");
    l.fge = glGetUniformLocation(prog, "uFge");
    l.fog_col = glGetUniformLocation(prog, "uFogCol");
    l.tme = glGetUniformLocation(prog, "uTme");
    l.tfx = glGetUniformLocation(prog, "uTfx");
    l.tcc = glGetUniformLocation(prog, "uTcc");
    l.ate = glGetUniformLocation(prog, "uAte");
    l.atst = glGetUniformLocation(prog, "uAtst");
    l.aref = glGetUniformLocation(prog, "uAref");
    l.afail = glGetUniformLocation(prog, "uAfail");
    l.pass = glGetUniformLocation(prog, "uPass");
    l.scr_tex = glGetUniformLocation(prog, "uScrTex");
    l.date = glGetUniformLocation(prog, "uDate");
    l.datm = glGetUniformLocation(prog, "uDatm");
    l.scr_map = glGetUniformLocation(prog, "uScrMap");
    l.mip_n = glGetUniformLocation(prog, "uMipN");
    l.mip_lo = glGetUniformLocation(prog, "uMipLo");
    l.mip_lcm = glGetUniformLocation(prog, "uMipLcm");
    l.mip_mxl = glGetUniformLocation(prog, "uMipMxl");
    l.mip_k = glGetUniformLocation(prog, "uMipK");
    l.mip_l = glGetUniformLocation(prog, "uMipL");
    l.depth_mode = glGetUniformLocation(prog, "uDepthMode");
    l.depth_ab = glGetUniformLocation(prog, "uDepthAB");
    glUseProgram(prog);
    glUniform1i(glGetUniformLocation(prog, "uTexture"), 0);
    glUniform1i(glGetUniformLocation(prog, "uScreen"), 1);
    glUniform1i(glGetUniformLocation(prog, "uMip1"), 2);
    glUniform1i(glGetUniformLocation(prog, "uMip2"), 3);
    glUniform1i(glGetUniformLocation(prog, "uMip3"), 4);
}
}  // namespace

unsigned batch_program(const char* vs) {
    if (vk::is_active()) return 0;  // (M23: the batch MRP's drawers are OpenGL's: none with Vulkan)
    draw_init();
    // (the replica's fragment shader, the same source: the same code)
    const GLuint prog = glCreateProgram();
    glAttachShader(prog, compile(GL_VERTEX_SHADER, vs));
    glAttachShader(prog, compile(GL_FRAGMENT_SHADER, FS));
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(prog, sizeof log, nullptr, log);
        std::fprintf(stderr, "[gs_draw] batch program: %s\n", log);
        return 0;
    }
    find_locs(prog, g_prog_locs[prog]);
    glUseProgram(g_prog);
    return prog;
}

void set_batch_drawer(uint32_t kind, const BatchDrawer& d) { g_drawers[kind] = d; }

// orig: (none) the characters' and the drop shadows' count (0x437b48, 0x4a0830): volumes drawn into the frame's alpha alone (FBMSK 0xffffff)
// with the frame itself as their texture, modulated: the far faces At * 130 / 128, the near ones At * 127 / 128, from 0x80; where the near
// face is seen and the far one is not (the ground inside the volume) bit 7 is left clear, and the DATE darkening falls there. Each face must
// find what the one before wrote. The run's one copy of the target (feedback) gave every face 0x80: the last one, the near, won, and the
// whole volume was darkened (upright boxes round the robots' feet). Here the count is the blending's, without a copy: one up, one down; bit
// 7 as the GS's product leaves it, whose steps are 2 above 0x80 and 1 below. 1 up, 2 down, 0 not such a draw; RAC3_GS_ALPHA_COUNT=0 as before
int alpha_count(const Primitive& p) {
    static const bool on = std::getenv("RAC3_GS_ALPHA_COUNT") == nullptr || std::atoi(std::getenv("RAC3_GS_ALPHA_COUNT")) != 0;
    const DrawState& st = p.st;
    if (!on || p.type != 3 || p.batch != nullptr || p.v.size() < 3 || field(st.frame, 32, 32) != 0xffffffu || field(st.frame, 24, 6) != 0) return 0;
    if (field(st.prim, 4, 1) == 0 || field(st.tex0, 0, 14) != field(st.frame, 0, 9) * 32 || field(st.tex0, 20, 6) != 0) return 0;  // (its own texture)
    if (field(st.tex0, 34, 1) == 0 || field(st.tex0, 35, 2) != 0 || field(st.test, 14, 1) != 0) return 0;  // (the alpha modulated; no DATE)
    if (field(st.test, 0, 1) != 0 && field(st.test, 1, 3) != 1 && !(field(st.test, 1, 3) == 0 && field(st.test, 12, 2) == 1)) return 0;  // (every pixel's colour written)
    const int a = p.v[0].a;
    if (p.v[1].a != a || p.v[2].a != a || a < 120 || a > 136 || a == 128) return 0;
    return a > 128 ? 1 : 2;
}
// the drop shadows' first fill (perf_shadow_mark): a sprite that writes alpha 0x80 where the target's bit 7 is clear, the colour as it is
bool alpha_mark(const Primitive& p) {
    const DrawState& st = p.st;
    if (p.type != 6 || p.batch != nullptr || p.v.size() != 2 || p.v[0].a != 128 || p.v[1].a != 128) return false;
    if (field(st.test, 14, 2) != 1 || field(st.prim, 4, 1) != 0 || field(st.frame, 56, 8) != 0) return false;  // (DATE, DATM 0; no texture; the alpha written)
    if (field(st.prim, 6, 1) == 0 || field(st.alpha, 0, 8) != 0x64 || field(st.alpha, 32, 8) != 0) return false;  // ((Cs - Cd) FIX + Cd, FIX 0)
    const bool never = field(st.test, 0, 1) != 0 && field(st.test, 1, 3) == 0 && field(st.test, 12, 2) == 1;  // (every pixel's colour, no Z)
    if (!never && field(st.test, 0, 1) != 0 && field(st.test, 1, 3) != 1) return false;
    if (field(st.test, 16, 1) != 0 && field(st.test, 17, 2) != 1) return false;  // (the Z test ALWAYS)
    return never || field(st.test, 16, 1) == 0 || field(st.zbuf, 32, 1) != 0;
}
void count_state(int count) {
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ONE);
    glBlendEquationSeparate(GL_FUNC_ADD, count == 1 ? GL_FUNC_ADD : GL_FUNC_REVERSE_SUBTRACT);
}
void blend_state(const DrawState& st, bool to_rt) {
    if (!field(st.prim, 6, 1)) {
        glDisable(GL_BLEND);
        return;
    }
    glEnable(GL_BLEND);
    // ALPHA: Cv = (A - B) C + D, A / B / D one of Cs (0), Cd (1), 0 (2; 3 is reserved, read as 0), C one of As (0), Ad (1), FIX (2)
    const uint32_t A = field(st.alpha, 0, 2), B = field(st.alpha, 2, 2), C = field(st.alpha, 4, 2), D = field(st.alpha, 6, 2);
    const float fix = static_cast<float>(field(st.alpha, 32, 8)) / 128.0f;
    glBlendColor(0, 0, 0, std::min(fix, 1.0f));
    const GLenum cf = C == 2 ? GL_CONSTANT_ALPHA : (C == 1 ? GL_DST_ALPHA : GL_SRC_ALPHA);
    const GLenum cf1 = C == 2 ? GL_ONE_MINUS_CONSTANT_ALPHA : (C == 1 ? GL_ONE_MINUS_DST_ALPHA : GL_ONE_MINUS_SRC_ALPHA);
    // the factor of Cs and of Cd in that sum, k0 + k1 C (k0, k1 of -1, 0, 1), as a GL factor and its sign; every ALPHA but the two
    // that give a factor 1 + C (A = D, B = 0) maps exactly (those: 1). Before, the combinations without a case of their own were
    // drawn as (Cs - Cd) C + Cd: Orxon's O2 barriers' second pass (Cd - Cs) FIX, ALPHA 0xa1, was drawn as the source - opaque black
    auto factor = [&](uint32_t who, GLenum& f) {
        const int k0 = D == who ? 1 : 0, k1 = (A == who ? 1 : 0) - (B == who ? 1 : 0);
        if (k1 == 0) {
            f = k0 != 0 ? GL_ONE : GL_ZERO;
            return 1;
        }
        if (k0 == 0) {
            f = cf;
            return k1;
        }
        f = k1 < 0 ? cf1 : GL_ONE;  // (1 - C; 1 + C, not a GL factor: 1)
        return 1;
    };
    GLenum sf = GL_ZERO, df = GL_ZERO;
    const int ss = factor(0, sf), ds = factor(1, df);
    // (the GS blends the colour; the alpha written is the source's)
    if (ss >= 0 && ds >= 0) {
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    } else if (ss < 0 && ds >= 0) {  // Cd df - Cs sf
        glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_ADD);
    } else if (ss >= 0) {  // Cs sf - Cd df
        glBlendEquationSeparate(GL_FUNC_SUBTRACT, GL_FUNC_ADD);
    } else {  // (-(Cs + Cd) C: below 0, clamped to black)
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        sf = df = GL_ZERO;
    }
    if (to_rt) {
        auto as_gs = [](GLenum f) -> GLenum {
            if (f == GL_SRC_ALPHA) return GL_SRC1_ALPHA;
            if (f == GL_ONE_MINUS_SRC_ALPHA) return GL_ONE_MINUS_SRC1_ALPHA;
            return f;
        };
        sf = as_gs(sf);
        df = as_gs(df);
    }
    glBlendFuncSeparate(sf, df, GL_ONE, GL_ZERO);
}

// orig: (none) (M23) blend_state's choice for Vulkan: the same factors and equations, Vulkan's enums, into `o` (vk_blend, vk_sf,
// vk_df, vk_op, vk_fix: the constant alpha FIX)
void vk_blend_of(const DrawState& st, bool to_rt, HostState& o) {
    o.vk_blend = field(st.prim, 6, 1) != 0;
    o.vk_sf = VK_BLEND_FACTOR_ONE;
    o.vk_df = VK_BLEND_FACTOR_ZERO;
    o.vk_op = VK_BLEND_OP_ADD;
    o.vk_fix = 0.0f;
    if (!o.vk_blend) return;
    const uint32_t A = field(st.alpha, 0, 2), B = field(st.alpha, 2, 2), C = field(st.alpha, 4, 2), D = field(st.alpha, 6, 2);
    o.vk_fix = std::min(static_cast<float>(field(st.alpha, 32, 8)) / 128.0f, 1.0f);
    const VkBlendFactor cf = C == 2 ? VK_BLEND_FACTOR_CONSTANT_ALPHA : (C == 1 ? VK_BLEND_FACTOR_DST_ALPHA : VK_BLEND_FACTOR_SRC_ALPHA);
    const VkBlendFactor cf1 = C == 2 ? VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA : (C == 1 ? VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
    auto factor = [&](uint32_t who, VkBlendFactor& f) {
        const int k0 = D == who ? 1 : 0, k1 = (A == who ? 1 : 0) - (B == who ? 1 : 0);
        if (k1 == 0) {
            f = k0 != 0 ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ZERO;
            return 1;
        }
        if (k0 == 0) {
            f = cf;
            return k1;
        }
        f = k1 < 0 ? cf1 : VK_BLEND_FACTOR_ONE;
        return 1;
    };
    VkBlendFactor sf = VK_BLEND_FACTOR_ZERO, df = VK_BLEND_FACTOR_ZERO;
    const int ss = factor(0, sf), ds = factor(1, df);
    VkBlendOp op = VK_BLEND_OP_ADD;
    if (ss >= 0 && ds >= 0) op = VK_BLEND_OP_ADD;
    else if (ss < 0 && ds >= 0) op = VK_BLEND_OP_REVERSE_SUBTRACT;
    else if (ss >= 0) op = VK_BLEND_OP_SUBTRACT;
    else sf = df = VK_BLEND_FACTOR_ZERO;
#if defined(__ANDROID__)
    if (to_rt && vk::has_dual_src_blend()) {
#else
    if (to_rt) {
#endif
        auto as_gs = [](VkBlendFactor f) {
            if (f == VK_BLEND_FACTOR_SRC_ALPHA) return VK_BLEND_FACTOR_SRC1_ALPHA;
            if (f == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA) return VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
            return f;
        };
        sf = as_gs(sf);
        df = as_gs(df);
    }
    o.vk_sf = sf;
    o.vk_df = df;
    o.vk_op = op;
}

// orig: (none) (M59) gs_draw.h
bool perf_original_on(int mode) {
    if (mode == 0 || (!g_color_original && mode != 3)) return false;
    return mode != 2 || !vk::is_active() || (vk::frame_number() & 1) != 0;
}
// orig: (none) (M59) gs_draw.h
FxCounts& fx_counts() {
    static FxCounts c;
    return c;
}

// orig: (none) see gs_draw.h: draw_list's per-primitive decisions for a projected 3D primitive of state `st`, applied at once
bool host_bind(const HostDrawCtx& c, const DrawState& st, HostState& o) {
    const Viewport& v = c.v;
    const uint32_t fbp = field(st.frame, 0, 9);
    if (v.skip_fbp >= 0 && static_cast<int>(fbp) == v.skip_fbp) return false;
    auto psm16 = [](uint32_t psm) { return psm == 0x02 || psm == 0x0a; };
    const bool vkon = vk::is_active();
    const uint32_t f_fbw = field(st.frame, 16, 6);
    const uint32_t f_psm = field(st.frame, 24, 6);
    const int rw = std::max(64, static_cast<int>(f_fbw) * 64), rh = std::max(rw, 512);
    RenderTarget* cached_rt = nullptr;
    if (vkon && vk::state_cache_enabled()) {
        struct HbSlot {
            bool valid = false;
            uint32_t fbp = 0, f_fbw = 0, f_psm = 0;
            const std::set<uint32_t>* sampled_ptr = nullptr;
            uint64_t sampled_gen = 0, rt_gen = 0;
            int screen_fbp = 0, rt_min_fbp = 0, screen_psm = 0, screen_fbw = 0;
            float rt_kx = 0, rt_ky = 0;
            int rt_fbw = 0;
            bool to_rt = false;
            RenderTarget* rt = nullptr;
        };
        static HbSlot s_hb[4];
        HbSlot& sl = s_hb[(fbp ^ f_fbw) & 3u];
        if (sl.valid && sl.fbp == fbp && sl.f_fbw == f_fbw && sl.f_psm == f_psm &&
            sl.sampled_ptr == c.sampled && sl.sampled_gen == g_sampled_gen && sl.rt_gen == g_rt_gen &&
            sl.screen_fbp == v.screen_fbp && sl.rt_min_fbp == v.rt_min_fbp && sl.screen_psm == v.screen_psm &&
            sl.screen_fbw == v.screen_fbw && sl.rt_kx == g_rt_kx && sl.rt_ky == g_rt_ky && sl.rt_fbw == g_rt_fbw &&
            (!sl.to_rt || (sl.rt != nullptr && !rt_stale(*sl.rt, rw, rh)))) {
            o.to_rt = sl.to_rt;
            cached_rt = sl.rt;
        } else {
            const bool sampled = c.sampled != nullptr && c.sampled->count(fbp * 32) != 0;
            o.to_rt = static_cast<int>(fbp) != v.screen_fbp &&
                      (sampled || (v.rt_min_fbp >= 0 && static_cast<int>(fbp) >= v.rt_min_fbp) ||
                       (v.screen_psm >= 0 && psm16(f_psm) && !psm16(static_cast<uint32_t>(v.screen_psm))) ||
                       (v.screen_fbw > 0 && static_cast<int>(f_fbw) != v.screen_fbw));
            cached_rt = o.to_rt ? &render_target(fbp, rw, rh) : nullptr;
            sl = {true, fbp, f_fbw, f_psm, c.sampled, g_sampled_gen, g_rt_gen,
                  v.screen_fbp, v.rt_min_fbp, v.screen_psm, v.screen_fbw, g_rt_kx, g_rt_ky, g_rt_fbw,
                  o.to_rt, cached_rt};
        }
    } else {
        const bool sampled = c.sampled != nullptr && c.sampled->count(fbp * 32) != 0;
        o.to_rt = static_cast<int>(fbp) != v.screen_fbp &&
                  (sampled || (v.rt_min_fbp >= 0 && static_cast<int>(fbp) >= v.rt_min_fbp) ||
                   (v.screen_psm >= 0 && psm16(f_psm) && !psm16(static_cast<uint32_t>(v.screen_psm))) ||
                   (v.screen_fbw > 0 && static_cast<int>(f_fbw) != v.screen_fbw));
    }
    const uint32_t ztst = field(st.test, 17, 2);
    const bool rt_z = o.to_rt && field(st.test, 16, 1) != 0;
    const double rt_zs = field(st.zbuf, 24, 4) == 0 ? 1.0 / 4294967296.0 : field(st.zbuf, 24, 4) == 1 ? 1.0 / 16777216.0 : 1.0 / 65536.0;
    o.ztest = rt_z || (c.depth != nullptr && !o.to_rt && field(st.test, 16, 1) != 0 && ztst != 1);
    o.ztst = static_cast<int>(ztst);
    o.zwrite = o.ztest && field(st.zbuf, 32, 1) == 0;
    o.fbmsk = field(st.frame, 32, 32);
    const int ate = static_cast<int>(field(st.test, 0, 1)), atst = static_cast<int>(field(st.test, 1, 3)), afail = static_cast<int>(field(st.test, 12, 2));
    static const bool no_split = std::getenv("RAC3_GS_AFAIL_SPLIT") != nullptr && std::atoi(std::getenv("RAC3_GS_AFAIL_SPLIT")) == 0;
    o.split = !no_split && o.ztest && o.zwrite && ate != 0 && atst != 1 && afail != 0;
    o.rgb_only = ate != 0 && atst == 0 && afail == 3;
    static const bool s_fog = std::getenv("RAC3_GS_FOG") != nullptr;
    o.fog = s_fog;
    o.depth_mode = rt_z ? 2 : o.ztest ? 1 : 0;
    o.dab[0] = o.dab[1] = o.dab[2] = o.dab[3] = 0.0f;
    if (rt_z) {
        o.dab[0] = static_cast<float>(rt_zs);
    } else if (o.ztest) {
        const float ah = static_cast<float>(c.depth->a), bh = static_cast<float>(c.depth->b);
        o.dab[0] = ah;
        o.dab[1] = static_cast<float>(c.depth->a - static_cast<double>(ah));
        o.dab[2] = bh;
        o.dab[3] = static_cast<float>(c.depth->b - static_cast<double>(bh));
    }
    int x0 = static_cast<int>(field(st.scissor, 0, 11)), x1 = static_cast<int>(field(st.scissor, 16, 11));
    int y0 = static_cast<int>(field(st.scissor, 32, 11)), y1 = static_cast<int>(field(st.scissor, 48, 11));
    auto scissor = [vkon](int sx, int sy, int sw, int sh) {
        if (vkon) vk::set_scissor(true, sx, sy, sw, sh);
        else {
            glEnable(GL_SCISSOR_TEST);
            glScissor(sx, sy, sw, sh);
        }
    };
    if (o.to_rt) {
        RenderTarget& r = cached_rt != nullptr ? *cached_rt : render_target(fbp, rw, rh);
        if (rt_z) {
            r.zbp = static_cast<int>(field(st.zbuf, 0, 9));
            r.zpsm = field(st.zbuf, 24, 4);
            r.zuse = ++g_zuse;
            render_target_depth(r);
        }
        if (vkon) {
            vk_bind(static_cast<int>(fbp));
            vk::set_viewport(0, 0, r.w, r.h);
        } else {
            glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
            glViewport(0, 0, r.w, r.h);
        }
        o.fbw = static_cast<float>(r.lw);
        o.fbh = static_cast<float>(r.lh);
        o.rt = 1;
        o.sx = 1.0f;
        if (r.kx == 1.0f && r.ky == 1.0f) scissor(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
        else scissor(static_cast<int>(std::lround(static_cast<float>(x0) * r.kx)), static_cast<int>(std::lround(static_cast<float>(y0) * r.ky)),
                     static_cast<int>(std::lround(static_cast<float>(x1 + 1) * r.kx)) - static_cast<int>(std::lround(static_cast<float>(x0) * r.kx)),
                     static_cast<int>(std::lround(static_cast<float>(y1 + 1) * r.ky)) - static_cast<int>(std::lround(static_cast<float>(y0) * r.ky)));
    } else {
        if (vkon) {
            vk_bind(-1);
            vk::set_viewport(v.x, v.y, v.w, v.h);
        } else {
            glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(c.screen_fbo));
            glViewport(v.x, v.y, v.w, v.h);
        }
        o.fbw = c.fb_w;
        o.fbh = c.fb_h;
        o.rt = 0;
        o.sx = (v.xscale_3d != v.xscale || v.xscale < 1.0f) ? v.xscale_3d : v.xscale;
        const float FB_W = c.fb_w, FB_H = c.fb_h, sx = o.sx;
        auto wx = [&](float x) { return static_cast<float>(v.x) + ((std::clamp(x, 0.0f, FB_W) / FB_W * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(v.w); };
        const float sy = static_cast<float>(v.h) / FB_H;
        const bool wide = sx < 1.0f && !v.cut_3d;
        const int sx0 = wide && x0 <= 0 ? v.x : static_cast<int>(wx(static_cast<float>(x0)));
        const int sx1 = wide && static_cast<float>(x1 + 1) >= FB_W ? v.x + v.w : static_cast<int>(wx(static_cast<float>(x1 + 1)));
        scissor(sx0, static_cast<int>(static_cast<float>(v.y) + static_cast<float>(v.h) - static_cast<float>(y1 + 1) * sy), sx1 - sx0,
                static_cast<int>(static_cast<float>(y1 - y0 + 1) * sy));
    }
    const uint32_t m = o.fbmsk;
    if (vkon) {
        o.vk_mask = ((m & 0xffu) != 0xffu ? 1u : 0u) | ((m & 0xff00u) != 0xff00u ? 2u : 0u) | ((m & 0xff0000u) != 0xff0000u ? 4u : 0u) |
                    ((m & 0xff000000u) != 0xff000000u ? 8u : 0u);
        vk_blend_of(st, o.to_rt, o);
#if defined(__ANDROID__)
        // uRt=2 keeps target coordinates but can use output alpha for the GS
        // blend factor. Never replace raw alpha when the target stores it.
        if (o.to_rt && o.vk_blend && !(o.vk_mask & VK_COLOR_COMPONENT_A_BIT) && !vk::has_dual_src_blend()) o.rt = 2;
#endif
        o.vk_cmp = !o.ztest ? VK_COMPARE_OP_ALWAYS : ztst == 0 ? VK_COMPARE_OP_NEVER : ztst == 1 ? VK_COMPARE_OP_ALWAYS : ztst == 2 ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS;
        return true;
    }
    glColorMask((m & 0xffu) != 0xffu, (m & 0xff00u) != 0xff00u, (m & 0xff0000u) != 0xff0000u, (m & 0xff000000u) != 0xff000000u);
    blend_state(st, o.to_rt);
    if (o.ztest) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(ztst == 0 ? GL_NEVER : ztst == 1 ? GL_ALWAYS : ztst == 2 ? GL_LEQUAL : GL_LESS);
        glDepthMask(o.zwrite ? GL_TRUE : GL_FALSE);
    } else {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
    }
    return true;
}

// ---- (M23) the replica's drawing with Vulkan (docs/vulkan.md): the GL program's uniforms as push constants, its five samplers as a
// set, a pipeline per GL state the replica sets (the blend, the colour mask, the depth test, the target's formats); the targets bound
// on vk_context's stack (vk_bind), viewports and scissors as the GL's (the images in OpenGL's orientation) ----
namespace {
struct VkPush {
    float uFb[2];
    float uScaleX;
    int32_t uRt;
    float uFogCol[3];
    int32_t uFge;
    float uScrMap[4];
    int32_t uTme, uTfx, uTcc, uAte, uAtst, uAref, uAfail, uPass, uScrTex, uDate, uDatm, uMipN, uMipLo, uMipLcm, uMipMxl;
    float uMipK, uMipL;
    int32_t _pad[3];
};
static_assert(sizeof(VkPush) == 128);
struct VkPipeKey {
    int topo = 0;
    bool zt = false, zw = false;
    int cmp = 0;
    bool blend = false;
    int sf = 0, df = 0, op = 0;
    uint32_t mask = 0xf;
    int count = 0;  // (alpha_count; 3 alpha_mark, Vulkan)
    int dfmt = 0;
    bool stencil = false;
    int prog = 0;  // (0 the replica's, 1 the Z buffer views', 2 the replica's DATE local read, 3 + n the big fills' g_vfull_fs[n])
    uint64_t packed() const {  // (a hash map's key)
        auto f = [](int v) { return static_cast<uint64_t>(static_cast<uint32_t>(v)); };
        return f(topo) | f(zt) << 4 | f(zw) << 5 | f(cmp) << 6 | f(blend) << 9 | f(sf) << 10 | f(df) << 15 | f(op) << 20 | static_cast<uint64_t>(mask) << 24 | f(count) << 28 |
               (f(dfmt) & 0xffff) << 32 | f(stencil) << 48 | f(prog) << 49 | f(dyn) << 52;
    }
    bool dyn = false;  // (M44) the depth's write and compare and the colour writes' enable dynamic (zw, cmp left 0 in the key)
};
VkShaderModule g_vvs = VK_NULL_HANDLE, g_vfs = VK_NULL_HANDLE, g_vdate_fs = VK_NULL_HANDLE, g_zvs = VK_NULL_HANDLE, g_zfs = VK_NULL_HANDLE;
VkShaderModule g_vfull_fs[3] = {};  // flat, flat with DATE, textured
VkDescriptorSetLayout g_vset = VK_NULL_HANDLE, g_vdate_set = VK_NULL_HANDLE, g_zset = VK_NULL_HANDLE;
VkPipelineLayout g_vlayout = VK_NULL_HANDLE, g_vdate_layout = VK_NULL_HANDLE, g_zlayout = VK_NULL_HANDLE;
std::unordered_map<uint64_t, VkPipeline> g_vpipes;
vk::GpuImage g_vscreen;  // the screen's copy (the primitives that read the frame: DATE, the frame as a texture)
vk::GpuImage g_vzdepth;  // the Z buffer views' copy of a target's depth
uint64_t g_vk_skipped_batches = 0;
void vk_draw_shutdown() {
    const VkDevice d = vk::device();
    for (auto& [k, p] : g_vpipes) vkDestroyPipeline(d, p, nullptr);
    g_vpipes.clear();
    for (VkShaderModule* m : {&g_vvs, &g_vfs, &g_vdate_fs, &g_zvs, &g_zfs, &g_vfull_fs[0], &g_vfull_fs[1], &g_vfull_fs[2]})
        if (*m != VK_NULL_HANDLE) vkDestroyShaderModule(d, *m, nullptr), *m = VK_NULL_HANDLE;
    for (VkPipelineLayout* l : {&g_vlayout, &g_vdate_layout, &g_zlayout})
        if (*l != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, *l, nullptr), *l = VK_NULL_HANDLE;
    for (VkDescriptorSetLayout* l : {&g_vset, &g_vdate_set, &g_zset})
        if (*l != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(d, *l, nullptr), *l = VK_NULL_HANDLE;
    vk::destroy_image_now(g_vscreen);
    vk::destroy_image_now(g_vzdepth);
    for (auto& [p, r] : g_rt) {
        vk::destroy_image_now(r.vc);
        vk::destroy_image_now(r.vd);
    }
    g_rt.clear();
    ++g_rt_gen;
    for (PooledImage& pi : g_rt_pool) vk::destroy_image_now(pi.img);  // (M28b)
    g_rt_pool.clear();
    for (auto& [p, c] : g_rt_read) vk::destroy_image_now(c.img);
    g_rt_read.clear();
    vk::read_fenced_free(g_zc.fr);  // (M52)
    g_zc.armed = g_zc.valid = false;
    for (auto& [k, e] : g_tex) vk::destroy_image_now(e.img);
    g_tex.clear();
    g_vk_bound = -1;
    g_vk_bound_rt = nullptr;
    g_vk_bound_lr = false;
    g_vk_blend_rpid = 0;
    g_vk_blend_fix = -1.0f;
}
VkDescriptorSetLayout vk_set_layout(int n, bool last_input = false) {
    std::vector<VkDescriptorSetLayoutBinding> b(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        b[static_cast<size_t>(i)].binding = static_cast<uint32_t>(i);
        b[static_cast<size_t>(i)].descriptorType = (last_input && i == n - 1) ? VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT
                                                                              : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[static_cast<size_t>(i)].descriptorCount = 1;
        b[static_cast<size_t>(i)].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    ci.bindingCount = static_cast<uint32_t>(n);
    ci.pBindings = b.data();
    VkDescriptorSetLayout l = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(vk::device(), &ci, nullptr, &l);
    return l;
}
VkPipelineLayout vk_pipe_layout(VkDescriptorSetLayout set, uint32_t push) {
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, push};
    VkPipelineLayoutCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    ci.setLayoutCount = 1;
    ci.pSetLayouts = &set;
    ci.pushConstantRangeCount = 1;
    ci.pPushConstantRanges = &pcr;
    VkPipelineLayout l = VK_NULL_HANDLE;
    vkCreatePipelineLayout(vk::device(), &ci, nullptr, &l);
    return l;
}
void vk_draw_init() {
    g_date_lr_vk = true;
    if (g_vlayout != VK_NULL_HANDLE) return;
    vk::register_shutdown_callback(vk_draw_shutdown);
    g_vvs = vk::create_shader_module(vk::shaders::kGsDrawVs, sizeof(vk::shaders::kGsDrawVs));
    g_vfs = vk::create_shader_module(vk::shaders::kGsDrawFs, sizeof(vk::shaders::kGsDrawFs));
    g_vdate_fs = vk::create_shader_module(vk::shaders::kGsDrawDateFs, sizeof(vk::shaders::kGsDrawDateFs));
    g_vfull_fs[0] = vk::create_shader_module(vk::shaders::kGsDrawFlatFs, sizeof(vk::shaders::kGsDrawFlatFs));
    g_vfull_fs[1] = vk::create_shader_module(vk::shaders::kGsDrawFlatDateFs, sizeof(vk::shaders::kGsDrawFlatDateFs));
    g_vfull_fs[2] = vk::create_shader_module(vk::shaders::kGsDrawTexFs, sizeof(vk::shaders::kGsDrawTexFs));
    g_zvs = vk::create_shader_module(vk::shaders::kGsZfxVs, sizeof(vk::shaders::kGsZfxVs));
    g_zfs = vk::create_shader_module(vk::shaders::kGsZfxFs, sizeof(vk::shaders::kGsZfxFs));
    g_vset = vk_set_layout(5);
    g_vdate_set = vk_set_layout(6, true);
    g_zset = vk_set_layout(2);
    g_vlayout = vk_pipe_layout(g_vset, sizeof(VkPush));
    g_vdate_layout = vk_pipe_layout(g_vdate_set, sizeof(VkPush));
    g_zlayout = vk_pipe_layout(g_zset, 64);
}
// the bound target's depth format (the frame's own: the window's depth and stencil; a render target's D32, or none yet)
void vk_target_formats(VkPipeKey& k) {
    if (g_vk_bound < 0) {
        k.dfmt = static_cast<int>(vk::depth_stencil_format());
        k.stencil = true;
        return;
    }
    const RenderTarget& r = (vk::state_cache_enabled() && g_vk_bound_rt != nullptr) ? *g_vk_bound_rt : g_rt[static_cast<uint32_t>(g_vk_bound)];
    k.dfmt = r.vd.image != VK_NULL_HANDLE ? static_cast<int>(VK_FORMAT_D32_SFLOAT) : 0;
    k.stencil = false;
}
// orig: (none) RAC3_PERF_FULL_PROG (Vulkan): the replica's fills of the frame (its clear, the DATE darkenings, a picture or a target over
// it all) at a wide window's size, each some 1 ms of an integrated GPU with the program of every state. Bit 0: those drawn
// by a program of their state (full_prog); bit 1: an alpha test NEVER's Z pass, all of whose pixels the program discards
// unless AFAIL is ZB_ONLY, not drawn. Default both, 0 as before; the same pixels
int perf_full_prog() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_FULL_PROG");
        return e == nullptr ? 3 : std::atoi(e);
    }();
    return m;
}
VkPipeline vk_pipe(const VkPipeKey& k) {
    const auto it = g_vpipes.find(k.packed());
    if (it != g_vpipes.end()) return it->second;
    vk::GraphicsPipelineDesc d{};
    d.layout = k.prog == 0 || k.prog >= 3 ? g_vlayout : k.prog == 2 ? g_vdate_layout : g_zlayout;
    d.vs = k.prog != 1 ? g_vvs : g_zvs;
    d.fs = k.prog >= 3 ? g_vfull_fs[k.prog - 3] : k.prog == 0 ? g_vfs : k.prog == 2 ? g_vdate_fs : g_zfs;
    d.topology = static_cast<VkPrimitiveTopology>(k.topo);
    d.cull_mode = VK_CULL_MODE_NONE;
    d.depth_test = k.zt;
    d.depth_write = k.zw;
    d.depth_compare = static_cast<VkCompareOp>(k.cmp);
    d.blend_enable = k.blend;
    d.src_color_blend = static_cast<VkBlendFactor>(k.sf);
    d.dst_color_blend = static_cast<VkBlendFactor>(k.df);
    d.color_blend_op = static_cast<VkBlendOp>(k.op);
    d.src_alpha_blend = VK_BLEND_FACTOR_ONE;
    d.dst_alpha_blend = VK_BLEND_FACTOR_ZERO;
    d.alpha_blend_op = VK_BLEND_OP_ADD;
    if (k.count != 0) {
        d.blend_enable = true;
        d.dst_alpha_blend = VK_BLEND_FACTOR_ONE;
        d.alpha_blend_op = k.count == 1 ? VK_BLEND_OP_ADD : k.count == 2 ? VK_BLEND_OP_REVERSE_SUBTRACT : VK_BLEND_OP_MAX;
    }
    d.color_write_mask = k.mask;
    d.has_depth_attachment = k.dfmt != 0;
    d.has_stencil_attachment = k.stencil;
    if (k.dyn) {  // (M44)
        d.depth_write = true;
        d.depth_compare = VK_COMPARE_OP_ALWAYS;
        d.extra_dynamic_states = {VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_COLOR_WRITE_ENABLE_EXT};
    }
    if (k.prog != 1) {
        d.vertex_bindings = {{0, sizeof(V), VK_VERTEX_INPUT_RATE_VERTEX}};
        d.vertex_attribs = {
            {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
            {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 2 * sizeof(float)},
            {2, 0, VK_FORMAT_R32G32B32_SFLOAT, 6 * sizeof(float)},
            {3, 0, VK_FORMAT_R32_SFLOAT, 9 * sizeof(float)},
            {4, 0, VK_FORMAT_R32_SFLOAT, 10 * sizeof(float)},
            {5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 11 * sizeof(float)},
        };
    } else {
        d.vertex_bindings = {{0, 2 * sizeof(float), VK_VERTEX_INPUT_RATE_VERTEX}};
        d.vertex_attribs = {{0, 0, VK_FORMAT_R32G32_SFLOAT, 0}};
    }
    const VkPipeline p = vk::create_graphics_pipeline(d);
    g_vpipes[k.packed()] = p;
    return p;
}
VkDescriptorImageInfo vk_image_info(VkImageView view, VkSampler smp) {
    VkDescriptorImageInfo i{};
    i.sampler = smp;
    i.imageView = view;
    i.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    return i;
}
void vk_write_set(VkDescriptorSet set, const VkDescriptorImageInfo* infos, int n) {
    std::vector<VkWriteDescriptorSet> w(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        VkWriteDescriptorSet& x = w[static_cast<size_t>(i)];
        x.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        x.dstSet = set;
        x.dstBinding = static_cast<uint32_t>(i);
        x.descriptorCount = 1;
        x.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        x.pImageInfo = &infos[i];
    }
    vkUpdateDescriptorSets(vk::device(), static_cast<uint32_t>(n), w.data(), 0, nullptr);
}
// orig: (none) (M44, RAC3_PERF_REPLICA_SET) the replica's draws' sets (set 0: the texture, the screen's copy, three mip levels, each an
// image and a sampler) kept for the Vulkan frame by those five: a flush whose five another flush of the frame already had binds that set
// again (no allocation, no writes: the same descriptors, the same draws). Per Vulkan frame (its pools are reset at its start). Flat
// table, open addressing, a slot of another frame free. `=0`: a set a flush as before
int replica_set_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_REPLICA_SET");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
struct RepSetSlot {
    uint64_t frame = ~0ull;
    uint64_t hash = 0;
    VkImageView v[5] = {};
    VkSampler s[5] = {};
    VkDescriptorSet set = VK_NULL_HANDLE;
};
std::vector<RepSetSlot> g_rep_sets;
size_t g_rep_sets_used = 0;
uint64_t g_rep_sets_frame = ~0ull;
uint64_t g_rep_set_st[2] = {0, 0};  // (bound again, made)
struct RepSetReport {
    ~RepSetReport() {
        if (g_rep_set_st[0] + g_rep_set_st[1] != 0)
            std::fprintf(stderr, "[perf] the replica's sets (RAC3_PERF_REPLICA_SET, Vulkan): %llu bound again, %llu made\n",
                         static_cast<unsigned long long>(g_rep_set_st[0]), static_cast<unsigned long long>(g_rep_set_st[1]));
    }
} g_rep_set_report;
VkDescriptorSet vk_date_set(const VkDescriptorImageInfo* infos, VkImageView input_view) {
    const VkDescriptorSet set = vk::alloc_descriptor_set(g_vdate_set);
    VkDescriptorImageInfo in_info{};
    in_info.sampler = VK_NULL_HANDLE;
    in_info.imageView = input_view;
    in_info.imageLayout = VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR;
    VkWriteDescriptorSet w[6]{};
    for (int i = 0; i < 6; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set;
        w[i].dstBinding = static_cast<uint32_t>(i);
        w[i].descriptorCount = 1;
        w[i].descriptorType = i < 5 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
        w[i].pImageInfo = i < 5 ? &infos[i] : &in_info;
    }
    vkUpdateDescriptorSets(vk::device(), 6, w, 0, nullptr);
    return set;
}
VkDescriptorSet vk_replica_set(const VkDescriptorImageInfo* infos) {
    const int mode = replica_set_mode();
    auto fresh = [&] {
        const VkDescriptorSet set = vk::alloc_descriptor_set(g_vset);
        vk_write_set(set, infos, 5);
        return set;
    };
    if (mode == 0) return fresh();
    const uint64_t frame = vk::frame_number();
    if (g_rep_sets_frame != frame) g_rep_sets_frame = frame, g_rep_sets_used = 0;
    if (g_rep_sets.empty() || 2 * (g_rep_sets_used + 1) > g_rep_sets.size()) {  // (at most half full: grown, this frame's put again)
        std::vector<RepSetSlot> old = std::move(g_rep_sets);
        g_rep_sets.assign(std::max<size_t>(1024, 2 * old.size()), RepSetSlot{});
        g_rep_sets_used = 0;
        for (const RepSetSlot& o : old)
            if (o.frame == frame) {
                size_t i = o.hash & (g_rep_sets.size() - 1);
                while (g_rep_sets[i].frame == frame) i = (i + 1) & (g_rep_sets.size() - 1);
                g_rep_sets[i] = o;
                ++g_rep_sets_used;
            }
    }
    uint64_t h = 0x9e3779b97f4a7c15ull;
    for (int i = 0; i < 5; ++i) {
        h = (h ^ reinterpret_cast<uintptr_t>(infos[i].imageView)) * 0xbf58476d1ce4e5b9ull;
        h = (h ^ reinterpret_cast<uintptr_t>(infos[i].sampler)) * 0x94d049bb133111ebull;
        h ^= h >> 31;
    }
    auto same = [&](const RepSetSlot& sl) {
        for (int i = 0; i < 5; ++i)
            if (sl.v[i] != infos[i].imageView || sl.s[i] != infos[i].sampler) return false;
        return true;
    };
    for (size_t i = h & (g_rep_sets.size() - 1);; i = (i + 1) & (g_rep_sets.size() - 1)) {
        RepSetSlot& sl = g_rep_sets[i];
        if (sl.frame == frame && sl.hash == h && same(sl)) {
            ++g_rep_set_st[0];
            return sl.set;
        }
        if (sl.frame != frame) {
            ++g_rep_set_st[1];
            sl.frame = frame;
            sl.hash = h;
            for (int j = 0; j < 5; ++j) sl.v[j] = infos[j].imageView, sl.s[j] = infos[j].sampler;
            sl.set = fresh();
            ++g_rep_sets_used;
            return sl.set;
        }
    }
}
// orig: (none) (M44, RAC3_PERF_REPLICA_DYN) the replica's AFAIL split (the Z pass, then the colour pass) with one pipeline, as the world's
// batches (mrp_world_renderer.cpp world_dyn_on): the two passes' pipelines differ only in the colour writes and the depth's write and
// compare, set per pass as dynamic state. `=0`: two pipelines as before
bool replica_dyn_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_REPLICA_DYN");
        return (e == nullptr || std::atoi(e) != 0) && vk::has_color_write_enable();
    }();
    return on;
}
// orig: (none) (M60, RAC3_PERF_REPLICA_REPLACE) a replica blend that is a replace - CONSTANT_ALPHA / ONE_MINUS_CONSTANT_ALPHA, ADD, the
// constant 1.0 (ALPHA FIX 0x80 and up) - drawn with blending off: Cs x 1 + Cd x 0 = Cs, the same picture (proved, docs/rendering.md "M60").
// With blending on, the 890M (RADV, GFX11.5) now and then lost such a draw's write on one 2 x 2 quad when draws were in flight together
// (the replica's two-layer surfaces, level 20: 17 in 300,000 redraws; 0 in 380,000 with it off). `=0`: blended as before
bool replica_replace_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_REPLICA_REPLACE");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
// an image sampled now: in the shaders' layout (a render target drawn into before: its rendering ended by the transition)
void vk_sampled(vk::GpuImage& img) {
    if (img.layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) vk::transition_image(vk::cmd(), img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}
}  // namespace

namespace {
// orig: (none) (M23) the Vulkan target the drawing goes to: -1 the frame's own (vk_context's main images, the bottom of its stack),
// else the render target at that page, pushed on the stack (one at a time)
void vk_bind(int want, bool want_lr) {
    if (g_vk_bound == want && (want < 0 || !want_lr || g_vk_bound_lr)) return;
    if (g_vk_bound >= 0) vk::pop_target();
    g_vk_bound = -1;
    g_vk_bound_rt = nullptr;
    g_vk_bound_lr = false;
    if (want < 0) return;
    RenderTarget& r = g_rt[static_cast<uint32_t>(want)];
    if (r.vc.image == VK_NULL_HANDLE) return;
    vk::RenderTarget t{};
    t.color_view = r.vc.view;
    t.color_format = r.vc.format;
    if (r.vd.image != VK_NULL_HANDLE) {
        t.depth_view = r.vd.view;
        t.depth_format = r.vd.format;
    }
    t.width = static_cast<uint32_t>(r.w);
    t.height = static_cast<uint32_t>(r.h);
    t.local_read = want_lr;
    vk::push_target(t);
    g_vk_bound = want;
    g_vk_bound_rt = &r;
    g_vk_bound_lr = want_lr;
}
}  // namespace

// orig: (none) gs_draw_vk.h
int vk_bound_page() { return g_vk_bound; }
// orig: (none)
vk::GpuImage* vk_bound_color() {
    if (g_vk_bound < 0) return &vk::active_color_image();
    RenderTarget& r = (vk::state_cache_enabled() && g_vk_bound_rt != nullptr) ? *g_vk_bound_rt : g_rt[static_cast<uint32_t>(g_vk_bound)];
    return &r.vc;
}
// orig: (none)
vk::GpuImage* vk_bound_depth() {
    if (g_vk_bound < 0) return &vk::active_depth_image();
    RenderTarget& r = (vk::state_cache_enabled() && g_vk_bound_rt != nullptr) ? *g_vk_bound_rt : g_rt[static_cast<uint32_t>(g_vk_bound)];
    return r.vd.image != VK_NULL_HANDLE ? &r.vd : nullptr;
}
// orig: (none)
vk::GpuImage* vk_rt_color(uint32_t fbp, int* lw, int* lh) {
    const auto it = g_rt.find(fbp);
    if (it == g_rt.end() || it->second.vc.image == VK_NULL_HANDLE) return nullptr;
    if (lw != nullptr) *lw = it->second.lw;
    if (lh != nullptr) *lh = it->second.lh;
    return &it->second.vc;
}
// orig: (none)
vk::GpuImage* vk_rt_depth(uint32_t fbp) {
    const auto it = g_rt.find(fbp);
    return it == g_rt.end() || it->second.vd.image == VK_NULL_HANDLE ? nullptr : &it->second.vd;
}
// orig: (none) (M58) gs_draw_vk.h
void vk_targets_original(bool original) {
    g_color_original = original;
    if (!vk::is_active()) return;
    int zmoved = 0;
    for (auto& [page, r] : g_rt) {  // (M57: the depth follows the setting too, what it holds copied)
        if (r.vd.image == VK_NULL_HANDLE || r.depth_w != r.w || r.depth_h != r.h || r.zplain == depth_plain(r.w)) continue;
        if (g_vk_bound >= 0) vk_bind(-1);
        vk::GpuImage was = r.vd;
        const bool was_plain = r.zplain;
        r.vd = vk::GpuImage{};
        vk_target_depth(r);
        if (r.vd.image == VK_NULL_HANDLE) {  // (none could be made: the one it has, tried again at the next frame)
            r.vd = was;
            r.zplain = was_plain;
            continue;
        }
        const VkImageLayout in = was.layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : was.layout;
        vk::copy_image(was, 0, 0, r.vd, 0, 0, r.w, r.h, VK_IMAGE_ASPECT_DEPTH_BIT, in, in);
        rt_image_release(was, was_plain);
        zcopy_invalidate(2);  // (M52)
        ++g_rt_gen;
        ++zmoved;
    }
    if (zmoved != 0) std::fprintf(stderr, "[gs] Graphics %s: %d depth targets made again\n", original ? "Original" : "Enhanced", zmoved);
    const bool plain = color_plain();
    int moved = 0, failed = 0;
    for (auto& [page, r] : g_rt) {
        if (r.vc.image == VK_NULL_HANDLE || r.plain == plain) continue;
        if (g_vk_bound >= 0) vk_bind(-1);
        if (moved + failed == 0) {  // (M59) the other kind's pooled images, which no target takes now, let go even if none can be made: the next tries find their memory
            for (PooledImage& p : g_rt_pool)
                if (p.plain != plain && p.img.format == VK_FORMAT_R8G8B8A8_UNORM) vk::destroy_image(p.img);  // (once the frames that may use it are done)
            std::erase_if(g_rt_pool, [](const PooledImage& p) { return p.img.image == VK_NULL_HANDLE; });
        }
        vk::GpuImage was = r.vc;
        const bool was_plain = r.plain;
        r.vc = vk::GpuImage{};
        vk_target_color(r);
        if (r.vc.image == VK_NULL_HANDLE) {  // (none could be made: the one it has, tried again at the next frame)
            r.vc = was;
            r.plain = was_plain;
            ++failed;
            continue;
        }
        const VkImageLayout in = was.layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : was.layout;
        vk::copy_image(was, 0, 0, r.vc, 0, 0, r.w, r.h, VK_IMAGE_ASPECT_COLOR_BIT, in, in);
        vk::destroy_image(was);  // (once the frames that may use it are done; not kept: no target takes one of that kind now)
        ++g_rt_gen;
        ++moved;
    }
    if (moved != 0) std::fprintf(stderr, "[gs] Graphics %s: %d colour targets made %s the driver's compression\n", original ? "Original" : "Enhanced", moved, plain ? "without" : "with");
    static bool s_failed = false;  // (M59: said once, until every target has been made)
    if (failed != 0 && !s_failed)
        std::fprintf(stderr, "[gs] Graphics %s: %d colour targets could not be made %s the driver's compression, kept as they are; tried again every frame\n",
                     original ? "Original" : "Enhanced", failed, plain ? "without" : "with");
    s_failed = failed != 0;
}
// orig: (none)
vk::GpuImage* vk_rt_copy(uint32_t fbp) {
    const auto it = g_rt_read.find(fbp);
    return it == g_rt_read.end() || it->second.img.image == VK_NULL_HANDLE ? nullptr : &it->second.img;
}
// orig: (none)
void vk_unbind() { vk_bind(-1); }
// orig: (none)
void vk_ready(float fix) {
    vk::GpuImage* c = vk_bound_color();
    vk::GpuImage* d = vk_bound_depth();
    const VkImageLayout want_cl = vk::current_target().local_read
        ? VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR
        : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    if (c != nullptr && c->layout != want_cl) vk::transition_image(vk::cmd(), *c, want_cl);
    if (d != nullptr && d->layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL)
        vk::transition_image(vk::cmd(), *d, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    vk::ensure_rendering();
    if (fix >= 0.0f) {
        const uint64_t rpid = vk::render_pass_id();
        if (!vk::state_cache_enabled() || rpid != g_vk_blend_rpid || fix != g_vk_blend_fix) {
            const float bc[4] = {0.0f, 0.0f, 0.0f, fix};
            vkCmdSetBlendConstants(vk::cmd(), bc);
            g_vk_blend_rpid = rpid;
            g_vk_blend_fix = fix;
        }
    }
}
// orig: (none)
void vk_pipeline_state(const HostState& hs, vk::GraphicsPipelineDesc& d) {
    d.depth_test = hs.ztest;
    d.depth_write = hs.ztest && hs.zwrite;
    d.depth_compare = static_cast<VkCompareOp>(hs.vk_cmp);
    d.blend_enable = hs.vk_blend;
    d.src_color_blend = static_cast<VkBlendFactor>(hs.vk_sf);
    d.dst_color_blend = static_cast<VkBlendFactor>(hs.vk_df);
    d.color_blend_op = static_cast<VkBlendOp>(hs.vk_op);
    d.src_alpha_blend = VK_BLEND_FACTOR_ONE;
    d.dst_alpha_blend = VK_BLEND_FACTOR_ZERO;
    d.alpha_blend_op = VK_BLEND_OP_ADD;
    d.color_write_mask = hs.vk_mask;
    VkPipeKey k;
    vk_target_formats(k);
    d.has_depth_attachment = k.dfmt != 0;
    d.has_stencil_attachment = k.stencil;
    if (k.dfmt == 0) d.depth_test = d.depth_write = false;
}
// orig: (none)
vk::GpuImage* vk_texture_for(const Gs& gs, uint64_t tex0, uint64_t texa, const TexImage* img) {
    texture_for(gs, tex0, texa, img);
    return &tex_entry(tex0 & 0x1fffffffffffffffull, texa).img;
}

void draw_init() {
    if (vk::is_active()) {  // (M23)
        vk_draw_init();
        return;
    }
    if (g_prog != 0) return;
    g_prog = glCreateProgram();
    glAttachShader(g_prog, compile(GL_VERTEX_SHADER, VS));
    glAttachShader(g_prog, compile(GL_FRAGMENT_SHADER, FS));
    glLinkProgram(g_prog);
    find_locs(g_prog, g_loc);
    g_prog_locs[g_prog] = g_loc;
    glGenVertexArrays(1, &g_vao);
    glGenBuffers(1, &g_vbo);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(0));
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(2 * sizeof(float)));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(6 * sizeof(float)));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(9 * sizeof(float)));
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(10 * sizeof(float)));
    glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(11 * sizeof(float)));
    glEnableVertexAttribArray(5);
    glEnableVertexAttribArray(3);
    glEnableVertexAttribArray(4);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);
}

namespace {
void draw_list(const Gs& gs, const std::vector<Primitive>& prims, bool fx_external, const Gs::TexStats* tex, int win_w, int win_h, float FB_W, float FB_H,
               const DepthMap* depth, const Viewport* vp, int prim_filter, size_t from, size_t to);
}  // namespace

void gpulog_frame() {
    static const char* const env = std::getenv("RAC3_GS_GPULOG");
    if (env == nullptr) return;
    GpuLog& g = g_gpulog;
    ++g.frame;
    if (g.on && g.what.size() > 0) g.on = false;
    if (!g.what.empty() && g.frame == g.at + 6) {
        std::vector<uint64_t> t(g.what.size());
        vkGetQueryPoolResults(vk::device(), g.pool, 0, static_cast<uint32_t>(t.size()), t.size() * 8, t.data(), 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
        const double ms = 1e-5;  // (the Radeon's 100 MHz clock)
        std::printf("[gpulog] frame %llu: %zu marks, %.3f ms first to last\n", static_cast<unsigned long long>(g.at), t.size(), static_cast<double>(t.back() - t.front()) * ms);
        for (size_t i = 0; i + 1 < t.size(); i += 2)
            std::printf("[gpulog] %4zu gap %.4f draw %.4f %s\n", i / 2, i ? static_cast<double>(t[i] - t[i - 1]) * ms : 0.0, static_cast<double>(t[i + 1] - t[i]) * ms, g.what[i].c_str());
        g.what.clear();
    }
    for (const char* p = env; *p != '\0';) {
        if (std::strtoull(p, nullptr, 10) == g.frame && g.what.empty()) {
            if (g.pool == VK_NULL_HANDLE) {
                VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                ci.queryType = VK_QUERY_TYPE_TIMESTAMP, ci.queryCount = kGpuLogMax;
                if (vkCreateQueryPool(vk::device(), &ci, nullptr, &g.pool) != VK_SUCCESS) return;
            }
            vkResetQueryPool(vk::device(), g.pool, 0, kGpuLogMax);
            g.on = true, g.at = g.frame;
        }
        const char* c = std::strchr(p, ',');
        if (c == nullptr) break;
        p = c + 1;
    }
}
void draw(const Gs& gs, int win_w, int win_h, float FB_W, float FB_H, const DepthMap* depth, const Viewport* vp, int prim_filter, size_t from, size_t to) {
    draw_list(gs, gs.primitives(), gs.fx_external(), nullptr, win_w, win_h, FB_W, FB_H, depth, vp, prim_filter, from, to);
}

// orig: (none)
void draw(const Gs& gs, const std::vector<Primitive>& prims, bool fx_external, const Gs::TexStats& tex, int win_w, int win_h, float FB_W, float FB_H,
          const DepthMap* depth, const Viewport* vp) {
    draw_list(gs, prims, fx_external, &tex, win_w, win_h, FB_W, FB_H, depth, vp, 0, 0, SIZE_MAX);
}

namespace {
// orig: (none) The GS's own memory views of a render target's Z buffer, which the host keeps as a depth buffer (window depth
// d = 1 - Z s, s 2^-24 for Z24): a draw into the Z buffer's pages as colour, and a 16-bit view of a 32-bit target sampling the Z
// buffer as a 16-bit texture (Aquatos' depth haze, level 8, the screen effect after the particles: the Z inverted, then its low half
// moved into the frame's alpha by 8-pixel CT16 strips, then the far pixels blended with a blurred copy by that alpha). The GS reads
// and writes the same bytes; the host has the depth buffer and the target's texture: both done here on them, pixel for pixel.
const char* ZFX_VS = R"(
#version 330 core
layout (location = 0) in vec2 aPos;
uniform vec2 uFb;
void main() { gl_Position = vec4(aPos.x / uFb.x * 2.0 - 1.0, aPos.y / uFb.y * 2.0 - 1.0, 0.0, 1.0); }
)";
// mode 0: Z' = 0xffffff - Z (Z24: d' = (Z + 1) 2^-24 with Z 2^-24 = 1 - d, exact in float); mode 1: the 16-bit half `uDst` (0 R/G,
// 1 B/A) of each pixel written from the 16-bit half `uSrc` of its Z (0 bits 0..15, 1 bits 16..23) read as a CT16 texel (5:5:5:1, the
// alpha bit TEXA's TA0 / TA1, AEM), the texture function (TFX modulate / decal, TCC) with the vertex colour, packed back to 16 bits
// and merged under FBMSK's 16-bit form
const char* ZFX_FS = R"(
#version 330 core
uniform sampler2D uDepth;
uniform sampler2D uColor;
uniform int uMode, uDst, uSrc, uTfx, uTcc, uTa0, uTa1, uAem, uM16;
uniform ivec4 uVc;
out vec4 FragColor;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    float d = texelFetch(uDepth, p, 0).r;
    float zf = 1.0 - d;
    if (uMode == 0) {
        gl_FragDepth = zf + 5.9604644775390625e-8;
        FragColor = vec4(0.0);
        return;
    }
    gl_FragDepth = d;
    uint z = uint(clamp(round(zf * 16777216.0), 0.0, 16777215.0));
    uint s = uSrc == 0 ? (z & 0xffffu) : (z >> 16);
    int r = int(s & 31u) << 3, g = int((s >> 5) & 31u) << 3, b = int((s >> 10) & 31u) << 3;
    int a = (s & 0x8000u) != 0u ? uTa1 : ((uAem != 0 && (s & 0x7fffu) == 0u) ? 0 : uTa0);
    if (uTfx == 0) {
        r = min(255, (r * uVc.r) >> 7); g = min(255, (g * uVc.g) >> 7); b = min(255, (b * uVc.b) >> 7);
        a = uTcc != 0 ? min(255, (a * uVc.a) >> 7) : uVc.a;
    } else {
        a = uTcc != 0 ? a : uVc.a;
    }
    uint o16 = uint(r >> 3) | (uint(g >> 3) << 5) | (uint(b >> 3) << 10) | (uint(a >> 7) << 15);
    vec4 old = texelFetch(uColor, p, 0);
    uint lo = uint(round((uDst == 0 ? old.r : old.b) * 255.0)), hi = uint(round((uDst == 0 ? old.g : old.a) * 255.0));
    uint m = uint(uM16);
    uint n16 = ((lo | (hi << 8)) & m) | (o16 & ~m & 0xffffu);
    float nl = float(n16 & 0xffu) / 255.0, nh = float(n16 >> 8) / 255.0;
    FragColor = uDst == 0 ? vec4(nl, nh, old.b, old.a) : vec4(old.r, old.g, nl, nh);
}
)";
struct Zfx {
    GLuint prog = 0, vao = 0, vbo = 0;
    GLint fb = -1, depth = -1, color = -1, mode = -1, dst = -1, src = -1, tfx = -1, tcc = -1, ta0 = -1, ta1 = -1, aem = -1, m16 = -1, vc = -1;
    GLuint dfbo = 0, dtex = 0, dummy = 0;  // the depth buffer's copy (a texture), sampled
    int dw = 0, dh = 0;
};
Zfx g_zfx;
void zfx_init() {
    Zfx& z = g_zfx;
    if (z.prog != 0) return;
    z.prog = glCreateProgram();
    GLuint vs = compile(GL_VERTEX_SHADER, ZFX_VS), fs = compile(GL_FRAGMENT_SHADER, ZFX_FS);
    glAttachShader(z.prog, vs);
    glAttachShader(z.prog, fs);
    glLinkProgram(z.prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    z.fb = glGetUniformLocation(z.prog, "uFb");
    z.depth = glGetUniformLocation(z.prog, "uDepth");
    z.color = glGetUniformLocation(z.prog, "uColor");
    z.mode = glGetUniformLocation(z.prog, "uMode");
    z.dst = glGetUniformLocation(z.prog, "uDst");
    z.src = glGetUniformLocation(z.prog, "uSrc");
    z.tfx = glGetUniformLocation(z.prog, "uTfx");
    z.tcc = glGetUniformLocation(z.prog, "uTcc");
    z.ta0 = glGetUniformLocation(z.prog, "uTa0");
    z.ta1 = glGetUniformLocation(z.prog, "uTa1");
    z.aem = glGetUniformLocation(z.prog, "uAem");
    z.m16 = glGetUniformLocation(z.prog, "uM16");
    z.vc = glGetUniformLocation(z.prog, "uVc");
    glGenVertexArrays(1, &z.vao);
    glGenBuffers(1, &z.vbo);
    glBindVertexArray(z.vao);
    glBindBuffer(GL_ARRAY_BUFFER, z.vbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glBindVertexArray(0);
}
// orig: (none) the CT32 block (page-local, 8 x 8 pixels: x / 8, y / 8) holding the CT16 half block at page-local (x, y) (x a multiple
// of 8, y of 8), and which half (0 the pixels' low 16 bits, 1 the high): the GS's layouts (the Z formats' blocks are the colour ones'
// swizzled alike, so the relation holds for Z32 / Z16 too)
void ct16_half_block(uint32_t x, uint32_t y, uint32_t& bx, uint32_t& by, uint32_t& half) {
    static const std::array<uint16_t, 32> inv = [] {
        std::array<uint16_t, 32> t{};
        for (uint32_t yy = 0; yy < 32; yy += 8)
            for (uint32_t xx = 0; xx < 64; xx += 8) t[(Gs::addr32(0, 1, xx, yy) / 256) & 31] = static_cast<uint16_t>((yy / 8) << 8 | (xx / 8));
        return t;
    }();
    const uint32_t a = Gs::addr16(0, 1, x, y, false);
    const uint16_t b = inv[(a / 256) & 31];
    bx = b & 0xff;
    by = b >> 8;
    half = (a >> 1) & 1;
}
// orig: (none) the depth buffer of `r` copied into g_zfx's texture (bound on unit 2 afterwards: uDepth)
void zfx_copy_depth(const RenderTarget& r) {
    Zfx& z = g_zfx;
    if (z.dfbo == 0 || z.dw != r.w || z.dh != r.h) {
        if (z.dfbo == 0) {
            glGenFramebuffers(1, &z.dfbo);
            glGenTextures(1, &z.dtex);
        }
        glBindTexture(GL_TEXTURE_2D, z.dtex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, r.w, r.h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        glBindFramebuffer(GL_FRAMEBUFFER, z.dfbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, z.dtex, 0);
        glDrawBuffer(GL_NONE);
        z.dw = r.w;
        z.dh = r.h;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, z.dfbo);
    glBlitFramebuffer(0, 0, r.w, r.h, 0, 0, r.w, r.h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
}
// (M23) the program's other uniforms, for the Vulkan form (its push constants)
struct ZfxParams {
    int tfx = 0, tcc = 0, ta0 = 0, ta1 = 0, aem = 0, m16 = 0, dst = 0, src = 0;
    int vc[4] = {0, 0, 0, 0};
};
// orig: (none) (M23) zfx_draw with Vulkan: the depth image copied (g_vzdepth), the colour image too in mode 1, the quads drawn into the
// target with the Z buffer views' pipeline
void zfx_draw_vk(uint32_t page, RenderTarget& r, const std::vector<float>& boxes, int mode, const ZfxParams& zp) {
    zcopy_invalidate(1);  // (M52: a Z buffer view may write a target's depth)
    if (r.vd.image == VK_NULL_HANDLE || r.vc.image == VK_NULL_HANDLE) return;
    if (g_vzdepth.image == VK_NULL_HANDLE || g_vzdepth.width != static_cast<uint32_t>(r.w) || g_vzdepth.height != static_cast<uint32_t>(r.h)) {
        vk::destroy_image(g_vzdepth);
        vk::create_image(static_cast<uint32_t>(r.w), static_cast<uint32_t>(r.h), VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                         VK_IMAGE_ASPECT_DEPTH_BIT, g_vzdepth);
    }
    const int dz = prof::detail_on() ? prof::begin(prof::kGpuRepCopy) : -1;  // (M41)
    vk::copy_image(r.vd, 0, 0, g_vzdepth, 0, 0, r.w, r.h, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    VkImageView color = vk::white_texture().view;
    if (mode == 1) {
        RtRead& c = const_cast<RtRead&>(rt_read_copy(page, r));
        vk::copy_image(r.vc, 0, 0, c.img, 0, 0, r.w, r.h, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        color = c.img.view;
    }
    prof::end(dz);
    vk_bind(static_cast<int>(page));
    vk::set_viewport(0, 0, r.w, r.h);
    vk::set_scissor(false);
    VkPipeKey k;
    k.prog = 1;
    k.topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    k.zt = true;
    k.zw = mode == 0;
    k.cmp = VK_COMPARE_OP_ALWAYS;
    k.mask = mode == 0 ? 0u : 0xfu;
    vk_target_formats(k);
    std::vector<float> tri;
    tri.reserve(boxes.size() / 4 * 12);
    for (size_t i = 0; i + 3 < boxes.size(); i += 4) {
        const float x0 = boxes[i], y0 = boxes[i + 1], x1 = boxes[i + 2], y1 = boxes[i + 3];
        const float q[12] = {x0, y0, x1, y0, x0, y1, x1, y0, x1, y1, x0, y1};
        tri.insert(tri.end(), q, q + 12);
    }
    if (tri.empty()) return;
    const VkPipeline pipe = vk_pipe(k);
    vk_ready();
    const VkCommandBuffer cb = vk::cmd();
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    const VkSampler near = vk::get_sampler(VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    const VkDescriptorImageInfo infos[2] = {vk_image_info(g_vzdepth.view, near), vk_image_info(color, near)};
    const VkDescriptorSet set = vk::alloc_descriptor_set(g_zset);
    vk_write_set(set, infos, 2);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_zlayout, 0, 1, &set, 0, nullptr);
    struct {
        float fb[2];
        int32_t mode, dst, src, tfx, tcc, ta0, ta1, aem, m16, pad;
        int32_t vc[4];
    } push{{static_cast<float>(r.lw), static_cast<float>(r.lh)}, mode, zp.dst, zp.src, zp.tfx, zp.tcc, zp.ta0, zp.ta1, zp.aem, zp.m16, 0, {zp.vc[0], zp.vc[1], zp.vc[2], zp.vc[3]}};
    static_assert(sizeof(push) == 64);
    vkCmdPushConstants(cb, g_zlayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
    const vk::RingAlloc ra = vk::alloc_ring(tri.size() * sizeof(float), 16);
    std::memcpy(ra.ptr, tri.data(), tri.size() * sizeof(float));
    vkCmdBindVertexBuffers(cb, 0, 1, &ra.buffer, &ra.offset);
    vkCmdDraw(cb, static_cast<uint32_t>(tri.size() / 2), 1, 0, 0);
}
// orig: (none) the quads `boxes` (GS pixels of `r`: x0, y0, x1, y1) drawn into `r` with the program in mode `mode` (the uniforms
// other than the mode set by the caller, the program in use); the colour copy `color_tex` on unit 3 (mode 1)
void zfx_draw(uint32_t page, RenderTarget& r, const std::vector<float>& boxes, int mode, GLuint color_tex) {
    Zfx& z = g_zfx;
    // (M24) the copies whole, as Vulkan's (copy_image): a blit is clipped by the scissor test, which the drawing before left on -
    // the depth copied only in the scissor's box (level 8's haze from frame ~4210: seams, Ratchet seen through). Testing,
    // RAC3_GL_ZFX_SCISSOR=1: as before
    static const bool old_scissor = std::getenv("RAC3_GL_ZFX_SCISSOR") != nullptr && std::atoi(std::getenv("RAC3_GL_ZFX_SCISSOR")) != 0;
    if (!old_scissor) glDisable(GL_SCISSOR_TEST);
    zfx_copy_depth(r);
    if (mode == 1) {  // the target's colour as it is now (the bytes the 16-bit writes keep)
        const RtRead& c = rt_read_copy(page, r);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, c.fbo);
        glBlitFramebuffer(0, 0, r.w, r.h, 0, 0, r.w, r.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        color_tex = c.tex;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
    glViewport(0, 0, r.w, r.h);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glDepthMask(mode == 0 ? GL_TRUE : GL_FALSE);
    if (mode == 0) glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glUseProgram(z.prog);
    glUniform2f(z.fb, static_cast<float>(r.lw), static_cast<float>(r.lh));
    glUniform1i(z.mode, mode);
    glUniform1i(z.depth, 2);
    glUniform1i(z.color, 3);
    glBindSampler(2, 0);
    glBindSampler(3, 0);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, z.dtex);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, mode == 1 ? color_tex : 0);
    glActiveTexture(GL_TEXTURE0);
    std::vector<float> tri;
    tri.reserve(boxes.size() / 4 * 12);
    for (size_t i = 0; i + 3 < boxes.size(); i += 4) {
        const float x0 = boxes[i], y0 = boxes[i + 1], x1 = boxes[i + 2], y1 = boxes[i + 3];
        const float q[12] = {x0, y0, x1, y0, x0, y1, x1, y0, x1, y1, x0, y1};
        tri.insert(tri.end(), q, q + 12);
    }
    glBindVertexArray(z.vao);
    glBindBuffer(GL_ARRAY_BUFFER, z.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(tri.size() * sizeof(float)), tri.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(tri.size() / 2));
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    // (units 2 / 3 hold the mip levels' textures for the replica's program: it binds them again when it needs them - `dirty`)
}

// orig: (none) draw()'s body: `prims` the replica's list or a frame's taken from it; `tex` the texture work taken with it (nullptr:
// taken from the replica now)
// (M44, testing: gs_draw.h flake_debug_hash) the last frame's copy after its last world place and its later primitives' hash
struct FlakeSnap {
    GLuint tex = 0, fbo = 0;
    int w = 0, h = 0;
    long mark = -1;  // (the last place's index in the list: the primitives after it hashed)
    long last = -1;  // (the frame's last place, found before the loop: the only one copied)
    uint64_t prims = 0;
    size_t n = 0;
    std::vector<std::shared_ptr<const TexImage>> texs;
} g_flake;
bool flake_on() {
    static const bool on = std::getenv("RAC3_FBHASH_REF") != nullptr || std::getenv("RAC3_INTER_AT") != nullptr;
    return on;
}
uint64_t flake_mix(uint64_t h, const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}
// the draw framebuffer bound now (the place's target) copied whole into g_flake's texture (OpenGL)
void flake_snap_place(GLint screen_fbo, int win_w, int win_h) {
    GLint fb = 0, rfb = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fb);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfb);
    int w = win_w, h = win_h;
    if (fb != 0) {
        GLint type = 0, name = 0;
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &type);
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &name);
        if (type == GL_TEXTURE) {
            GLint tb = 0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &tb);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(name));
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tb));
        } else if (type == GL_RENDERBUFFER) {
            GLint rb = 0;
            glGetIntegerv(GL_RENDERBUFFER_BINDING, &rb);
            glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(name));
            glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &w);
            glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &h);
            glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(rb));
        }
    }
    (void)screen_fbo;
    if (w <= 0 || h <= 0) return;
    if (g_flake.tex == 0) glGenTextures(1, &g_flake.tex), glGenFramebuffers(1, &g_flake.fbo);
    if (g_flake.w != w || g_flake.h != h) {
        GLint tb = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &tb);
        glBindTexture(GL_TEXTURE_2D, g_flake.tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tb));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_flake.fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_flake.tex, 0);
        g_flake.w = w, g_flake.h = h;
    }
    const GLboolean sc = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(fb));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_flake.fbo);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(rfb));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(fb));
    if (sc) glEnable(GL_SCISSOR_TEST);
}
// the primitives after the frame's last place: their kind, state, vertices and texture ids hashed, their textures kept
void flake_prims(const std::vector<Primitive>& prims, size_t from, size_t end) {
    uint64_t h = 0xcbf29ce484222325ull;
    g_flake.texs.clear();
    g_flake.n = 0;
    for (size_t i = from; i < end; ++i) {
        const Primitive& p = prims[i];
        h = flake_mix(h, &p.type, sizeof p.type);
        const uint8_t f[8] = {p.vu, p.moby, p.wide, p.sub, p.fx, p.twin, p.hud, 0};
        h = flake_mix(h, f, sizeof f);
        h = flake_mix(h, &p.st, sizeof p.st);
        for (const Vertex& q : p.v) {
            h = flake_mix(h, &q.x, 12);
            h = flake_mix(h, &q.r, 4);
            h = flake_mix(h, &q.q, 20);
            h = flake_mix(h, &q.fog, 1);
        }
        const uint64_t id = p.tex ? p.tex->id : 0;
        h = flake_mix(h, &id, sizeof id);
        if (p.tex) g_flake.texs.push_back(p.tex);
        ++g_flake.n;
    }
    g_flake.prims = h;
}
}  // namespace

void flake_debug_hash(uint64_t frame) {
    if (vk::is_active()) return;
    uint64_t place = 0, texels = 0xcbf29ce484222325ull;
    if (g_flake.tex != 0 && g_flake.w > 0) {
        std::vector<uint8_t> b(static_cast<size_t>(g_flake.w) * g_flake.h * 4);
        GLint tb = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &tb);
        glBindTexture(GL_TEXTURE_2D, g_flake.tex);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, b.data());
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tb));
        place = flake_mix(0xcbf29ce484222325ull, b.data(), b.size());
    }
    for (const auto& t : g_flake.texs) {
        texels = flake_mix(texels, t->px.data(), t->px.size() * 4);
        texels = flake_mix(flake_mix(texels, &t->w, 4), &t->h, 4);
    }
    std::fprintf(stderr, "[flake] %llu place %016llx %dx%d after %zu prims %016llx texels %016llx\n", static_cast<unsigned long long>(frame),
                 static_cast<unsigned long long>(place), g_flake.w, g_flake.h, g_flake.n, static_cast<unsigned long long>(g_flake.prims),
                 static_cast<unsigned long long>(texels));
}

namespace {
// orig: (none) (M45) what draw_list keeps of a primitive's GS state between its draws: everything the loop sets before a primitive's
// draw (the target, the textures, the blending, the Z, the scissor). Consecutive primitives with the same key are one upload and one
// draw. (Before M45 a struct of draw_list's own; the same members.)
struct RepKey {
    int want = -1;
    bool to_rt = false;
    float sx = 1.0f;
    bool lines = false;
    int fge = 0;
    std::uint32_t fogcol = 0;
    int tme = 0, tfx = 0, tcc = 0, ate = 0, atst = 0, aref = 0, afail = 0, datm = 0, scr = 0, dt = 0;
    bool date_lr = false;
    std::uint32_t fbmsk = 0;
    std::uint64_t tex = 0;  // (a GL texture's name; with Vulkan its vk::GpuImage's address)
    int lin = 0, wrap_s = 0, wrap_t = 0;
    int mip_n = 0, mip_lo = 0, lcm = 0, mxl = 0, lin_min = 0;
    float mip_k = 0.0f, mip_l = 0.0f;
    std::uint64_t mip_id[3] = {0, 0, 0};
    bool blend = false;
    int count = 0;  // (alpha_count: 1 up, 2 down; 3 alpha_mark, Vulkan)
    std::uint64_t alpha = 0;
    bool ztest = false, zwrite = false;
    int ztst = 0;
    int sc[4] = {0, 0, 0, 0};
    bool operator==(const RepKey&) const = default;
};

// orig: (none) (M45, RAC3_PERF_REPLICA_PREP) The replica's primitives prepared for the drawing on threads of their own while the
// main thread draws (the frame's whole list: draw(gs, prims, ..)). draw_list's per-primitive work splits in two: what follows from the
// primitive alone and the frame's constants (the viewport, the frame's size, the pages the frame samples, whether its sections are
// noted) - its vertices as drawn, the key's state but its textures', which of the loop's skips it takes - and what reads or changes the
// drawing's state (the render targets made, the textures looked up and uploaded, the key against the last one, the draws). The first
// is made here, a chunk of primitives at a time, in the list's order; the loop takes a chunk's records once they are made and does
// the second part as before, in the same order. A primitive whose first part reads the drawing's state (one that may sample a render
// target, a DATE or screen-sampling one, a Z buffer view, the host's places and pictures, a batch) is left to the loop's own path, as is
// everything with a testing hook that prints. The same computations, in the same order, as the loop's own (the float environment the
// main thread's: rounding mode, flush-to-zero), so the same vertices and keys bit for bit; `=2` (testing): the loop's own path draws and
// each record is compared with what it did (a summary at exit).
int replica_prep_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_REPLICA_PREP");
        return e != nullptr ? std::atoi(e) : 1;
    }();
    return m;
}
struct PrepRec {
    // kind: 0 the loop's own path; 1 nothing more (a skip); 2 drawn (`flags`' kDraw)
    uint8_t kind = 0;
    uint8_t flags = 0;  // kHrf: the type-8 run ends (host_run_fbp = -1); kRt: the render target's steps; kTex: the textures' steps; kDraw
    uint8_t rt_z = 0;
    uint8_t nv = 0;  // the vertices drawn (kDraw)
    uint32_t fbp = 0;  // (kRt) FRAME's page, the target's size in GS pixels, ZBUF's base and format
    int32_t rw = 0, rh = 0;
    uint32_t zbp = 0, zpsm = 0;
    uint32_t sid = 0;   // (kDraw) the key's state (without its textures): the chunk's key (chunk << 16 | its index)
    uint32_t voff = 0;  // (kDraw) the vertices' first in the chunk's
    int32_t mip_n = 0;  // (kTex) TEX0's picture, TEX0, TEXA, the mip levels
    const TexImage* img = nullptr;
    uint64_t tex0 = 0, texa = 0;
};
constexpr uint8_t kPrepHrf = 1, kPrepRt = 2, kPrepTex = 4, kPrepDraw = 8;
constexpr uint8_t kPrepZfx = 16;  // (a sprite that may be a view of a render target's Z buffer: the loop's zfx_try first, the record if it is not)
// (=2) the frames' sampled pages and sections' marks compared, of them differing; the records compared, of them differing
uint64_t g_prep_chk[4] = {0, 0, 0, 0};
struct PrepReport {
    ~PrepReport() {
        if (g_prep_chk[0] + g_prep_chk[2] != 0)
            std::fprintf(stderr, "[replica-prep] at exit: %llu frames' sampled pages compared, %llu differ; %llu records checked, %llu differ\n",
                         static_cast<unsigned long long>(g_prep_chk[0]), static_cast<unsigned long long>(g_prep_chk[1]),
                         static_cast<unsigned long long>(g_prep_chk[2]), static_cast<unsigned long long>(g_prep_chk[3]));
    }
} g_prep_report;
constexpr size_t kPrepChunk = 256;  // (primitives a chunk)
constexpr size_t kPrepMaxChunks = 4096;  // (a longer list: the loop's own path; the chunks' flags never moved, a thread may still notify one)
// what a chunk's preparing reads besides the primitives: the frame's constants as draw_list has them when its loop starts
struct PrepCtx {
    const std::vector<Primitive>* prims = nullptr;
    size_t n = 0;
    Viewport v;
    float FB_W = 0, FB_H = 0;
    const DepthMap* depth = nullptr;
    bool fx_external = false;
    float k255[256] = {};  // (i / 255.0f)
    float rt_kx = 1.0f, rt_ky = 1.0f;
    int rt_fbw = -1;
};
struct PrepChunk {
    std::vector<V> verts;
    std::vector<RepKey> keys;
};
// (a chunk's last VU primitive drawn, whose decisions none of its vertices took part in: the next VU primitive with the same state and
// flags takes them - its record but for its vertices and its texture's picture - and makes only its vertices)
struct PrepMemo {
    const Primitive* prev = nullptr;
    PrepRec R;
    bool rt_z = false, ztest = false, fst = false;
    double rt_zs = 0;
    float tw = 0, th = 0;
};
struct PrepFloatEnv {
    std::fenv_t env{};
    unsigned csr = 0;
};
// the job: its chunks claimed through one ticket (the job's number in the high half, the next chunk in the low; chunks 0..nc-1 the
// pages the frame samples, nc..2nc-1 the records), as the job pool's (the engine's rac/jobs/job_pool.cpp)
struct PrepPool {
    std::mutex m;
    std::condition_variable cv;
    std::vector<std::thread> threads;
    bool started = false;
    uint32_t gen = 0;  // (the job's number; under m)
    size_t job_nc = 0;  // (the job's chunks; under m)
    PrepCtx ctx;
    PrepFloatEnv fenv;
    size_t nc = 0;
    std::atomic<uint64_t> ticket{0};
    std::atomic<uint32_t> samp_done{0};  // the first pass's chunks done (this job's: counted from 0 at its start)
    std::atomic<uint64_t> samp_bits[256];  // (TBP 0..16383) the pages the frame samples
    std::atomic<uint32_t> hud{0};
    std::atomic<uint32_t> ready[kPrepMaxChunks];  // a chunk's records made: the job's number (0: never)
    std::vector<PrepRec> recs;
    std::vector<PrepChunk> chunks;
    uint64_t waits = 0;
    double wait_ms = 0;
};
PrepPool& prep_pool() {
    static PrepPool* p = [] {
        auto* q = new PrepPool;
        for (auto& r : q->ready) r.store(0, std::memory_order_relaxed);
        q->chunks.reserve(kPrepMaxChunks);
        return q;
    }();  // (never destroyed: its threads wait on it until the process ends)
    return *p;
}

// x * t / t for t a power of two (TEX0's size, 1 to 1024) and the same `d`: x itself for a normal x of magnitude up to 1e30 (both steps
// exact: no rounding, no overflow, no denormal), the operations as written for the rest (zero's sign, denormals under DAZ, inf, NaN)
inline float pow2_back(float x, float t, float d) {
    const float a = std::fabs(x);
    return a >= 1.17549435e-38f && a <= 1e30f ? x : x * t / d;
}
// a primitive's first part (see above): the loop's own computations up to its state's reads, in its order
void prep_one(const PrepCtx& c, bool hud_marked, size_t pi, PrepRec& R, PrepChunk& out, uint32_t chunk, PrepMemo& memo) {
    const Primitive& pr = (*c.prims)[pi];
    const Viewport& v = c.v;
    const float FB_W = c.FB_W, FB_H = c.FB_H;
    const DepthMap* depth = c.depth;
    const float* k255 = c.k255;
    if (const Primitive* q = memo.prev; q != nullptr && pr.vu && pr.type == q->type && pr.twin == q->twin && pr.fx == q->fx && pr.batch == nullptr &&
                                         pr.sub == q->sub && pr.wide == q->wide && pr.mip_n == q->mip_n && pr.mip_lo == q->mip_lo &&
                                         std::memcmp(&pr.st, &q->st, sizeof(DrawState)) == 0) {
        R = memo.R;  // (kind 2, its flags, its target's, its key)
        if ((R.flags & kPrepTex) != 0) R.img = pr.tex.get();
        const bool rt_z = memo.rt_z, ztest = memo.ztest, fst = memo.fst;
        const double rt_zs = memo.rt_zs;
        const float tw = memo.tw, th = memo.th, sw = tw, sh = th;
        auto mk_to = [&](const Vertex& v, V& o) {
            o.x = v.x;
            o.y = v.y;
            o.r = k255[v.r];
            o.g = k255[v.g];
            o.b = k255[v.b];
            o.a = k255[v.a];
            o.f = static_cast<float>(v.fog);
            o.c0 = 1.0f, o.c1 = 1.0f, o.c2 = 0.0f, o.c3 = 0.0f;
            if (rt_z) o.d = static_cast<float>(std::clamp(1.0 - rt_zs * static_cast<double>(v.z), 0.0, 1.0));
            else if (ztest) o.d = static_cast<float>(std::clamp(depth->a + depth->b * static_cast<double>(v.z), 0.0, 1.0));
            else o.d = 0.5f;
            if (fst) { o.s = v.u / sw; o.t = v.v / sh; o.q = 1.0f; }
            else { o.s = pow2_back(v.s, tw, sw); o.t = pow2_back(v.t, th, sh); o.q = v.q != 0.0f ? v.q : 1.0f; }
        };
        R.voff = static_cast<uint32_t>(out.verts.size());
        if (pr.type == 3) {
            out.verts.resize(out.verts.size() + 3);
            V* o = out.verts.data() + R.voff;
            mk_to(pr.v[0], o[0]), mk_to(pr.v[1], o[1]), mk_to(pr.v[2], o[2]);
        } else if (pr.type == 1) {
            out.verts.resize(out.verts.size() + 2);
            V* o = out.verts.data() + R.voff;
            mk_to(pr.v[0], o[0]), mk_to(pr.v[1], o[1]);
        } else {  // (a sprite: as below)
            V a, b;
            mk_to(pr.v[0], a), mk_to(pr.v[1], b);
            V c0 = b, c1 = b, c2 = b, c3 = b;
            c0.x = a.x; c0.y = a.y; c0.s = a.s / a.q * b.q; c0.t = a.t / a.q * b.q;
            c1.y = a.y; c1.t = c0.t;
            c2.x = a.x; c2.s = c0.s;
            const V six[6] = {c0, c1, c2, c1, c3, c2};
            out.verts.insert(out.verts.end(), six, six + 6);
        }
        memo.prev = &pr;
        return;
    }
    memo.prev = nullptr;
    R.kind = 0;
    R.flags = 0;
    R.mip_n = 0;
    if (pr.type == 11) { R.kind = 1; return; }
    if ((v.twins == 1 && pr.twin == 2) || (v.twins == 2 && pr.twin == 1) || (v.twins == 4 && pr.twin != 2) || (v.twins == 5 && pr.twin != 1)) { R.kind = 1; return; }
    if (pr.fx && c.fx_external) { R.kind = 1; return; }
    // (zfx_try: nothing but for a sprite of two vertices, not the VU's, not a batch, into a page not the screen's: for one of those the
    // loop tries it first, the record taken when it draws nothing)
    const bool zfx = !(pr.type != 6 || pr.v.size() != 2 || pr.vu || pr.batch != nullptr || static_cast<int>(field(pr.st.frame, 0, 9)) == v.screen_fbp);
    if (pr.type == 7 || pr.type == 8 || pr.type == 9 || pr.type == 10) return;
    R.flags = kPrepHrf | (zfx ? kPrepZfx : 0);
    const Primitive& p = pr;
    const DrawState& st = p.st;
    const bool tme = field(st.prim, 4, 1) != 0, fst = field(st.prim, 8, 1) != 0;
    const uint32_t ztst = field(st.test, 17, 2);
    const uint32_t fbp = field(st.frame, 0, 9);
    if (v.skip_fbp >= 0 && static_cast<int>(fbp) == v.skip_fbp) { R.kind = 1; return; }
    auto is_sampled = [&](uint32_t tbp) { return (prep_pool().samp_bits[(tbp >> 6) & 255].load(std::memory_order_relaxed) >> (tbp & 63) & 1) != 0 && tbp < (1u << 14); };
    auto psm16 = [](uint32_t psm) { return psm == 0x02 || psm == 0x0a; };
    const bool to_rt = static_cast<int>(fbp) != v.screen_fbp &&
                       (is_sampled(fbp * 32) || (v.rt_min_fbp >= 0 && static_cast<int>(fbp) >= v.rt_min_fbp) ||
                        (v.screen_psm >= 0 && psm16(field(st.frame, 24, 6)) && !psm16(static_cast<uint32_t>(v.screen_psm))) ||
                        (v.screen_fbw > 0 && static_cast<int>(field(st.frame, 16, 6)) != v.screen_fbw));
    const bool scr_tex = tme && !to_rt && v.screen_fbp >= 0 && field(st.tex0, 0, 14) == static_cast<uint32_t>(v.screen_fbp) * 32 && field(st.tex0, 20, 6) == 0;
    static const bool s_rt_date = std::getenv("RAC3_GS_RT_DATE") == nullptr || std::atoi(std::getenv("RAC3_GS_RT_DATE")) != 0;
    const bool date_rt = s_rt_date && to_rt && field(st.test, 14, 1) != 0 && field(st.frame, 24, 6) == 0;
    const bool date = (!to_rt && field(st.test, 14, 1) != 0) || date_rt;
    if (scr_tex || date) { R.flags = 0; return; }  // (alone: the screen's or the target's copy)
    const bool rt_z = to_rt && field(st.test, 16, 1) != 0;
    const double rt_zs = field(st.zbuf, 24, 4) == 0 ? 1.0 / 4294967296.0 : field(st.zbuf, 24, 4) == 1 ? 1.0 / 16777216.0 : 1.0 / 65536.0;
    const bool ztest = rt_z || (depth != nullptr && !to_rt && field(st.test, 16, 1) != 0 && ztst != 1);
    const float tw = static_cast<float>(1 << std::min(10u, field(st.tex0, 26, 4))), th = static_cast<float>(1 << std::min(10u, field(st.tex0, 30, 4)));
    const bool may_rt = tme && !scr_tex && field(st.tex0, 0, 14) % 32 == 0 && is_sampled(field(st.tex0, 0, 14));
    if (may_rt) { R.flags = 0; return; }  // (the targets' map: the loop's)
    const float sw = tw, sh = th;
    // (the loop's mk, each member written in place: a V made on the stack and copied stalled on its partial stores' forwarding)
    auto mk_to = [&](const Vertex& v, V& o) {
        o.x = v.x;
        o.y = v.y;
        o.r = k255[v.r];  // (v.r / 255.0f: the job's table, made in the main thread's float environment)
        o.g = k255[v.g];
        o.b = k255[v.b];
        o.a = k255[v.a];
        o.f = static_cast<float>(v.fog);
        o.c0 = 1.0f, o.c1 = 1.0f, o.c2 = 0.0f, o.c3 = 0.0f;
        if (rt_z) o.d = static_cast<float>(std::clamp(1.0 - rt_zs * static_cast<double>(v.z), 0.0, 1.0));
        else if (ztest) o.d = static_cast<float>(std::clamp(depth->a + depth->b * static_cast<double>(v.z), 0.0, 1.0));
        else o.d = 0.5f;
        if (fst) { o.s = v.u / sw; o.t = v.v / sh; o.q = 1.0f; }
        else { o.s = pow2_back(v.s, tw, sw); o.t = pow2_back(v.t, th, sh); o.q = v.q != 0.0f ? v.q : 1.0f; }
    };
    auto mk = [&](const Vertex& v) {
        V o;
        mk_to(v, o);
        return o;
    };
    const int want = to_rt ? static_cast<int>(fbp) : -1;
    int rw = 0, rh = 0;
    if (to_rt) {
        rw = std::max(64, static_cast<int>(field(st.frame, 16, 6)) * 64);
        rh = std::max(rw, 512);
        R.flags |= kPrepRt;
        R.fbp = fbp;
        R.rw = rw;
        R.rh = rh;
        R.rt_z = rt_z ? 1 : 0;
        R.zbp = field(st.zbuf, 0, 9);
        R.zpsm = field(st.zbuf, 24, 4);
    }
    const bool crop_on = !to_rt && (v.crop[0] | v.crop[1] | v.crop[2] | v.crop[3]) != 0;
    bool proj3d = false;
    if (!to_rt && (v.xscale_3d != v.xscale || v.xscale < 1.0f || crop_on || v.hide_edge_slivers)) {
        proj3d = p.vu && !v.vu_flat;
        if (!proj3d && !p.vu && depth != nullptr && field(st.test, 16, 1) != 0 && ztst >= 2)
            for (const Vertex& q : p.v) {
                const double d = depth->a + depth->b * static_cast<double>(q.z);
                if (q.z != 0 && d > 0.0 && d < 1.0) proj3d = true;
            }
    }
    const bool rt_frame = to_rt && v.screen_fbw > 0 && rw == v.screen_fbw * 64 && v.xscale < 1.0f && v.xscale_3d != v.xscale;
    bool rt_2d = false;
    if (rt_frame) {
        bool p3 = p.vu && !v.vu_flat;
        if (!p3 && !p.vu && depth != nullptr && field(st.test, 16, 1) != 0 && ztst >= 2)
            for (const Vertex& q : p.v) {
                const double d = depth->a + depth->b * static_cast<double>(q.z);
                if (q.z != 0 && d > 0.0 && d < 1.0) p3 = true;
            }
        float y0 = 1e9f, y1 = -1e9f;
        for (const Vertex& q : p.v) {
            y0 = std::min(y0, q.y);
            y1 = std::max(y1, q.y);
        }
        if (!p.v.empty() && y0 <= 0.0f && y1 >= FB_H * 0.9f) p3 = true;
        rt_2d = !p3 && (!hud_marked || (p.hud >= 1 && p.hud <= 3));
    }
    const bool crop_3d = proj3d;
    if (!(v.xscale_3d != v.xscale || v.xscale < 1.0f)) proj3d = false;
    if (p.sub != 0) {
        bool sub3d = p.vu;
        if (!sub3d && !to_rt && field(st.test, 16, 1) != 0 && ztst >= 2)
            for (const Vertex& q : p.v) sub3d = sub3d || (q.z != 0 && q.z < 0xff0000u);
        if ((p.sub == 1) != sub3d) { R.kind = 1; return; }
    }
    const float sx = rt_2d ? v.xscale : to_rt ? 1.0f : proj3d ? v.xscale_3d : v.xscale;
    V verts[6];
    uint32_t nv = 0;
    if (p.type == 6) {
        const V a = mk(p.v[0]), b = mk(p.v[1]);
        V c0 = b, c1 = b, c2 = b, c3 = b;
        c0.x = a.x; c0.y = a.y; c0.s = a.s / a.q * b.q; c0.t = a.t / a.q * b.q;
        c1.y = a.y; c1.t = c0.t;
        c2.x = a.x; c2.s = c0.s;
        verts[0] = c0, verts[1] = c1, verts[2] = c2, verts[3] = c1, verts[4] = c3, verts[5] = c2;
        nv = 6;
        if (!tme && (!to_rt || rw == v.screen_fbw * 64)) flat_sprite_to_edge(verts, 6, FB_W, FB_H, st);
    } else if (p.type == 3) {
        mk_to(p.v[0], verts[0]), mk_to(p.v[1], verts[1]), mk_to(p.v[2], verts[2]);
        nv = 3;
    } else if (p.type == 1) {
        mk_to(p.v[0], verts[0]), mk_to(p.v[1], verts[1]);
        nv = 2;
    }
    if (nv == 0) { R.kind = 1; return; }
    if (v.sprite_clamp && tme && !scr_tex && p.mip_n == 0 && !p.vu && (p.type == 6 || (p.type == 3 && fst))) {
        bool rect = p.type == 6;
        if (!rect) {
            const auto& q = p.v;
            float bx0 = q[0].x, bx1 = bx0, by0 = q[0].y, by1 = by0;
            for (int i = 1; i < 3; ++i) {
                bx0 = std::min(bx0, q[i].x);
                bx1 = std::max(bx1, q[i].x);
                by0 = std::min(by0, q[i].y);
                by1 = std::max(by1, q[i].y);
            }
            rect = bx1 > bx0 && by1 > by0;
            for (int i = 0; i < 3 && rect; ++i) {
                rect = (q[i].x == bx0 || q[i].x == bx1) && (q[i].y == by0 || q[i].y == by1);
                for (int j = i + 1; j < 3 && rect; ++j) rect = (q[i].x == q[j].x) == (q[i].u == q[j].u) && (q[i].y == q[j].y) == (q[i].v == q[j].v);
            }
        }
        float s0 = 1e30f, s1 = -1e30f, t0 = 1e30f, t1 = -1e30f;
        for (uint32_t i = 0; i < nv; ++i) {
            const V& q = verts[i];
            s0 = std::min(s0, q.s / q.q * sw);
            s1 = std::max(s1, q.s / q.q * sw);
            t0 = std::min(t0, q.t / q.q * sh);
            t1 = std::max(t1, q.t / q.q * sh);
        }
        auto whole = [](float x) { return std::abs(x - std::round(x)) < 1.0f / 32.0f; };
        const float cw = s1 - s0, ch = t1 - t0;
        rect = rect && whole(s0) && whole(t0) && std::abs(ch - 16.0f) < 1.0f / 32.0f &&
               (std::abs(cw - 16.0f) < 1.0f / 32.0f || std::abs(cw - 24.0f) < 1.0f / 32.0f);
        if (rect) {
            const float sl = (std::round(s0) + 0.5f) / sw, sr = (std::round(s1) - 0.5f) / sw;
            const float tl = (std::round(t0) + 0.5f) / sh, tr = (std::round(t1) - 0.5f) / sh;
            for (uint32_t i = 0; i < nv; ++i) {
                V& q = verts[i];
                q.c0 = sl;
                q.c1 = tl;
                q.c2 = sr;
                q.c3 = tr;
            }
        }
    }
    if (!p.vu && !p.wide && !crop_3d && (p.type == 6 || p.type == 3)) {
        float bx0 = p.v[0].x, bx1 = bx0, by0 = p.v[0].y, by1 = by0;
        for (size_t i = 1; i < (p.type == 6 ? 2u : 3u); ++i) {
            bx0 = std::min(bx0, p.v[i].x);
            bx1 = std::max(bx1, p.v[i].x);
            by0 = std::min(by0, p.v[i].y);
            by1 = std::max(by1, p.v[i].y);
        }
        bx0 = std::max(bx0, static_cast<float>(field(st.scissor, 0, 11)));
        bx1 = std::min(bx1, static_cast<float>(field(st.scissor, 16, 11) + 1));
        by0 = std::max(by0, static_cast<float>(field(st.scissor, 32, 11)));
        by1 = std::min(by1, static_cast<float>(field(st.scissor, 48, 11) + 1));
        if (std::ceil(bx0) >= bx1 || std::ceil(by0) >= by1) { R.kind = 1; return; }
    }
    bool to_left = false, to_right = false, full_span = false, edge_fill = false;
    if ((!to_rt || rt_2d) && (sx < 1.0f || crop_on)) {
        float x0 = verts[0].x, x1 = x0, y0 = verts[0].y, y1 = y0;
        for (uint32_t i = 0; i < nv; ++i) {
            const V& q = verts[i];
            x0 = std::min(x0, q.x);
            x1 = std::max(x1, q.x);
            y0 = std::min(y0, q.y);
            y1 = std::max(y1, q.y);
        }
        full_span = !(v.vu_flat && p.type != 6) && ((x0 <= 0.0f && x1 >= FB_W) || (y0 <= 0.0f && y1 >= FB_H));
        if (crop_on && !tme && (x0 <= 0.0f || x1 >= FB_W || y0 <= 0.0f || y1 >= FB_H)) edge_fill = true;
        if (full_span && sx < 1.0f) {
            to_left = x0 <= 0.0f;
            to_right = x1 >= FB_W;
            for (uint32_t i = 0; i < nv; ++i) {
                V& q = verts[i];
                if (q.x <= 0.0f) q.x = FB_W * 0.5f * (1.0f - 1.0f / sx);
                else if (q.x >= FB_W) q.x = FB_W * 0.5f * (1.0f + 1.0f / sx);
            }
        }
    }
    float hud_dx = 0.0f;
    if (v.hud_widen > 1.0001f && (p.hud == 1 || p.hud == 2) && (!to_rt || rt_2d) && !proj3d && !p.vu && !full_span && sx < 1.0f) {
        const float shift = FB_W * 0.5f * (std::min(v.hud_widen, 1.0f / sx) - 1.0f);
        const float kx = sx * static_cast<float>(v.w) / FB_W;
        hud_dx = std::round(shift * kx) / kx * (p.hud == 1 ? -1.0f : 1.0f);
        for (uint32_t i = 0; i < nv; ++i) verts[i].x += hud_dx;
    }
    if (to_rt && !p.vu && rt_pixel_at_corner(v, rw))  // (the same test and move as draw_list's)
        for (uint32_t i = 0; i < nv; ++i) verts[i].x += 0.5f, verts[i].y += 0.5f;
    RepKey k;
    k.want = want;
    k.to_rt = to_rt;
    k.sx = sx;
    k.lines = p.type == 1;
    static const bool s_fog = std::getenv("RAC3_GS_FOG") != nullptr;
    k.fge = s_fog && field(st.prim, 5, 1) != 0 ? 1 : 0;
    k.fogcol = k.fge != 0 ? static_cast<std::uint32_t>(st.fogcol & 0xffffffu) : 0;
    k.tme = tme ? 1 : 0;
    k.tfx = static_cast<int>(field(st.tex0, 35, 2));
    k.tcc = static_cast<int>(field(st.tex0, 34, 1));
    k.ate = static_cast<int>(field(st.test, 0, 1));
    k.atst = static_cast<int>(field(st.test, 1, 3));
    k.aref = static_cast<int>(field(st.test, 4, 8));
    k.afail = static_cast<int>(field(st.test, 12, 2));
    k.datm = static_cast<int>(field(st.test, 15, 1));
    k.scr = scr_tex ? 1 : 0;
    k.dt = date ? 1 : 0;
    k.fbmsk = field(st.frame, 32, 32);
    if (tme) {
        R.flags |= kPrepTex;
        R.img = p.tex.get();
        R.tex0 = st.tex0;
        R.texa = st.texa;
        R.mip_n = p.mip_n;
        k.lin = field(st.tex1, 5, 1) != 0 ? 1 : 0;
        k.wrap_s = field(st.clamp, 0, 2) == 0 ? 1 : 0;
        k.wrap_t = field(st.clamp, 2, 2) == 0 ? 1 : 0;
        k.lin_min = field(st.tex1, 6, 3) >= 4 ? 1 : 0;
        k.mip_n = p.mip_n;
    }
    k.mip_lo = p.mip_lo;
    k.lcm = static_cast<int>(field(st.tex1, 0, 1));
    k.mxl = static_cast<int>(std::min(field(st.tex1, 2, 3), 3u));
    k.mip_k = static_cast<float>(static_cast<int32_t>(field(st.tex1, 32, 12) << 20) >> 20) / 16.0f;
    k.mip_l = static_cast<float>(1u << field(st.tex1, 19, 2));
    k.blend = field(st.prim, 6, 1) != 0;
    k.alpha = k.blend ? st.alpha : 0;
    k.ztest = ztest;
    k.ztst = static_cast<int>(ztst);
    k.zwrite = ztest && field(st.zbuf, 32, 1) == 0;
    int x0 = static_cast<int>(field(st.scissor, 0, 11)), x1 = static_cast<int>(field(st.scissor, 16, 11));
    int y0 = static_cast<int>(field(st.scissor, 32, 11)), y1 = static_cast<int>(field(st.scissor, 48, 11));
    if (v.hide_edge_slivers && !to_rt && tme && !crop_3d && !p.vu && !p.wide) {
        float bx0 = verts[0].x, bx1 = bx0, by0 = verts[0].y, by1 = by0;
        for (uint32_t i = 0; i < nv; ++i) {
            const V& q = verts[i];
            bx0 = std::min(bx0, q.x);
            bx1 = std::max(bx1, q.x);
            by0 = std::min(by0, q.y);
            by1 = std::max(by1, q.y);
        }
        constexpr float kSliver = 4.0f;
        if ((bx1 > FB_W + 0.5f && bx0 >= FB_W - kSliver) || (bx0 < -0.5f && bx1 <= kSliver) || (by0 < -0.5f && by1 <= kSliver)) { R.kind = 1; return; }
    }
    if (crop_on && !crop_3d && !p.vu && !p.wide && !full_span && !edge_fill) {
        const int cw = static_cast<int>(FB_W), ch = static_cast<int>(FB_H);
        x0 = std::max(x0, v.crop[0]);
        x1 = std::min(x1, cw - 1 - v.crop[1]);
        y0 = std::max(y0, v.crop[2]);
        y1 = std::min(y1, ch - 1 - v.crop[3]);
        if (x1 < x0 || y1 < y0) { R.kind = 1; return; }
    }
    if (v.vu_flat && rt_2d && p.type != 6) {  // (the flight's 3D ends at the 4:3 picture's sides, where the game's own cut begins; the sprites: clears, fades)
        const float half = static_cast<float>(rw) * 0.5f;
        x0 = std::max(x0, static_cast<int>(std::ceil(half - half * v.xscale)));
        x1 = std::min(x1, static_cast<int>(std::floor(half + half * v.xscale)) - 1);
        if (x1 < x0) { R.kind = 1; return; }
    }
    if (to_rt) {
        // (the target as render_target(fbp, rw, rh) leaves it: its scale rt_scale_of(rw)'s)
        float rkx = 1.0f, rky = 1.0f;
        {
            const bool scl = c.rt_fbw > 0 && rw == c.rt_fbw * 64;
            rkx = scl ? c.rt_kx : 1.0f;
            rky = scl ? c.rt_ky : 1.0f;
        }
        if (rkx == 1.0f && rky == 1.0f) {
            k.sc[0] = x0; k.sc[1] = y0; k.sc[2] = x1 - x0 + 1; k.sc[3] = y1 - y0 + 1;
        } else {
            const int a0 = static_cast<int>(std::lround(static_cast<float>(x0) * rkx)), a1 = static_cast<int>(std::lround(static_cast<float>(x1 + 1) * rkx));
            const int b0 = static_cast<int>(std::lround(static_cast<float>(y0) * rky)), b1 = static_cast<int>(std::lround(static_cast<float>(y1 + 1) * rky));
            k.sc[0] = a0; k.sc[1] = b0; k.sc[2] = a1 - a0; k.sc[3] = b1 - b0;
        }
    } else if (hud_dx != 0.0f) {
        auto wxu = [&](float x) { return static_cast<float>(v.x) + ((x / FB_W * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(v.w); };
        const float sy = static_cast<float>(v.h) / FB_H;
        const int sx0 = std::clamp(static_cast<int>(wxu(static_cast<float>(x0) + hud_dx)), v.x, v.x + v.w);
        const int sx1 = std::clamp(static_cast<int>(wxu(static_cast<float>(x1 + 1) + hud_dx)), v.x, v.x + v.w);
        k.sc[0] = sx0;
        k.sc[1] = static_cast<int>(static_cast<float>(v.y) + static_cast<float>(v.h) - static_cast<float>(y1 + 1) * sy);
        k.sc[2] = std::max(0, sx1 - sx0);
        k.sc[3] = static_cast<int>(static_cast<float>(y1 - y0 + 1) * sy);
    } else {
        auto wx = [&](float x) { return static_cast<float>(v.x) + ((std::clamp(x, 0.0f, FB_W) / FB_W * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(v.w); };
        const float sy = static_cast<float>(v.h) / FB_H;
        const bool wide = (p.wide || proj3d) && sx < 1.0f && !v.cut_3d;
        const int sx0 = (to_left || wide) && x0 <= 0 ? v.x : static_cast<int>(wx(static_cast<float>(x0)));
        const int sx1 = (to_right || wide) && static_cast<float>(x1 + 1) >= FB_W ? v.x + v.w : static_cast<int>(wx(static_cast<float>(x1 + 1)));
        k.sc[0] = sx0;
        k.sc[1] = static_cast<int>(static_cast<float>(v.y) + static_cast<float>(v.h) - static_cast<float>(y1 + 1) * sy);
        k.sc[2] = sx1 - sx0;
        k.sc[3] = static_cast<int>(static_cast<float>(y1 - y0 + 1) * sy);
    }
    // drawn: the key's state kept once for a run of the same (its textures' members the loop's)
    R.kind = 2;
    R.flags |= kPrepDraw;
    if (out.keys.empty() || !(out.keys.back() == k)) out.keys.push_back(k);
    R.sid = (chunk << 16) | static_cast<uint32_t>(out.keys.size() - 1);
    R.voff = static_cast<uint32_t>(out.verts.size());
    R.nv = static_cast<uint8_t>(nv);
    out.verts.insert(out.verts.end(), verts, verts + nv);
    // (a VU primitive's decisions read none of its vertices but for the full-span 2D's, here not taken: the memo)
    if (p.vu && p.batch == nullptr && !((!to_rt || rt_2d) && (sx < 1.0f || crop_on))) {
        memo.prev = &pr;
        memo.R = R;
        memo.rt_z = rt_z, memo.ztest = ztest, memo.fst = fst, memo.rt_zs = rt_zs, memo.tw = tw, memo.th = th;
    }
}

// the primitives read ahead by the records' loop (RAC3_PERF_REPLICA_PREP_PF=n, testing; 0 none)
size_t prep_prefetch() {
    static const size_t n = [] {
        const char* e = std::getenv("RAC3_PERF_REPLICA_PREP_PF");
        return e != nullptr ? static_cast<size_t>(std::max(0, std::atoi(e))) : 4u;
    }();
    return n;
}
// the first pass's chunk: the pages its primitives sample (draw_list's set, as bits) and whether the sections are noted
void prep_sampled(PrepPool& P, size_t b, size_t e) {
    const std::vector<Primitive>& prims = *P.ctx.prims;
    auto frame_format = [](uint32_t psm) { return psm == 0x00 || psm == 0x01 || psm == 0x02 || psm == 0x0a; };
    auto note = [&](uint32_t tbp) { P.samp_bits[(tbp >> 6) & 255].fetch_or(1ull << (tbp & 63), std::memory_order_relaxed); };
    bool hud = false;
    for (size_t i = b; i < e; ++i) {
        const Primitive& p = prims[i];
        if (field(p.st.prim, 4, 1) != 0 && frame_format(field(p.st.tex0, 20, 6))) note(field(p.st.tex0, 0, 14));
        if (p.type == 9 && p.batch)
            for (const HostBatch::Group& g : p.batch->groups)
                if (field(g.st.prim, 4, 1) != 0 && frame_format(field(g.st.tex0, 20, 6))) note(field(g.st.tex0, 0, 14));
        hud = hud || p.type == 11;
    }
    if (hud) P.hud.store(1, std::memory_order_relaxed);
}
// waits until `done` (a chunk made on another thread: microseconds): spinning, then yielding, then short sleeps; no wake-ups to lose. A
// wait past 2 s is reported (with the job's state) - a thread lost would show there
template <class F>
void prep_until(PrepPool& P, const char* what, F done) {
    for (int i = 0; i < 4000; ++i) {
        if (done()) return;
#ifdef RAC3_PREP_MXCSR
        _mm_pause();
#endif
    }
    const auto t0 = std::chrono::steady_clock::now();
    bool said = false;
    for (int i = 0; !done(); ++i) {
        if (i < 200) std::this_thread::yield();
        else std::this_thread::sleep_for(std::chrono::microseconds(50));
        if (!said && (i & 255) == 255 && std::chrono::steady_clock::now() - t0 > std::chrono::seconds(2)) {
            said = true;
            const uint64_t t = P.ticket.load();
            std::fprintf(stderr, "[replica-prep] waiting for %s over 2 s: ticket job %u chunk %llu, chunks %zu, sampled pages done %u\n", what,
                         static_cast<unsigned>(t >> 32), static_cast<unsigned long long>(t & 0xffffffffu), P.nc, P.samp_done.load());
        }
    }
}
// claims and runs the job `gen`'s chunks until none is left (a worker, or the main thread helping); `upto` (the main thread): only
// tickets below it
void prep_run(PrepPool& P, uint32_t gen, size_t nc, uint64_t upto) {
    uint64_t t = P.ticket.load(std::memory_order_acquire);
    for (;;) {
        if (static_cast<uint32_t>(t >> 32) != gen) return;
        const uint64_t c = t & 0xffffffffu;
        if (c >= 2 * nc || c >= upto) return;
        if (!P.ticket.compare_exchange_weak(t, t + 1, std::memory_order_acq_rel, std::memory_order_acquire)) continue;
        if (c < nc) {
            prep_sampled(P, c * kPrepChunk, std::min<uint64_t>(P.ctx.n, (c + 1) * kPrepChunk));
            P.samp_done.fetch_add(1, std::memory_order_acq_rel);
        } else {
            const size_t ch = c - nc;
            // (the sampled pages first: every first-pass chunk done)
            prep_until(P, "a chunk's sampled pages", [&] { return P.samp_done.load(std::memory_order_acquire) >= nc; });
            const bool hud_marked = P.hud.load(std::memory_order_relaxed) != 0;
            PrepChunk& out = P.chunks[ch];
            out.verts.clear();
            out.keys.clear();
            const size_t b = ch * kPrepChunk, e = std::min(P.ctx.n, b + kPrepChunk);
            const size_t pf = prep_prefetch();
            const char* base = reinterpret_cast<const char*>(P.ctx.prims->data());
            PrepMemo memo;
            for (size_t i = b; i < e; ++i) {
                if (pf != 0 && i + pf < P.ctx.n) {  // (the primitive `pf` ahead read in early: the sink's thread wrote it, on another core)
                    const char* q = base + (i + pf) * sizeof(Primitive);
                    for (size_t o = 0; o < sizeof(Primitive); o += 64) __builtin_prefetch(q + o);
                }
                prep_one(P.ctx, hud_marked, i, P.recs[i], out, static_cast<uint32_t>(ch), memo);
            }
            P.ready[ch].store(gen, std::memory_order_release);
        }
        t = P.ticket.load(std::memory_order_acquire);
    }
}

void prep_worker(int lane) {
    PrepPool& P = prep_pool();
    platform::set_thread_name("rac3-gsprep");
    char name[32];
    std::snprintf(name, sizeof name, "replica prep %d", lane + 1);
    prof::thread_name(name);
    platform::place_thread(platform::ThreadKind::Jobs);  // (M39's map: the job pool's cores)
    uint32_t seen = 0;
    std::unique_lock<std::mutex> lk(P.m);
    for (;;) {
        P.cv.wait(lk, [&] { return P.gen != seen; });
        seen = P.gen;
        const size_t nc = P.job_nc;
        const PrepFloatEnv fe = P.fenv;
        lk.unlock();
        std::fesetenv(&fe.env);
#ifdef RAC3_PREP_MXCSR
        _mm_setcsr(fe.csr);  // (flush-to-zero, denormals-are-zero: not in every C library's fenv_t)
#endif
        {
            const prof::Job pj(prof::kWorkerReplicaPrep, lane);
            prep_run(P, seen, nc, UINT64_MAX);
        }
        lk.lock();
    }
}
int prep_threads() {
    static const int n = [] {
        const char* e = std::getenv("RAC3_PERF_REPLICA_PREP_THREADS");
        return e != nullptr ? std::clamp(std::atoi(e), 0, 8) : 3;
    }();
    return n;
}
// a job for `prims` (the frame's whole list) posted to the threads: its number
uint32_t prep_post(PrepPool& P, const std::vector<Primitive>& prims, const Viewport& v, float FB_W, float FB_H, const DepthMap* depth, bool fx_external) {
    if (!P.started) {
        P.started = true;
        for (int i = 0; i < prep_threads(); ++i) std::thread(prep_worker, i).detach();
    }
    const size_t n = prims.size(), nc = (n + kPrepChunk - 1) / kPrepChunk;
    if (P.recs.size() < n) P.recs.resize(n);
    if (P.chunks.size() < nc) P.chunks.resize(nc);
    for (auto& w : P.samp_bits) w.store(0, std::memory_order_relaxed);
    P.hud.store(0, std::memory_order_relaxed);
    P.samp_done.store(0, std::memory_order_relaxed);
    P.ctx.prims = &prims;
    P.ctx.n = n;
    P.ctx.v = v;
    P.ctx.FB_W = FB_W;
    P.ctx.FB_H = FB_H;
    P.ctx.depth = depth;
    P.ctx.fx_external = fx_external;
    for (int i = 0; i < 256; ++i) P.ctx.k255[i] = static_cast<float>(i) / 255.0f;  // (in this thread's float environment, the records' too)
    P.ctx.rt_kx = g_rt_kx;
    P.ctx.rt_ky = g_rt_ky;
    P.ctx.rt_fbw = g_rt_fbw;
    P.nc = nc;
    uint32_t gen = 0;
    {
        std::lock_guard<std::mutex> lk(P.m);
        std::fegetenv(&P.fenv.env);
#ifdef RAC3_PREP_MXCSR
        P.fenv.csr = _mm_getcsr();
#endif
        if (++P.gen == 0) ++P.gen;  // (0: a chunk never made)
        gen = P.gen;
        P.job_nc = nc;
        P.ticket.store(static_cast<uint64_t>(gen) << 32, std::memory_order_release);
    }
    P.cv.notify_all();
    return gen;
}
// the main thread: chunk `ch`'s records, made by it if no thread has taken it yet
void prep_wait(PrepPool& P, uint32_t gen, size_t ch) {
    if (P.ready[ch].load(std::memory_order_acquire) == gen) return;
    prep_run(P, gen, P.nc, P.nc + ch + 1);
    uint32_t r = P.ready[ch].load(std::memory_order_acquire);
    if (r == gen) return;
    const auto t0 = std::chrono::steady_clock::now();
    prep_until(P, "a chunk's records", [&] { return P.ready[ch].load(std::memory_order_acquire) == gen; });
    ++P.waits;
    P.wait_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void draw_list(const Gs& gs, const std::vector<Primitive>& prims, bool fx_external, const Gs::TexStats* tex, int win_w, int win_h, float FB_W, float FB_H,
               const DepthMap* depth, const Viewport* vp, int prim_filter, size_t from, size_t to) {
    if (prims.empty() || from >= std::min(to, prims.size())) return;
    // (M45) the records' pool is one: only the outermost drawing (no call inside another's, none from another thread at once) uses it
    static std::atomic<int> s_draw_depth{0};
    struct DepthGuard {
        bool outer;
        DepthGuard() : outer(s_draw_depth.fetch_add(1, std::memory_order_acq_rel) == 0) {}
        ~DepthGuard() { s_draw_depth.fetch_sub(1, std::memory_order_acq_rel); }
    } depth_guard;
    // (M52, RAC3_PERF_ZREAD_COPY) the Z read's copy made inside a whole frame's outermost drawing only; one the read of the frame before
    // did not take given up (its fence waited for: its buffer the next copy's)
    struct ZcGuard {
        bool on;
        explicit ZcGuard(bool o) : on(o) {
            if (!on) return;
            if (g_zc.armed) {
                vk::read_fenced_wait(g_zc.fr);
                g_zc.armed = false;
                ++g_zc.unused;
            }
            g_zc_drawing = true;
        }
        ~ZcGuard() {
            if (on) g_zc_drawing = false;
        }
    } zc_guard(depth_guard.outer && from == 0 && to >= prims.size() && vk::is_active());
    if (flake_on()) g_flake.mark = -1;
    const auto draw_t0 = std::chrono::steady_clock::now();
    draw_init();
    Viewport v;
    if (vp != nullptr) v = *vp;
    else { v.w = win_w; v.h = win_h; }
    g_rt_kx = v.rt_kx;
    g_rt_ky = v.rt_ky;
    g_rt_fbw = v.screen_fbw;
    // (M23) with Vulkan: the same decisions, the GL calls replaced by vk_context's (the targets on its stack, the state a pipeline's,
    // drawn at flush()); the frame's own target is the one bound when draw() is called
    const bool vkon = vk::is_active();
    GLint depth_func = GL_LESS;
    if (vkon) {
        vk_bind(-1);
    } else {
    glGetIntegerv(GL_DEPTH_FUNC, &depth_func);
    glUseProgram(g_prog);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_SCISSOR_TEST);
    glActiveTexture(GL_TEXTURE0);
    }
    // the program in use (the replica's, or an MRP batch's: Primitive type 9). The uniforms of the GS state are set on a program
    // when it draws (sync below): a run of one state may draw with both (a batch's triangles between the replica's)
    GLuint cur_prog = g_prog;
    float cur_fbw = FB_W, cur_fbh = FB_H;  // (uFb, uRt: the target bound)
    int cur_rtflag = 0;
    int cur_pass = 0;  // (uPass)
    float scr_map[4] = {0, 0, 0, 0};  // (uScrMap: the frame's copy, of the primitive drawn alone)
    GLint screen_fbo = 0;
    if (vkon) {
        vk::set_viewport(v.x, v.y, v.w, v.h);
    } else {
        glViewport(v.x, v.y, v.w, v.h);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &screen_fbo);
    }
    // the frame pages drawn into and then sampled (TEX0's base = FRAME's page * 32): render targets
    // A page sampled as CT32, CT24 or CT16 / CT16S counts: level 1's cutscenes draw the frame at half size into a CT16 page
    // (FRAME 0x2040193: 256 x 256 at page 0x193) and sample it as CT16 in the same frame (the distortion's triangles); counting
    // CT32 only, that page was taken for the screen and the half-size copy showed at the frame's top left. (The target keeps
    // 8 bits a channel: the GS's 5:5:5:1 of a CT16 page and TEXA's alpha on sampling it are not modelled.)
    auto frame_format = [](uint32_t psm) { return psm == 0x00 || psm == 0x01 || psm == 0x02 || psm == 0x0a; };
    std::set<uint32_t> sampled;
    // (M28c, RAC3_PERF_REPLICA=1, off by default: no gain measured, level 4 Original 4:3 3 frames a second slower with it) the same
    // pages as a bit per TBP (14 bits): the loop's lookups a bit each, the set made from them; the primitives ahead prefetched
    static const bool s_fast = [] {
        const char* e = std::getenv("RAC3_PERF_REPLICA");
        return e != nullptr && std::atoi(e) != 0;
    }();
    std::vector<uint8_t> sampled_bit(s_fast ? 1u << 14 : 0u, 0);
    // (M45, RAC3_PERF_REPLICA_PREP) the frame's whole list prepared on the threads (above): the sampled pages from their first pass
    const int prep_mode = replica_prep_mode();
    static const bool s_prep_blocked = std::getenv("RAC3_GS_PROBE_SKIP") != nullptr || std::getenv("RAC3_2D_EDGES") != nullptr;  // (testing hooks)
    PrepPool* P = nullptr;
    uint32_t pgen = 0;
    size_t pnc = 0;
    if (prep_mode != 0 && depth_guard.outer && from == 0 && std::min(to, prims.size()) == prims.size() && prim_filter == 0 && !s_fast && !s_prep_blocked &&
        prims.size() <= kPrepChunk * kPrepMaxChunks) {
        P = &prep_pool();
        pgen = prep_post(*P, prims, v, FB_W, FB_H, depth, fx_external);
        pnc = P->nc;
        prep_run(*P, pgen, pnc, pnc);  // (the main thread helps with the first pass)
        prep_until(*P, "the sampled pages", [&] { return P->samp_done.load(std::memory_order_acquire) >= pnc; });
        for (uint32_t w = 0; w < 256; ++w)
            for (uint64_t b = P->samp_bits[w].load(std::memory_order_relaxed); b != 0; b &= b - 1)
                sampled.insert(sampled.end(), w * 64 + static_cast<uint32_t>(__builtin_ctzll(b)));
    }
    if (P != nullptr && prep_mode == 2) {  // (testing: the loop's own set too, compared)
        std::set<uint32_t> own;
        for (const Primitive& p : prims) {
            if (field(p.st.prim, 4, 1) != 0 && frame_format(field(p.st.tex0, 20, 6))) own.insert(field(p.st.tex0, 0, 14));
            if (p.type == 9 && p.batch)
                for (const HostBatch::Group& g : p.batch->groups)
                    if (field(g.st.prim, 4, 1) != 0 && frame_format(field(g.st.tex0, 20, 6))) own.insert(field(g.st.tex0, 0, 14));
        }
        ++g_prep_chk[0];
        if (own != sampled) {
            ++g_prep_chk[1];
            std::fprintf(stderr, "[replica-prep] the sampled pages differ (%zu, the loop's %zu)\n", sampled.size(), own.size());
        }
    }
    if (P != nullptr) {
    } else if (s_fast) {
        auto note = [&](uint32_t tbp) {
            if (sampled_bit[tbp] == 0) sampled_bit[tbp] = 1, sampled.insert(tbp);
        };
        for (const Primitive& p : prims) {
            if (field(p.st.prim, 4, 1) != 0 && frame_format(field(p.st.tex0, 20, 6))) note(field(p.st.tex0, 0, 14));
            if (p.type == 9 && p.batch)
                for (const HostBatch::Group& g : p.batch->groups)
                    if (field(g.st.prim, 4, 1) != 0 && frame_format(field(g.st.tex0, 20, 6))) note(field(g.st.tex0, 0, 14));
        }
    } else {
    for (const Primitive& p : prims) {
        if (field(p.st.prim, 4, 1) != 0 && frame_format(field(p.st.tex0, 20, 6))) sampled.insert(field(p.st.tex0, 0, 14));
        if (p.type == 9 && p.batch)  // (a batch: its groups' textures, as its triangles' would be)
            for (const HostBatch::Group& g : p.batch->groups)
                if (field(g.st.prim, 4, 1) != 0 && frame_format(field(g.st.tex0, 20, 6))) sampled.insert(field(g.st.tex0, 0, 14));
    }
    }
    auto is_sampled = [&](uint32_t tbp) { return s_fast ? sampled_bit[tbp & 0x3fff] != 0 && tbp < (1u << 14) : sampled.count(tbp) != 0; };
    ++g_sampled_gen;
    int cur_rt = -1;  // the target bound: -1 the screen (-2: not known, set again)
    std::vector<V> verts;
    // Consecutive primitives with the same GL state are one buffer upload and one draw: `key` holds
    // everything the loop sets before a primitive's draw, `batch` the vertices waiting for it. The
    // order of the primitives (and so of the blending) is the same; a primitive that copies the
    // screen (DATE / frame sampling) is drawn alone, a texture upload or a render target (re)creation
    // closes the batch before it happens (they would change what the waiting vertices draw with).
    using Key = RepKey;  // (M45: at the file's scope, the records' too)
    std::vector<V> batch;
    Key cur, applied;  // the last primitive's key, and the one the GL state was last set to
    struct ProgState {
        GLuint prog = 0;
        const DrawLocs* L = nullptr;
        bool valid = false;
        Key key;
        float fbw = 0, fbh = 0;
        int rt = -1, pass = -1;
    };
    std::vector<ProgState> prog_states;  // (this call's: the uniforms each program was given)
    // the GS state `applied` (and the target's size, the pass) as uniforms of `prog`, made the program in use: what differs from
    // what it was last given
    auto sync = [&](GLuint prog) {
        if (prog != cur_prog) {
            glUseProgram(prog);
            cur_prog = prog;
        }
        ProgState* ps = nullptr;
        for (ProgState& x : prog_states)
            if (x.prog == prog) ps = &x;
        if (ps == nullptr) {
            prog_states.push_back(ProgState{});
            ps = &prog_states.back();
            ps->prog = prog;
            ps->L = prog == g_prog ? &g_loc : &g_prog_locs[prog];
        }
        const DrawLocs& d = *ps->L;
        const Key& k = applied;
        const bool all = !ps->valid;
        auto c = [&](auto m) { return all || k.*m != ps->key.*m; };
        if (all || ps->fbw != cur_fbw || ps->fbh != cur_fbh) glUniform2f(d.fb, cur_fbw, cur_fbh);
        if (all || ps->rt != cur_rtflag) glUniform1i(d.rt, cur_rtflag);
        if (all || ps->pass != cur_pass) glUniform1i(d.pass, cur_pass);
        if (c(&Key::sx)) glUniform1f(d.scale_x, k.sx);
        if (c(&Key::tme)) glUniform1i(d.tme, k.tme);
        if (c(&Key::fge)) glUniform1i(d.fge, k.fge);
        if (c(&Key::fogcol)) glUniform3f(d.fog_col, static_cast<float>(k.fogcol & 0xff) / 255.0f, static_cast<float>((k.fogcol >> 8) & 0xff) / 255.0f, static_cast<float>((k.fogcol >> 16) & 0xff) / 255.0f);
        if (c(&Key::tfx)) glUniform1i(d.tfx, k.tfx);
        if (c(&Key::tcc)) glUniform1i(d.tcc, k.tcc);
        if (c(&Key::ate)) glUniform1i(d.ate, k.ate);
        if (c(&Key::atst)) glUniform1i(d.atst, k.atst);
        if (c(&Key::aref)) glUniform1i(d.aref, k.aref);
        if (c(&Key::afail)) glUniform1i(d.afail, k.afail);
        if (c(&Key::scr)) glUniform1i(d.scr_tex, k.scr);
        if (c(&Key::dt)) glUniform1i(d.date, k.dt);
        if (c(&Key::datm)) glUniform1i(d.datm, k.datm);
        if (k.scr != 0 || k.dt != 0) glUniform4f(d.scr_map, scr_map[0], scr_map[1], scr_map[2], scr_map[3]);
        if (c(&Key::mip_n)) glUniform1i(d.mip_n, k.mip_n);
        if (c(&Key::mip_lo)) glUniform1i(d.mip_lo, k.mip_lo);
        if (c(&Key::lcm)) glUniform1i(d.mip_lcm, k.lcm);
        if (c(&Key::mxl)) glUniform1i(d.mip_mxl, k.mxl);
        if (c(&Key::mip_k)) glUniform1f(d.mip_k, k.mip_k);
        if (c(&Key::mip_l)) glUniform1f(d.mip_l, k.mip_l);
        ps->key = k;
        ps->valid = true;
        ps->fbw = cur_fbw;
        ps->fbh = cur_fbh;
        ps->rt = cur_rtflag;
        ps->pass = cur_pass;
        return ps->L;
    };
    // what waits to be drawn with the state `applied`, in order: runs of the replica's triangles (`batch`'s vertices from
    // `first`) and segments of MRP batches
    struct Item {
        bool host = false;
        size_t first = 0, count = 0;
        const HostBatch* hb = nullptr;
        size_t seg = 0;
        const BatchDrawer* drawer = nullptr;
        GLuint prog = 0;
        int depth_mode = 0;
        float dab[4] = {0, 0, 0, 0};
    };
    std::vector<Item> items;
    bool have = false;
    bool dirty = true;         // the GL state is not `applied`'s (set all of it)
    bool screen_bound = false;  // the screen copy is bound on texture unit 1
    vk::GpuImage* vdate_img = nullptr;  // (M33c, Vulkan) a render target's copy a DATE primitive reads (its run: that primitive alone)
    bool vdate_lr_barrier = false;      // (M51) local-read pass needs in-pass BY_REGION barrier on !reuse
    // the last primitive's texture (its image, TEX0, TEXA) and the GL texture of it: the next primitive
    // with the same finds it without the lookups
    bool last_tex_valid = false;
    const TexImage* last_tex_img = nullptr;
    uint64_t last_tex0 = 0, last_texa = 0;
    std::uint64_t last_tex_id = 0;
    GLenum batch_mode = GL_TRIANGLES;
    constexpr size_t kVboBytes = sizeof(V) * 131072;
    size_t vbo_off = kVboBytes;  // (a new buffer at the first draw)
    // a draw call `dc` of the state `applied`: the alpha test's fail modes that write the colour and the Z of different pixels
    auto issue = [&](auto&& dc) {
        // the alpha test's fail mode FB_ONLY / RGB_ONLY / ZB_ONLY with Z writes: the GS writes the colour and the Z of different
        // pixels (a failed pixel: the colour only, or the Z only), so the colour pass writes no Z and the Z pass no colour
        static const bool no_split = std::getenv("RAC3_GS_AFAIL_SPLIT") != nullptr && std::atoi(std::getenv("RAC3_GS_AFAIL_SPLIT")) == 0;  // (testing: the old way)
        const bool split = !no_split && applied.ztest && applied.zwrite && applied.ate != 0 && applied.atst != 1 && applied.afail != 0;
        // (the Z pass first, then the colour against it with LEQUAL: an opaque part's own back faces stay hidden as the GS's per-primitive Z
        // writes hide them; a pixel failing the test writes no Z, so what is drawn after it inside a translucent shell still shows)
        if (split) {
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            cur_pass = 1;
            dc();
            cur_pass = 0;
            const std::uint32_t m = applied.fbmsk;
            glColorMask((m & 0xffu) != 0xffu, (m & 0xff00u) != 0xff00u, (m & 0xff0000u) != 0xff0000u, (m & 0xff000000u) != 0xff000000u);
            glDepthMask(GL_FALSE);
            if (applied.ztst >= 2) glDepthFunc(GL_LEQUAL);  // (ALWAYS stays ALWAYS: the text over a panel whatever the Z under it)
        }
        // RGB_ONLY with the test NEVER: every pixel fails, the colour is written and the frame's alpha kept (the text drawn
        // over the menus' panels in their render target keeps the panel's alpha, which the panel's copy to the screen blends with)
        const bool rgb_only = applied.ate != 0 && applied.atst == 0 && applied.afail == 3;
        if (rgb_only) {
            const std::uint32_t m = applied.fbmsk;
            glColorMask((m & 0xffu) != 0xffu, (m & 0xff00u) != 0xff00u, (m & 0xff0000u) != 0xff0000u, GL_FALSE);
        }
        dc();
        if (rgb_only) {
            const std::uint32_t m = applied.fbmsk;
            glColorMask((m & 0xffu) != 0xffu, (m & 0xff00u) != 0xff00u, (m & 0xff0000u) != 0xff0000u, (m & 0xff000000u) != 0xff000000u);
        }
        if (split) {
            glDepthMask(GL_TRUE);
            glDepthFunc(applied.ztst == 0 ? GL_NEVER : applied.ztst == 1 ? GL_ALWAYS : applied.ztst == 2 ? GL_LEQUAL : GL_LESS);
        }
    };
    // (M23) flush()'s drawing with Vulkan: the textures' images in the shaders' layout, the pipeline of `applied` (the AFAIL split's
    // two passes and RGB_ONLY's mask as issue()'s), the replica's runs drawn from the vertices put in the frame's ring
    auto vk_flush_draw = [&] {
        if (batch.empty()) return;
        if (gpulog_on()) {  // (testing)
            const Key& lk = applied;
            double ar = 0;
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            for (const V& v : batch) x0 = std::min(x0, v.x), x1 = std::max(x1, v.x), y0 = std::min(y0, v.y), y1 = std::max(y1, v.y);
            if (!lk.lines)
                for (size_t i = 0; i + 2 < batch.size(); i += 3)
                    ar += std::abs((batch[i + 1].x - batch[i].x) * (batch[i + 2].y - batch[i].y) - (batch[i + 2].x - batch[i].x) * (batch[i + 1].y - batch[i].y)) / 2;
            char b[400];
            std::snprintf(b, sizeof b, "tris %5zu area %9.0f box %.0f,%.0f..%.0f,%.0f | rt %d tme %d tex %llx scr %d dt %d blend %d alpha %llx z %d/%d/%d ate %d/%d/%d mask %08x mip %d fb %.0fx%.0f", batch.size() / 3, ar, x0, y0, x1, y1,
                          int(lk.to_rt), int(lk.tme), static_cast<unsigned long long>(lk.tex), int(lk.scr), int(lk.dt), int(lk.blend), static_cast<unsigned long long>(lk.alpha), int(lk.ztest), int(lk.ztst), int(lk.zwrite),
                          int(lk.ate), int(lk.atst), int(lk.afail), static_cast<unsigned>(lk.fbmsk), int(lk.mip_n), FB_W, FB_H);
            gpulog_mark(b);
        }
        const bool active_before = vk::rendering_active();
        const uint64_t rpid_before = vk::render_pass_id();
        const Key& k = applied;
        vk::GpuImage* tex = k.tme != 0 && k.tex != 0 ? reinterpret_cast<vk::GpuImage*>(k.tex) : nullptr;
        if (tex != nullptr && tex->image != VK_NULL_HANDLE) vk_sampled(*tex);
        else tex = nullptr;
        vk::GpuImage* mips[3] = {nullptr, nullptr, nullptr};
        for (int m = 0; m < 3; ++m)
            if (k.tme != 0 && m < k.mip_n && k.mip_id[m] != 0) {
                mips[m] = reinterpret_cast<vk::GpuImage*>(k.mip_id[m]);
                if (mips[m]->image != VK_NULL_HANDLE) vk_sampled(*mips[m]);
                else mips[m] = nullptr;
            }
        const bool local_date = k.date_lr;
        const bool scr = k.scr != 0 || (k.dt != 0 && !local_date);
        // (M33c) a DATE primitive drawn into a render target reads that target's copy (rt_read_copy), else the screen's
        vk::GpuImage& scr_img = k.dt != 0 && k.to_rt && vdate_img != nullptr ? *vdate_img : g_vscreen;
        if (scr && scr_img.image != VK_NULL_HANDLE) vk_sampled(scr_img);
        DrawState bs{};
        bs.prim = k.blend ? (1ull << 6) : 0;
        bs.alpha = k.alpha;
        HostState hs;
        vk_blend_of(bs, k.to_rt, hs);
        VkPipeKey pk;
        pk.prog = local_date ? 2 : 0;
        pk.topo = k.lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        pk.zt = k.ztest;
        pk.zw = k.ztest && k.zwrite;
        pk.cmp = !k.ztest ? VK_COMPARE_OP_ALWAYS : k.ztst == 0 ? VK_COMPARE_OP_NEVER : k.ztst == 1 ? VK_COMPARE_OP_ALWAYS : k.ztst == 2 ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS;
        pk.blend = hs.vk_blend;
        pk.sf = hs.vk_sf;
        pk.df = hs.vk_df;
        pk.op = hs.vk_op;
        const std::uint32_t m = k.fbmsk;
        pk.mask = ((m & 0xffu) != 0xffu ? 1u : 0u) | ((m & 0xff00u) != 0xff00u ? 2u : 0u) | ((m & 0xff0000u) != 0xff0000u ? 4u : 0u) | ((m & 0xff000000u) != 0xff000000u ? 8u : 0u);
        vk_target_formats(pk);
        if (pk.dfmt == 0) pk.zt = pk.zw = false;
        bool blend_const = hs.vk_blend;  // (M60) the blend constant set for the draw
        if (pk.blend && replica_replace_on() && pk.sf == VK_BLEND_FACTOR_CONSTANT_ALPHA && pk.df == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA &&
            pk.op == VK_BLEND_OP_ADD && hs.vk_fix == 1.0f)
            pk.blend = false, pk.sf = VK_BLEND_FACTOR_ONE, pk.df = VK_BLEND_FACTOR_ZERO, blend_const = false;
        pk.count = k.count;
        if (k.count != 0) pk.sf = VK_BLEND_FACTOR_ONE, pk.df = VK_BLEND_FACTOR_ZERO, pk.op = VK_BLEND_OP_ADD;  // (k.blend is false; the colour is masked)
        static const bool no_split = std::getenv("RAC3_GS_AFAIL_SPLIT") != nullptr && std::atoi(std::getenv("RAC3_GS_AFAIL_SPLIT")) == 0;
        const bool split = !no_split && k.ztest && k.zwrite && k.ate != 0 && k.atst != 1 && k.afail != 0;
        const bool split_z = split && !((perf_full_prog() & 2) != 0 && k.atst == 0 && k.afail != 2);  // (the Z pass drawn)
        const bool rgb_only = k.ate != 0 && k.atst == 0 && k.afail == 3;
        if (g_zc.armed && g_zc.valid && k.ztest && k.zwrite && !(k.ate != 0 && k.atst == 0 && k.afail != 2) &&
            g_vk_bound == static_cast<int>(g_zc.page)) {  // (M52) depth written into the copy's target (not by an alpha test NEVER without ZB_ONLY: every pixel discarded where Z is written)
            // (over the copy's area - the target's GS pixels, as the vertices; two pixels' margin - by each primitive's box)
            const float ax0 = static_cast<float>(g_zc.x - 2), ax1 = static_cast<float>(g_zc.x + g_zc.w + 2);
            const float ay0 = static_cast<float>(g_zc.y - 2), ay1 = static_cast<float>(g_zc.y + g_zc.h + 2);
            const size_t n = k.lines ? 2 : 3;
            bool over = k.sx != 1.0f || batch.size() % n != 0;
            for (size_t i = 0; !over && i < batch.size(); i += n) {
                float bx0 = batch[i].x, bx1 = bx0, by0 = batch[i].y, by1 = by0;
                for (size_t j = 1; j < n; ++j)
                    bx0 = std::min(bx0, batch[i + j].x), bx1 = std::max(bx1, batch[i + j].x), by0 = std::min(by0, batch[i + j].y), by1 = std::max(by1, batch[i + j].y);
                over = !(bx1 < ax0 || bx0 > ax1 || by1 < ay0 || by0 > ay1);
            }
            if (over) zcopy_invalidate(0);
        }
        const vk::RingAlloc ra = vk::alloc_ring(batch.size() * sizeof(V), 16);
        std::memcpy(ra.ptr, batch.data(), batch.size() * sizeof(V));
        const VkSamplerAddressMode ws = k.wrap_s != 0 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        const VkSamplerAddressMode wt = k.wrap_t != 0 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        const VkFilter f0 = k.lin != 0 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST, f1 = k.lin_min != 0 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        const VkSampler s0 = vk::get_sampler(f0, f0, ws, wt), s1 = vk::get_sampler(f1, f1, ws, wt);
        const VkSampler near = vk::get_sampler(VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
        const VkImageView white = vk::white_texture().view;
        const VkDescriptorImageInfo infos[5] = {
            vk_image_info(tex != nullptr ? tex->view : white, s0),
            vk_image_info(scr && scr_img.image != VK_NULL_HANDLE ? scr_img.view : white, near),
            vk_image_info(mips[0] != nullptr ? mips[0]->view : white, s1),
            vk_image_info(mips[1] != nullptr ? mips[1]->view : white, s1),
            vk_image_info(mips[2] != nullptr ? mips[2]->view : white, s1),
        };
        VkPush push{};
        push.uFb[0] = cur_fbw;
        push.uFb[1] = cur_fbh;
        push.uScaleX = k.sx;
        push.uRt = cur_rtflag;
        push.uFogCol[0] = static_cast<float>(k.fogcol & 0xff) / 255.0f;
        push.uFogCol[1] = static_cast<float>((k.fogcol >> 8) & 0xff) / 255.0f;
        push.uFogCol[2] = static_cast<float>((k.fogcol >> 16) & 0xff) / 255.0f;
        push.uFge = k.fge;
        for (int i = 0; i < 4; ++i) push.uScrMap[i] = scr_map[i];
        push.uTme = k.tme;
        push.uTfx = k.tfx;
        push.uTcc = k.tcc;
        push.uAte = k.ate;
        push.uAtst = k.atst;
        push.uAref = k.aref;
        push.uAfail = k.afail;
        push.uScrTex = k.scr;
        push.uDate = k.dt;
        push.uDatm = k.datm;
        push.uMipN = k.mip_n;
        push.uMipLo = k.mip_lo;
        push.uMipLcm = k.lcm;
        push.uMipMxl = k.mxl;
        push.uMipK = k.mip_k;
        push.uMipL = k.mip_l;
        // (the pipelines made before the rendering begins: their formats the bound target's)
        VkPipeKey zk = pk;
        zk.mask = 0;
        const bool dyn = replica_dyn_on();  // (M44: one pipeline, zk's / pk's depth states and colour writes set per draw)
        const VkPipeline zpipe = split && !dyn ? vk_pipe(zk) : VK_NULL_HANDLE;
        if (split) {
            pk.zw = false;
            if (k.ztst >= 2) pk.cmp = VK_COMPARE_OP_LESS_OR_EQUAL;
        }
        if (rgb_only) pk.mask &= ~8u;
#if defined(__ANDROID__)
        bool split_alpha = false;
        const auto src_alpha = [](int f) { return f == VK_BLEND_FACTOR_SRC_ALPHA || f == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; };
        if (cur_rtflag && pk.blend && (pk.mask & 7u) && (src_alpha(pk.sf) || src_alpha(pk.df)) && !vk::has_dual_src_blend()) {
            // Fixed-alpha sprites (including menu fades) only need one pass.
            if ((!k.tme || !k.tcc) && std::all_of(batch.begin(), batch.end(), [&](const V& v) { return v.a == batch.front().a; })) {
                hs.vk_fix = std::clamp(batch.front().a * (255.0f / 128.0f), 0.0f, 1.0f);
                const auto fixed = [](int f) -> int {
                    if (f == VK_BLEND_FACTOR_SRC_ALPHA) return VK_BLEND_FACTOR_CONSTANT_ALPHA;
                    if (f == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA) return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
                    return f;
                };
                pk.sf = fixed(pk.sf);
                pk.df = fixed(pk.df);
            } else {
                push.uRt = 2;
                split_alpha = (pk.mask & VK_COLOR_COMPONENT_A_BIT) != 0;
                pk.mask &= ~8u;
            }
        }
#else
        constexpr bool split_alpha = false;
#endif
        // a big fill of a state the fixed programs know (the Z pass, when there is one, keeps the program of every state)
        if ((perf_full_prog() & 1) != 0 && !split_z && !local_date && !k.lines && k.fge == 0 && k.scr == 0 && k.mip_n == 0 && !(k.dt != 0 && k.tme != 0) &&
            (k.ate == 0 || k.atst == 1 || (k.atst == 0 && (k.afail == 1 || k.afail == 3))) && batch.size() <= 600) {
            float ar = 0.0f;
            for (size_t i = 0; i + 2 < batch.size(); i += 3)
                ar += std::abs((batch[i + 1].x - batch[i].x) * (batch[i + 2].y - batch[i].y) - (batch[i + 2].x - batch[i].x) * (batch[i + 1].y - batch[i].y));
            if (ar * 16.0f >= cur_fbw * cur_fbh) pk.prog = 3 + (k.tme != 0 ? 2 : k.dt != 0 ? 1 : 0);  // (twice the area: a 32nd of the frame)
        }
        VkPipeKey dk = pk;
        if (dyn) dk.dyn = true, dk.zw = false, dk.cmp = 0;
        const VkPipeline cpipe = vk_pipe(dk);
        VkPipeline apipe = VK_NULL_HANDLE;
        if (split_alpha) {
            VkPipeKey alpha = pk;
            alpha.mask = VK_COLOR_COMPONENT_A_BIT;
            alpha.blend = false;
            if (alpha.zw && alpha.cmp == VK_COMPARE_OP_LESS) alpha.cmp = VK_COMPARE_OP_LESS_OR_EQUAL;
            alpha.zw = false;
            apipe = vk_pipe(alpha);
        }
        vk_ready(blend_const ? hs.vk_fix : -1.0f);
        if (local_date && vdate_lr_barrier) {
            if (active_before && vk::render_pass_id() == rpid_before) {
                vk::local_read_barrier();
                ++g_date_lr_st[1];
            } else {
                ++g_date_lr_st[2];
            }
            vdate_lr_barrier = false;
        }
        const VkPipelineLayout layout = local_date ? g_vdate_layout : g_vlayout;
        const VkDescriptorSet set = local_date ? vk_date_set(infos, vk_bound_color()->view) : vk_replica_set(infos);  // (M44 / M51)
        const VkCommandBuffer cb = vk::cmd();
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
        vkCmdBindVertexBuffers(cb, 0, 1, &ra.buffer, &ra.offset);
        auto pass = [&](VkPipeline pipe, int upass) {
            const bool dynamic = dyn && (!split_alpha || pipe != apipe);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, dynamic ? cpipe : pipe);
            if (dynamic) {  // (M44: set before every pass - a pipeline bound elsewhere with these static undoes them)
                const VkPipeKey& q = upass == 1 ? zk : pk;
                const VkBool32 cw = upass == 1 ? VK_FALSE : VK_TRUE;
                vkCmdSetDepthWriteEnable(cb, q.zw ? VK_TRUE : VK_FALSE);
                vkCmdSetDepthCompareOp(cb, static_cast<VkCompareOp>(q.cmp));
                vkCmdSetColorWriteEnableEXT(cb, 1, &cw);
            }
            push.uPass = upass;
            vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
            for (const Item& it : items)
                if (!it.host) vkCmdDraw(cb, static_cast<uint32_t>(it.count), 1, static_cast<uint32_t>(it.first), 0);
        };
        if (split_z) pass(zpipe, 1);
        pass(cpipe, 0);
        if (split_alpha) {
            // Repeat colour coverage, writing the raw GS byte only.
            push.uRt = cur_rtflag;
            pass(apipe, 0);
        }
    };
    auto flush = [&] {
        if (items.empty()) return;
        ++g_stat_draws;
        if (vkon) {  // (M23)
            const bool logged = gpulog_on() && !batch.empty();
            vk_flush_draw();
            if (logged) gpulog_mark(nullptr);
            batch.clear();
            items.clear();
            return;
        }
        // the vertices appended to one big buffer (a new one when it is full), drawn from their offset
        const size_t bytes = batch.size() * sizeof(V);
        if (bytes != 0) {
            if (vbo_off + bytes > kVboBytes) {
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(std::max(kVboBytes, bytes)), nullptr, GL_STREAM_DRAW);
                vbo_off = 0;
            }
            glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(vbo_off), static_cast<GLsizeiptr>(bytes), batch.data());
        }
        const GLint base = static_cast<GLint>(vbo_off / sizeof(V));
        issue([&] {
            for (const Item& it : items) {
                if (!it.host) {
                    sync(g_prog);
                    glDrawArrays(batch_mode, base + static_cast<GLint>(it.first), static_cast<GLsizei>(it.count));
                    continue;
                }
                const DrawLocs* d = sync(it.prog);
                glUniform1i(d->depth_mode, it.depth_mode);
                if (it.depth_mode != 0) glUniform4f(d->depth_ab, it.dab[0], it.dab[1], it.dab[2], it.dab[3]);
                it.drawer->draw(*it.hb, it.seg, it.prog);
                glBindVertexArray(g_vao);
                glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
            }
        });
        vbo_off += bytes;
        batch.clear();
        items.clear();
    };
    // the batch drawn and the state forgotten (what follows sets all of it again)
    auto close_batch = [&] {
        flush();
        have = false;
        g_fbc.on = false;  // (M53: a feedback run's copies are one batch's)
    };
    static const bool prim_dbg = std::getenv("RAC3_GS_PRIMDBG") != nullptr;  // testing: the frame's 3D primitives' extents
    if (prim_dbg) {
        static int frames = 0;
        if (++frames % 100 == 0) {
            int n3 = 0, huge = 0, shown = 0;
            for (const Primitive& p : prims) {
                if (!p.vu || p.moby || p.type != 3) continue;
                ++n3;
                float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
                for (const Vertex& q : p.v) { x0 = std::min(x0, q.x); x1 = std::max(x1, q.x); y0 = std::min(y0, q.y); y1 = std::max(y1, q.y); }
                if (x1 - x0 > 1500 || y1 - y0 > 1500) {
                    ++huge;
                    if (shown++ < 6)
                        std::fprintf(stderr, "[gs-dbg] huge tri (start %03x) x %.1f..%.1f y %.1f..%.1f z %u %u %u q %g %g %g\n", p.vu_start, x0, x1, y0, y1, p.v[0].z, p.v[1].z, p.v[2].z, p.v[0].q, p.v[1].q, p.v[2].q);
                }
            }
            std::fprintf(stderr, "[gs-dbg] frame %d: %d vu triangles, %d wider / taller than 1500 px\n", frames, n3, huge);
        }
    }
    // testing (RAC3_GS_PROBE=<x>,<y>[,<x2>,<y2>], RAC3_GS_PROBE_FILE=<file>): at each drawing the file written anew with the primitives
    // covering the GS point (x, y) of the frame they are drawn into (its index, type, the VU's / an effect's / a moby's, FRAME's page, its
    // box, colour, Z) and the marks and batches (types 7..10) in the order: at the run's end it holds the last drawing's
    static const char* s_probe = std::getenv("RAC3_GS_PROBE");
    if (s_probe != nullptr) {
        static int draws = 0;
        ++draws;
        float pt[4] = {0, 0, -1, -1};
        std::sscanf(s_probe, "%f,%f,%f,%f", &pt[0], &pt[1], &pt[2], &pt[3]);
        const char* fn = std::getenv("RAC3_GS_PROBE_FILE");
        if (FILE* pf = std::fopen(fn != nullptr ? fn : "gs_probe.txt", "w")) {
            std::fprintf(pf, "drawing %d: %zu primitives\n", draws, prims.size());
            for (size_t i = 0; i < prims.size(); ++i) {
                const Primitive& p = prims[i];
                const int fb = static_cast<int>(field(p.st.frame, 0, 9));
                if (p.type >= 7) {
                    std::fprintf(pf, "  #%zu type %d fbp %d fx_id %u vu %d\n", i, p.type, fb, p.fx_id, p.vu ? 1 : 0);
                    continue;
                }
                if (p.v.empty()) continue;
                float x0 = p.v[0].x, x1 = x0, y0 = p.v[0].y, y1 = y0;
                for (const Vertex& q : p.v) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
                for (int k = 0; k < 2; ++k) {
                    const float px = pt[2 * k], py = pt[2 * k + 1];
                    if (px < 0 || px < x0 || px > x1 || py < y0 || py > y1) continue;
                    std::fprintf(pf, "  pt%d #%zu hud %u/%u type %d vu %d (start %03x) moby %d fx %u fbp %d box %.1f..%.1f x %.1f..%.1f rgba %02x%02x%02x%02x z %u tex %d test %llx\n",
                                 k, i, p.hud, p.hud_id, p.type, p.vu ? 1 : 0, p.vu_start, p.moby ? 1 : 0, p.fx, fb, x0, x1, y0, y1, static_cast<int>(p.v[0].r),
                                 static_cast<int>(p.v[0].g), static_cast<int>(p.v[0].b), static_cast<int>(p.v[0].a), p.v[0].z,
                                 field(p.st.prim, 4, 1) != 0 ? 1 : 0, static_cast<unsigned long long>(p.st.test));
                    if (p.tex != nullptr && !p.tex->px.empty()) {  // (the texture as the kick read it: TEX0, size, its texels' mean)
                        uint64_t sum[4] = {};
                        for (uint32_t t : p.tex->px)
                            for (int c = 0; c < 4; ++c) sum[c] += (t >> (8 * c)) & 0xff;
                        const uint64_t n = p.tex->px.size();
                        std::fprintf(pf, "      tex0 %016llx %dx%d mean %02llx%02llx%02llx%02llx id %llu\n", static_cast<unsigned long long>(p.st.tex0), p.tex->w, p.tex->h,
                                     static_cast<unsigned long long>(sum[0] / n), static_cast<unsigned long long>(sum[1] / n), static_cast<unsigned long long>(sum[2] / n),
                                     static_cast<unsigned long long>(sum[3] / n), static_cast<unsigned long long>(p.tex->id));
                    }
                    if (p.vu)
                        for (const Vertex& q : p.v)
                            std::fprintf(pf, "      v %.2f %.2f z %u q %g st %g %g rgba %02x%02x%02x%02x\n", q.x, q.y, q.z, q.q, q.s, q.t, q.r, q.g, q.b, q.a);
                }
            }
            std::fclose(pf);
        }
    }
    const size_t prim_end = std::min(to, prims.size());
    int host_run_fbp = -1;  // the target of the run of type-8 primitives the last primitive belonged to (-1: none)
    std::vector<Primitive> fakes;  // (a batch's groups as primitives of their state)
    std::vector<uint8_t> fake_made;
    // (M8) the frame's sections noted (src/render/hud_wide.h): its marker among the primitives
    bool hud_marked = false;
    if (P != nullptr && prep_mode != 2) {
        hud_marked = P->hud.load(std::memory_order_relaxed) != 0;  // (M45: the first pass's)
    } else {
    for (size_t pi = from; pi < std::min(to, prims.size()) && !hud_marked; ++pi) hud_marked = prims[pi].type == 11;
    }
    if (P != nullptr && prep_mode == 2 && hud_marked != (P->hud.load(std::memory_order_relaxed) != 0)) {
        ++g_prep_chk[1];
        std::fprintf(stderr, "[replica-prep] the sections' mark differs\n");
    }
    // (testing, RAC3_GS_PROBE_SKIP=<i>,..: those primitives of every drawing not drawn - which of them makes a pixel)
    static const std::vector<size_t> s_skip = [] {
        std::vector<size_t> v;
        if (const char* e = std::getenv("RAC3_GS_PROBE_SKIP"))
            for (const char* q = e; *q != 0;) {
                char* end = nullptr;
                v.push_back(static_cast<size_t>(std::strtoul(q, &end, 10)));
                q = *end == ',' ? end + 1 : end;
                if (end == q && *q != 0) break;
            }
        return v;
    }();
    // the GS's views of a render target's Z buffer (g_zfx above): the primitives at `i` drawn so, the count taken (0: not such a draw)
    auto zfx_try = [&](size_t i) -> size_t {
        const Primitive& p0 = prims[i];
        const DrawState& st = p0.st;
        if (p0.type != 6 || p0.v.size() != 2 || p0.vu || p0.batch != nullptr) return 0;
        const uint32_t fbp = field(st.frame, 0, 9), fpsm = field(st.frame, 24, 6), fbw = field(st.frame, 16, 6);
        if (static_cast<int>(fbp) == v.screen_fbp) return 0;
        const uint32_t fbmsk = field(st.frame, 32, 32);
        const bool tme = field(st.prim, 4, 1) != 0, abe = field(st.prim, 6, 1) != 0, fst = field(st.prim, 8, 1) != 0;
        const bool zwrite = field(st.test, 16, 1) != 0 && field(st.zbuf, 32, 1) == 0;
        const bool date = field(st.test, 14, 1) != 0;
        const bool ate = field(st.test, 0, 1) != 0 && field(st.test, 1, 3) != 1;
        static int s_unsupported = 0;
        auto unsupported = [&](const char* what) {
            if (s_unsupported++ < 8)
                std::fprintf(stderr, "[gs_draw] Z buffer view not drawn (%s): frame %llx tex0 %llx prim %llx alpha %llx test %llx zbuf %llx\n", what,
                             static_cast<unsigned long long>(st.frame), static_cast<unsigned long long>(st.tex0), static_cast<unsigned long long>(st.prim),
                             static_cast<unsigned long long>(st.alpha), static_cast<unsigned long long>(st.test), static_cast<unsigned long long>(st.zbuf));
        };
        auto box_of = [&](const Primitive& p, float& x0, float& y0, float& x1, float& y1) {
            x0 = std::min(p.v[0].x, p.v[1].x);
            x1 = std::max(p.v[0].x, p.v[1].x);
            y0 = std::min(p.v[0].y, p.v[1].y);
            y1 = std::max(p.v[0].y, p.v[1].y);
        };
        auto restore = [&] {
            static bool s_said = false;  // (the runs' logs: whether a frame had such a draw)
            if (!s_said) std::fprintf(stderr, "[gs_draw] a view of a render target's Z buffer drawn on its depth buffer (the first)\n");
            s_said = true;
            if (vkon) {  // (M23: the state set again from the next key)
                cur_rt = -2;
                dirty = true;
                screen_bound = false;
                last_tex_valid = false;
                return;
            }
            glUseProgram(g_prog);
            cur_prog = g_prog;
            glBindVertexArray(g_vao);
            glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
            glActiveTexture(GL_TEXTURE0);
            glEnable(GL_SCISSOR_TEST);
            cur_rt = -2;
            dirty = true;
            screen_bound = false;
            last_tex_valid = false;
        };
        const auto own = g_rt.find(fbp);
        if (own == g_rt.end() || own->second.fbo == 0) {
            // (A) a draw into the pages of a render target's Z buffer as colour (that Z buffer the one its Z-tested draws used last)
            RenderTarget* zr = nullptr;
            for (auto& [pg, r] : g_rt)
                if (r.fbo != 0 && r.depth != 0 && r.depth_w == r.w && r.depth_h == r.h && r.zbp == static_cast<int>(fbp) && (zr == nullptr || r.zuse > zr->zuse)) zr = &r;
            if (zr == nullptr) return 0;
            if (prim_filter == 1) return 1;
            // only the inversion is known: a white untextured sprite, (Cs - Cd) FIX 0x80 + 0 over the Z24's three bytes
            const Vertex& c = p0.v[1];
            const uint64_t al = st.alpha;
            const bool rgb = fpsm == 1 || ((fpsm == 0 || fpsm == 0x31) && (fbmsk & 0xff000000u) == 0xff000000u);
            const bool inv = !tme && abe && zr->zpsm == 1 && rgb && (fbmsk & 0xffffffu) == 0 && field(al, 0, 2) == 0 && field(al, 2, 2) == 1 &&
                             field(al, 4, 2) == 2 && field(al, 6, 2) == 2 && field(al, 32, 8) == 0x80 && c.r == 255 && c.g == 255 && c.b == 255 &&
                             !zwrite && !date && !ate && static_cast<int>(fbw) * 64 == zr->lw;
            if (!inv) {
                unsupported("a draw into a Z buffer");
                return 1;
            }
            float x0, y0, x1, y1;
            box_of(p0, x0, y0, x1, y1);
            x0 = std::max(std::ceil(x0), static_cast<float>(field(st.scissor, 0, 11)));
            x1 = std::min(std::ceil(x1), static_cast<float>(field(st.scissor, 16, 11) + 1));
            y0 = std::max(std::ceil(y0), static_cast<float>(field(st.scissor, 32, 11)));
            y1 = std::min(std::ceil(y1), static_cast<float>(field(st.scissor, 48, 11) + 1));
            if (x1 <= x0 || y1 <= y0) return 1;
            close_batch();
            if (!vkon) zfx_init();
            uint32_t zpage = 0;
            for (auto& [pg, r] : g_rt)
                if (&r == zr) zpage = pg;
            if (vkon) zfx_draw_vk(zpage, *zr, {x0, y0, x1, y1}, 0, ZfxParams{});
            else zfx_draw(zpage, *zr, {x0, y0, x1, y1}, 0, 0);
            restore();
            return 1;
        }
        // (B) a 16-bit (CT16) view of a 32-bit render target, textured with the 16-bit view (Z16) of its own Z buffer: 8-pixel strips
        // each writing one half (16 bits) of the pixels of its CT32 blocks from a half of the same pixels' Z
        const uint32_t tpsm = field(st.tex0, 20, 6), tbp = field(st.tex0, 0, 14), tbw = field(st.tex0, 14, 6);
        RenderTarget& r = own->second;
        if (fpsm != 0x02 || !tme || tpsm != 0x32 || r.zbp < 0 || tbp != static_cast<uint32_t>(r.zbp) * 32) return 0;
        if (prim_filter == 1) return 1;
        const uint32_t tfx = field(st.tex0, 35, 2);
        if (!fst || abe || date || ate || zwrite || (st.dthe & 1) != 0 || r.depth == 0 || r.depth_w != r.w || r.depth_h != r.h || r.zpsm != 1 ||
            tbw != fbw || static_cast<int>(fbw) * 64 != r.lw || tfx > 1) {
            unsupported("a 16-bit view of its Z buffer");
            return 1;
        }
        // the run of such strips (the same state and colour)
        size_t j = i;
        const Vertex& c = p0.v[1];
        auto same = [&](const Primitive& q) {
            return q.type == 6 && q.v.size() == 2 && !q.vu && q.st.frame == st.frame && q.st.tex0 == st.tex0 && q.st.prim == st.prim && q.st.alpha == st.alpha &&
                   q.st.test == st.test && q.st.zbuf == st.zbuf && q.st.texa == st.texa && q.st.scissor == st.scissor && q.st.dthe == st.dthe &&
                   q.v[1].r == c.r && q.v[1].g == c.g && q.v[1].b == c.b && q.v[1].a == c.a;
        };
        while (j < prim_end && same(prims[j])) ++j;
        // each strip's 8 x 8 half blocks: the CT32 block they are half of, which half, and the half of the same block the texture reads
        std::vector<float> boxes[2][2];
        std::vector<uint8_t> cover[2][2];
        const uint32_t bw_blocks = fbw * 8;
        const float sc_x0 = static_cast<float>(field(st.scissor, 0, 11)), sc_x1 = static_cast<float>(field(st.scissor, 16, 11) + 1);
        const float sc_y0 = static_cast<float>(field(st.scissor, 32, 11)), sc_y1 = static_cast<float>(field(st.scissor, 48, 11) + 1);
        uint32_t max_by = 0;
        for (size_t k = i; k < j; ++k) {
            const Primitive& q = prims[k];
            float x0, y0, x1, y1;
            box_of(q, x0, y0, x1, y1);
            const float u0 = std::floor(std::min(q.v[0].u, q.v[1].u)), v0 = std::floor(std::min(q.v[0].v, q.v[1].v));
            const bool whole = x0 == std::floor(x0) && y0 == std::floor(y0) && x1 == std::floor(x1) && y1 == std::floor(y1) &&
                               static_cast<int>(x0) % 8 == 0 && static_cast<int>(y0) % 8 == 0 && static_cast<int>(x1 - x0) % 8 == 0 &&
                               static_cast<int>(y1 - y0) % 8 == 0 && x1 > x0 && y1 > y0 && x0 >= sc_x0 && x1 <= sc_x1 && y0 >= sc_y0 && y1 <= sc_y1 &&
                               x0 >= 0 && y0 >= 0 && static_cast<int>(u0) % 8 == 0 && static_cast<int>(v0) % 8 == 0 && u0 >= 0 && v0 >= 0;
            if (!whole) {
                unsupported("a 16-bit view's strip not on whole blocks");
                return j - i;
            }
            const uint32_t du = static_cast<uint32_t>(u0) - static_cast<uint32_t>(x0) + 0x10000u, dv = static_cast<uint32_t>(v0) - static_cast<uint32_t>(y0) + 0x10000u;
            for (uint32_t y = static_cast<uint32_t>(y0); y < static_cast<uint32_t>(y1); y += 8)
                for (uint32_t x = static_cast<uint32_t>(x0); x < static_cast<uint32_t>(x1); x += 8) {
                    const uint32_t sx = x + du - 0x10000u, sy = y + dv - 0x10000u;
                    uint32_t bx, by, h, sbx, sby, sh;
                    ct16_half_block(x % 64, y % 64, bx, by, h);
                    ct16_half_block(sx % 64, sy % 64, sbx, sby, sh);
                    const uint32_t page = x / 64 + (y / 64) * fbw, spage = sx / 64 + (sy / 64) * fbw;
                    if (page != spage || bx != sbx || by != sby) {
                        unsupported("a 16-bit view reading another block");
                        return j - i;
                    }
                    const uint32_t X = (page % fbw) * 64 + bx * 8, Y = (page / fbw) * 32 + by * 8;
                    boxes[h][sh].insert(boxes[h][sh].end(), {static_cast<float>(X), static_cast<float>(Y), static_cast<float>(X + 8), static_cast<float>(Y + 8)});
                    std::vector<uint8_t>& cv = cover[h][sh];
                    const size_t idx = static_cast<size_t>(Y / 8) * bw_blocks + X / 8;
                    if (cv.size() <= idx) cv.resize(idx + 1, 0);
                    cv[idx] = 1;
                    max_by = std::max(max_by, Y / 8 + 1);
                }
        }
        close_batch();
        // FBMSK's 16-bit form: each channel's top five bits, the alpha's top bit
        const uint32_t m16 = ((fbmsk >> 3) & 0x1fu) | (((fbmsk >> 11) & 0x1fu) << 5) | (((fbmsk >> 19) & 0x1fu) << 10) | (((fbmsk >> 31) & 1u) << 15);
        ZfxParams zp;  // (M23: the uniforms below, for the Vulkan form)
        zp.tfx = static_cast<int>(tfx);
        zp.tcc = static_cast<int>(field(st.tex0, 34, 1));
        zp.ta0 = static_cast<int>(field(st.texa, 0, 8));
        zp.ta1 = static_cast<int>(field(st.texa, 32, 8));
        zp.aem = static_cast<int>(field(st.texa, 15, 1));
        zp.m16 = static_cast<int>(m16);
        zp.vc[0] = c.r;
        zp.vc[1] = c.g;
        zp.vc[2] = c.b;
        zp.vc[3] = c.a;
        if (!vkon) {
        zfx_init();
        glUseProgram(g_zfx.prog);
        glUniform1i(g_zfx.tfx, static_cast<GLint>(tfx));
        glUniform1i(g_zfx.tcc, static_cast<GLint>(field(st.tex0, 34, 1)));
        glUniform1i(g_zfx.ta0, static_cast<GLint>(field(st.texa, 0, 8)));
        glUniform1i(g_zfx.ta1, static_cast<GLint>(field(st.texa, 32, 8)));
        glUniform1i(g_zfx.aem, static_cast<GLint>(field(st.texa, 15, 1)));
        glUniform1i(g_zfx.m16, static_cast<GLint>(m16));
        glUniform4i(g_zfx.vc, c.r, c.g, c.b, c.a);
        }
        for (int h = 0; h < 2; ++h)
            for (int sh = 0; sh < 2; ++sh) {
                std::vector<float>& bx = boxes[h][sh];
                if (bx.empty()) continue;
                // the whole frame's width from row 0 down to the last block row, every block once: one quad (the target's whole width:
                // a widened frame-sized target too)
                const std::vector<uint8_t>& cv = cover[h][sh];
                bool full = bx.size() / 4 == static_cast<size_t>(max_by) * bw_blocks && cv.size() >= static_cast<size_t>(max_by) * bw_blocks;
                for (size_t q = 0; full && q < static_cast<size_t>(max_by) * bw_blocks; ++q) full = cv[q] != 0;
                if (full) bx = {0.0f, 0.0f, static_cast<float>(r.lw), static_cast<float>(max_by * 8)};
                if (vkon) {
                    zp.dst = h;
                    zp.src = sh;
                    zfx_draw_vk(fbp, r, bx, 1, zp);
                    continue;
                }
                glUseProgram(g_zfx.prog);
                glUniform1i(g_zfx.dst, h);
                glUniform1i(g_zfx.src, sh);
                zfx_draw(fbp, r, bx, 1, 0);
            }
        restore();
        return j - i;
    };
    // (M42, RAC3_PERF_READ_EARLY) the host's Z read waiting (the lens flare's, of the frame drawn here): served before primitive `at`
    // once no primitive from there on may change what it reads - the depth of the target holding its Z buffer, or which target that
    // is (rt_read_z: the last one drawn with that ZBUF). A primitive that may: a world place (its batches, its post pass), a host 3D
    // place or a batch, one Z-tested on that Z buffer (ZBUF's base, TEST.ZTE: its target's depth made, written, its use counted), one
    // drawing into that Z buffer's pages (the Z views, zfx_try), one into the page of a target holding that Z buffer (made again at
    // another size). Served only past such a primitive of this frame (none: the read is the frame before's as it was, served after the
    // frame as before); the batch open closed first, the state set again after it as after a world place
    const ZReadEarly* const zre = g_zre != nullptr && from == 0 && prim_end == prims.size() ? g_zre : nullptr;
    uint64_t zr_seen = 0, zr_done = 0;  // (the request scanned for: its serial, its last writer - -1 none -; the one served here)
    long zr_last = -1;
    auto zread_try = [&](size_t at) -> bool {
        const uint64_t live = zre->live();
        if (live == 0 || live == zr_done) return false;
        if (live != zr_seen) {
            zr_seen = live;
            zr_last = -1;
            const uint32_t zbp = zre->block();
            if (zbp == 0xffffffffu) {  // (the targets' sizes, rt_read's: a primitive that may make or remake a target - one into a page not
                                       // the screen's, a world place, a host 3D place, a batch)
                for (size_t k = from; k < prim_end; ++k) {
                    const Primitive& p = prims[k];
                    if (p.type != 11 && (p.type == 8 || p.type == 9 || p.type == 10 || static_cast<int>(field(p.st.frame, 0, 9)) != v.screen_fbp)) zr_last = static_cast<long>(k);
                }
            } else {
                // (the pages of targets that hold that Z buffer now or may in this frame: their GS size, or {-1,-1} if not yet built / stale)
                auto rt_sz = [](const RenderTarget& r) -> std::pair<int, int> {
                    return r.fbo != 0 && !rt_stale(r, r.lw, r.lh) ? std::pair<int, int>{r.lw, r.lh} : std::pair<int, int>{-1, -1};
                };
                std::unordered_map<uint32_t, std::pair<int, int>> pg_sz;
                for (const auto& [pg, r] : g_rt)
                    if (r.zbp == static_cast<int>(zbp)) pg_sz[pg] = rt_sz(r);
                for (size_t k = from; k < prim_end; ++k) {
                    const Primitive& p = prims[k];
                    if (p.type != 11 && field(p.st.zbuf, 0, 9) == zbp && field(p.st.test, 16, 1) != 0) {
                        const uint32_t fb = field(p.st.frame, 0, 9);
                        if (pg_sz.find(fb) == pg_sz.end()) {
                            const auto it = g_rt.find(fb);
                            pg_sz[fb] = it != g_rt.end() ? rt_sz(it->second) : std::pair<int, int>{-1, -1};
                        }
                    }
                }
                for (size_t k = from; k < prim_end; ++k) {
                    const Primitive& p = prims[k];
                    if (p.type == 11) continue;
                    bool w = false;
                    if (p.type == 8 || p.type == 9 || p.type == 10 || p.type == 7) {
                        w = true;
                    } else if (p.type < 7) {
                        const uint32_t fb = field(p.st.frame, 0, 9);
                        const bool zte = field(p.st.test, 16, 1) != 0;
                        if ((field(p.st.zbuf, 0, 9) == zbp && zte) || fb == zbp) {
                            w = true;
                        } else if (const auto it = pg_sz.find(fb); it != pg_sz.end()) {
                            // (a 2D primitive into a target holding zbp with ZTE==0 cannot alter depth or zuse unless it resizes/recreates the target)
                            const int rw = std::max(64, static_cast<int>(field(p.st.frame, 16, 6)) * 64), rh = std::max(rw, 512);
                            if (zte || it->second.first != rw || it->second.second != rh) {
                                w = true;
                                it->second = {rw, rh};
                            }
                        }
                    }
                    if (w) zr_last = static_cast<long>(k);
                }
            }
        }
        if (zr_last < 0 || static_cast<long>(at) <= zr_last) return false;
        close_batch();
        zre->serve(live);
        zr_done = live;  // (served, or held by the check: not again)
        cur_rt = -2;
        dirty = true;
        screen_bound = false;
        last_tex_valid = false;
        host_run_fbp = -1;
        if (!vkon) {
            glUseProgram(g_prog);
            cur_prog = g_prog;
            glBindVertexArray(g_vao);
            glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
            glActiveTexture(GL_TEXTURE0);
        }
        return true;
    };
    if (flake_on()) {  // (M44, testing: the frame's last place)
        g_flake.last = -1;
        for (size_t i = from; i < prim_end; ++i)
            if (prims[i].type == 10) g_flake.last = static_cast<long>(i);
    }
    // (M45, RAC3_PERF_REPLICA_PREP) a prepared primitive's second part: the loop's own steps that read or change the drawing's state, in
    // its order (the render target's, the textures', the key against the last, the draw), from the record and the chunk's key and vertices
    constexpr uint32_t kNoSid = 0xffffffffu;
    uint32_t cur_sid = kNoSid;  // the chunk's key `cur` was made from (its textures' members aside); kNoSid: the loop's own
    size_t prep_ch = SIZE_MAX;
    uint64_t prep_n[3] = {0, 0, 0};  // (the frame's records by kind)
    uint64_t prep_keys = 0;          // (keys set from a record)
    uint64_t prep_rtn = 0, prep_mip = 0;  // (records into a render target; with mip levels)
    // (the target the last record found made at its size: the same target and size again finds it so - nothing but a record of another
    // size for it remakes it, and the loop's own path forgets it - without the map's lookups)
    RenderTarget* rt_c = nullptr;
    uint32_t rt_c_fbp = 0;
    int rt_c_w = 0, rt_c_h = 0;
    auto prep_rt = [&](const PrepRec& R) {
        const uint32_t fbp = R.fbp;
        if (rt_c == nullptr || fbp != rt_c_fbp || R.rw != rt_c_w || R.rh != rt_c_h) {
            const auto it = g_rt.find(fbp);
            if (it == g_rt.end() || rt_stale(it->second, R.rw, R.rh)) {
                close_batch();
                cur_rt = -2;
                dirty = true;
            }
            rt_c = &render_target(fbp, R.rw, R.rh);
            rt_c_fbp = fbp, rt_c_w = R.rw, rt_c_h = R.rh;
        }
        if (R.rt_z != 0) {
            RenderTarget& r = *rt_c;
            r.zbp = static_cast<int>(R.zbp);
            r.zpsm = R.zpsm;
            r.zuse = ++g_zuse;
            if (r.depth == 0 || r.depth_w != r.w || r.depth_h != r.h) {
                close_batch();
                render_target_depth(r);
                cur_rt = -2;
                dirty = true;
            }
        }
    };
    auto prep_tex = [&](const PrepRec& R, const Primitive& p, uint64_t& ktex, uint64_t* kmip) {
        if (last_tex_valid && R.img == last_tex_img && R.tex0 == last_tex0 && R.texa == last_texa) {
            ktex = last_tex_id;
        } else {
            if (texture_stale(gs, R.tex0, R.texa, R.img)) {
                ++g_stat_stale;
                close_batch();
                dirty = true;
            }
            ktex = texture_for(gs, R.tex0, R.texa, R.img);
            if (vkon) ktex = reinterpret_cast<std::uint64_t>(&tex_entry(R.tex0 & 0x1fffffffffffffffull, R.texa).img);
            last_tex_valid = true;
            last_tex_img = R.img;
            last_tex0 = R.tex0;
            last_texa = R.texa;
            last_tex_id = ktex;
        }
        for (int m = 0; m < R.mip_n; ++m) {
            if (texture_stale(gs, p.mip_tex0[m], R.texa, p.mip_tex[m].get())) {
                close_batch();
                dirty = true;
            }
            kmip[m] = texture_for(gs, p.mip_tex0[m], R.texa, p.mip_tex[m].get());
            if (vkon) kmip[m] = reinterpret_cast<std::uint64_t>(&tex_entry(p.mip_tex0[m] & 0x1fffffffffffffffull, R.texa).img);
            last_tex_valid = false;
        }
    };
    // the loop's state change for a key `k` of a record (not alone: no DATE, no screen copy, no target sampled)
    auto prep_apply = [&](const Key& k, const PrepRec& R) {
        close_batch();
        const bool to_rt = (R.flags & kPrepRt) != 0;
        const uint32_t fbp = R.fbp;
        const int want = to_rt ? static_cast<int>(fbp) : -1;
        auto chg = [&](auto m) { return dirty || k.*m != applied.*m; };
        if (want != cur_rt) {
            if (to_rt) {
                const RenderTarget& r = g_rt[fbp];
                if (vkon) {
                    vk_bind(static_cast<int>(fbp));
                    vk::set_viewport(0, 0, r.w, r.h);
                } else {
                    glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
                    glViewport(0, 0, r.w, r.h);
                }
                cur_fbw = static_cast<float>(r.lw);
                cur_fbh = static_cast<float>(r.lh);
                cur_rtflag = 1;
            } else {
                if (vkon) {
                    vk_bind(-1);
                    vk::set_viewport(v.x, v.y, v.w, v.h);
                } else {
                    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(screen_fbo));
                    glViewport(v.x, v.y, v.w, v.h);
                }
                cur_fbw = FB_W;
                cur_fbh = FB_H;
                cur_rtflag = 0;
            }
            cur_rt = want;
        }
        if (vkon) {
            vk::set_scissor(true, k.sc[0], k.sc[1], k.sc[2], k.sc[3]);
        } else {
            if (chg(&Key::fbmsk)) glColorMask((k.fbmsk & 0xffu) != 0xffu, (k.fbmsk & 0xff00u) != 0xff00u, (k.fbmsk & 0xff0000u) != 0xff0000u, (k.fbmsk & 0xff000000u) != 0xff000000u);
            if (k.tme != 0) {
                if (chg(&Key::tex) || chg(&Key::lin) || chg(&Key::wrap_s) || chg(&Key::wrap_t)) {
                    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(k.tex));
                    const bool lin = k.lin != 0;
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, lin ? GL_LINEAR : GL_NEAREST);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lin ? GL_LINEAR : GL_NEAREST);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, k.wrap_s ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, k.wrap_t ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                }
                if (k.mip_n > 0 && (chg(&Key::mip_n) || chg(&Key::lin_min) || chg(&Key::wrap_s) || chg(&Key::wrap_t) || dirty || k.mip_id[0] != applied.mip_id[0] || k.mip_id[1] != applied.mip_id[1] || k.mip_id[2] != applied.mip_id[2])) {
                    const bool lin_min = k.lin_min != 0;
                    for (int m = 0; m < k.mip_n; ++m) {
                        glActiveTexture(GL_TEXTURE2 + m);
                        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(k.mip_id[m]));
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, lin_min ? GL_LINEAR : GL_NEAREST);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lin_min ? GL_LINEAR : GL_NEAREST);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, k.wrap_s ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, k.wrap_t ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                    }
                    glActiveTexture(GL_TEXTURE0);
                }
            }
            if (chg(&Key::blend) || chg(&Key::count) || chg(&Key::alpha) || chg(&Key::to_rt)) {
                DrawState bs{};  // (blend_state reads PRIM's ABE and ALPHA: the key's)
                bs.prim = k.blend ? (1ull << 6) : 0;
                bs.alpha = k.alpha;
                blend_state(bs, to_rt);
            }
            if (chg(&Key::ztest) || chg(&Key::ztst) || chg(&Key::zwrite)) {
                if (k.ztest) {
                    glEnable(GL_DEPTH_TEST);
                    glDepthFunc(k.ztst == 0 ? GL_NEVER : k.ztst == 1 ? GL_ALWAYS : k.ztst == 2 ? GL_LEQUAL : GL_LESS);
                    glDepthMask(k.zwrite ? GL_TRUE : GL_FALSE);
                } else {
                    glDisable(GL_DEPTH_TEST);
                    glDepthMask(GL_FALSE);
                }
            }
            if (dirty || std::memcmp(k.sc, applied.sc, sizeof k.sc) != 0) glScissor(k.sc[0], k.sc[1], k.sc[2], k.sc[3]);
            batch_mode = k.lines ? GL_LINES : GL_TRIANGLES;
        }
        cur = k;
        applied = k;
        dirty = false;
        have = true;
    };
    // (=2, testing) what the loop's own path did with the primitive `chk_pi`, compared with its record at the next one
    struct PrepChk {
        bool hrf = false, rt = false, tex = false, drawn = false, zfxn = false;
        uint32_t fbp = 0, zbp = 0, zpsm = 0;
        int rw = 0, rh = 0, rt_z = 0;
        const TexImage* img = nullptr;
        uint64_t tex0 = 0, texa = 0;
        int mip_n = 0;
        Key k;
        std::vector<V> v;
    } chk;
    const bool chk_on = P != nullptr && prep_mode == 2;
    size_t chk_pi = SIZE_MAX;
    auto prep_check = [&] {
        if (chk_pi == SIZE_MAX) return;
        const PrepRec& R = P->recs[chk_pi];
        ++prep_n[R.kind];
        if (R.kind == 0) return;
        ++g_prep_chk[2];
        if (chk.zfxn) {  // (drawn as a Z buffer's view: the record must have sent it there first)
            if ((R.flags & kPrepZfx) == 0 && g_prep_chk[3]++ < 12) std::fprintf(stderr, "[replica-prep] primitive %zu: a Z view without the record's flag\n", chk_pi);
            chk_pi = SIZE_MAX;
            return;
        }
        bool ok = chk.hrf == ((R.flags & kPrepHrf) != 0) && chk.rt == ((R.flags & kPrepRt) != 0) && chk.tex == ((R.flags & kPrepTex) != 0) &&
                  chk.drawn == (R.kind == 2);
        if (ok && chk.rt) ok = chk.fbp == R.fbp && chk.rw == R.rw && chk.rh == R.rh && chk.rt_z == R.rt_z && (R.rt_z == 0 || (chk.zbp == R.zbp && chk.zpsm == R.zpsm));
        if (ok && chk.tex) ok = chk.img == R.img && chk.tex0 == R.tex0 && chk.texa == R.texa && chk.mip_n == R.mip_n;
        if (ok && chk.drawn) {
            Key a = chk.k;
            a.tex = 0;
            a.mip_id[0] = a.mip_id[1] = a.mip_id[2] = 0;
            const PrepChunk& C = P->chunks[R.sid >> 16];
            const Key& b = C.keys[R.sid & 0xffff];
            ok = a == b && std::memcmp(&a.sx, &b.sx, sizeof a.sx) == 0 && std::memcmp(&a.mip_k, &b.mip_k, sizeof a.mip_k) == 0 &&
                 std::memcmp(&a.mip_l, &b.mip_l, sizeof a.mip_l) == 0 && chk.v.size() == R.nv &&
                 std::memcmp(chk.v.data(), C.verts.data() + R.voff, R.nv * sizeof(V)) == 0;
        }
        if (!ok) {
            if (g_prep_chk[3]++ < 12)
                std::fprintf(stderr, "[replica-prep] primitive %zu (type %d) differs: kind %d flags %x, the loop's hrf %d rt %d tex %d drawn %d (%zu vertices, the record's %d)\n",
                             chk_pi, prims[chk_pi].type, R.kind, R.flags, chk.hrf ? 1 : 0, chk.rt ? 1 : 0, chk.tex ? 1 : 0, chk.drawn ? 1 : 0, chk.v.size(), R.nv);
        }
        chk_pi = SIZE_MAX;
    };
    // (perf_shadow_mark) the first fill's primitives in this list, and the box of what the replica drew into its target since (its pixels)
    struct ShadowMark {
        struct Strip {
            float x0, y0, x1, y1, sx;
            int sc[4];
        };
        bool on = false;
        uint32_t fbp = 0;
        uint64_t gen = 0;
        int w = 0, h = 0;
        float lw = 1.0f, lh = 1.0f;
        std::vector<Strip> strips;
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    } mark;
    auto mark_off = [&] {
        if (mark.on) ++g_shadow_mark_st[3];
        mark.on = false;
    };
    auto mark_drawn = [&](const V* q, size_t n, float sx, const int* sc) {  // (vertices drawn into the target: their box, two pixels more each side)
        float bx0 = 1e30f, bx1 = -1e30f, by0 = 1e30f, by1 = -1e30f;
        bool ok = true;
        for (size_t i = 0; i < n; ++i) {
            const float tx = ((q[i].x / mark.lw * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(mark.w), ty = q[i].y / mark.lh * static_cast<float>(mark.h);
            ok = ok && std::abs(tx) < 1e8f && std::abs(ty) < 1e8f;
            bx0 = std::min(bx0, tx), bx1 = std::max(bx1, tx), by0 = std::min(by0, ty), by1 = std::max(by1, ty);
        }
        if (!ok) {
            mark_off();
            return;
        }
        const int x0 = std::max(static_cast<int>(std::floor(bx0)) - 2, std::max(sc[0], 0)), x1 = std::min(static_cast<int>(std::ceil(bx1)) + 2, std::min(sc[0] + sc[2], mark.w));
        const int y0 = std::max(static_cast<int>(std::floor(by0)) - 2, std::max(sc[1], 0)), y1 = std::min(static_cast<int>(std::ceil(by1)) + 2, std::min(sc[1] + sc[3], mark.h));
        if (x1 <= x0 || y1 <= y0) return;
        if (mark.x1 <= mark.x0) mark.x0 = x0, mark.y0 = y0, mark.x1 = x1, mark.y1 = y1;
        else mark.x0 = std::min(mark.x0, x0), mark.y0 = std::min(mark.y0, y0), mark.x1 = std::max(mark.x1, x1), mark.y1 = std::max(mark.y1, y1);
    };
    size_t swap_end = 0;  // (perf_fb_swap: a run whose target holds nothing until it is drawn goes to its end in one batch)
    for (size_t pi = from; pi < prim_end; ++pi) {
        if (zre != nullptr && pi >= swap_end && zread_try(pi)) {
            rt_c = nullptr;
            cur_sid = kNoSid;
        }
        if (P != nullptr) {  // (M45)
            const size_t ch = pi / kPrepChunk;
            if (ch != prep_ch) {
                prep_wait(*P, pgen, ch);
                prep_ch = ch;
            }
            if (chk_on) {
                prep_check();
                chk = PrepChk{};
                chk_pi = pi;
            } else if (const PrepRec& R = P->recs[pi]; R.kind == 0) {
                ++prep_n[0];
                rt_c = nullptr;  // (the loop's own path may make targets: forgotten)
            } else {
                if ((R.flags & kPrepZfx) != 0) {  // (a view of a target's Z buffer: drawn so, as the loop's own path)
                    rt_c = nullptr;
                    if (const size_t n = zfx_try(pi); n != 0) {
                        mark_off();
                        pi += n - 1;
                        continue;
                    }
                }
                ++prep_n[R.kind];
                prep_rtn += (R.flags & kPrepRt) != 0 ? 1 : 0;
                prep_mip += R.mip_n > 0 ? 1 : 0;
                if ((R.flags & kPrepHrf) != 0) host_run_fbp = -1;
                if ((R.flags & kPrepRt) != 0) prep_rt(R);
                uint64_t ktex = 0, kmip[3] = {0, 0, 0};
                if ((R.flags & kPrepTex) != 0) prep_tex(R, prims[pi], ktex, kmip);
                if (R.kind != 2) continue;
                if (!(have && R.sid == cur_sid && ktex == cur.tex && kmip[0] == cur.mip_id[0] && kmip[1] == cur.mip_id[1] && kmip[2] == cur.mip_id[2])) {
                    Key k = P->chunks[R.sid >> 16].keys[R.sid & 0xffff];
                    k.tex = ktex;
                    k.mip_id[0] = kmip[0], k.mip_id[1] = kmip[1], k.mip_id[2] = kmip[2];
                    if (!have || !(k == cur)) {
                        prep_apply(k, R);
                        ++prep_keys;
                    }
                    cur_sid = R.sid;
                }
                const V* q = P->chunks[R.sid >> 16].verts.data() + R.voff;
                if (mark.on && cur.to_rt && R.fbp == mark.fbp && (cur.fbmsk >> 24) != 0xffu) mark_drawn(q, R.nv, cur.sx, cur.sc);
                if (const size_t a = pi + 8; a < prims.size() && a / kPrepChunk == ch) {  // (a later record's vertices read in early)
                    const PrepRec& Ra = P->recs[a];
                    if (Ra.kind == 2) {
                        const char* qa = reinterpret_cast<const char*>(P->chunks[ch].verts.data() + Ra.voff);
                        __builtin_prefetch(qa);
                        __builtin_prefetch(qa + 64);
                        __builtin_prefetch(qa + 128);
                    }
                }
                if (!items.empty() && !items.back().host) items.back().count += R.nv;
                else {
                    Item it;
                    it.first = batch.size();
                    it.count = R.nv;
                    items.push_back(it);
                }
                batch.insert(batch.end(), q, q + R.nv);
                continue;
            }
        }
        if (s_fast) {  // (M28c) the primitives ahead and their vertices read in early: some 20,000 a frame on levels 2, 4, 14, 17
            if (pi + 8 < prim_end) {
                const char* q = reinterpret_cast<const char*>(&prims[pi + 8]);
                for (size_t o = 0; o < sizeof(Primitive); o += 64) __builtin_prefetch(q + o);
            }
            if (pi + 4 < prim_end && !prims[pi + 4].v.empty()) __builtin_prefetch(prims[pi + 4].v.data());
        }
        if (!s_skip.empty() && std::find(s_skip.begin(), s_skip.end(), pi) != s_skip.end()) continue;
        const Primitive& pr = prims[pi];
        if (pr.type == 11) continue;  // (the sections' marker: nothing to draw)
        if ((v.twins == 1 && pr.twin == 2) || (v.twins == 2 && pr.twin == 1) || (v.twins == 4 && pr.twin != 2) || (v.twins == 5 && pr.twin != 1)) continue;  // (the dual check's other picture)
        if (pr.fx && fx_external) continue;  // (the MRP's)
        if (const size_t n = zfx_try(pi); n != 0) {  // (a view of a render target's Z buffer: drawn on its depth buffer)
            if (chk_on) chk.zfxn = true;
            mark_off();
            pi += n - 1;
            continue;
        }
        if (pr.type >= 7) mark_off();  // (not the replica's own drawing)
        if (pr.type == 7 && static_cast<int>(field(pr.st.frame, 0, 9)) != v.screen_fbp) {  // into a render target (Gs::set_picture_area)
            const auto rt = g_rt.find(field(pr.st.frame, 0, 9));
            if (prim_filter == 1 || pr.tex == nullptr || rt == g_rt.end() || rt->second.fbo == 0) continue;
            close_batch();
            if (vkon) {  // (M23: into its colour image, as the GL's texture)
                RenderTarget& rr = rt->second;
                if (rr.w == rr.lw && rr.h == rr.lh) {
                    vk::upload_image_2d(rr.vc, pr.tex->px.data(), pr.tex->px.size() * 4, 0, 0, std::min(pr.tex->w, rr.w), std::min(pr.tex->h, rr.h), pr.tex->w);
                } else {
                    const int lw = std::min(pr.tex->w, rr.lw), lh = std::min(pr.tex->h, rr.lh);
                    const int pw = static_cast<int>(std::lround(static_cast<float>(lw) * rr.kx)), ph = static_cast<int>(std::lround(static_cast<float>(lh) * rr.ky));
                    std::vector<uint32_t> up(static_cast<size_t>(pw) * static_cast<size_t>(ph));
                    scaled_picture(*pr.tex, lw, lh, rr.kx, rr.ky, pw, ph, up.data());
                    vk::upload_image_2d(rr.vc, up.data(), up.size() * 4, 0, 0, std::min(pw, rr.w), std::min(ph, rr.h), pw);
                }
                dirty = true;
                continue;
            }
            glBindTexture(GL_TEXTURE_2D, rt->second.tex);  // (the target's rows from its row 0, as the memory's)
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            const RenderTarget& rr = rt->second;
            if (rr.w == rr.lw && rr.h == rr.lh) {
                glPixelStorei(GL_UNPACK_ROW_LENGTH, pr.tex->w);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, std::min(pr.tex->w, rt->second.w), std::min(pr.tex->h, rt->second.h), GL_RGBA,
                                GL_UNSIGNED_BYTE, pr.tex->px.data());
                glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            } else {  // (a scaled target: the picture's GS pixels each over its pixels)
                const int lw = std::min(pr.tex->w, rr.lw), lh = std::min(pr.tex->h, rr.lh);
                const int pw = static_cast<int>(std::lround(static_cast<float>(lw) * rr.kx)), ph = static_cast<int>(std::lround(static_cast<float>(lh) * rr.ky));
                std::vector<uint32_t> up(static_cast<size_t>(pw) * static_cast<size_t>(ph));
                scaled_picture(*pr.tex, lw, lh, rr.kx, rr.ky, pw, ph, up.data());
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, std::min(pw, rr.w), std::min(ph, rr.h), GL_RGBA, GL_UNSIGNED_BYTE, up.data());
            }
            dirty = true;
            continue;
        }
        if (pr.type == 7) {  // the frame's picture put back: drawn by the host, the GL state set again after it
            if (prim_filter == 1 || v.screen_picture == nullptr || pr.tex == nullptr) continue;
            close_batch();
            if (vkon) {  // (M23: onto the frame's own target, the scissor off)
                vk_bind(-1);
                vk::set_scissor(false);
                v.screen_picture(*pr.tex, v);
                cur_rt = -2;
                dirty = true;
                continue;
            }
            glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(screen_fbo));
            glDisable(GL_SCISSOR_TEST);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            v.screen_picture(*pr.tex, v);
            glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(screen_fbo));
            glEnable(GL_SCISSOR_TEST);
            glUseProgram(g_prog);
            cur_prog = g_prog;
            cur_rt = -2;
            dirty = true;
            continue;
        }
        if (pr.type == 10) {  // the world renderer's place (gs_emu.h WorldMark): drawn by the host, the GL state set again after it
            if (v.world_3d == nullptr || prim_filter == 1) continue;
            close_batch();
            HostDrawCtx hc;
            hc.v = v;
            hc.fb_w = FB_W;
            hc.fb_h = FB_H;
            hc.screen_fbo = screen_fbo;
            hc.sampled = &sampled;
            hc.depth = depth;
            gpu_split();  // (M36: the frame's drawing so far to the GPU; the place binds what it draws with, the replica after it)
            v.world_3d(pr, hc);
            if (vkon) {  // (M23: the drawer bound what it drew into through host_bind: set again from the next key)
                cur_rt = -2;
                dirty = true;
                screen_bound = false;
                last_tex_valid = false;
                host_run_fbp = -1;
                continue;
            }
            if (flake_on() && static_cast<long>(pi) == g_flake.last) {  // (M44, testing: the last place's target as it left it)
                flake_snap_place(screen_fbo, win_w, win_h);
                g_flake.mark = static_cast<long>(pi);
            }
            glUseProgram(g_prog);
            cur_prog = g_prog;
            glBindVertexArray(g_vao);
            glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
            for (GLuint u = 0; u < 8; ++u) glBindSampler(u, 0);
            glActiveTexture(GL_TEXTURE0);
            glEnable(GL_SCISSOR_TEST);
            glDepthMask(GL_TRUE);
            cur_rt = -2;
            dirty = true;
            screen_bound = false;
            last_tex_valid = false;
            host_run_fbp = -1;
            continue;
        }
        if (pr.type == 8) {  // the host's 3D here (the MRP's mobys drawn into a render target: the menus' item models)
            const uint32_t tfbp = field(pr.st.frame, 0, 9);
            if (vkon || v.host_3d == nullptr || static_cast<int>(tfbp) == v.screen_fbp || sampled.count(tfbp * 32) == 0) {
                host_run_fbp = -1;
                continue;
            }
            close_batch();
            const int rw = std::max(64, static_cast<int>(field(pr.st.frame, 16, 6)) * 64), rh = std::max(rw, 512);
            RenderTarget& r = render_target(tfbp, rw, rh);
            render_target_depth(r);
            glViewport(0, 0, r.w, r.h);
            glDisable(GL_SCISSOR_TEST);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            const bool first = host_run_fbp != static_cast<int>(tfbp);
            if (first) {
                glDepthMask(GL_TRUE);
                glClearDepth(1.0);
                glClear(GL_DEPTH_BUFFER_BIT);
            }
            v.host_3d(pr, r.lw, r.lh, first);
            host_run_fbp = static_cast<int>(tfbp);
            glUseProgram(g_prog);
            cur_prog = g_prog;
            glBindVertexArray(g_vao);
            glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
            glActiveTexture(GL_TEXTURE0);
            glBindSampler(0, 0);
            glDisable(GL_DEPTH_TEST);
            glDepthMask(GL_TRUE);
            glEnable(GL_SCISSOR_TEST);
            cur_rt = -2;
            dirty = true;
            screen_bound = false;
            last_tex_valid = false;
            continue;
        }
        host_run_fbp = -1;
        if (chk_on) chk.hrf = true;
        // a batch (type 9): its segments in order, each with its group's drawing state as the replica's triangles of that
        // state would be drawn, by the drawer of its kind
        const HostBatch* hb = nullptr;
        const BatchDrawer* drawer = nullptr;
        size_t nseg = 1;
        if (pr.type == 9 && vkon) {  // (M23: the batch MRP's drawers are OpenGL's)
            ++g_vk_skipped_batches;
            continue;
        }
        if (pr.type == 9) {
            hb = pr.batch.get();
            const auto it = hb != nullptr ? g_drawers.find(hb->kind) : g_drawers.end();
            if (it == g_drawers.end() || it->second.draw == nullptr) continue;
            drawer = &it->second;
            nseg = hb->segs.size();
            fakes.assign(hb->groups.size(), Primitive{});
            fake_made.assign(hb->groups.size(), 0);
        }
        for (size_t si = 0; si < nseg; ++si) {
            const Primitive* pp = &pr;
            if (hb != nullptr) {
                const uint32_t gi = hb->segs[si].group;
                if (gi >= hb->groups.size()) continue;
                if (fake_made[gi] == 0) {
                    const HostBatch::Group& g = hb->groups[gi];
                    Primitive& f = fakes[gi];
                    f.type = 9;
                    f.st = g.st;
                    f.tex = g.tex;
                    f.mip_lo = 0;
                    f.mip_n = g.mip_n;
                    for (int m = 0; m < 3; ++m) {
                        f.mip_tex0[m] = g.mip_tex0[m];
                        f.mip_tex[m] = g.mip_tex[m];
                    }
                    f.vu = true;
                    f.moby = pr.moby;
                    f.wide = pr.wide;
                    f.sub = pr.sub;
                    f.vu_start = pr.vu_start;
                    f.fx = pr.fx;
                    f.fx_id = pr.fx_id;
                    fake_made[gi] = 1;
                }
                pp = &fakes[gi];
            }
            const Primitive& p = *pp;
            if (prim_filter == 1 && !p.moby) continue;
            if (prim_filter == 2 && p.moby) continue;
            const DrawState& st = p.st;
            bool tme = field(st.prim, 4, 1) != 0;
            const bool fst = field(st.prim, 8, 1) != 0;
            // the Z test (TEST ZTE / ZTST, ZBUF ZMSK) on the host's depth
            const uint32_t ztst = field(st.test, 17, 2);
            const uint32_t fbp = field(st.frame, 0, 9);
            if (v.skip_fbp >= 0 && static_cast<int>(fbp) == v.skip_fbp) continue;
            // (the frame's own page is the screen even when it is sampled: the drop shadows' alpha)
            // also a page at or above Viewport::rt_min_fbp that this frame does not sample: the GS draws there, unseen (a menu
            // widget's texture whose draw shows nothing, e.g. the item panel of an item not owned: its clearing sprites went to the screen,
            // a dark box at its top left)
            // also a 16-bit page while the display is 24 / 32 bits, or a page of another width than the display's: level 1's cutscenes
            // draw the frame at half size into a CT16 page that a later frame samples (the dropship's flight after the Rangers' scene:
            // FRAME 0x2040197, nothing sampling it in that frame), and the level's end draws the President on a 256-pixel-wide page
            // (FRAME 0x401df) that the next frames' screen in the scene samples; taken for the screen, each showed over the frame's
            // top left
            auto psm16 = [](uint32_t psm) { return psm == 0x02 || psm == 0x0a; };
            const bool to_rt = static_cast<int>(fbp) != v.screen_fbp &&
                               (is_sampled(fbp * 32) || (v.rt_min_fbp >= 0 && static_cast<int>(fbp) >= v.rt_min_fbp) ||
                                (v.screen_psm >= 0 && psm16(field(st.frame, 24, 6)) && !psm16(static_cast<uint32_t>(v.screen_psm))) ||
                                (v.screen_fbw > 0 && static_cast<int>(field(st.frame, 16, 6)) != v.screen_fbw));
            static const bool s_mark = perf_shadow_mark() != 0 && perf_date_local_read() == 0 &&
                                       (std::getenv("RAC3_GS_RT_DATE") == nullptr || std::atoi(std::getenv("RAC3_GS_RT_DATE")) != 0);
            const bool marks = vkon && s_mark && to_rt && hb == nullptr && field(st.frame, 24, 6) == 0 && alpha_mark(p);
            const int count = marks ? 3 : to_rt ? alpha_count(p) : 0;
            if (count != 0) tme = false;
            const bool scr_tex = tme && !to_rt && v.screen_fbp >= 0 && field(st.tex0, 0, 14) == static_cast<uint32_t>(v.screen_fbp) * 32 && field(st.tex0, 20, 6) == 0;
            // (M33c) the destination alpha test in a render target too (a 32-bit one: its alpha is the GS's raw byte, bit 7 = 0x80 and
            // above): the frame-sized target's drop shadows mark the frame's alpha (DATE, DATM 0: bit 7 set where clear), draw the
            // shadows into the alpha alone (FBMSK 0xffffff), then darken by FIX 0x20 the pixels whose bit 7 is clear (DATE, DATM 0). The
            // test was left out in a target, so the darkening covered the whole frame: the 3D 0.75 of the GS's (level 2: PCSX2's
            // picture 1.30 x ours). RAC3_GS_RT_DATE=0: as before (testing)
            static const bool s_rt_date = std::getenv("RAC3_GS_RT_DATE") == nullptr || std::atoi(std::getenv("RAC3_GS_RT_DATE")) != 0;
            const bool date_rt = s_rt_date && to_rt && !marks && field(st.test, 14, 1) != 0 && field(st.frame, 24, 6) == 0;
            const bool date = (!to_rt && field(st.test, 14, 1) != 0) || date_rt;
            // a render target's Z test (ALWAYS too: the clear of its Z) on its own depth buffer: window depth = 1 - Z / 2^bits of ZBUF's
            // format (Z32 / Z24 / Z16), the GS's GEQUAL / GREATER as LEQUAL / LESS (the menus' item models drawn into their panels' textures)
            const bool rt_z = to_rt && field(st.test, 16, 1) != 0;
            const double rt_zs = field(st.zbuf, 24, 4) == 0 ? 1.0 / 4294967296.0 : field(st.zbuf, 24, 4) == 1 ? 1.0 / 16777216.0 : 1.0 / 65536.0;
            const bool ztest = rt_z || (depth != nullptr && !to_rt && field(st.test, 16, 1) != 0 && ztst != 1);
            const float tw = static_cast<float>(1 << std::min(10u, field(st.tex0, 26, 4))), th = static_cast<float>(1 << std::min(10u, field(st.tex0, 30, 4)));
            // (M28b) the targets' map looked up only for a primitive that may sample one (a page's base, a page this frame samples):
            // `src_rt` is read only where `from_rt` holds; the same answer without a map lookup a textured primitive
            const bool may_rt = tme && !scr_tex && field(st.tex0, 0, 14) % 32 == 0 && is_sampled(field(st.tex0, 0, 14));
            const auto src_rt = may_rt ? g_rt.find(field(st.tex0, 0, 14) / 32) : g_rt.end();
            const bool from_rt = may_rt && src_rt != g_rt.end();
            // sampling the target it draws into: GL leaves the result undefined (a texel the draw itself wrote may or may not be
            // seen, as the GPU's caches go: it changed with the draws before it). The GS reads its memory as it is; here a run of
            // such primitives reads a copy of the target made when the run begins (rt_read_copy, below), the same each time
            const bool feedback = from_rt && to_rt && field(st.tex0, 0, 14) / 32 == fbp;
            // texel units of the sampled texture: a render target is larger than the TEX0 size
            const float sw = from_rt ? static_cast<float>(src_rt->second.lw) : tw, sh = from_rt ? static_cast<float>(src_rt->second.lh) : th;
            auto mk = [&](const Vertex& v) {
                V o{v.x, v.y, v.r / 255.0f, v.g / 255.0f, v.b / 255.0f, v.a / 255.0f, 0, 0, 1, 0.5f, static_cast<float>(v.fog)};
                if (rt_z) o.d = static_cast<float>(std::clamp(1.0 - rt_zs * static_cast<double>(v.z), 0.0, 1.0));
                else if (ztest) o.d = static_cast<float>(std::clamp(depth->a + depth->b * static_cast<double>(v.z), 0.0, 1.0));
                if (fst) { o.s = v.u / sw; o.t = v.v / sh; o.q = 1.0f; }
                else { o.s = v.s * tw / sw; o.t = v.t * th / sh; o.q = v.q != 0.0f ? v.q : 1.0f; }
                return o;
            };
            const int want = to_rt ? static_cast<int>(fbp) : -1;
            int rw = 0, rh = 0;
            if (to_rt) {
                rw = std::max(64, static_cast<int>(field(st.frame, 16, 6)) * 64);
                rh = std::max(rw, 512);
                if (chk_on) {
                    chk.rt = true, chk.fbp = fbp, chk.rw = rw, chk.rh = rh, chk.rt_z = rt_z ? 1 : 0;
                    chk.zbp = field(st.zbuf, 0, 9), chk.zpsm = field(st.zbuf, 24, 4);
                }
                const auto it = g_rt.find(fbp);
                if (it == g_rt.end() || rt_stale(it->second, rw, rh)) {
                    close_batch();  // (re)creating the target: it binds and clears it
                    cur_rt = -2;
                    dirty = true;
                }
                render_target(fbp, rw, rh);
                if (rt_z) {  // its depth buffer
                    RenderTarget& r = g_rt[fbp];
                    r.zbp = static_cast<int>(field(st.zbuf, 0, 9));
                    r.zpsm = field(st.zbuf, 24, 4);
                    r.zuse = ++g_zuse;
                    if (r.depth == 0 || r.depth_w != r.w || r.depth_h != r.h) {
                        close_batch();
                        render_target_depth(r);
                        cur_rt = -2;
                        dirty = true;
                    }
                }
            }
            // widescreen: the game's projected 3D over the window, the 2D at the frame's 4:3
            // the overscan crop asked: the projected 3D found in 4:3 too (it is not cut, only the 2D is)
            const bool crop_on = !to_rt && (v.crop[0] | v.crop[1] | v.crop[2] | v.crop[3]) != 0;
            bool proj3d = false;
            if (!to_rt && (v.xscale_3d != v.xscale || v.xscale < 1.0f || crop_on || v.hide_edge_slivers)) {  // (also to let the 3D past the frame's sides)
                proj3d = p.vu && !v.vu_flat;
                if (!proj3d && !p.vu && depth != nullptr && field(st.test, 16, 1) != 0 && ztst >= 2)
                    for (const Vertex& q : p.v) {
                        const double d = depth->a + depth->b * static_cast<double>(q.z);
                        if (q.z != 0 && d > 0.0 && d < 1.0) proj3d = true;
                    }
            }
            // (M7, the widened view) a copy of a frame-sized target (the 3D drawn there, copied to the screen in strips): the 3D's
            if (!to_rt && from_rt && src_rt->second.lw == v.screen_fbw * 64 && (v.xscale_3d != v.xscale || v.xscale < 1.0f)) proj3d = true;
            // (M7, the widened view) the frame-sized target (FBW the display's: the 3D's, copied to the screen in strips over the view's
            // whole width) also takes the frame's 2D drawn into it before the copy (the HUD): that 2D narrowed there to the 4:3 frame
            // in the middle, as on the screen, the projected 3D left as it is
            const bool rt_frame = to_rt && v.screen_fbw > 0 && rw == v.screen_fbw * 64 && v.xscale < 1.0f && v.xscale_3d != v.xscale;
            bool rt_2d = false;
            if (rt_frame) {
                bool p3 = p.vu && !v.vu_flat;
                if (!p3 && !p.vu && depth != nullptr && field(st.test, 16, 1) != 0 && ztst >= 2)
                    for (const Vertex& q : p.v) {
                        const double d = depth->a + depth->b * static_cast<double>(q.z);
                        if (q.z != 0 && d > 0.0 && d < 1.0) p3 = true;
                    }
                if (from_rt && src_rt->second.lw == v.screen_fbw * 64) p3 = true;  // (the frame-sized target sampled: the 3D's)
                // (a piece of an effect over the frame's whole height - a haze, a fade, a clear in 32-pixel strips from line 0 to the
                // picture's last, 415 of 448 on level 1 - goes with the 3D over the view)
                float y0 = 1e9f, y1 = -1e9f;
                for (const Vertex& q : p.v) {
                    y0 = std::min(y0, q.y);
                    y1 = std::max(y1, q.y);
                }
                if (!p.v.empty() && y0 <= 0.0f && y1 >= FB_H * 0.9f) p3 = true;
                // (M8) with the frame's sections noted (a type-11 marker, src/render/hud_wide.h) the 2D is the HUD block's primitives
                // only (Primitive::hud 1..3): what the 3D section draws without a depth test (the EE's quads, projected in the widened
                // view) is not narrowed - narrowed, the level-end cutscene's monitor quad, outside the 4:3 view and drawn only in the
                // widened one, left a black column right of the wall at 16:9 and 32:9
                rt_2d = !p3 && (!hud_marked || (p.hud >= 1 && p.hud <= 3));
            }
            const bool crop_3d = proj3d;  // (the 3D the crop leaves alone)
            if (!(v.xscale_3d != v.xscale || v.xscale < 1.0f)) proj3d = false;  // (the widescreen's 3D scale: as before the crop)
            if (p.sub != 0) {  // (a substituted range, see Primitive::sub: the substitute's projected 3D, the real range's 2D)
                // (the 2D the game draws Z-tested sits at Z 0xfffff0, in front of everything: "projected" above, but 2D here)
                bool sub3d = p.vu;
                if (!sub3d && !to_rt && field(st.test, 16, 1) != 0 && ztst >= 2)
                    for (const Vertex& q : p.v) sub3d = sub3d || (q.z != 0 && q.z < 0xff0000u);
                if ((p.sub == 1) != sub3d) continue;
            }
            const float sx = rt_2d ? v.xscale : to_rt ? 1.0f : proj3d ? v.xscale_3d : v.xscale;
            verts.clear();
            if (p.type == 6) {
                const V a = mk(p.v[0]), b = mk(p.v[1]);
                V c0 = b, c1 = b, c2 = b, c3 = b;  // sprite: the second vertex's colour
                c0.x = a.x; c0.y = a.y; c0.s = a.s / a.q * b.q; c0.t = a.t / a.q * b.q;
                c1.y = a.y; c1.t = c0.t;
                c2.x = a.x; c2.s = c0.s;
                verts = {c0, c1, c2, c1, c3, c2};
                if (!tme && (!to_rt || rw == v.screen_fbw * 64)) flat_sprite_to_edge(verts.data(), 6, FB_W, FB_H, st);
                // (M9) the strips that copy the frame-sized target to the screen are drawn with the HUD's half-pixel offset (x -0.5 ..
                // 511.5, y -0.5 .. 447.5): the GS samples each pixel at its integer coordinates, so they cover every column and row of the
                // frame; GL at the pixel's centre, so the frame's last half pixel stayed black (a band at the window's right edge: 1 column
                // at 960 wide, 2 at 1920). The strip reaching that last half pixel is carried to the frame's edge, its texture box with it
                // (the target's last texels); the rest of the picture as before.
                if (!to_rt && from_rt && src_rt->second.lw == v.screen_fbw * 64) {
                    const float ax = std::min(a.x, b.x), bx = std::max(a.x, b.x), ay = std::min(a.y, b.y), by = std::max(a.y, b.y);
                    const bool ex = bx >= FB_W - 0.5f && bx < FB_W && bx > ax, ey = by >= FB_H - 0.5f && by < FB_H && by > ay;
                    if (ex || ey) {
                        const float s_lo = a.x <= b.x ? c0.s : b.s, s_hi = a.x <= b.x ? b.s : c0.s;
                        const float t_lo = a.y <= b.y ? c0.t : b.t, t_hi = a.y <= b.y ? b.t : c0.t;
                        const float ds = ex ? (s_hi - s_lo) / (bx - ax) * (FB_W - bx) : 0.0f, dt = ey ? (t_hi - t_lo) / (by - ay) * (FB_H - by) : 0.0f;
                        for (V& q : verts) {
                            if (ex && q.x == bx) q.x = FB_W, q.s += ds;
                            if (ey && q.y == by) q.y = FB_H, q.t += dt;
                        }
                    }
                }
            } else if (p.type == 3) {
                verts = {mk(p.v[0]), mk(p.v[1]), mk(p.v[2])};
                if (count != 0)
                    for (V& q : verts) q.a = 1.0f / 255.0f;
            } else if (p.type == 1) {
                verts = {mk(p.v[0]), mk(p.v[1])};
            }
            if (verts.empty() && hb == nullptr) continue;
            // (the modern view, Viewport::sprite_clamp) a glyph's bilinear sampling kept inside its own cell of the font's texture. At the
            // GS's own resolution a glyph drawn 1:1 samples its texels' centres and never reads past its cell; scaled up, its outer half
            // texel blends with the texels beyond it, the neighbouring glyphs' edges in the atlas: thin lines under, over and through the
            // letters (issue #76; the CLAMP region 0x1fa648 sets includes the row and the column past the cell, and 0x1fa290 sets none).
            // The glyphs are triangle strips (two triangles, each with the cell's texture box) or sprites: a rectangle on the screen whose
            // texture coordinates follow x and y apart (u from x, v from y), so its texture box is the cell it shows, kept whole.
            if (v.sprite_clamp && tme && !scr_tex && p.mip_n == 0 && !p.vu && (p.type == 6 || (p.type == 3 && fst))) {
                bool rect = p.type == 6;
                if (!rect) {  // a triangle: its corners on its screen box's corners, u the same where x is, v where y is (half of a rectangle)
                    const auto& q = p.v;
                    float bx0 = q[0].x, bx1 = bx0, by0 = q[0].y, by1 = by0;
                    for (int i = 1; i < 3; ++i) {
                        bx0 = std::min(bx0, q[i].x);
                        bx1 = std::max(bx1, q[i].x);
                        by0 = std::min(by0, q[i].y);
                        by1 = std::max(by1, q[i].y);
                    }
                    rect = bx1 > bx0 && by1 > by0;
                    for (int i = 0; i < 3 && rect; ++i) {
                        rect = (q[i].x == bx0 || q[i].x == bx1) && (q[i].y == by0 || q[i].y == by1);
                        for (int j = i + 1; j < 3 && rect; ++j) rect = (q[i].x == q[j].x) == (q[i].u == q[j].u) && (q[i].y == q[j].y) == (q[i].v == q[j].v);
                    }
                }
                // the box in texels (s / q of the sampled texture)
                float s0 = 1e30f, s1 = -1e30f, t0 = 1e30f, t1 = -1e30f;
                for (const V& q : verts) {
                    s0 = std::min(s0, q.s / q.q * sw);
                    s1 = std::max(s1, q.s / q.q * sw);
                    t0 = std::min(t0, q.t / q.q * sh);
                    t1 = std::max(t1, q.t / q.q * sh);
                }
                // only a font's glyph cell: 16 x 16 texels (24 x 16, the wide glyphs: the buttons' symbols) at whole texels, as both glyph
                // drawers make them (0x1fa648, 0x1fa290). The other 2D (the menus' panels and their highlights, pictures, the HUD) keeps the
                // GS's sampling: there the texels past a piece's edge are the rest of the same picture, and clamped, the panels' edges changed
                auto whole = [](float x) { return std::abs(x - std::round(x)) < 1.0f / 32.0f; };
                const float cw = s1 - s0, ch = t1 - t0;
                rect = rect && whole(s0) && whole(t0) && std::abs(ch - 16.0f) < 1.0f / 32.0f &&
                       (std::abs(cw - 16.0f) < 1.0f / 32.0f || std::abs(cw - 24.0f) < 1.0f / 32.0f);
                if (rect) {  // the clamp at the centres of the cell's outer texels
                    const float sl = (std::round(s0) + 0.5f) / sw, sr = (std::round(s1) - 0.5f) / sw;
                    const float tl = (std::round(t0) + 0.5f) / sh, tr = (std::round(t1) - 0.5f) / sh;
                    for (V& q : verts) {
                        q.c0 = sl;
                        q.c1 = tl;
                        q.c2 = sr;
                        q.c3 = tr;
                    }
                }
            }
            // a 2D sprite / triangle that covers none of the GS's sample points draws nothing on the GS: it samples each pixel at its
            // integer coordinates (pixel x covered when x0 <= x < x1, the "top-left" rule), GL at the pixel's centre (x + 0.5), so a
            // primitive whose part inside the scissor is within [511.5, 512) - the oxygen indicator's frame parked off the frame at x = 512,
            // less the HUD's half-pixel offset (issue #5) - lit the window's last column on every frame. Such a primitive is not drawn, as on
            // the GS.
            // (a count's triangle kept: the volume is closed, each face's count undone by another's; one left out because it covers no
            // pixel centre of the GS's frame still covers some of the larger window's, and its neighbour's count stays there alone: the
            // drop shadows' thin vertical lines, at every size of the window but the GS's own)
            if (!p.vu && !p.wide && !crop_3d && count == 0 && (p.type == 6 || p.type == 3)) {
                float bx0 = p.v[0].x, bx1 = bx0, by0 = p.v[0].y, by1 = by0;
                for (size_t i = 1; i < (p.type == 6 ? 2u : 3u); ++i) {
                    bx0 = std::min(bx0, p.v[i].x);
                    bx1 = std::max(bx1, p.v[i].x);
                    by0 = std::min(by0, p.v[i].y);
                    by1 = std::max(by1, p.v[i].y);
                }
                // (inside the scissor: what lies past it is not drawn either)
                bx0 = std::max(bx0, static_cast<float>(field(st.scissor, 0, 11)));
                bx1 = std::min(bx1, static_cast<float>(field(st.scissor, 16, 11) + 1));
                by0 = std::max(by0, static_cast<float>(field(st.scissor, 32, 11)));
                by1 = std::min(by1, static_cast<float>(field(st.scissor, 48, 11) + 1));
                if (std::ceil(bx0) >= bx1 || std::ceil(by0) >= by1) continue;
            }
            // the 2D over the frame's whole width or height (a fade, a darkening in strips): its
            // vertices at the frame's edges moved to the window's
            bool to_left = false, to_right = false, full_span = false, edge_fill = false;
            if ((!to_rt || rt_2d) && (sx < 1.0f || crop_on) && !verts.empty()) {  // (a batch: not looked for)
                float x0 = verts[0].x, x1 = x0, y0 = verts[0].y, y1 = y0;
                for (const V& q : verts) {
                    x0 = std::min(x0, q.x);
                    x1 = std::max(x1, q.x);
                    y0 = std::min(y0, q.y);
                    y1 = std::max(y1, q.y);
                }
                full_span = !(v.vu_flat && p.type != 6) && ((x0 <= 0.0f && x1 >= FB_W) || (y0 <= 0.0f && y1 >= FB_H));
                // a flat (untextured) fill reaching the frame's edge: a part of a fill covering the screen in pieces (a
                // transition's wipe, Kerwan's talks), never cut by the crop (the band would show through)
                if (crop_on && !tme && (x0 <= 0.0f || x1 >= FB_W || y0 <= 0.0f || y1 >= FB_H)) edge_fill = true;
                if (full_span && sx < 1.0f) {
                    to_left = x0 <= 0.0f;
                    to_right = x1 >= FB_W;
                    for (V& q : verts) {
                        if (q.x <= 0.0f) q.x = FB_W * 0.5f * (1.0f - 1.0f / sx);
                        else if (q.x >= FB_W) q.x = FB_W * 0.5f * (1.0f + 1.0f / sx);
                    }
                }
            }
            // (M8) a HUD wider than 4:3 (Viewport::hud_widen): an element anchored to the frame's left / right side moved toward the
            // view's edges, in whole window pixels (the 2D on the screen or in the frame-sized target, narrowed: not the 3D, not a
            // primitive over the frame's whole width or height)
            float hud_dx = 0.0f;
            if (v.hud_widen > 1.0001f && (p.hud == 1 || p.hud == 2) && (!to_rt || rt_2d) && !proj3d && !p.vu && !full_span && sx < 1.0f &&
                !verts.empty()) {
                const float shift = FB_W * 0.5f * (std::min(v.hud_widen, 1.0f / sx) - 1.0f);
                const float kx = sx * static_cast<float>(v.w) / FB_W;
                hud_dx = std::round(shift * kx) / kx * (p.hud == 1 ? -1.0f : 1.0f);
                for (V& q : verts) q.x += hud_dx;
            }
            if (to_rt && !p.vu && rt_pixel_at_corner(v, rw))
                for (V& q : verts) q.x += 0.5f, q.y += 0.5f;
            // the textures (a stale one is uploaded now: the waiting batch is drawn first)
            Key k;
            k.want = want;
            k.to_rt = to_rt;
            k.sx = sx;
            k.lines = p.type == 1;
            static const bool s_fog = std::getenv("RAC3_GS_FOG") != nullptr;  // (testing: the GS's fogging, off by default as it always was)
            k.fge = s_fog && field(st.prim, 5, 1) != 0 ? 1 : 0;
            k.fogcol = k.fge != 0 ? static_cast<std::uint32_t>(st.fogcol & 0xffffffu) : 0;
            k.tme = tme ? 1 : 0;
            k.tfx = static_cast<int>(field(st.tex0, 35, 2));
            k.tcc = static_cast<int>(field(st.tex0, 34, 1));
            k.ate = static_cast<int>(field(st.test, 0, 1));
            k.atst = static_cast<int>(field(st.test, 1, 3));
            k.aref = static_cast<int>(field(st.test, 4, 8));
            k.afail = static_cast<int>(field(st.test, 12, 2));
            k.datm = static_cast<int>(field(st.test, 15, 1));
            k.scr = scr_tex ? 1 : 0;
            k.dt = date ? 1 : 0;
            const bool date_lr = vkon && date_rt && perf_date_local_read() != 0 && vk::has_local_read() && !scr_tex && !(from_rt && feedback);
            k.date_lr = date_lr;
            k.fbmsk = field(st.frame, 32, 32);  // FBMSK: the channels kept (whole bytes)
            if (marks) k.fbmsk |= 0xffffffu;  // (alpha_mark: the colour as it is)
            if (tme) {
                if (chk_on) chk.tex = true, chk.img = p.tex.get(), chk.tex0 = st.tex0, chk.texa = st.texa, chk.mip_n = p.mip_n;
                if (from_rt && feedback) {
                    const auto cp = g_rt_read.find(fbp);
                    if (cp == g_rt_read.end() || cp->second.w != src_rt->second.w || cp->second.h != src_rt->second.h) {
                        close_batch();  // (making the copy binds its texture)
                        dirty = true;
                    }
                    k.tex = vkon ? reinterpret_cast<std::uint64_t>(&const_cast<RtRead&>(rt_read_copy(fbp, src_rt->second)).img)
                                 : rt_read_copy(fbp, src_rt->second).tex;  // (the target as the run's first primitive finds it: below)
                } else if (from_rt) {
                    k.tex = vkon ? reinterpret_cast<std::uint64_t>(&src_rt->second.vc) : src_rt->second.tex;
                } else if (last_tex_valid && p.tex.get() == last_tex_img && st.tex0 == last_tex0 && st.texa == last_texa) {
                    k.tex = last_tex_id;  // (the previous primitive's texture: as it was, nothing changed it since)
                } else {
                    if (texture_stale(gs, st.tex0, st.texa, p.tex.get())) {
                        ++g_stat_stale;
                        close_batch();
                        dirty = true;  // (the upload binds the texture on the unit)
                    }
                    k.tex = texture_for(gs, st.tex0, st.texa, p.tex.get());
                    if (vkon) k.tex = reinterpret_cast<std::uint64_t>(&tex_entry(st.tex0 & 0x1fffffffffffffffull, st.texa).img);
                    last_tex_valid = true;
                    last_tex_img = p.tex.get();
                    last_tex0 = st.tex0;
                    last_texa = st.texa;
                    last_tex_id = k.tex;
                }
                k.lin = field(st.tex1, 5, 1) != 0 ? 1 : 0;
                k.wrap_s = field(st.clamp, 0, 2) == 0 ? 1 : 0;
                k.wrap_t = field(st.clamp, 2, 2) == 0 ? 1 : 0;
                k.lin_min = field(st.tex1, 6, 3) >= 4 ? 1 : 0;
                k.mip_n = p.mip_n;
                for (int m = 0; m < p.mip_n; ++m) {
                    if (texture_stale(gs, p.mip_tex0[m], st.texa, p.mip_tex[m].get())) {
                        close_batch();
                        dirty = true;
                    }
                    k.mip_id[m] = texture_for(gs, p.mip_tex0[m], st.texa, p.mip_tex[m].get());
                    if (vkon) k.mip_id[m] = reinterpret_cast<std::uint64_t>(&tex_entry(p.mip_tex0[m] & 0x1fffffffffffffffull, st.texa).img);
                    last_tex_valid = false;  // (this may have replaced an entry the cache stands for)
                }
                // (a texture bound by the uploads above is not the batch's: the state is set again)
            }
            k.mip_lo = p.mip_lo;
            k.lcm = static_cast<int>(field(st.tex1, 0, 1));
            k.mxl = static_cast<int>(std::min(field(st.tex1, 2, 3), 3u));
            k.mip_k = static_cast<float>(static_cast<int32_t>(field(st.tex1, 32, 12) << 20) >> 20) / 16.0f;
            k.mip_l = static_cast<float>(1u << field(st.tex1, 19, 2));
            k.count = count;
            k.blend = count == 0 && field(st.prim, 6, 1) != 0;
            k.alpha = k.blend ? st.alpha : 0;
            k.ztest = ztest;
            k.ztst = static_cast<int>(ztst);
            k.zwrite = ztest && field(st.zbuf, 32, 1) == 0;
            int x0 = static_cast<int>(field(st.scissor, 0, 11)), x1 = static_cast<int>(field(st.scissor, 16, 11));
            int y0 = static_cast<int>(field(st.scissor, 32, 11)), y1 = static_cast<int>(field(st.scissor, 48, 11));
            // the 2D slivers at the frame's edges (Viewport::hide_edge_slivers): at most 4 frame pixels inside, the rest outside
            if (v.hide_edge_slivers && !to_rt && tme && !crop_3d && !p.vu && !p.wide) {
                float bx0 = verts[0].x, bx1 = bx0, by0 = verts[0].y, by1 = by0;
                for (const V& q : verts) {
                    bx0 = std::min(bx0, q.x);
                    bx1 = std::max(bx1, q.x);
                    by0 = std::min(by0, q.y);
                    by1 = std::max(by1, q.y);
                }
                constexpr float kSliver = 4.0f;
                if ((bx1 > FB_W + 0.5f && bx0 >= FB_W - kSliver) || (bx0 < -0.5f && bx1 <= kSliver) || (by0 < -0.5f && by1 <= kSliver)) continue;
            }
            // the overscan crop: the 2D's scissor narrowed to the area a TV showed (nothing drawn when it is outside)
            if (crop_on && !crop_3d && !p.vu && !p.wide && !full_span && !edge_fill) {
                const int cw = static_cast<int>(FB_W), ch = static_cast<int>(FB_H);
                // (testing, RAC3_2D_EDGES=<px>: the 2D the crop applies to that comes within <px> of the frame's edges, its box inside the
                // scissor; how the crop's margins were chosen)
                static const int s_edges = std::getenv("RAC3_2D_EDGES") != nullptr ? std::atoi(std::getenv("RAC3_2D_EDGES")) : -1;
                if (s_edges >= 0) {
                    float bx0 = verts[0].x, bx1 = bx0, by0 = verts[0].y, by1 = by0;
                    for (const V& q : verts) {
                        bx0 = std::min(bx0, q.x);
                        bx1 = std::max(bx1, q.x);
                        by0 = std::min(by0, q.y);
                        by1 = std::max(by1, q.y);
                    }
                    bx0 = std::max(bx0, static_cast<float>(x0));
                    bx1 = std::min(bx1, static_cast<float>(x1 + 1));
                    by0 = std::max(by0, static_cast<float>(y0));
                    by1 = std::min(by1, static_cast<float>(y1 + 1));
                    if (bx1 > bx0 && by1 > by0 && (bx0 < s_edges || by0 < s_edges || bx1 > FB_W - s_edges || by1 > FB_H - s_edges))
                        std::printf("[2d-edge] type %d x %.1f..%.1f y %.1f..%.1f tex %d rgba %d %d %d %d\n", p.type, bx0, bx1, by0, by1, tme ? 1 : 0,
                                    static_cast<int>(verts[0].r * 255), static_cast<int>(verts[0].g * 255), static_cast<int>(verts[0].b * 255),
                                    static_cast<int>(verts[0].a * 255));
                }
                x0 = std::max(x0, v.crop[0]);
                x1 = std::min(x1, cw - 1 - v.crop[1]);
                y0 = std::max(y0, v.crop[2]);
                y1 = std::min(y1, ch - 1 - v.crop[3]);
                if (x1 < x0 || y1 < y0) continue;
            }
            if (v.vu_flat && rt_2d && p.type != 6) {  // (the flight's 3D ends at the 4:3 picture's sides, where the game's own cut begins; the sprites: clears, fades)
                const float half = static_cast<float>(rw) * 0.5f;
                x0 = std::max(x0, static_cast<int>(std::ceil(half - half * v.xscale)));
                x1 = std::min(x1, static_cast<int>(std::floor(half + half * v.xscale)) - 1);
                if (x1 < x0) continue;
            }
            if (to_rt) {
                const RenderTarget& r = g_rt[fbp];
                if (r.kx == 1.0f && r.ky == 1.0f) {
                    k.sc[0] = x0; k.sc[1] = y0; k.sc[2] = x1 - x0 + 1; k.sc[3] = y1 - y0 + 1;
                } else {  // (a scaled target: its pixels)
                    const int a0 = static_cast<int>(std::lround(static_cast<float>(x0) * r.kx)), a1 = static_cast<int>(std::lround(static_cast<float>(x1 + 1) * r.kx));
                    const int b0 = static_cast<int>(std::lround(static_cast<float>(y0) * r.ky)), b1 = static_cast<int>(std::lround(static_cast<float>(y1 + 1) * r.ky));
                    k.sc[0] = a0; k.sc[1] = b0; k.sc[2] = a1 - a0; k.sc[3] = b1 - b0;
                }
            } else if (hud_dx != 0.0f) {  // (a HUD side element moved: its scissor with it, inside the view)
                auto wxu = [&](float x) { return static_cast<float>(v.x) + ((x / FB_W * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(v.w); };
                const float sy = static_cast<float>(v.h) / FB_H;
                const int sx0 = std::clamp(static_cast<int>(wxu(static_cast<float>(x0) + hud_dx)), v.x, v.x + v.w);
                const int sx1 = std::clamp(static_cast<int>(wxu(static_cast<float>(x1 + 1) + hud_dx)), v.x, v.x + v.w);
                k.sc[0] = sx0;
                k.sc[1] = static_cast<int>(static_cast<float>(v.y) + static_cast<float>(v.h) - static_cast<float>(y1 + 1) * sy);
                k.sc[2] = std::max(0, sx1 - sx0);
                k.sc[3] = static_cast<int>(static_cast<float>(y1 - y0 + 1) * sy);
            } else {
                // the frame's edges cut what is beyond them (a 4:3 frame narrower than the window)
                auto wx = [&](float x) { return static_cast<float>(v.x) + ((std::clamp(x, 0.0f, FB_W) / FB_W * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(v.w); };
                const float sy = static_cast<float>(v.h) / FB_H;
                // (a substituted chain's primitive, the widened view's particles: past the frame's sides to the window's)
                // (and any projected 3D: the GS 3D the game cut at the guard band, not at the 4:3 frame - glows, sparkles -)
                const bool wide = (p.wide || proj3d) && sx < 1.0f && !v.cut_3d;
                const int sx0 = (to_left || wide) && x0 <= 0 ? v.x : static_cast<int>(wx(static_cast<float>(x0)));
                const int sx1 = (to_right || wide) && static_cast<float>(x1 + 1) >= FB_W ? v.x + v.w : static_cast<int>(wx(static_cast<float>(x1 + 1)));
                k.sc[0] = sx0;
                k.sc[1] = static_cast<int>(static_cast<float>(v.y) + static_cast<float>(v.h) - static_cast<float>(y1 + 1) * sy);
                k.sc[2] = sx1 - sx0;
                k.sc[3] = static_cast<int>(static_cast<float>(y1 - y0 + 1) * sy);
            }
            const bool alone = scr_tex || date;  // the screen copy it reads is of this primitive's box
            bool in_mark = false;  // (perf_shadow_mark: the second fill, drawn in the box of what was drawn since the first)
            if (to_rt && (marks || (mark.on && fbp == mark.fbp))) {
                const RenderTarget& r = g_rt[fbp];
                if (mark.on && (mark.gen != g_rt_gen || mark.w != r.w || mark.h != r.h)) mark_off();
                if (hb != nullptr) mark_off();
                float mx0 = 0, mx1 = 0, my0 = 0, my1 = 0;
                if (marks || (date && p.type == 6 && !verts.empty())) {
                    mx0 = mx1 = verts[0].x, my0 = my1 = verts[0].y;
                    for (const V& q : verts) mx0 = std::min(mx0, q.x), mx1 = std::max(mx1, q.x), my0 = std::min(my0, q.y), my1 = std::max(my1, q.y);
                }
                if (marks) {
                    ++g_shadow_mark_st[0];
                    if (!mark.on || mark.fbp != fbp || mark.x1 > mark.x0) {  // (the first of a fill, or one after other drawing: a new one)
                        mark = ShadowMark{};
                        mark.on = true;
                        mark.fbp = fbp, mark.gen = g_rt_gen, mark.w = r.w, mark.h = r.h;
                        mark.lw = static_cast<float>(r.lw), mark.lh = static_cast<float>(r.lh);
                    }
                    mark.strips.push_back({mx0, my0, mx1, my1, sx, {k.sc[0], k.sc[1], k.sc[2], k.sc[3]}});
                } else if (mark.on) {
                    if (date_rt && k.datm == 0 && p.type == 6 && !(from_rt && feedback))
                        for (const auto& s : mark.strips)
                            in_mark = in_mark || (s.x0 == mx0 && s.x1 == mx1 && s.y0 == my0 && s.y1 == my1 && s.sx == sx && std::memcmp(s.sc, k.sc, sizeof k.sc) == 0);
                    if (in_mark) {  // (it changes pixels of the box alone: the box stays)
                        const float px0 = ((mx0 / mark.lw * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(r.w), px1 = ((mx1 / mark.lw * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(r.w);
                        const float py0 = my0 / mark.lh * static_cast<float>(r.h), py1 = my1 / mark.lh * static_cast<float>(r.h);
                        if (mark.x1 <= mark.x0 || px1 + 1.0f < static_cast<float>(mark.x0) || px0 - 1.0f > static_cast<float>(mark.x1) || py1 + 1.0f < static_cast<float>(mark.y0) ||
                            py0 - 1.0f > static_cast<float>(mark.y1)) {
                            ++g_shadow_mark_st[1];
                            continue;
                        }
                        const int ax0 = std::max(k.sc[0], mark.x0), ay0 = std::max(k.sc[1], mark.y0);
                        const int ax1 = std::min(k.sc[0] + k.sc[2], mark.x1), ay1 = std::min(k.sc[1] + k.sc[3], mark.y1);
                        if (ax1 <= ax0 || ay1 <= ay0 || std::ceil(px1) + 1.0f <= static_cast<float>(ax0) || std::floor(px0) - 1.0f >= static_cast<float>(ax1) ||
                            std::ceil(py1) + 1.0f <= static_cast<float>(ay0) || std::floor(py0) - 1.0f >= static_cast<float>(ay1)) {
                            ++g_shadow_mark_st[1];
                            continue;
                        }
                        k.sc[0] = ax0, k.sc[1] = ay0, k.sc[2] = ax1 - ax0, k.sc[3] = ay1 - ay0;
                        ++g_shadow_mark_st[2];
                    } else if (!verts.empty() && (k.fbmsk >> 24) != 0xffu) {
                        mark_drawn(verts.data(), verts.size(), sx, k.sc);
                    }
                }
            }
            if (hb != nullptr && alone) {  // (a batch has no box: the MRP does not batch such states)
                ++g_stat_seg_skip;
                continue;
            }
            // (M53, RAC3_PERF_FB_BOX) this primitive's texture coordinates' box (normalised) and its pixels' (in a w x h target)
            auto fb_box_of = [&](int w, int h, float& s0, float& s1, float& t0, float& t1, float& px0, float& px1, float& py0, float& py1) {
                s0 = t0 = px0 = py0 = 1e30f;
                s1 = t1 = px1 = py1 = -1e30f;
                bool pos = true, neg = true;
                for (const V& q : verts) {
                    if (!(q.q > 0.0f)) pos = false;
                    if (!(q.q < 0.0f)) neg = false;
                }
                if (!pos && !neg) return false;
                for (const V& q : verts) {
                    const float us = q.s / q.q, ut = q.t / q.q;
                    s0 = std::min(s0, us), s1 = std::max(s1, us), t0 = std::min(t0, ut), t1 = std::max(t1, ut);
                    if (q.c0 <= q.c2) s0 = std::min(s0, q.c0), s1 = std::max(s1, q.c2), t0 = std::min(t0, q.c1), t1 = std::max(t1, q.c3);  // (a glyph's clamp)
                    const float tx = ((q.x / cur_fbw * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(w), ty = q.y / cur_fbh * static_cast<float>(h);
                    px0 = std::min(px0, tx), px1 = std::max(px1, tx), py0 = std::min(py0, ty), py1 = std::max(py1, ty);
                }
                return s0 <= s1 && t0 <= t1;
            };
            bool fb_done = false;
            if (alone || !have || !(k == cur)) {
                close_batch();
                // the GL state the key names: only what differs from the last primitive's is set (all of it
                // when `dirty`: the start, or after something outside it rebound or recreated a texture)
                auto chg = [&](auto m) { return dirty || k.*m != applied.*m; };            // the target
                if (want != cur_rt) {
                    if (to_rt) {
                        const RenderTarget& r = g_rt[fbp];
                        if (vkon) {
                            vk_bind(static_cast<int>(fbp), date_lr);
                            vk::set_viewport(0, 0, r.w, r.h);
                        } else {
                            glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
                            glViewport(0, 0, r.w, r.h);
                        }
                        cur_fbw = static_cast<float>(r.lw);
                        cur_fbh = static_cast<float>(r.lh);
                        cur_rtflag = 1;
                    } else {
                        if (vkon) {
                            vk_bind(-1);
                            vk::set_viewport(v.x, v.y, v.w, v.h);
                        } else {
                            glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(screen_fbo));
                            glViewport(v.x, v.y, v.w, v.h);
                        }
                        cur_fbw = FB_W;
                        cur_fbh = FB_H;
                        cur_rtflag = 0;
                    }
                    cur_rt = want;
                }
                if (date_rt) {
                    // (M33c) the target as this primitive finds it, copied (rt_read_copy, as a run sampling its own target) in the
                    // primitive's box (the target's pixels it covers, a pixel more each side: the only ones its fragments read); the shader
                    // reads it at the fragment's own position (uRt: the raw alpha's bit 7)
                    RenderTarget& r = g_rt[fbp];
                    float px0 = 1e9f, px1 = -1e9f, py0 = 1e9f, py1 = -1e9f;
                    for (const V& q : verts) {  // (the vertex shader's place in the target: x scaled by sx about its middle)
                        const float tx = ((q.x / cur_fbw * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(r.w);
                        const float ty = q.y / cur_fbh * static_cast<float>(r.h);
                        px0 = std::min(px0, tx), px1 = std::max(px1, tx), py0 = std::min(py0, ty), py1 = std::max(py1, ty);
                    }
                    int bx0 = std::clamp(static_cast<int>(std::floor(px0)) - 1, 0, r.w), bx1 = std::clamp(static_cast<int>(std::ceil(px1)) + 1, 0, r.w);
                    int by0 = std::clamp(static_cast<int>(std::floor(py0)) - 1, 0, r.h), by1 = std::clamp(static_cast<int>(std::ceil(py1)) + 1, 0, r.h);
                    auto to_mark = [&](int& x0, int& y0, int& x1, int& y1) {  // (the scissor lets no pixel outside the box through)
                        if (in_mark) x0 = std::max(x0, mark.x0), y0 = std::max(y0, mark.y0), x1 = std::max(std::min(x1, mark.x1), x0), y1 = std::max(std::min(y1, mark.y1), y0);
                    };
                    to_mark(bx0, by0, bx1, by1);
                    if (date_lr) {
                        vk_bind(static_cast<int>(fbp), true);
                        constexpr float kEps = 1.0f / 64.0f;
                        const std::array<int, 4> mine = {static_cast<int>(std::ceil(px0 - 0.5f - kEps)), static_cast<int>(std::ceil(py0 - 0.5f - kEps)),
                                                         static_cast<int>(std::floor(px1 - 0.5f + kEps)), static_cast<int>(std::floor(py1 - 0.5f + kEps))};
                        DateRun& R = g_date_run;
                        const bool plain = pp == &prims[pi];
                        bool reuse = perf_date_run() != 0 && plain && R.on && R.lr && R.list == static_cast<const void*>(prims.data()) && R.frame == vk::frame_number() &&
                                     R.last_pi + 1 == pi && R.fbp == fbp && R.w == r.w && R.h == r.h && r.vc.layout == VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR && vk::rendering_active();
                        for (size_t k_i = 0; reuse && k_i < R.px.size(); ++k_i) {
                            const std::array<int, 4>& o = R.px[k_i];
                            reuse = mine[2] < o[0] || o[2] < mine[0] || mine[3] < o[1] || o[3] < mine[1];
                        }
                        if (reuse) {
                            vdate_lr_barrier = false;
                            ++g_date_lr_st[0];
                        } else {
                            vdate_lr_barrier = true;
                            R.on = perf_date_run() != 0 && plain;
                            R.lr = true;
                            R.list = prims.data(), R.frame = vk::frame_number(), R.fbp = fbp, R.w = r.w, R.h = r.h;
                            R.rx0 = 0, R.ry0 = 0, R.rx1 = r.w, R.ry1 = r.h;
                            R.px.clear();
                        }
                        R.px.push_back(mine);
                        R.last_pi = pi;
                        vdate_img = nullptr;
                    } else if (vkon) {
                        RtRead& c = const_cast<RtRead&>(rt_read_copy(fbp, r));
                        // (M41) the pixels this primitive may cover (their centres in its box, a 1/64 pixel more each side: the
                        // rasteriser's snapping), against the run's: a run's next primitive, plain, in the run's target and copy, none of
                        // whose pixels another of the run may have drawn, reads the run's copy (those pixels unchanged since it)
                        constexpr float kEps = 1.0f / 64.0f;
                        const std::array<int, 4> mine = {static_cast<int>(std::ceil(px0 - 0.5f - kEps)), static_cast<int>(std::ceil(py0 - 0.5f - kEps)),
                                                         static_cast<int>(std::floor(px1 - 0.5f + kEps)), static_cast<int>(std::floor(py1 - 0.5f + kEps))};
                        DateRun& R = g_date_run;
                        const bool plain = pp == &prims[pi];
                        bool reuse = perf_date_run() != 0 && plain && R.on && !R.lr && R.list == static_cast<const void*>(prims.data()) && R.frame == vk::frame_number() &&
                                     R.last_pi + 1 == pi && R.fbp == fbp && R.w == r.w && R.h == r.h && bx0 >= R.rx0 && by0 >= R.ry0 && bx1 <= R.rx1 && by1 <= R.ry1;
                        for (size_t k = 0; reuse && k < R.px.size(); ++k) {
                            const std::array<int, 4>& o = R.px[k];
                            reuse = mine[2] < o[0] || o[2] < mine[0] || mine[3] < o[1] || o[3] < mine[1];
                        }
                        if (reuse) {
                            ++g_date_run_st[0];
                        } else {
                            // (a new run: the whole target when the next primitive is another DATE one of the same state - the drop
                            // shadows' 16 strips -, else this primitive's box as before)
                            const bool whole = perf_date_run() != 0 && plain && pi + 1 < prim_end && prims[pi + 1].type == p.type && prims[pi + 1].batch == nullptr &&
                                               prims[pi + 1].st.test == st.test && prims[pi + 1].st.frame == st.frame && prims[pi + 1].st.alpha == st.alpha;
                            int cx0 = whole ? 0 : bx0, cy0 = whole ? 0 : by0, cx1 = whole ? r.w : bx1, cy1 = whole ? r.h : by1;
                            if (whole && perf_date_box() != 0) {
                                // (M53, RAC3_PERF_DATE_BOX) not the whole target: this primitive's box and the boxes the run's next primitives of the
                                // same state would have (their vertices placed as this one's), a pixel more each side. A later primitive the copy
                                // does not hold whole is not taken from the run (the test above, bx0 >= R.rx0 ..): a copy of its own, as before -
                                // what each primitive reads is the target as it finds it either way
                                float ux0 = px0, ux1 = px1, uy0 = py0, uy1 = py1;
                                for (size_t qi = pi + 1; qi < prim_end && qi < pi + 1 + kDateBoxAhead; ++qi) {
                                    const auto& o = prims[qi];
                                    if (!(o.type == p.type && o.batch == nullptr && o.st.test == st.test && o.st.frame == st.frame && o.st.alpha == st.alpha)) break;
                                    const size_t nv = o.type == 6 ? 2u : o.type == 3 ? 3u : o.type == 1 ? 2u : 0u;
                                    for (size_t vi = 0; vi < nv && vi < o.v.size(); ++vi) {
                                        const float tx = ((o.v[vi].x / cur_fbw * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(r.w);
                                        const float ty = o.v[vi].y / cur_fbh * static_cast<float>(r.h);
                                        ux0 = std::min(ux0, tx), ux1 = std::max(ux1, tx), uy0 = std::min(uy0, ty), uy1 = std::max(uy1, ty);
                                    }
                                }
                                cx0 = std::clamp(static_cast<int>(std::floor(ux0)) - 1, 0, r.w), cx1 = std::clamp(static_cast<int>(std::ceil(ux1)) + 1, 0, r.w);
                                cy0 = std::clamp(static_cast<int>(std::floor(uy0)) - 1, 0, r.h), cy1 = std::clamp(static_cast<int>(std::ceil(uy1)) + 1, 0, r.h);
                                ++g_date_box_n;
                            }
                            to_mark(cx0, cy0, cx1, cy1);
                            const int dz = prof::detail_on() ? prof::begin(prof::kGpuRepDate) : -1;  // (M41)
                            vk::copy_image(r.vc, cx0, cy0, c.img, cx0, cy0, cx1 - cx0, cy1 - cy0, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                            prof::end(dz);
                            ++g_date_run_st[whole ? 1 : 2];
                            ++g_date_lr_st[3];
                            R.on = perf_date_run() != 0 && plain;
                            R.lr = false;
                            R.list = prims.data(), R.frame = vk::frame_number(), R.fbp = fbp, R.w = r.w, R.h = r.h;
                            R.rx0 = cx0, R.ry0 = cy0, R.rx1 = cx1, R.ry1 = cy1;
                            R.px.clear();
                        }
                        R.px.push_back(mine);
                        R.last_pi = pi;
                        vdate_img = &c.img;
                    } else {
                        const auto cp = g_rt_read.find(fbp);
                        if (cp == g_rt_read.end() || cp->second.w != r.w || cp->second.h != r.h) dirty = true;  // (its making binds a texture)
                        const RtRead& c = rt_read_copy(fbp, r);
                        GLint sc_on = 0;
                        glGetIntegerv(GL_SCISSOR_TEST, &sc_on);
                        glDisable(GL_SCISSOR_TEST);
                        glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fbo);
                        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, c.fbo);
                        if (bx1 > bx0 && by1 > by0) glBlitFramebuffer(bx0, by0, bx1, by1, bx0, by0, bx1, by1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                        glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
                        if (sc_on != 0) glEnable(GL_SCISSOR_TEST);
                        glActiveTexture(GL_TEXTURE1);
                        glBindTexture(GL_TEXTURE_2D, c.tex);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);  // (complete: texelFetch reads it)
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                        glActiveTexture(GL_TEXTURE0);
                        screen_bound = false;  // (unit 1 holds the target's copy now)
                    }
                } else if ((scr_tex || date) && vkon) {
                    // (M23) the screen's copy: as the GL's, which the default filter leaves incomplete (texelFetch reads zeros, see below)
                    // unless RAC3_GS_SCREEN_FILTER: an image cleared to zeros, copied into only then
                    static const bool s_filter = std::getenv("RAC3_GS_SCREEN_FILTER") != nullptr;
                    if (g_vscreen.image == VK_NULL_HANDLE || g_vscreen.width != static_cast<uint32_t>(win_w) || g_vscreen.height != static_cast<uint32_t>(win_h)) {
                        vk::destroy_image(g_vscreen);
                        vk::create_image(static_cast<uint32_t>(win_w), static_cast<uint32_t>(win_h), VK_FORMAT_R8G8B8A8_UNORM,
                                         VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, g_vscreen);
                        vk_clear_new(g_vscreen, false, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    }
                    const float bx = static_cast<float>(v.w) * 0.5f * sx * 2.0f / FB_W, ax = static_cast<float>(v.x) + 0.5f * static_cast<float>(v.w) * (1.0f - sx);
                    const float by = -static_cast<float>(v.h) / FB_H, ay = static_cast<float>(v.y + v.h);
                    if (s_filter) {
                        float bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;
                        for (const V& q : verts) {
                            bx0 = std::min(bx0, ax + bx * q.x);
                            bx1 = std::max(bx1, ax + bx * q.x);
                            by0 = std::min(by0, ay + by * q.y);
                            by1 = std::max(by1, ay + by * q.y);
                        }
                        const int cx0 = std::clamp(static_cast<int>(bx0) - 1, 0, win_w), cx1 = std::clamp(static_cast<int>(bx1) + 2, 0, win_w);
                        const int cy0 = std::clamp(static_cast<int>(by0) - 1, 0, win_h), cy1 = std::clamp(static_cast<int>(by1) + 2, 0, win_h);
                        vk::GpuImage& scr = vk::active_color_image();
                        const int dz = prof::detail_on() ? prof::begin(prof::kGpuRepCopy) : -1;  // (M41)
                        if (cx1 > cx0 && cy1 > cy0 && static_cast<uint32_t>(cx1) <= scr.width && static_cast<uint32_t>(cy1) <= scr.height)
                            vk::copy_image(scr, cx0, cy0, g_vscreen, cx0, cy0, cx1 - cx0, cy1 - cy0, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                        prof::end(dz);
                    }
                    const float tw0 = static_cast<float>(1 << std::min(10u, field(st.tex0, 26, 4))), th0 = static_cast<float>(1 << std::min(10u, field(st.tex0, 30, 4)));
                    scr_map[0] = ax;
                    scr_map[1] = bx * tw0;
                    scr_map[2] = ay;
                    scr_map[3] = by * th0;
                } else if (scr_tex || date) {
                    // the screen under the primitive copied (its window bounding box), sampled at the
                    // window position its texture coordinates name (GS pixel -> window as the vertices)
                    if (g_screen_copy == 0 || g_screen_w != win_w || g_screen_h != win_h) {
                        if (g_screen_copy == 0) glGenTextures(1, &g_screen_copy);
                        g_screen_w = win_w;
                        g_screen_h = win_h;
                        glBindTexture(GL_TEXTURE_2D, g_screen_copy);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, win_w, win_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                        // (testing, RAC3_GS_SCREEN_FILTER=1: the copy has no mip levels, so its default filter makes it an incomplete texture and the
                        // shader's texelFetch reads zeros: the drop shadows' alpha counter of the faithful path then never counts)
                        static const bool s_filter = std::getenv("RAC3_GS_SCREEN_FILTER") != nullptr;
                        if (s_filter) {
                            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                        }
                        dirty = true;  // (unit 0's texture is the copy now: the rest of the state is set again)
                        screen_bound = false;
                    }
                    const float bx = static_cast<float>(v.w) * 0.5f * sx * 2.0f / FB_W, ax = static_cast<float>(v.x) + 0.5f * static_cast<float>(v.w) * (1.0f - sx);
                    const float by = -static_cast<float>(v.h) / FB_H, ay = static_cast<float>(v.y + v.h);
                    float bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;
                    for (const V& q : verts) {
                        bx0 = std::min(bx0, ax + bx * q.x);
                        bx1 = std::max(bx1, ax + bx * q.x);
                        by0 = std::min(by0, ay + by * q.y);
                        by1 = std::max(by1, ay + by * q.y);
                    }
                    const int cx0 = std::clamp(static_cast<int>(bx0) - 1, 0, win_w), cx1 = std::clamp(static_cast<int>(bx1) + 2, 0, win_w);
                    const int cy0 = std::clamp(static_cast<int>(by0) - 1, 0, win_h), cy1 = std::clamp(static_cast<int>(by1) + 2, 0, win_h);
                    // (the copy stays bound on unit 1 between the primitives: nothing else uses that unit)
                    glActiveTexture(GL_TEXTURE1);
                    if (!screen_bound) {
                        glBindTexture(GL_TEXTURE_2D, g_screen_copy);
                        screen_bound = true;
                    }
                    if (cx1 > cx0 && cy1 > cy0) glCopyTexSubImage2D(GL_TEXTURE_2D, 0, cx0, cy0, cx0, cy0, cx1 - cx0, cy1 - cy0);
                    glActiveTexture(GL_TEXTURE0);
                    const float tw0 = static_cast<float>(1 << std::min(10u, field(st.tex0, 26, 4))), th0 = static_cast<float>(1 << std::min(10u, field(st.tex0, 30, 4)));
                    scr_map[0] = ax;
                    scr_map[1] = bx * tw0;
                    scr_map[2] = ay;
                    scr_map[3] = by * th0;
                }
                if (vkon) {  // (M23: the copy of a target sampling itself; the scissor; the rest is the pipeline's, at flush())
                    g_fbc.on = false;
                    if (from_rt && feedback) {
                        RenderTarget& r = g_rt[fbp];
                        RtRead& c = const_cast<RtRead&>(rt_read_copy(fbp, r));
                        std::array<int, 4> box{0, 0, r.w, r.h};
                        bool boxed = false;
                        // (perf_fb_swap) the pixels the run writes whole: its sprites side by side, each of one state
                        std::array<int, 4> full{0, 0, 0, 0};
                        size_t run_end = pi + 1;
                        const bool every = k.ate == 0 || k.atst == 1 || (k.atst == 0 && k.afail == 1);  // (no pixel discarded, the alpha written)
                        if (perf_fb_swap() != 0 && hb == nullptr && !alone && p.type == 6 && p.v.size() == 2 && !verts.empty() && sx == 1.0f && !rt_2d && !p.vu && prim_filter == 0 &&
                            s_skip.empty() && !k.blend && k.count == 0 && k.fbmsk == 0 && every && (!k.ztest || k.ztst == 1) && r.plain == color_plain()) {
                            float x0v = verts[0].x, x1v = x0v, y0v = verts[0].y, y1v = y0v;
                            for (const V& q : verts) x0v = std::min(x0v, q.x), x1v = std::max(x1v, q.x), y0v = std::min(y0v, q.y), y1v = std::max(y1v, q.y);
                            const float rx0 = std::min(p.v[0].x, p.v[1].x), rx1 = std::max(p.v[0].x, p.v[1].x), ry0 = std::min(p.v[0].y, p.v[1].y), ry1 = std::max(p.v[0].y, p.v[1].y);
                            // (the pixel's corner moved by the loop: the same for the run's next ones)
                            bool run_ok = x1v - x0v == rx1 - rx0 && y1v - y0v == ry1 - ry0 && rx1 - rx0 >= 1.0f && ry1 - ry0 >= 1.0f;
                            float end = rx1;
                            for (; run_ok && run_end < prim_end; ++run_end) {
                                const auto& o = prims[run_end];
                                if (!(o.type == 6 && o.batch == nullptr && o.v.size() == 2 && o.vu == p.vu && o.moby == p.moby && o.wide == p.wide && o.sub == p.sub && o.fx == p.fx &&
                                      o.hud == p.hud && o.twin == p.twin && std::memcmp(&o.st, &p.st, sizeof p.st) == 0))
                                    break;
                                if (std::min(o.v[0].x, o.v[1].x) != end || std::max(o.v[0].x, o.v[1].x) < end + 1.0f || std::min(o.v[0].y, o.v[1].y) != ry0 ||
                                    std::max(o.v[0].y, o.v[1].y) != ry1)
                                    break;
                                end = std::max(o.v[0].x, o.v[1].x);
                            }
                            if (run_ok) {
                                const float kx = static_cast<float>(r.w) / cur_fbw, ky = static_cast<float>(r.h) / cur_fbh;
                                const float fx0 = x0v * kx, fx1 = (end + (x0v - rx0)) * kx, fy0 = y0v * ky, fy1 = y1v * ky;
                                if (fx0 > -1e6f && fx1 < 1e6f && fy0 > -1e6f && fy1 < 1e6f)  // (a pixel less each side but at the target's own edges)
                                    full = {std::max({fx0 <= 0.0f ? 0 : static_cast<int>(std::ceil(fx0)) + 1, k.sc[0], 0}),
                                            std::max({fy0 <= 0.0f ? 0 : static_cast<int>(std::ceil(fy0)) + 1, k.sc[1], 0}),
                                            std::min({static_cast<int>(std::floor(fx1)) - 1, k.sc[0] + k.sc[2], r.w}), std::min({static_cast<int>(std::floor(fy1)) - 1, k.sc[1] + k.sc[3], r.h})};
                            }
                        }
                        const bool swap = full[2] > full[0] && full[3] > full[1] &&
                                          2 * static_cast<int64_t>(full[2] - full[0]) * (full[3] - full[1]) > static_cast<int64_t>(r.w) * r.h;
                        if (swap) {
                            const int dz = prof::detail_on() ? prof::begin(prof::kGpuRepCopy) : -1;
                            vk_bind(-1);
                            std::swap(r.vc, c.img);
                            auto back = [&](int x0, int y0, int x1, int y1) {
                                if (x1 > x0 && y1 > y0)
                                    vk::copy_image(c.img, x0, y0, r.vc, x0, y0, x1 - x0, y1 - y0, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                            };
                            back(0, 0, r.w, full[1]);
                            back(0, full[3], r.w, r.h);
                            back(0, full[1], full[0], full[3]);
                            back(full[2], full[1], r.w, full[3]);
                            if (c.img.layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) vk::transition_image(vk::cmd(), c.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                            if (r.vc.layout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) vk::transition_image(vk::cmd(), r.vc, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                            vk_bind(static_cast<int>(fbp));
                            vk::set_viewport(0, 0, r.w, r.h);
                            prof::end(dz);
                            g_date_run.on = false;
                            swap_end = run_end;
                            ++g_fb_swap_n;
                        }
                        if (!swap && perf_fb_box() != 0 && hb == nullptr && !verts.empty()) {  // (M53: this primitive's box and the run's next ones', below)
                            float s0, s1, t0, t1, px0, px1, py0, py1;
                            if (fb_box_of(r.w, r.h, s0, s1, t0, t1, px0, px1, py0, py1)) {
                                // the next primitives of the same state (their vertices placed as this one's; at the turn of one outside the
                                // box, the whole target)
                                const float tw0 = tw, th0 = th;
                                for (size_t qi = pi + 1; !alone && qi < prim_end && qi < pi + 1 + kFbBoxAhead; ++qi) {  // (a primitive alone: a run of its own)
                                    const auto& o = prims[qi];
                                    // (the primitives after it that sample this target and draw into it, of the same kind: those the run may
                                    // hold, and some it will not - a larger box, never a wrong one)
                                    if (!(o.type == p.type && o.batch == nullptr && (o.st.tex0 & kFbTex0Mask) == (st.tex0 & kFbTex0Mask) &&
                                          o.st.frame == st.frame && ((o.st.prim ^ st.prim) & 0x100u) == 0))
                                        break;
                                    const size_t nv = o.type == 6 ? 2u : o.type == 3 ? 3u : 0u;
                                    bool ok = nv != 0;
                                    float a0 = 1e30f, a1 = -1e30f, b0 = 1e30f, b1 = -1e30f, c0 = 1e30f, c1 = -1e30f, d0 = 1e30f, d1 = -1e30f;
                                    for (size_t vi = 0; ok && vi < nv && vi < o.v.size(); ++vi) {
                                        const auto& q = o.v[vi];
                                        float us, ut;
                                        if (fst) us = q.u / sw, ut = q.v / sh;
                                        else {
                                            const float qq = q.q != 0.0f ? q.q : 1.0f;
                                            if (!(qq > 0.0f)) ok = false;
                                            us = q.s * tw0 / sw / qq, ut = q.t * th0 / sh / qq;
                                        }
                                        a0 = std::min(a0, us), a1 = std::max(a1, us), b0 = std::min(b0, ut), b1 = std::max(b1, ut);
                                        const float tx = ((q.x / cur_fbw * 2.0f - 1.0f) * sx + 1.0f) * 0.5f * static_cast<float>(r.w), ty = q.y / cur_fbh * static_cast<float>(r.h);
                                        c0 = std::min(c0, tx), c1 = std::max(c1, tx), d0 = std::min(d0, ty), d1 = std::max(d1, ty);
                                    }
                                    if (!ok || !(a0 <= a1)) break;
                                    s0 = std::min(s0, a0), s1 = std::max(s1, a1), t0 = std::min(t0, b0), t1 = std::max(t1, b1);
                                    px0 = std::min(px0, c0), px1 = std::max(px1, c1), py0 = std::min(py0, d0), py1 = std::max(py1, d1);
                                }
                                boxed = fb_rect(s0, s1, t0, t1, px0, px1, py0, py1, k.wrap_s != 0, k.wrap_t != 0, r.w, r.h, box);
                                if (!boxed) box = {0, 0, r.w, r.h};
                            }
                        }
                        if (!swap) {
                            const int dz = prof::detail_on() ? prof::begin(prof::kGpuRepCopy) : -1;  // (M41)
                            vk::copy_image(r.vc, box[0], box[1], c.img, box[0], box[1], box[2] - box[0], box[3] - box[1], VK_IMAGE_ASPECT_COLOR_BIT,
                                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                            prof::end(dz);
                            ++g_fb_box_st[boxed ? 0 : 1];
                        }
                        if (boxed) g_fb_box_st[3] += static_cast<uint64_t>(box[2] - box[0]) * static_cast<uint64_t>(box[3] - box[1]);
                        g_fbc.on = perf_fb_box() != 0;
                        g_fbc.fbp = fbp, g_fbc.w = r.w, g_fbc.h = r.h;
                        g_fbc.rects.assign(1, box);
                        g_fbc.misses = 0;
                        fb_done = true;
                    }
                    vk::set_scissor(true, k.sc[0], k.sc[1], k.sc[2], k.sc[3]);
                    cur = k;
                    cur_sid = kNoSid;
                    applied = k;
                    dirty = false;
                    have = !alone;
                } else {
                if (chg(&Key::fbmsk)) glColorMask((k.fbmsk & 0xffu) != 0xffu, (k.fbmsk & 0xff00u) != 0xff00u, (k.fbmsk & 0xff0000u) != 0xff0000u, (k.fbmsk & 0xff000000u) != 0xff000000u);
                if (from_rt && feedback) {  // the copy of the target, made now (the run's primitives read it)
                    const RenderTarget& r = g_rt[fbp];
                    const RtRead& c = rt_read_copy(fbp, r);
                    glDisable(GL_SCISSOR_TEST);
                    glBindFramebuffer(GL_READ_FRAMEBUFFER, r.fbo);
                    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, c.fbo);
                    glBlitFramebuffer(0, 0, r.w, r.h, 0, 0, r.w, r.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                    glBindFramebuffer(GL_FRAMEBUFFER, r.fbo);
                    glEnable(GL_SCISSOR_TEST);
                }
                if (tme) {
                    if (chg(&Key::tex) || chg(&Key::lin) || chg(&Key::wrap_s) || chg(&Key::wrap_t)) {
                        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(k.tex));
                        const bool lin = k.lin != 0;
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, lin ? GL_LINEAR : GL_NEAREST);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lin ? GL_LINEAR : GL_NEAREST);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, k.wrap_s ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, k.wrap_t ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                    }
                    // the mip levels the pixels may pick (their own filter: MMIN's level filter)
                    if (p.mip_n > 0 && (chg(&Key::mip_n) || chg(&Key::lin_min) || chg(&Key::wrap_s) || chg(&Key::wrap_t) || dirty || k.mip_id[0] != applied.mip_id[0] || k.mip_id[1] != applied.mip_id[1] || k.mip_id[2] != applied.mip_id[2])) {
                        const bool lin_min = k.lin_min != 0;
                        for (int m = 0; m < p.mip_n; ++m) {
                            glActiveTexture(GL_TEXTURE2 + m);
                            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(k.mip_id[m]));
                            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, lin_min ? GL_LINEAR : GL_NEAREST);
                            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lin_min ? GL_LINEAR : GL_NEAREST);
                            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, k.wrap_s ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, k.wrap_t ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                        }
                        glActiveTexture(GL_TEXTURE0);
                    }
                }
                if (chg(&Key::blend) || chg(&Key::count) || chg(&Key::alpha) || chg(&Key::to_rt)) {
                    if (count != 0) count_state(count);
                    else blend_state(st, to_rt);
                }
                if (chg(&Key::ztest) || chg(&Key::ztst) || chg(&Key::zwrite)) {
                    if (ztest) {
                        glEnable(GL_DEPTH_TEST);
                        glDepthFunc(ztst == 0 ? GL_NEVER : ztst == 1 ? GL_ALWAYS : ztst == 2 ? GL_LEQUAL : GL_LESS);  // (ALWAYS: a render target's)
                        glDepthMask(k.zwrite ? GL_TRUE : GL_FALSE);
                    } else {
                        glDisable(GL_DEPTH_TEST);
                        glDepthMask(GL_FALSE);
                    }
                }
                if (dirty || std::memcmp(k.sc, applied.sc, sizeof k.sc) != 0) glScissor(k.sc[0], k.sc[1], k.sc[2], k.sc[3]);
                batch_mode = k.lines ? GL_LINES : GL_TRIANGLES;
                cur = k;
                cur_sid = kNoSid;
                applied = k;
                dirty = false;
                have = !alone;
                }
            }
            if (vkon && from_rt && feedback && !fb_done && g_fbc.on && g_fbc.fbp == fbp) {
                // (M53) a later primitive of the run: the whole target copied unless the run's copy holds its box (the run not drawn yet: the
                // target as the run found it, as the whole copy at its start held it); then the run's copy is whole
                RenderTarget& r = g_rt[fbp];
                std::array<int, 4> box{0, 0, r.w, r.h};
                float s0, s1, t0, t1, px0, px1, py0, py1;
                if (!(hb == nullptr && !verts.empty() && g_fbc.w == r.w && g_fbc.h == r.h && fb_box_of(r.w, r.h, s0, s1, t0, t1, px0, px1, py0, py1) &&
                      fb_rect(s0, s1, t0, t1, px0, px1, py0, py1, k.wrap_s != 0, k.wrap_t != 0, r.w, r.h, box)))
                    box = {0, 0, r.w, r.h};
                bool held = false;
                for (const auto& h : g_fbc.rects) held = held || (box[0] >= h[0] && box[1] >= h[1] && box[2] <= h[2] && box[3] <= h[3]);
                if (!held && g_fbc.rects.size() == 1 && g_fbc.misses < 2) {  // (the box of the copy and this one's, copied again whole: the target is as the run found it)
                    const auto& h = g_fbc.rects[0];
                    box = {std::min(box[0], h[0]), std::min(box[1], h[1]), std::max(box[2], h[2]), std::max(box[3], h[3])};
                } else {
                    box = {0, 0, r.w, r.h};
                }
                if (!held) {
                    ++g_fbc.misses;
                    RtRead& c = const_cast<RtRead&>(rt_read_copy(fbp, r));
                    const int dz = prof::detail_on() ? prof::begin(prof::kGpuRepCopy) : -1;
                    vk::copy_image(r.vc, box[0], box[1], c.img, box[0], box[1], box[2] - box[0], box[3] - box[1], VK_IMAGE_ASPECT_COLOR_BIT,
                                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    prof::end(dz);
                    ++g_fb_box_st[box[0] == 0 && box[1] == 0 && box[2] == r.w && box[3] == r.h ? 2 : 4];
                    g_fbc.rects.assign(1, box);
                }
            }
            if (hb != nullptr) {  // the drawer's triangles, drawn in the run with the replica's of this state
                ++g_stat_segs;
                Item it;
                it.host = true;
                it.hb = hb;
                it.seg = si;
                it.drawer = drawer;
                it.prog = drawer->program;
                // (the window depth of the vertices' Z as mk makes it: a render target's 1 - Z / 2^bits, the screen's a + b Z clamped;
                // 0.5 without the Z test)
                it.depth_mode = rt_z ? 2 : ztest ? 1 : 0;
                if (rt_z) {
                    it.dab[0] = static_cast<float>(rt_zs);  // (2^-32, 2^-24, 2^-16: exact)
                } else if (ztest) {  // (a and b as two floats each, high and low parts: the GL loader here has no double uniforms)
                    const float ah = static_cast<float>(depth->a), bh = static_cast<float>(depth->b);
                    it.dab[0] = ah;
                    it.dab[1] = static_cast<float>(depth->a - static_cast<double>(ah));
                    it.dab[2] = bh;
                    it.dab[3] = static_cast<float>(depth->b - static_cast<double>(bh));
                }
                items.push_back(it);
                continue;
            }
            if (!items.empty() && !items.back().host) items.back().count += verts.size();
            else {
                Item it;
                it.first = batch.size();
                it.count = verts.size();
                items.push_back(it);
            }
            batch.insert(batch.end(), verts.begin(), verts.end());
            if (chk_on) chk.drawn = true, chk.k = k, chk.v = verts;
            if (alone) close_batch();
        }
    }
    close_batch();
    if (P != nullptr) {  // (M45) every chunk made (the threads done with the list) before the list may go
        if (chk_on) prep_check();
        for (size_t ch = 0; ch < pnc; ++ch) prep_wait(*P, pgen, ch);
        static uint64_t s_n[3] = {0, 0, 0}, s_keys = 0, s_calls = 0, s_rtn = 0, s_mip = 0;
        static const bool s_pstats = std::getenv("RAC3_FRAME_PROF") != nullptr;
        if (s_pstats) {
            for (int i = 0; i < 3; ++i) s_n[i] += prep_n[i];
            s_keys += prep_keys;
            s_rtn += prep_rtn;
            s_mip += prep_mip;
            if (++s_calls == 120) {
                std::printf("[prof] gs replica prep per frame (M45): %.0f primitives drawn from their records, %.0f skipped, %.0f by the loop's own path; "
                            "%.0f into render targets, %.0f mipmapped; %.1f keys set; the loop waited for a chunk %.1f times, %.3f ms\n",
                            s_n[2] / 120.0, s_n[1] / 120.0, s_n[0] / 120.0, s_rtn / 120.0, s_mip / 120.0, s_keys / 120.0, P->waits / 120.0, P->wait_ms / 120.0);
                s_n[0] = s_n[1] = s_n[2] = s_keys = s_calls = s_rtn = s_mip = 0;
                P->waits = 0;
                P->wait_ms = 0;
            }
        }
    }
    if (flake_on() && !vkon && g_flake.mark >= 0) flake_prims(prims, static_cast<size_t>(g_flake.mark) + 1, prim_end);  // (M44, testing)
    if (zre != nullptr) zread_try(prim_end);  // (M42: past the frame's last primitive)
    if (!vkon && cur_prog != g_prog) glUseProgram(g_prog);
    ++g_draw_calls;
    static const bool s_stats = std::getenv("RAC3_FRAME_PROF") != nullptr;
    if (s_stats) {
        g_stat_prims += prims.size();
        static Gs::TexStats ts;
        {
            const Gs::TexStats t = tex != nullptr ? *tex : gs.take_tex_stats();
            ts.lookups += t.lookups, ts.decodes += t.decodes, ts.texels += t.texels, ts.upload_px += t.upload_px;
            ts.upload_chg += t.upload_chg, ts.upload_skip += t.upload_skip, ts.remakes += t.remakes, ts.recycled += t.recycled, ts.copied += t.copied;
        }
        if (++g_stat_calls == 120) {
            std::printf("[prof] gs textures per frame: %.0f lookups, %.1f decodes, %.0f texels decoded, %.0f pixels uploaded, %.1f GL uploads (%.0f texels)\n", ts.lookups / 120.0, ts.decodes / 120.0, ts.texels / 120.0, ts.upload_px / 120.0, g_stat_gl_up / 120.0, g_stat_gl_px / 120.0);
            std::printf("[prof] gs uploads per frame (M37): %.0f pixels changed the memory, %.0f in pieces skipped; %.1f CT32 images remade (%.1f in a kept image), %.0f texels copied\n",
                        ts.upload_chg / 120.0, ts.upload_skip / 120.0, ts.remakes / 120.0, ts.recycled / 120.0, ts.copied / 120.0);
            ts = Gs::TexStats{};
            g_stat_gl_up = g_stat_gl_px = 0;
            std::printf("[prof] gs_draw per frame: %.0f primitives, %.0f draws, %.1f batch segments (%.1f not drawn), %.1f stale textures, whole draw() %.2f ms cpu\n", static_cast<double>(g_stat_prims) / 120.0, static_cast<double>(g_stat_draws) / 120.0, static_cast<double>(g_stat_segs) / 120.0, static_cast<double>(g_stat_seg_skip) / 120.0, static_cast<double>(g_stat_stale) / 120.0, g_stat_draw_ms / 120.0);
            g_stat_segs = g_stat_seg_skip = 0;
            g_stat_stale = 0; g_stat_draw_ms = 0;
            g_stat_calls = g_stat_prims = g_stat_draws = 0;
        }
    }
    if (vkon) {  // (M23: the frame's own target bound again, the scissor off)
        vk_bind(-1);
        vk::set_viewport(v.x, v.y, v.w, v.h);
        vk::set_scissor(false);
        static uint64_t s_said = 0;
        if (g_vk_skipped_batches != s_said && s_said == 0)
            std::fprintf(stderr, "[gs_draw] Vulkan: the batch MRP's batches (type 9) are not drawn (OpenGL's drawers)\n");
        s_said = g_vk_skipped_batches;
        g_stat_draw_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - draw_t0).count();
        return;
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (cur_rt != -1) glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(screen_fbo));
    glViewport(v.x, v.y, v.w, v.h);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(static_cast<GLenum>(depth_func));
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
    g_stat_draw_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - draw_t0).count();
}

}  // namespace
}  // namespace rac3::gs
