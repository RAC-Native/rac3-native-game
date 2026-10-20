# Boot sequence: from the stub to the front end's loop

Companion docs: [`loader_stub.md`](loader_stub.md), [`memory_map.md`](memory_map.md),
[`level_load.md`](level_load.md), [`languages.md`](languages.md). Read from the Ghidra program
`rac3_ntsc_main.elf` (`~/ghidra_projects/rac3-native`); full decomp of every function in
`scratch/decomp/all/<addr>.c`, call graph of `main` / `boot_main` in
`scratch/decomp/main_tree/`, `scratch/decomp/boot_tree/`. Names are ours (set in the Ghidra
project); `_hyp` marks a name that is a guess.

```
stub_entry 0x800008 -> stub_unpack 0x800488 -> jr 0x13ada8
entry 0x13ada8 (crt0) -> main 0x13b330
main: loop { jalr s0 ; s0 = load_overlay() 0x13aff8 ; FlushCache(0); FlushCache(2) }
      first s0 = boot_main 0x381280 (the front end), then each level's entry
boot_main: boot_init 0x3982e0, front-end data, then its frame loop until 0x1d5b74 != 0,
           then boot_exit_to_level 0x3a7b40 (reads the level) and returns to main
```

The shape is RC1's (`rac1-native/docs/reversing/boot_sequence.md` §1: `main` 0x12d9d8, boot module
0x1e9658, `load_overlay` 0x12d8f8).

## 1. crt0: `entry` 0x13ada8

The record stream's entry (all 18 records carry it; the ELF header of our wrapper points at it).

1. Zeroes all registers (0x13ada8..0x13aeb8).
2. Clears the bss 0x152400..0x1d4d70: bytes up to 16-byte alignment, then `sq zero`, then bytes
   (0x13aebc..0x13af34).
3. `SetupThread` (syscall 0x3c, 0x13af68) with `gp` 0x1dc8b0, stack 0x1ffc000 / 0x4000, args
   0x15c040, root 0x13aff0; `sp` = its result.
4. `SetupHeap` (syscall 0x3d, 0x13af84): 0x1ff8000, 0x4000.
5. `_InitSys_hyp` 0x124b90 (calls nine library initialisers).
6. `FlushCache(0)` 0x11f0a0 (named by the EE plugin).
7. `jalr 0x12a940` (an empty function, *hypothesis* `_init`), then `atexit_hyp` 0x116fd0 with
   0x12a948 (it appends its argument to a function list at `*(0x13d770)+0x148`, which `exit_hyp`
   0x118670 walks backwards).
8. `ei`; `main(*(0x15c040), 0x15c044)` (0x13afd8); `exit_hyp(v0)` (0x13afe0).

## 2. `main` 0x13b330

