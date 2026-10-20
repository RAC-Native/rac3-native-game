# Languages: the variable, its values, the text banks

Companion docs: [`boot_sequence.md`](boot_sequence.md), [`level_load.md`](level_load.md).
NTSC-U code (Ghidra program `rac3_ntsc_main.elf`); the PAL code has not been read yet.

## 1. The variable: `0x143a07` (u8)

All its accesses (Ghidra xrefs): written by `parse_bopt` 0x13b300, `boot_init` 0x3985f8..0x398610 (the code at 0x3985c8),
`language_cycle_ntsc` 0x3b64fc..0x3b6518; read by `boot_main` 0x381410, `text_bank_load` 0x3b6580,
`language_name_text_id` 0x3b678c, `asset_lookup_by_id` 0x3a1630 (8 reads), 0x38a8a0, 0x3a78a0,
0x3a8b28, 0x13b0c8. Its initial value in the image is 0.

**Values** (from what each value selects):

| value | text bank (§3) | language-name text id (`language_name_text_id` 0x3b6788) | set on NTSC by |
|---|---|---|---|
| 0 | bank 0, English | 0x150 | console language Japanese, English or any other but French/Spanish; menu |
| 1 | bank 0 (same as 0) | 0x150 (default case) | only `BOPT` |
| 2 | bank 1, French | 0x151 | console French; menu |
| 3 | bank 2, German | 0x153 | only `BOPT` |
| 4 | bank 3, Spanish | 0x152 | console Spanish; menu |
| 5 | bank 4, Italian | 0x154 | only `BOPT` |
| 6, 7 | none (`text_bank_load` decompresses from 0) | 0x150 | only `BOPT` (3 bits) |

The language of each bank was checked by decompressing it and reading its own entries for ids
0x150..0x154 (the five language names, written in that bank's language). *Hypothesis:* value 1 is
UK English on PAL (it shares bank 0 here, but differs from 0 in `asset_lookup_by_id`'s per-language
tables, §4).

### How it is set

1. **Boot options.** `parse_bopt` 0x13b208 (from `main`, for an argument `BOPT=<hex>`) sets it from
   bits 25..27 of the option word. With any recognised argument (`0x1d551d != 0`) step 2 is skipped.
2. **The console's language** (`boot_init` 0x3982e0, end): `osd_get_language` 0x13a880 returns
   `GetOsdConfigParam` bits 16..20, or bit 4 when the config's version field (bits 13..15) is 0;
   if 0x13a840 reports a `'T'` machine (*(0x14183c), filled by 0x13a7d0; *hypothesis* a development
   unit) it returns *(0x141834) instead. Then:

   ```c
   // boot_init 0x3985c8..0x398610
   if (l == 2) lang = 2; else if (l < 3) lang = 0; else if (l == 3) lang = 4; else lang = 0;
   ```

   With the PS2 OSD's language codes (0 Japanese, 1 English, 2 French, 3 Spanish, 4 German,
   5 Italian, 6 Dutch, 7 Portuguese; an external fact, not from this code): **French → 2, Spanish →
   4, everything else → 0.**
3. **The options menu.** `language_cycle_ntsc` 0x3b64d8 (no direct caller; its address is stored
   at 0x37f8f8 in the boot module's data, *hypothesis* a menu item's handler) steps **0 → 2 → 4 → 0**
   and calls `text_bank_load` 0x3b6560. A value outside {0, 2, 4} is left unchanged.

So the NTSC game offers English, French and Spanish; German, Italian and value 1 are reachable only
through `BOPT`. All five text banks are on the NTSC disc. The PAL mapping (step 2) is the obvious
next comparison.

The same bits are read back by 0x13b0c8 (which rebuilds the option word, `(lang & 7) << 0x19`).
0x143958 (bit 2 of the option word) and 0x1439fd (bit 0; from the console's screen type when there
are no options: `osd_get_screen_type` 0x13a8e8 = config bits 1..2, 1 → `0x1439fd = 1`, 0 or 2 → 0)
are other boot options, not languages.

## 2. Where the text comes from

