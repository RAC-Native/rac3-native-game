# RAC3 Native

RAC3 Native is rac3's version of the work rac1-native-game's branch `native/1.0` is doing: getting rid of the code generated from the
disc, the emulated PS2 memory as the place where the game's state lives, and the renderer's detours through DMA chains and the GS
replica. The survey that set the plan is [native-plan.md](native-plan.md). This page covers the track itself: its stages, adapted
from rac1's design (`rac1-scratch/native/DESIGN.md` §9); the verification base M26 built; the gate every later wave has to pass;
and how to prove a wave.

## The stages

rac1's native track has ten stages. RAC3 follows the same order. M26 to M30 are the first plan from native-plan.md §5, which puts
performance first; the order is Daino's call. Every stage is proved by the gate below. The stage-specific checks are added to the
gate as each stage lands.

| rac1 stage | What it is there | RAC3 | Proof added to the gate |
|---|---|---|---|
| 1 | behaviour trace, tours, golden baselines | **M26** (this page) | the gate itself |
| (0.x renderer) | direct world, GPU skinning, the moby-only second run | M27 host-decided world, M28 GPU skinning, M29 one draw frame | the `=2` check modes, traces identical with RAMHASH masked over the packet buffers |
| 2 | unify the variants of engine code across levels (hero, cameras, UI, sky / water) | after M30: shared ports installed under level 1's address and mapped by `LV()` | `RAC3_PORT_CHECK` on every level, the oracle, traces |
| 3 | weapons, gadgets, vendor | RAC3's own arsenal (no rac1 counterpart) | oracle batches, weapon tours (to add) |
| 4 | the planets' class code by families, the generated code deleted | RAC3's 34 level units, one at a time (level 1 alone has 4,790 functions) | oracle, `RAC3_PORT_CHECK`, the level's tour |
| 5 | collision, level data (`lvd::`), level cache, the bridge guard | the same API on RAC3's layouts | the guard's census and trap on the moved ranges, the `=verify` modes |
| 6-10 | native saves, sound, cameras, hero; `MobyPool` / `ClassRegistry`; `RenderSnapshot`; `UiDrawList`; SDK, IEEE floats, no `ee_memory` | taken from rac1 as they land there | traces (RAMHASH stops meaning anything once state leaves EE memory) |

## Stage 2 on native/1.0: the plan (2026-12-09)

