// The Vulkan backend's switch, a stub: rac1-native-game's renderer (src/game/render there) draws through OpenGL or, when its
// Vulkan context is up, through Vulkan, testing vk::is_active() at each choice. RAC3 has no Vulkan backend: the renderer's
// files carried over (docs/renderer-port.md) keep their tests and always take the OpenGL path.
#ifndef RAC3_RUNTIME_VK_VK_CONTEXT_H
#define RAC3_RUNTIME_VK_VK_CONTEXT_H

namespace rac3::vk {

// Whether the frame is drawn through Vulkan: never here.
inline bool is_active() { return false; }

}  // namespace rac3::vk

#endif
