# Languages: the variable, its values, the text banks

Companion docs: [`boot_sequence.md`](boot_sequence.md), [`level_load.md`](level_load.md),
[`main_loop.md`](main_loop.md). NTSC-U code (Ghidra program `rac3_ntsc_main.elf`; level 1:
`rac3_lvl01.elf`); PAL code: Ghidra program `rac3_pal_main.elf` (`assets/dumps/rac3_pal_main.elf`,
built from the PAL stub's records by `scratch/tools/rac3_mkelf.py`; same `gp` 0x1dc8b0, same core
addresses for 0x143a07 and 0x143950). Disc census: `scratch/tools/rac3_langscan.py`, output
`scratch/levels/langscan.txt`.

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
through `BOPT`. All five text banks are on the NTSC disc.

### The PAL build (SCES-52456)

Same variable, same readers (PAL xrefs: `parse_bopt` 0x13b300 byte-identical, `boot_init`
0x3983c8, the menu 0x3b65b8, `text_bank_load` 0x3b6638, `language_name_text_id` 0x3b6860,
`asset_lookup_by_id` 0x3a1770 byte-identical, 0x38a8f8, 0x3a7a18, 0x3a8c70, `boot_main` 0x3813e0).
The two differences:

1. **`boot_init`'s console mapping** (0x3986b4..0x398728): `switch (osd_get_language() - 1)`
   through the jump table 0x31c120 (5 entries): **OSD 1 English → 0, 2 French → 2, 3 Spanish → 4,
   4 German → 3, 5 Italian → 5**, anything else (Japanese, Dutch, Portuguese) → 0. The same
   `0x1d551d` guard (boot options win). NTSC (0x3985c8..0x398610) maps only French → 2 and
   Spanish → 4.
2. **The menu**, 0x3b65b8 (PAL; NTSC `language_cycle_ntsc` 0x3b64d8): `if (lang == 0) lang = 1;
   lang = (lang + 1) % 6; text_bank_load()`, i.e. **0 → 2 → 3 → 4 → 5 → 0**. NTSC: 0 → 2 → 4 → 0.

Neither build ever stores 1 except through `BOPT` (on PAL the menu's 1 is overwritten at once).
The values mean the same on both: 0 English, 2 French, 3 German, 4 Spanish, 5 Italian. PAL's
subtitle draw 0x38a8f8 (NTSC 0x38a8a0, §4.3) scales the subtitle frame numbers by
`(t·5 + 2) / 6` (60 Hz frames to 50 Hz); NTSC uses them as they are.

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
| 0x8 + 16·k | `u32` an index the PAL build renumbers (*hypothesis*: the help messages'); `+0xc` `s16` an alternate id (0x382430 / level 0x4181e0 return it when `*(*(0x1d52fc) + 0x550)` is set); `+0xe` `s16` a speaker icon (0x49eb98; 0xffff none) |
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

A zero entry returns nothing. (The 4000..4999 table is global header 3 + 0x80 + (id − 4000)·0x14c,
the same 0x14c-byte record as the SCENE header's; the >= 7000 table is global header 5 + 0x400 +
lang'·0x640 + (id − 7000)·4: 400 ids per language, five languages, ending exactly at the header's
size 0x2340.) **Voice lines** in the level's AUDIO header and in global header 5 are found by adding
`lang'` to the id's index.

### 4.1 The cutscene record (SCENE header entries, global header 3 entries)

What the disc holds (checked on every level of both discs, `rac3_langscan.py`): the record's
first 0x40 bytes are eight `{a, b}` pairs, but only five are language slots:

| pair (= `lang`) | content |
|---|---|
| 0, 2, 3, 4, 5 | two `VAGp` streams (44.1 kHz), the same length in all five slots |
| 1 | `{sector, count}` of the cutscene's **subtitle table** (read by 0x429618 at record + 8 / + 0xc; global cutscenes by 0x4abe98 at 0x161f48) |
| 6, 7 | overlap the record's next fields (`WAD` files of the scene) |

The two streams of a slot are a stereo pair: decoded (`scratch/tools/vag_corr.py`, level 1 entry 0),
the two streams of each slot correlate at 0.95..0.97, streams of different slots at −0.18..0.14.
So a cutscene carries five stereo soundtracks, selected by `lang`; with `lang` 1 the lookup would
return the subtitle table as audio (and on neither build is 1 stored, above). The language of each
slot follows from the code: the game plays slot `lang` with text bank `lang`, and the banks were
identified (§1, §5). The `WAD`s after the slots are not language data: on PAL they are smaller and
their first word is 0x212 against NTSC's 0x27e (ratio 1.2 = 60/50; *hypothesis* animation frames
resampled for 50 Hz).

### 4.2 Movies (global header 0)

Global header 0 (TOC +0x0) holds 100 records of 16 bytes at +8: `{subtitle sector, ?, movie sector,
movie bytes}` (0x4ac588 reads the movie at record + 8 / + 0xc and 0x10 sectors of subtitles at
record + 0; 0x4b4af0 passes the movie and `lang`, or 0 when 0x1ea840, to 0x4b4bb8). 36 are used on
both discs (34 with subtitles). Each movie is a PSS with **one** audio stream (private stream 1, sub-id 0xa1, `SShd`:
16-bit PCM, 48 kHz, stereo, 0x20-byte interleave). The movie id does not depend on the language:
the movies have one soundtrack on both builds, and the language reaches the movie player only as a
parameter (*hypothesis*: for the subtitles).

### 4.3 Subtitles

One table per cutscene or movie holds all languages: records of 9 `s16` `{start frame, end frame,
7 string offsets}` up to the table's word 2 (the subtitle draws 0x38a8a0 boot / 0x402d50 level,
drawn when 0x143956 is set or the string starts with `*`). The column is picked from `lang`:
0, 1 → 0; 2 → 1; 3 → 2; 4 → 4; 5 → 3. On the NTSC disc **every** subtitle table (107 level
cutscenes, 34 movies) fills columns 0..4; columns 5, 6 are empty except in one cutscene and one
movie.

