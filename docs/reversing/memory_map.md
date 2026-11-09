# EE RAM map (NTSC-U `SCUS_973.53`)

Companion docs: [`loader_stub.md`](loader_stub.md) (where the image comes from),
[`boot_sequence.md`](boot_sequence.md), [`level_load.md`](level_load.md). Addresses are NTSC-U.
Read from the unpacked image (`assets/dumps/rac3_main.bin`, load 0x100000; Ghidra program
`rac3_ntsc_main.elf`) and from the disc's level files. EE RAM is 32 MB (0x0..0x2000000); the first
1 MB is the kernel's.

## 1. While the stub runs

| range | what | evidence |
|---|---|---|
| 0x800000..0x8bc700 | the stub ELF (`.text` .. `.bss`) | ELF headers |
| 0x8bc700..0xc183e4 | the decompressed record stream (0x35bce4 bytes) | `stub_unpack` 0x800498 |
| 0x1fff000 (down) | the stub's stack (`sp = 0x2000000 - 0x1000`) | 0x80011c |
| 0x70000000..0x70004000 | scratchpad: two 8 KB input halves of the decompressor | 0x8001a4 |

The stub then copies the records into place and jumps to 0x13ada8. Nothing of it is used afterwards.

## 2. The game image

The main ELF's sections, as the stub places them (the "type" is the section type the stream
carries; names are not in the stream, the roles are ours):

| range | type | role | evidence |
|---|---|---|---|
| 0x100000..0x100018 | REGINFO | `gp` = 0x1dc8b0 | record 0; `move gp,a0` 0x13af60 |
| 0x100080..0x116f30 | PROGBITS | *hypothesis* VU microcode | no EE returns |
| 0x116f80..0x13d420 | PROGBITS | **core code**: crt0, `main`, libraries, CD/TOC readers, `load_overlay` | functions below |
| 0x13d480..0x150010 | PROGBITS | core data (e.g. 0x143950 PAL flag, 0x143a07 language) | |
| 0x150080..0x152390 | PROGBITS | core data | |
| 0x152400..0x1d4d80 | NOBITS | **core bss** (TOC, level headers, ...) | crt0 clears 0x152400..0x1d4d70 |
| 0x1d4d80..0x1d5640 | PROGBITS | core small data (`BOPT=` 0x1d4d90, the level 0x1d545c, ...) | |
| 0x1d5680..0x1d98b0 | PROGBITS | boot module data | overwritten by every level (§3) |
| 0x1d9900..0x31be78 | NOBITS | boot module bss | |
| 0x31be80..0x380f90 | PROGBITS | boot module data | |
| 0x381000, 0x381080, 0x381100 | PROGBITS | three small tables (*hypothesis* the `lvl.vtbl` / `camvtbl` / `sndvtbl` of RC1) | |
| 0x381180..0x3f25b8 | PROGBITS | **boot module code**, entry `boot_main` 0x381280 | the first function `main` 0x13b330 calls through its `jalr` loop |
| 0x3f2600..0x3f2618 | REGINFO | zero | |
| 0x1800000..0x1869a98 | PROGBITS ×3 | unexplained, compressed-looking, unreferenced | [`loader_stub.md`](loader_stub.md) §4 |

As in RC1 (`rac1-native/docs/reversing/boot_sequence.md` §1) the image is two programs: the core,
always resident, and a **boot module** (the front end) linked at the addresses every level overlay
uses. The core is 0x100000..0x1d5640; a level's overlay is written from 0x1d5680 on (levels 1..36) or from
0x241b80 on (levels 39..55), see §3.

## 3. Level overlays

A level's code is the record list at the start of its *primary* file (word 0 = 0x80, the offset of
the first record; records as in the stub, terminated by a zero record). `load_overlay` 0x13aff8
copies them (see [`level_load.md`](level_load.md)). Read from the disc for every level that has a TOC
entry:

| levels | records span | entries |
|---|---|---|
| 1..36 | from **0x1d5680** to 0x4e5460..0x53d6c0 | 0x3bb288..0x40d588 |
| 39..55 | from **0x241b80** to 0x53cc08..0x6debb8 | 0x434988..0x574f88 |

Level 1's records, for example: 0x1d5680 data (0xa120), 0x1df800 NOBITS (0xc4c40), 0x2a4480 data,
three small tables at 0x2f6880 / 0x2f7700 / 0x2f7800, code 0x2f7880 (0x2263f8 bytes).
*Hypothesis:* levels 39..55 are the multiplayer maps; their entries are not the single-player main loop ([`main_loop.md`](main_loop.md) §6).
Levels 39..55 are the multiplayer maps, and they are loaded by another executable, `I5BOOTN.ELF`, whose core fills
0x100000..0x241b80 and whose front end sits at 0x241b80 (where these levels then load): [`multiplayer.md`](multiplayer.md) §0.

