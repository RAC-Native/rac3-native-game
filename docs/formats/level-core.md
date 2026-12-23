# A level's container and core

What the setup's exporter reads from a level (milestone M3a of [renderer-port.md](../renderer-port.md)), measured on the
NTSC-U disc (SCUS-97353), level 1 unless said otherwise. RAC3 keeps Going Commando's layout almost field for field:
rac2-native-game's `docs/formats/level-core.md` and `src/formats/level_core` were the starting point, and each field
below was checked on RAC3's data (every level decodes; the numbers are level 1's) and, where the game keeps it, against
what the running game holds (§ The check). Only layouts are given here, no disc contents.

Code: `src/formats/` (the static library `rac3_formats`), `src/setup/level_core_tool.cpp` (`rac3-levelcore`).

## The container

The TOC and the level table are in [level_load.md](../reversing/level_load.md) §1–2: sector 1001, the level table at
TOC + 0x7400 + 0x18 L (AUDIO, LEVEL, SCENE headers' sectors and sizes). 51 slots are used on NTSC (1..55; 39..55 have
no AUDIO header).

**The LEVEL header** (0x60 bytes; `level_read_headers` 0x13d310 keeps it at 0x1685e0) is Going Commando's `LEVELn.WAD`
header: `+0x00` its size, `+0x04` the base sector, `+0x08` the level, `+0x0c` 0 (Going Commando's reverb), then
(relative sector, sectors) pairs: `+0x10` the **primary** (Going Commando's `data`), `+0x18` the sound bank, `+0x20`
the gameplay file, `+0x28` the occlusion, `+0x30/+0x38/+0x40` three chunks, `+0x48/+0x50/+0x58` their sound banks.
Level 1: primary +0x314 (0x1f28 sectors), sound bank +0x1 (0x313), gameplay +0x223c (0x297), occlusion +0x24d3 (0xc);
level 10 is the first with chunks.

**The primary's head** (0x80 bytes) is Going Commando's data WAD: ten (offset, size) byte ranges, then `+0x50`
0xffffffff (Going Commando's eleventh range, `transition_textures`, absent) and zeroes. Word 0 is the overlay's offset,
so `load_overlay`'s `p + *p` (level_load.md §5) is range 0.

| Range | | Level 1 (offset, size) | Stored |
|---|---|---|---|
| 0 | overlay (the code records) | 0x80, 0x3484a4 | raw |
| 1 | `core_index` | 0x348540, 0x8990 | **raw** (WAD LZ in Going Commando) |
| 2 | `gs_ram` | 0x350f00, 0x79800 | raw |
| 3 | `hud_header` | 0x3ca700, 0x133c | raw |
| 4..8 | `hud_banks` | 0x3cba40, 0xd676; 0x3d90c0, 0x202f9; three of 0x10 (empty streams) | WAD LZ |
| 9 | `core_data` | 0x3f9480, 0xb9a735 (0x1312ee0 decompressed) | WAD LZ |

The same on every level checked (2, 3, 10, 20, 40, 55): the HUD ranges have the same sizes on each.

**WAD LZ** is Going Commando's stream ("WAD", the size, then packets): `src/formats/wad_lz` is rac2-native-game's
(ReRAC's algorithm), unchanged.

## The index (`core_index`)

Going Commando's, the same offsets (the first table at 0xc0):

| Offset | Field | Level 1 |
|---|---|---|
| 0x00 | `gs_ram` table: count, offset (16 bytes an entry) | 0x1c0 @ 0x5330 |
| 0x08 | tfrags: offset in `core_data` | 0 |
| 0x0c | occlusion | 0x21e340 |
| 0x10 | sky | 0x29aec0 |
| 0x14 | collision | 0x311640 |
| 0x18 | moby classes: count, offset (32 bytes each) | 0xe3 @ 0xc0 |
| 0x20 | tie classes (32 bytes each) | 0x4e @ 0x1d20 |
| 0x28 | shrub classes (48 bytes each) | 0x16 @ 0x26e0 |
| 0x30 | tfrag textures (16 bytes each) | 0x6d @ 0x2b00 |
| 0x38 | moby textures | 0x8f @ 0x31d0 |
| 0x40 | tie textures | 0xa6 @ 0x3ac0 |
| 0x48 | shrub textures | 0x37 @ 0x4520 |
| 0x50 | particle textures | 0x41 @ 0x4890 |
| 0x58 | effect textures | 0x69 @ 0x4ca0 |
| 0x60 | the textures' texels: base offset in `core_data` | 0x56cc80 |
| 0x64 | the particle bank | 0xa1fa80 |
| 0x68 | the effect bank | 0xa51680 |
| 0x88 | `core_data` compressed size (= range 9's) | 0xb9a735 |
| 0x8c | `core_data` decompressed size | 0x1312ee0 |

Not identified: 0x6c..0x84 (level 1: 0x7010, 0x72a0, 0x7987a0, 0x8590, 0x11d8840, 0x8e, 0xe, the same kind of values
as Going Commando's), and **0x90..0xbc, new in RAC3** (level 1: 0, 0, 0x4000, 0x400, 0xaed680, 0, 0, 0x8574, then zeroes;
0xaed680 is 0x40 below the first moby class). Every table is back to back with the next, ending at the `gs_ram` table,
and the decoder checks both sizes at 0x88 / 0x8c.

Per level (`rac3-levelcore info`): level 1 227 moby, 78 tie, 22 shrub classes, 802 tfrags, textures tfrag 109, moby
143, tie 166, shrub 55, particle 65, effect 105; level 8 2,876 tfrags; level 39 (multiplayer) 92 mobys, no ties or
shrubs, one tfrag.

## Class records

As Going Commando's: the class data's offset in `core_data` (0: no data in this level), the class id (o_class), two
zero words, 16 bytes of texture remap (the class's local texture → its kind's texture table, 0xff none). Shrubs: 16
more bytes, zero on level 1. On level 1, 76 of the 227 moby records have no data (151 have); every tie and shrub has.

## Textures

A texture record (16 bytes), as Going Commando's:
- **+0:** the texels' offset from the texel base (index +0x60).
- **+4:** width | height << 16 (32..128 on level 1).
- **+8:** low halfword the mip levels; high halfword the palette, in 256-byte pages of `gs_ram`.
  - 3: mips 0 and 1 in `core_data` (mip 0 w × h, then mip 1), mip 2 in `gs_ram` at +12's page. Every tfrag, tie
    and shrub texture, 120 moby textures.
  - 1: mip 0 only (11 moby textures).
  - 0: none in this level's data (12 moby textures on level 1, Going Commando had six: the hero's, from `ARMOR.WAD`;
    their texel offsets, 0x5000..0x17800, are into another file: to find, with the hero's classes 0..2).
- **+12:** low halfword mip 2's page (0xffff none), high halfword 0xffff.

T8, linear; the palette 256 CT32 colours in the GS's CSM1 order, alpha 0..0x80. The `gs_ram` table's entries (format,
width | height, offset, destination): 0x13 T8 for the small mips, 0 CT32 for the palettes, whose size field is 0. The
particles' (palette, 0, texels, side) and effects' (palette, texels, width, height) records are Going Commando's, from
their banks.

**The export** (`rac3-levelcore export <iso> <dir>`, run by the setup into `assets/generated/mrp/`, never committed) writes
rac1-native-game's MRPT format byte for byte (`src/formats/mrp_textures.h`; the palette kept in CSM1's order, as rac1's
renderer reads it) where rac1's renderer looks for it:
`world/level<n>/textures_{tfrag,tie,shrub}.mrpt`, `moby/level<n>/textures.mrpt`, and `fx/level<n>/textures_{particle,effect}.mrpt`
(not in rac1). Every record is written, in the index's order (a texture with no data has no mips). 51 levels, 340 MB, 2 s.

## The check

**Against the GS replica.** `tools/gdb/dump_gs_textures.py` runs `rac3-native` under gdb and, at `exit()`, writes the
replica's texture cache (`Gs::tex_snaps_`: every TEX0 / TEXA decoded in the run, its last decode, never cleared);
`rac3-levelcore texcheck <dir> <level> <dump> [from_id]` looks for each T8 / CT32 image among the exported mips decoded
through their palettes, by content. The images at TBP 0 are the frame read back as T8 by the screen effects (158 on
level 1), left out.

The reference run (docs/status.md's pad script) to frame 3600, level 1 from about 2950:

- 348 distinct T8 images: **298 are exported mips** (mip 0: 56, mip 1: 72, mip 2: 170), of tfrag 67, tie 121, shrub 41,
  moby 40, particle 2 and effect 12 textures. The same with the MRP off (`RAC3_MRP_TFRAG/SHRUB/TIE/MOBY=0`).
- 5 of sizes no level texture has, and 8 decoded before the level (decodes 4..33: the title's).
- 37 others, all in the streaming area (TBP 0x31fc..0x341c, where mips 0 and 1 are sent each frame) under a level
  palette, in bursts (decodes 589..591, 849..860, 981..987, 1116, 1572..1584, 1705..1712, 1822..1824, 1875..1876): six are another exported
  texture's indices under the new palette (the slot's texture before), the others no exported texture's. So the replica
  decoded those slots before their texels arrived; whether the game draws so on the PS2 for a frame or the replica
  orders the uploads late is open (the GS side, not the decode).
- From frame 2900 on (`from_id` 1969) only eight textures are decoded anew (the rest kept in the cache), all exported.

**Against EE RAM.** `rac3-levelcore ramcheck <iso> <level> <dump>` with `RAC3_RAMDUMP=3250,<file>` of the same run:

- `core_data` is decompressed whole at **0x91e000** (to 0x1c30ee0). The level's region table at 0x1ea9c0.. holds its
  parts' addresses: 0x91e000 (tfrags), 0xb3c340 occlusion, 0xbb8ec0 sky, 0xc2f640 collision, 0xe8ac80 texels,
  0x133da80 particles, 0x136f680 effects, 0x140b6c0 / 0x18fd7c0 / 0x1ae1e00 the moby / tie / shrub classes (its
  0x1ea9cc is the gameplay file's 0x51e000, [languages.md](../reversing/languages.md) §5).
- As on the disc: occlusion, collision, the texels, both banks (100%), the sky 98.7%, the classes 95.8..97.4% (the load
  turns their offsets into pointers and writes GS registers in), the tfrags 77.9%. Every texture's mips 0 and 1 are
  in RAM as decoded (109 / 131 / 166 / 55): the game sends them to the GS from there.
- The class pointer tables, one word per class with data, in the index's order: moby **0x1fd200** (151, ended by
  0x1f0c000), tie **0x23c580** (78), shrub **0x2384f0** (22).
- The index is not kept: the load makes its own tables of it.

## The classes (for M3b..d)

Read on level 1, the disc's header against the one in RAM after the load (which shows the offset fields: the load
relocates them to pointers). The shrubs, the tfrags and the ties are exported (§ The world asset); the mobys M3d's.

**Tie class** (Going Commando's header, `GcUyaDlTieClassHeader`): `+0x00..+0x08` the three LODs' packet tables (offsets;
0 for a LOD the class lacks: many classes have one or two), `+0x0c` the packet counts (bytes) then the texture count (`+0x0f`),
`+0x10..+0x18` the distances (the load swaps +0x14 and +0x18 in RAM), `+0x1c` the ad-gif table (relocated; 0x50 bytes a
texture), `+0x30` written at load (a run-time pointer), `+0x34` an offset (relocated), `+0x3c` written at load, `+0x40` the scale,
`+0x44` **the class id** (o_class), `+0x48` a float (10.0), `+0x50` the bounding sphere. A packet table entry (16 bytes): `+0`
the data's offset from the table, `+4` the texture count, `+6` the header's UNPACK size (its strips + 3) and `+7` its
quadwords, `+8` the vertices' offset in quadwords (4) and `+9` their quadwords (`+5`, `+0xa..+0xd` not read by the chain).
The packet (level 1, class 5863: 4 strips, strip 0 of 14 vertices at tag 6): `+0x00` Going Commando's texture destinations,
but its last word is 0xfffffff7 with one texture, 0xfffffff2 with two (RAC3's tie program reads that head at VU1 qword 0);
`+0x10` the textures' sources (offsets in the ad-gif table, multiples of 0x50); `+0x20` the unpack header and from `+0x2c` the
strips, 4 bytes each, as Going Commando's; the vertices at `+0x40`.

**The tie pass's chain** (level 1's frames, `RAC3_DMA_TAGS`; tie A is RAC3's own program, `src/mrp/tie_mrp.h`): at its start
the 10 constant qwords to VU1 966..975 (the GIF tags, the output buffers' biases and addresses, the instance buffers 0xd6 /
0x11c; static data of the level's code, level 1's 0x2ee9f0) and MSCALF 0x016; STROW 0x4b000000, OFFSET 0x46, STCYCL 4 / 4.
Then per packet, REFs of the class's data in RAM: the head V4_32 to qword 0, each texture's ad-gif V4_32 to 1 + 5 k (the
packet's `+0x10` source), the header V4_8 unsigned to 1 + 5 n, **MSCAL 0x006**, the vertices V4_16 to 48, a set-up start
**0x008 or 0x00a** (both convert the list in place: ITOF; their lists and draws are the same in every class of the 51 levels),
then per instance its 6 qwords V4_32 at TOPS + 0xd6 (the rows, m, the alpha, the culling's sign, the fog: the EE's) and its
colours V4_8 at TOPS + 0xdc, and MSCAL 0x000 (0x002, with the culling, only after 0x00a; 0x010 then 0x012, the colours replaced,
left to the program).

**Shrub class:** as Going Commando's: `+0x00` the bounding sphere, `+0x10` the mip distance, `+0x20` the scale, `+0x24`
the class id, `+0x28` the packet count (up to 120: level 28's class 3719), `+0x2c` **the normals' offset** (relocated;
Going Commando's decoder does not read it), `+0x14 / +0x18` written at load; the packets' (offset, size) pairs at
+0x40, the offset relocated to class + offset: there, 16 bytes of VIF codes, then the packet's header (texture prims,
GIF tags, vertices, the vertices' quadword) at class + 0x10 + offset, as Going Commando's decoder reads it. At +0x2c,
**24 normals**, 8 bytes each (s16 x y z, 32767 = 1, w 0), after the last packet: every one a unit vector in all 640
classes of the 51 levels that have a next class to bound them, the class then padded (0xc0..0xf0 bytes from +0x2c to
the next class). 24 is the count of an instance's lit colours (the instance block's 24 colours; a vertex's colour index,
its UV's w, picks one): *hypothesis*, the EE lights them from these normals (the shrub lighting 0x4a3d80,
renderer-port.md M0; not read yet).

**Shrub packet** (as the shrub program finds it in VU1 memory before its set-up start 0x011 / 0x015, at buffer base
122 - vi11: `src/mrp/world_mrp.h`): qword 0 the header (texture prims, GIF tags, vertices n, the vertices' qword), the
tags, the texture prims (4 A+D qwords each), then at the vertices' qword array A (s16 x y z, the GS slot) and array B
(s16 s t h, w the colour index | 0x8000 a strip's end), n qwords each, as rac1's.

**Moby class:** `+0x00` the packet table (0x80 typically; 0 for the hero's classes 0..2, whose meshes come from other
files, below), `+0x04` the high / low / metal packet counts, `+0x07` the first metal packet (high + low), `+0x0c` the
sequences' count, `+0x10 / +0x14 / +0x18 / +0x1c` offsets (relocated; Going Commando: the skeleton, the joints' table),
`+0x20` an offset (relocated) to a list of the class's texture prims (16 bytes each, the last word the address of a VIF
list's prims UNPACK, bit 31 the list's end: what the load patches), `+0x24` the scale, `+0x28` an offset, `+0x30` the bounding
sphere, and at **`+0x48` the sequences' offsets** (relocated; `+0x0c` of them): Going Commando's sequence table, not a record
of RAC3's (on level 1, 107 of the 151 classes have their first sequence right after the table, 16-aligned; the hero's point
into the animations loaded elsewhere). A packet table entry (16 bytes) reads as Going Commando's: `+0` the VIF list's offset,
`+4` its quadwords, `+8` the vertex data's offset, `+0xc` its quadwords, `+0xf` the slots the skinning sends. **More packets
than the counts:** when `+0x10` points past the counted entries, the entries up to it are packets too (level 1's class 7938:
51 high, 28 low, 1 metal and 21 more), skinned and drawn as the others. The VIF list holds its own codes (Going Commando's): the
UVs V2_16 masked to B + 0xc2.., the header and index list V4_8 signed to B + 0x12d.., the texture prims V4_32 (four qwords
each) after them (B the buffer base, the codes' FLG); the vertex data's layout is GC's (`src/mrp/moby_mrp.h` skin_decode).

**The hero's meshes and textures.** Class 0's packet table is set at run time to the **armor file**: the TOC's fifth global
header (TOC + 0x1eb0 on NTSC, base sector 715401), Going Commando's `ARMOR.WAD` by sectors: per armor a (mesh, textures) pair,
the mesh a 16-byte head (high / low / metal counts, the table's offset 0x10, the size) then the packets, the textures a count,
their offsets, PIF2 images (T8, 256 CT32 colours in CSM1's order, the mips). Level 1 draws armor 0 (its mesh at EE 0x1f28000).
35 armors on NTSC (pairs 0..69; 15 of them the same mesh), then 22 pairs of another layout (a full class header at their
start, table at +0x450). Three more moby classes are asset files of the TOC's **fourth** global header (`asset_lookup_by_id`
0x3a1630, ids 4000..5999), at its words 694 / 696 / 698 (base + 11649, + 11676, + 11700: a class header at their start), the
first loaded at EE 0x1f0c000 on level 1 (skinned and drawn on the reference run); the same header then lists 32 PIF2 images
(256 x 256) and sound (VAGp). **The 12 moby textures with no data are not the hero's:** their classes are 607, 608, 609, 1290,
2675, 3696, 4661, 7550, 7643, 7738 (and the one of texture 142), on every level checked the same 12 records with the same texel
offsets (packed one after another from 0x5000 to 0x1b800, mip 0 only), their palettes the level's; in EE RAM their classes'
TEX0 address VRAM blocks 0x1040 (class 607) and 0x1190 (class 1290). *Hypothesis:* a set loaded once into VRAM; its file not
found yet (not the armor file, not the fourth header's classes).

**Tfrags:** `core_data` + index +0x08: the block (+0 the table's offset 0x40, +4 the count, 802), then RC1's / Going
Commando's 0x40-byte entries: the bounding sphere, +0x10 the data's offset from the table (relocated), +0x14.. the
lists' halfwords, +0x20.. the sizes, +0x28 the texture count, +0x3a the entry's index (the load rewrites it). The program
is RC1's (docs/mrp.md), and rac1's `decode_tfrag_block` applies as it is (§ The world asset: every image the game sends
is one it derives).

## The world asset

`rac3-worldexport <iso> <out_dir> [level ...] [--dump]` (`src/setup/world_export_tool.cpp`, `world_trace.cpp`; run by
the setup after the code generation, into `assets/generated/mrp/world/level<n>/world.mrpw`, never committed) writes
each level's world as **rac1-native-game's world asset, byte for byte** (`engine/src/rac/formats/world_asset.h`: rac1's reader reads
RAC3's files), rac1's exporter's method (milestone M3b):

- **Shrub classes:** the header (0x40 bytes), the texture remap, per packet its VIF list (the class's bytes the chain
  REFs) and what it unpacks (the header, the texture prims' A+D, arrays A and B), and its **kick program**: the ported
  shrub A program (the generated `vu1_shrub_a_fast`, RAC3's: one instruction more than RC1's, `src/mrp/world_mrp.h`)
  run from the pass's set-up (micro 0x000; its A+D tag and biases are RC1's, RAC3's static copies of them in the core
  and level 1's code) through the set-up start 0x011 and a draw 0x063 of one instance, on inputs that name their source
  (`engine/src/rac/ps2/world_kick.cpp` `shrub_trace`, the same trace the batch MRP makes at run time): per kicked vertex which
  packet vertex its position, Q and UV come from and which lit colour its RGBA is. The normals (+0x2c) are not in it
  (rac1's format has no place for them; the instance's lit colours come from the frame).
- **Tfrags:** the 0x40-byte entry, its data, per LOD the chain's REFs (far: lod 2's list; mid: the shared list to lod 1's
  end; near: the shared list's common part, then lod 0's) and the colours' UNPACK; the images are derived where they are
  used (`engine/src/rac/ps2/world_images.h`: the lists run on a VU1 memory, as rac1's `mrp_world_assets`).
- **Tie classes** (M3c), in a record of RAC3's own (the file's version 2; rac1's dinky / fat vertices and colour index lists
  are RC1's tie program's): the header (0x80 bytes), the remap, the class's texture prims (the ad-gif table as stored), per
  packet its entry, its data (head to the vertices' end), its textures' prims, and its **draws**: the packet's chain (above;
  `engine/src/rac/ps2/world_images.h` `tie_vif`, derived, not in the file) run on a VU1 state the pass's set-up left (its constants from
  the level's code, MSCALF 0x016 on the generated tie A), then MSCAL 0x006 and each set-up start on the generated tie A, and the
  instance draws 0x000 and 0x002 traced on it (`src/mrp/tie_trace.h`, **the same code** the batch MRP traces its templates with
  at run time): the list as the set-up start converted it (from vi2, the qwords the kicks depend on), what of it the kicks read,
  the skeleton (the tags and A+D the start kicks from the output buffer), the culling table (VU1 30..), the key's registers, and
  the kick program (per kicked vertex its list sources for the position, Q, STQ's Q and UV, its colour, which morph, and for
  0x002 its culling test). One record per packet when 0x008 / 0x00a and 0x000 / 0x002 trace the same but for the start and
  the culling (everywhere). The pipelined loop reads two qwords past the vertices (its last DIV: the Q the draw leaves): there
  VU1 memory has the packets drawn before's (`TieDraw::chain`).
- **Mobys** (M3d): `moby/level<n>/<class>.mrpm`, § The mobys.

51 levels: 688 shrub classes, 4,699 packets (all traced), 2,743 tie classes, 43,187 packets (43,290 draw records, 43,156
traced: 134 of levels 3 and 6 whose last DIV is of no list qword, as the batch MRP's trace would find them), 27,582 tfrags;
273 MB (the ties 204), 12 s. Level 1: 22 shrub classes, 91 packets (3,698 kicked vertices), 78 tie classes, 1,432 packets
(all traced), 802 tfrags (2,406 images); 8.8 MB.

**The check** (`RAC3_MRP_ASSET_CHECK=1`, or `=<dir>`; `src/mrp/mrp_asset_check.h`): at each shrub A set-up start whose
packet the batch MRP traces (`shrub_mrp.cpp`, once per packet content and start) and at each shrub B set-up start (once
per content, traced on shrub A as the world check does), the packet's VU1 image as the chain left it against the exported
packet's (every qword its VIF list writes) and the run-time trace's kick program against the exported one (ops, GIF tags,
kicked vertices); at **every** tfrag A draw start and tfrag B's 0x002, the image from the buffer base against the
exported image of the start's LOD (every qword the lists write). The texture prims' A+D are compared by their register,
their data counted apart: the level load and the frame rewrite TEX0 (0x06), CLAMP (0x08), TEX1 (0x14) and MIPTBP1 (0x34)
(the GS addresses), every prim's four. **Ties:** at each tie A draw whose template the batch MRP traces (`tie_mrp.cpp`, once per
content; and each template it makes of another whose list or A+D words alone differ, with the draw's words), the run-time
trace against the exported draws of the level, field by field: the key's registers, the list (each qword whose x y z the
kicks read; past the chain's two qwords, read only by the last DIV, counted apart), the skeleton, the culling table's words the
loop reads, every op and kicked vertex, the colours and the Q left; list x y z and A+D data the game writes anew each frame
(scrolled UVs, morph targets, TEX0 / MIPTBP1) counted apart. The level's asset is read when the LEVEL header's level
(0x1685e8) changes.

| Run | Shrub packets traced | Tfrag draws | Differ | The export lacks |
|---|---|---|---|---|
| the reference run (docs/status.md, 3450 frames) | 110 (54 distinct of level 1's 91; 14 shrub B set-ups), 10,558 qwords | 78,350 (2,253 tfrag B; 395 distinct entry LODs), 13.0 million qwords | 0 | 0 |
| the teleport tour (`scratch/fix/tour.sh`, 21,000 frames, level 1) | 236 (80 distinct; 77 shrub B set-ups), 22,034 qwords | 667,744 (84,477 tfrag B; 1,364 distinct entry LODs), 112.5 million qwords | 0 | 0 |

| Run | Tie templates traced at run time | Distinct draws | Qwords, kicked vertices compared | Differ | The export lacks | Apart: list words anew, A+D data, past the chain |
|---|---|---|---|---|---|---|
| the reference run | 716 (96 made of another) | 535 of level 1's 2,864 (1,432 records x two starts) | 88,465; 39,602 | 0 | 0 | 0; 4,201 (TEX0 1,062, CLAMP 1,015, TEX1 1,062, MIPTBP1 1,062); 1,305 |
| the teleport tour | 7,522 (1,730 made of another) | 1,365 | 1.00 million; 428,516 | 0 | 0 | 0; 44,435; 21,431 |

What the tie check found: two packets of a class can be the same but for their positions and UVs (the same list layout,
skeleton and kicks): the batch MRP then makes one template of the other (`words_change`), and the check takes the exported
draw with the fewest words the game would have written anew (none, on both runs: no tie of level 1's routes scrolls its UVs or
morphs between frames there; its 1,730 templates made of another are such siblings and textures placed anew).

Every packet and image the game sent is an exported one: none the export lacks (the runs stay on level 1; the other
levels' assets are decoded and traced the same way, their check to come with a route through them).

One thing the check found: tfrag A's start 0x014 (the raw records with the guard band, as 0x006 / 0x00c) is sent with
the **near** image, not the far one `tfrag_lod_of` gave it (5,751 draws of 9 entries on the reference run): fixed (the
program draws whatever image it finds; which image goes with which start is the tfrag pass's choice).

## The mobys

`rac3-mobyexport <iso> <out_dir> [level ...] [--dump]` (`src/setup/moby_export.cpp`; run by the setup after the code
generation, into `assets/generated/mrp/moby/`, never committed) writes each level's moby classes as **rac1-native-game's moby
asset** (`<class>.mrpm`, `src/formats/moby_mrp.h`), its version 2 (milestone M3d): rac1's class and packet records where
RAC3's data fits them, the kick program in the batch MRP's terms and the skinning's tail where it does not. The level's moby
textures beside them are `rac3-levelcore`'s (`textures.mrpt`, § Textures). With no level given it also writes the hero's
armors (`moby/armor/<k>.mrpm` and `<k>.mrpt`: the mesh, the PIF2 textures as MRPT) and the fourth global header's classes
(`moby/toc3/<word>.mrpm`). Per packet:

- the entry, the VIF list and the vertex data as stored; the VIF list's UNPACKs decoded (the UVs, the header and index list,
  the texture prims with their stored A+D); its VU1 image derived where it is used (`src/mrp/moby_assets.h`: the VIF list run at
  a buffer base 0 with the pass's STCYCL 4 / 4, STMASK 0x20202020, STCOL 0x1000, as the moby pass's chain sets them);
- the skinning's records, by the decoder the game's skinning replacement uses (`src/mrp/moby_mrp.h` skin_decode, moved to
  `moby_skin_ref.cpp` unchanged): the matrix transfers, per unique vertex its kind, matrices, weights, joint, bind position,
  normal angles and cache index, the duplicates, the tail;
- the kick program of the draw start 0x00e, traced on the generated moby program by **the code the batch MRP traces its
  templates with** (`src/mrp/moby_trace.h`, moved out of `moby_draw_mrp.cpp` unchanged), on a VU1 state set up as the pass
  does (MSCAL 0x000, the GIF tags at buffer qwords 0x123 / 0x124 from the projection block's, the image): per kicked vertex the
  slot of its position (and its sums' order), Q, colour, UV, STQ's Q or two, ADC; the tags and A+D kicked; the words the program
  read (their qwords and lanes; the words derived from the image and the tags at load, the exporter checking they are the trace's).

51 levels: 7,031 classes with a packet table, 77,782 packets (49,383 high, 11,197 low, 2,882 metal, 14,320 past the metal
ones), all traced, 74,900 skinnings decoded (the metal packets' vertex data is of another layout); 35 armors (2,011 packets with
the toc3 classes', 59 textures), 3 classes of the fourth header; 552 MB, 45 s. Level 1: 145 classes, 1,656 packets (907 high,
222 low, 67 metal, 460 more). 238 class records with data have no packet table: classes 0, 1, 2, 71, 4677 and 4679 on 34
levels, 5952 and 5953 on 17 (their meshes from elsewhere: the armors for class 0; 4677 and 4679 are ids of the fourth header's
range, *hypothesis:* its three classes are theirs).

**The check** (`RAC3_MRP_ASSET_CHECK`): at each moby draw start whose template the batch MRP traces (`moby_draw_mrp.cpp`), the
run-time trace against the exported packets of the level, the armors and the fourth header's classes (found by the words read
but the texture prims' A+D data): every word read (the prims' A+D data, which the load and the frame write, counted apart by
the A+D qword's register byte; from the prims' qword the header's y names), every op and kicked vertex, the kicks and the Q
left; at each skinning part the replacement decodes (`moby_skin_mrp.cpp`, once per distinct vertex data), the exported packet of
the same vertex data and its records.

| Run | Moby templates traced | Found (distinct; armors, toc3) | Words, kicked vertices compared | Differ | Lacking | Skinning parts: found / differ / lacking |
|---|---|---|---|---|---|---|
| the reference run | 258 | 258 (256; 73, 22) | 103,078; 30,427 | 0 | 0 | 212 / 0 / 0 (15,937 vertices) |
| the teleport tour | 2,004 | 1,813 (685; 73, 22) | 676,525; 181,817 | 0 | 191 | 606 / 0 / 96 (45,148 vertices) |

The texture prims' A+D data (the load's and the frame's) are counted apart: 656 words on the reference run, 17,576 on the
tour. On the tour 447 of the draws found are of packets past the metal ones (class 7938's: the reason they are exported). What
the export lacks on the tour: 96 parts whose vertex data is at EE 0x7xxxxx..0x8xxxxx (67; the first ones skinned after the
level's end trigger, their bytes not found raw on the disc: data decompressed at run time), 0x1xxxxx (15) and
0x15xxxxx..0x16xxxxx (14), and 191 draws; not identified yet (*hypothesis:* the end scene's classes).

## Open

- Index 0x6c..0x84 and the new 0x90..0xbc.
- The 12 moby textures with no data (not the hero's: a global set in VRAM from 0x1040, its file not found), and the 76 moby
  records with no data; the hero's classes 1 and 2 (no packet table: whether the fourth header's three classes are theirs); the armor file's 22 pairs of another
  layout; what of the moby asset the metal packets are (none drawn by the moby program on level 1's routes) and set 8's draws
  (none on level 1's routes: the strips 16 mobys' code builds each frame, no class data).
- The tie packet head's last word (0xfffffff7 / 0xfffffff2: -9 / -14 by the texture count); the entry's +5 and +0xa..+0xd;
  the moby header's +0x48 record.
- The streaming slots' decodes that are no texture (§ The check).
- The sky (index +0x10) and the HUD banks: not decoded yet.
