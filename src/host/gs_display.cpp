#include <host/gs_display.h>
#include <host/menu_screen.h>
#include <game/level_map.h>

#include <enhance/graphics.h>
#include <render/view_widen.h>
#include <render/hud_wide.h>
#include <render/view_lod.h>

#include <bit>
#include <cmath>

#include <host/frame_pipe.h>
#include <mrp/mrp_batch.h>
#include <render/mrp_world_renderer.h>
#include <render/mrp_world_scene.h>
#include <platform/platform.h>
#include <profiler/host_profiler.h>
#include <mrp/mrp_prof.h>
#include <runtime/gs/gs_draw.h>
#include <runtime/gs/gs_draw_vk.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/vk/vk_shaders.h>
#include <runtime/gs/gs_store.h>
#include <runtime/ipu/movie_hw.h>
#include <runtime/ee/ps2_fpu.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_hw_observe.h>
#include <runtime/kernel/ee_memory.h>

#include <glad/glad.h>

#include <chrono>
#include <algorithm>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <type_traits>
#include <vector>

namespace rac3::host {

namespace {

uint32_t bits(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

// the frame shown: the circuit PMODE enables (2 before 1, as the game's libgraph sets them), its frame buffer and size
struct Display {
    uint32_t fbp = 0, fbw = 0, psm = 0;
    int w = 640, h = 448;
};
Display display() {
    const uint64_t pmode = hw_gs_priv(0x0000);
    const bool en2 = (pmode & 2) != 0;
    const uint64_t dispfb = hw_gs_priv(en2 ? 0x0090 : 0x0070), disp = hw_gs_priv(en2 ? 0x00a0 : 0x0080);
    Display d;
    d.fbp = bits(dispfb, 0, 9);
    d.fbw = bits(dispfb, 9, 6);
    d.psm = bits(dispfb, 15, 5);
    const uint32_t magh = bits(disp, 23, 4) + 1, dw = bits(disp, 32, 12) + 1, dh = bits(disp, 44, 11) + 1;
    if (disp != 0) {
        d.w = static_cast<int>(dw / magh);
        d.h = static_cast<int>(dh);
    }
    return d;
}

// the frame's picture an IMAGE transfer put back (a type-7 primitive): a full-frame textured quad
GLuint g_pic_prog = 0, g_pic_tex = 0, g_pic_vao = 0;
Display g_drawn;  // (the display of the frame being drawn: its registers as the frame's update left them)
void picture_scaled(const gs::TexImage& img, const gs::Viewport& vp, float sx, float sy);
gs::Viewport frame_viewport(const Display& d, int win_w, int win_h);
bool menu_models_shown();
gs::Viewport picture_box(const gs::Viewport& vp, int win_w, int win_h);
void picture(const gs::TexImage& img, const gs::Viewport& vp) {
    const Display d = g_drawn;
    picture_scaled(img, vp, static_cast<float>(d.w) / static_cast<float>(img.w), static_cast<float>(d.h) / static_cast<float>(img.h));
}
// orig: (none) (M23) picture_scaled with Vulkan: the picture's image (made again for another size), a quad over the viewport `vp` of
// the frame's own target, sampled linear at uv * (sx, sy), no blend, no depth
struct PicVk {
    vk::GpuImage img;
    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
};
PicVk g_picvk;
void picture_vk_shutdown() {
    PicVk& p = g_picvk;
    const VkDevice d = vk::device();
    vk::destroy_image_now(p.img);
    if (p.pipe != VK_NULL_HANDLE) vkDestroyPipeline(d, p.pipe, nullptr);
    if (p.layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, p.layout, nullptr);
    if (p.set != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(d, p.set, nullptr);
    if (p.vs != VK_NULL_HANDLE) vkDestroyShaderModule(d, p.vs, nullptr);
    if (p.fs != VK_NULL_HANDLE) vkDestroyShaderModule(d, p.fs, nullptr);
    p = PicVk{};
}
void picture_scaled_vk(const gs::TexImage& img, const gs::Viewport& vp, float sx, float sy) {
    PicVk& p = g_picvk;
    if (p.layout == VK_NULL_HANDLE) {
        vk::register_shutdown_callback(picture_vk_shutdown);
        p.vs = vk::create_shader_module(vk::shaders::kPicVs, sizeof(vk::shaders::kPicVs));
        p.fs = vk::create_shader_module(vk::shaders::kPicFs, sizeof(vk::shaders::kPicFs));
        VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        sci.bindingCount = 1;
        sci.pBindings = &b;
        vkCreateDescriptorSetLayout(vk::device(), &sci, nullptr, &p.set);
        VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8};
        VkPipelineLayoutCreateInfo lci{};
        lci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        lci.setLayoutCount = 1;
        lci.pSetLayouts = &p.set;
        lci.pushConstantRangeCount = 1;
        lci.pPushConstantRanges = &pcr;
        vkCreatePipelineLayout(vk::device(), &lci, nullptr, &p.layout);
    }
    if (img.w <= 0 || img.h <= 0) return;
    if (p.img.image == VK_NULL_HANDLE || p.img.width != static_cast<uint32_t>(img.w) || p.img.height != static_cast<uint32_t>(img.h)) {
        vk::destroy_image(p.img);
        vk::create_image(static_cast<uint32_t>(img.w), static_cast<uint32_t>(img.h), VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                         VK_IMAGE_ASPECT_COLOR_BIT, p.img);
    }
    vk::upload_image_2d(p.img, img.px.data(), img.px.size() * 4);
    gs::vk_unbind();
    if (p.pipe == VK_NULL_HANDLE) {
        vk::GraphicsPipelineDesc d{};
        d.layout = p.layout;
        d.vs = p.vs;
        d.fs = p.fs;
        d.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        d.depth_test = false;
        d.depth_write = false;
        d.blend_enable = false;
        p.pipe = vk::create_graphics_pipeline(d);
    }
    vk::set_viewport(vp.x, vp.y, vp.w, vp.h);
    vk::set_scissor(false);
    gs::vk_ready();
    const VkCommandBuffer cb = vk::cmd();
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipe);
    const VkDescriptorSet set = vk::alloc_descriptor_set(p.set);
    VkDescriptorImageInfo ii{vk::get_sampler(VK_FILTER_LINEAR, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE), p.img.view,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(vk::device(), 1, &w, 0, nullptr);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &set, 0, nullptr);
    const float s2[2] = {sx, sy};
    vkCmdPushConstants(cb, p.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8, s2);
    vkCmdDraw(cb, 4, 1, 0, 0);
}
void picture_scaled(const gs::TexImage& img, const gs::Viewport& vp, float sx, float sy) {
    if (vk::is_active()) {
        picture_scaled_vk(img, vp, sx, sy);
        return;
    }
    if (g_pic_prog == 0) {
        const char* vs = "#version 330 core\nout vec2 uv;\nvoid main(){vec2 p=vec2((gl_VertexID&1)*2-1,(gl_VertexID>>1)*2-1);"
                         "uv=vec2(p.x*0.5+0.5,0.5-p.y*0.5);gl_Position=vec4(p,0,1);}";
        const char* fs = "#version 330 core\nin vec2 uv;\nuniform sampler2D t;\nuniform vec2 s;\nout vec4 c;\n"
                         "void main(){c=vec4(texture(t,uv*s).rgb,1.0);}";
        auto sh = [](GLenum k, const char* src) {
            const GLuint o = glCreateShader(k);
            glShaderSource(o, 1, &src, nullptr);
            glCompileShader(o);
            return o;
        };
        g_pic_prog = glCreateProgram();
        glAttachShader(g_pic_prog, sh(GL_VERTEX_SHADER, vs));
        glAttachShader(g_pic_prog, sh(GL_FRAGMENT_SHADER, fs));
        glLinkProgram(g_pic_prog);
        glGenTextures(1, &g_pic_tex);
        glGenVertexArrays(1, &g_pic_vao);
    }
    glBindTexture(GL_TEXTURE_2D, g_pic_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img.w, img.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.px.data());
    glViewport(vp.x, vp.y, vp.w, vp.h);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(g_pic_prog);
    glUniform1i(glGetUniformLocation(g_pic_prog, "t"), 0);
    glUniform2f(glGetUniformLocation(g_pic_prog, "s"), sx, sy);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(g_pic_vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

double g_sink_ms = 0;


// (testing: the MRP's dual check, gs::g_mrp_dual) the frame drawn four times, each from the render targets and the window as
// the frame starts (gs::rt_snapshot): the batches' primitives alone, the kicks' primitives the batches stand for (Primitive::twin
// 2) then the batches (twin 1); the whole frame with the kicks' primitives, then with the batches (the frame shown). Each pair's
// pictures compared: the window and the render targets (the 3D is drawn into one, shown the next frame); "[mrp dual]" lines,
// "alone" and "frame". RAC3_SHOTS' frames: the targets' pictures of the batches alone written, shot_<n>_rt<page>_{faithful,mrp}.ppm.
// RAC3_MRP_DUAL_SAME=1: the kicks' primitives both times (what differs then is the check's, not the batches')
struct DualStats {
    uint64_t frames = 0, differ = 0, pixels = 0, all_frames = 0, all_differ = 0, all_pixels = 0;
    int max = 0, all_max = 0, notes = 0;
};
DualStats g_dual[2];  // alone, frame
uint64_t g_shown = 0;  // (the frames shown: the host's frame number after this one)

void dual_read(std::vector<uint8_t>& px, int w, int h) {
    px.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
}

void dual_draw(gs::Gs& gs, int win_w, int win_h, float fw, float fh, gs::Viewport vp) {
    const uint64_t shown = g_shown;
    static std::set<uint64_t> shots;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        if (const char* e = std::getenv("RAC3_SHOTS"))
            for (const char* p = e; *p != '\0';) {
                shots.insert(std::strtoull(p, nullptr, 10));
                const char* c = std::strchr(p, ',');
                if (c == nullptr) break;
                p = c + 1;
            }
    }
    gs::rt_snapshot(false);
    for (int pair = 0; pair < 2; ++pair) {
        std::vector<uint8_t> win[2];
        std::map<uint32_t, gs::RtPicture> rt[2];
        for (int k = 0; k < 2; ++k) {
            if (pair + k != 0) {
                gs::rt_snapshot(true);
                glViewport(0, 0, win_w, win_h);
                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            }
            // (RAC3_MRP_DUAL_SAME=1: the kicks' primitives both times, the check's own floor)
            static const bool same = std::getenv("RAC3_MRP_DUAL_SAME") != nullptr;
            vp.twins = pair == 0 ? (k == 0 || same ? 4 : 5) : (k == 0 || same ? 2 : 1);
            gs::draw(gs, win_w, win_h, fw, fh, nullptr, &vp);
            dual_read(win[k], win_w, win_h);
            gs::rt_read(rt[k]);
        }
        uint64_t n = 0;
        int mx = 0;
        auto cmp = [&](const std::vector<uint8_t>& x, const std::vector<uint8_t>& y, size_t step) {
            for (size_t i = 0; i + step <= x.size() && i + step <= y.size(); i += step) {
                int m = 0;
                for (size_t c = 0; c < std::min<size_t>(step, 4); ++c) m = std::max(m, std::abs(static_cast<int>(x[i + c]) - static_cast<int>(y[i + c])));  // (a target's alpha too)
                if (m != 0) ++n;
                mx = std::max(mx, m);
            }
        };
        std::string where;
        cmp(win[0], win[1], 3);
        if (n != 0) where += " window " + std::to_string(n);
        for (const auto& [page, pa] : rt[0]) {
            const auto it = rt[1].find(page);
            if (it == rt[1].end() || it->second.px.size() != pa.px.size()) continue;
            const uint64_t n0 = n;
            cmp(pa.px, it->second.px, 4);
            if (n != n0) where += " target " + std::to_string(page) + " " + std::to_string(n - n0);
            if (pair == 0 && shots.count(shown) != 0)
                for (int k = 0; k < 2; ++k) {
                    const gs::RtPicture& p = k == 0 ? pa : it->second;
                    const std::string path = "shot_" + std::to_string(shown) + "_rt" + std::to_string(page) + (k == 0 ? "_faithful" : "_mrp") + ".ppm";
                    if (FILE* f = std::fopen(path.c_str(), "wb")) {
                        std::fprintf(f, "P6\n%d %d\n255\n", p.w, p.h);
                        for (size_t i = 0; i < p.px.size(); i += 4) std::fwrite(&p.px[i], 1, 3, f);
                        std::fclose(f);
                    }
                }
        }
        DualStats& s = g_dual[pair];
        const char* what = pair == 0 ? "alone" : "frame";
        ++s.frames;
        ++s.all_frames;
        if (n != 0) {
            ++s.differ;
            ++s.all_differ;
            s.pixels += n;
            s.all_pixels += n;
            s.max = std::max(s.max, mx);
            s.all_max = std::max(s.all_max, mx);
            if (s.notes++ < 20)
                std::fprintf(stderr, "[mrp dual] %s, frame %llu: %llu pixels differ, max %d (%s)\n", what, static_cast<unsigned long long>(shown),
                             static_cast<unsigned long long>(n), mx, where.c_str());
        }
        if (s.frames == 120) {
            std::fprintf(stderr, "[mrp dual] %s, frames to %llu: %llu of 120 differ, %llu pixels, max %d (all: %llu of %llu frames, %llu pixels, max %d)\n", what,
                         static_cast<unsigned long long>(shown), static_cast<unsigned long long>(s.differ), static_cast<unsigned long long>(s.pixels), s.max,
                         static_cast<unsigned long long>(s.all_differ), static_cast<unsigned long long>(s.all_frames), static_cast<unsigned long long>(s.all_pixels),
                         s.all_max);
            s.frames = s.differ = s.pixels = 0;
            s.max = 0;
        }
    }
}

void sink_run(int channel, const uint8_t* bytes, size_t n) {
    const auto t0 = std::chrono::steady_clock::now();
    struct Time {  // (RAC3_FRAME_PROF: the time the DMA's data spends in the VIF / VU1 / GS replica, inside the game's update)
        std::chrono::steady_clock::time_point t0;
        ~Time() { g_sink_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }
    } time{t0};
    gs::Gs& gs = gs::gs_global();
    static const bool trace = std::getenv("RAC3_GS_DISPLAY") != nullptr;
    if (trace) std::fprintf(stderr, "[gs] DMA ch%d: %zu bytes\n", channel, n);
    if (channel == 1) gs.vif1_stream(bytes, static_cast<uint32_t>(n));
    else if (channel == 2) gs.gif(bytes, static_cast<uint32_t>(n / 16));
    mrp::prof_sink(channel, n, static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()));
}

// orig: (none) The sink's own thread (gs_display_init's `async`): the DMA transfers' streams, copied as they come (the DMA's
// copy is the game's memory as the transfer reads it), run on the sink's thread in the order sent, while the game's thread goes
// on. The game's thread reads nothing the sink writes - the VU1, the GS replica, the MRP's batches - but where it waits for it
// (sink_drain): the frame taken (gs_display_take / gs_display_frame), a GS -> EE transfer (gs::chain_join), CSR (FINISH).
// (M25) the queue's bytes: grown without being zero-filled first (resize then memcpy: every byte appended is written, the
// padding to 16 never read; std::vector's resize zero-filled them all, a second pass over a frame's chains)
template <class T>
struct NoInitAlloc : std::allocator<T> {
    template <class U>
    struct rebind {
        using other = NoInitAlloc<U>;
    };
    NoInitAlloc() = default;
    template <class U>
    NoInitAlloc(const NoInitAlloc<U>&) noexcept {}
    template <class U>
    void construct(U* p) noexcept {
        ::new (static_cast<void*>(p)) U;
    }
    template <class U, class... A>
    void construct(U* p, A&&... a) {
        ::new (static_cast<void*>(p)) U(std::forward<A>(a)...);
    }
};
using SinkBytes = std::vector<uint8_t, NoInitAlloc<uint8_t>>;
struct AsyncSink {
    std::thread th;
    std::mutex m;
    std::condition_variable cv;
    SinkBytes fill;  // the streams sent, not yet taken: (channel, bytes) 16-byte headers, the data padded to 16
    bool busy = false;          // the thread runs a batch
    bool quit = false;
    std::exception_ptr error;
};
AsyncSink* g_async = nullptr;
constexpr uint64_t kTakeMark = ~0ull;  // (a header's channel: a frame taken, its DisplayFrame's address in the other word)
constexpr uint64_t kDryMark = ~1ull;   // (a header's channel: the next VIF1 stream's dry spans follow, the other word their count)
constexpr uint64_t kHudMark = ~2ull;   // (a header's channel: the next VIF1 stream's HUD spans follow, the other word their count)
constexpr uint64_t kStreamMark = ~3ull;  // (M31: a stream handed over by its buffer, the other word a new'd DmaStreamRef's address)
std::mutex g_take_m;                    // (DisplayFrame::ready)
std::condition_variable g_take_cv;
void take_rest(DisplayFrame& f);

void sink_loop() {
    platform::set_thread_name("rac3-sink");
    platform::place_thread(platform::ThreadKind::Sink);  // (M39: its cores, RAC3_PERF_AFFINITY)
    prof::thread_name("DMA sink thread");
    ps2fpu::enter_ee_rounding();  // (the VU1's ports round as the game's thread)
    AsyncSink& a = *g_async;
    SinkBytes work;
    std::vector<DmaStreamRef> held;  // (M31: the batch's streams handed over, dropped with the batch as its bytes are)
    for (;;) {
        {
            std::unique_lock<std::mutex> lk(a.m);
            a.busy = false;
            a.cv.notify_all();
            a.cv.wait(lk, [&a] { return a.quit || !a.fill.empty(); });
            if (a.fill.empty()) return;
            work.swap(a.fill);
            a.busy = true;
        }
        const prof::Job pj(prof::kWorkerSink);  // (the profiler: the sink's busy time)
        try {
            for (size_t at = 0; at < work.size();) {
                uint64_t head[2];
                std::memcpy(head, work.data() + at, 16);
                if (head[0] == kStreamMark) {  // (M31: a stream by its buffer: sink_stream)
                    DmaStreamRef* r = reinterpret_cast<DmaStreamRef*>(head[1]);
                    held.push_back(std::move(*r));
                    delete r;
                    sink_run(held.back()->ch, held.back()->data(), held.back()->n);
                    at += 16;
                    continue;
                }
                if (head[0] == kTakeMark) {  // (a frame's end: gs_display_take)
                    take_rest(*reinterpret_cast<DisplayFrame*>(head[1]));
                    at += 16;
                    continue;
                }
                if (head[0] == kDryMark) {  // (the world renderer's spans of the next VIF1 stream: gs_display_vif1_dry)
                    std::vector<gs::Gs::DrySpan> spans(static_cast<size_t>(head[1]));
                    if (!spans.empty()) std::memcpy(spans.data(), work.data() + at + 16, spans.size() * sizeof(gs::Gs::DrySpan));
                    gs::gs_global().set_stream_dry(std::move(spans));
                    at += 16 + ((static_cast<size_t>(head[1]) * sizeof(gs::Gs::DrySpan) + 15) & ~size_t{15});
                    continue;
                }
                if (head[0] == kHudMark) {  // (the HUD elements' spans of the next VIF1 stream: gs_display_vif1_hud)
                    std::vector<gs::Gs::HudSpan> spans(static_cast<size_t>(head[1]));
                    if (!spans.empty()) std::memcpy(spans.data(), work.data() + at + 16, spans.size() * sizeof(gs::Gs::HudSpan));
                    gs::gs_global().set_stream_hud(std::move(spans));
                    at += 16 + ((static_cast<size_t>(head[1]) * sizeof(gs::Gs::HudSpan) + 15) & ~size_t{15});
                    continue;
                }
                sink_run(static_cast<int>(head[0]), work.data() + at + 16, static_cast<size_t>(head[1]));
                at += 16 + ((static_cast<size_t>(head[1]) + 15) & ~size_t{15});
            }
        } catch (...) {
            const std::lock_guard<std::mutex> lk(a.m);
            a.error = std::current_exception();
        }
        work.clear();
        held.clear();
    }
}

void sink(int channel, const uint8_t* bytes, size_t n) {
    if (g_async == nullptr) {
        sink_run(channel, bytes, n);
        return;
    }
    AsyncSink& a = *g_async;
    bool wake = false;
    {
        const std::lock_guard<std::mutex> lk(a.m);
        const size_t at = a.fill.size();
        wake = at == 0;
        a.fill.resize(at + 16 + ((n + 15) & ~size_t{15}));
        const uint64_t head[2] = {static_cast<uint64_t>(channel), static_cast<uint64_t>(n)};
        std::memcpy(a.fill.data() + at, head, 16);
        std::memcpy(a.fill.data() + at + 16, bytes, n);
    }
    if (wake) a.cv.notify_all();
}

// orig: (none) (M31, RAC3_PERF_SINK_HANDOFF) a stream handed over by its buffer (ee_hw_observe.h): queued by reference, in the order
// of the streams copied (sink), run from that buffer on the sink's thread
void sink_stream(DmaStreamRef st) {
    if (g_async == nullptr) {
        sink_run(st->ch, st->data(), st->n);
        return;
    }
    AsyncSink& a = *g_async;
    auto* r = new DmaStreamRef(std::move(st));
    bool wake = false;
    {
        const std::lock_guard<std::mutex> lk(a.m);
        const size_t at = a.fill.size();
        wake = at == 0;
        a.fill.resize(at + 16);
        const uint64_t head[2] = {kStreamMark, reinterpret_cast<uint64_t>(r)};
        std::memcpy(a.fill.data() + at, head, 16);
    }
    if (wake) a.cv.notify_all();
}

}  // namespace

// orig: (none) (M8, the HUD's side elements, on the game's thread) the next VIF1 stream's HUD spans, in the sink's order
void gs_display_vif1_hud(const std::vector<gs::Gs::HudSpan>& spans) {
    static_assert(sizeof(gs::Gs::HudSpan) == 16);
    if (g_async == nullptr) {
        gs::gs_global().set_stream_hud(spans);
        return;
    }
    AsyncSink& a = *g_async;
    bool wake = false;
    {
        const std::lock_guard<std::mutex> lk(a.m);
        const size_t at = a.fill.size();
        wake = at == 0;
        const size_t body = (spans.size() * sizeof(gs::Gs::HudSpan) + 15) & ~size_t{15};
        a.fill.resize(at + 16 + body);
        const uint64_t head[2] = {kHudMark, static_cast<uint64_t>(spans.size())};
        std::memcpy(a.fill.data() + at, head, 16);
        if (!spans.empty()) std::memcpy(a.fill.data() + at + 16, spans.data(), spans.size() * sizeof(gs::Gs::HudSpan));
    }
    if (wake) a.cv.notify_all();
}

// orig: (none) (the world renderer, on the game's thread) the next VIF1 stream's dry spans, in the sink's order
void gs_display_vif1_dry(const std::vector<gs::Gs::DrySpan>& spans) {
    static_assert(std::is_trivially_copyable_v<gs::Gs::DrySpan>);  // (copied as bytes into the sink's queue, its own size)
    if (g_async == nullptr) {
        gs::gs_global().set_stream_dry(spans);
        return;
    }
    AsyncSink& a = *g_async;
    bool wake = false;
    {
        const std::lock_guard<std::mutex> lk(a.m);
        const size_t at = a.fill.size();
        wake = at == 0;
        const size_t body = (spans.size() * sizeof(gs::Gs::DrySpan) + 15) & ~size_t{15};
        a.fill.resize(at + 16 + body);
        const uint64_t head[2] = {kDryMark, static_cast<uint64_t>(spans.size())};
        std::memcpy(a.fill.data() + at, head, 16);
        if (!spans.empty()) std::memcpy(a.fill.data() + at + 16, spans.data(), spans.size() * sizeof(gs::Gs::DrySpan));
    }
    if (wake) a.cv.notify_all();
}

namespace {
// orig: (none) the game's thread waits for the sink's thread to be done with what was sent
double g_drain_ms = 0;  // (RAC3_FRAME_PROF: the game's thread's waits for the sink's)
int g_drains = 0;
void sink_drain() {
    if (g_async == nullptr) return;
    AsyncSink& a = *g_async;
    std::unique_lock<std::mutex> lk(a.m);
    if (!a.fill.empty() || a.busy) {
        RAC3_PROF_ZONE(kSinkDrain);
        const auto t0 = std::chrono::steady_clock::now();
        a.cv.wait(lk, [&a] { return a.fill.empty() && !a.busy; });
        g_drain_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        ++g_drains;
    }
    if (a.error) {
        std::exception_ptr e = a.error;
        a.error = nullptr;
        lk.unlock();
        std::rethrow_exception(e);
    }
}

// orig: (none) the store hook (gs_store.h): the game reads the GS's memory at block `bp`. The frame's 3D is drawn into a
// frame buffer the host keeps as a render target (gs_draw.h: in level 1 page 244, block 7808, copied to the display's
// page 0), whose pixels the replica's memory does not hold: the target that holds `bp` is written there first, as the
// host drew it (the last frame shown), once per frame shown, and the target becomes the replica's picture area (an IMAGE
// transfer there replaces the target's picture, until a frame shown puts nothing back there). The pause menu stores that buffer (0x47a6e0 -> 0x4c23c8) and puts it
// back each frame, darkened, as its background (0x47ac60 -> 0x4c2488).
int g_pic_page = -1;    // the render target that is the replica's picture area (-1: none)
int g_pic_grace = 0;    // frames shown it stays without a picture put back there

// (M42) RAC3_PERF_READ_EARLY=1 (off by default: no gain measured - the reads' last writer is late in the frame): the game's GS reads of
// the frame before - the Z hook's and the store hook's targets' sizes - served inside the frame's drawing once nothing later in it can
// change what they read (gs_draw.h set_zread_early); 0 at the frame's end as before; 2 (testing) read there too, kept, and read again at
// the frame's end - the two compared (a summary at exit), the game given the end's
int zread_early_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_READ_EARLY");
        return e == nullptr ? 0 : std::atoi(e);
    }();
    return m;
}
struct ZCheck {
    std::mutex m;
    uint64_t compared = 0, differ = 0;
} g_zchk;
// (M42) RAC3_PERF_STORE_LAZY: the targets' sizes read at a frame's first store, a target's pixels only when a store falls in it (level
// 26's lens flare stores its Z buffer every frame: the colour of every target was read back for it, 27 ms a frame with the GPU's wait,
// for nothing). The same answers: within a game frame the host's thread draws nothing between the reads (it serves them from
// game_thread_wait). =0 every target's pixels at the first store as before; =2 (testing) both, the sizes and the pixels compared
int store_lazy_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_STORE_LAZY");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
struct StoreLazy {
    std::mutex m;
    uint64_t frames = 0, pages = 0, compared = 0, differ = 0;
} g_slz;
void store_lazy_report() {
    if (g_slz.frames == 0) return;
    std::fprintf(stderr, "[perf] the store hook's targets (M42, RAC3_PERF_STORE_LAZY=%d): %llu frames' first stores, %llu targets' pixels read for a store in them",
                 store_lazy_mode(), static_cast<unsigned long long>(g_slz.frames), static_cast<unsigned long long>(g_slz.pages));
    if (store_lazy_mode() == 2) std::fprintf(stderr, "; the check: %llu compared, %llu differ", static_cast<unsigned long long>(g_slz.compared), static_cast<unsigned long long>(g_slz.differ));
    std::fprintf(stderr, "\n");
}

