#pragma once
// runtime/vk/vk_context.h — forwarding header (stage A2 of the shared engine, docs/architecture.md, engine/): the Vulkan device
// context lives in the engine now, engine/src/rac/vk/vk_context.{h,cpp} (rac::vk), rac3's code apart from names; every variable
// keeps its name (RAC3_VK_FAIL, RAC3_VK_VALIDATION ...). RAC3's code keeps calling vk::... : rac3::vk stays a namespace of RAC3's
// own (an alias could not hold vk::shaders, the shaders built by tools/gen_vk_shaders.py) that shows the engine's names too.
#include <rac/vk/vk_context.h>

namespace rac3::vk {
using namespace ::rac::vk;
}  // namespace rac3::vk
