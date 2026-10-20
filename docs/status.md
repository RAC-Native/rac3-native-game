# Status

**Phases 0 to 2 under way.** The skeleton is in place, and the first code of the disc is ported and proved:
the boot ELF's loader, which unpacks the game.

- The hardware layer (`runtime/`: EE memory, the coroutine, the EE's float rounding, timer 1, the
  R5900 and VU interpreters, the GS replica for the 2D) is carried over from rac1-native-game and builds.
- The setup checks the disc (North American `SCUS-97353` or European `SCES-52456`), links it, extracts
  the boot ELF and builds the game. Other discs can be listed as data discs ([Decisions](decisions.md#14-several-discs-one-code-disc-other-discs-as-data)).
- `rac3-native` loads the boot ELF into EE memory and runs it on the game's coroutine. The loader is
  ported (`src/game/loader/`): its WAD decompressor and the copy of the game's sections to their
  addresses, proved by [oracle](oracle.md) batch 1 against the original code, and byte for byte the same
  image as an independent decoder. It then jumps to the game's own entry (0x13ada8, the crt0), which is a
  `TODO_PORT`: the screen stays black. This is the honest baseline ([Decisions](decisions.md), 3).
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
RAC3_HEADLESS=1 RAC3_FRAMES=120 ./build/rac3-native
```

It must not crash; today it logs the `TODO_PORT` of the game's entry (0x13ada8) and writes a black
`screenshot.ppm`. The oracle: `build/tests/ovl_oracle` (all batches) must print `PASS`.
