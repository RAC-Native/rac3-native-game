# Status

**Phases 0 to 2 under way.** The skeleton is in place, and the first code of the disc is ported and proved:
the boot ELF's loader, which unpacks the game.

- The hardware layer (`runtime/`: EE memory, the coroutine, the EE's float rounding, timer 1, the
  R5900 and VU interpreters, the GS replica for the 2D) is carried over from rac1-native-game and builds.
- The setup checks the disc (North American `SCUS-97353` or European `SCES-52456`), links it, extracts
  the boot ELF and builds the game. Other discs can be listed as data discs ([Decisions](decisions.md#14-several-discs-one-code-disc-other-discs-as-data)).
- `rac3-native` loads the boot ELF into EE memory and runs it on the game's coroutine:
  - the loader (`src/game/loader/`), proved by [oracle](oracle.md) batch 1;
  - the crt0, `_InitSys` and `main` (`src/game/core/`, the unit `core_init` generated), batches 3 and 4;
  - the front end's start `boot_init` 0x3982e0 and its ~300 callees (the unit `front_init`, generated from the game's
    code by `tools/codegen`): proved by batch 4 against the original over the whole of EE memory. It reads SYSTEM.CNF
    and the TOC, sends the IOP its modules, starts the CD, the pad, the memory card, the sound driver, the stash.
  - the front end's loop `boot_main` 0x381280 (the unit `front_main`, generated; not proved yet: it needs a batch per
    frame): the splash text, the opening movies (the host's stand-in for the movie player, `src/game/lib/libmovie.h`,
    FFmpeg; START skips them, as the game's own test), the main menu, NEW GAME with its save prompts, the new game's
    cinematics, the level's read;
  - level 1's code (the unit `level1`, generated from the level's own image, `tools/codegen/level_image.py`): loaded
    by `load_overlay` 0x13aff8, its functions apart from the boot module's in the dispatcher (overlay 1). It loads and
    runs its frame loop; its 3D reaches the GS replica through the VU1 programs ported (decision 5,
    `src/game/vu/vu_programs.h`: the level, Ratchet and the fight drawn whole; the reference for the MRP, decision 4,
    which is to draw it). Every function the level's code reaches by address (its modes' enter / leave functions, the
    GUI pages' callbacks, the mobys' update pointers: a pointer taken in its code or held in its data) is generated too,
    5483 functions. The pause menu (START, mode 3) and the map (SELECT) work, the pause menu over the frame stored when
    it opened (the GS's local -> host transfer, `runtime/gs/gs_store.h`, the host's render target written into the
    replica's memory). The HUD (health, experience, bolts), the quick select ring and the dialogue's subtitles show;
    the quick select's slots are empty (open).
  - the sound ([`docs/audio.md`](audio.md)): the IOP's 989snd driver on OpenGOAL's reimplementation (rac1-native-game's,
    with what RAC3's driver adds: its group volume, the duckers), the banks (the front end's, level 1's), the music and
    dialogue streams (stereo pairs), the movies' sound; heard through miniaudio, or written to a WAV file
    (`RAC3_AUDIO_WAV`). The front end plays no music: its code asks for none ([Audio](audio.md#open)).
  - the VU1 programs of the 3D (tfrag, tie, shrub, mobys, particles) are generated from the core's MPG data
    (`tools/codegen/gen_world_vu.py`, rac1-native-game's vu2cpp): tfrag A and B and shrub B are Ratchet & Clank 1's,
    word for word; shrub A and the mobys' differ by a few instructions; the ties' are RAC3's own. `RAC3_VU_SELFCHECK=1`
    runs every start on the VU interpreter as well: about a million starts of level 1, none different. The VU0 sets
    (the mobys' skinning, Ratchet & Clank 1's word for word, and the three beside it) are generated too: EE memory at
    frame 2500 is the same, byte for byte, with them and with the VU0 interpreter (`RAC3_VU0_INTERP=1`).
  - a gameplay frame of level 1 takes about 150 ms (`RAC3_FRAME_PROF=1`): the VU1 programs and the GS replica about
    40 %, the mobys' skinning (0x3f6ff0, its VU0 program and the COP2 macro operations) about 25 %, the GL driver
    about 18 % (`RAC3_SAMPLE_PROF=<file>` with `RAC3_SAMPLE_FROM=<frame>`: a sampling profiler, `src/_devtools/`).
- The hardware the game reaches is host code: the kernel's calls (`runtime/kernel/ee_kernel.cpp`), the SIF and the
  IOP's modules ([`docs/reversing/iop.md`](reversing/iop.md), decision 15), the DMA channels, the GS's registers, the
  memory card (`src/game/lib/libmc.h`, a virtual card, in memory unless `RAC3_MEMCARD_DIR` names a folder), the pad
  (`src/game/lib/libpad.h`, [`docs/reversing/pad.md`](reversing/pad.md): the keyboard and the first gamepad through
  the bindings in `~/.config/rac3-native/controls.txt`, rac1-native-game's).
- The debug menu (`--debug-tools`, F1 / R3) has its Game and Engine tabs.
- Reverse engineering notes: [`docs/reversing/`](reversing/) (the loader, the memory map, the boot to the
  main loop, the level table, the languages).

## The plan

| Phase | What | Done when |
|---|---|---|
| 0 | The skeleton: hardware layer, setup, build, rules, the pre-commit hook | the baseline runs headless |
| 1 | Reverse engineering of the basics: the loader, the memory map, the boot to the main loop, the level table and how a level's code is loaded, the languages | the notes in `docs/reversing/` |
| 2 | The oracle: the R5900 interpreter on RAC3's memory, RAM dumps, the first batches (the loader's decompressor first) | a batch passes |
| 3 | Render first: the camera, the world's render dispatch, the MRP's assets for RAC3's formats | Veldin drawn from a free camera |
| 4 | The debug menu adapted; the hero, the mobys, the game's own start | Veldin playable |
| 5 | The other planets, one at a time | |

Out of scope for now: online play (DNAS / NetGUI). Single player first; local multiplayer, the
Qwark vidcomics and the rest come after.

## The reference run

```bash
RAC3_PAD_SCRIPT="900:start,906:-,1100:down,1106:-,1200:cross,1206:-,1300:triangle,1306:-,1500:cross,1506:-,1600:start,1606:-,1700:start,1706:-,1800:start,1806:-,1900:start,1906:-,2000:start,2006:-,2100:start,2106:-" RAC3_HEADLESS=1 RAC3_FRAMES=3000 RAC3_SHOTS=300,1199,2500 ./build/rac3-native
```

With `RAC3_AUDIO_WAV=<file>` it also writes the sound ([Audio](audio.md#checked) has what it should hold).
It must not crash; frame 300 is the splash text, 1199 the main menu with NEW GAME selected, 2500 level 1 (NEW GAME,
"No" to the save file, "Continue anyway", START through the cinematics). The oracle: `build/tests/ovl_oracle` (all batches) must print `PASS`.
