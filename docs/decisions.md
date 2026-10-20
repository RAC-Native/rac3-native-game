# Architectural decisions

This project is the sister of [rac1-native-game](https://github.com/RAC-Native/rac1-native-game), and
starts from its decisions: they were paid for there, and the reasons hold for Ratchet & Clank 3 as
well. Their full text, with the problems that led to each, is on
[rac1-native-game's Decisions page](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/decisions.md).
The numbers are the same, so that "ADR 0011" means the same decision in both projects. Decisions
taken here start at 14.

| # | Decision | Here |
|---|---|---|
| 1 | Non-matching decompilation: readable C++20, checked by behaviour, `// orig: 0xADDR` on every port | accepted |
| 2 | Port function by function, from the original: `runtime/` is the hardware only, `src/game/` is the port | accepted |
| 3 | No invented code; render first. Invented developer tools live in `src/_devtools/` only | accepted |
| 4 | No GS emulation for the 3D: the GS replica draws the 2D only | accepted |
| 5 | A VU interpreter for the microprograms not yet translated | accepted |
| 6 | An R5900 interpreter as the porting oracle (never as a runtime bridge) | accepted, **from the start** |
| 7 | Mobys drawn through their ported VU1 pass, kept as the reference path | accepted, when the mobys are reached |
| 8 | Every level runs on its own code, the ports relocatable (`OV` macros) | to be confirmed by the RE of RAC3's level code |
| 9 | A GPU moby renderer | not taken (replaced by 10 in rac1) |
| 10 | The Modern Rendering Pipeline: assets generated offline from the disc, per frame only what the ported code produces | accepted, adapted to RAC3's formats |
| 11 | The EE's float rounding on the game's thread; an FPU divide is `fpu_div` | accepted (`runtime/ee/ps2_fpu.h`) |
| 12 | The game's frame on a coroutine (`runtime/ee/ee_thread.cpp`) | accepted |
| 13 | The IOP's sound runs twice | proposed in rac1; decided here when the sound is reached |
| 14 | [Several discs: one code disc, other discs as data](#14-several-discs-one-code-disc-other-discs-as-data) | accepted (the hooks only) |

What the first months of rac1 taught, and why the order here is different:

- **The oracle comes first.** In rac1 the oracle arrived after four months of ports that could not
  be checked, and much of that work was redone. Here the R5900 interpreter and the oracle are in the
  repository before the first port of game code, and every port ships with its batch.
- **No stand-ins.** rac1 drew Ratchet through an exported model for weeks while his animation was
  studied. Here the game's own VU code runs on the interpreter as soon as it is reached (decision 5).
- **The generated code from the start.** rac1's machine-translated sources had to be taken out of
  the repository later; here the generators write into `assets/generated/` from the first day.

## 14. Several discs: one code disc, other discs as data

**Problem.** The two releases of Ratchet & Clank 3 differ more than rac1's. The European PAL disc
(`SCES-52456`) runs at 50 Hz and carries more languages; the North American disc (`SCUS-97353`) runs
at 60 Hz with fewer. A player who owns both would want the 60 Hz game with the languages of the PAL
disc. In rac1 the same idea (several discs in one install, mainly for translations) is planned but
not built.

**Decision.**

- The game's code always comes from one disc, the **code disc**. The ports are written against the
  North American build, which is the reference; the PAL build on its own runs through a region
  table, as in rac1, and so at 60 Hz too.
- Other discs may be added as **data discs**: sources of data only (text, dialogue, subtitles,
  fonts), never of code. Their own 50 Hz code never runs.
- Using a data disc's languages is an **enhancement**: it changes the language menu and the game's
  state, so it is labelled and off by default.
- For now only the hooks exist: the setup accepts `--data-iso` and checks which build each disc is
  (`tools/setup.py`), and the disc layer lists the data discs and reads them
  (`runtime/kernel/disc.h`). Nothing in the game reads them yet.

**Consequence.** The cost now is small; the feature itself waits for the RE of how the game picks
its language and finds its text and dialogue per language (`docs/reversing/languages.md`), and of
what differs between the builds' data (dialogue lengths against the cutscenes' timing, the fonts'
glyphs, the language value in the saves).