void store_hook(uint32_t bp, uint32_t, uint32_t) {
    // the targets' pictures read once per frame shown; each band of 32 rows (a row of CT32 pages) written once, when a store
    // first reads it: only the rows the game stores (level 1's buffer is 416 rows, the memory below them holds textures)
    static uint64_t read_at = ~0ull;
    static std::map<uint32_t, gs::RtPicture> rts;
    static std::set<std::pair<uint32_t, uint32_t>> bands;
    const int lazy = store_lazy_mode();
    if (read_at != g_shown) {
        rts.clear();
        bands.clear();
        if (lazy == 0) gl_call([] { gs::rt_read(rts); });  // (the pipelined frame: on the GL's thread, the frame before drawn)
        else {  // (M42: their sizes - served inside the frame's drawing once no primitive left may make or remake a target, gl_call_z)
            std::map<uint32_t, gs::RtPicture> early;
            bool had2 = false;
            gl_call_z(kZReadSizes, [&](int phase) {
                if (phase == 2) had2 = true, gs::rt_read(early, false, -1);
                else gs::rt_read(rts, false, -1);
            });
            if (had2) {  // (the read-early check: the sizes read there against the frame end's)
                bool same = early.size() == rts.size();
                for (const auto& [pg, p] : early) {
                    const auto it = rts.find(pg);
                    same = same && it != rts.end() && it->second.w == p.w && it->second.h == p.h;
                }
                const std::lock_guard<std::mutex> lk(g_zchk.m);
                ++g_zchk.compared;
                if (!same) ++g_zchk.differ;
            }
        }
        read_at = g_shown;
        if (lazy == 2) {  // (the check: every target's sizes against the full read's)
            std::map<uint32_t, gs::RtPicture> all;
            gl_call([&all] { gs::rt_read(all); });
            bool same = all.size() == rts.size();
            for (const auto& [pg, p] : all) {
                const auto it = rts.find(pg);
                same = same && it != rts.end() && it->second.w == p.w && it->second.h == p.h;
            }
            ++g_slz.compared;
            if (!same) ++g_slz.differ;
        }
        if (lazy != 0) ++g_slz.frames;
    }
    for (auto& [page, pic] : rts) {
        if (pic.w <= 0 || pic.h <= 0 || pic.w % 64 != 0) continue;
        const uint32_t base = page * 32, bw = static_cast<uint32_t>(pic.w) / 64;
        if (bp < base || bp >= base + bw * 32 * static_cast<uint32_t>((pic.h + 31) / 32)) continue;
        const uint32_t band = (bp - base) / 32 / bw, rows = std::min(32u, static_cast<uint32_t>(pic.h) - band * 32);
        if (!bands.insert({page, band}).second) return;
        if (lazy != 0 && pic.px.empty()) {  // (M42: this target's pixels, now; the check: against the full read's)
            std::map<uint32_t, gs::RtPicture> one;
            const uint32_t pg = page;
            gl_call([&one, pg] { gs::rt_read(one, true, static_cast<int>(pg)); });
            const auto it = one.find(page);
            if (it != one.end() && it->second.w == pic.w && it->second.h == pic.h) pic.px = std::move(it->second.px);
            else pic.px.assign(static_cast<size_t>(pic.w) * static_cast<size_t>(pic.h) * 4, 0);
            ++g_slz.pages;
            if (lazy == 2) {
                std::map<uint32_t, gs::RtPicture> all;
                gl_call([&all] { gs::rt_read(all); });
                const auto a = all.find(page);
                ++g_slz.compared;
                if (a == all.end() || a->second.px != pic.px) ++g_slz.differ;
            }
        }
        std::vector<uint32_t> px(static_cast<size_t>(pic.w) * rows);  // (RGBA bytes: CT32's R | G << 8 | B << 16 | A << 24, rows from row 0)
        std::memcpy(px.data(), pic.px.data() + static_cast<size_t>(band) * 32 * static_cast<size_t>(pic.w) * 4, px.size() * 4);
        gs::Gs& gs = gs::gs_global();
        gs.write_ct32_rect(base + band * bw * 32, bw, static_cast<uint32_t>(pic.w), rows, px.data());
        // (what the game puts back there: the target's picture, as far as the rows written)
        uint32_t h = 0;
        for (const auto& [pg, bd] : bands)
            if (pg == page) h = std::max(h, std::min((bd + 1) * 32, static_cast<uint32_t>(pic.h)));
        gs.set_picture_area(base, bw, h);
        g_pic_page = static_cast<int>(page);
        g_pic_grace = 2;
        static const bool trace = std::getenv("RAC3_GS_STORE_TRACE") != nullptr;
        if (trace) std::fprintf(stderr, "[gs store] render target page %u (%dx%d): rows %u.. written into the memory\n", page, pic.w, pic.h, band * 32);
        return;
    }
}