`native/1.0` (from wip/m60 b316b92: main plus M60's fix; the gate PASS on b316b92 in 1691 s, 2026-12-09) is RAC3's native track, as rac1-native-game's branch of the same name. Its engine pin is rac-engine's `engine-1.0` (433a309, the branch both games pin until the final merge; RAC3's engine objects the same as at 9512332). The shared camera's plan is the engine's `docs/camera.md`: this stage 2 is its step C1.
Stage 2 makes the engine code every level carries once into host code: a level unit is the whole engine relinked
([reversing/overlay_layout.md](reversing/overlay_layout.md)), so a hand port written against level 1's addresses runs on every
level through `LV()` ([../src/game/level_map.h](../src/game/level_map.h)), as the moby pass and the draw frame already do (M2,
M30). rac1's stage 2 folded its per-planet variants into one hero, one camera, its UI and sky / water; RAC3's levels share one
engine already, so its stage 2 is the ports themselves, in units, each proved before the next.

**Order** (by how much of rac1's hand-written code carries over, [reversing/xmatch.md](reversing/xmatch.md)):

1. **The camera** (102 / 126 functions matched; rac1's `src/game/ovl/camera*.cpp`, `src/game/camera/`). First the camera
   update (RAC3 0x3f3660, rac1 0x1ed0a8: already a hook point, so no regeneration), then its callees by groups (track /
   select, the types' updates, follow, the transitions, shakes, the ground check and fog). RAC3's update runs per camera
   (a 0x460-byte block at 0x1e2ac0, the split screen's), so the port takes rac1's structure with RAC3's layout.
   Before it: the trace's `cam_type` (now -1) found and recorded, so the tours see the camera's choice.
2. **The HUD and the GUI's draw** (hud 22 / 46; the GUI draw 0x433370 is a hook point).
3. **Sky and water** (the sky 0x405768 is a hook point; rac1's `sky_ee`, the ocean).
4. **The hero** (23 / 61 only: RAC3 rewrote it): its update (hypothesis 0x4de348, [reversing/main_loop.md](reversing/main_loop.md))
   ported from RAC3's own code, rac1's structure as the guide. Last of the four.

**Each wave's proof**: `RAC3_PORT_CHECK=<point>` over several levels' windows (not level 1 alone: the map is part of what is
proved), the oracle's batch where the function is a pure one, then the gate (tours, RAM hash, shots, the guard). New hook
points change `tools/codegen/gen/hooks.txt` and force a regeneration of level 1's unit (about 10 GB at `-j1`): they are batched.

**Shared with the engine** (the engine's answer, 2026-12-09): the camera moves into rac-engine in its stage D (after rac1's native
stages 7-8). Until then RAC3's camera lives in this repository on rac1's API and layout (the engine's stage C rules):

- the same files as rac1's native/1.0: `src/game/camera/{cameras.h, cameras_state.{h,cpp}}` (the native state and its storage),
  `src/game/ovl/camera*.cpp` and `camera_types.{h,cpp}` (the ported functions); the matched functions keep rac1's names and signatures;
- a row per function in the port table: `from rac1 <commit> <file>:<function>`, so that rac1's later fixes show with
  `git log <pin>..<new> -- <file>`;
- the games' differences (RAC3's addresses, the records' offsets, the 24 unmatched functions) behind RAC3's accessors and hooks,
  never edits in the shared bodies; level data through the `lvd::` names rac1 uses, on RAC3's addresses;
- the shared code free of `rac1::` / `rac3::` specifics (a game namespace alias is fine); no engine header yet (a facade in the
  engine's `src/rac/facade/`, if needed earlier, is asked of the engine as a branch).

## Why a behaviour trace

Up to M25 every change was proved by `RAC3_RAMHASH`: EE memory hashed after each frame (per MB), against main's. That shows the
game's state is untouched, but it tests the memory layout, not behaviour. It breaks as soon as packets or state leave EE memory.
GPU skinning already changes the packet ring, as rac1 found. A native moby pool or the host's own world decisions change it on
every frame.

The behaviour trace records what the game *does*: positions, states, animations, the random generator, the camera, the menus, the
sounds. It records them in a form that does not depend on where they live, so a later build can be compared with a golden run of
this one frame by frame, even after RAMHASH has stopped applying. While RAMHASH still applies, the gate checks both. A change that
keeps RAMHASH has to keep the trace too: the trace reads EE memory at the same point, after the frame's update.

## The behaviour trace (`RAC3_BEHAV_TRACE`)

`RAC3_BEHAV_TRACE=<file>` writes one record per host frame. RAC3's fields are in `src/host/behav_trace.{h,cpp}`; since stage A3
(2026-12-08) the file itself is the shared engine's, `engine/src/rac/verify/trace.{h,cpp}`. It records at the end of the frame,
where `RAC3_RAMHASH` hashes the RAM: on the game's thread, right after it. The format is rac1's **R1BT v1**, byte for byte. The
file header's last word names the game: rac1's recorder writes 0 there, rac3's writes 3. rac1's own `verify_trace.py` reads rac3's
traces, and rac3's reads rac1's (both checked: rac1's tool on `ref_d`, rac3's on rac1's baseline `01_veldin_play`).

Each frame has a 144-byte header, the live mobys at 48 bytes each, and the sound events at 16 bytes each. The recorder reads the
RAM block directly (`ee_get_ram_base()`, bounds checked). It never throws in the boot module, where the levels' globals have no
address, and the bridge guard never counts it.

### The fields and their RAC3 addresses

(NTSC-U; `P` is the player block 0x1a4be0; `LV()` gives the address in the level in memory.)

| field | RAC3 | rac1 | how it was checked (headless runs, level 1 of the reference run, RAM dumps at frames 3200 / 3201) |
|---|---|---|---|
| level_id | 0x1d545c | 0x15ed84 | 1 on level 1, -1 in the front end |
| ovl_unit | the overlay in memory (`dispatch_overlay()`) | the overlay map's level | 0 boot module, 1 level 1 |
| game_mode | `LV(0x1d6694)`; -1 when the address has no copy (the boot module) | 0x15f5c4 | 0 gameplay, 6 leaving, 3 the pause menu (the level tours) |
| rng_seed | 0x1d4d80: the state of libc's `rand` 0x13d3e0 (an LCG, x * 0x343fd + 0x269ec3), which the game's random helpers 0x440848 .. 0x440b30 call | `_impure_ptr` + 0x58 | changes every frame (67d7b5ce, 79cd3332) |
| bolts | 0x142660 | 0x15ed98 | the debug menu's (status: 0 at the start) |
| hero_state, substate, health, item | 0x1a71a4, P + 0x25cc, P + 0x2850, P + 0x1228 (in hand) | 0x1413d4, P + 0x208c, 0x1415f8, P + 0x10b8 | the debug menu's checks; the wrench (9) in hand at the start |
| hero_ammo | 0x1427f0 + 4 * item (items 0 .. 0x9b) | 0x13d428 + 4 * item | the debug menu's |
| hero_pos / rot / vel | P + 0x80 / + 0x90 / + 0xf0 | P + 0x80 / + 0x90 / + 0xe0 | (365.3, 103.2, 78.6), yaw 1.571 |
| hero_anim_pos, cur, next, frame | the hero's moby (P + 0x25c0) +0x44, +0x42, +0x43, +0x40 | +0x54, +0x52, +0x53, +0x50 | xmatch's moved fields (+0x50..+0x54 -> +0x40..+0x44, 16..35 pairs); +0x44 0 then 0.5 a frame later |
| hero_mode | P + 0x25e4 (byte) | P + 0x20a4 | the debug menu's |
| cam_type | **-1**: not recorded | the active camera's +0x86 | rac1's 0x166e00 maps to 0x1df884 on one vote only, and its record is not checked: left for later |
| cam_pos, cam_rot | `LV(0x1e2a40)` +0 / +0x10 | 0x166dc0 / 0x166dd0 | 5 below and 2 behind Ratchet; angles (0, 0.107, 1.571): his yaw (+0x20 is a direction vector, not angles) |
| cam_fov | `LV(0x1e76b0)` | 0x16caf0 | 14 / 15 votes; the moby pass's "projection +0xb0"; 0.62 |
| ui_menu_state, ui_menu_page | in the pause menu (mode 3) its cursor `LV(0x1d8318)`, else -1; the page: **-1**, not recorded | the pause menu's state 0x1b9cf0 / +4 | RAM dumps in the pause menu with two downs pressed: the only small word that steps 0, 1, 2 is 0x1d8318 on level 1 (0x1d81d8 on level 2); a right press leaves it. The GUI list widget `LV(0x236868)` the Options pages use stays 0 there. The page word is not found yet |
| mobys | the list `LV(0x1e009c)` up to the state 0xff, live = state >= 0; class +0xaa, uid +0xb2, mode bits +0x34, state +0x20, group +0x21, animation +0x42 / +0x43 / +0x40 / +0x44, drawn +0x31, position +0x10, angles +0xf0, scale +0x2c | class +0xa6, angles +0x40, animation +0x50.. | level 1: 760 slots, 655 live; the hero moby's +0x10 / +0xf0 equal P + 0x80 / + 0x90; +0xb2 has 620 distinct values 0..743 (the placements' ids; 36 records hold 0), +0x21 255 or a group, +0x31 36 drawn; 27 moved between the two frames |

### The sound events

The game's IOP sees the commands on the game's thread (`runtime/iop/snd989_iop.cpp`: `snd989_set_command_hook`). The host's mirror
on the audio thread never feeds the trace.

| kind | command | id | vol / pan | pm | pb | flags |
|---|---|---|---|---|---|---|
| 1 sound played | 0x11 (only when the driver played it) | the sound's index in its bank | its volume / pan | pitch mod | pitch bend | 0 |
| 2 stream played or queued | 0x2c | its sector | vol, pan (the words' high halves) | 1 when queued | its volume group | its flags |
| 3 the streams stopped | 0x34 | 0 | | | | |
| 4 a sound stopped | 0x15 | 0 (the driver's handle is left out) | | | | |
| 5 every sound stopped | 0x18 | 0 | | | | |

No events are kept while a journal is on (the widened view's picture run), as in rac1.

### Digests

A full trace is large: level 1 has about 655 live mobys, roughly 28 KiB per frame, so 539 MiB for the 20,000-frame tour.
Goldens are therefore kept as **digests** (`R1BD v1`). A digest is a text file with one line per frame:

```
<frame> <level> <ovl> <mode> <rng> <bolts> h=<hero> c=<camera> u=<ui state>,<ui page> m=<count>:<mobys> a=<count>:<audio>
```

`hero`, `camera`, `mobys` and `audio` are the CRC-32 of the trace's bytes for each group (floats by their bits). A difference names
the frame and the group. To see the field itself, run the candidate with `--keep-traces` and read it with
`verify_trace.py --summary <trace> --dump-frame N`. For a full field-by-field comparison, rebuild the golden's commit (named in the
golden's `MANIFEST`) and record its trace.

`verify_trace.py` is rac1's tool plus the digests. Since stage A3 it is the shared engine's,
`engine/tools/behav_trace/verify_trace.py`, which `run_tours.py` and the gate use. `tools/behav_trace/verify_trace.py` is a thin file that
runs it, so commands and scripts that name the old path still work. Its commands are:

- `<a.r1bt> <b.r1bt>`: field by field
- `--dir`
- `--summary [--dump-frame N]`
- `--digest <trace> [-o <file>]`
- `<golden.r1bd> <candidate.r1bt|.r1bd>`

## The tours (`tools/behav_trace/run_tours.py`)

Each tour runs twice: `_d` at the defaults (4:3) and `_w` with the widened view (Graphics Enhanced, 1920 x 1080, 16:9, full
resolution). The inputs are the earlier milestones' proof runs, now committed in the script:

| tour | frames | what | screenshots |
|---|---|---|---|
| `ref` | 4,000 | the reference run's pad script (status.md): boot, splash, main menu, NEW GAME, the cinematics, level 1 from ~2,950 | 300, 1649, 2950, 3500, 4000 |
| `tour` | 20,000 | level 1 played to its end: the autopilot to the Shock Blaster's trigger, then teleports along the route (`RAC3_POKE`), circle pressed every 24 frames, the end trigger; level 2 from frame 19,191 | 5000, 9000, 13000, 17000, 20000 |
| `lN` | 5,400 | the reference run, then the debug menu's level exit to level N at frame 3,100 (`RAC3_DEVMENU_DO=3100:level:N`); the pause menu opened and closed at 3600 / 3800 / 4000 / 4200 | 3900, 4400 (level 8 also 4250) |

The presets are:

- `gate`: ref, tour and levels 2, 3, 8, 20 and 31, each at `_d` and `_w`. That is 14 runs.
- `quick`: `ref_d` and `l2_d`.
- `levels`: every story level at the defaults (2..14, 16..24, 26..36). That is 33 runs.
- `all`: everything.

Every run:

- is headless and capped (`systemd-run --user --scope -p MemoryMax=8G -p MemorySwapMax=0`);
- uses only the integrated GPU (`VK_DRIVER_FILES=.../radeon_icd.json`, `__GLX_VENDOR_LIBRARY_NAME=mesa`,
  `__EGL_VENDOR_LIBRARY_FILENAMES=.../50_mesa.json`);
- runs one at a time (it refuses while another `rac3-native` runs) and stops when under 15 GB of disk is free;
- uses a fixed clock (`RAC3_CLOCK`), so runs at different times agree.

Each run writes these files:

- `<tour>.r1bd`: the trace's digest. The `.r1bt` is deleted unless `--keep-traces` is given.
- `<tour>.hash`: the RAM hash of every frame.
- `<tour>.shots`: the sha1 of each PPM file.
- `<tour>.log`

`--compare-dir <golden>` compares the three files with the golden directory's and prints a table.

## The goldens

The goldens live in `scratch/native/golden/` (the gate's default; scratch is never committed). They are kept small and in text:
the trace digests, the RAM hash files and the screenshots' sha1s, 29 MB for the 14 gate tours and the 28 other levels of the
`levels` preset. The RAM hash files are compacted (`run_tours.py --compact`): the whole RAM's hash every frame, the MBs' every 100
frames. `MANIFEST` in that directory names the commit, the binary's sha1 and the date. They were
captured on 2026-11-27 from main's binary with the recorder built in (main 331b856 plus M26). Before capturing, that binary's RAM
hash at every frame and its screenshots were compared with main's own binary (the build of 90e0986), on all 14 tours: all
identical. So the recorder leaves the game as it was. That comparison used M26's first binary. The final one, which only moved
the UI field to the pause menu's cursor, gives the first one's RAM hash and shots on all 47 runs.

To capture new goldens (only from main, at a merge):

```sh
python3 tools/behav_trace/run_tours.py --out-dir scratch/native/golden            # the 14 gate tours (~26 min)
python3 tools/behav_trace/run_tours.py --out-dir scratch/native/golden --preset levels  # every story level, defaults (~28 min)
```

Then compact them (`run_tours.py --compact --out-dir scratch/native/golden --preset all`) and write `MANIFEST`: `git rev-parse
HEAD`, `sha1sum build/rac3-native`, and the date.

**The masked goldens** (M28d): `scratch/native/golden_packets/`, the 14 gate tours run by main 86a5efc's binary with
`RAC3_RAMHASH_MASK=packets` (the two frame packet buffers, the packet's write pointer and statistics left out of every frame's
RAM hash; `run_tours.py --set RAC3_RAMHASH_MASK=packets`, then `--compact`). Their traces and shots are the M26 goldens' (checked
when captured: 14 of 14). `tools/native/gate.sh --ramhash-mask packets` takes them: for a change that leaves only the packet
buffers' bytes different (M28d's first version did; its final one is exact and the gate runs unmasked). To capture them again,
run the tours with the same `--set` and compact them.

The screenshots depend on the GPU and its driver (the Radeon 890M, Mesa, OpenGL headless). A driver update changes them without
any change to the game: after one, check that the traces and RAM hashes still match, then capture the shots again.

## The gate (`tools/native/gate.sh`)

This is rac3's equivalent of rac1's `orch/w0/gate_w<n>.sh`. It runs `tools/native/gate.sh [--golden <dir>] [--out <dir>] [--preset
...] [--only ...] [--no-build] [--no-oracle] [--no-guard] [--ramhash-mask <spec>]` and prints a PASS / FAIL table. With
`--ramhash-mask <spec>` (M28d) the tours and the guard's census run with `RAC3_RAMHASH_MASK=<spec>` against
`scratch/native/golden_<spec>` (unless `--golden` names another).

1. **preflight**: at least 16 GB of memory available (it waits up to 30 minutes), 15 GB of disk free, no game running. It also
   counts other projects' compilers.
2. **engine** (stage A0, 2026-12-05): `engine/`, the submodule rac-engine, must be initialised at the commit this checkout pins
   (`git submodule status` with no `+`, `-` or `U`), without local changes, and `build/CMakeCache.txt`'s `RAC_ENGINE_DIR`
   must be empty (no local engine checkout built instead), and (since A1, 2026-12-07) the engine's
   `tools/checks/game_names.py` must find no game name in its code. The row prints the engine's commit.
3. **codegen**: the generators' fingerprint (`generate_all.py --code-inputs`) must equal the generated code's. A change that would
   need a regeneration (a header with an `orig: 0x` line, anything under `tools/codegen/`) shows up here, before the build.
4. **build**: the level units a build would compile (found with make's dry run) are built first at `-j1`, then the game and the
   oracle at `-j2`, under a 14 GB cap. Afterwards make's dry run must have nothing left for either binary. The dry run works on
   the makefiles as they are: after a change to a `CMakeLists.txt`, run `cmake build` before the gate.
5. **oracle**: `build/tests/ovl_oracle` with all batches must print PASS.
6. **tours**: `run_tours.py --compare-dir <golden>`. Each tour's trace digest, its RAM hash at every frame and its screenshots
   must match the golden's.
7. **views** (INFO): each tour's trace at the defaults compared with the widened view's.
8. **guard**: the bridge guard on `ref_d`, in two runs.
   - In census mode on the built-in sets `all`, the trace, RAM hash and shots must still match the golden's, and neither the
     census nor its report may be empty (the report since A3: a missing `guard_report.py` passed before).
   - In trap mode on the player block, the run must trap.

Run on 2026-11-27 on wip/m26 c74d413. On main after the merge (47ad817) it passed again in 1606 s, with the same rows:

```
preflight  PASS  memory 43 GB, disk 63 GB, other compilers 0, waited 0s
codegen    PASS  fingerprint 110613da225f (the generated code's)
build      PASS  0 objects compiled, 0 warnings, both binaries up to date (23s)
oracle     PASS  all batches, 15 checks ok (13s)
tours      PASS  14 tours: trace, RAM hash and shots as the goldens (1468s)
views      INFO  defaults vs widened: 7 traces the same, 0 differ
guard      PASS  census on ref_d: trace, RAM hash and shots as the goldens; 5635886 accesses, 425 (range, function) rows (61s)
guard      PASS  trap on the player block: trapped (TRAP: write of 8 bytes at 001a4be0, range player ...)
GATE: PASS   (1569 s)
```

A full gate takes about 26 minutes when nothing needs compiling. The tours are 24 minutes of that: `tour_w` alone takes 8 to 9
minutes, `tour_d` 4 to 5, and each level 40 to 90 s. The oracle takes 13 s, the guard about 1.5 minutes. A level unit to compile
adds 4 to 5 minutes per unit, and the `levels` preset adds about 25 minutes.

## The bridge guard (`RAC3_BRIDGE_GUARD`)

This is rac1's guard (stage 5's G0) on rac3's `ee_memory`. Since stage A3 its core is the shared engine's,
`engine/src/rac/verify/guard.{h,cpp}`; `src/game/bridge/guard.{h,cpp}` holds RAC3's part (the range sets, the level map, the memory
accessors' names, the hook):

- `RAC3_BRIDGE_GUARD=census[:<file>]` counts the accesses to a set of ranges, by range, by kind (read, write or host pointer) and by
  calling function. The counts go to a file mapped into memory, in rac1's `R1BGUARD` layout. `tools/bridge/guard_report.py census
  <file>` names the functions (a thin file on `engine/tools/bridge/guard_report.py`, with RAC3's binary as its default).
- `RAC3_BRIDGE_GUARD=trap` aborts at the first access with a backtrace (`guard_report.py trap <log>`).

The ranges come from `RAC3_BRIDGE_RANGES=<file>` (lines of `name lo hi` at level 1's addresses, translated by the level map, or
`name! lo hi` absolute) or from built-in sets: `player`, `items`, `rand`, `mobys`, `camera`, `all`. Only RAC3-checked addresses
are in them. The collision and level-data sets arrive with the stages that move those objects.

Off costs nothing. `ee_memory.h`, which every level unit includes, is unchanged. The slow path `ee_ram_ptr_slow` tests one pointer.
On, the inline paths are off (`runtime/kernel/ee_guard.h`), so every access goes through the slow path: the RAM's, the scratchpad's
(`ee_detail::g_spr` is null then) and a journal's seen pages.

The guard does not see:

- accesses through a host pointer taken once (`ee_get_ram_base() + a`: the renderer's readers, the trace, the RAM hash);
- the EE interpreter (the oracle's original, VU programs run on it).

On the reference run, the census of the `all` sets counted 5.6 million accesses and 425 (range, function) rows. The callers named
were the generated functions (`lv1_<addr>_tr`), level 1's VU0 copies (`vu0l_lv1::`), and the hand ports and host readers
(`moby_draw_loop`, `render_view_setup`, `mrpw::render_view_snapshot`, `mem_copy128` ...). The RAM hash, the trace and the shots
stayed the golden's, and the run took 61 s against 40 s off. The trap on the player block fires at the first write: the loader's
`stub_unpack` putting the boot ELF in place (`guard_report.py trap` names it).

## The crash reporter (`RAC3_CRASH_REPORT`)

`src/host/crash_report.{h,cpp}` (M32, testing) installs, at the start of `main`, handlers for SIGSEGV, SIGBUS, SIGILL, SIGFPE and
SIGABRT:

- `RAC3_CRASH_REPORT=1` writes to stderr, as `[crash]` lines: the signal, its code and fault address, the thread's name and id, the
  registers, the `/proc/self/maps` lines the fault address and the pc fall in, and the call stack (`backtrace_symbols_fd`, then the
  executable's frames as offsets: `addr2line -f -C -e build/rac3-native <offset>`).
- `RAC3_CRASH_REPORT=gdb` first has gdb attach and print every thread's stack (`info threads`, `thread apply all bt 48`; the process
  names gdb its tracer, as Yama's ptrace rule asks; at most 180 s). gdb comes before the in-process stack: an unwinder that faults
  again on a broken stack ends the process at once.

Then the signal's default action: the process ends with it. The main thread and the game's thread (whose coroutine has a stack of its
own) get a signal stack, so an overflow is reported too. Unset (or `0`): nothing is installed and nothing changes. No core is needed:
on this machine apport writes cores to a root-owned directory (`/var/lib/apport/coredump`) the runs cannot clean, so the runs keep
`ulimit -c` at 0 and use the reporter. `scratch/m32/run.sh` and `hunt.sh` run with it on.

## Proving a wave

1. Before the change, check the gate passes on the base commit with its goldens.
2. Make the change and run the gate. All rows must PASS against the base's goldens.
   - If a stage moves state out of EE memory, RAMHASH may legitimately differ. Then the trace and the shots must still be identical.
     List which RAM ranges differ, with the reason, and add a mask to the RAM hash comparison for exactly those ranges.
   - Never refresh a golden to make a gate pass.
3. Add the stage's own checks: an oracle batch for each hand port, `RAC3_PORT_CHECK` in place, the `=2` / verify check modes, and
   the guard's census and trap on the moved ranges.
4. Capture new goldens only at a merge to main, from main's binary. Record the commit in the golden's `MANIFEST`.

## M26's proof

All runs were headless on the 890M on 2026-11-27, with the machine shared.

| proof | runs | result |
|---|---|---|
| the recorder leaves the game as it was | main's own binary (90e0986's build, no recorder) against M26's binary with the trace on: the 14 gate tours | RAM hash identical at every frame, screenshots identical, on all 14 |
| two runs of the same binary give the same trace | the goldens against the gate's runs on wip/m26 and on main (the 14 gate tours), and a second run of every story level (`--preset levels`, 33 runs) | identical in all: the digests, the RAM hashes at every frame and the shots, 14 of 14 twice and 33 of 33 |
| the trace is the same with a RAMHASH-identical build | `ref_d`, `tour_d`, `l2_d` with `RAC3_HAND_PORTS=0 RAC3_PERF_VU0L=0 RAC3_PIPELINE=0 RAC3_SINK_THREAD=0` (the generated originals instead of the hand ports and the VU0 copies, the frames in a row, the DMA sink on the game's thread: other code, the same state) | RAM hash identical at every frame, so the traces are identical (digest), shots identical (tour_d 444 s against 288 s) |
| the trace does not depend on the picture | each tour at the defaults against the widened view (another draw frame, run twice, the journals) | the 7 pairs' traces identical. Their RAM hashes are not: the tour differs at 3 frames from 10,426 (the lens flare's read-back, MBs 1 and 6), and levels 2, 3, 20 and 31 differ from the pause menu on (MBs 6 and 7: the stored picture under the menu, widened). That is RAMHASH seeing layout where the trace sees behaviour |
| the trace sees a change | `ref_d` with a jump (cross at 3300); with one moby's height poked at 3300 | the jump: 700 frames differ from 3301 (rng, hero, mobys, audio, camera); the poke: 701 frames from 3300, the mobys group only, the pictures the same (RAMHASH: MB 29 only) |
| the guard costs nothing off | `ref_d`, `tour_d` without the trace, M26's binary against main's | 38.3 s against 37.0 s, 265.8 s against 261.5 s (within the machine's noise); RAM hash identical |
| the gate passes on main | `tools/native/gate.sh` on main after the merge | PASS on main 47ad817 (1606 s): every row as on wip/m26. The binary rebuilt after the checkout came out byte-identical (sha1 4c8208a7), and the census counted the same 5,635,886 accesses |

## Open items for M27

- **cam_type**: rac1 records the active camera's type. RAC3's counterpart (rac1 0x166e00 maps to 0x1df884 on one vote) has not been
  checked, so the field is written as -1.
- **The UI fields**: only the pause menu's cursor is recorded. The tours never move it, so the gate sees it at 0. The pause menu's
  page, the main menu, the vendor, the map and the GUI's current screen (`*(0x1d67c8)`) are not in the trace yet. A tour that
  navigates the menus would exercise them.
- **Tours that reach more code**: the trace sees only what the tours play. They walk, teleport, press circle and open the pause
  menu. rac1's tours also jump, swing, fire and use gadgets. Weapon tours (the Shock Blaster after its vendor scene) and a
  level-2-onward play script are next, ahead of the hand ports of the moby update and the weapons.
- **Sound handles**: the stop events (0x15) leave the driver's handle out. Once the sound moves to the host, handles may be worth
  mapping to the play event that started them.
- **The guard's sets**: only the trace's own ranges are guarded. M27 (the host-decided world) should add the tie / shrub / tfrag
  instance records and the world passes' outputs as ranges, census them on the tours, then trap on them once the host decides.
- **RAMHASH masks**: the option is in the gate since M28d (`--ramhash-mask packets`, goldens `scratch/native/golden_packets`);
  M28d's skinning on worker threads ended exact, so the gate still runs unmasked.
- **The oracle**: still 4 batches. Each hand port of M27 and later needs its batch (and `RAC3_PORT_CHECK` in place).
