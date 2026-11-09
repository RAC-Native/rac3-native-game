# The disc TOC and the level-load path

Companion docs: [`boot_sequence.md`](boot_sequence.md), [`memory_map.md`](memory_map.md),
[`languages.md`](languages.md). Code read in the Ghidra program `rac3_ntsc_main.elf`; disc
structures checked on the NTSC-U ISO (`assets/iso/rac3-ntsc-u.iso`) and the PAL one. Only layouts
are given here, no disc contents.

## 1. The TOC

The ISO9660 tree holds only the boot files (and, on the NTSC disc, a Sly 2 demo and the network
GUI); the game data is read by sector.

- `toc_read` 0x13d2e0 = `cd_read_sync(0x3e9, 0x10, 0x160c40)`: **sector 1001, 16 sectors
  (0x8000 bytes) to 0x160c40**. Called once, from `boot_init` 0x3982e0 (after `SYSTEM.CNF`, sector
  1000).
- `cd_read_sync` 0x13d290 (sector, count, dest) = `cd_read_start` 0x13cd28, then 0x13ca28,
  0x13b620, 0x13cdf0(0) (wait). `cd_read_start` either calls 0x12ba20 (when the word at gp-0x7b04 = 0x1d4dac is 0) or
  sends SIF RPC 0x38 through 0x13c578 with (sector, count, dest). Asynchronous reads:
  `cd_read_async_a` 0x3a2858 (guarded by 0x1ccfd4) and `cd_read_async_b` 0x3a2940.

Layout, from the code's addressing (TOC base 0x160c40) and checked on both discs:

| TOC offset | content |
|---|---|
| 0x0000..0x7400 | 8 **global file headers** back to back, each starting `{u32 header_size, u32 base_sector}` followed by `{relative sector, sector count}` pairs. NTSC sizes 0x648, 0x48, 0xbf0, 0xc30, 0x398, 0x2340, 0x3c8, 0x2ab0 (ending exactly at 0x7400); PAL the same sizes, other sectors |
| 0x7400 + 0x18·L | **level table**, entry L (128 slots; 51 used on NTSC, slot 0 empty): `+0x0` AUDIO header sector, `+0x4` its size, `+0x8` LEVEL header sector, `+0xc` size, `+0x10` SCENE header sector, `+0x14` size (sizes in sectors, not read by the code found) |

Global header use found so far (names are ours):

