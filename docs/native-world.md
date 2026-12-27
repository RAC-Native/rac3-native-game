# Checking world visibility

With the engine at `8a59a8f`, run a headless tour with `RAC3_NATIVE_WORLD=check`. For a window use
`RAC3_NATIVE_WORLD=check ./build/rac3-native --debug-tools` from the directory with the installed assets.
Leave the variable unset for the usual path. The check never submits a draw.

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