void zread_report() {
    const ZReadStats o = zread_stats(0);
    if (o.other != 0)
        std::fprintf(stderr, "[perf] the other GL calls (M42: the store hook's colour reads): %llu asked, ask to serve %.2f ms on average, the serve %.2f ms\n",
                     static_cast<unsigned long long>(o.other), o.other_wait_ms / static_cast<double>(o.other), o.other_serve_ms / static_cast<double>(o.other));
    for (int k = 0; k < 2; ++k) {
        const ZReadStats z = zread_stats(k);
        if (z.asked == 0) continue;
        std::fprintf(stderr, "[perf] the %s (M42, RAC3_PERF_READ_EARLY=%d): %llu asked, %llu served inside the frame's drawing, %llu read there by the check; "
                             "ask to serve %.2f ms on average (the early ones %.2f), the serve %.2f ms\n",
                     k == 0 ? "Z reads" : "targets' sizes reads", zread_early_mode(), static_cast<unsigned long long>(z.asked), static_cast<unsigned long long>(z.early),
                     static_cast<unsigned long long>(z.held), z.wait_ms / static_cast<double>(z.asked), z.early != 0 ? z.early_wait_ms / static_cast<double>(z.early) : 0.0,
                     z.serve_ms / static_cast<double>(z.asked));
    }
    if (zread_early_mode() == 2)
        std::fprintf(stderr, "[perf] the read-early check (M42): %llu compared, %llu differ\n", static_cast<unsigned long long>(g_zchk.compared), static_cast<unsigned long long>(g_zchk.differ));
}
// (M52, RAC3_PERF_ZREAD_COPY) the Z read waiting's area: written by the game's thread before its request (gl_call_z publishes it), read
// by the host's drawing while that request waits (gs_draw.h ZReadCopy)
struct ZRegion {
    uint32_t zbp = 0;
    int x = 0, y = 0, w = 0, h = 0;
} g_zregion;
bool zread_region(uint32_t& zbp, int& x, int& y, int& w, int& h) {
    if (zread_block() == kZReadSizes) return false;
    zbp = g_zregion.zbp, x = g_zregion.x, y = g_zregion.y, w = g_zregion.w, h = g_zregion.h;
    return true;
}
const gs::ZReadCopy g_zcp_hooks{&zread_live, &zread_region};
// orig: (none) the read through the game's thread's request (gl_call_z): phase 0 / 1 into `out`, 2 the check's into a copy, compared
bool z_read(uint32_t zbp, int x, int y, int w, int h, std::vector<uint32_t>& out) {
    bool ok = false, ok2 = false, had2 = false;
    std::vector<uint32_t> early;
    g_zregion = {zbp, x, y, w, h};  // (M52)
    gl_call_z(zbp, [&](int phase) {
        if (phase == 2) {
            had2 = true;
            ok2 = gs::rt_read_z(zbp, x, y, w, h, early);
            return;
        }
        ok = gs::rt_read_z(zbp, x, y, w, h, out);
    });
    if (had2) {
        const std::lock_guard<std::mutex> lk(g_zchk.m);
        ++g_zchk.compared;
        if (ok != ok2 || (ok && out != early)) ++g_zchk.differ;
    }
    return ok;
}
void zread_serve(uint64_t serial) {
    prof::split_gap(true);  // (the GPU's idle while the read is taken and the drawing goes on: not its work)
    zread_serve_early(serial, zread_early_mode() == 2);
    prof::split_gap(false);
}
const gs::ZReadEarly g_zre_hooks{&zread_live, &zread_block, &zread_serve};

