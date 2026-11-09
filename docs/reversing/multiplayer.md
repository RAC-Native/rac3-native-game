# The multiplayer levels (39..55): what porting them needs

Assessment (M11, 2026-11-06), NTSC-U. Nothing of it is ported yet; what follows is what was measured with the codegen's own
tools on the setup's level images (`assets/dumps/rac3_level<N>.{bin,txt}`) and what it implies. Companion docs:
[`overlay_layout.md`](overlay_layout.md), [`main_loop.md`](main_loop.md) §6, [`memory_map.md`](memory_map.md) §3,
[`level_load.md`](level_load.md). Tools: `scratch/m11/mpmap.py <level>` (level 1's key functions found in a level by the
masked scan), `scratch/m11/mpmp.py <a> <b>` (level a paired with level b by entry, `level_map.build`),
`scratch/m11/mpentry.py <level>` (the entry's calls with their level 1 counterparts).

## 0. They run in another executable (M16, 2026-11-09)

**The main menu's MULTIPLAYER leaves the game for another ELF of the disc**, `cdrom0:\I5BOOTN.ELF;1` (809,864 bytes in the
disc's root, beside `SCUS_973.53`, `DEV9.IRX`, `IOPRP300.IMG`, `DNAS300.IMG`, `NETGUI/`). Measured in a headless run (the pad
script `1350:start,1550:down,1650:down,1750:cross`: MULTIPLAYER is the menu's third item, under LOAD GAME and NEW GAME) and
read in the code:

- the menu's choice calls **0x398040**: argv[1] = `"BOPT="` (0x1d5f00) followed by the boot options word as 16 hex digits
  (0x13b0c8: the screen mode bit 0x1d5520, the screen settings at 0x143950 + 0x08 / 0x0c / 0x10 / 0xad / 0xb7, the language
  `<< 0x19`, the halves 0x1d4d08 / 0x1d4d0c; the word boot_sequence.md and languages.md read at the boot), argv[0] = the stack
  pointer (not written), argc 2, argv at 0x1d9fc8 (gp - 0x28e8); then **0x397fb8**(path, argc, argv): the sound stopped
  (0x38a5c0(5)), the CD drained, 0x3a56f0, 0x3a2818, 0x3a1ee8, **scePadEnd 0x12ef10**, 0x121b38 (the SIF's end), then
  **LoadExecPS2** (the wrapper 0x124ed8, syscall 6). 0x3824c8 is the same call for the Sly 2 demo (`cdrom0:\SLY2\SLY2.ELF;1`,
  no arguments).
- (MULTIPLAYER TUTORIAL, the fourth item, is a movie of 121.6 s played by the story's executable, sector 0x97aa1: no level.)
- So **nothing is handed off in memory**: LoadExecPS2 resets the EE and loads the new ELF; the only hand-off is that argv
  string (the boot options). The candidate block 0x220000..0x2201c0 of the M11 reading below is no hand-off (see the layout).
- **The port stops there today**: scePadEnd is not a host stand-in (`src/game/lib/libpad.h` has the pad's other calls), so
  0x12ef10 runs libpad's own code, whose RPC to padman (client 0x15bb40, never bound: the host's libpad never binds it) fails
  and is retried for ever (0x12fd50's loop at 0x12fda0): the frames stop at the menu, 100% CPU. And the host does not do
  LoadExecPS2 (`runtime/kernel/ee_kernel.cpp`: "leaving the game for another ELF, which the host does not do").

**I5BOOTN.ELF is packed by the same stub** as SCUS_973.53 (the same loader code; only the buffer differs, the stub's own
lui / addiu at 0x800498: 0x8c5f00 instead of 0x8bc700). `rac3-unpack <dir> <elf> <name>` unpacks it (the setup does, to
`assets/dumps/rac3_mp_main.{bin,records.txt}` and `_hi.bin`). Its records (entry **0x192e08**):

| records | what (by the layout and the code) | SCUS_973.53's |
|---|---|---|
| 0x100080..0x118e40, 0x118e80..0x19d690 (code, 542,736 bytes), 0x19d700.., 0x1b3480.. (data), 0x1c2c80..0x2408a0 (bss), 0x240900..0x241b48 | **the multiplayer's core**: SCUS's core relinked with more (the network libraries and the rest: 3.5 times SCUS's 156,832 bytes of core code) | 0x100080..0x1d5640 |
| 0x241b80 (0x2588), 0x244180..0x2785d0 (bss), 0x278600, 0x27b080.., 0x27b200..0x2a09c8 (code, 153,544 bytes) | **its front end** (the multiplayer menus), where the multiplayer levels load (0x241b80), as SCUS's boot module sits where the story's load (0x1d5680) | 0x1d5680..0x3f2618 |
| 0x1800000..0x1869a9c | the same bytes as SCUS's | |

- **The multiplayer levels call the multiplayer's core**: level 40's code makes 764 calls to 157 functions below
  0x241b80 (0x118e98..0x19d650); 152 of them start a function in I5BOOTN's core, 4 in SCUS's (`scratch/m16/mpcore.py`).
- So **the region 0x1d5680..0x241b80** the levels read (§1) is **the multiplayer core's data and bss** (0x19d700..0x2408a0,
  0x240900..), not a front-end hand-off: 0x220000..0x2201c0 lies in its bss. The setup's images of levels 39..55
  (`tools/codegen/level_image.py`) lay them over SCUS's core: wrong below 0x241b80 (their own records are right, and so is
  the level-to-level pairing below). They must be laid over `rac3_mp_main.bin`.
- **The two cores** (`scratch/m16/corecmp.py`: each function start of SCUS's core, its masked listing searched in
  I5BOOTN's core code): of 634, 465 found once (157,324 of the 166,840 bytes listed), 145 several times, 24 not found
  (short ones). At the multiplayer's addresses, e.g.: load_overlay 0x13aff8 -> 0x193058, cd_read_sync 0x13d290 -> 0x194fc8,
  the 989snd client 0x13c578 -> 0x1942b0, scePadInit 0x12ec90 -> 0x13c268, scePadEnd 0x12ef10 -> 0x13c4e8, sceMtapInit
  0x12ea38 -> 0x13bf90, libmc 0x12da60 -> 0x13af60, the LoadExecPS2 wrapper 0x124ed8 -> 0x12d318. Of the host's 210
  stand-ins at core addresses (`// orig: 0x001xxxxx` in the headers), the scan finds 45; the others are the syscall stubs
  (four words: found by their pattern, not by the scan) and short wrappers.

**What this changes.** The multiplayer levels cannot be generated and run as the story's were (M10 / M11: a unit per level
over the one core the host runs): they need **the multiplayer's executable as a second program** first:

1. LoadExecPS2 in the host (both ways: the menu's MULTIPLAYER to I5BOOTN.ELF with its BOPT, and I5BOOTN's way back to
   SCUS_973.53 and to SLY2.ELF): the EE's memory, the kernel's state, the IOP's modules and the GS reset, the new ELF's
   stub run (the ported loader: `stub_unpack` reads its buffer from the stub since M16), its crt0 entered; and scePadEnd
   (0x12ef10, and its copy) as a host stand-in (a change of `libpad.h`: the generated code made again).
2. The multiplayer core and front end as generated units of their own (as `core_init`, `front_init`, `front_main` from
   `rac3_main.bin`), and the dispatcher's tables per program: the two cores put different code at the same addresses
   (0x100000..0x241b80), so every address the dispatcher, the hooks and the hand-written code key by needs the program
   beside it (as the overlays are today), and the host's stand-ins (`orig:` declarations) their I5BOOTN addresses (a map
   as the levels', from the scan above).
3. The IOP: I5BOOTN sends its own modules (the network's: DEV9, the stack, DNAS from `IOPRP300.IMG` / `DNAS300.IMG`); the
   host's IOP must answer them as a PS2 with no network adapter, so that a local game is offered.
4. Then the multiplayer levels' images over `rac3_mp_main.bin` (`level_image.py`), their units with level 40 as the
   reference (§1, §2 below: the overlay-to-overlay pairing stands), the menus' path to a local game (players: the multitap,
   two to four pads, §2.7), and §2's items 4..9.

Until then the multiplayer levels stay unported, and MULTIPLAYER stops the game at the menu (above).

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

  **First reading (M11, static, not checked by a run; `scratch/m11/mpgap.py`; superseded by §0: the region is the
  multiplayer core's data and bss, the level images used here had SCUS's core below the records).** The region is **data, not code**: no `jal`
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

(Item 1 is answered by §0: the multiplayer's own core; §0's four steps come before items 2..9.) Order (M11's): 1 (RE), 2 + 3 with the hooks off on these levels (the generated code alone, the batch MRP), the menu's path to a local
game, then 4..7.
