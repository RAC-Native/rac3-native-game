// FXAA over the 3D (mrp_fxaa.h): the target's colour copied, then drawn back over itself through the engine's filter (rac/look/glsl.h
// kFxaaBody, rac2-native-game's). rac1-native-game's src/game/render/mrp_fxaa.cpp, adapted to RAC3's targets.
#include <render/mrp_fxaa.h>

#include <render/mrp_lighting.h>
#include <runtime/gs/gs_draw_vk.h>
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>

#include <rac/look/glsl.h>

#include <glad/glad.h>

#include <algorithm>
#include <cstdio>
#include <string>

namespace rac3::mrpw {
namespace {

// (tools/gen_vk_shaders_world.py puts these in Vulkan's form: the uniforms a push constant block)
const char* const kVs = R"(#version 460 core
out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
// uBox: the centres of the first and the last pixel of the 3D's box. The target has rows past the frame that the game never clears:
// the filter does not reach them
const char* const kHead = R"(
in vec2 vUv;
uniform sampler2D uColor;
uniform vec4 uBox;
uniform vec2 uTexel;
out vec4 FragColor;
#define RAC_LOOK_FXAA_TEX(uv) textureLod(uColor, clamp(uv, uBox.xy, uBox.zw), 0.0).rgb
)";
const char* const kMain = R"(
void main() { FragColor = vec4(rac_look_fxaa(vUv, uTexel), 1.0); }
)";

struct Push {  // (the block's layout)
    float box[4];
    float texel[2];
};
Push push_of(int w, int h, bool scissor, const int sc[4]) {
    int x0 = 0, y0 = 0, x1 = w, y1 = h;
    if (scissor) {
        x0 = std::clamp(sc[0], 0, w), y0 = std::clamp(sc[1], 0, h);
        x1 = std::clamp(sc[0] + sc[2], x0, w), y1 = std::clamp(sc[1] + sc[3], y0, h);
    }
    const float fw = static_cast<float>(w), fh = static_cast<float>(h);
    return {{(static_cast<float>(x0) + 0.5f) / fw, (static_cast<float>(y0) + 0.5f) / fh, (static_cast<float>(x1) - 0.5f) / fw, (static_cast<float>(y1) - 0.5f) / fh},
            {1.0f / fw, 1.0f / fh}};
}

// ---- OpenGL ---------------------------------------------------------------------------------------------------------------------
constexpr GLenum kUnit = GL_TEXTURE0 + kPostUnit;  // (not one of the replica's)

struct Gl {
    bool tried = false;
    GLuint prog = 0, vao = 0, tex = 0;
    GLint u_box = -1, u_texel = -1;
    int w = 0, h = 0;
} g_gl;

GLuint compile(GLenum type, const std::string& src) {
    const GLuint s = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "[fxaa] shader: %s\n", log);
    }
    return s;
}
bool gl_init() {
    if (g_gl.tried) return g_gl.prog != 0;
    g_gl.tried = true;
    const GLuint vs = compile(GL_VERTEX_SHADER, kVs);
    const GLuint fs = compile(GL_FRAGMENT_SHADER, std::string("#version 460 core\n") + kHead + rac::look::glsl::kFxaaBody + kMain);
    const GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        std::fprintf(stderr, "[fxaa] the program did not link: no anti-aliasing\n");
        glDeleteProgram(p);
        return false;
    }
    g_gl.prog = p;
    g_gl.u_box = glGetUniformLocation(p, "uBox");
    g_gl.u_texel = glGetUniformLocation(p, "uTexel");
    glUseProgram(p);
    glUniform1i(glGetUniformLocation(p, "uColor"), kPostUnit);
    glGenVertexArrays(1, &g_gl.vao);
    glGenTextures(1, &g_gl.tex);
    return true;
}
void gl_pass(const PostTarget& t) {
    GLint prog = 0, vao = 0, vp[4] = {}, sc[4] = {};
    glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetIntegerv(GL_SCISSOR_BOX, sc);
    const bool scissor = glIsEnabled(GL_SCISSOR_TEST) != 0;
    if (!gl_init()) return;
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);  // (the replica's again after it: host_bind)
    GLint type = 0, name = 0, w = 0, h = 0;
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &type);
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &name);
    glActiveTexture(kUnit);
    if (type == GL_TEXTURE && name != 0) {
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(name));
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
    }
    if (w > 0 && h > 0) {
        glBindTexture(GL_TEXTURE_2D, g_gl.tex);
        if (g_gl.w != w || g_gl.h != h) {
            g_gl.w = w, g_gl.h = h;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w, h);
        const Push u = push_of(w, h, scissor, sc);
        glBindSampler(kPostUnit, 0);
        glViewport(0, 0, w, h);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);  // (the target's alpha kept: the GS's blending reads it)
        glUseProgram(g_gl.prog);
        glUniform4fv(g_gl.u_box, 1, u.box);
        glUniform2fv(g_gl.u_texel, 1, u.texel);
        glBindVertexArray(g_gl.vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glViewport(vp[0], vp[1], vp[2], vp[3]);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(static_cast<GLuint>(vao));
    glUseProgram(static_cast<GLuint>(prog));
}