// orig: (none) the Z hook (gs_store.h): the Z buffer at block `bp` as the host drew it (the frame before, as the store hook's
// pictures): the depth buffer of the render target drawn with that ZBUF, mapped back to GS Z (gs_draw.h rt_read_z)
bool store_z_hook(uint32_t bp, uint32_t x, uint32_t y, uint32_t w, uint32_t h, std::vector<uint32_t>& z) {
    if (bp % 32 != 0) return false;
    bool ok = false;
    float sx = 1.0f, sy = 1.0f;
    if (mrpw::view_picture_scale(sx, sy) && w != 0 && h != 0) {
        // (M7: the picture drawn in the widened view) the game asks for its 4:3 frame's pixels (its occlusion queries, 0x405580: the
        // lens flare's): each read where the widened picture has that point, about the screen's centre (0x1e7790's: 256, 208), the
        // nearest pixel. The answer is the widened picture's, not the 4:3 one's: settings.md "The game's state in a widened view".
        const float cx = std::bit_cast<float>(ee_read<uint32_t>(LV(0x001e7790))) / 4.0f, cy = std::bit_cast<float>(ee_read<uint32_t>(LV(0x001e7794))) / 4.0f;
        auto mx = [&](uint32_t i) { return static_cast<int>(std::floor(cx + (static_cast<float>(x + i) + 0.5f - cx) / sx)); };
        auto my = [&](uint32_t j) { return static_cast<int>(std::floor(cy + (static_cast<float>(y + j) + 0.5f - cy) / sy)); };
        const int bx0 = mx(0), bx1 = mx(w - 1) + 1, by0 = my(0), by1 = my(h - 1) + 1;
        std::vector<uint32_t> at;
        ok = z_read(bp / 32, bx0, by0, bx1 - bx0, by1 - by0, at);  // (M42: gl_call's, or early)
        if (ok) {
            z.assign(static_cast<size_t>(w) * h, 0u);
            for (uint32_t j = 0; j < h; ++j)
                for (uint32_t i = 0; i < w; ++i)
                    z[static_cast<size_t>(j) * w + i] = at[static_cast<size_t>(my(j) - by0) * static_cast<size_t>(bx1 - bx0) + static_cast<size_t>(mx(i) - bx0)];
        }
    } else {
        ok = z_read(bp / 32, static_cast<int>(x), static_cast<int>(y), static_cast<int>(w), static_cast<int>(h), z);  // (M42)
    }
    static const bool trace = std::getenv("RAC3_GS_STORE_TRACE") != nullptr;
    if (trace) {
        uint32_t lo = ~0u, hi = 0, zero = 0;
        for (uint32_t v : z) lo = std::min(lo, v), hi = std::max(hi, v), zero += v == 0;
        std::fprintf(stderr, "[gs store] frame %llu: Z at block %u %u,%u %ux%u: %s, %u of %zu at 0, %u..%u\n", static_cast<unsigned long long>(g_shown), bp, x, y, w,
                     h, ok ? "read" : "none", zero, z.size(), lo, hi);
    }
    return ok;
}

}  // namespace

