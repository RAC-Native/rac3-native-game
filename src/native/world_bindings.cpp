#if RAC3_HAS_NATIVE_CASTERS
#include <native/world_bindings.h>

#include <native/scene_device.h>
#include <render/mrp_lighting.h>
#include <render/mrp_materials.h>
#include <runtime/vk/vk_shaders.h>
#include <rac/level/mesh_builder.h>
#include <rac/scene/shaders.h>
#include <rac/vk/gpu_vk_device.h>

#include <cstring>
#include <unordered_map>

namespace rac3::native {
using namespace rac::gpu;
namespace {
constexpr auto ids = rac::scene::scene_shader_ids(kFirstShader);

// A slot keeps the borrowed views alive as device handles until reuse.
// lighting_casters_end has already transitioned both images for sampling.
struct Map {
    VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    Image* image = nullptr;
    VkImageView view = VK_NULL_HANDLE;

    bool bind(Device& dev, ImageKind kind, uint64_t handle) {
        const auto next = reinterpret_cast<VkImageView>(handle);
        if (!next) return false;
        if (image && next == view) return true;
        dev.destroy(image);
        view = next;
        const rac::vk::GpuSharedImage shared{VK_NULL_HANDLE, view, &layout};
        image = dev.wrap_image(kind, 1, 1, &shared);
        return image != nullptr;
    }
};

struct Frame {
    Map sun, cubes;
    Buffer* lit = nullptr;
    Buffer* materials = nullptr;

    bool fill(Device& dev, const rac::level::MeshBuilder& mesh, uint32_t layers, const mrpw::RenderView& view) {
        uint64_t map, cube;
        mrpw::lighting_vk_maps(&map, &cube);
        if (!sun.bind(dev, ImageKind::DepthLayers, map) || !cubes.bind(dev, ImageKind::Depth, cube)) return false;
        if (!lit) lit = dev.make_buffer(BufferKind::Storage, vk::shaders::ubo::kLit_size);
        size_t bytes = 0;
        const auto* table = mrpw::materials_table(&bytes);
        const size_t size = bytes + sizeof(uint32_t) * layers;
        if (materials && materials->size < size) {
            dev.destroy(materials);
            materials = nullptr;
        }
        if (!materials) materials = dev.make_buffer(BufferKind::Storage, size);
        if (!lit || !materials) return false;
        std::memset(lit->ptr, 0, lit->size);
        mrpw::lighting_vk_block(lit->ptr, view, nullptr, nullptr);
        if (table) std::memcpy(materials->ptr, table, bytes);
        else std::memset(materials->ptr, 0, bytes);
        auto* out = reinterpret_cast<uint32_t*>(materials->ptr + bytes);
        for (const auto& a : mesh.arrays)
            for (const auto& l : a.layers) {
                const auto kind = l.kind == rac::level::kTerrain ? 1u : l.kind == rac::level::kTies ? 3u : 2u;
                const int slot = table && l.kind <= rac::level::kShrubs ? mrpw::materials_slot(int(l.kind), int(l.index)) : 0;
                *out++ = (kind << 8) | uint32_t(slot);
            }
        return true;
    }
};
}  // namespace

struct WorldBindings::Impl final : Device {
    Device& dev;
    Frame frames[kMaxSlots];
    Frame* frame = nullptr;
    const rac::level::MeshBuilder* mesh = nullptr;
    std::unordered_map<const Image*, uint32_t> first;
    uint32_t layers = 0, uploaded = 0;
    const float* caster = nullptr;

    explicit Impl(Device& d) : dev(d) {}
    ~Impl() override {
        // LevelDrawer has already waited for the device.
        for (auto& f : frames) {
            dev.destroy(f.lit);
            dev.destroy(f.materials);
            dev.destroy(f.sun.image);
            dev.destroy(f.cubes.image);
        }
    }

    // upload_textures makes one image per array in mesh order, only on load.
    Image* make_image(ImageKind kind, uint32_t w, uint32_t h, uint32_t n, uint32_t mips) override {
        auto* image = dev.make_image(kind, w, h, n, mips);
        if (image && kind == ImageKind::Texture) {
            first.emplace(image, uploaded);
            uploaded += n;
        }
        return image;
    }
    void destroy(Image* image) override {
        first.erase(image);
        dev.destroy(image);
    }
    bool draw_instanced(const PipeKey& k, const Bindings& b, const Buffer* ib, uint32_t start, uint32_t count,
                        int32_t base, uint32_t instance, uint32_t n) override {
        const auto submit = [&](const Bindings& use) { return dev.draw_instanced(k, use, ib, start, count, base, instance, n); };
        if (caster) {
            // RAC3 supplies GL clip coordinates, including a perspective W
            // for a lamp face. The scene Vulkan pipeline expects Z in [0,W].
            Bindings use = b;
            float clip[16];
            std::memcpy(clip, caster, sizeof clip);
            for (int i = 2; i < 16; i += 4) clip[i] = (clip[i] + clip[i + 1]) * 0.5f;
            std::memcpy(use.push, clip, sizeof clip);
            return submit(use);
        }
        if (!frame || k.fs < ids.lit + rac::scene::kLitWorldFrag || k.fs > ids.lit + rac::scene::kLitWorldFringeFrag) return submit(b);
        const auto it = first.find(b.texture);
        if (it == first.end()) return false;
        Bindings use = b;
        std::memcpy(use.push + offsetof(rac::scene::ViewPush, glow), &it->second, sizeof(uint32_t));
        use.buffers[6] = frame->lit;
        use.buffers[7] = frame->materials;
        use.frame = frame->cubes.image;
        return submit(use);
    }

