# Checking world visibility

With the engine pinned by dev (0.1.33), run a headless tour with `RAC3_NATIVE_WORLD=check`. For a window use
`RAC3_NATIVE_WORLD=check ./build/rac3-native --debug-tools` from the directory with the installed assets.
Leave the variable unset to use [World Renderer](settings.md#world-renderer) in Options > Display. The check never submits a draw.

The game thread reads the level tables using the active address map and gets texture indices from
`world.mrpw`. The three MRPT files must be alongside it (or in the setup pack under the usual path).
Only billboard pixels come from GS memory, after draining pending transfers. Each level load reports
time, model payload bytes, classes or chunks that could not be decoded and triangles lacking textures.
The payload excludes allocator overhead, scratch buffers and mutable copies. It is not process RSS.

The three hand ports record the instances they accept before writing their chains. At the end of the
observed draw frame, after lighting and before the wide view is restored, the check compares these records
with `cull_world`. It counts each visible instance once. Bits 0 to 2 of the detail mask are detail levels,
bit 3 is the far shrub image. A fading shrub can set two bits. The first discrepancies identify the level,
frame, kind, instance and both masks. The summary on level change and at exit distinguishes omissions,
additions, different masks and unmapped records. An unavailable pass ran without the hand port and has no
reference decisions. It is excluded from the comparison. Disabled passes count toward neither total.

## Drawing with rac/scene

Build with glslc and the same engine revision as above. Run with
`RAC3_RENDERER=vulkan RAC3_NATIVE_WORLD=draw ./build/rac3-native --debug-tools`
with Graphics set to Original or Enhanced. OpenGL, Direct3D 12 and missing level data use
the previous path. Look for `[native-world]` in the log for the level, anisotropy,
draw list size, unlit ties and fallback reason.

The first frame of a level keeps all three chains. Its ID selects the matching
camera, instance list, lighting changes and moving placements. At the first terrain,
tie or shrub mark the renderer binds the GS target and uses its XYOFFSET, ZBUF format
and scale. A successful draw consumes all three marks. Sky, mobys, effects and the
HUD continue to use their existing paths.

Once the draw thread confirms that it drew this load, each world pass in the picture
run leaves a 32-byte DMA marker in place of its geometry. The game still selects
detail, updates morph and relight lists, allocates tie colour slots and records material
flags. The scene worker skips the corresponding captures and VU1 walks. The hidden
narrow run keeps its packets. A marker alone cannot replay a Classic pass.

When comparing memory use `RAC3_RAMHASH_MASK=packets` on both runs. This masks
the current packet buffers. It still reports saved packet pointers, scratch lists,
old buffer contents after a level change and the GS readback used by the pause menu.
Compare the behaviour traces separately and inspect any remaining RAM changes.

For a three-way comparison keep the tour, asset directory and graphics settings the same.
Use `RAC3_RENDERER=vulkan,batch` for the VU1 reference, `RAC3_RENDERER=vulkan`
for Classic and add `RAC3_NATIVE_WORLD=draw` for the scene. The `check` and
`draw` modes are mutually exclusive.

## Shared setup with sun casters

Both readers use the address map and file decoder in `src/native/level_adapter.cpp`.
The caster worker only reads files. The game thread matches the active terrain against
the live records and supplies the UV matrices and alpha thresholds for drawing.
The two renderers share a Vulkan device and shader table on the render thread.
Each keeps its own level model and frame data. The first user of a Vulkan frame
resets the shared descriptor pool. The picture continues recording into that pool.

## Graphics Enhanced

Select Native in Display and Enhanced in Graphics. Changing either while paused
takes effect on resuming. See [the lighting interfaces](native-enhanced.md) for
what is shared. The game still computes the lighting frame once. The sun uses its
off-camera casters as before. While those load, the visible world casts instead.
For a local light that needs the world, each cube face uses the visible scene
meshes inside that face. The game continues to handle moby shadows.

The scene vertex programs provide world positions relative to the camera.
Classic reconstructs them using the VU's absolute W. Its depth numerator is
the projection's Z translation times the absolute VU numerator. Dividing by
the scene's depth numerator gives the scale for lighting, 0.765 in the
level 1 reference view. Apply it about the eye for receivers and visible
casters only. The GS still needs the original scene depth. Use
`RAC3_SHADOW_DEBUG=4` to check the coordinate grid at the player's feet.

The three receiver variants use the game's light block, shadow views and material
functions. The material lookup follows each layer back to its original texture
bank and index. The device's comparison sampler filters the sun. For a cube,
a depth gather and four comparisons reproduce the bilinear filter. The post
pass uses the same GS target and the projection saved with the world frame.

For comparisons use Classic Enhanced for the effect of lighting. The batch
reference shows the original geometry and colours without Enhanced effects.

### Frame alpha in both graphics modes

The bloom packet tests whether the stored alpha times 64/128 exceeds 64.
A scene texture normally stores twice the GS alpha, capped at 255. That
loses the distinction between ordinary opaque surfaces (128) and the ties
that should light up (above 128). When every texel of a tie layer is
opaque and some exceed 128, the device adapter keeps the GS alpha bytes in
that layer. The opaque receivers use the layer flag to write those values
to the frame. The drop-shadow pass raises lower values to 128, preserving
the brighter ones. The game's own effect still produces the halos.