double gs_display_sink_ms() {
    const double v = g_sink_ms;
    g_sink_ms = 0;
    return v;
}

// orig: (none)
double gs_display_drain_ms(int* waits) {
    const double v = g_drain_ms;
    if (waits != nullptr) *waits = g_drains;
    g_drain_ms = 0;
    g_drains = 0;
    return v;
}

void gs_display_init(bool async_sink) {
    gs::draw_init();
    hw_set_dma_sink(sink);
    hw_set_dma_stream_sink(sink, sink_stream);  // (M31: the walk's streams by their buffers)
    if (async_sink) {  // (the sink's own thread, AsyncSink)
        g_async = new AsyncSink;
        g_async->th = std::thread(sink_loop);
        gs::set_join_hook(sink_drain);
        g_gs_priv_sync = sink_drain;
    }
    hw_set_gs_readback(gs::store_image_read);
    gs::set_store_image_hook(store_hook);
    // (testing, RAC3_GS_STORE_Z=0: no Z hook, a Z format's transfer reads 0 as before)
    const char* sz = std::getenv("RAC3_GS_STORE_Z");
    if (sz == nullptr || std::strcmp(sz, "0") != 0) gs::set_store_z_hook(store_z_hook);
    std::atexit(zread_report);  // (M42)
    std::atexit(gs::zread_copy_report);  // (M52)
    std::atexit(store_lazy_report);
}

// orig: (none)
void gs_display_sync() { sink_drain(); }

// orig: (none)
void gs_display_stop() {
    if (g_async == nullptr) return;
    sink_drain();
    {
        const std::lock_guard<std::mutex> lk(g_async->m);
        g_async->quit = true;
    }
    g_async->cv.notify_all();
    g_async->th.join();
    gs::set_join_hook(nullptr);
    g_gs_priv_sync = nullptr;
    delete g_async;
    g_async = nullptr;
}

// orig: (none) Submit a separate display list. The game packet stays
// immutable for the pause picture restore, GS accounting and redraws.
static void draw_menu(const MenuFrame& menu, const std::vector<gs::Primitive>& source, int win_w, int win_h, const Display& d, bool own_models) {
    if (win_w <= 0 || win_h <= 0) return;
    const uint64_t frame = d.fbp | (uint64_t(d.fbw) << 16) | (uint64_t(d.psm) << 24);
    {
        gs::Viewport gvp = frame_viewport(d, win_w, win_h);
        gvp.vu_flat = own_models && gvp.xscale < 1.0f;
        // Only the frame's own copy of the paused picture: the game's menu art goes into the picture's buffer (another page) and,
        // drawn there, would be copied out again next frame. Left undrawn, that buffer keeps the scene as the pause found it.
        std::vector<gs::Primitive> shown;
        for (const gs::Primitive& p : source)
            if ((p.st.frame & 0x1ff) == d.fbp) shown.push_back(p);
        gs::draw(gs::gs_global(), shown, false, {}, win_w, win_h, static_cast<float>(d.w), static_cast<float>(d.h), nullptr, &gvp);
    }
    std::vector<gs::Primitive> packet;
    packet.reserve(4608);
    options::Screen screen(menu, packet, win_w, win_h, d.w, d.h, frame);
    screen.draw(source);
    options::remaster(packet, *menu.font, win_h, true);
    gs::Viewport vp{};
    vp.w = win_w;
    vp.h = win_h;
    vp.screen_fbp = d.fbp;
    vp.screen_fbw = d.fbw;
    vp.screen_psm = d.psm;
    if (menu.independent) vp.xscale_3d = (4.f / 3.f) * win_h / win_w;
    gs::draw(gs::gs_global(), packet, false, {}, win_w, win_h, static_cast<float>(d.w), static_cast<float>(d.h), nullptr, &vp);
}

