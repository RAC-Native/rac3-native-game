// (M23) The GS replica's drawing with Vulkan (docs/vulkan.md): what the host's own drawers at the replica's places (gs_draw.h
// Viewport::world_3d: the world renderer, the lighting, the ambient particles) need of it when the frame is drawn with Vulkan.
// host_bind binds the target (a render target pushed on vk_context's stack, or the frame's own) and sets the viewport and the
// scissor as the replica would; the rest of the GS state it names in HostState (vk_*), which vk_pipeline_state puts in a pipeline's
// description. Program code only (src/render, src/host): it includes the Vulkan headers, which the game's units never see.
#ifndef RAC3_RUNTIME_GS_GS_DRAW_VK_H
#define RAC3_RUNTIME_GS_GS_DRAW_VK_H

#include <runtime/gs/gs_draw.h>
#include <runtime/vk/vk_context.h>

namespace rac3::gs {

// orig: (none) the blend, the colour write mask and the depth test / writes / compare a HostState names, into `d` (the AFAIL split's
// passes and RGB_ONLY are the drawer's: as the replica's, gs_draw.cpp issue()); the target's formats are the bound target's (a
// pipeline made inside the frame)
void vk_pipeline_state(const HostState& hs, vk::GraphicsPipelineDesc& d);
// orig: (none) the bound target's images in their attachment layouts and its rendering begun, the blend constant (FIX) set: before a
// draw. `fix` < 0: the constants left as they are
void vk_ready(float fix = -1.0f);
// orig: (none) the bound target: its colour and depth images (the frame's own: vk_context's main images), -1 the frame's own
int vk_bound_page();
vk::GpuImage* vk_bound_color();
vk::GpuImage* vk_bound_depth();
// orig: (none) the colour image of the render target at frame page `fbp` (nullptr: none), and its size in GS pixels
vk::GpuImage* vk_rt_color(uint32_t fbp, int* lw = nullptr, int* lh = nullptr);
// orig: (none) the depth image of the render target at frame page `fbp` (nullptr: none)
vk::GpuImage* vk_rt_depth(uint32_t fbp);
// orig: (none) (M58, testing) the copy of that target its own primitives sample, as the last of them left it (nullptr: none)
vk::GpuImage* vk_rt_copy(uint32_t fbp);
// orig: (none) (M58, each frame before it is drawn, with either renderer: M59's perf_original_on) whether the frame is Graphics Original's: what the colour targets are made like (without
// the driver's compression on AMD's GPUs); those made the other way are made again, with what they hold
void vk_targets_original(bool original);
// orig: (none) the bound target popped (the frame's own bound again): before a drawer pushes a target of its own
void vk_unbind();
// orig: (none) the image a texture of the replica's cache stands for (TEX0, TEXA, the image the kick sampled; uploaded when stale, as
// texture_for), for a drawer that samples the GS's textures
vk::GpuImage* vk_texture_for(const Gs& gs, uint64_t tex0, uint64_t texa, const TexImage* img);

}  // namespace rac3::gs

#endif