The front end's data file (global header 1 at TOC +0x648, pair +0x40/+0x44; read by `boot_main` to
`*(0x227618) + 0x400000`, see [`memory_map.md`](memory_map.md) §5) starts with a table of
`{u32 offset, u32 size}` pairs. Pairs 0..4 are the five text banks, each a `WAD` file.

`text_bank_load` 0x3b6560 (and the same inline code in `boot_main` 0x381280):

```c
// pair index by language: 0,1 -> 0; 2 -> 1; 3 -> 2; 4 -> 3; 5 -> 4; else source 0
wad_decompress(file + pair[i].offset, *(0x227618));
0x1d9a20 = *(0x227618);                 // the bank
0x31cd2c = bank[0] >> 4;                // entry count = table size / 16
for (k = 0; k < count; k++) entry[k].ptr += bank;   // offsets -> pointers
```

then refreshes a few on-screen labels (0x3e7ee8 with text ids 0x107, 0xff, 0xcd5).

## 3. The text bank format

| offset | field |
|---|---|
| 0x0 + 16·k | `u32` string offset from the bank's start (a pointer once loaded) |
| 0x4 + 16·k | `u32` text id |
| 0x8 + 16·k | 8 bytes not read by the functions below |
| after the table | the strings, NUL-terminated (the first entry's offset is the table's size) |

`text_find` 0x382380(id): linear search of the ids, -1 if absent. `text_get` 0x3823f0(id): the
string, or the empty string at 0x1d5788. Strings contain `0x80 xx` pairs where the language needs
accented letters (*hypothesis*: a font escape; not decoded).

This is the front end's text. Whether a level overlay reloads or keeps the bank is not checked.

## 4. Dialogue and per-language assets: `asset_lookup_by_id` 0x3a1630

`asset_lookup_by_id(id, &a, &b)` returns disc sectors (base sector of a header + a relative sector)
for an asset id. Let `lang' = lang ? lang - 1 : 0` (so 0 and 1 are the same, 2..5 become 1..4):

| id range | table (entry address) | base sector | language |
|---|---|---|---|
| < 1000 | SCENE header: `0x169e60 + id·0x14c + lang·8` (a, and b from +4) | `*(0x169e5c)` | `lang` (0..7) |
| 1000..1999 | `0x162e90 + (id - 1000 + lang')·4` | `*(0x162e8c)` (global header 5) | `lang'` |
| 2000..2999 | `0x168648 + (id - 2000 + lang')·8` | `*(0x168644)` (AUDIO header) | `lang'` |
| 3000..3999 | `0x168648 + (id - 3000)·8` | AUDIO header | none |
| 4000..4999 | `0x1dbc0 + id·0x14c + lang·8` (a, b) | `*(0x161ec4)` (global header 3) | `lang` |
| 5000..5999 | `0x162ab8 + (id - 5000)·8` | global header 3 | none |
| 6000..6999 | AUDIO header, `(id - 6000 + lang')·8` | AUDIO header | `lang'` |
| >= 7000 | `0x15c528 + lang'·0x640 + id·4` | `*(0x162e8c)` (global header 5) | `lang'` |

A zero entry returns nothing. So: the **level's cutscenes (SCENE header, ids < 1000)** keep one
pair of sectors per language slot, indexed by the language itself; **voice lines** in the level's
AUDIO header and in global header 5 are found by adding `lang'` to the id's index. On the NTSC disc
the SCENE headers checked (level 1) hold distinct sectors for every language slot, i.e. the
per-language cutscene audio appears to be on the NTSC disc too (*to be confirmed*: only level 1's
first entries were looked at, and what the sectors hold was not checked).

Other readers of the language: 0x38a8a0 maps it to an index for a table at `*(0x2257cc)`
(0, 1 → 0; 2 → 1; 3 → 2; 4 → 4; 5 → 3; listing 0x38a8e4..0x38a928),
0x3a78a0 passes it to 0x3afaa8, 0x3a8b28 builds `(x << 4) | 8 | lang` (lang forced to 0 when
0x227480 != 0). Not identified yet.

## 5. Open

- The PAL code: its `boot_init` mapping, its menu cycle, its `BOPT` handling.
- The callers of `asset_lookup_by_id` (which ids are dialogue, which music/cutscenes).
- The 0x80-escapes in strings, the 8 unread bytes of a text entry.