### 4.4 Other language-dependent code in a level

`0x4cda40` (the bolt counter's text) picks the thousands separator `.` (0x1db780) for `lang` 3 or 5
and `'` (0x1db778) otherwise; 0x47bcc0, 0x4800c8, 0x4beed8 act when `lang > 1`
(0x4beed8 once more for `lang == 3`) by calling 0x513548 with factors 0.7..0.8 (*hypothesis* a
text scale); 0x4b7948 stores `lang − 1`; 0x45cf30 picks one of six strings by `lang % 6`. All of this is in the NTSC build's own level code.

Other readers of the language: 0x38a8a0 maps it to an index for a table at `*(0x2257cc)`
(0, 1 → 0; 2 → 1; 3 → 2; 4 → 4; 5 → 3; listing 0x38a8e4..0x38a928),
0x3a78a0 passes it to 0x3afaa8, 0x3a8b28 builds `(x << 4) | 8 | lang` (lang forced to 0 when
0x227480 != 0). Not identified yet.

## 5. The level's text and the global text

- **The level's text**: the gameplay file (a `WAD`; level_load.md §4, state 1) decompressed starts
  with offsets; its words 4..11 are **eight text banks**, chosen by the level setup 0x4252f0 as
  `bank = file + file[4 + lang]` (stored in 0x1dfd40, which the level's `text_find` 0x418130
  reads). The file is decompressed by 0x433ea0(*(0x1d4b54), *(0x1ea9cc)) just before
  (*hypothesis* from the call's arguments). Bank format: `{u32 count, u32 strings size, u32
  table size, 0}`, then the table (not decoded further).
- **Global header 7** (TOC +0x4950): `+0x1838 + lang·8` = `{sector, count}` of a text bank per
  value 0..7: every level's text (the level bank's ids and 630 more). The help log (pause > Help > Help Log; a GUI screen
  0x49e9e0 registers, its update 0x49ea68) reads it with 0x49f628, saves the level's table (0x1d96fc, 0x1d9700), sets 0x1dfd40 /
  0x2e5f9c to it and relocates it; its exit 0x49eb00 puts the level's back (settings.md "Corrected Texts").
- **Global header 2** (TOC +0x690): `+0x5c0 + lang·8` = the credits per value (0x3fc8c0 reads it
  with `lang`; value 1 has none).

Their languages, checked by counting common words in each slot on both discs (e.g. English
`the`, German `der`/`und`, French `le`/`de`, Spanish `el`/`de`, Italian `il`/`che`): slots
**0 and 1 English, 2 French, 3 German, 4 Spanish, 5 Italian**; slots 6 and 7 are two-byte coded
(no Latin words; *hypothesis* two Asian languages). The same on both discs, in every level.

## 6. Which languages the NTSC disc carries (census of both discs)

`rac3_langscan.py` reads every table above where the code indexes it by `lang` or `lang'`, for all
51 levels and the global headers, and compares the NTSC disc with the PAL one by content (SHA-1 of
the data each entry points at).

| data | NTSC disc | compared with PAL |
|---|---|---|
| front-end text banks (§2) | 5 banks: en, fr, de, es, it | (read in the first session) |
| level text, 8 banks per level (§5) | all 8 slots in all 51 levels; de and it complete | PAL has 12 more entries per bank (e.g. 3879 vs 3891 in level 1) and corrections |
| global text, header 7 (§5) | all 8 slots | PAL 0..5 sectors longer per slot (its extra entries) |
| credits, header 2 (§5) | en, fr, de, es, it (+ slots 6, 7) | different (each build credits its own) |
| **cutscene audio**, SCENE records (§4.1) | 99 records with a stereo pair in **each** of the slots 0, 2, 3, 4, 5 | **byte-identical** for slots 0, 2, 3, 4 in all 99; slot 5 (it) in 98, one differs (level 3 record 0, same length) |
| global cutscenes, header 3 ids 4000, 4001 | slots 0, 2..5 | byte-identical |
| level voice lines and music, AUDIO headers (levels 1..36) | 3050 streams | **all byte-identical** to PAL's, same indices |
| global voice lines, header 5 ids >= 7000 | lang' 0: 259, lang' 1..4 (fr, de, es, it): 233..234 each | every NTSC stream exists on PAL (258 of 259 for en); the id → slot assignment differs between the builds (renumbered); PAL has one more stream for fr, es, it |
| subtitles (§4.3) | 5 columns in every table | 62 of 107 level tables identical, 45 differ by text only (translation fixes), no timing difference; 31 of 34 movie tables identical |
| movies (§4.2) | one soundtrack each | same lengths, different samples (see below) |
| AUDIO header of levels 39..55 | none (the level table's AUDIO sector is 0 for all 17) | present on PAL |

**Proven** (from the code and the disc data): the NTSC disc has, for German (3) and Italian (5),
everything the game indexes by the language: front-end, level and global text, credits, the
cutscene soundtracks, the level and global voice lines, and the subtitle columns. The NTSC code
handles `lang` 3 and 5 on every one of these paths (the lookups are generic, and the level code
even special-cases 3 and 5, §4.4); only the console mapping and the menu cycle exclude them (§1).
The cutscene audio and the level voice lines are byte for byte the PAL disc's.

**Hypotheses / not checked:**

- That the game *plays* correctly in German or Italian from the NTSC disc: run in the port (M17, settings.md "Language"): the
  front end's menus, level 1's subtitles and NEW GAME's movie (track 3 in German) in both, the font's umlauts, ß and accents
  drawn; the Options screen's button bar is too narrow for UMSCHALTEN (the NTSC layout). The save's language not checked.
- The movies: both builds have one soundtrack per movie, the samples differ (correlation of the
  left channels 0.05..0.29, `scratch/tools/pss_corr.py`) while the 20 ms loudness envelopes match
  at 0.67..0.71 for movies with speech and 0.99 for movie 29. So the PAL movies are another encode
  or another mix; whether their speech is another language is not known (it takes a listen).
- Slots 6 and 7 of the text banks (two-byte coded) are not identified.

So **German and Italian can be offered from the NTSC disc alone**, as far as the data goes; the PAL
disc as a data disc (decision 14) would add only its corrections (the extra text entries, the fixed
subtitles, one re-recorded Italian track) and its own movies, and its id-renumbered global voice
lines could not be used by id without a map.

## 7. Open

- The callers of `asset_lookup_by_id` (which ids are dialogue, which music/cutscenes).
- The 0x80-escapes in strings, the 8 unread bytes of a text entry, the level bank's table format.
- The movie player's use of `lang` (0x4b4bb8, 0x4cebf0).
- A test: `BOPT` with language 3 / 5 on the NTSC build (in the port's oracle or an emulator run by
  the user), to see the fonts and layouts.
