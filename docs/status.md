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
    frame): the splash text and the two opening movies (decoded by the host's stand-in for the movie player,
    `src/game/lib/libmovie.h`, with FFmpeg; START skips them, as the game's own test), then the main menu (its 2D;
    the 3D behind it is not drawn yet), driven by the pad. No sound yet.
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
RAC3_PAD_SCRIPT="900:start,906:-,1100:down,1106:-" RAC3_HEADLESS=1 RAC3_FRAMES=1200 RAC3_SHOTS=300,1199 ./build/rac3-native
```

It must not crash; frame 300 is the splash text, 1199 the main menu with NEW GAME selected (START skipped the opening
movie at frame 900, down moved the selection). The oracle: `build/tests/ovl_oracle` (all batches) must print `PASS`.
