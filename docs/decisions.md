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
| 8 | Every level runs on its own code, the ports relocatable (`OV` macros) | accepted: each level's code generated from its own image, the dispatcher keeping each overlay's functions apart (`src/game/dispatch.h`) |
| 9 | A GPU moby renderer | not taken (replaced by 10 in rac1) |
| 10 | The Modern Rendering Pipeline: assets generated offline from the disc, per frame only what the ported code produces | accepted, adapted to RAC3's formats |
| 11 | The EE's float rounding on the game's thread; an FPU divide is `fpu_div` | accepted (`runtime/ee/ps2_fpu.h`) |
| 12 | The game's frame on a coroutine (`runtime/ee/ee_thread.cpp`) | accepted |
| 13 | The IOP's sound runs twice | accepted, as rac1 has it ([Audio](audio.md#timing-and-the-mirror)) |
| 14 | [Several discs: one code disc, other discs as data](#14-several-discs-one-code-disc-other-discs-as-data) | accepted (the hooks only) |
| 15 | [The IOP's time: work in flight, done when the EE lets time pass](#15-the-iops-time-work-in-flight-done-when-the-ee-lets-time-pass) | accepted |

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

## 15. The IOP's time: work in flight, done when the EE lets time pass

**Problem.** The IOP is not emulated: its modules are host servers that answer the EE's SIF calls (as in rac1). In
rac1 every answer was immediate. In RAC3 the boot reads the disc through the sound driver (989snd's command 0x38): the
EE asks for the read, marks it in flight, and later finds it done in a status block the IOP writes, which runs a
callback. Done at once, inside the call that asked for it, the read finished before the EE had marked it in flight:
the callback saw nothing to finish, and the boot waited forever. On the PS2 the IOP takes its time.

**Decision.** What the EE asks of the IOP that takes time on the PS2 is queued (`runtime/iop/iop_modules.h`), and done
when the IOP's time moves on, which is when the EE lets time pass: its delay loops (0x38ce78) and DelayThread
(0x11fc78), the vsyncs (0x12c908), host code in `src/game/lib/libhw.h`; and the **time points**, addresses inside the
game's functions where it waits on the IOP with nothing else letting time pass (the loop of 0x13cdf0(0) at 0x13ce68, the
movie's reads), declared in that header (`// time point: 0x...`): the generators call the same host code there, the
oracle's interpreter runs it at that address. A poll that only looks once is not a time point: done there, a read the
EE has just asked for would be over before it looks again (0x13cd28 checks the driver is free with a poll, then asks). Never inside the call that asked for it. The
oracle runs the same host code on both sides, so the original and the port see the same answers at the same points.

**Consequence.** The order the EE sees is the PS2's (asked, in flight, done), and it stays deterministic: the IOP's
time is a function of the EE's own waits, not of the host's clock. A wait the game does without one of those points
would wait forever; each one found is added to the list of points where the IOP's time moves on.