void gs_display_frame(int win_w, int win_h) {
    auto menu = options::take();
    sink_drain();
    ++g_shown;
    mrp::frame_end();  // (the MRP's templates' clock; take_rest's frame_words_cut the same)
    gs::Gs& gs = gs::gs_global();
    const Display d = display();
    g_drawn = d;
    static const bool trace = std::getenv("RAC3_GS_DISPLAY") != nullptr;  // testing: the display's registers
    if (trace) {
        std::fprintf(stderr, "[gs] display fbp %u fbw %u %dx%d, %zu primitives\n", d.fbp, d.fbw, d.w, d.h, gs.primitives().size());
        static int shown = 0;
        // (RAC3_GS_DUMP_FRAME=<n>: the primitives of the n-th frame shown, default 100)
        static const int dump_at = std::getenv("RAC3_GS_DUMP_FRAME") ? std::atoi(std::getenv("RAC3_GS_DUMP_FRAME")) : 100;
        if (shown++ == dump_at)
            for (const gs::Primitive& p : gs.primitives())
                std::fprintf(stderr, "  prim %d [P %llx] v%zu uv (%.2f,%.2f)-(%.2f,%.2f) st (%g,%g,%g)-(%g,%g,%g) zbuf %llx texa %llx fst %d (%.0f,%.0f)-(%.0f,%.0f) rgba %d %d %d %d tex %s frame %llx alpha %llx test %llx tex0 %llx clamp %llx\n", p.type, static_cast<unsigned long long>(p.st.prim), p.v.size(),
                             p.v.empty() ? 0.f : p.v[0].u, p.v.empty() ? 0.f : p.v[0].v, p.v.size() < 2 ? 0.f : p.v[1].u, p.v.size() < 2 ? 0.f : p.v[1].v,
                             p.v.empty() ? 0.f : p.v[0].s, p.v.empty() ? 0.f : p.v[0].t, p.v.empty() ? 0.f : p.v[0].q, p.v.size() < 2 ? 0.f : p.v[1].s, p.v.size() < 2 ? 0.f : p.v[1].t, p.v.size() < 2 ? 0.f : p.v[1].q,
                             static_cast<unsigned long long>(p.st.zbuf), static_cast<unsigned long long>(p.st.texa), static_cast<int>((p.st.prim >> 8) & 1),
                             p.v.empty() ? 0.f : p.v[0].x, p.v.empty() ? 0.f : p.v[0].y, p.v.size() < 2 ? 0.f : p.v[1].x, p.v.size() < 2 ? 0.f : p.v[1].y,
                             p.v.empty() ? 0 : p.v[0].r, p.v.empty() ? 0 : p.v[0].g, p.v.empty() ? 0 : p.v[0].b, p.v.empty() ? 0 : p.v[0].a,
                             p.tex ? "yes" : "no", static_cast<unsigned long long>(p.st.frame), static_cast<unsigned long long>(p.st.alpha),
                             static_cast<unsigned long long>(p.st.test), static_cast<unsigned long long>(p.st.tex0),
                             static_cast<unsigned long long>(p.st.clamp));
        if (shown == dump_at + 1) {
            std::set<uint64_t> seen;
            for (const gs::Primitive& p : gs.primitives())
                if (p.tex && seen.insert(p.st.tex0).second) {
                    uint64_t sum = 0, alpha = 0;
                    for (uint32_t px : p.tex->px) sum += (px & 0xff) + ((px >> 8) & 0xff) + ((px >> 16) & 0xff), alpha += px >> 24;
                    std::fprintf(stderr, "  tex0 %llx tfx %u %dx%d mean %.1f alpha %.1f\n", static_cast<unsigned long long>(p.st.tex0),
                                 static_cast<unsigned>((p.st.tex0 >> 35) & 3), p.tex->w, p.tex->h,
                                 static_cast<double>(sum) / (3.0 * static_cast<double>(p.tex->px.size() + 1)),
                                 static_cast<double>(alpha) / static_cast<double>(p.tex->px.size() + 1));
                }
        }
    }
    // the frame's area in the window (4:3, or the view's shape: frame_viewport)
    gs::Viewport vp = win_w > 0 && win_h > 0 ? frame_viewport(d, win_w, win_h) : gs::Viewport{};
    const bool own_models = menu_models_shown();
    vp.vu_flat = own_models && vp.xscale < 1.0f;
    gs::vk_targets_original(!enhance::graphics().enhanced);  // (M58)
    if (mrpw::scene_installed()) {  // (the world renderer: the frame's scene, drawn at its places in the primitives)
        std::shared_ptr<mrpw::WorldFrame> wf = mrpw::scene_take();
        static const bool texcheck = std::getenv("RAC3_MRPW_TEXCHECK") != nullptr;
        if (texcheck) mrpw::mrp_world_texcheck(gs.primitives(), wf);
        mrpw::mrp_world_set_frame(std::move(wf));
        vp.world_3d = &mrpw::mrp_world_draw_mark;
    }
    int mw = 0, mh = 0;
    if (win_w <= 0 || win_h <= 0) {  // (minimised: nothing drawn, as gs_display_draw)
    } else if (const std::vector<uint8_t>* movie = movie_hw_shown(mw, mh)) {  // a movie playing: its picture (libmovie.h)
        gs::TexImage img;
        img.w = mw;
        img.h = mh;
        img.px.resize(static_cast<size_t>(mw) * static_cast<size_t>(mh));
        std::memcpy(img.px.data(), movie->data(), img.px.size() * 4);
        picture_scaled(img, picture_box(vp, win_w, win_h), 1.0f, 1.0f);  // (a movie keeps its 4:3 box in a wider view)
    } else if (menu) {
        draw_menu(*menu, gs.primitives(), win_w, win_h, d, own_models);
    } else if (gs::g_mrp_dual) {
        dual_draw(gs, win_w, win_h, static_cast<float>(d.w), static_cast<float>(d.h), vp);
    } else {
        mrp::prof_prims();
        if (auto font = options::boot_font()) {
            std::vector<gs::Primitive> packet;
            gs.take_primitives(packet);
            options::remaster(packet, *font, vp.h, false);
            gs.take_primitives(packet);
        }
        gs::draw(gs, win_w, win_h, static_cast<float>(d.w), static_cast<float>(d.h), nullptr, &vp);
    }
    if (g_pic_page >= 0) {  // the picture area while the game puts the picture back there (the pause menu), then none: the
        bool put_back = false; // target is the frame's 3D again, which the game's texture uploads must not replace
        for (const gs::Primitive& p : gs.primitives())
            if (p.type == 7 && static_cast<int>(bits(p.st.frame, 0, 9)) == g_pic_page) put_back = true;
        if (put_back) g_pic_grace = 2;
        else if (--g_pic_grace < 0) {
            gs.set_picture_area(0, 0, 0);
            g_pic_page = -1;
        }
    }
    gs.reset_frame();
    gs.set_screen_area(d.fbp * 32, d.fbw, static_cast<uint32_t>(d.h));  // (an IMAGE transfer into it: the next frame's picture)
}

namespace {
// orig: (none) the frame's 4:3 area in the window, as gs_display_frame's
gs::Viewport frame_viewport(const Display& d, int win_w, int win_h) {
    int vw = win_w, vh = win_h;
    gs::Viewport vp;
    // (M7, Options > Graphics: src/enhance/graphics.h) the view's shape: 4:3 (the original's: as before), 16:9 or the window's; the
    // picture that shape with black bars or stretched to the window (Fit to Screen); the 3D widened over it (the game's projection
    // widened while it draws, src/render/view_widen.h), the 2D kept on the 4:3 frame in its middle (Viewport::xscale)
    const enhance::Graphics& g = enhance::graphics();
    const float aspect = enhance::graphics_view_aspect(win_w, win_h), widen = aspect / (4.0f / 3.0f);
    if (widen > 1.0001f) {
        if (!g.stretch) {
            if (static_cast<float>(vw) > static_cast<float>(vh) * aspect) vw = static_cast<int>(static_cast<float>(vh) * aspect + 0.5f);
            else vh = static_cast<int>(static_cast<float>(vw) / aspect + 0.5f);
        }
        vp.xscale = 1.0f / widen;
        vp.xscale_3d = 1.0f;
    } else if (!g.stretch) {
        if (vw * 3 > vh * 4) vw = vh * 4 / 3;
        else vh = vw * 3 / 4;
    }
    mrpw::view_widen_set(widen > 1.0001f ? widen : 1.0f, static_cast<float>(g.fov) / 100.0f);
    // (M8, Options > Graphics > HUD) a HUD wider than 4:3 in a widened view: its side elements toward the view's edges, to the HUD's box
    // (its width the row's aspect, never wider than the view)
    if (widen > 1.0001f && g.hud > 0 && g.hud < 5) {
        const float box = std::min(std::max(enhance::kHudAspects[g.hud], 4.0f / 3.0f), aspect) * 0.75f;
        vp.hud_widen = box > 1.0001f ? box : 1.0f;
    }
    mrpw::hud_wide_set(vp.hud_widen > 1.0001f, widen > 1.0001f);
    mrpw::view_lod_set(mrpw::view_lod_scale(g.lod));  // (M8: Level of Detail, the picture's run: src/render/view_lod.h)
    vp.x = (win_w - vw) / 2;
    vp.y = (win_h - vh) / 2;
    vp.w = vw;
    vp.h = vh;
    vp.screen_fbp = static_cast<int>(d.fbp);
    vp.screen_psm = static_cast<int>(d.psm);
    vp.screen_fbw = static_cast<int>(d.fbw);
    vp.screen_picture = picture;
    // (M7, Render Resolution) the 3D's targets: one pixel a GS pixel (Original), else that percent of the view's pixels
    if (g.render_scale != 0 && d.w > 0 && d.h > 0) {
        vp.rt_kx = static_cast<float>(vp.w) / static_cast<float>(d.w) * static_cast<float>(g.render_scale) / 100.0f;
        vp.rt_ky = static_cast<float>(vp.h) / static_cast<float>(d.h) * static_cast<float>(g.render_scale) / 100.0f;
    }
    return vp;
}
// orig: (none) the 4:3 box of a picture (a movie) inside the view `vp` (the view itself at 4:3)
gs::Viewport picture_box(const gs::Viewport& vp, int win_w, int win_h) {
    (void)win_w;
    (void)win_h;
    if (vp.xscale >= 1.0f) return vp;
    gs::Viewport b = vp;
    b.w = static_cast<int>(static_cast<float>(vp.w) * vp.xscale + 0.5f);
    b.x = vp.x + (vp.w - b.w) / 2;
    b.xscale = 1.0f;
    return b;
}
}  // namespace