// ---- Vulkan (and DirectX 12, its code) ------------------------------------------------------------------------------------------
struct Vk {
    bool tried = false, ok = false;
    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;  // (the pipeline's target's)
    vk::GpuImage copy;
} g_vk;
void vk_shutdown() {
    const VkDevice d = vk::device();
    if (g_vk.pipe != VK_NULL_HANDLE) vkDestroyPipeline(d, g_vk.pipe, nullptr);
    for (VkShaderModule m : {g_vk.vs, g_vk.fs})
        if (m != VK_NULL_HANDLE) vkDestroyShaderModule(d, m, nullptr);
    if (g_vk.layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vk.layout, nullptr);
    if (g_vk.set != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(d, g_vk.set, nullptr);
    vk::destroy_image_now(g_vk.copy);
    g_vk = Vk{};
}
bool vk_init() {
    if (g_vk.tried) return g_vk.ok;
    g_vk.tried = true;
    vk::register_shutdown_callback(vk_shutdown);
    g_vk.vs = vk::create_shader_module(vk::shaders::kFxaaVs, sizeof vk::shaders::kFxaaVs);
    g_vk.fs = vk::create_shader_module(vk::shaders::kFxaaFs, sizeof vk::shaders::kFxaaFs);
    const VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    sci.bindingCount = 1;
    sci.pBindings = &b;
    vkCreateDescriptorSetLayout(vk::device(), &sci, nullptr, &g_vk.set);
    const VkPushConstantRange pr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pci.setLayoutCount = 1;
    pci.pSetLayouts = &g_vk.set;
    pci.pushConstantRangeCount = 1;
    pci.pPushConstantRanges = &pr;
    vkCreatePipelineLayout(vk::device(), &pci, nullptr, &g_vk.layout);
    g_vk.ok = g_vk.vs != VK_NULL_HANDLE && g_vk.fs != VK_NULL_HANDLE && g_vk.set != VK_NULL_HANDLE && g_vk.layout != VK_NULL_HANDLE;
    return g_vk.ok;
}
VkPipeline vk_pipe(VkFormat format) {
    if (g_vk.pipe != VK_NULL_HANDLE && g_vk.format == format) return g_vk.pipe;
    if (g_vk.pipe != VK_NULL_HANDLE) {  // (the targets have one format: not seen)
        vk::wait_idle();
        vkDestroyPipeline(vk::device(), g_vk.pipe, nullptr);
    }
    vk::GraphicsPipelineDesc d{};
    d.layout = g_vk.layout;
    d.vs = g_vk.vs;
    d.fs = g_vk.fs;
    d.depth_test = false;
    d.depth_write = false;
    d.has_depth_attachment = false;
    d.has_stencil_attachment = false;
    d.blend_enable = false;
    d.color_write_mask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    g_vk.format = format;
    g_vk.pipe = vk::create_graphics_pipeline(d);  // (its formats: the target's bound)
    return g_vk.pipe;
}
void vk_pass(const PostTarget& t) {
    vk::GpuImage* tc = t.vk_page >= 0 ? gs::vk_rt_color(static_cast<uint32_t>(t.vk_page)) : nullptr;
    if (tc == nullptr || tc->width == 0 || tc->height == 0 || !vk_init()) return;
    const int w = static_cast<int>(tc->width), h = static_cast<int>(tc->height);
    if (g_vk.copy.image == VK_NULL_HANDLE || g_vk.copy.width != tc->width || g_vk.copy.height != tc->height || g_vk.copy.format != tc->format) {
        vk::destroy_image(g_vk.copy);
        if (!vk::create_image(tc->width, tc->height, tc->format, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, g_vk.copy))
            return;
    }
    int vp[4] = {}, sc[4] = {};
    vk::get_viewport(vp);
    const bool scissor = vk::get_scissor(sc);
    gs::vk_unbind();
    vk::copy_image(*tc, 0, 0, g_vk.copy, 0, 0, w, h, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    vk::RenderTarget rt{};
    rt.color_view = tc->view;
    rt.color_image = tc->image;
    rt.color_format = tc->format;
    rt.width = tc->width;
    rt.height = tc->height;
    vk::push_target(rt);
    vk::set_viewport(0, 0, w, h);
    const VkPipeline pipe = vk_pipe(tc->format);
    if (pipe != VK_NULL_HANDLE) {
        const VkDescriptorSet set = vk::alloc_descriptor_set(g_vk.set);
        const VkDescriptorImageInfo ii{vk::get_sampler(VK_FILTER_LINEAR, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE),
                                       g_vk.copy.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet wr{};
        wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr.dstSet = set;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr.pImageInfo = &ii;
        vkUpdateDescriptorSets(vk::device(), 1, &wr, 0, nullptr);
        const Push u = push_of(w, h, scissor, sc);
        vk::ensure_rendering();
        const VkCommandBuffer cb = vk::cmd();
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vk.layout, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cb, g_vk.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof u, &u);
        vkCmdDraw(cb, 3, 1, 0, 0);
    }
    vk::pop_target();
    vk::set_viewport(vp[0], vp[1], vp[2], vp[3]);
}
}  // namespace

void fxaa_pass(const PostTarget& t) {
    if (t.fbo == 0) return;
    if (vk::is_active()) vk_pass(t);
    else gl_pass(t);
}

}  // namespace rac3::mrpw
