# The Vulkan renderer

rac1-native-game's Vulkan backend (its docs/vulkan.md), carried over to RAC3 in M23: Options > Graphics > **Renderer** (Vulkan or
OpenGL), or `RAC3_RENDERER=vulkan` / `opengl` for one run. It draws what the OpenGL path draws - the GS replica's primitives (the
2D, the HUD, the effects, the render targets, the Z buffer views of level 8's haze), rac1's world renderer at the replica's places
(tfrag with its compute program, ties, shrubs, the sky, the mobys), the [modern lighting](lighting.md) (the sun's cascades, the point
lights' cube shadows, the occlusion modes, sun rays), the [ambient particles](particles.md) - from the same decisions; only the API
calls differ. Nothing of the game's state depends on it but the pictures the game reads back (the pause menu's stored frame, the lens
flare's occlusion queries: [Rendering](rendering.md)), which are the same pictures within a driver's rounding.

The renderer is read once, when the window is made: a change on the Graphics page takes effect at the next start. When Vulkan cannot
start, or the last Vulkan run went wrong, the game opens with OpenGL and says why; the saved choice is kept.

## Choosing it

The preferences (`graphics_options.txt`) say `renderer auto` until the player chooses the row: Vulkan in a window (OpenGL when it
cannot start; the row shows the renderer running), OpenGL in a headless run, so the tests' pictures do not move. Choosing the row
writes `renderer opengl` or `renderer vulkan` with `renderer_set 1`; a file without `renderer_set` is read as auto (rac1's rule). The
row (first on the Graphics page, in the five languages: Renderer, Moteur de rendu, Renderer, Renderizador, Renderer) shows the
choice, and the renderer running beside it when it is the other one: `Vulkan (OpenGL)`.

`RAC3_RENDERER` takes comma-separated words: `vulkan` (or `vk`), `opengl` (`gl`), `auto` (the auto path headless too, the safety net
included) choose the API; `batch` / `mrp1` still choose the MRP (docs/rendering.md). A headless run with `RAC3_RENDERER=vulkan` makes
an invisible GLFW window without a GL context and no swapchain, and draws into the frame's own image, read back for the screenshots:
the same test runs as OpenGL's.

At the start the log names the device (`[vk] <name>, Vulkan x.y.z, driver ...`) and checks what the renderer relies on (rac1's list:
dynamic rendering, synchronization2, scalar block layout, cube arrays, multi-draw indirect, depth clamp, clip distances, dual-source
blending, subgroup ballot, 128 bytes of push constants, the target formats); a device missing one is passed over, then OpenGL.

## When Vulkan cannot start

rac1's safety net (`src/host/vk_safety.{h,cpp}`), as rac1's docs/vulkan.md describes it: the shaders built (glslc), a Vulkan 1.3
loader and driver, a device that passes the check, and the last Vulkan run's markers in the settings' folder (`vk_start_pending`,
written before the start and removed after 600 frames or a normal close; `vk_failed`, written when the device is lost): either sends
every start to OpenGL until the player chooses the Renderer row again. The log's line:

```
[renderer] OpenGL instead of Vulkan: <the reason>
```

Each path can be tried headless with fake failures, rac1's: `RAC3_VK_FAIL=loader|check|first|crash|lost`, the markers with
`RAC3_RENDERER=auto RAC3_VK_MARKERS=1` (or a preferences file with `renderer vulkan`, `XDG_CONFIG_HOME` / `RAC3_GRAPHICS_FILE`).

## How it is built

- `runtime/vk/vk_context.{h,cpp}`: rac1's, as it is (ray queries left off: RAC3 has no Water Reflections), plus `read_image_region`
  (any aspect, any rectangle: the depth the occlusion queries read). The scene is drawn into an RGBA8 image with a D32S8 depth in
  OpenGL's orientation (row 0 the bottom; depth -1..1 by `VK_EXT_depth_clip_control`; the last vertex provokes), blitted onto the
  swapchain at the present, so every viewport, scissor and `gl_Position` of the OpenGL code carries over unchanged.
- The loader is volk, the headers Vulkan-Headers (rac1's releases, `cmake/dependencies.cmake`), in a library of their own (`rac3_vk`)
  linked PRIVATE by `runtime/` and the program: the definitions never reach the game's generated units, whose flags do not change.
- The shaders: `tools/gen_vk_shaders.py` (the GS replica's program, the Z buffer views', the picture) and
  `tools/gen_vk_shaders_world.py` (the world renderer's, the terrain's compute, the lighting's passes, the ambient particles: read
  from the C++ sources' GLSL and made Vulkan's, one source for both APIs), compiled to SPIR-V at build time by `glslc` into
  `build/generated_vk/`. `RAC3_VULKAN=REQUIRED` stops the configuration without a compiler; a bare `cmake` builds without them (the
  renderer then never starts).
- `runtime/gs/gs_draw.cpp` (the GS replica's drawing) keeps its OpenGL code and gains a Vulkan branch beside each GL call: the same
  decisions, the targets on vk_context's stack (`vk_bind`), a pipeline per GL state the replica sets (blend, colour mask, depth,
  the target's formats), the uniforms as push constants. `runtime/gs/gs_draw_vk.h` is the contract for the drawers at the replica's
  places: `host_bind` binds the target and names the GS state for a pipeline (`vk_pipeline_state`), `vk_ready` begins the rendering.
- `src/render/mrp_world_renderer.cpp`, `mrp_tfrag_gpu.cpp`, `mrp_lighting.cpp`, `mrp_particles.cpp`: each module's Vulkan branch
  (rac1's way: `vk::is_active()`, the GL calls only wrapped).
- `src/host/main.cpp`: the choice, the fallback, the frame begun and presented (`frame_begin` / `frame_present`), the screenshots
  read back from the frame's image; the pacing's V-Sync is the present mode (a picture held for several refreshes is paced by the
  clock). `src/profiler`: rac1's `GpuApi` (Vulkan's timestamps for the GPU stages). The debug menu: ImGui's Vulkan backend.

Requirements: Vulkan 1.3 with rac1's features (above).

## What it does not do

- The batch MRP's drawers (`RAC3_RENDERER=batch`, `RAC3_MRP_*` check modes): OpenGL's only; with Vulkan their batches are not drawn
  (the default renderer draws none).
- The testing comparisons that draw both ways (`RAC3_MRP_DUAL`, `gs::rt_snapshot`), `RAC3_PERF_OPAQUE=2`'s occlusion queries,
  `RAC3_MRPW_TEXCHECK`.
- Switching the renderer while the game runs.

## Checking it

```sh
KEEP_PNG=1 scratch/m23/run.sh build/rac3-native vk_ref ref 3500 3000,3500 RAC3_RENDERER=vulkan
python3 scratch/m23/imgcmp.py scratch/m23/gl_ref scratch/m23/vk_ref
```

The reference pictures are OpenGL's and stay so; a Vulkan picture is compared with OpenGL's of the same run (the results: below).

## Results (M23)
