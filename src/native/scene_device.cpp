#include <native/scene_device.h>

#if RAC3_HAS_NATIVE_CASTERS
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>
#include <rac/scene/shaders.h>
#include <rac/vk/gpu_vk_device.h>
#include <rac/vk/vk_backend.h>

#include <cstdio>
#include <mutex>
#include <string>

namespace rac3::native {

std::shared_ptr<rac::gpu::Device> scene_device() {
    // The shutdown callbacks can run in either order. Never keep a device across Vulkan restarts.
    static std::weak_ptr<rac::gpu::Device> current;
    if (auto device = current.lock()) return device;
    if (!vk::is_active() || vk::backend() != vk::Backend::kVulkan) return {};

    static std::mutex queue;
    std::shared_ptr<rac::gpu::Device> device = rac::vk::create_gpu_device(rac::vk::gpu_context_from_rac_vk(&queue));
    auto shaders = rac::scene::scene_shaders(kFirstShader);
    // Only the lit world receivers use the game's maps and material table.
    // Keep the scene vertex programs, including their near-plane variants.
    constexpr auto lit = rac::scene::scene_shader_ids(kFirstShader).lit;
    for (auto& s : shaders) {
        const auto use = [&](const auto& words) { s.code = words; s.size = sizeof words; };
        if (s.id == lit + rac::scene::kLitWorldFrag) use(vk::shaders::kNativeFs);
        if (s.id == lit + rac::scene::kLitWorldCutoutFrag) use(vk::shaders::kNativeCutoutFs);
        if (s.id == lit + rac::scene::kLitWorldFringeFrag) use(vk::shaders::kNativeFringeFs);
    }
    shaders.push_back({rac::scene::scene_shader_ids(kFirstShader).end, rac::gpu::ShaderStage::Fragment,
                       vk::shaders::kNativeOpaqueFs, sizeof vk::shaders::kNativeOpaqueFs});
    rac::gpu::ShaderTable table;
    table.blobs = shaders.data();
    table.count = static_cast<uint32_t>(shaders.size());
    std::string error = "no Vulkan device";
    if (!device || !device->init(table, vk::kFramesInFlight, error)) {
        std::fprintf(stderr, "[native-world] Classic, no native sun casters: %s\n", error.c_str());
        return {};
    }
    current = device;
    return device;
}

}  // namespace rac3::native
#endif
