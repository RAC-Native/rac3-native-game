# The multiplayer levels (39..55): what porting them needs

Assessment (M11, 2026-11-06), NTSC-U. Nothing of it is ported yet; what follows is what was measured with the codegen's own
tools on the setup's level images (`assets/dumps/rac3_level<N>.{bin,txt}`) and what it implies. Companion docs:
[`overlay_layout.md`](overlay_layout.md), [`main_loop.md`](main_loop.md) §6, [`memory_map.md`](memory_map.md) §3,
[`level_load.md`](level_load.md). Tools: `scratch/m11/mpmap.py <level>` (level 1's key functions found in a level by the
masked scan), `scratch/m11/mpmp.py <a> <b>` (level a paired with level b by entry, `level_map.build`),
`scratch/m11/mpentry.py <level>` (the entry's calls with their level 1 counterparts).

## 1. What they are

The level table has 51 levels: 1..14, 16..24, 26..36 (the story's, one engine relinked, generated since M10 / M11) and
39..55 (17 levels, slots 15, 25, 37, 38 empty). Levels 39..55:

- load from **0x241b80** (the story's from 0x1d5680): seven records, the last the code (level 40: 0x3c5300, 0x1861e8 bytes;
  level 1's code is 0x2263f8), entries 0x434988..0x574f88;
- their AUDIO header sector is 0 on NTSC (no level sound bank of their own; languages.md);
- their code reads 1,182 distinct addresses in **0x1d5680..0x241b80**, below their own records (level 40; the entry reads
  0x2412a8.., 0x24145c): memory the level's records do not fill. The setup's image of the level has zeros there. What the
  game puts there before a multiplayer level runs (a module of its own, the front end's data kept, or the level's own
  NOBITS laid out elsewhere) is the first thing to read (the loader's path from the main menu's multiplayer entry; `0x1d545c`
  is the level number's writer list in level_load.md §6).

  **First reading (M11, static, not checked by a run; `scratch/m11/mpgap.py`).** The region is **data, not code**: no `jal`
  of level 40 lands in it. Level 40's code builds 2,173 loads, 456 stores and 758 addresses into it by `lui` pairs (279 / 181 / 157
  distinct addresses; most at 0x240000..0x241b7f, then 0x1f0000.., 0x220000.., 0x230000..), where a story level reaches ~30
  places outside its records. It overlaps the boot module's image (0x1d5680..0x3f2618, which a multiplayer level's records start
  above, so the front end's lower part stays in memory): that part of the boot image is almost all zeros (2,791 non-zero words of
  110,912), and the boot module and level 40 name only 16 addresses there in common, 14 of them at **0x220000..0x2201c0**
  (written by the front end, read or written by the level: a candidate for the front end's hand-off of the game's set-up). So
  the region reads as the multiplayer levels' own uninitialised data laid out below their records plus, perhaps, a block the
  front end fills: the next step is a run that reaches a multiplayer level from the menu with a write watch on 0x220000..0x220200
  and the entry's first reads (0x24145c, 0x2415c0, 0x2412a8: the entry reads them right after its first call, 0x4424f8).

**They are one engine, relinked, as the story's levels are.** Level 40 against the others by their entries (`level_map.build`,
level 40 as the source):

| pair | functions paired | copies | edited | globals | segments |
|---|---|---|---|---|---|
| 40 -> 45 | 3,387 | 3,387 | 0 | 3,299 | 45 |
| 40 -> 39 | 3,102 | 3,093 | 10 | 3,058 | 76 |

So the method of M10 applies to them unchanged with a multiplayer level as the reference (level 40: the other sixteen
mapped from it, as levels 2..36 from level 1).

**Against level 1** (the masked scan with no entry pair, as for the boot module; level 40, the same within a few on 39, 45, 50,
55): 1,904 of level 1's functions paired (1,814 copies, 92 edited), 985 globals, 236 segments. The renderer the host ports by hand
and hooks is mostly there as copies:

| level 1 | | level 40 | |
|---|---|---|---|
| 0x4010d0 | draw frame (hand port `render_frame`) | 0x454b88 | **edited** |
| 0x438120 | moby pass (hand port) | 0x476be0 | copy |
| 0x4009b8 | moby pass, mode 2 (hand port) | 0x454470 | copy |
| 0x43ea78 | moby draw loop (hand port) | 0x47d0c0 | copy |
| 0x3f6ff0 | moby skinning (MRP hook) | 0x44ae38 | copy |
| 0x3ffac8 | projection set-up (widened view) | 0x453580 | copy |
| 0x4adbc0 / 0x4af6d0 / 0x4a2198 | tfrag / tie / shrub passes | 0x4c4698 / 0x4c61a8 / 0x4bdfb0 | copies |
| 0x45e810 | particles | 0x494cf0 | copy |
| 0x405580 | occlusion queries (lens flare) | 0x458ab0 | copy |
| 0x4c1d30 / 0x4c1cb0 | packet send / flip | 0x4cce00 / 0x4ccd80 | copies |
| 0x45e370 | pads | 0x494860 | copy |
| 0x428518 | level load step | 0x46eca0 | copy |
| 0x457288 | mode request | 0x48ffb0 | edited |
| 0x3ee988 | the main loop (level entry) | - | a different one (0x441988) |
| 0x405768, 0x433370, 0x3f3660, 0x4ac828 | sky, GUI draw, camera update, level exit | - | not found (edited or absent) |

The entry 0x441988 (730 words) has the main loop's shape: it calls the modes' draws (level 1's 0x4017f8, 0x401820, 0x401848,
0x401878, 0x4018d8 at 0x4552b8.., which call the draw frame), the occlusion queries, the packet send / flip, the pads, the
memory card machine (0x4304b0 / 0x42eff8), the display set 0x400470; 33 of its 115 calls (13 more are the core's) go to functions with no level 1
counterpart (the game's rules, the split screen's views, the HUD per player).

## 2. What a port needs

1. **The memory below 0x241b80**: who fills 0x1d5680..0x241b80 and with what (RE, before anything runs). If it is code, a unit of
   its own (an image like the levels'), else data the image must model.
2. **The units**: `level_unit.py` for 39..55 with level 40 as the reference (its callbacks found as level 1's were; a hand-made
   `level40` description: entries none, the callbacks, the glue, the host routines at their copies - the movie player, the delay,
   the WAD decompressor - and the hook points). About 1.8 MB of code a level: ~45 MB of C++, ~4 min and ~6 GB to build each,
   ~25 MB of binary each (17 levels: ~420 MB more).
3. **The level map from level 1** (`level_map.py`) for the host's `LV()`: 1,904 functions instead of ~4,500, so some of the 265
   addresses the host reads through `LV()` will not resolve. Each must be found (the map's report, as M10 checked levels 2..36)
   or the code using it kept off on these levels (`lv_here()`).
4. **The draw frame is edited** (0x454b88): the split screen draws the world once per player view. The hand port `render_frame`
   and the hook at the draw frame (the widened view's double run, LOD, the HUD's notes) cannot take it as level 1's: either a
   second hand port of the edited function (checked by `RAC3_PORT_CHECK` as M2's) or the hooks left off on these levels and the
   generated function run. The moby pass, the draw loop, the passes and the skinning are copies: their hooks and ports apply
   through the map.
5. **The renderers**: the batch MRP needs nothing per level. rac1's renderer (`RAC3_RENDERER=mrp1`) needs the setup's assets of
   these levels (the export runs per level) and a capture per view: its world scene and projection are built for one camera
   (`Capture::view`); with two to four views a frame, a scene per view (or the views' ranges left to the replica).
6. **The widened view**: per view, the projection is set up per player (the copy 0x453580): the double run's widening has to
   widen each view and the split screen's viewports; the HUD's wide layout per view. Until then the original view only.
7. **The pads**: two to four players (the multitap: libpad's ports 1 and 2, libmtap). The host has the first pad and the keyboard
   (`src/game/lib/libpad.h`); more pads need their slots and the controls file's bindings per player.
8. **The rules and the front end**: the multiplayer menus (the boot module's front end: game type, map, bots, the profiles on the
   memory card) and the online play (DNAS / NetGUI: out of scope, status.md). A local game reached from the menu is the target.
9. **The proofs**, as M10's per level: reach it (the debug menu's level jump needs the multiplayer set-up the menu makes:
   players, game type), 5,400 frames, no unported call, no address the map lacks, the port checks, hooks on / off.

Order: 1 (RE), 2 + 3 with the hooks off on these levels (the generated code alone, the batch MRP), the menu's path to a local
game, then 4..7.
