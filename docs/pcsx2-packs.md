# PCSX2 texture packs in RAC3

## Playing with a PCSX2 pack

In the launcher, open the game's **Settings > Textures**. Choose the folder named
after the disc, its `replacements` directory or the ZIP. It stays in place and starts
enabled. **Options > Mods** shares that switch. Removing a launcher selection leaves
its files alone. No pack is included. Missing images use the game's own textures.

Manual installation is also supported. Keep the pack's original names. For example, put the folder at
`mods/textures/SCES-52456/replacements/` or drop `SCES-52456.zip` in `mods/`.
Use the serial on your own pack. The game recognizes its supported regions separately.
A named folder above `textures` lets you install several packs for one serial.
Upper and lower case both work. No setup or conversion is required.

Open **Options > Mods** from the title, switch on the PCSX2 row and restart. Manually installed packs start off.
For each key the first enabled pack in folder order with a readable file wins. Broken or unmatched
entries leave the original in place when no other entry matches. PNG and DDS work. Keep the
game's HD fonts and icons selected to use them. Different disc regions, mip choices and animated
palettes can leave some surfaces unchanged. Large packs use smaller mip levels to limit memory.
See the [engine report](../engine/docs/pcsx2-packs.md) for limits and diagnostic results.

## Original investigation


Source map at 1d936ee. These observations predate the integration.

## Original data

* `src/formats/level_core.cpp` reads CoreIndex, GsRam and CoreData from the level's primary file. The engine's
  `rac/formats/level_core.cpp` reads the four class texture tables, with dimensions, T8 indices, CSM1 CT32 palettes
  and mip counts. Base and second levels come from core data, subsequent levels from GS RAM when present.
  Particle and effect records use offsets into their own banks. `src/setup/level_core_tool.cpp` exports all six
  kinds to MRPT. Start from the original generation, before another mod's table is selected.
* For native terrain, ties and shrubs, `src/native/level_adapter.cpp` reads MRPT in `textures_at` and reconstructs
  texture names in `read_world_files`. By then the live upload has replaced names with addresses. Preserve the
  source key alongside each `OwnTextures` entry before `MeshBuilder::arrange` groups layers. Keep the receiver's
  alpha in `world_bindings.cpp` consistent with the final image, including any generated mips.
* For the MRP world path, `src/render/mrp_world_renderer.cpp` gathers tables in `level_texture_files`, preloads
  in `read_level_textures` and expands palettes in `load_textures` and the Vulkan upload. Resolve before grouping
  by dimensions and testing opacity. `mrp_moby_renderer.cpp` supplies level and armor tables and maps local slots
  through `moby_prim_texture`. Keep worn skins in control of their own layers.
* Special moby slots, missing/global entries, sky and particle draws can take pictures from the GS walk
  (`mrp_world_scene.cpp`, `WorldMark::textures`, `mrp_world_renderer.cpp::gs_texture`). A table-only adapter
  misses these. Preserve the identity on the snapshot before that walk releases its memory.

## GS and interface

The engine's `src/rac/ps2/forms/gs_emu/rac3/gs_emu.cpp` owns the GS memory, pixel addressing, CLUT reads,
`texture_at_kick`, partial updates and mip snapshots. Capture state at the kick, with CLAMP and the real mip
range. Use the bytes valid then, before synthesizing absent levels or updating a decoded image in place.
`runtime/gs/gs_draw.cpp` consumes snapshots for menus, HUD, effects and fallback geometry. Its GPU targets can
be newer than local memory. Leave feedback and target copies alone.

`src/host/menu_font.h` reads the boot bank's separate sheet and palette offsets, glyph metrics and CLAMP.
It combines a 256×128 T4 sheet and a 64×64 T8 button sheet into a host atlas. Its final pixels cannot reproduce
a sheet or glyph key. Keep host lettering and icons out of lookup. Only consider original GS draws that survive
the UI choice, using the specific region and palette for each glyph.

Verify both world paths, a skin switch, a global moby, a HUD with mixed fonts and a particle pass after the
world and near-floor work has landed. Recheck all paths against dev before implementation.
