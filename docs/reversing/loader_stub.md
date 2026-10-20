# The boot ELF: a loader stub and the packed game

Companion docs: [`memory_map.md`](memory_map.md), [`boot_sequence.md`](boot_sequence.md).
Read from a Ghidra 12.0.4 headless import of `assets/dumps/SCUS_973.53` (`r5900:LE:32:default`,
EE plugin), program `SCUS_973.53` in `~/ghidra_projects/rac3-native`. Disassembly and decomp of
every stub function: `scratch/ghidra/stub_disasm.txt`, `scratch/decomp/stub/`.

## 1. The ELF

`SCUS_973.53` (NTSC-U, MD5 `c6075c4a296f656648bc9f64f4f1b09b`, booted by `SYSTEM.CNF`
`BOOT2 = cdrom0:\SCUS_973.53;1`, sector 1000) is a small program whose `.rodata` carries the real
game, compressed.

| section | address | size | content |
|---|---|---|---|
| `.text` | 0x800000 | 0x4fd8 | the stub's code: 51 functions (Ghidra), of which only 5 run (§2) |
| `.data` | 0x805000 | 0x9dc | libkernel tables |
| `.rodata` | 0x805a00 | 0xb57fa | libc strings (`# TLB spad=0 kernel=...`, printf digits), then at **0x806080** (file 0x7080) the packed game, a `WAD` stream of 0xb517a bytes reaching exactly the end of the section (0x806080 + 0xb517a = 0x8bb1fa) |
| `.sbss` / `.bss` | 0x8bb200 / 0x8bb280 | 0x10 / 0x1480 | end at **0x8bc700**, the decompression buffer's start |

One `PT_LOAD`, 0x800000, file size 0xbb1fa, memory size 0xbc700. The rest of `.text` (libkernel
`_InitTLB`, `GetMemorySize`, printf; e.g. 0x800698, 0x8006e0, 0x8010f8, 0x802490 have no callers)
is linked in but never reached from the entry.

The PAL ELF `SCES_524.56` has the same stub code (17 words differ, all in the low 16-bit immediates of data
addresses: its `.bss` ends at 0x8bc980, the buffer moves there, 0x80049c); its stream is also at
0x806080 and is 0xb53fc bytes (§5).

## 2. What the stub does

| address | name in the project | what |
|---|---|---|
| 0x800008 | `stub_entry` | zeroes every GPR (incl. `hi1/lo1/sa`) and FPR, `ctc1 zero,fcsr`; `sp = 0x1fff000`, `s8 = sp - 0x4000` (0x800110..0x800124); `jal 0x800488`; **`jr v0`** (0x800134). No syscall: no `SetupThread`/`SetupHeap` here, the game's crt0 does those. |
| 0x800488 | `stub_unpack` | `stub_wad_decompress(0x806080, 0x8bc700)` (0x8004a8..0x8004b4), then the record loop (§4); returns the entry |
| 0x800160 | `stub_wad_decompress` | the decompressor (§3); returns the decompressed size (`subu v0,t5,a1`, 0x80042c) |
| 0x800430 | `stub_spr_dma_kick` | starts one toSPR DMA (§3.1) |
| 0x800450 | `stub_spr_dma_wait` | spins while `D9_CHCR & 0x100` |

`stub_unpack` is compiled without optimisation (all locals on the stack); `stub_wad_decompress` is
hand-scheduled assembly (it saves `ra` in the upper half of `ra` with `pcpyld ra,ra,zero`,
0x800160, restored by `pcpyud` at 0x800420).

**The game carries the same decompressor.** 0x3a0a20 in the unpacked image is the same routine word
for word (191 of 202 words identical, the 11 others are its `jal`/`j` targets, relocated to its
helpers 0x3a0cf0 / 0x3a0d10). The game uses it on every `WAD` file it reads (e.g. boot_init 0x3982e0,
boot_main 0x381280).

## 3. The `WAD` compression

