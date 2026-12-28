#pragma once

#include <rac/facade/gpu_device.h>
#include <memory>

namespace rac3::native {

inline constexpr rac::gpu::ShaderId kFirstShader = 1;

// Render thread only. Each renderer releases its reference after its own GPU resources.
std::shared_ptr<rac::gpu::Device> scene_device();

}  // namespace rac3::native
