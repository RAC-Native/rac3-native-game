# Architecture

The source tree and the rules the code follows. The layout is rac1-native-game's
([its Architecture page](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/architecture.md));
the parts that do not exist here yet are marked *(later)*.

```
src/
  game/            the port: the game's code, function by function (`// orig: 0xADDR`)
  formats/         decoders for the game's file formats (docs/formats/)
  io/              mapped_file.h only: forwards to the engine's rac::io (stage A1; the byte reader is the engine's too)
  platform/        platform.h only: forwards to the engine's rac::platform (stage A1: the operating system's calls,
                   Linux and Windows, behind one small interface); win32/ the program's manifest
  host/            main, the frame loop, window and input, audio output
  setup/           the setup's programs: rac3-unpack (the game's executable unpacked by the ported loader),
                   rac3-levelcore (the levels' cores: the MRP's assets, the core's inspection)
  profiler/        host_profiler.h only: forwards to the engine's rac::profiler (stage A2: the host's frame profiler, the
                   debug menu's Profiler tab, RAC3_PROFILER_*)
  rac_game/        what RAC3 supplies to the engine's headers: profiler_zones.def, the profiler's stages, workers and
                   counters (stage A2)
  _devtools/       the debug menu (openly invented, never part of the port)
runtime/           the PS2 hardware layer, no game logic
  ee/              EE: the coroutine, timer 1, float rounding, the R5900 interpreter
  vu/              VU0 and VU1, the VIF, the VU interpreter
  gs/              the GS replica: GS memory, packets, 2D drawing
  kernel/          EE memory and scratchpad, the memory journal, the disc
  iop/             the IOP's modules as host servers; the sound driver on 989snd (docs/audio.md)
third_party/       glad, 989snd (OpenGOAL's, adapted), gamecontrollerdb
tools/
  setup.py         the setup (run through setup.sh): RAC3's steps; the rest is the engine's tools/rac_setup (engine/docs/setup.md),
                   with setup.json, this game's names, discs and packages. setup.sh, setup.cmd, engine_fetch.py and
                   windows/engine.ps1 are the same in every game (engine/tools/rac_setup/game_files.py check)
  codegen/         the code generators and their inputs (see "The generated code" below)
  git-hooks/       the pre-commit hook that keeps the game out of the repository
  ghidra_scripts/  headless Ghidra scripts used for the reverse engineering
tests/oracle/      the oracle: each port checked against the original code     (later)
engine/            rac-engine, the engine the native ports share: a git submodule at a pinned commit (../rac-engine.git,
                   private, next to this repository), added by CMakeLists.txt with RAC3's description (RAC_GAME_*);
                   its modules under engine/src/rac/<module>/, include <rac/<module>/x.h>, target rac::<module>,
                   linked PRIVATE by the program and the host libraries. Since stage A0 (2026-12-05): rac::core (RAC_ENV) and rac::pad
                   (the gamepad's rumble and a DualSense's report, once src/host/rumble.* and dualsense.*:
                   docs/input.md). Since stage A1 (2026-12-07): rac::platform (once src/platform/*.cpp; RAC3's
                   knobs RAC_KNOB_COROUTINE 0 = ucontext, RAC_KNOB_WIN32_THREAD_LIST 0), rac::io (src/io/),
                   rac::audio (the mix's limiter, once src/host/audio_limiter.h: docs/audio.md) and rac::vk (rac::safe_start's
                   question after a crash took its safety net's place: docs/vulkan.md). Since stage A2 (2026-12-07):
                   rac::profiler (once src/profiler/), rac::jobs (the job pool, once src/jobs/: nothing calls it yet;
                   RAC_KNOB_JOBS_ONE_CALLER 0) and rac::vk's device context (once runtime/vk/vk_context.*;
                   RAC_KNOB_VK_RAY_TRACING 0). Since stage A3 (2026-12-08): rac::verify (the behaviour trace's file and the
                   bridge guard's core, whose RAC3 parts are src/host/behav_trace.* and src/game/bridge/guard.*), with
                   engine/tools/ (verify_trace.py, guard_report.py): docs/native.md. src/platform/platform.h, src/io/mapped_file.h,
                   src/profiler/host_profiler.h and runtime/vk/vk_context.h forward (rac3::platform, rac3::MappedFile,
                   rac3::prof, rac3::vk). The engine's include path is
                   never given to the game's units: the exporters (they compile generated
                   VU units) reach the first two headers by their path into engine/, so their flags stay as they
                   were, and rac3_vk is the built shaders alone. ./setup.sh fetches it (git submodule update --init;
                   setup.py --update fetches the new sources first), setup.py --check reports
                   it among what a setup would redo (exit 10), the gate's engine
                   row refuses a moved, dirty or overridden one (-DRAC_ENGINE_DIR: local engine work) and one with
                   game names in its code (engine/tools/checks/game_names.py).
                   What RAC3 had as copies of its own and takes from it since 2026-12-16 (engine/docs/shared-code.md): the
                   dispatcher, the register file and the EE's helpers, the boot loader, the memory card and pad
                   stand-ins, the world's CPU reference and its check (rac/ps2), the level decoders (rac/formats). The
                   headers of the old names stay under src/ and forward; kDispatchGame (src/game/level_map.cpp) is
                   RAC3's part of the dispatcher
docs/reversing/    notes on how the game works, with the evidence for each claim
assets/generated/src/
                   the generated code, written by the setup from the player's disc (not in the repository)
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

## The generated code

Some ports are machine-translated: `tools/codegen/` transliterates a function of the game instruction by instruction
into C++ (`mips2cpp.py`: the original's control flow and its integer and float rules by construction, on the
128-bit registers of `src/game/lib/ee_regs.h`), with the closure of its callees that have no port (`mkall.py`). They
are proved by the oracle like every port and never edited by hand: a fix goes into the generator. Because they are a
mechanical rewrite of the game's code they are not in the repository; the setup generates them from the player's disc,
as in rac1-native-game ([its Architecture page](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/architecture.md),
"The generated code"). The generators, and what was brought over from rac1, are in `tools/codegen/README.md`.

- **Inputs.** The game's executable as the ported loader unpacks it, `assets/dumps/rac3_main.bin` (load 0x100000:
  the core and the boot module, at their own addresses), and the committed inputs in `tools/codegen/`, which hold no
  game data: each unit's entries (addresses and names), its glue and the skeleton of each file it writes.
- **The headers stay in `src/game/`**, hand-written: a generated function is declared there with `// orig: 0x...`
  (for example `src/game/lib/libc.h`); the declaration gives the generator its signature, and hand-written code calls
  it through it.
- **The setup's order** (`tools/setup.py`): the generated code is read from the unpacked executable, and the game links
  it. So the setup first builds `rac3-unpack` alone (`src/setup/`: the loader and the hardware layer, configured with
  `RAC3_NO_GENERATED`), unpacks the game, runs `tools/codegen/generate_all.py --out assets/generated
  --no-insn-comments`, then configures and builds everything.
- **The build.** `generate_all.py` also writes `assets/generated/src/generated_sources.cmake`: the list of the files and
  a fingerprint of the generators and of the headers they read (those with an `orig:` or `time point:` line). `src/game/CMakeLists.txt` adds the files to
  `rac3_game` (`RAC3_GENERATED_SRC` points elsewhere if needed); configuring fails with a message asking for
  `./setup.sh` when the list or a file is missing, or when the fingerprint no longer matches (a pull that changed a
  generator or a header).
- **Never committed.** `tools/codegen/generate_all.py --files` lists the generated files' paths (`src/game/...`), and
  `tools/git-hooks/pre-commit` refuses them.
- **The helpers are the hot path.** Every instruction becomes a call to `ee_regs.h`, so their speed is the generated
  code's: a load / store tests the RAM's inline range first and leaves every other address to an out-of-line form; a
  COP2 instruction (`cop2_k<word>`) is decoded when it is compiled, its FMAC operations done on four lanes with SSE2,
  the other operations by the VU interpreter's own routine folded on the operation (`tools/codegen/README.md`). Each
  keeps the interpreter's results bit for bit; a change here is proved like the generator's (the oracle, and the RAM
  dumps of a headless run against those before it).
- **The levels' maths is the engine's.** `tools/codegen/gen/math.txt` names level 1's vector, matrix, quaternion and angle
  routines, how things move and the mobys' lists and place; the folding step (`fold:levels`) proves each the same in all the levels and
  writes it as a call of `rac/math` (`engine/docs/shared-math.md`) or, through `src/perf/mobys.h`, of `rac/moby`
  (`engine/docs/shared-moby.md`). The table says which are left out and why.

The first unit is `libc_string`: newlib's `strcmp` (0x11b610) and `strncmp` (0x11b9a0), which `main` 0x13b330 uses on
its arguments; oracle batch 2 proves them.

## How the game starts here

The disc's boot ELF, `SCUS_973.53`, is not the game: it is a small loader (0x800000, entry 0x800008)
that unpacks the game's executable, kept compressed in its data, and jumps to it
(`docs/reversing/loader_stub.md`). The host loads the boot ELF into EE memory as the PS2's kernel does
(`init_memory`, `runtime/kernel/ee_memory.cpp`) and runs its entry on the game's coroutine. The loader
is the first code to port.