1. 0x1260d0: a one-time initialiser (guard 0x15a0c8).
2. Arguments: `0x1d551d = 0`; for each `argv[i]`: if it starts with `BOPT=` (5 chars, compared with
   0x11b9a0 against the string at 0x1d4d90), `parse_bopt` 0x13b208 on the rest; if it equals
   `gooey` (0x11b610 against 0x1d4d98), nothing more. Either increments **0x1d551d** (the count of
   recognised arguments; when it is non-zero, `boot_init` keeps the boot options instead of reading
   the console's settings, see [`languages.md`](languages.md)).
3. `s0 = 0x381280`; loop forever: `jalr s0`; `s0 = load_overlay()` 0x13aff8; `FlushCache(0)`;
   `FlushCache(2)`.

`parse_bopt` 0x13b208 reads pairs of hex digits (`0-9`, `A-F`) into an 8-byte buffer and
scatters its bits into: 0x1d5520 (bit 1), **0x143a07 (bits 25..27, the language)**, 0x1439fd
(bit 0), 0x143958 (bit 2), 0x14395c (bits 3..13), 0x143960 (bits 14..24), 0x1d4d08 / 0x1d4d0c (the
two 16-bit halves of the second word). 0x13b0c8 builds the same word back from these variables
(the inverse: `| (0x143a07 & 7) << 0x19`). *Hypothesis:* `BOPT` is the boot-option string a demo-disc
or kiosk launcher passes; `gooey` an internal switch.

`load_overlay` 0x13aff8: `p = *(0x1d4b50)`; records from `p + *p`; the same record format and
the same stop rule as the stub (first record whose `+0xc` differs from the first one's; returns
it), the same 8-byte / 4-byte copy choice, but the word copy here is exclusive
(`bne a1,v1` 0x13b088). Who sets 0x1d4b50 is in [`level_load.md`](level_load.md).

## 3. `boot_main` 0x381280 (front end)

1. `0x1d5bdc = 1`; **`boot_init` 0x3982e0** (§4).
2. `p = *(0x227618)`: read the front end's data file to `p + 0x400000` with `cd_read_async_a`
   0x3a2858 (sector `*(0x16128c) + *(0x1612c8)`, count `*(0x1612cc)`: global header 1 (TOC +0x648)'s base sector
   plus its pair at +0x40, see [`level_load.md`](level_load.md) §1).
3. Video/pad/frame setup calls (0x392580, 0x3925d8, 0x392670, 0x388320, 0x12c908 ×2, 0x3925b0,
   0x3a2a10), not yet identified.
4. `wad_decompress` 0x3a0a20 of two of the file's entries (words 0x18 and 0x16 of its offset table)
   to `p + 0x600000` and `p + 0x632000`; 0x3a14b0 on the first.
5. The file's offset words 10, 12, ..., 20 are made relative to `p + 0x400010` (`-= 0x10`);
   `0x1d4b50 = p + 0x400010`; `boot_data_init` 0x399118 reads the entries through 0x1d4b50 +
   0x18..0x44 (allocates, copies, uploads).
6. The language's text bank: switch on **0x143a07** → `wad_decompress` of one of the file's first
   five entries to `p`; relocate its table (see [`languages.md`](languages.md)).
7. 0x3a1008, 0x381228 (fills `*(0x227684)` with 0xcd for 0x40000 bytes, then 0x3f2580 / 0x3af2d0),
   0x3b3068.
8. **The front end's frame loop** (until 0x1d5b74 != 0):
   - timing: `0x1d4ac0 += T1_COUNT; T1_COUNT = 0`;
   - `frame_buf_flip` 0x3a93c0 after 0x3a9440 (sends the previous frame's buffer), 0x3926f0,
     0x392a68(1), 0x3925d8, 0x392670(0);
   - switch on the game mode **0x1d5b94** (1; 3, 4, 0x12; -1, 0 = the title/menu path) and, in the
     title path, a state machine on **0x1d5458** (getter 0x13d3c8, setter 0x13d3c0; states 0..10,
     memory card checks 0x3e8780 / 0x3e7258, a timeout 0x1c20 frames);
   - 0x3a4548, 0x39c6d8 (8.6 KB, called every frame here and in the load loop), 0x39b0a8,
     0x3a9560(1) (waits for bits of 0x1d8014);
   - `0x1d9d8c = T1_COUNT / (0x143950 ? 11520.0 : 9600.0)`: the frame's load as a fraction of a
     field. Timer 1 runs at BUSCLK/256 (`T1_MODE = 0x82`, `boot_init`): 147.456 MHz / 256 / 60 =
     9600, / 50 = 11520. So **0x143950 is the PAL flag** (from this use; `boot_init` sets it to 0 on
     NTSC);
   - 0x3884f0, 0x3a1008; `0x1d9c48++`; 0x12c908(0) (waits on `GS_CSR` bit 13, *hypothesis* the
     vsync/field wait).
   - State 4 of 0x1d5458 sets `0x1d9d84 = 1`, `0x1d5b74 = 1` (leave for level 1).
9. On leaving: if 0x1d5750 >= 0 (set by a pad-sequence matcher in the title path: masks at 0x1d5738,
   progress 0x1d574c; *hypothesis* a hidden level select) and the level is allowed, `0x1d9d84` =
   the level from the table at 0x1d5758; then
   **`boot_exit_to_level` 0x3a7b40** (reads the level, see [`level_load.md`](level_load.md)) and
   return to `main`, whose `load_overlay` then copies the level's code and jumps to its entry.

## 4. `boot_init` 0x3982e0

In order (only the identified steps; the others are listed in `scratch/decomp/all/003982e0.c`):

| step | call | evidence / what |
|---|---|---|
| 1 | 0x12a950, 0x12d678(1) | |
| 2 | if `0x1d551d == 0`: `0x1d5520 = 0`, `0x1439fd = 0` | no boot options |
| 3 | `frame_buf_size_select` 0x3a92c0, `mem_layout_init` 0x3981a0, 0x3a92c0 again, `frame_buf_init` 0x3a9378 | [`memory_map.md`](memory_map.md) §4 |
| 4 | 0x124308(0x1d5f08) until true, 0x1242b8 until true; 0x121fe8 .. 0x123ea0 | CD/SIF library start-up (*hypothesis*) |
| 5 | **`cd_read_sync(1000, 1, stack buf)`** 0x13d290 | sector 1000 = `SYSTEM.CNF` |
| 6 | `0x143950 = 0`; **`parse_system_cnf` 0x39c340** | copies the boot path to 0x1d5360; from the region letter of `SCUS` builds the memory-card directory name at 0x1d5378 and copies it to seven slots 0x1d5390..0x1d5438 |
| 7 | **`toc_read` 0x13d2e0** | sector 1001, 16 sectors to 0x160c40 |
| 8 | read global header 1 (TOC +0x648)'s pair at +0x10 to `0x1ff8000 - n*0x800`, `wad_decompress` to 0x1000000, `0x3980f0` (`sceSifSetDma`) of the part at `*(0x1000040)` | IOP-side data (*hypothesis*: modules) |
| 9 | 0x3a87b8, 0x3a2e80; sets 0x1a1ef4..0x1a1f10 (values 0x60000, 0x70000, 0xb0000, 0xf0000, 0x160000, 0x1d0000, 0x1e0000), `0x1d4b64 = *(0x227678)`, several `-1` | |
| 10 | 0x39e950, 0x387620, 0x387778, 0x3a4390, 0x3a1590, 0x39a9a8 | |
| 11 | if `0x1d551d == 0`: **language from the console** (`osd_get_language` 0x13a880) and 0x1439fd from `osd_get_screen_type` 0x13a8e8 | [`languages.md`](languages.md) |
| 12 | 0x38cea0, 0x12c9a0, 0x12ccc8, 0x12a9f0, 0x3826c8, 0x398738(0); `T1_MODE = 0x82`, `T1_COUNT = 0`; 0x392d58(0x227480) | timer 1 for the frame load of §3 |

## 5. Function index

| address | name | evidence |
|---|---|---|
| 0x13ada8 | `entry` | the stream's entry; sce crt0 shape |
| 0x13b330 | `main` | called by `entry` with `argc/argv` from 0x15c040 |
| 0x13aff8 | `load_overlay` | `main`'s loop; record format |
| 0x13b208 | `parse_bopt` | `main`, after `BOPT=` |
| 0x381280 | `boot_main` | `main`'s first `jalr` target |
| 0x3982e0 | `boot_init` | first call of `boot_main` |
| 0x3981a0 | `mem_layout_init` | writes 0x227600..0x2276a0 |
| 0x3a92c0 / 0x3a9378 / 0x3a93c0 | `frame_buf_size_select` / `frame_buf_init` / `frame_buf_flip` | 0x1da0c8..0x1da0dc |
| 0x39c340 | `parse_system_cnf` | its buffer is sector 1000 |
| 0x13d290 | `cd_read_sync` | `cd_read_start` 0x13cd28, then 0x13ca28, 0x13b620, 0x13cdf0(0) |
| 0x13cd28 | `cd_read_start` | (sector, count, dest); either 0x12ba20 or an SIF RPC (0x13c578, function 0x38) |
| 0x13d2e0 | `toc_read` | `cd_read_sync(0x3e9, 0x10, 0x160c40)` |
| 0x3a0a20 | `wad_decompress` | the stub's routine |
| 0x3a7b40 | `boot_exit_to_level` | end of `boot_main` |
| 0x12c908 | (vsync wait, *hypothesis*) | `GS_CSR` bit 13 |

## 6. Open

- The level overlay's own entry and frame loop (the RC1 analogue is the overlay's `main`, 0x245c28 on
  Veldin): next step, from level 1's entry 0x3ee988 (import its primary's records).
- The many unnamed set-up calls of §3 and §4.
- Levels 39..54 (another overlay base, 0x241b80): who loads them and how.
