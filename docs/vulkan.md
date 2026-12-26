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

`RAC3_RENDERER` takes comma-separated words: `vulkan` (or `vk`), `d3d12` (`dx12`, [below](#directx-12-windows)), `opengl` (`gl`), `auto` (the auto path headless
too) choose the API; `batch` / `mrp1` still choose the MRP (docs/rendering.md). A headless run with `RAC3_RENDERER=vulkan` makes
an invisible GLFW window without a GL context and no swapchain, and draws into the frame's own image, read back for the screenshots:
the same test runs as OpenGL's.

At the start the log names the device (`[vk] <name>, Vulkan x.y.z, driver ...`) and checks what the renderer relies on (rac1's list:
dynamic rendering, synchronization2, scalar block layout, cube arrays, multi-draw indirect, depth clamp, clip distances, dual-source
blending, subgroup ballot, 128 bytes of push constants, the target formats); a device missing one is passed over, then OpenGL.

## When Vulkan cannot start

A start on Vulkan needs the shaders built (glslc), a Vulkan 1.3 loader and driver, and a device that passes the check. Without one of
them the game opens with OpenGL, tried again at every start. The log's line:

```
[renderer] OpenGL instead of Vulkan: <the reason>
```

Each path can be tried headless with fake failures, rac1's: `RAC3_VK_FAIL=loader|check|first|lost`, with `RAC3_RENDERER=auto` (or a
preferences file with `renderer vulkan`, `XDG_CONFIG_HOME` / `RAC3_GRAPHICS_FILE`).

## After a crash: safe mode