    // Pass through the rest of the device interface. No other queue or
    // command buffer, and no changes to the device seen by the sun casters.
    bool init(const ShaderTable& shaders, int slots, std::string& error) override { return dev.init(shaders, slots, error); }
    const Caps& caps() const override { return dev.caps(); }
    const char* tag() const override { return dev.tag(); }
    Buffer* make_buffer(BufferKind kind, uint64_t size) override { return dev.make_buffer(kind, size); }
    void destroy(Buffer* b) override { dev.destroy(b); }
    Image* wrap_image(ImageKind kind, uint32_t w, uint32_t h, const void* native) override { return dev.wrap_image(kind, w, h, native); }
    const void* picture(Image* im) override { return dev.picture(im); }
    void wait_slot(int slot) override { dev.wait_slot(slot); }
    void begin_slot(int slot) override { dev.begin_slot(slot); }
    uint64_t submit_slot(int slot) override { return dev.submit_slot(slot); }
    void wait_idle() override { dev.wait_idle(); }
    void begin_external(const void* native_cmd, int slot, bool fresh) override { dev.begin_external(native_cmd, slot, fresh); }
    void end_external() override { dev.end_external(); }
    void upload_image(Image* im, uint32_t layer, uint32_t mip, const Buffer* src, uint64_t off) override { dev.upload_image(im, layer, mip, src, off); }
    void upload_rect(Image* im, Rect r, const Buffer* src, uint64_t off) override { dev.upload_rect(im, r, src, off); }
    void clear_image(Image* im, const float rgba[4]) override { dev.clear_image(im, rgba); }
    void clear_depth(Image* depth, float value) override { dev.clear_depth(depth, value); }
    void copy_regions(Image* src, Image* dst, const CopyRegion* r, uint32_t n) override { dev.copy_regions(src, dst, r, n); }
    void blit_image(Image* src, Rect s, Image* dst, Rect d, bool linear) override { dev.blit_image(src, s, dst, d, linear); }
    void read_image(Image* im, Buffer* dst, uint64_t off) override { dev.read_image(im, dst, off); }
    void read_rect(Image* im, Rect r, Buffer* dst, uint64_t off) override { dev.read_rect(im, r, dst, off); }
    void sample(Image* im) override { dev.sample(im); }
    void dispatch(ShaderId cs, const Bindings& b, uint32_t gx, uint32_t gy, uint32_t gz) override { dev.dispatch(cs, b, gx, gy, gz); }
    void barrier_compute_to_draw() override { dev.barrier_compute_to_draw(); }
    void begin_rendering(Image* target, Image* depth, const float* clear_rgba, const float* clear_depth) override { dev.begin_rendering(target, depth, clear_rgba, clear_depth); }
    void end_rendering() override { dev.end_rendering(); }
    void set_viewport(float x, float y, float w, float h, float zmin, float zmax) override { dev.set_viewport(x, y, w, h, zmin, zmax); }
    void set_scissor(Rect r) override { dev.set_scissor(r); }
    bool draw(const PipeKey& k, const Bindings& b, uint32_t first, uint32_t count) override { return dev.draw(k, b, first, count); }
    bool draw_indexed(const PipeKey& k, const Bindings& b, const Buffer* ib, uint32_t first, uint32_t count, int32_t vbase) override { return dev.draw_indexed(k, b, ib, first, count, vbase); }
};

WorldBindings::WorldBindings(Device& d) : p(std::make_unique<Impl>(d)) {}
WorldBindings::~WorldBindings() = default;
Device& WorldBindings::device() { return *p; }
void WorldBindings::begin(const rac::level::MeshBuilder& mesh) {
    p->mesh = &mesh;
    p->frame = nullptr;
    p->layers = p->uploaded = 0;
    for (const auto& a : mesh.arrays) p->layers += static_cast<uint32_t>(a.layers.size());
}
const Image* WorldBindings::receivers(int slot, const mrpw::RenderView& view) {
    auto& frame = p->frames[slot];
    if (!frame.fill(p->dev, *p->mesh, p->layers, view)) return nullptr;
    p->frame = &frame;
    return frame.sun.image;
}
void WorldBindings::caster_matrix(const float* vp) { p->caster = vp; }

}  // namespace rac3::native
#endif
