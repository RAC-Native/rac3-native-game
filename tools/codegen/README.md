# tools/codegen: the code generated from the game's own code

Some ports are not written by hand: a generator transliterates the game's MIPS code instruction by instruction into
C++ (the original's control flow and its integer and float semantics by construction), and the oracle proves the
result like any other port. Because such a file is a mechanical rewrite of the game's code, it is never committed:
`./setup.sh` generates it from the player's own disc into `assets/generated/src/` (the same tree as `src/`). See
[docs/architecture.md, "The generated code"](../../docs/architecture.md#the-generated-code).

**The translators are the engine's** (`engine/tools/codegen/`: `mips2cpp.py`, `regflow.py`, `r5900dis.py`, `vu2cpp.py`, `vu2cpp_fast.py`,
`vu_micro.py`, `vu_timing.py`, `mkall_units.py`, `vu_sets.py`, `fold_levels.py`); this folder has what is RAC3's: its image, its units, its levels'
maps. The mechanism is rac1-native-game's (its `tools/codegen/`), cut down to whole-function MIPS translation.

## The pipeline

```
assets/dumps/rac3_main.bin           (the setup: build/rac3-unpack, the ported loader 0x800488)
  -> image.py        a function's listing: from its entry to the `jr ra` no branch jumps beyond
  -> mkall.py        a unit's entries and the closure of their callees without a port; the glue of every call
  -> mips2cpp.py     one function -> C++ on src/game/lib/ee_regs.h
  -> gen_mkall.py    the functions placed in the unit's skeletons -> assets/generated/src/game/...
  -> generate_all.py every unit, and assets/generated/src/generated_sources.cmake (the files, the fingerprint)
```

| File | What |
|---|---|
| `generate_all.py` | the entry point: `--out assets/generated --no-insn-comments` (the setup's), `--files` (the paths `tools/git-hooks/pre-commit` refuses), `--list`, `--check`, `--verify-strip`, `--code-inputs` (the fingerprint CMake checks) |
| `gen_mkall.py` | a unit (`gen/mkall/<unit>.json`, its optional `.glue`) into its files, through their skeletons (`gen/skel/<path>.skel`: `//@gen <name>` and `//@decls` lines) |
| `mkall.py` | the closure: entries (declared in a header of `src/game/` with `// orig: 0x...`, which gives each its signature), callees glued from their declarations, stubs, the rest transliterated as helpers in the uniform ABI; the time points (`// time point: 0x...` in a header: `lib_time_passes_hyp()` before that instruction, decision 15) |
| `mips2cpp.py` | one function: the EE core and its 64-bit ops, the MMI ops of `ee_regs.h`, the FPU, loads / stores, branches and delay slots, jump tables, tail calls; anything else is an `#error` that fails the generation |
| `regflow.py` | the registers the hand-written routines pass outside the uniform ABI: each function's live-in and written registers, the liveness after each call; the generated code hands them over through `eer::g_xr` (an indirect call: the whole register file, the callee's export mask in the dispatcher) |
| `fold:levels` (`generate_all.py`, the engine's `fold_levels.py`) | the last unit: the levels' functions written once where the levels have the same one (178,855 functions, 10,425 bodies), each level's addresses in a table `fold_select` picks; the program goes from 1.2 GB to 390 MB, the levels compile in ten minutes. `-DRAC3_LEVELS_FOLDED=OFF` compiles the level units as they are |
| `level_image.py` | a level's image (`level<N>`): the core and the level's overlay as `load_overlay` lays it out, from the disc; its layout (entry, records) in `rac3_level<N>.txt` beside it |
| `level_map.py` | level 1's functions and globals paired with another level's (or the boot module's): the levels' address map (below) |
| `level_unit.py` | a level's unit made from level 1's for its own image (`LEVELS`: the levels generated) |
| `gen_level_table.py` | the unit `map:levels`: the address maps as the runtime's tables (`src/game/level_map.h`) |
| `image.py` | the game's code by image name (`main`: the core and the boot module at their own addresses, `$gp` 0x1dc8b0) |
| `r5900dis.py` | the instructions' text, for the comments only |
| `gen_common.py` | the function blocks of a generated file, the removal of the instruction comments, writes only when changed |

The generators read only the game image, their committed inputs here (addresses, names, glue, skeletons: no bytes of
the game) and the headers of `src/game/` — of those, only the lines naming an original (`orig: 0x...`,
`orig(<image>): 0x...`) and the time points (`time point: 0x...`). The fingerprint in `generated_sources.cmake` covers
`tools/codegen/**` (but its `.md` files) and the headers of `src/game/` that have such a line: when one changes, configuring asks for
`./setup.sh`. A header without one (a hand port's: its declarations carry no `orig:`, the addresses are on its
definitions in the `.cpp`; `src/game/lib/orig_regs.h`, `dispatch.h`) is not an input and asks for no regeneration;
CMake still reconfigures when any header of `src/game/` changes (it may gain such a line).

## Adding a unit

1. Identify the functions (evidence: the code, the callers) and declare each in a header of `src/game/` with
   `// orig: 0xADDR` on the declaration or on the comment above it. Integer and float parameters only: they are the
   registers (a0..a3, t0..t3, f12..f19); the result comes from v0 or f0.
2. Write `gen/mkall/<unit>.json` (`image`, `entries` `"addr:name"`, `files`, optionally `helper_prefix` and `stubs`) and
   the skeleton of each file, `gen/skel/game/<dir>/<file>.cpp.skel`.
3. `python3 tools/codegen/generate_all.py --out assets/generated` (with the instruction comments, for reading), build,
   and prove the entries in an oracle batch (`docs/oracle.md`).

A helper made an entry (level 1's for the renderer's hand ports: `src/game/render/packet.h`, `render_frame.h`,
`src/game/ovl/moby_pass.h`, `src/game/math/vecmath.h`, `orig(level1):`): its `//@gen` line in the skeleton takes the
entry's name, and every caller of the unit then calls it through its declaration. An entry takes no register of the
exchange in and hands none back (`regflow.py`), so it must keep the ABI: its arguments the registers its code reads before
writing them (its callees' included), a result only where a caller reads v0 / f0 after the call (a call in tail position
returning a void function's v0 is not one), a 64-bit parameter where the code uses the register whole (`packet_ad`'s `sd`).
A hand-written routine that saves the caller's s-registers anywhere but its own stack frame stays a helper: as an entry it
would save its own zeros instead (0x4aec50 and 0x4a3d80 in the scratchpad, 0x439e00 in VU0's vf29..vf31, 0x4b3368 in the
registers' upper halves); a hand port calls such a helper through `dispatch_tr`. Level 1's were read so (their live-in
registers, their callers' liveness after the call, the routines' saves) and checked by EE memory and the scratchpad: the
same dumps before and after (`docs/renderer-port.md`, M0).

A callee without a declaration is transliterated as a helper of the unit (`<prefix><addr>_tr`), internal to its file
(`static`): two units may both transliterate the same callee, each its own copy of the same code (the dispatcher keeps
one of them for the game's indirect calls). A function several units call can still be declared once, as an entry of one
unit (`core_lib`), for the code's size. Functions the unit's code reaches only by address (an RPC's end function, a
callback) are listed in its `callbacks`.

Hand-written routines that link into another register (`jalr <link>,<reg>`, level 1's clipping code at 0x4a16f8 and
0x4a1c40):
- a `jr <reg>` through a register the listing has not written, with no jump table, ends the listing as a `jr ra` does
  (`image.py`): the callee returning through its caller's link register (0x4a17b4's `jr t1`). The entries such a caller
  computes (0x4a17b4 + 0xc·k, built by an add, not by a constant) are listed in the unit's `callbacks`;
- the code fragments past a routine's end whose addresses it builds (lui / addiu) and that branch back into it are part
  of it (`mkall.py`'s `with_fragments`: 0x4a1c40's state machine 0x4a1e3c..0x4a1f84): its `jalr <link>,<reg>` goes to
  them through a switch (the dispatcher otherwise), and a `jr ra` holding the call's continuation (`move ra,<link>`)
  goes back there.

## The other levels

Each level is the whole engine relinked with its own code (`docs/reversing/overlay_layout.md`): level 1's unit is made again
for each level in `level_unit.py`'s `LEVELS` (the setup generates them; each is ~40 MB of C++, an object library of its own built
without debug information, `src/game/CMakeLists.txt`). No hand-written input per level:

- **the address map** (`level_map.py`): from the two levels' entries (masked-identical on levels 1..36) and every function of
  level 1 whose masked listing occurs once in the other level's code, the functions are walked along their calls and compared
  word for word with what a relink moves masked (j / jal targets, lui immediates, the 16-bit immediates of addiu / daddiu and
  of every load and store): equal, they are a *copy*, and each place of the two listings that builds an address pairs it (a
  callee, a function pointer, a global, a gp-relative access; `lui` + `ori` builds constants and is left out). An address paired
  two ways is dropped. The data between pairs of one delta is a *segment* (the link keeps a unit's data in order): an address
  inside one maps with that delta. Level 2: 4,304 copies, 4,748 globals, 80 segments; every function the renderer's hand ports
  stand for is a copy in levels 2..5 and 9.
- **the unit** (`level_unit.py`): no entries (the level's entry is a callback: `main` calls it through the dispatcher); the
  callbacks found as level 1's were (every code address the image takes as a value, in its code or data, that starts a function:
  a jal target, a stack frame's opening, the code after a `jr ra`; on level 1 a superset of its hand-listed 867); level 1's glue;
  level 1's host routines (its `orig(level1):` declarations that are no entry of level 1's unit: the movie player, the delay, the
  WAD decompressor) glued at their copies; level 1's hook points at their copies, **under level 1's address as the hook's key**
  (`dispatch_hook(0x4010d0u, &lv2_3d9fb0_tr, ...)`): the host installs each hook once, by level 1's address.
- **the runtime** (`src/game/level_map.h`): `LV(level 1's address)` is the level in memory's (a per-call-site cache, one compare a
  call); the hand ports, hooks and observers are written against level 1's addresses and read them through it. Level 1's
  generated entries are called on another level as their copies, helpers there (`src/game/level_entries.h`).

The boot module is mapped the same way (`level_map.build('main')`, the scan's seeds only): a hook point of level 1 marked `+main`
in `hooks.txt` is also one at its copy in the boot module (the text lookup 0x4181a0 = the boot module's 0x3823f0), and a line
tagged `main` is the boot module's own (the main menu's Options, `src/game/front/fe_pages.h`).

## Hook points

`gen/hooks.txt` lists the addresses where the host may step in: `mips2cpp.py` writes every generated call to one of them
as `dispatch_hook(addr, &<helper>, ...)` (`src/game/dispatch.h`), which runs the host's function set for it
(`dispatch_set_hook`) with the generated callee as its `orig`, or the callee itself when none is set. The host's function
runs `orig` as it is (an observer: `src/mrp/frame_hooks.h` notes each pass's range of the frame's chain), instead of it
(the MRP's skinning at 0x3f6ff0; a hand port), or around it. Level 1's are the skinning, the draw frame 0x4010d0, its
passes (sky, tfrag, tie, shrub, the moby pass and its mode-2 form, the draw loop, the moby and drop shadows), its effects
(particles, decals, lens flare, screen effects, set 8's setup, the five draw lists), the GUI's draw and the camera update
(`docs/renderer-port.md`, M0); the player's options' (the Options pages, M7 / M10; the asset lookup and the screen fade, M19's Voice
and Fades: `docs/settings.md`). M54's two: tfrag's lighting 0x4aec50 (a level load's vertex light bake from the generated code, and the draw frame's
step 1: `src/perf/tfrag_light.h`) and the new mobys' first update 0x45b1a8 (a load's; timed by `RAC3_LOAD_LOG`).

- A hook point must be a helper of its unit (the uniform ABI): an entry is called through its declaration, where no hook
  can go, and the generator refuses a hook point that is one.
- Hand-written code calls a hook point through `dispatch_hook_call(addr, a0, ...)`: the hook as a generated caller's
  call runs it, else the helper registered under that address in the overlay in memory.
- One function per address: a hook installed over another takes the one before it (`dispatch_hook_of`) and calls it in
  turn (the frame hooks over the MRP's skinning).
- The hook sees the call of every unit: the boot module's code sits at the same addresses as a level's
  (`docs/reversing/overlay_layout.md`), so a level's hook checks `dispatch_overlay()` and passes the others through.
- Adding one changes `hooks.txt` and so the fingerprint: the code is generated again, and every unit calling it is
  rebuilt (level 1's 43 MB file: `-j1`, about 10 GB). Batch them.

The COP2 instructions (VU0's macro mode) run through the VU interpreter's own
routine (`ee_regs.h`: `cop2_k`, `lqc2_`, `sqc2_`, `vcallms_`), the oracle's semantics: `cop2_k<word>` is `cop2_` with
the instruction known when it is compiled. A transfer (QMFC2 / QMTC2 / CFC2 / CTC2) is the interpreter's routine
inlined from `runtime/vu/vu_cop2.h`, only that instruction's code left; an FMAC operation (ADD / SUB / MUL / MADD / MSUB
and their forms) is `cop2_fmac`, the four lanes at once with the fast VU ports' SSE2 helpers, the routine's results
and flags bit for bit (checked on every FMAC instruction word of the generated code against the routine); any other
operation is the routine itself.

## Brought over from rac1-native-game, and what was left out

Brought over: `r5900dis.py` (unchanged), `gen_common.py` (without the region-proofing), `generate_all.py` and
`gen_mkall.py` (the mkall units only), `mkall.py` and `mips2cpp.py`, rewritten around what RAC3 has today:

- entries take their signatures from their declarations (rac1: `addr:name:ret:args` in the unit); callees are glued
  from any declaration in `src/game/**/*.h`, not through R&C1's Veldin address maps;
- the uniform ABI passes the argument registers whole (64 bits) and returns v0 whole (rac1: 32 bits, with
  `MKALL_WIDE_GPR` for the exceptions);
- the MMI ops are translated by `mips2cpp.py` itself (rac1 fell back on `asm2cpp.py`), with `psubw`, `psubb`, `pand`,
  `pxor`, `pnor`, `paddw`, `paddb`, `psllh`, `psrlh` added for newlib's string functions;
- a `j` out of the function is a tail call; `jalr` and the VU0 macro mode are `#error`s for now;
- `image.py` replaces `ovlist.py` (R&C1's overlays, read through `tools/overlay_match/`).
- `vu2cpp.py` and `vu2cpp_fast.py` (unchanged), `vu_micro.py` (the MPGs read from the game image instead of the ELF)
  and `gen_world_vu.py` (the unit `vu:world`: every VU1 program of the 3D, the mobys' and the particles' with the
  world's, into `src/game/vu/vu1_<name>{,_fast}.cpp`, registered by `src/game/vu/vu_programs.cpp`).

Left out, and why:

| Left out | Why |
|---|---|
| `mkall_l<n>.py`, the per-level groups, `ovlist.py`, `tools/overlay_match/` | R&C1's level overlays and its Veldin-to-level address maps. RAC3's are `level_unit.py` and `level_map.py` (above) |
| `reloc_level.py`, `reloc_rewrite.py`, `reloc_asm.py`, `hi_flow.py`, the `L<n>_ADDR` / `OV` wrapping | the relocation of R&C1's ports between levels (decision 8): to be confirmed by the RE of RAC3's level code. The core and the boot module run at their own addresses, so the constants are plain |
| the region view, the PAL stand-ins | the code disc is the NTSC-U one (decision 14); there is no region table yet |
| `gen_moby_vu_fast.py`, `gen_light_vu0.py`, the VU0 programs | the VU0 microprograms: not ported yet (the VU1 ones are, below) |
| `asm2fn.py`, `asm2fn_batch.py`, `asm2cpp.py`, `gen_asm*.py`, `asm2fn_specs/`, `gen/asm2cpp/` | hand-scheduled routines with reviewed patches (R&C1's skinning, culling, the VU0 pipelines): nothing of that kind here yet |
| `hooks.glue`, `common_v.glue`, `vendor_v.glue` and the other `*.glue` | R&C1's enhancement hook points and call-site glue |