namespace {
// orig: (none) whether the frame taken is the flight to a planet (mode 6) in the game's own 4:3 projection: 0x16c5a0 is 2 from one
// planet to another, 3 (0 in its first frame) to the level in memory, as when a save of it is loaded (level_change 0x4a91d8), 1 while
// the level left is still shown; and no draw frame 0x4010d0 was widened for it (view_widen.cpp: view_picture_scale may be a frame's
// long past, or say nothing yet). The front end (a save loaded from the title, the level read meanwhile) flies with its own copy of
// the code, its mode word at 0x1d5b94. Its packet was built in the frame before. 2: that flight drawn in the widened view
// (view_widen_flight), 1 in the game's own, 0 no flight
int travel_shown() {
    static int before = 0;
    static uint64_t drawn = 0, flights = 0;
    const uint64_t nf = mrpw::view_flight_frames();
    const uint64_t n = mrpw::view_widened_frames();
    const uint16_t state = ee_read<uint16_t>(0x0016c5a0);
    const bool level = lv_here() && ee_read<uint32_t>(LV(0x001d6694)) == 6 && state != 1;
    const bool title = dispatch_front() && ee_read<uint32_t>(0x001d5b94) == 6 && state == 2;  // (0x3bd310, its frames 0x3bcd28)
    const int now = nf != flights ? 2 : n == drawn && (level || title) ? 1 : 0;
    drawn = n;
    flights = nf;
    const int r = before;
    before = now;
    return r;
}
// orig: (none) whether the frame taken is a vendor's (mode 5, 0x4bcce0) or the pause menu's (mode 3, 0x401918) that no draw frame
// 0x4010d0 was drawn for. Those put the paused picture back and draw their models over it (the armour and the skins at the vendor and
// the ship's, 0x4bcce0; the Trophy Room, 0x497828) in a 4:3 projection they set up themselves (the x tangent 0.62, 0x3ffac8), which
// nothing widens: drawn over the whole view they came out as much too wide as the view is over 4:3, off their place in the menu
// (issue 52). Its packet was built in the frame before, as the flight's above
bool menu_models_shown() {
    static bool before = false;
    static uint64_t drawn = 0;
    const uint64_t n = mrpw::view_widened_frames();
    const uint32_t mode = lv_here() ? ee_read<uint32_t>(LV(0x001d6694)) : 0;
    const bool now = n == drawn && (mode == 3 || mode == 5);
    drawn = n;
    return std::exchange(before, now);
}
// orig: (none) that flight's backdrop (the galaxy) is as wide as the 4:3 picture needs, its border black: past it a wider view showed the
// frame's clear, the colour of the level left behind (blue from level 1). The clear is black there (the picture only: the replica's
// primitives): the first run of untextured opaque sprites, after the copies of the picture before to the screen
void travel_clear(std::vector<gs::Primitive>& prims) {
    bool found = false;
    for (gs::Primitive& p : prims) {
        if (p.v.empty()) continue;  // (marks)
        if (p.vu) return;
        if (p.type == 6 && bits(p.st.prim, 4, 1) == 0 && bits(p.st.prim, 6, 1) == 0) {
            found = true;
            for (gs::Vertex& q : p.v) q.r = q.g = q.b = 0;
        } else if (found) {
            return;
        }
    }
}
// orig: (none) gs_display_take's work on the replica, where the sink runs (its thread: at the frame's mark, in the transfers' order)
void take_rest(DisplayFrame& f) {
    ++g_shown;
    gs::Gs& gs = gs::gs_global();
    if (!f.movie) mrp::prof_prims();
    f.fx_external = gs.fx_external();
    f.tex = gs.take_tex_stats();
    gs.take_primitives(f.prims);
    if (g_pic_page >= 0) {  // (as gs_display_frame)
        bool put_back = false;
        for (const gs::Primitive& p : f.prims)
            if (p.type == 7 && static_cast<int>(bits(p.st.frame, 0, 9)) == g_pic_page) put_back = true;
        if (put_back) g_pic_grace = 2;
        else if (--g_pic_grace < 0) {
            gs.set_picture_area(0, 0, 0);
            g_pic_page = -1;
        }
    }
    gs.reset_frame();
    gs.set_screen_area(f.fbp * 32, f.fbw, static_cast<uint32_t>(f.h));
    mrp::frame_words_cut();  // (the batches' records of this frame: the drawing's now)
    f.sink_ms = gs_display_sink_ms();
    {
        const std::lock_guard<std::mutex> lk(g_take_m);
        f.ready = true;
    }
    g_take_cv.notify_all();
}
}  // namespace

// orig: (none) gs_display_frame's work on the game's state, in its order (the drawing reads none of what follows it): the display's
// registers and a movie's picture now, the replica's part where the sink runs
void gs_display_take(DisplayFrame& f) {
    f.menu = options::take();
    f.ui_font = options::boot_font();
    const Display d = display();
    static const bool pcrtc = std::getenv("RAC3_GS_PCRTC") != nullptr;  // testing (M33c): the read circuits' registers, when they change
    if (pcrtc) {
        static uint64_t last[10] = {}, takes = 0;
        static const uint32_t off[10] = {0x00, 0x10, 0x20, 0x70, 0x80, 0x90, 0xa0, 0xb0, 0xc0, 0xe0};
        uint64_t now[10];
        for (int i = 0; i < 10; ++i) now[i] = hw_gs_priv(off[i]);
        ++takes;
        if (takes == 1 || std::memcmp(now, last, sizeof now) != 0) {
            std::fprintf(stderr, "[pcrtc] take %llu: pmode %llx smode1 %llx smode2 %llx dispfb1 %llx display1 %llx dispfb2 %llx display2 %llx extbuf %llx extdata %llx bgcolor %llx\n",
                         static_cast<unsigned long long>(takes), static_cast<unsigned long long>(now[0]), static_cast<unsigned long long>(now[1]),
                         static_cast<unsigned long long>(now[2]), static_cast<unsigned long long>(now[3]), static_cast<unsigned long long>(now[4]),
                         static_cast<unsigned long long>(now[5]), static_cast<unsigned long long>(now[6]), static_cast<unsigned long long>(now[7]),
                         static_cast<unsigned long long>(now[8]), static_cast<unsigned long long>(now[9]));
            std::memcpy(last, now, sizeof now);
        }
    }
    {
        const std::lock_guard<std::mutex> lk(g_take_m);
        f.ready = false;
    }
    f.fbp = d.fbp;
    f.fbw = d.fbw;
    f.psm = d.psm;
    f.w = d.w;
    f.h = d.h;
    int mw = 0, mh = 0;
    f.movie = false;
    if (const std::vector<uint8_t>* movie = movie_hw_shown(mw, mh)) {  // a movie playing: its picture (libmovie.h)
        f.movie = true;
        f.movie_img.w = mw;
        f.movie_img.h = mh;
        f.movie_img.px.resize(static_cast<size_t>(mw) * static_cast<size_t>(mh));
        std::memcpy(f.movie_img.px.data(), movie->data(), f.movie_img.px.size() * 4);
    }
    const int travel = travel_shown();
    f.travel = travel != 0;
    f.travel_wide = travel == 2;
    f.own_models = menu_models_shown();
    f.world = mrpw::scene_installed() ? mrpw::scene_take() : nullptr;  // (the world renderer's scene of the frame: its build under way)
    if (g_async == nullptr) {
        take_rest(f);
        return;
    }
    // (the sink's thread takes it at this mark, after the transfers sent before it; the game's thread goes on)
    AsyncSink& a = *g_async;
    bool wake = false;
    {
        const std::lock_guard<std::mutex> lk(a.m);
        const size_t at = a.fill.size();
        wake = at == 0;
        a.fill.resize(at + 16);
        const uint64_t head[2] = {kTakeMark, reinterpret_cast<uint64_t>(&f)};
        std::memcpy(a.fill.data() + at, head, 16);
    }
    if (wake) a.cv.notify_all();
}

// orig: (none)
void gs_display_wait(DisplayFrame& f) {
    std::unique_lock<std::mutex> lk(g_take_m);
    g_take_cv.wait(lk, [&f] { return f.ready; });
    lk.unlock();
    if (g_async != nullptr) {  // (the sink's error, if it stopped on one)
        std::unique_lock<std::mutex> al(g_async->m);
        if (g_async->error) {
            std::exception_ptr e = g_async->error;
            g_async->error = nullptr;
            al.unlock();
            std::rethrow_exception(e);
        }
    }
}

namespace {
DisplayFilter g_filter;
DisplayStats g_stats;
bool g_stats_asked = false;  // (gs_display_stats called since the last frame drawn)
}  // namespace

// orig: (none)
DisplayFilter& gs_display_filter() { return g_filter; }
// orig: (none)
DisplayStats gs_display_stats() {
    g_stats_asked = true;
    return g_stats;
}