A crash, or a lost graphics card, does not change the renderer. The next start asks, in a small window of its own before the game's:
start normally, or in safe mode (the engine's [docs/crash-reports.md](../engine/docs/crash-reports.md), "The next start"). Closing the
game with Alt+F4, the window's X or Exit to Desktop is no crash, also while a level loads.

Safe mode (`graphics_set_safe_mode`, `src/enhance/graphics.h`) is OpenGL and every Graphics row at its default (4:3, Original), in a
640 x 480 window, for that run only, whatever the preferences or `RAC3_RENDERER` say. The preferences file stays the player's: only the
rows changed in that run are written, so choosing OpenGL there keeps it. `rac3-safe-mode-test` checks this without a disc.

`RAC3_SAFE_MODE=0` never asks, `1` starts in safe mode, `ask` asks whatever happened. To try it: `RAC3_CRASH_TEST=5`, then start again.

## DirectX 12 (Windows)

The same renderer can run on Direct3D 12: RAC3 goes on calling `rac::vk` and recording Vulkan commands, and the engine's layer carries
them out (engine `docs/d3d12.md`). On Windows, in a build that has it, the Renderer row has a third value, **DirectX 12**
(`renderer d3d12` in the preferences), and `RAC3_RENDERER=d3d12` chooses it for one run. **Vulkan stays the default**: `auto` never
picks Direct3D 12. When it cannot start, the game tries Vulkan, then OpenGL, and the log says why
(`[renderer] Vulkan instead of Direct3D 12: <the reason>`); the saved choice is kept. The markers above cover it too. A build without
it reads `renderer d3d12` as Vulkan and shows two values.

- **The build**: `-DRAC3_D3D12=AUTO` (the default: in when the tools and the engine have what it needs, else a line says what is
  missing), `REQUIRED` (an error instead), `OFF`. It needs glslc, `spirv-cross` and DXC 1.9.2609 or later (`engine/tools/rac_setup/windows/toolchain.ps1`
  fetches the last two), and an engine later than v0.1.26 (its layer has `set_start_shaders`). Outside Windows nothing of it is built.
- **The shaders**: `tools/gen_d3d12_shaders.py` gives the shaders of `tools/gen_vk_shaders.py` to the engine's generator. A new Vulkan
  shader is taken by itself; one that DXC refuses stops a Windows build that has Direct3D 12, so try the script after adding one.
- **What it leaves out**: the Vulkan paths behind the optional features (the vertices written by the GPU, the indirect draws with a
  count, the compute post passes, the compression control): the picture is the ordinary path's, slower.
- **Every pipeline without the game**: `cmake --build <build dir> --target rac3-d3d12-pipelines`, then run
  `<build dir>/rac3-d3d12-pipelines.exe`: it makes each one on this machine's device and prints the driver's words for one it refuses.
  Run it on Windows after any change to the shaders: Wine takes what a real driver refuses.
- **Trying the fallback**: `RAC3_D3D12_FAIL=device` (no device passes), `pipeline` (the world's shaders refused at the start) or `lost`;
  the rest of the variables: engine `docs/d3d12.md`, section 4.

**The first run on Windows** (RTX 3050 Ti, 2026-12-25) drew the effects and no world: the driver refused 14 of the 75 shaders, whose push
constants had no register (engine `docs/d3d12.md`, section 3). Fixed the same day, and Microsoft's validator now takes all 75 with their
root signatures. **Not verified yet**: the levels beside Vulkan's, on Windows, after the fix.

## How it is built

- The device context, since stage A2 the engine's `engine/src/rac/vk/vk_context.{h,cpp}` (`rac::vk`; once `runtime/vk/vk_context.*`,
  whose header forwards): rac1's at first (ray queries left off: RAC3 has no Water Reflections), plus `read_image_region`
  (any aspect, any rectangle: the depth the occlusion queries read). The scene is drawn into an RGBA8 image with a D32S8 depth in
  OpenGL's orientation (row 0 the bottom; depth -1..1 by `VK_EXT_depth_clip_control`; the last vertex provokes), blitted onto the
  swapchain at the present, so every viewport, scissor and `gl_Position` of the OpenGL code carries over unchanged.
- The loader is volk, the headers Vulkan-Headers (rac1's releases, `cmake/dependencies.cmake`), in the engine's `rac::vk` and RAC3's
  `rac3_vk` (the shaders alone since A2), linked PRIVATE by `runtime/`, the debug tools and the program: the definitions never reach the game's generated units, whose flags do not change.
- The shaders: `tools/gen_vk_shaders.py` (the GS replica's program, the Z buffer views', the picture) and
  `tools/gen_vk_shaders_world.py` (the world renderer's, the terrain's compute, the lighting's passes, the ambient particles: read
  from the C++ sources' GLSL and made Vulkan's, one source for both APIs), compiled to SPIR-V at build time by `glslc` into
  `build/generated_vk/`. `RAC3_VULKAN=REQUIRED` stops the configuration without a compiler; a bare `cmake` builds without them (the
  renderer then never starts: `main.cpp` calls `vk::init_no_shaders` instead of `vk::init`).
- `runtime/gs/gs_draw.cpp` (the GS replica's drawing) keeps its OpenGL code and gains a Vulkan branch beside each GL call: the same
  decisions, the targets on vk_context's stack (`vk_bind`), a pipeline per GL state the replica sets (blend, colour mask, depth,
  the target's formats), the uniforms as push constants. `runtime/gs/gs_draw_vk.h` is the contract for the drawers at the replica's
  places: `host_bind` binds the target and names the GS state for a pipeline (`vk_pipeline_state`), `vk_ready` begins the rendering.
- `src/render/mrp_world_renderer.cpp`, `mrp_tfrag_gpu.cpp`, `mrp_lighting.cpp`, `mrp_particles.cpp`: each module's Vulkan branch
  (rac1's way: `vk::is_active()`, the GL calls only wrapped).
- `src/host/main.cpp`: the choice, the fallback, the frame begun and presented (`frame_begin` / `frame_present`), the screenshots
  read back from the frame's image; the pacing's V-Sync is the present mode (a picture held for several refreshes is paced by the
  clock). `rac::profiler` (the engine's): rac1's `GpuApi` (Vulkan's timestamps for the GPU stages). The debug menu: ImGui's Vulkan backend.

Requirements: Vulkan 1.3 with rac1's features (above).

## What it does not do

- The batch MRP's drawers (`RAC3_RENDERER=batch`, `RAC3_MRP_*` check modes): OpenGL's only; with Vulkan they are not
  installed (the log says it in one line) and no batches are drawn (the default renderer draws none).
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

**The pictures**, headless, the same run drawn by OpenGL then by Vulkan (`scratch/m23/vkproof.sh`; `imgcmp.py`: mean |d| of 255, the
largest difference; 960 x 720), and the game's RAM every frame (`RAC3_RAMHASH`):

| Run | Defaults | Graphics Enhanced (`RAC3_GRAPHICS="graphics 1"`) |
|---|---|---|
| reference run 1649 (main menu) | 0.001, max 1 | 0.001, max 1 |
| reference run 3000 / 3500 / 4000 | 0.019 / 0.020 / 0.019, max 2 | 0.021 / 0.022 / 0.022, max 5 |
| tour 5000 / 9000 / 13000 / 17000 | 0.014 / 0.017 / 0.016 / 0.000, max 2 | 0.020 / 0.020 (0.009 % over 8, max 26) / 0.016 / 0.000 |
| levels 2, 3, 20, 31 (3900 / 4400) | 0.003 .. 0.005, max 1 .. 6 | - |
| level 8 3900 / 4400 | 0.000, max 1 / **9.9** (below) | 0.000 / **10.1** |
| RAM | the same every frame (reference run, tour, level 8); levels 2, 3, 20, 31: MBs 6-7 from 3515 / 3803, the picture the game reads back (the scene skip's), each renderer's pixels | the same (reference run, tour, level 8) |

Level 8 from frame ~4210 (the aquarium room): OpenGL's picture is the wrong one, its depth copy for the haze clipped by the scissor
(rendering.md "M23"); with the one-line fix there both agree (mean 0.018). One Vulkan tour of about six (a heavily loaded machine) lost
the moby pictures the assets do not name for a stretch (frames 5000..13000 off by up to 16 on average, `texture not known` 724,854):
its scene threads found fewer moby draws in the assets, before any drawing; the scene's counts vary from run to run on OpenGL too
(timing). Not reproduced since; open.

**The timings** (headless, level 1, frames 3001..3600 of the reference run, `RAC3_FRAME_PROF=1 RAC3_PROFILER_DUMP=600`, OpenGL and
Vulkan interleaved, two rounds, `scratch/m23/timing.sh`; a loaded machine: rac1-native and rac2's game ran beside it, so the game code's
own time moved by a fifth from run to run). ms a frame, the main thread's Draw stage CPU / its GPU time:

| Settings | OpenGL Draw CPU / GPU | Vulkan Draw CPU / GPU | DMA sink thread (both) |
|---|---|---|---|
| defaults, 960 x 720 | 7.3 / 31.6, 10.4 / 37.1 | 8.1 / 8.1, 9.7 / 8.2 | 6.8 .. 8.9 |
| Graphics Enhanced, 1920 x 1080 Fill Screen, Render Resolution x1.00 | 14.7 / 87.0, 20.6 / 86.2 | 12.7 / 22.8, 14.6 / 23.1 | 7.7 .. 9.5 |

The GPU's time is a quarter of OpenGL's (the world's many small batches, about 1,150 to 1,650 a frame and 2,300 to 3,250 draw calls,
cost the GL driver far more). The drawing's CPU time is about the same: the world renderer's per-batch work (6 ms a frame on the
reference run either way) and the replica's primitives; with OpenGL part of it runs on the driver's own threads. The frame is bound by
the game's update on the game thread (18 to 30 ms at defaults; 70 ms with the widened view's two draw frames at 16:9 / Fill Screen):
the next milestone's work (rac1's docs/performance.md, "The game's update").