| header | TOC offset | used by | how |
|---|---|---|---|
| 1 ("misc") | 0x648 | `boot_init` (+0x10/+0x14: a `WAD` sent to the IOP), `boot_main` (+0x40/+0x44: the front end's data file), `front_reload_read` 0x39a418 (+0x20/+0x24) | sector = base (0x16128c) + relative |
| 3 | 0x1280 | `asset_lookup_by_id` 0x3a1630, ids 4000..5999 | base 0x161ec4 |
| 5 | 0x2248 | `asset_lookup_by_id`, ids 1000..1999 and >= 7000 | base 0x162e8c |
| 0, 4, 6, 7 | | referenced (0x160c44.., 0x162af4.., 0x1651cc.., 0x165594, 0x166e08) by code not yet read | |

## 2. A level's headers: `level_read_headers` 0x13d310

`level_read_headers(level, buf)` (called by `boot_exit_to_level` 0x3a7b40 with the level 0x1d545c
and `buf` 0x2d2180, and by 0x3bd310):

| reads | to | size kept |
|---|---|---|
| 1 sector at TOC[0x7408 + 0x18·L] | **0x1685e0** (LEVEL header) | 0x60 |
| 4 sectors at TOC[0x7400 + 0x18·L] | **0x168640** (AUDIO header) | 0x1818 |
| 5 sectors at TOC[0x7410 + 0x18·L] | **0x169e58** (SCENE header) | 0x26f0 |

Each copy is `0x13d258(dst, buf, n)`. (0x1685e0 lies in the unused tail of the TOC buffer.)

LEVEL header fields read so far: `+0x0` 0x60 (its size), `+0x4` the level's base sector (0x1685e4),
`+0x8` the level number (equal to L on every NTSC entry), `+0x10/+0x14` **primary** (relative
sector, count), `+0x20/+0x24` **gameplay** (relative sector, count). `+0xc`, `+0x18`, `+0x48` are
also read (0x1685ec, 0x1685f8, 0x168628), by code not examined yet.

## 3. `boot_exit_to_level` 0x3a7b40

Run when the front end's loop ends (`boot_main`):

1. If 0x3bd798() == 0: 0x38a5c0(6); `0x1d4b48 = 0` (the load state); **level 0x1d545c =
   0x1d9d84** (gp-relative store); `FlushCache(0)`; stop/drain the CD (0x13cf80(2,…), 0x13ca28,
   0x13b620); 0x3a56f0, 0x3a1ee8; `0x1ccfd7 = 1`; for the 6 words at 0x1a3140 that are set: 0x13bf00,
   0x13bed0, clear; screen fade values (0x225bd0.., 0x1d9cc4..).
2. `level_read_headers(0x1d545c, 0x2d2180)`.
3. Loop: `FlushCache(0)`, 0x12c908(0), 0x39c6d8, 0x39b0a8, **`level_load_step` 0x39a4a8** until it
   returns 1.
4. Wait for 0x14258c == 2 and 0x142594 < 0 (the same frame calls meanwhile); drain the CD; 0x13bed0,
   0x13cf40(0), 0x13cdf0(0) ×2; `0x1ccfd7 = 0`; 0x3a9d40.

Then `boot_main` returns, and `main` calls `load_overlay` 0x13aff8, which copies the code records of
the file at `*(0x1d4b50)` (the primary, §4) and returns the level's entry.

## 4. `level_load_step` 0x39a4a8

First it polls the CD (0x13ca28, 0x13b620, 0x13cdf0(1)): busy → return 0 (after 0x2d0 polls with
0x1d52e0 == 1, it calls 0x13ceb0 and steps the state back to retry); 0x12bc00 true → also back one
state. Then a switch on **0x1d4b48**:

| state | action |
|---|---|
| 0 | `0x1d4b54 = *(0x22766c) - align4k(gameplay_count·0x800)`; `0x1d4b50 = 0x1d4b54 - align4k(primary_count·0x800)`; read the **primary** (base + `+0x10`, `+0x14` sectors) to 0x1d4b50 (`cd_read_async_b`) |
| 1 | read the **gameplay** file (base + `+0x20`, `+0x24`) to 0x1d4b54 |
| 2 | wait for 0x1d4b4c == 0; 0x3a4520; 0x3a1458 |
| 3 | wait for 0x1a3140 != -1 |
| 4 | 0x3a14f8(0) |
| 5 | when 0x1a3144 != -1: 0x13bed0, **return 1** |

`*(0x22766c)` is 0x1f0c000 (`mem_layout_init`), so a level's primary and gameplay files sit just
below 0x1f0c000, primary first.

## 5. The primary file and the overlay

The primary's word 0 is the offset of the code records (0x80 on every level checked). The records
have the stub's format and end with a zero record. `load_overlay` 0x13aff8 copies them in place
(`p = *(0x1d4b50)`, records at `p + *p`). Levels 1..36 load from 0x1d5680, 39..55 from 0x241b80; the
entries are listed per range in [`memory_map.md`](memory_map.md) §3 (level 1: entry 0x3ee988).

The front end's code takes the same path when it is read back: `front_reload_read` 0x39a418 puts
`0x1d4b50` below 0x1ff7ff0, writes `0x60` into its first word and reads global header 1's
`+0x20/+0x24` file 0x60 bytes after it (called from 0x3bd088, *hypothesis* the quit-to-title path).

## 6. Open

- ~~The overlay's own boot~~: level 1's entry 0x3ee988 is its main loop, see [`main_loop.md`](main_loop.md);
  the gameplay file holds the level's eight text banks ([`languages.md`](languages.md) §5), the rest is unread.
- Global headers 0, 2, 4, 6, 7; LEVEL header fields `+0xc`, `+0x18`, `+0x28` on; the AUDIO and SCENE
  headers beyond the lookups in [`languages.md`](languages.md).
- Levels 39..55: the multiplayer's, loaded by another executable, `I5BOOTN.ELF` (the main menu's MULTIPLAYER runs it by
  LoadExecPS2), over its own core: [`multiplayer.md`](multiplayer.md) §0. Its loader is load_overlay's copy 0x193058.
- How the level number 0x1d9d84 is chosen outside the title's "new game" state (0x3bd088, 0x3bd310,
  0x39eef0, 0x39c5c8 write 0x1d545c).
