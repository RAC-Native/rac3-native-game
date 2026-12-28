#include <native/scene_device.h>

#if RAC3_HAS_NATIVE_CASTERS
#include <runtime/vk/vk_context.h>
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
    const auto shaders = rac::scene::scene_shaders(kFirstShader);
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
