# The level overlays and the boot module: one engine, relinked

Companion docs: [`main_loop.md`](main_loop.md), [`memory_map.md`](memory_map.md) §3,
[`level_load.md`](level_load.md). NTSC-U. Tool: `scratch/tools/rac3_fnmatch.py` (match lists in
`scratch/levels/boot_vs_lvl01.tsv`).

## 1. Method

A function of image A *matches* one of image B when their instruction words are equal after
masking what moves when the code is relinked: `j`/`jal` targets, `lui` immediates, and the 16-bit
immediates of `addiu`/`daddiu`/`ori` and of every load/store (absolute `lui`+offset pairs and
`gp`-relative accesses). Opcodes, registers and branch offsets must be equal. Function boundaries
come from the Ghidra inventories (`scratch/function_inventory_main.csv`, `_lvl01.csv`,
`_pal.csv`); for levels without a Ghidra program the masked sequence of each level-1 function is
searched anywhere in the other level's code record (`--scan`). This finds copies, not edited
variants: a function changed by one instruction counts as unmatched, so the figures below are
lower bounds.

## 2. The boot module inside level 1

| | functions (>= 8 bytes) | bytes |
|---|---|---|
| boot module code 0x381180..0x3f25b8 | 1526 | 0x6b6b4 |
| of which with a masked match in level 1's code 0x2f7880..0x51dc78 | **1472** (1092 unique) | 0x671b4 (96 %) |
| of which byte-identical (no relocated reference at all) | 236 | |
| level 1's code | 4790 | 0x213730 |

So the boot module is, for 96 % of its code, a subset of level 1's engine, linked at other
addresses. Examples (boot → level 1): `level_load_step` 0x39a4a8 → 0x428518,
`boot_exit_to_level` 0x3a7b40 → `level_exit` 0x4ac828, `text_find` 0x382380 → 0x418130,
`text_get` 0x3823f0 → 0x4181a0, `asset_lookup_by_id` 0x3a1630 → 0x45b5a0 (byte-identical: it
reads only core addresses), the packet flip / send 0x3a93c0 / 0x3a9440 → 0x4c1cb0 / 0x4c1d30, the
memory card machine 0x39c6d8 → 0x4304b0 and 0x39b0a8 → 0x42eff8, the display set 0x3884f0 →
0x400470, the pads 0x3a3e30 → 0x45e370, the moby list update 0x3cd2a8 → 0x45b2b8, the frame draw
0x388e80 → 0x4010d0, the mode request 0x3a1180 → 0x457288.

The **54 boot-only functions** (0x4500 bytes) are the front end's own: `boot_main` 0x381280 and
its helpers 0x3811a0..0x381cc0, `boot_init` 0x3982e0 and 0x397fb8..0x3980f0 (the IOP `WAD`
send), 0x3a1008, 0x3a1418..0x3a1590, the front-end menu code 0x3b3068..0x3b6430,
`language_cycle_ntsc` 0x3b64d8, `text_bank_load` 0x3b6560, `language_name_text_id` 0x3b6788, and a
few others (0x3824c8..0x3826c8, 0x387ed0, 0x38e140, 0x38e410, 0x39a9a8, 0x39c340, 0x3a0518,
0x3a2e80, 0x3a4390, 0x3a87b8, 0x3bb460, 0x3bb4d0, 0x3cd358, 0x3e8780). (The level loads its text
bank otherwise: [`languages.md`](languages.md) §3.)

**Data moves too.** The same function reads its variables at other addresses: `text_find` reads
the bank pointer at 0x1d9a20 in the boot module and at 0x1dfd40 in level 1 (`lui 0x1e` +
-0x65e0 / -0x2c0), and level 1's setup 0x4252f0 is what writes 0x1dfd40. Only the core
(0x100000..0x1d5640) is at the same addresses everywhere.

## 3. Between levels

| A → B | A's functions found in B | bytes |
|---|---|---|
| level 1 → level 2 | 3985 of 4790 (83 %) | 0x1b2ee8 of 0x213730 |
| level 1 → level 40 | 1873 | 0x83dd8 |
| boot module → level 40 | 1059 of 1526 | 0x46bf4 |

Every single-player level (1..36, 34 levels) has the main loop at its own address, masked-identical
([`main_loop.md`](main_loop.md) §6); e.g. level 2: the entry 0x3c78c8, `level_exit` 0x482a08,
`text_find` 0x3f0898, the moby update 0x431a70. Levels 39..55 share much less (a different main
loop; *hypothesis* multiplayer).

## 4. For the port (decision 8)

What this shows: RAC3 is built as RC1 is. Each level is the whole engine relinked with that
level's own code, the boot module is the same engine with the front end instead, and the shared
functions and their globals sit at different addresses in each. Decision 8 (each level runs on
its own code, ports relocatable through per-level address maps) applies here as it is: a port
written once against level 1 needs the address of each function and global it uses, per level.
The masked matcher gives the function half of that map; the globals' half needs the operand
pairs compared (not done). How much of a level's code exists only in that level is not measured
yet (level 1 → 2 leaves 805 functions unmatched, some of them edited copies).

## 5. The per-level address map (M10)

`tools/codegen/level_map.py` (README there, "The other levels"): from the entries and every
level 1 function found once (masked) in the other level, the functions are walked along their
calls; equal copies pair every address their code builds at the same place (callees, function
pointers, globals, gp-relative accesses, code labels), and the data between pairs of one delta
are segments. Per single-player level (2..36): 4,260..4,816 copies, 4,726..5,289 globals, 63..113
segments; every function the host's ports and hooks stand for is a copy on all 34 (the draw
frame, the moby pass group, the draw loop, the projection set-up, the pause menu's Options and
Audio / Visual pages, the GUI screens' draw, the passes). The 265 level 1 addresses the host
code reads through `LV()` all resolve on levels 2..5, 9, 12, 20, 36 (checked: the copies 127..137,
globals 129, segments 55). The boot module: 1,515 copies (the scan's seeds only).

## 6. Open

- The map's segments (data reached only through a base) are not proved one by one: the hand
  ports' checks on another level (`RAC3_PORT_CHECK`) are what proves the ones they read.
- Fuzzy matching (edited functions), to split "level-specific" from "edited engine function".
- The 0x381000.. / 0x2f6880.. three small tables (*hypothesis* RC1's `lvl.vtbl` / `camvtbl` /
  `sndvtbl`).