### 3.1 Input streaming

The decompressor never reads the source in main RAM. It streams it through the scratchpad
(0x70000000, 16 KB) in two 8 KB halves with the toSPR DMA channel (ch. 9, `v1 = 0x1000d400`):

- `stub_spr_dma_kick` 0x800430: `D9_SADR (+0x80) = t6`, `D9_QWC (+0x20) = 0x200` (8 KB),
  `t6 ^= 0x2000`, `D9_MADR (+0x10) = t3`, `D9_CHCR (+0x00) = 0x100` (STR, normal mode).
- At start (0x8001a0..0x8001b8): `t3 = src + 0x10`; fill half 0, wait, fill half 1 (not waited);
  `t3 += 0x4000`. The reader `t7` starts at 0x70000000.
- `t1` = bytes of stream left from the start of the current block (`size - 0x10` at start). The end
  pointer `t2` is `t7_block_start + t1` once `t1 <= 0x1fff` (the last block), else 0x80000000
  (never reached).
- **Block switch** (§3.3, the "skip" token), 0x800388..0x8003b4: wait for the pending DMA,
  `t1 -= 0x2000`, refill the half just consumed with the next 8 KB from `t3` (`t3 += 0x2000`), move
  `t7` to the start of the other half, recompute `t2`. In file terms: the stream after the 16-byte
  header is cut into 0x2000-byte blocks; no token crosses a block end; the skip token jumps to the
  next block start (`src + 0x10 + k*0x2000`).

### 3.2 Header (16 bytes)

| offset | size | field |
|---|---|---|
| 0x0 | 3 | magic `W A D`. The check (0x800168..0x800188) is `(u16[0] ^ 0x4157) == (u8[2] ^ 0x44)`; on failure `teq zero,zero` (0x800478) |
| 0x3 | 4 | total size **including** the header, unaligned (`ldl/ldr a3,3(a0)`, low 32 bits by `sllv t1,a3,zero`) |
| 0x7 | 9 | not read |

### 3.3 Tokens

`out` is the output pointer (`t5`), `in` the input (`t7`). A *match* copies from `out - dist`, byte by
byte (overlap allowed): 2 bytes, then a `do { } while (--n > 0)` loop, so **length = 2 + max(n, 1)**.
After every match the low 2 bits of the byte two before the current input (`lbu v0,-0x2(t7)`,
0x8003f0) give `t` = 0..3 trailing literals: the code stores 3 bytes from `in` unconditionally and
advances both pointers by `t` (0x800408..0x80041c).

Two states. **First byte** (0x8001d8): if `b - 0x11 > 0`, copy `b - 0x11` literals and go to state B;
else state A without consuming it.

**State A** (0x800218, after a match without trailing literals, or at start): end if `in >= t2`;
`b = *in++`:

| `b` | token | action |
|---|---|---|
| 0x00 | long literal run | `n = *in++ + 0xf`; copy `3 + n` literals (0x800240); then state B |
| 0x01..0x0f | literal run | copy `3 + b` literals; then state B |
| >= 0x10 | a match | dispatch below |

**State B** (0x800288, after literals): end if `in >= t2`; `b = *in++`; dispatch (0x800298):

| `b` | token | distance | `n` (length = 2 + n) | address |
|---|---|---|---|---|
| 0x40..0xff | short match | `1 + ((b >> 2) & 7) + (*in++ << 3)` | `(b >> 5) - 1` (len 3..8) | 0x8002c0 |
| 0x20..0x3f | match | `1 + (b0 >> 2) + (b1 << 6)` | `b & 0x1f`, or if 0: `*in++ + 0x1f` | 0x8002f0 |
| 0x10..0x1f | far match | `0x4000 + ((b & 8) << 11) + (b0 >> 2) + (b1 << 6)` | `b & 7`, or if 0: `*in++ + 7` | 0x800330 |
| 0x00..0x0f | **illegal in state B**: `teq zero,zero` (0x8002b8) | | | |

