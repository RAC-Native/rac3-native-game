# rac1 -> RAC3: the cross-game function matcher

`tools/xmatch/xmatch.py` maps R&C1's functions, above all the ~2000 that rac1-native-game has ported by hand
(`// orig:` in its `src/game`), to their RAC3 counterparts, with a kind, a score, a confidence, the evidence and a
summary of what changed. It is the foundation for carrying rac1's ports (renderer hooks, moby pass, world passes,
hero, camera, HUD, menus, the dev tools' state addresses) over to RAC3, whose engine is R&C1's, updated.

Companion docs: [`main_loop.md`](main_loop.md) (the RAC3 addresses the spot checks use),
[`overlay_layout.md`](overlay_layout.md) (RAC3's boot module and level overlays), rac1-native-game's
`docs/architecture.md` (its annotations) and `tools/overlay_match/` (its masked matching, reused here).

## Running it

```
tools/xmatch/xmatch.py [--rac1 ../rac1-native-game] [--out assets/generated/xmatch] [--levels ported|none|1,2,..]
```

About two minutes and 1.2 GB of memory, Python only (no Ghidra). It reads, all of them the player's own files:

| side | what | from |
|---|---|---|
| R&C1 | the core and the boot module (`front:`) | rac1's `assets/dumps/SCUS_971.99` |
| R&C1 | Veldin's overlay (level 0: the build every rac1 port is written against), and level n's for the `Ln:` functions | rac1's ISO, through its `tools/overlay_match/overlay_match.py` (imported) |
| R&C1 | function starts, names, files | rac1's port catalog (`docs/catalog/*.md`, the census of every function), its `// orig:` annotations, the jal targets |
| RAC3 | the core and level 1's overlay; the core and the boot module (`boot:`) | `assets/dumps/rac3_level1.bin`, `rac3_main.bin` (`tools/codegen/image.py`) |
| RAC3 | function starts | `scratch/function_inventory_{lvl01,main}.csv` (Ghidra's, already made) and the jal targets |

Everything it writes is derived from the discs and stays in `assets/generated/xmatch/` (gitignored):

| file | content |
|---|---|
| `functions.txt` | `fn <rac1> <rac3> <kind> <score> <confidence> <rac1 file>:<name> [flags] [rac3 copies]`; then `none ...` for each ported function with no counterpart. rac1 addresses are written as its annotations (plain: core or Veldin; `front:`, `Ln:`); RAC3's plain for the core and level 1, `boot:` for the boot module. "rac3 copies" lists the boot module's masked-identical copies of a level-1 function |
| `coverage.txt` | the ported functions with a counterpart, by subsystem and by rac1 source file; the struct offsets that moved in the most pairs; the checks below |
| `diffs/<rac1 file>.txt` | per pair: the evidence, the struct offsets that moved (on aligned loads / stores / addiu whose base is not `$sp`, `$gp` or a built address), the calls removed / added / pointing elsewhere, the constants changed (li / andi / slti, and the floats loaded through `mtc1`) |
| `data.txt` | rac1 data address -> RAC3 address, from the pairs' aligned instructions (lui + lo, `$gp` + offset), with the votes and rac1's names for it; rac1's dev menu addresses first. `data_front.txt`: the two boot modules' |
| `spotcheck.txt` | the pairs the RAC3 docs already established, and whether the matcher found them |

`XMATCH_WHY=<rac1 hex addresses>` prints the last check's numbers for those pairs.

## The method

Function bodies on both sides are instruction words. Each game's copies are folded first: a boot module function (or
a rac1 level's) whose masked words are those of exactly one level-1 (Veldin) function is that function, and calls to
it are followed there. That leaves 5087 rac1 functions (core 658, Veldin 2058, boot module 215, the levels' own 2156)
and 5909 RAC3 ones (1025 of the boot module's ~1500 folded onto level 1's).

Then, in rounds to a fixpoint, precision first (a pair needs a unique best, by a margin, from both sides):

- **exact / masked**: the words equal with the relocated fields masked (overlay_match's mask: jal / j targets, lui
  immediates, the offsets of loads / stores / addiu not on `$sp`), the masked body unique on both sides (6 words or
  more). `exact` when the words are equal unmasked too.
- **call**: the callee (or code pointer) at the same aligned place in a matched pair alike enough (similarity >= 0.6),
  all votes agreeing, the two bodies alike; also a matched pair's unmatched callees (or callers) paired among
  themselves. The alignment names each call to a matched function by its pair, so it never aligns a call against the
  call of another matched function.
- **fuzzy**: tokens (opcode and function field, registers and immediates abstracted), candidates by shared rare
  4-grams, similarity = mean of difflib's alignment ratio and the multiset ratio. The multiset half matters: RAC3's
  compiler schedules many functions differently, so functions that are clearly the same by position (camera_follow's
  `cam0_target_kind`) align at 0.24 but share 0.67 of their instructions. The call graph's support (matched callees
  among the candidate's callees, matched callers calling it, matched link-order neighbours) adds to the score.
- **graph**: a function rewritten beyond the tokens (the main loop: 0.37 alike) is the one calling most of its
  matched callees' counterparts, the best both ways by a margin.
- **order**: RAC3 keeps rac1's order of functions inside a unit (camera_follow.cpp's 57 functions are at
  0x3e2400..0x3e8800 in the same order, with a few new ones in between). Between two matched neighbours whose
  counterparts are close and in order, the unmatched functions of both gaps are paired (in order when the gaps hold
  as many), and a matched pair's unmatched neighbours on the same side.

A gate refuses any pair that is not masked-equal when its matched callees are mostly not the candidate's callees
(none of two or more, under a quarter of four or more). A last check drops and bans the pairs that the callers'
alignments, or their own aligned calls, contradict, and the rounds run again.

## Results (NTSC-U discs, 2026-10-27)

**1571 pairs**: masked 150, exact 85, call 590, fuzzy 474, order 254, graph 18. Confidence: high 1219, medium 152,
low 200 (high: masked-equal, or similarity >= 0.8, or >= 0.6 inside a run of the link order, with no flag; low: a
flag or similarity < 0.45).

**Ported rac1 functions with a RAC3 counterpart: 1036 / 1953 (53%), 772 of them high confidence.** By address
space, all rac1 functions: Veldin 1105 / 2058, core 422 / 658, boot module 16 / 215, levels' own 28 / 2156.

By subsystem (the ported functions; the first word of the rac1 file's name):

| subsystem | matched / ported | high | note |
|---|---|---|---|
| lib (libc, libgraph, libvu0, snd989) | 65 / 71 | 57 | the SDK libraries: snd989 39 / 42 |
| world (world_cull.h, lighting) | 20 / 22 | 16 | the world passes map almost entirely |
| render_passes.cpp | 14 / 16 | 13 | |
| arrival | 20 / 23 | 9 | |
| camera | 102 / 126 | 64 | camera.cpp 26 / 26, camera_follow.cpp 49 / 57, camera_mods 11 / 14, camera_types 13 / 22 |
| ovl_xx (ported by address) | 336 / 418 | 272 | |
| level (setup, change, load) | 43 / 56 | 31 | level_change.cpp 7 / 7, level_setup.cpp 30 / 37 |
| particles | 29 / 38 | 23 | |
| planet (map, missions) | 24 / 42 | 21 | planet_map.cpp 19 / 22, planet_missions 0 / 9 |
| math (vecmath) | 47 / 71 | 46 | vecmath.cpp 43 / 53; vecmath.h's 2..6-word helpers (abs, min, vec3_add) are inlined in RAC3: 4 / 18 |
| moby | 62 / 102 | 42 | moby_pass 7 / 9, moby_skin 3 / 3, moby_shadows 6 / 7, moby_update 2 / 3, moby_classes 40 / 72 |
| hud | 22 / 46 | 19 | hud.cpp 17 / 28, hud_elements 5 / 15 |
| hero | 23 / 61 | 12 | the hero was rewritten: few of its functions keep their shape |
| enemy, weapons | low | | blaster 2 / 12; doomlet, decoy, tesla, mine, ryno, rocket: 0. RAC3's arsenal is another |
| menus (pause_menu*, save) | 25 / 148 | 22 | RAC3's menus are new: pause_menu_hero / help / options / models 0 |
| memory card | 10 / 37 | 6 | memory_card.cpp 6 / 32 |
| levels (novalis, aridia, kerwan...), boot module | 3 / 92, 6 / 41, 0 / 7, 3 / 31 | | level-specific code and R&C1's title: no counterpart expected |
| renderer hooks (render/*.cpp) | 0 / 8 | | tie / shrub / sky render updates and the texture loader: rewritten or moved; the hooks need their RAC3 functions found by hand |

The maps that a porter needs first are there with high confidence: the frame (main loop, gameplay frame, the draw
passes' order), the moby update and moby pass, the skinning, the camera, the world passes, the libraries.

## How good it is

There is no ground truth beyond the RAC3 docs, so precision is estimated three ways.

**Spot checks (16 / 16)**, `spotcheck.txt`, each RAC3 side read in the docs, not from this tool: the overlay entry
0x245c28 -> 0x3ee988 (main loop); sceSifInitRpc 0x11ab20 -> 0x121fe8 and sceSifCheckStatRpc 0x11b3b8 -> 0x122a10;
the VU0 skinning 0x1ee858 (moby_skin.h) -> 0x3f6ff0 (the MRP hook); pad_build 0x2671b0 -> 0x45d5c8 (its boot copy
0x3a3088, pad.md); the moby update 0x264848 -> 0x45b2b8; the gameplay frame 0x297f78 -> 0x4b5368; planet_travel
0x28ed58 -> level_change 0x4a91d8; the PAL-aware clock 0x284c50 -> 0x474978; camera_update 0x1ed0a8 -> 0x3f3660 (the
RAC3 doc's hypothesis, now supported); and the data: 0x15ed40 -> 0x1d4ac0, 0x15f5d0 -> 0x1dfbcc, 0x15f5d4 -> 0x1dfbd0,
the game mode 0x15f5c4 -> 0x1d6694, the hero position 0x13f3d0 -> 0x1a4c60, the frame counter 0x15f3f8 -> 0x1df9c8.
These are mostly well-known, central functions; they say little about the low-confidence tail.

**Structural checks** over all pairs: of the aligned calls whose callees are both matched, 5137 agree with the map
and 366 do not (7%); in callers that are masked-equal or >= 0.9 alike, whose alignment can be trusted, only 2 calls
disagree (one pair, in the core). Most disagreements are the alignment's in rewritten callers, not wrong pairs. 1488
pairs sit in a run of the link order, 83 are isolated (a moved function, or a wrong pair). Of the 731 pairs with two
or more data references, 685 agree with the data map that all pairs vote for, 46 do not. The flags in
`functions.txt` mark these pairs.

**A random sample** of 20 non-masked pairs read by hand on their evidence: the 13 high and 4 medium looked right
(calls and data agreeing, the link order); of the 3 low, 2 looked wrong (`hero_timers_update` 0x2215c8 -> 0x4faa68:
nine aligned calls against the map; `ovl_23bef8_tr` 0x23bef8 -> 0x41e3b8 at 0.40). So: trust high, check medium,
treat low as a lead.

## Findings

**The engine is R&C1's, relinked in the same order.** Veldin's code 0x1eb000..0x2f1000 reappears in level 1's
overlay in long runs that keep rac1's order (vecmath 0x1ff018.. -> 0x40bb80.., camera 0x1eb188.. -> 0x3f12c0..,
camera_follow 0x2e4430.. -> 0x3e24f8.., moby code 0x24f.. -> 0x436..), with blocks moved as wholes and RAC3 functions
inserted between. 235 functions are still masked-identical (85 byte-identical); most others are edited, and many are
scheduled differently (a newer compiler, or other options).

**The moby record moved fields** (`coverage.txt`, offsets moved in the most pairs, read in the moby and hero
functions): the block +0x50..+0x7c moved down by 0x10: +0x50..+0x54 -> +0x40..+0x44 (animation bytes, 18..35 pairs),
+0x60 -> +0x50, +0x68 -> +0x58, +0x6c -> +0x5c, +0x70 -> +0x60, **+0x74 -> +0x64 (the update function: rac1's
moby_update_visible reads +0x74, RAC3's 0x45b2b8 +0x64)**, +0x78 -> +0x68; and +0xa4 / +0xa6 -> +0xa8 / +0xaa,
+0x94 -> +0x98 (the collision code). +0x20 (state) and +0x28 (the list link) are unchanged. A port reading a moby
by its offsets needs this table, per field, from the pairs' diffs.

**The player block** rac1 0x13f350 (`P`, 463 of 504 aligned uses) is RAC3 0x1a4be0: the same layout at the start
(+0x80 the position: 0x13f3d0 -> 0x1a4c60, 0x13f3e0 -> 0x1a4c70 the rotation). rac1's hero state 0x1413d4
(`HERO_STATE`, 97 / 108) is RAC3 **0x1a71a4**; the RAC3 doc's "hero state" 0x1a71c4 is rac1's 0x1413f4, another
field.

**The dev menu's addresses** (`data.txt`, first section; votes / aligned uses):

| what (rac1 dev_menu.cpp) | rac1 | RAC3 | votes |
|---|---|---|---|
| the player `P` | 0x13f350 | 0x1a4be0 | 463 / 504 |
| hero state | 0x1413d4 | 0x1a71a4 | 97 / 108 |
| level | 0x15ed84 | 0x1d545c | 36 / 52 |
| game mode | 0x15f5c4 | 0x1d6694 | 22 / 39 |
| frame in mode / frame counter | 0x15f5cc / 0x15f3f8 | 0x1dfbc0 / 0x1df9c8 | 33 / 35, 21 / 23 |
| moby list, its static end | 0x15ffd8 / 0x15ffdc | 0x1e009c / 0x1e00a0 | 22 / 26, 10 / 14 |
| camera | 0x166dc0 | 0x1e2a40 | 13 / 21 |
| bolts, max health | 0x15ed98 / 0x15eda0 | 0x142660 / 0x142668 | 5 / 7, 1 / 2 |
| items owned, ammo | 0x13d4c0 / 0x13d428 | 0x142ca0 / 0x1427f0 | 3 / 5, 3 / 6 |
| item rows | 0x179ac0 | 0x2c5640 | 5 / 7 |
| language | 0x15ed88 | 0x1d7be0 (**wrong**: the language is the byte 0x143a07, languages.md) | 1 / 1 |

Not found: the checkpoint 0x13e090, the volumes 0x15edec / 0x15edf0 and the sound mixer 0x13e598..0x13e5c0 (no
matched function uses them); the control block 0x16c058 maps onto the player (a wrong alignment: ignore). Also seen:
rac1's 0x15ed80 -> 0x143950 (RAC3's PAL flag), the autosave clock 0x15ee24 -> 0x1d5528.

The debug menu (`src/_devtools/README.md`, "The addresses, checked") checked the others in runs, and the player block's
fields it uses through the hero's diffs: health P + 0x22a8 -> P + 0x2850 (0x1a7430), the hero moby P + 0x2080 -> P + 0x25c0,
the sub-state P + 0x208c -> P + 0x25cc, the velocities P + 0xe0 / + 0x100 -> P + 0xf0 / + 0x110; an item row is 0xf0 bytes
(rac1's 0x4c). rac1's `moby_retire` 0x24eb68, unmatched here, is RAC3's 0x436220 (found by its shape).

## Limits

- Recall is about half of the ported functions, by design (precision first). What is missing is mostly RAC3's own
  code (menus, weapons, levels, the hero's rewrite) and rac1 helpers RAC3 inlines; but some true pairs are missed
  where a function was rewritten and sits outside a clean run of the link order.
- Only level 1's overlay and the boot module are read on the RAC3 side; a rac1 function whose counterpart exists
  only in another RAC3 level is not found.
- The function boundaries are Ghidra's starts and the jal targets (RAC3) and the catalog's (rac1); a start Ghidra
  missed merges two functions.
- Field offsets are reported per pair without knowing which structure the base register holds; the global table
  mixes structures. Read a move in the pair's diff before trusting it.
- The data map takes the majority over aligned instructions; one vote, or a RAC3 address two rac1 addresses map to
  (marked), is a lead. Addresses only data points to (tables of pointers) are not followed, unlike overlay_match's.
- Similarities are token-based: two functions that differ only in their constants or their fields score 1.0
  (`moby_pose_blend`: 1.00, and still different code); the diff lists those changes.
