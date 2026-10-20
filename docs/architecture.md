# Architecture

The source tree and the rules the code follows. The layout is rac1-native-game's
([its Architecture page](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/architecture.md));
the parts that do not exist here yet are marked *(later)*.

```
src/
  game/            the port: the game's code, function by function (`// orig: 0xADDR`)
  formats/         decoders for the game's file formats                      (later)
  io/              memory-mapped files, byte readers
  platform/        the operating system's calls (Linux, Windows) behind one small interface
  host/            main, the frame loop, window and input, audio output
  setup/           the setup mode: asset generation                           (later)
  _devtools/       the debug menu (openly invented, never part of the port)   (later)
runtime/           the PS2 hardware layer, no game logic
  ee/              EE: the coroutine, timer 1, float rounding, the R5900 interpreter
  vu/              VU0 and VU1, the VIF, the VU interpreter
  gs/              the GS replica: GS memory, packets, 2D drawing
  kernel/          EE memory and scratchpad, the memory journal, the disc
third_party/       glad, gamecontrollerdb
tools/
  setup.py         the setup (run through setup.sh)
  git-hooks/       the pre-commit hook that keeps the game out of the repository
  ghidra_scripts/  headless Ghidra scripts used for the reverse engineering
tests/oracle/      the oracle: each port checked against the original code     (later)
docs/reversing/    notes on how the game works, with the evidence for each claim
```

## The rules

- **Game state lives in EE memory, at its original address**, read and written through `ee_read` /
  `ee_write` (`runtime/kernel/ee_memory.h`). No C++ structs mirror the game's records.
- **Unported callees are stubs**: `TODO_PORT(0xADDR, "name")` (`src/game/port_stubs.h`) logs once and
  returns a zero value.
- **An FPU divide is `fpu_div`** (decision 11).
- **`runtime/` takes no game decision.** It was carried over from rac1-native-game. Its comments
  that cite addresses (`0x1f85b8`, the Vendor, Nebula G34...) are R&C1's (`SCUS-97199`) and say where
  a piece of hardware behaviour was found there; RAC3's own addresses replace them as the port reaches
  those parts.
- **Nothing from the disc is committed.** `assets/` (the disc's link, the extracted files, the
  generated code and data) and `scratch/` (Ghidra output, probes) are never versioned.
  `tools/git-hooks/pre-commit` refuses such files; enable it once per clone:

  ```bash
  git config core.hooksPath tools/git-hooks
  ```

## How the game starts here

The disc's boot ELF, `SCUS_973.53`, is not the game: it is a small loader (0x800000, entry 0x800008)
that unpacks the game's executable, kept compressed in its data, and jumps to it
(`docs/reversing/loader_stub.md`). The host loads the boot ELF into EE memory as the PS2's kernel does
(`init_memory`, `runtime/kernel/ee_memory.cpp`) and runs its entry on the game's coroutine. The loader
is the first code to port.