// orig: (none) gs_display_frame's drawing
void gs_display_draw(DisplayFrame& f, int win_w, int win_h) {
    gs::gpulog_frame();
    if (std::exchange(g_stats_asked, false)) {  // (the debug menu's numbers, for the frame after one that showed them: a walk over the whole list)
        DisplayStats st;
        st.prims = f.prims.size();
        for (const gs::Primitive& p : f.prims) {
            if (p.type == 9) ++st.batches;
            else if (p.vu) ++st.vu;
            else ++st.other;
        }
        st.w = f.w;
        st.h = f.h;
        st.fbp = f.fbp;
        st.fbw = f.fbw;
        st.psm = f.psm;
        st.movie = f.movie;
        g_stats = st;
    }
    {  // (its filter: a debug view)
        if (g_filter.hide_vu || g_filter.hide_batches || g_filter.hide_2d)
            std::erase_if(f.prims, [](const gs::Primitive& p) {
                if (p.type == 9) return g_filter.hide_batches;
                if (p.type == 7 || p.type == 8) return false;  // (the frame's picture, the host's 3D place)
                return p.vu ? g_filter.hide_vu : g_filter.hide_2d;
            });
    }
    static const bool s_gshash = std::getenv("RAC3_GS_INHASH") != nullptr;  // (testing, M28b: the replica's primitives hashed, a line a frame)
    // (M43: RAC3_GS_INHASH=<n> from the n-th drawn frame on; 1 every frame, as before)
    static const uint64_t s_gshash_from = s_gshash ? std::max<uint64_t>(1, std::strtoull(std::getenv("RAC3_GS_INHASH"), nullptr, 10)) : 0;
    static uint64_t s_gshash_n = 0;
    if (s_gshash && ++s_gshash_n < s_gshash_from) {
    } else if (s_gshash) {
        static uint64_t& n = s_gshash_n;
        std::unordered_map<const gs::TexImage*, uint64_t> th;
        auto mix = [](uint64_t h, const void* p, size_t k) {
            const auto* b = static_cast<const uint8_t*>(p);
            for (size_t i = 0; i < k; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
            return h;
        };
        auto tex_hash = [&](const gs::TexImage* t) -> uint64_t {
            if (t == nullptr) return 0;
            const auto it = th.find(t);
            if (it != th.end()) return it->second;
            uint64_t h = mix(mix(0xcbf29ce484222325ull, &t->w, 4), &t->h, 4);
            h = mix(h, t->px.data(), t->px.size() * 4);
            th.emplace(t, h);
            return h;
        };
        uint64_t hp = 0xcbf29ce484222325ull, ht = hp, hm = hp;
        for (const gs::Primitive& p : f.prims) {
            hp = mix(hp, &p.type, sizeof p.type);
            hp = mix(hp, &p.st, sizeof p.st);
            for (const gs::Vertex& v : p.v) {
                hp = mix(hp, &v.x, 4), hp = mix(hp, &v.y, 4), hp = mix(hp, &v.z, 4), hp = mix(hp, &v.r, 4), hp = mix(hp, &v.q, 4);
                hp = mix(hp, &v.s, 4), hp = mix(hp, &v.t, 4), hp = mix(hp, &v.u, 4), hp = mix(hp, &v.v, 4), hp = mix(hp, &v.fog, 1);
            }
            const uint8_t fl[6] = {static_cast<uint8_t>(p.vu), static_cast<uint8_t>(p.moby), static_cast<uint8_t>(p.wide), p.sub, p.fx, p.twin};
            hp = mix(mix(mix(mix(hp, fl, 6), &p.fx_id, 4), &p.hud, 1), &p.hud_id, 4);
            hp = mix(mix(hp, &p.mip_lo, 4), &p.mip_n, 4);
            const uint64_t t0 = tex_hash(p.tex.get());
            ht = mix(ht, &t0, 8);
            for (int m = 0; m < 3; ++m) {
                const uint64_t tm = tex_hash(p.mip_tex[m].get());
                ht = mix(mix(ht, &tm, 8), &p.mip_tex0[m], 8);
            }
            if (p.type == 10)
                if (const auto* wm = dynamic_cast<const gs::WorldMark*>(p.batch.get())) {
                    hm = mix(mix(hm, wm->regs, sizeof wm->regs), &wm->pass, 4);
                    for (const auto& [k, t] : wm->textures) {
                        const uint64_t x = tex_hash(t.get());
                        hm = mix(mix(hm, &k, 8), &x, 8);
                    }
                }
        }
        std::fprintf(stderr, "[gshash] %llu %zu prims %016llx tex %016llx marks %016llx\n", static_cast<unsigned long long>(n), f.prims.size(),
                     static_cast<unsigned long long>(hp), static_cast<unsigned long long>(ht), static_cast<unsigned long long>(hm));
    }
    Display d;
    d.fbp = f.fbp;
    d.fbw = f.fbw;
    d.psm = f.psm;
    d.w = f.w;
    d.h = f.h;
    g_drawn = d;
    // (a minimised window is 0 x 0 on Windows: nothing drawn, the targets keep their last picture. With a Render Resolution of
    // the view's pixels they were made again 0 x 0, which Vulkan has no image for: the clear of it closed the game)
    if (win_w <= 0 || win_h <= 0) return;
    gs::Viewport vp = frame_viewport(d, win_w, win_h);
    vp.flat_frame = f.travel && !f.travel_wide && vp.xscale < 1.0f;  // (a picture wider than 4:3)
    vp.vu_flat = vp.flat_frame || (f.own_models && vp.xscale < 1.0f);
    if (f.travel && vp.xscale < 1.0f) travel_clear(f.prims);
    gs::vk_targets_original(!enhance::graphics().enhanced);  // (M58)
    if (mrpw::scene_installed()) {
        mrpw::mrp_world_set_frame(f.world);
        vp.world_3d = &mrpw::mrp_world_draw_mark;
    }
    if (f.movie) {
        picture_scaled(f.movie_img, picture_box(vp, win_w, win_h), 1.0f, 1.0f);  // (a movie keeps its 4:3 box in a wider view)
    } else if (f.menu) {
        draw_menu(*f.menu, f.prims, win_w, win_h, d, f.own_models);
    } else {
        if (zread_early_mode() != 0) gs::set_zread_early(&g_zre_hooks);  // (M42: the game's Z read of this frame served inside its drawing)
        gs::set_zread_copy(&g_zcp_hooks);  // (M52: its area copied where the frame's Z writes end)
        if (f.ui_font) options::remaster(f.prims, *f.ui_font, vp.h, false);
        gs::draw(gs::gs_global(), f.prims, f.fx_external, f.tex, win_w, win_h, static_cast<float>(d.w), static_cast<float>(d.h), nullptr, &vp);
        gs::set_zread_early(nullptr);
        gs::set_zread_copy(nullptr);
    }
}

namespace {
// (M28b, RAC3_PERF_RELEASE_THREAD) a drawn frame's primitives (some 20,000 a frame on the levels the VU1 port freed, each with its
// vertices, its textures' and batch's shared pointers) and its world scene freed on a thread of their own: on the main thread their
// destructors were a third of its time (level 14's opening, Original 4:3). Nothing in them is the GPU's or the drawing's state (the
// vertices, the TexImages' texels, the scene's vectors), so where they are freed changes nothing drawn. At most two frames wait:
// a third waits for the thread (the memory stays bounded).
struct Reaper {
    std::mutex m;
    std::condition_variable cv;
    std::vector<std::pair<std::vector<gs::Primitive>, std::shared_ptr<mrpw::WorldFrame>>> q;
    bool busy = false;
    std::thread th;
    // (M36, RAC3_PERF_PRIM_RECYCLE) the freed frames' vectors, emptied, their memory kept: the next frames' primitives go into them
    // (the replica's list grew from nothing every frame: some 25,000 primitives moved again at each doubling, their pages new)
    std::vector<std::vector<gs::Primitive>> spare;
};
Reaper* g_reaper = nullptr;
bool release_thread_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_RELEASE_THREAD");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
bool prim_recycle_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_PRIM_RECYCLE");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
void reaper_loop() {
    platform::set_thread_name("rac3-release");
    platform::place_thread(platform::ThreadKind::Release);  // (M39: its cores, RAC3_PERF_AFFINITY)
    for (;;) {
        std::pair<std::vector<gs::Primitive>, std::shared_ptr<mrpw::WorldFrame>> job;
        {
            std::unique_lock<std::mutex> lk(g_reaper->m);
            g_reaper->cv.wait(lk, [] { return !g_reaper->q.empty(); });
            job = std::move(g_reaper->q.front());
            g_reaper->q.erase(g_reaper->q.begin());
            g_reaper->busy = true;
        }
        job.first.clear();
        if (!prim_recycle_on()) job.first.shrink_to_fit();
        job.second.reset();
        {
            const std::lock_guard<std::mutex> lk(g_reaper->m);
            g_reaper->busy = false;
            if (prim_recycle_on() && g_reaper->spare.size() < 2 && job.first.capacity() != 0) g_reaper->spare.push_back(std::move(job.first));
        }
        g_reaper->cv.notify_all();
    }
}
}  // namespace

// orig: (none)
void gs_display_release(DisplayFrame& f) {
    if (!release_thread_on() || f.prims.empty()) {
        f.prims.clear();
        f.world.reset();
        return;
    }
    if (g_reaper == nullptr) {  // (never freed: the thread lives to the process's end; gs_display_release_sync empties it first)
        g_reaper = new Reaper();
        g_reaper->th = std::thread(reaper_loop);
        g_reaper->th.detach();
    }
    {
        std::unique_lock<std::mutex> lk(g_reaper->m);
        g_reaper->cv.wait(lk, [] { return g_reaper->q.size() < 2; });
        g_reaper->q.emplace_back(std::move(f.prims), std::move(f.world));
        f.prims = std::vector<gs::Primitive>();
        if (!g_reaper->spare.empty()) {  // (M36: an emptied vector with its memory; gs_display_take swaps it in as the replica's list)
            f.prims = std::move(g_reaper->spare.back());
            g_reaper->spare.pop_back();
        }
    }
    g_reaper->cv.notify_all();
    f.world.reset();
}

// orig: (none)
void gs_display_release_sync() {
    if (g_reaper == nullptr) return;
    std::unique_lock<std::mutex> lk(g_reaper->m);
    g_reaper->cv.wait(lk, [] { return g_reaper->q.empty() && !g_reaper->busy; });
}

}  // namespace rac3::host
