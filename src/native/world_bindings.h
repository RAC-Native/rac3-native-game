#pragma once

#include <rac/facade/gpu_device.h>
#include <memory>

namespace rac::level {
struct LevelModel;
}
namespace rac3::mrpw {
struct RenderView;
}

namespace rac3::native {

// A view of the shared device just for LevelDrawer. The scene knows texture
// arrays and layers. Only the game knows which material and lamps they use.
class WorldBindings {
public:
    explicit WorldBindings(rac::gpu::Device& device);
    ~WorldBindings();
    rac::gpu::Device& device();
    void begin(const rac::level::LevelModel& model);
    bool receivers(int slot, const mrpw::RenderView& view, bool lit, float light_scale, const rac::gpu::Image*& sun);
    void caster_matrix(const float* vp);

private:
    struct Impl;
    std::unique_ptr<Impl> p;
};

}  // namespace rac3::native