`b0, b1` are the two bytes after the opcode (and after the length byte, when there is one); the
trailing-literal count is `b0 & 3` (`b & 3` for the short match).

Special far matches, when `((b & 8) << 11) + (b0 >> 2) + (b1 << 6) == 0` (0x800374..0x800384):

- `n == 1` (`11 00 00`): no copy; go to the trailing-literal step (`b0 & 3`), i.e. a no-op that can
  carry up to 3 literals.
- `n != 1` (e.g. `12 00 00`): **block switch** (§3.1); state A at the new block.

End: the loop ends when `in` reaches `t2` at the top of a state; the return value is the number of
bytes written.

The grammar is the LZO1X family's (same short/long match encodings and the 2-bit trailing literal
state), with three differences visible in the code: one length-extension byte instead of LZO's
zero-byte chains, no M1 match after literals (it traps), and the dist-0 far match used as a block
switch instead of end of stream. (Wrench's `docs/file_loading.md` describes the same packets and the
`12 00 00` + `0xEE` padding; it agrees with the code above.)

### 3.4 Reference implementation

`scratch/tools/rac3_unwad.py` (our own, written from the listing; every branch cites its address).
It reproduces the block switch by position: block `k` starts at `0x10 + k*0x2000`.

## 4. The unpacked stream: records

`stub_unpack` 0x8004d0..0x800658 reads the decompressed buffer at 0x8bc700 as a list of records:

| offset | field |
|---|---|
| 0x0 | `dest` |
| 0x4 | `size` |
| 0x8 | not read by the stub. Its values are 1, 8 and 0x70000006: the ELF section types `SHT_PROGBITS`, `SHT_NOBITS`, `SHT_MIPS_REGINFO` |
| 0xc | `entry`: the first record's is kept; **the loop ends at the first record whose `entry` differs** (0x800518..0x80052c) and returns the kept one |
| 0x10 | `size` bytes of data (also for NOBITS records, as zeros) |

Copy (0x800534..0x800640): if `size`, the data address and `dest` are all multiples of 8, `ld/sd`
`size` bytes; otherwise 32-bit words **from `dest` to `dest + size` inclusive** (`sltu v0,v1,v0` at
0x800600 exits only when the end is below the pointer): one word more than `size`, taken from the
next record's header. Next record at `data + size` (no alignment).

The NTSC stream decompresses to 0x35bce4 bytes (buffer 0x8bc700..0xc183e4) and holds 18 records,
entry **0x13ada8** for all. The buffer ends exactly after the last record: there is no terminating
record, so the loop stops on whatever word lies at 0xc183f0 (the would-be `entry` past the buffer).
*Hypothesis: that RAM is still zero when the stub runs, so the loop ends there.* A RAM dump would
settle it (see §6).

The records are the sections of the original linked game ELF, in its order:

| dest | size | type | role (evidence) |
|---|---|---|---|
| 0x100000 | 0x18 | REGINFO | `ri_gp_value` = **0x1dc8b0** (matches the `gp` the crt0 passes to `SetupThread`, 0x13af60) |
| 0x100080 | 0x16eb0 | PROGBITS | no `jr ra`, no EE code: *hypothesis* VU microcode (`.vutext` in RC1) |
| 0x116f80 | 0x264a0 | PROGBITS | core code: crt0 0x13ada8, `main` 0x13b330, libkernel/libc/libcdvd/libpad... (606 functions) |
| 0x13d480 | 0x12b90 | PROGBITS | core data |
| 0x150080 | 0x2310 | PROGBITS | core data (strings) |
| 0x152400 | 0x82980 | NOBITS | core bss: crt0 clears 0x152400..0x1d4d70 (0x13aebc..0x13af34) |
| 0x1d4d80 | 0x8c0 | PROGBITS | core small data (`BOPT=` / `gooey` 0x1d4d90 / 0x1d4d98) |
| 0x1d5680 | 0x4230 | PROGBITS | boot module data (overwritten by a level, §memory_map) |
| 0x1d9900 | 0x142578 | NOBITS | boot module bss |
| 0x31be80 | 0x65110 | PROGBITS | boot module data |
| 0x381000 / 0x381080 / 0x381100 | 0xc / 0x14 / 0x8 | PROGBITS | three small tables; *hypothesis* the `lvl.vtbl`, `camvtbl`, `sndvtbl` of RC1 |
| 0x381180 | 0x71438 | PROGBITS | boot module code: `boot_main` 0x381280 (1526 functions) |
| 0x3f2600 | 0x18 | REGINFO | all zero |
| 0x1800000 | 0x6374 | PROGBITS | see below |
| 0x1806380 | 0x2f3c0 | PROGBITS | see below |
| 0x1835780 | 0x34318 | PROGBITS | see below |

