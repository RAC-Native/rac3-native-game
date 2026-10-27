# A level's code: its entry, the in-level main loop, the level exit

Companion docs: [`level_load.md`](level_load.md) (how the level's files are read),
[`overlay_layout.md`](overlay_layout.md) (what the level's code shares with the boot module),
[`boot_sequence.md`](boot_sequence.md), [`memory_map.md`](memory_map.md). NTSC-U, level 1.

Read from the Ghidra program **`rac3_lvl01.elf`** (`~/ghidra_projects/rac3-native`): the core
records of the unpacked image (0x100000..0x1d5640) plus level 1's overlay records laid from
0x1d5680 on, as `load_overlay` 0x13aff8 leaves memory. Built by `scratch/tools/rac3_level.py`
(`assets/dumps/rac3_lvl01.elf`, flat image `assets/dumps/rac3_lvl01.bin`, load 0x100000);
auto-analysed, `gp` set to 0x1dc8b0 over the whole program (`tools/ghidra_scripts/R3SetGp.java`).
Decomp: `scratch/decomp/lvl01_tree/` (the entry and its callees to depth 2, with
`callgraph.tsv`), `scratch/decomp/lvl01/`; function list `scratch/function_inventory_lvl01.csv`
(5394 functions). Names are ours; "= boot X" means the masked-identical copy of the boot module's
function X (see [`overlay_layout.md`](overlay_layout.md)).

## 1. Level 1's overlay

Level 1's primary file (base sector 0x11bc43 + 0x314, 0x1f28 sectors) starts with nine
`{offset, size}` pairs; the first, (0x80, 0x3484a4), is the code record list (`load_overlay`'s
`p + *p`). Seven records, all carrying the entry **0x3ee988**:

| dest | size | type |
|---|---|---|
| 0x1d5680 | 0xa120 | PROGBITS (small data; overwrites the boot module's 0x1d5680..0x1d98b0) |
| 0x1df800 | 0xc4c40 | NOBITS (zeros in the stream) |
| 0x2a4480 | 0x52390 | PROGBITS |
| 0x2f6880, 0x2f7700, 0x2f7800 | 0xe4c, 0xa0, 0x60 | PROGBITS, three small tables (the boot module has three at 0x381000..) |
| 0x2f7880 | 0x2263f8 | PROGBITS, **the code** (to 0x51dc78) |

The core 0x100000..0x1d5640 stays: the level calls it directly (e.g. `sceGsSyncV` 0x12c908,
the CD poll 0x13b620, `level_read_headers` 0x13d310, the SIF RPC 0x13c578).

`main` 0x13b330 `jalr`s the entry returned by `load_overlay`. The entry is a function that **is**
the main loop (as RC1's overlay entry 0x245c28): it initialises the level, loops one frame per
pass, and returns to `main` only to leave the level.

## 2. The entry 0x3ee988: the level start

In order (decomp `scratch/decomp/lvl01_tree/003ee988.c`):

1. 0x3ef248 (→ 0x40bbd0), 0x4ad4b8 (clears 64 entries at 0x23b360).
2. The game-mode variables: **0x1d6694 = 0** (the current mode), **0x1d6690 = -2** (no mode
   change pending), 0x1d668c = 0 (the previous mode), 0x1dfbc8 = 0 (frames in the current mode).
3. 0x41fe18; settings re-applied when they differ from what is in force (0x422838, 0x422d70,
   0x423238, 0x423068, 0x422fa0, each guarded by a compare with 0x1d4b60 / 0x1d4b90 / 0x1d4ba0 /
   0x16c5b0 / 0x16c598).
4. Subsystem starts: 0x428750(1,0), 0x42ad60, 0x4198e0, **0x433708** (creates the GUI object
   `*(0x1d67c8)`, the HUD's widgets among it, §5), 0x474db0, 0x3f00c0, 0x3eff28.
5. For levels 2..22 except 12, 18 and 20 (levels 9 and 13 only when already visited, level 3 also
   gated by 0x1d5573 / 0x1d4cf0) a mode-change request `0x457288(6,1,6,0,0)` (mode 6, §3).
6. First visit: if `0x1d5570[level] == 0` (level < 0x25), set it and call 0x4344a0.
7. 0x402a10(4), 0x1df9c8 = 0 (the frame counter), 0x45bb60(0,1,0x400), 0x45bf98(0), 0x13ca20,
   0x429db0 twice (with `0x1d4c40` and `0x142674` looked up through 0x1425c0 and the table 0x2c5650),
   **0x456c70** (the mode change, §3), and 0x45bfd0 when the mode is still 0.

Then the loop.

## 3. The frame (one pass of the loop, 0x3eeb00..0x3ef240)

| # | call / store | what it is, evidence |
|---|---|---|
| 0 | `if (0x1d6674) → level exit` (§4) | the loop's only exit |
| 1 | `0x1d4ac0 += T1_COUNT; T1_COUNT = 0` (64-bit add); 0x1dfbd4 = 0 | the time since the last frame's start (timer 1, as RC1's 0x15ed40) |
| 2 | 0x405580 | walks 32 slots of 0x30 bytes at 0x1e6fe0..0x1e75b0 with flag 4, on the previous packet buffer; not identified |
| 3 | **0x4c1d30** (= boot 0x3a9440) | closes the frame's packet with tag 0x70000000, `0x12d650(1)` (a DMA channel, *hypothesis* VIF1), `FlushCache(0)`, `0x12d938` (*hypothesis* `sceDmaSend`): sends the packet built by the previous pass; when it is larger than 0x1e10f0 and in buffer 1, not sent: 0x4af9a8 |
| 4 | **0x4c1cb0** (= boot 0x3a93c0) | flips the two packet buffers 0x1e10e0[0x1e10f4], write pointer 0x1e10e8 |
| 5 | 0x412dc0, 0x413138(1), 0x412ca8 | the new packet's first DMA tags: `0x30000009` / `0x30000002` / `0x30000029` / `0x30000003` tags pointing at `*(0x1d4cf8) + 0xc0`, 0x1d9e30, 0x1d02d0, 0x1d9dc0, `*(0x1d4cf8) + 0x30` |
| 6 | 0x13b620 | the CD poll (core) |
| 7 | `switch (0x1d6694)`: the mode's update and draw | below |
| 8 | 0x1dfbc8 += 1; 0x457248 | frames in the mode; a countdown 0x1d7db8 |
| 9 | mode 0: 0x3f07a0 | the 8 pads at 0x1cd0c0 (0x5c0 each): a per-pad accumulator by 0x1439fe[pad]; *hypothesis* the vibration |
| 10 | **0x4304b0** (= boot 0x39c6d8), **0x42eff8** (= boot 0x39b0a8) | the memory card: 0x4304b0 is a state machine on 0x14258c calling the core's libmc-shaped 0x12e2e0 (`sceMcSync(1, 0x142570, 0x142574)`-like) and 0x12e400 (`sceMcGetInfo`: `PollSema`, SIF RPC fn 1); 0x42eff8 dispatches the table 0x2e7428 by 0x1d4ce8 (*hypothesis* the card's on-screen states) |
| 11 | 0x3ef2d8 | when the card state 0x14258c is 15..16 or 0x142594 == 15: a mode-4 request or an on-screen icon (sprite 0x755d); *hypothesis* card removed / saving |
| 12 | 0x4c1e50(1) | waits until bit 0 of 0x1dae90 clears (the packet's DMA, *hypothesis*) |
| 13 | `0x1dfbcc = T1_COUNT / 9600.0` (11520.0 when the PAL flag 0x143950) | the frame's load (RC1's 0x15f5d0) |
| 14 | **the vsync**: mode 0 → 0x3ef538, mode 2 → 0x3ef6c0, else `sceGsSyncV(0)` (0x3ef120) then 0x1d56c0 = 0 and 0x1df9c8 += 1 (0x3ef140); then 0x474978 | below |
| 15 | 0x400470 (= boot 0x3884f0) | writes GS `BGCOLOR`, `PMODE` 0xffa1, `SMODE2`, `DISPFB1/2`, `DISPLAY1/2` from 0x1cfec8..0x1cfed8: the display set after the vsync |
| 16 | **0x456c70** (mode change), or 0x3ef740 when 0x1a71d2 is set (mode 0); then 0x4c1c68 when 0x1dfbd4 | §3.2 |

Steps 14's skip: the vsync block runs only when `0x1a71d2 == 0 && 0x1dfbd4 == 0`.

**`sceGsSyncV` 0x12c908**: `0x12c078()` returns 0x1414d0 (the GS parameters); with no vsync
callback it calls 0x11f2b0, which clears `INTC_STAT` bit 2 (VBON) and spins until it is set again;
returns `GS_CSR` bit 13 (FIELD). This is libgraph's `sceGsSyncV` by its shape; the busy wait on
VBON is proven by the code.

**The frame counter 0x1df9c8** (`gp + 0x3118`): incremented after every vsync wait (0x3ef6b0 in
0x3ef538, 0x3ef734 in 0x3ef6c0, 0x3ef140 in the loop); also written by 0x47a350, 0x47a458,
0x47a6e0, 0x3fc790 (Ghidra xrefs; the gp-relative stores of the entry are not in Ghidra's
reference list, they were found in the listing).

**The catch-up, 0x3ef538** (mode 0): a state machine on 0x1d56c0 with a counter 0x1d56c4. State 0
→ 1 when `T1_COUNT > 0x2580` (0x2d00 PAL), i.e. the frame took more than one 1/60 s (1/50 s);
state 1 → 2 after two frames; state 2 → 3 after four frames with `T1 <= limit`; state 3 → 0. In
state 1 the vsync wait is skipped (only 0x1df9c8 += 1), and the main loop's mode-0 branch runs
the update a second time (`if (0x1d56c0 == 1)`: T1 accumulated again, pads, 0x4b5368); in state 2
an extra update (mode 0: pads + 0x4b5368; mode 2: 0x4b66e0 when 0x1e6e61 == 0), 0x3f07a0 and a
vsync; in state 3 two vsyncs. 0x3ef6c0 (mode 2): one extra 0x4b66e0 when T1 is over the limit,
then 0x3f07a0, a vsync. The same idea as RC1's one-extra-update (`rac1-native` main_loop.md §8.1),
with more states.

**0x474978**: `0x1d5528 += 1`, but on PAL every 50th frame `+= 11` instead: a clock in 1/60 s on
both builds (skipped while 0x1d672e).

### 3.1 The modes (0x1d6694) and their per-frame calls

From the switch at 0x3eedb8 (read from the decomp):

| mode | update / draw calls |
|---|---|
| 0, -1 | **gameplay**: with sub-state 0x1d6698 == 0: 0x1d52f0 = 0x1d52f4 = 0, pads 0x45e370, **0x4b5368** (the game update, §5), (catch-up repeat), **0x4017f8** (the draw); 0x1d6698 1..3: 0x3efa78 |
| 1 | 0x4b4d48: reads a subtitle table from an entry of global header 0 (`*(0x1e0fa0)` + its base 0x160c44) and plays it; *hypothesis* the FMV movies ([`languages.md`](languages.md) §4.2) |
| 2 | pads, 0x4b66e0, 0x401848, 0x403120 |
| 3 | pads, 0x47aed8, 0x401918: **the pause menu** (START in 0x4b5368: `0x457288(3,1,1)`; SELECT: `(3,1,2)`, the map). Entering it (0x47a6e0) stores the draw buffer `*(0x1a1ed4)` (block 7808, 512 x 416) into EE memory (0x4c23c8, StoreImage in 64 x 64 CT24 pieces); each frame 0x47ac60 puts it back (0x4c2488) and darkens it (0x4035f8 alpha 0x60) under the menu; leaving (0x47ad08 → 0x47a350) loads it back |
| 4 | pads, 0x414778, 0x401878 |
| 5 | pads, 0x4ba3e0, 0x4bcce0 |
| 6 | pads, **0x4a9f80**, 0x4ab708 (sets the level exit flag at its end, §4) |
| 7 | pads, 0x4b5b50, 0x4018d8 |
| 8 | pads, 0x4c6cc0, 0x4c6c60 |
| 9 | pads, 0x420360, 0x420380 |
| 10, 11, 12, 16 | pads, then a request back to mode 0 (`0x457288(0,2,0,0,0)`) |
| 14 | pads, 0x4b5368, 0x401820 |
| 17 | 0x4331a8, 0x4b5258, 0x3f3660, 0x4017f8 (0x44ece0(0x1db2,2,0) after 500 frames) |
| 18 | 0x4798f8 |

Every mode but 1, 17, 18 begins with `pads` = **0x45e370** (= boot 0x3a3e30): 0x45df40 on each of
the 8 pad blocks 0x1cd0c0 + 0x5c0·i. The draw callers 0x4017f8 (mask 0x100ff in 0x1df9c4),
0x401820, 0x401848, 0x401878, 0x4018d8 call **0x4010d0**, the frame's draw (§5); mode 3's
0x401918 draws without it (0x4c78d8, 0x47ac60, 0x475248..).

### 3.2 Mode changes

`0x457288(mode, push, a, b, out)` (= boot 0x3a1180) is the request: refused unless no change is
pending (0x1d6690 == -2), the push stack is not full, the mode's lock byte 0x1d6678[mode] is clear,
and, while 0x1a7430 == 0, the current mode is 0 with bit 0 of 0x1d4cec set; else it stores 0x1d6690 = mode, 0x1d7dc0 = a, 0x1d7dc4 = b
and, with `push`, pushes the current mode on the stack 0x1e02a0 (count 0x1d7dc8, at most 8).
0x456c70 (each frame, step 16) applies it: the old mode's leave function (switch on 0x1d6694 at
0x456d14), the new mode's enter function (switch on 0x1d6690), 0x1d6694 = the new mode. One of
its enter cases (Ghidra does not resolve these jump tables, the decomp shows them falling
through, so which mode is a reading of the listing still to do) calls **`level_change`
0x4a91d8** with the level in 0x1d7dc4 (or 0x1d545c, or 6) and sets 0x1dfbd4 = 1.

## 4. The level exit

The chain, each link read in the decomp:

1. **`level_change` 0x4a91d8(level)**: the same level → a restart (0x4a8f10(3), 0x429a70(0)...);
   another level with 0x1d673c == 0 → 0x432cb0, 0x4fc518(0x65,2), **0x1dfbc4 = level** (the
   next level), 0x4c1bb0, 0x1e10f0 -= 0x60000 and 0x4ad1c0 on the freed packet space
   (*hypothesis* the travel sequence's data); with 0x1d673c != 0 → **0x1d6674 = 1**,
   0x1dfbc4 = level at once.
2. Mode 6's update **0x4a9f80** writes **0x1d6674 = 1** at 0x4ab688 when its sequence ends (the
   fade 0x1df9d0 reaching 1.0 or its timer past the end), after 0x402a10(2). Other writers:
   0x47d498 and 0x4796b0 (0x1d6674 = 1, 0x1dfbc4 = the current level: *hypothesis* reload after a
   save/load), 0x456c70 (clears it).
3. The main loop (step 0) sees 0x1d6674: `0x42db40(0x1a9318 + level·0x800)` (when 0x1f4030: with
   0x1f4048, 0x40d1f8 packs into those 0x800 bytes and the result is kept as a maximum in
   0x143140[level], else 0x40bba8 clears them; *hypothesis* the per-level save block, as RC1's
   0x141ec0 + level·0x800), `0x142724 = level` when the next
   level differs, then **`level_exit` 0x4ac828** and `return`.
4. **`level_exit` 0x4ac828 = boot `boot_exit_to_level` 0x3a7b40** (masked-identical): unless
   0x4d3e20() (= boot 0x3bd798): 0x402a10(6), **0x1d4b48 = 0, level 0x1d545c = 0x1dfbc4**,
   `FlushCache(0)`, the CD stopped (0x13cf80(2,...), 0x13ca28, 0x13b620), the 6 sound slots
   0x1a3140 released, the screen fade values, **`level_read_headers` 0x13d310(level, 0x1f4bc0)**,
   then the loop `FlushCache(0); sceGsSyncV(0); 0x4304b0; 0x42eff8; 0x428518` until it returns 1
   (**0x428518 = boot `level_load_step` 0x39a4a8**: reads the new primary to *(0x1d4b50) and the
   gameplay file to *(0x1d4b54)), then the card's wait (0x14258c == 2, 0x142594 < 0), the CD
   drained, 0x13bed0, 0x13cf40(0), 0x13cdf0(0) ×2, 0x1ccfd7 = 0, 0x4c2898.
5. Back in `main`: `load_overlay` 0x13aff8 copies the new level's records from *(0x1d4b50) and
   returns its entry, which `main` calls: the next level starts at §2.

So a level change is a return to `main`, exactly as the boot module's exit to the first level
([`level_load.md`](level_load.md) §3).

## 5. Inside the frame: what each call does

### The game update 0x4b5368 (mode 0)

First the pause/menu checks (requests `0x457288(4,1,1)` with bit 0 of 0x1d4cec, 0x4300c0 /
0x4300d8, mode 3 requests `0x457288(3,1,...)`, the idle demo counter), then, when 0x1dfca8 is 0
or a mode-6 request succeeds, the update proper, in this order:

| call | evidence | role |
|---|---|---|
| 0x4b51c0 | clears 0x1dfa08..0x1dfa60 and, with the hero state 0x1a71c4 == 1, 0x1dfdac..0x1dfdb4 | per-frame flags |
| 0x4c4f88 | calls 0x32c5e8, 0x32f658 (data-region code), 0x4c4ff0.. | not identified |
| 0x435de0 | scans the moby array 0x1e00a0..0x1e00a4 (0x100 bytes each), counting by state byte +0x20 | moby census |
| **0x45b2b8** (= boot 0x3cd2a8) | walks the moby list from 0x438f28(0x1e00ac) by `+0x28`, skips state +0x20 < 0, calls the update pointer **moby+0x64** unless flag 2 of +0x34, then 0x439610 unless flag 4 | **the moby update** (RC1: moby +0x64 pUpdate, 0x100-byte mobys) |
| 0x4a76f0 | calls `+4` of each 0x90-byte entry of `*(0x1a316c)` (count 0x1a3168), then 0x4a79f8 on the active 0x60-byte entries 0x23a870..0x23acf0 | not identified |
| **0x4de348** | reads and writes the block 0x1a4c00..0x1a71d2 (state 0x1a71c4, timers 0x1a4ee8 / 0x1a4f18), pad tests 0x45d358 | *hypothesis* **the hero update** (0x1a71c4 is tested as the hero's state by 0x4b51c0 and 0x4b5368) |
| 0x45e788 (= boot 0x3cd5a0) | runs `0x220ec0[type](entry)` over the 0x40-byte entries from 0x1e02f8 | *hypothesis* the particle update |
| 0x3f3660 | per camera (one, loop `< 1`): a 0x460-byte block at 0x1e2ac0, matrices copied from a source and inverted (0x447748), 0x3f2a98 ×3 | *hypothesis* **the camera update** |
| 0x4a57d8 (0x1d6698 == 0) / 0x4a6468 | SIF RPC commands through the core (0x13bf30 → RPC 9, 0x13c0b8 → RPC 0x11, ...) | *hypothesis* the sound update (the IOP side) |
| 0x422048, 0x437ab8 | | not identified |
| 0x41d430(1) | per 0x90-byte entry at 0x2e6110: timers, the callback `+0x14` | not identified |
| **0x4331a8** | the GUI object `*(0x1d67c8)`: its callbacks at +0x24de8, +0x24df0 (4), +0x24e10 (3), then +0x24dd0 and 0x4330b8 (0x4ce7b0 on its page) | *hypothesis* the GUI / **HUD update** |
| 0x475040, 0x475078(0) | weapons' slots through 0x2c5678 / 0x1425c0 and 0x511xxx | *hypothesis* the quick-select / weapon HUD state |
| 0x418478 | a help-message state machine (0x2e5f70) | not identified |
| 0x4b5258 | `0x1dfbc0 += 1`, `0x1d4c38 += 1`; per-level play time `0x1a91e8[level] += 1` unless the pad has been idle 900 frames (0x1dab68, from pad block `*(0x1d52fc)` +0x100..+0x10c, +0x1a0) | the game's clocks |

### The draw 0x4010d0 (from 0x4017f8 with mask 0x100ff)

Passes chosen by the bits of 0x1df9c4, each between `0x4c2a38(0x20N0000)` markers: bit 0 0x405768,
bit 1 0x4adbc0, bit 2 0x4af6d0, bit 5 three effect passes, bit 3 0x4a2198, bit 4 0x438120 (0x4009b8
in mode 2), then the moby/effects block (0x3f4068, 0x402830, 0x45e810, 0x3f4fe0), 0x4130d8,
**bits 7..8: 0x4c78d8, `0x433370` (the GUI's draw: the same object's +0x24dec / +0x24df4 /
+0x24e14 callbacks and +0x24dcc), 0x41d750, 0x475248, 0x4752b8, 0x475280, 0x418f00**
(*hypothesis* the HUD and screen overlays), bit 6 the screen tints (0x4035f8 with the fades
0x1df9d0 / 0x1df9d8). Then `0x4c1af0(0x100ae0)`, `FlushCache(0)`, **`0x1dfbd0 = T1 / 9600`**
(RC1's 0x15f5d4), and the waits `0x4c1e50(2 / 4 / 8)` each followed by its pass's second half
(0x4aec50 + 0x4adb20, 0x4b3368 + 0x4af610, 0x4a3d80 + 0x4a2090). The roles of the passes are not
identified yet; the level's data holds the profiler names of an engine build
(`tfrag draw`, `tie draw`, `moby draw`, `shrub draw`, `sky draw`, `part draw`, at 0x1da7d0..0x1da920,
and `moby update`, `hero update`, `part update`, `sound update`, `camera update` at 0x1dab90..),
but nothing references them (no xref, no `lui`/`addiu` pair in the code): they are not evidence.

**The HUD's evidence**: the widget names (`BackAmmo` 0x1db590, `BoltText` 0x1db5f8, `QSelBack`
0x1db618...) are referenced only by 0x4cbc80, reached from the entry by
0x3ee988 → 0x433708 → 0x4ce920 → 0x4ce230 → 0x4cbc80 (`R3Callers.java`). 0x4ce920 builds the
GUI object (`GuiMemoryMap::GuiMemoryMap(%d)` 0x1db7d0 passed to 0x121760) and stores it at
0x1d67c8; 0x433708 then sets its +0x24dd0 / +0x24dcc callbacks. So the HUD is part of that GUI
object, updated by 0x4331a8 and drawn by 0x433370.

### The inventory, and where a new game's weapons come from

The player's items live in the core's data from 0x1425c0 (after the memory card's state block 0x142430..0x1425bf),
indexed by the item (0..0x9b):

| address | what | evidence |
|---|---|---|
| 0x142ca0[item] | owned (byte) | `give_item` 0x416b38 sets it (and 0x142d40[item]), the vendor 0x4b8560 and the menus test it |
| 0x1425c0[item] | the item's current version: the index of its 0xf0-byte entry in the table 0x2c5640 (level data) | 0..0x9b at a new game; 0x416790 / 0x417670 read it |
| 0x1427f0[item] | ammo (word) | `give_item` fills it from the entry's +0x8e, the vendor from +0x8a (the most) |
| 0x142660 | bolts | the vendor subtracts the price; 0x4b5368 clamps it to 99 999 999 |
| 0x1d4c60[8], 0x1d4c80[8] | the quick select's two rings | 0x416a10 puts a newly given weapon in the first free slot |
| 0x1a5e08 (0x1a4be0 + 0x1228) | the item in Ratchet's hand | 0x474d90; the level entry equips 9 (the wrench) when it is not a weapon |

The table's entry: +0 1 for a weapon, +1 its version (0..7: a weapon is eight entries, 0x27..0x2e, 0x2f..0x36, ...),
+2 a number its versions share, +4 its name's text id (in the level's text bank `*(0x1dfd40)`: 0x27 -> 0xaa0 "Shock Blaster",
0x2f -> "N60 Storm"; read by the debug menu's Items tab), +0x38 another id (not in the level's bank), +0x84 its ammo price,
+0x8a / +0x8e its ammo.

`give_item` 0x416b38(item): when not owned, marks it owned, calls 0x4344a0, gives its ammo, 0x416bf8, then
0x416a10 (the quick select). Its callers: 0x4200a8, the starting kit, run by 0x41fe18 at every level start
(items 0x17, 6, 0x24..0x26, 3: gadgets); the vendor's purchase 0x4b8e04; a pickup moby 0x3b38f8; level 1's vendor
0x3135c0; a level moby 0x32a588. **No weapon is given at a new game.** Level 1's two first weapons, items 0x27 and
0x77, come from the vendor moby (class 0xc23, update 0x3135c0, at (359, 147, 100)): each frame, when 0x1426e0 (0x1426e1)
is still 0, not in challenge mode (0x142692) and the flag 0x66 (0x67) of the bit array 0x142ba0 is set, it calls
`give_item(0x27)` (`0x77`) and `0x449ae8` (equip) and sets 0x1426e0 (0x1426e1).

The flags 0x142ba0 (`flag n`: the word at 0x142ba0 + (n & ~3), bit n & 31, as the code computes it) are the
scene / event flags: 0x4abe98 sets one when its scene plays (the front end's copy 0x3a71b0 set flag 1 at the new
game's cinematic), and the trigger mobys (class 0xf6e, update 0x329d10) queue theirs through 0x417ad0 when Ratchet is
inside their cuboid (pvars +0: the cuboid, pvars byte 8: the index into the level's list 0x2af3d0[level]); 0x417b68
writes the queue into 0x142ba0. Level 1's list: index 0 → flag 7, 1 → 0x66, 2 → 0x67, 3 → 0x68, 4 → 0x69, 8, 0x6a.
The trigger of 0x66 waits on cuboid 0x15 (centre (384.1, 137.1, 83.4), about 15 x 4 units across the path ahead of
where the level starts, (365, 103)), the one of 0x67 on cuboid 0x14 (centre (388.6, 189.9, 89.0)).

So at a new game, until Ratchet walks into cuboid 0x15, he holds the wrench, the pause menu's WEAPONS page and the
quick select are empty: the game's own state, not a fault of the port. Checked in the port with Ratchet's position
(0x1a4c60) written into cuboid 0x15 for a few frames (a test only): the trigger queues flag 0x66, its scene plays
(Clank, the Rangers), and after it the vendor gives item 0x27, the Shock Blaster ("Press O to fire your Shock
Blaster", 30 / 30, V1), in Ratchet's hand and in the quick select's first slot (0x1d4c60[0] = 0x27); the pause menu's
WEAPONS page shows it. Into cuboid 0x14: flag 0x67 and its own scene.

### Level 1's route and its end

The trigger mobys (class 0xf6e, update 0x329d10; pvars +0 the cuboid, byte 8 the list index, byte 0xc the level to go
to or -1, byte 0x39 by mode 6) along the level, with the cuboids' centres (`*(0x1e0180)` + cuboid * 0x80 + 0x30):

| trigger | cuboid, centre | flags (0x2af3d0[1]) | what follows |
|---|---|---|---|
| 1 | 0x15 (384.1, 137.1, 83.4) | 0x66 | the Rangers' scene, then the vendor gives the Shock Blaster |
| 2 | 0x14 (388.6, 189.9, 89.0) | 0x67 | a scene |
| 3 | 0x43 (470.6, 375.6, 87.4) | 0x68 | the Rangers' scene, then the dropship's flight to the plateau's west part (~(191, 428, 80)) |
| 4 | 0x7c (277.0, 396.9, 87.5) | 0x69, 8, 0x6a | the end: a scene (the President on the screen), mode 1's movie (0x4b4d48, the level's copy of the player, 48.7 s), a scene, mode 6 (Ratchet's ship leaves), `level_change(2)` |

Class 0x326 (update 0x301f58) stands at (406, 147), (383, 171), (367, 205), (337, 251), (353, 294), (377, 313), (421, 358),
(424, 358): the route between them (*hypothesis*: the continue points; "CONTINUE POINT" shows at one). In the port the
end runs to level 2's load: `main` loads level 2's overlay and calls its entry 0x3c78c8, which has no generated code
yet (`TODO_PORT`, level 2 out of scope).

## 6. Other levels

- **Levels 1..36 (34 levels)**: each overlay's entry function (0x3bb288..0x40d588) is
  masked-identical to level 1's 0x3ee988, all 559 instructions (`scratch/tools/rac3_fnmatch.py`
  masking: jump targets, `lui` and load/store/`addiu` immediates). Same main loop, relinked.
- **Levels 39..55 (17 levels; 55 also has a TOC entry)**: their entries (0x434988..0x574f88) share
  only the first 24 masked words; the code reads 0x2412a8.. / 0x24145c (below their load address
  0x241b80). *Hypothesis:* the multiplayer levels, another main loop; not read.

## 7. Open

- The roles of 0x4c4f88, 0x4a76f0, 0x422048, 0x437ab8, 0x41d430, 0x418478, 0x405580, and of the
  draw passes; the hero / camera / particle / sound roles above are hypotheses from data shapes.
- Modes 1..18: what each is (only mode 0 = gameplay, mode 3 = the pause menu and the map, and mode 6 = the
  level-leaving sequence are backed by code).
- 0x1d6698 (gameplay sub-state), 0x1a71d2 (the alternative to the mode change, 0x3ef740).
- The overlay's other primary-file blocks (pairs 2..9 of its header) and the gameplay file's
  layout beyond the text banks ([`languages.md`](languages.md) §5).