## 4. The run-time layout block 0x227600

`mem_layout_init` 0x3981a0 (called from `boot_init` 0x3982e0) clears 0xa0 bytes at 0x227600 and
fills them. `X` = *(0x1da0d8), set by 0x3a92c0 from the table at 0x334d30 (37 entries, indexed by
the level 0x1d545c, any value > 0x24 reads entry 0; 0x1c0000 for entry 0, 0x180000 for most
others). X is the size of each of two per-frame buffers: 0x3a93c0 flips `0x1da0dc = 1 - 0x1da0dc`
every frame and points the write pointer 0x1da0d0 at `0x1da0c8[0x1da0dc]`; 0x3a9440 checks the
used size against X and sends the buffer (0x12d938). *Hypothesis:* the frame's DMA packet lists.
Since level overlays reach past 0x3f3000 (§3), a level must lay these buffers out again; not
checked.

| field | value | use found |
|---|---|---|
| +0x04 | 0x100000 | image start |
| +0x08 | 0x3f3000 | the boot module's end rounded up to 4 KB (0x3f2618) |
| +0x0c | 0x3f3000 | **per-frame packet buffer 0**, X bytes (copied to 0x1da0c8 by 0x3a9378) |
| +0x10 | 0x3f3000 + X | **per-frame packet buffer 1** (copied to 0x1da0cc by 0x3a9378) |
| +0x14 | 0x3f3000 + 2X | end of buffer 1 |
| +0x68 | +0x14 + 0x100000 | |
| +0x18 | = +0x68 | **the base of the front end's buffers** (`*(0x227618)`, §5) |
| +0x6c, +0x70 | 0x1f0c000 | top of the level file buffers: the level's primary and gameplay files are read just below it (`level_load_step` 0x39a4a8, state 0) |
| +0x74 | 0x1f20000 | |
| +0x78 | 0x1f28000 | copied to 0x1d4b64 by `boot_init` |
| +0x7c, +0x80 | 0x1f54000 | |
| +0x84 | 0x1fb8000 | |
| +0x88 | 0x1ff8000 | = the heap start (§6) |
| +0x8c | 0x1ffc000 | = the stack base (§6) |
| +0x90..+0x9c | 0x7000000, 0x7100000, 0x7180000, 0x7200000 | not EE RAM; *hypothesis* sizes or another address space |

The ranges between 0x1f0c000 and 0x1ff8000 are not identified yet.

## 5. Fixed buffers found

| address | size | content | evidence |
|---|---|---|---|
| 0x160c40 | 0x8000 | the disc TOC (16 sectors from sector 1001) | `toc_read` 0x13d2e0 |
| 0x1685e0 | 0x60 | the current level's LEVEL header | `level_read_headers` 0x13d310 |
| 0x168640 | 0x1818 | its AUDIO header | same |
| 0x169e58 | 0x26f0 | its SCENE header | same |
| *(0x227618) | | the current language's text bank (decompressed) | `text_bank_load` 0x3b6560 |
| *(0x227618) + 0x400000 | 0x310 sectors | the front end's data file (global header 1 (TOC +0x648), pair at +0x40), its 5 text banks still compressed | `boot_main` 0x381280, first `cd_read_async_a` 0x3a2858 |
| *(0x227618) + 0x600000, + 0x632000 | | two more of its entries, decompressed | `boot_main`, the first two `wad_decompress` calls |
| 0x1ff8000 - n·0x800 | n sectors | staging of a `WAD` (global header 1 (TOC +0x648), pair at +0x10) | `boot_init` 0x3982e0 |
| 0x1000000 | | that `WAD` decompressed; a part of it (offset and size at 0x1000040 / 0x1000044) is sent with `sceSifSetDma` by 0x3980f0. *Hypothesis:* IOP modules or IOP data | same |
| 0x1ff7ff0 - ((n·0x800 + 0x1057) & ~0xfff) | n sectors + 0x60 | *hypothesis* the front end's code when it is read back (global header 1 (TOC +0x648), pair at +0x20); its first word is set to 0x60, the file is read 0x60 bytes after it | `front_reload_read` 0x39a418 |

## 6. Stack and heap

`entry` 0x13ada8 (sce crt0):

- `SetupThread` (syscall 0x3c, 0x13af68): `gp` 0x1dc8b0, stack 0x1ffc000, size 0x4000, args
  0x15c040, root 0x13aff0 → the main thread's stack is **0x1ffc000..0x2000000**.
- `SetupHeap` (syscall 0x3d, 0x13af84): start 0x1ff8000, size 0x4000 → the libc heap is
  **0x1ff8000..0x1ffc000** (16 KB; the game manages its own memory with the block of §4).

## 7. Open

- Fields +0x14..+0x84 of 0x227600: which allocator uses which range.
- The 0x1800000 records.
- The PAL layout (only the record placement has been compared, see `loader_stub.md` §5).
