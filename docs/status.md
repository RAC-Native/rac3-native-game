# Status

**Phase 0: the skeleton.** Nothing of the game is ported yet.

- The hardware layer (`runtime/`: EE memory, the coroutine, the EE's float rounding, timer 1, the
  R5900 and VU interpreters, the GS replica for the 2D) is carried over from rac1-native-game and builds.
- The setup checks the disc (North American `SCUS-97353` or European `SCES-52456`), links it, extracts
  the boot ELF and builds the game. Other discs can be listed as data discs ([Decisions](decisions.md#14-several-discs-one-code-disc-other-discs-as-data)).
- `rac3-native` loads the boot ELF into EE memory, runs the game's entry on the game's coroutine, and
  shows a black screen: the entry is a `TODO_PORT`. This is the honest baseline
  ([Decisions](decisions.md), 3).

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

It must not crash; today it logs the `TODO_PORT` of the loader's entry and writes a black
`screenshot.ppm`.