**The 0x1800000 records are an open question.** They are identical in the NTSC and PAL streams, are
not EE code (no `jr ra`), and their bytes look like `WAD`-compressed data: `12 00 00` + `0xEE`
padding to 8 KB block boundaries, long-match tokens `20 df fc 03`. But they carry no `WAD` header
(the first record starts 4 bytes into what would be one, the other two mid-stream), and nothing in
the main image refers to 0x1800000..0x1869a98 (no `lui 0x180..0x186`, no pointer, no constant in the
decompiled code). *Hypothesis: data linked into the ELF that the game does not use.*

## 5. Unpacked images

Produced by `scratch/tools/rac3_unwad.py assets/dumps/SCUS_973.53 <prefix>` and copied to
`assets/dumps/` (load addresses and SHA-1 in `assets/dumps/rac3_main.load.txt`):

| file | load | end | content |
|---|---|---|---|
| `rac3_main.bin` | 0x100000 | 0x3f2618 | records 0x100000..0x3f2600, the extra word of the inclusive copies included, gaps zero |
| `rac3_main_hi.bin` | 0x1800000 | 0x1869a98 | the three high records |
| `rac3_main.elf` | | | both as an ELF (one PT_LOAD per record, entry 0x13ada8, first REGINFO only) by `scratch/tools/rac3_mkelf.py`: the program `rac3_ntsc_main.elf` in the Ghidra project |
| `rac3_main.unpacked.raw` | 0x8bc700 | | the decompressed record stream itself |
| `rac3_pal_main.bin` | 0x100000 | 0x3f2798 | the same from `SCES_524.56` |

Sanity checks done:

- The decompressor ran to the end of the stream with no illegal token, and the record chain ends
  exactly at the end of the output (0x35bce4) in both regions.
- The crt0 at the entry clears the bss of record 6 and calls `SetupThread` with the `gp` of record 1.
- Ghidra finds 2141 functions; the libkernel syscall stubs are named by the EE plugin
  (`SetGsCrt` 0x11ea20 ... `FlushCache` 0x11f0a0, `sceSifSetDma`, ...); the code calls the
  decompressor, the CD and the TOC as described in the other notes.
- Strings of the Sony libraries appear (`SceCdCallbackThread`, `sceGsDefDispEnv: ...`).
- PAL: the same 18 records; the core ones up to 0x1d5680 have the same addresses and sizes, the
  boot module's move by -0x80..-0x100 (its code section is 0x381080, size 0x716f8, image end
  0x3f2798); the high records are byte-identical.

## 6. What a RAM dump would add

Not needed for the image itself (the decompressor is checked by the consistency above), but two
points need the running game. Ask the user for a PCSX2 EE RAM dump (32 MB, `eeMemory.bin`, through
the debugger's memory dump or a savestate) taken **at the title screen of the NTSC disc**:

1. Compare 0x100080..0x1d5640 (core code and read-only data) with `rac3_main.bin`: code must match
   byte for byte.
2. Look at 0x1800000..0x1869a98: unchanged (dead data) or overwritten (then by what).
