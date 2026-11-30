# rac1 native/1.0 -> Ratchet & Clank 3 Native: survey (2026-11-27, read-only)

Sources read: rac1 `native/1.0` worktree `/home/daino/progetti/rac1-native-game-native` (tip 9fa51610, 203 commits over
main 4b03be95), its docs (roadmap, status, architecture, game-logic, oracle, performance, open-engine, decisions, history
diff vs main), the native track's design and plans in `/home/daino/progetti/rac1-scratch/native/` (DESIGN.md, SUMMARY.md,
orch/plan5/STAGE5_PLAN.md, HANDOFF.md), rac1 memory notes (milestone-1-0-native, native-1-0-orchestration,
perf-after-native); rac3 main 90e0986 docs (status, performance, port-inventory, renderer-port, architecture,
reversing/overlay_layout.md, reversing/xmatch.md) and rac3 memory notes (perf-goal, m15, m16, m23, m24, m25).
"Guess" marks anything not verified in code or docs.

---

## 0. Two corrections to the brief's premises

1. **Two separate stage numberings.** `docs/open-engine.md`'s stages 1-10 (sessions, contexts, class imports, twin run,
   sections + streaming, rails/set pieces, game worlds as sections, hero contexts, bosses) are the **custom-level track**,
   and they are **already on main** (main's open-engine.md is 1678 lines; native/1.0 changes ~12 lines of it). The
   **native track's** stages 1-10 are defined in `rac1-scratch/native/DESIGN.md` section 9 (summary in SUMMARY.md) and
   tracked on GitHub #145..#157. Commit messages "stage 2/3/4/5" are the native track's.
2. **rac3 is not "where rac1 main was".** rac1 main at the fork had ~1,600 hand-written functions and ~2,150 generated
   (DESIGN.md section 0; src/game ~324k lines now). rac3's hand-written `src/game` is 58 files / ~9k lines (render_frame,
   moby_pass, moby_draw_loop, moby_skin_shadow tail, GUI/options pages, libs, loader, crt0); everything else runs as
   generated code: 41 mkall units (core_init, core_lib, front_init, front_main, libc_string, 34 levels) + VU units +
   the level map = 66 files, **1.5 GB of generated C++** in `assets/generated/src`. rac3 is earlier than rac1 main, and
   its "stage 4" (retire generated class code) is much larger than rac1's was.

---

## 1. What native/1.0 is

Goal (#145, memory milestone-1-0-native, DESIGN.md section 0): version 1.0 = no translated code generated from the disc,
no emulated PS2 memory, typed SDK; "Original" preset reproduces 0.x frame for frame on behaviour.

### The native track's stages (DESIGN.md section 9) and their real state

| Stage | Plan | State on native/1.0 (9fa51610) |
|---|---|---|
| 1 | Behaviour trace harness + golden baselines | **done**: `src/host/behav_trace.{h,cpp}` (R1BT v1, `RAC1_BEHAV_TRACE`), `tools/behav_trace/{run_tours.py,verify_trace.py}`, `RAC1_SECTION_SYNC` deterministic streaming (c63732b1, 59833581) |
| 2 | Unify per-level variants: hero, cameras, UI, sky/water | **done** (2a..2d, 7ac8478e): hero controllers unified across builds, novalis/kerwan cameras, credits/end menu/galmap/HUD bits, sky/ocean/water hand-ported |
| 3 | Hand-port weapons, gadgets, vendor (asm units) | **done** (3a..3e, f9dfb088); asm2fn translator removed |
| 4 | Hand-port all planet class code; delete codegen | **done for class code** (3cac6be3 "no level has generated class code left"; 29843c7e codegen tooling of level units removed). Method: "families" (shared ports serving every level that carries the same code: 276 `src/game/ovl/shared_*` files), then per-level R tasks (generated copies of hand-written functions removed) and P tasks (each planet's own code). **Slip:** 22 generated *drawing* files remain (`moby_skin`, `moby_shadows_asm`, `world_cull`, `world_lighting` via asm2cpp; 18 VU micro translations `moby_vu0/1*`, `world_vu1_*`, `world_light_vu0*`), so `tools/codegen/` still exists; they move to stage 8 (docs/architecture.md "The generated code", docs/game-logic.md) |
| 5 | Native level cache, collision, paths/volumes | **mid-way** (STAGE5_PLAN.md, plan5/l3/PLAN.md): done = G0 bridge guard (`src/game/bridge/guard.*`, `RAC1_BRIDGE_GUARD=census|trap|spr`), C1 collision module (`src/game/collision/`), C2a-c collision off the scratchpad, C3 native collision scene (`collision_scene.*`, `RAC1_COLL_SCENE=native` default), C4 typed hit facade everywhere, C6 collision results native only (`collision_state.*`, `RAC1_COLL_STATE=native`), K1 one asset root (`RAC1_ASSETS`, `--setup --output-dir`), K2 level cache container R1LC (`src/formats/level_cache.*`), K3 static overlay tables in the cache, L1 `lvd::` facade (`src/game/level/level_data.h`), L2 native `LevelRegistry` (`level_registry.*`, `RAC1_LD_VERIFY`), L4 levels' readers on `lvd::`, LD1..LD3 (records know EE addresses, run-time writers write the native record, zone / camera-volume grids from host copies `RAC1_LD_GRIDS=native`). Open: LD4..LD10 (typed readers, the flip), Z2, K1b, K5, F. **Decision 10 (2026-11-26):** for level data stage 5 ends at "no game code reads the records' EE words"; the EE image stays as a mirror until stages 7 / 10 |
| 6 | Native saves (.r1s + PCSX2 converter), sound, cameras, hero, weapons state | plan only |
| 7 | Native MobyPool / ClassRegistry / Pvars, real fn pointers, open engine without CTX_TAG / session heap | plan only |
| 8 | Native renderer inputs (RenderSnapshot: moby/world/fx draw lists), delete ee_journal, ee_copy, asm2cpp, vu:* | plan only |
| 9 | Native 2D (UiDrawList), delete runtime/gs, runtime/vu | plan only |
| 10 | SDK 1.0 (typed, ABI >= 20 per decision 6), IEEE-754 floats + safe_div, delete ee_memory / ovl_reloc / ps2_fpu | plan only |

### What "native" means today on native/1.0

- **Native:** all game logic is hand-written C++ (no MIPS transliteration of game logic); collision geometry, collision
  results and grids are host structures; the level registry is native (EE image kept as a projection/mirror).
- **Still generated (22 files):** skinning, drop shadows, world cull, world lighting, VU1/VU0 microprograms (drawing only).
- **Still EE-shaped:** the hand ports keep *game state in EE memory at its original addresses*, read with `lw/lwu/sw/
  lwc1...` (`src/game/ovl/ovl_common.h`) through `OV()`/`OVF()` relocation (`src/game/ovl/ovl_reloc.h`, per-level maps in
  `assets/generated/overlay_map/`, region tables `data/regions/`): mobys are 0x100-byte EE records, pvars, the player block
  0x13f350, cameras, HUD, sound pools, saves. The scratchpad is still used by posing. The renderer still harvests from EE
  DMA chains (`mrp_scene.cpp`, `mrp_chain.cpp`), uses the EE journal / `ee_copy` for the widened view and LOD, and the GS
  memory model for the 2D (`mrp_2d.cpp`). `ps2_fpu` rounding (toward zero) is kept until stage 10.
- Counts (evidence): `lvd::` accessors are `lw(OV(0x1600e8))`-style on Veldin's addresses; `level_registry.cpp` 21 `OV(`,
  62 EE accessors; `collision_scene.cpp` and `level_grids.cpp` 0 (host builders); `mrp_scene.cpp` 12 `OV(`, 30 accessors.
- **No measured performance gain** from the native track: rac1 memory perf-after-native says no perf work until 1.0 is
  native; the gain is expected after (generated code + helpers were 30-43 % of main-thread CPU, rac1 docs/performance.md).

### Testing method (the gate per wave, orch/COMMON.md, orch/w0/gate_w<n>.sh)

1. **Oracle** (`tests/oracle/`, docs/oracle.md): the original function runs in the R5900 interpreter
   (`runtime/ee/ee_interpreter.cpp`) and the port on the same memory; all 32 MB RAM + scratchpad + return value must match
   word for word; states from the disc's laid-out level, from RAM dumps (`RAC1_RAMDUMP`, kept in `~/progetti/rac1-dumps`),
   or VU captures. Batches numbered up to ~540. Mutation checks (break the port, see the batch fail), coverage switches
   (`ORACLE_COVER_EE`, `ORACLE_WATCH`), scoped scratch ignores for collision.
2. **9 golden behaviour tours** (`run_tours.py` / `verify_trace.py`): boot, the 19 planets, two mods; byte-identical traces
   (layout-independent: hero, mobys, camera, RNG, UI, audio events).
3. **Reference screenshots** (shots.sh; md5s depend on the GPU), clean build, full regeneration identical, a
   no-stale-hook check (`check_hooks.py`).
4. **Switch check modes** for each native structure (`RAC1_COLL_SCENE_CHECK`, `RAC1_LD_VERIFY=1`, `RAC1_CACHE_VERIFY=1`,
   guard census/trap), each keeping the EE path selectable (`=ee`) until the stage's clean-up.
5. **PAL play test**: before/after memory comparisons on both PAL discs per wave (found what the oracle missed).
6. Open-engine equivalence tests: the **twin run** (`RAC1_SESSION_TWIN`, `tools/twin_compare.py`: an imported class on
   Veldin vs itself on its own level), `section_spawn_placements` equivalence test, arena switch tests (`RAC1_MOD_TEST`).
Orchestration: integration worktree + w1..w8 workers, Opus agents never commit, waves gated then pushed
(memory native-1-0-orchestration).

---

## 2. Engine layering in native/1.0 (by evidence)

### Game-independent now (no RAC1 address; reusable as-is or nearly)

| Piece | Files | Note |
|---|---|---|
| Platform | `src/platform/` (posix, win32) | |
| IO | `src/io/` (mapped files, byte readers) | rac3's copy: 4 lines differ |
| Jobs | `src/jobs/job_pool.*` | rac3: ~8 lines differ |
| Profiler | `src/profiler/host_profiler.*` | rac3 diverged ~130 lines |
| Vulkan device | `runtime/vk/vk_context.*` | rac3: ~51 lines differ (RT off, read_image_region) |
| Coroutine, timer, VU native helpers, SIF | `runtime/ee/ee_thread`, `ee_timer`, `runtime/vu/vu_native*.h`, `runtime/sif/` | near-identical in rac3 |
| R5900 + VU interpreters | `runtime/ee/ee_interpreter.*`, `runtime/vu/vu_interpreter.*` | the oracle's engine; rac1's VU interpreter 3x larger now |
| Host devices | `src/host/{dualsense,rumble,vk_safety,host_input,audio_limiter}` | rac3 copies 0-48 lines differ |
| Bridge guard | `src/game/bridge/guard.*`, `tools/bridge/` | 1 `OV(` |
| Behaviour-trace *format and verifier* | R1BT format, `tools/behav_trace/verify_trace.py`, `run_tours.py` | the recorder `behav_trace.cpp` reads RAC1 records (8 `OV(`, 42 accessors): per game |
| Level cache container | `src/formats/level_cache.*` (R1LC), `src/game/level/level_cache_load.*` | chunk names per game |
| Native structure builders | `collision_scene.cpp`, `level_grids.cpp` | no addresses, but they parse RC1's collision / grid layouts (per game format) |
| Renderer backends and shader plumbing | `shader_manager`, `mrp_tfrag_gpu`, GL/VK/Metal backends, MRP world/moby renderers' GPU side | the GPU side is generic; the *inputs* (mrp_scene, mrp_world_static, mrp_moby_renderer harvest) read RAC1 EE addresses |
| Third party | 989snd (OpenGOAL), glad, gamecontrollerdb | |

### RAC1-specific (address- or layout-bound)

- `src/game/ovl/` (1,035 files, ~242k lines): engine ports and class ports at Veldin's addresses through `OV()`;
  `shared_*` (276), planet-prefixed files, `variants.h` (`on_kalebo()` ...), hero, camera, HUD, menus, weapons.
- `src/game/boot/`, `src/game/lib/` (RC1's SDK libs as linked), `src/game/math/`.
- `src/game/level/level_data.h` (`lvd::`: interface reusable, Veldin addresses inside), `level_registry.*`
  (RC1 gameplay file layout + EE addresses), `src/game/collision/collide_*.cpp` (RC1 routines; collision_state's 9 `OV(`).
- `src/game/enhance/` (24k lines): PC options plus the open engine (session, sections, section_world, context, pool,
  twin, class_profiles, setpieces, leveldata.cpp) built on the EE layout (session heap 0x04000000, `CTX_TAG`).
- `src/game/render/` inputs: `mrp_scene` (DMA-chain harvest), `mrp_world_static` (32 `OV(`), `mrp_moby_renderer`,
  `mrp_pose_memo`, `mrp_lod`, `mrp_2d` (GS memory), `mrp_fx`.
- `src/formats/`: RC1 formats (level_core, level_gameplay, level_collision, tie/shrub/sky/moby models, scene_wad,
  overlay_tables, ratchet_executable). RAC3's containers/core/moby/tie are **Going Commando-shaped**: rac3 already took
  rac2-native-game's decoders (`docs/renderer-port.md` "Assets"). A shared formats layer = RC1-shaped + GC/UYA-shaped.
- `runtime/kernel/ee_memory`, `ee_journal`, `ee_copy`, `runtime/gs`, `runtime/vu` programs registry: game-neutral in
  principle (PS2 hardware) but bound to how each port drives them; rac3's copies diverged a lot (ee_memory 356 changed lines,
  gs_emu 1391, vu_interpreter 1192, snd989_iop 417, normalised for rac1/rac3 renames). rac3 also has its own kernel layer
  (`runtime/kernel/ee_kernel`, `ee_hw`, `ee_callback`, `runtime/iop/iop_modules`): RAC3 runs its real boot loader, crt0,
  `_InitSys` and the IOP module sends; rac1 stands in for them (`bootstrap.cpp`).
- `tools/overlay_match/`, `tools/codegen/` (rac1's retired mips2cpp path; rac3 has its own diverged generator with
  level_image / level_unit / level_map).

---

## 3. RAC3 against each layer

Facts that set the frame (rac3 docs/reversing): RAC3 is built as RC1 is: **each level is the whole engine relinked with
its own code** (boot module 96 % a subset of level 1's engine; level 1 -> level 2 83 % of functions shared), so rac1's
decision 8 (each level on its own code, ports relocated by per-level address maps) applies as is; rac3's `LV()` +
`tools/codegen/level_map.py` is rac1's `OV()` + `overlay_match`. Cross-game map (`tools/xmatch/xmatch.py`, xmatch.md):
1,571 pairs; **1,036 / 1,953 rac1 hand-ported functions (53 %) have a RAC3 counterpart, 772 high confidence**; strong for
libs (65/71), world passes (20/22), camera (102/126), level setup/change (43/56), particles, moby pass/skin/shadows;
weak for the hero (23/61, rewritten), menus (25/148, new), weapons (RAC3's arsenal is another: ~0), levels' own code (no
counterpart expected). Moby record: +0x50..+0x7c moved down 0x10 (update fn +0x74 -> +0x64), +0xa4/+0xa6 -> +0xa8/+0xaa,
+0x94 -> +0x98. Player block 0x13f350 -> 0x1a4be0; hero state 0x1413d4 -> 0x1a71a4.

| Layer | Verdict for rac3 |
|---|---|
| Platform, IO, jobs, vk_context, coroutine, SIF, host devices | **reuse as-is** (already copied; differences are renames and small additions) |
| Profiler, sampler, dev menu frame | reuse; menus' state addresses per game (rac3's dev menu already on RAC3 addresses) |
| R5900/VU interpreters, oracle harness | **reuse**, take rac1's newer interpreter; batches are per game (rac3 has 4 batches + the in-place `RAC3_PORT_CHECK`). rac1 had in-process hand-vs-transliteration checks per routine (`RAC1_WORLD_CULL_FAST=2`, `RAC1_PERF_MOBY_DRAW=2`, `RAC1_DROP_SHADOWS_FAST=2`, `RAC1_PERF_POSE_MEMO=2`) and loses them as code is retired; rac3 still has the generated original in-process for *every* function, so the in-place check scales to all of its stage 4 |
| Behaviour trace + tours + verify | **adapt**: format + verifier reusable; recorder fields at RAC3 addresses (player 0x1a4be0, moby list, camera 0x1e2a40 ...); rac3's tours = reference run + tour + level warps |
| Bridge guard | **reuse** (ee_memory hook points must be re-applied to rac3's diverged ee_memory) |
| Level cache container (R1LC), asset root | **reuse** the container; chunks per game |
| Renderer GPU side (MRP world/tfrag/moby renderers, lighting, Vulkan) | already ported from rac1 main (M4-M7, M12-M14, M23) but a **subset**: rac3 `mrp_moby_renderer.cpp` 346 lines vs rac1 4,316 (no GPU skinning), `mrp_world_renderer` 2,354 vs 6,399, `mrp_lighting` 2,139 vs 6,301. **Adapt by porting rac1 main's missing parts** |
| Renderer inputs (direct world, pose observers, mrp_scene) | **adapt**: RAC3's tie format is its own (tie pass 0x4af6d0, cull 0x4afa28), shrub A differs, mobys GC vertex layout |
| Collision module, collision scene, results facade | **adapt** the design and API (`collision.h` facade, `collision_state`, `collision_scene` builder); routines via xmatch; RAC3's collision format: *guess* GC-shaped, needs reversing |
| Level data (`lvd::`, LevelRegistry, grids) | **adapt**: keep the typed API, RAC3 tables behind it (RAC3 addresses, GC/UYA gameplay file) |
| Engine game code (moby pass, update loop, camera, world culls, pose, particles, level setup/change) | **adapt** rac1's hand ports per xmatch pair (field offsets table above), install as shared ports on every level through `LV()`, prove with `RAC3_PORT_CHECK` + oracle |
| Hero, weapons, menus, HUD, vendor | mostly **RAC3 builds its own** (rac1's give structure and methods: unify variants first, stage 2 style) |
| Class code of 34 levels (+ multiplayer program I5BOOTN.ELF, its own core) | **RAC3 builds its own**, rac1's stage-4 method (families first, then per level); far larger than rac1's (level 1 alone 4,790 functions) |
| Open engine (sessions, sections, worlds, twin) | **later**: concept reusable; implementation bound to rac1's EE layout; wait for rac1 stage 7 (native MobyPool / ClassRegistry) |
| Formats | **RAC3 builds its own**, from rac2-native-game's GC decoders (already the base) plus RAC3 deltas |

How far rac3 diverged from rac1: leaf libs barely; runtime noticeably (own kernel/IOP layer, GS replica still in the
frame on the DMA sink thread, VU interpreter older); renderer heavily (a subset adapted to RAC3 inputs, chain-driven
world and CPU-skinned mobys); game code not comparable (rac3 almost entirely generated). rac3 has its own widened-view
machinery (`src/render/view_widen.cpp`: the *double run* of the whole draw frame, journals as pages, picture merges).

---

## 4. Architecture: one shared engine vs copying native/1.0

- **Copy native/1.0 into rac3 wholesale: no.** about two thirds of its lines (`src/game/ovl` alone ~242k of ~380k in src/ + runtime/) are RAC1 game code bound to Veldin's addresses and
  RC1 classes; rac3 would carry a second copy of everything and every rac1 fix would need a manual port.
- **Submodule native/1.0 (or a shared repo) for the engine now: no.** native/1.0 is not layered yet (the engine and the game
  are the same `src/game/ovl` tree, both `lw(OV(...))`), it moves daily under an 8-worktree orchestration, and its
  "engine" proper (moby system, renderer inputs, open engine) only becomes game-independent at native stages 7-8.
- **Recommended: staged convergence.**
  1. **Now, a neutral leaf library pinned by commit.** Create a small shared tree (e.g. a `rac-engine` repo, consumed with
     git subtree or CMake FetchContent pinned to a commit; a submodule works too) holding only what is already
     game-independent: platform, io, jobs, profiler, vk_context, host devices, coroutine/timer, the interpreters, the bridge
     guard, the R1LC container (renamed neutral), the behaviour-trace format + verify/tours tools. Per-game configuration
     by a tiny header (namespace alias, env-var prefix `RAC1_`/`RAC3_`, game id). **rac3 consumes it first**; rac1 stays
     untouched and adopts it only at a quiet point (after a native/1.0 wave is pushed, or after 1.0 merges to main), as one
     gated change (oracle + 9 tours byte-identical + shots) that Daino approves.
  2. **The seam for forward/backward compatibility = the typed facades.** Build rac3's facades with the *same API* as
     rac1's (`lvd::` paths/volumes/cameras/rails/grids, the collision hit facade and `CollisionScene`, `MobyView`/`HeroView`
     when rac1 stage 7 defines them), per-game tables behind them (RAC3 addresses, GC/UYA layouts). Code above the facades
     can then move into the shared engine later without rewrites.
  3. **Game code by copy-and-adapt**, file by file from a pinned native/1.0 commit, via xmatch pairs (record the rac1
     commit and function in each `// orig:` neighbourhood or a port table), keeping native/1.0's file names and module split
     (`src/game/collision/`, `src/game/level/`, `shared_*`) so a later merge into the shared engine is mechanical.
  4. **Later (after rac1 stages 7-8)**: the engine proper (MobyPool, ClassRegistry, RenderSnapshot renderer, open engine)
     moves into the shared repo, with a **game-description layer** per game: record layouts, class tables, format decoders,
     per-level address maps for code still EE-shaped. rac2-native-game (another codebase, a recompiler; its decoders
     already feed rac3) and Deadlocked join through that layer.
- What to do first so RAC1 isn't destabilized: no writes to any rac1 checkout or branch from rac3 work; consume rac1 code
  read-only from pinned commits; the shared repo is populated *from* rac1, never pushed *into* rac1 until the gated
  adoption; keep env-var prefixes and namespaces per game so nothing collides.

---

## 5. A first plan for rac3 (performance first, on the native/1.0 method)

Where rac3's time goes (docs/performance.md M25; level 1 widened Enhanced 1920x1080, ~23 ms game thread): moby pass both
runs ~38 % (skinning 16 %, moby/drop shadows 12 %, pose 7.5 %, draw loop 3 %), packet kick ~19 %, world passes ~12 %,
game update 0x4b5368 7 %, IOP sound ~2 %. Per draw frame: moby 3.9 + 3.9 ms, tie 0.9 + 0.9, shrub 0.6 + 0.6, sky/tfrag
0.3 each; whole double run 17.5 ms. Defaults (4:3) level 1 ~7 ms already fit. GPU: 20.7 ms busy at 1080p Enhanced on the
Radeon 890M (Vulkan) = a floor independent of the CPU work.

**Key point:** the items that give rac3 performance soonest are **rac1 main's 0.x renderer work** (verified on main:
`src/game/render/mrp_world_static.cpp`, `RAC1_PERF_DIRECT_WORLD` in mrp_world_scene/renderer/lod, `mrp_pose_memo.cpp`,
`g_moby_mrp_skip` in `moby_pass.h`, GPU skinning in rendering.md), not native/1.0's stages. native/1.0 gives rac3 the
**method** (behaviour trace + tours, bridge guard, facades, shared family ports, retiring generated code) and, later, the
large win of removing generated-code overhead (rac1: 30-43 % of main-thread CPU was generated code + helpers).

**Single source:** native/1.0 branched from main and merges dev (7f2cc50a, c080bd22), so it *contains* main's renderer
work (direct world, pose memo, `g_moby_mrp_skip`, GPU skinning). M27-M29 can be taken from the same pinned native/1.0
commit as everything else.

**Order is a decision for Daino.** This plan is performance-first, which inverts his rac1 rule (perf-after-native: no
perf work until the code is native). Defensible here because rac3 is unplayable and M27-M29 are host renderer code that
survives the native work (it is not tuning of generated code). The alternative: native-track milestones first (stage-2/4
style shared ports retiring generated code), accepting an unplayable widened view for longer; M26 is first either way.

**Dependency (M25's own finding):** rac1's second-run approach saves nothing in rac3 until *both* the host-decided world
(M27) and skinning off the game thread (M28) exist; M27 and M28 are partly enablers whose widened-view savings appear in
M29. Effects below are **estimates** from M25's numbers, not measurements.

### M26: verification base (behaviour trace, tours, guard)
- Port `behav_trace` (recorder on RAC3 addresses: player 0x1a4be0, hero state 0x1a71a4, moby list, camera, RNG, GUI state,
  sound events), `verify_trace.py`, `run_tours.py` (reference run, tour to 20,000, level warps 2..36), the bridge guard on
  rac3's ee_memory; capture golden traces from main's binary.
- Why first: rac3 gates on RAMHASH every frame + 4 oracle batches + `RAC3_PORT_CHECK`; RAMHASH breaks as soon as packets
  or state leave EE (GPU skinning already changes the packet ring, as rac1 saw).
- Perf: none. Proof: two runs of the same binary give identical traces on every tour; traces agree with RAMHASH-identical
  builds; guard census on the tours.

### M27: the host decides the world (rac1 main's direct world)
- Port `mrp_world_static` / `tfrag_decide` / the direct world to RAC3's tie/shrub/tfrag records (tie cull 0x4afa28 and
  instance records to reverse/port; shrub A's one-instruction difference), so the picture's world needs no world passes.
- Perf (estimate): on its own little (the double run still runs both world passes for the game's state); it lets M29's
  wide picture skip its world passes, ~1.8 ms per widened frame (tie 0.9 + shrub 0.6 + tfrag 0.3) plus part of the packet
  kick's world capture: counted under M29.
- Proof: RAMHASH identical (game state unchanged); pictures identical to the widened passes' (shots md5 + per-draw
  comparison mode `=2`, as rac1's `RAC1_PERF_DIRECT_WORLD=2`).

#### M27 status (2026-11-28): stopped before code, the facts below; Part 0's baseline changed the priorities

Read: rac1 `native/1.0` b5a4274f (read only). `mrp_world_static.{h,cpp}` and `mrp_world_scene.cpp` are the same blobs on rac1's
main 4b03be95, dev d2bc423e and native/1.0 b5a4274f (`mrp_world_static.cpp` 038eef3b, last changed on the PC side by 043d78ad,
2026-11-10; only `port/wiiu` has newer, Wii U-specific versions; `mrp_world_renderer.cpp` differs on native/1.0 by its stage-4 clean-ups
only). No newer MRP world work is committed on any rac1 branch or worktree. So the version to port would be native/1.0 b5a4274f.

Why M27 as planned cannot meet its proof, and what an exact version costs:

1. **rac1's host decisions are not the passes' decisions bit for bit.** `static_frame_build` / `instance_rows` compute the rows,
   the culls and the fades in the host's IEEE floats (not the VU's rounding toward zero, not the passes' order of operations);
   `RAC1_MRPW_STATIC_CHECK` compares rows with a relative tolerance of 1e-4, and rac1's performance.md says its decisions at 4:3
   "name the game's instances, LODs and tfrags every time, but a shrub's fade differs by one in 677 draws of 4.5 million and one
   far-variant stream of 141,489 on Gaspar: close, not the same". rac1's `RAC1_PERF_DIRECT_WORLD=2` "0 differing frames" compares
   the direct world with the walker, both already drawing the host's decisions: rac1 never proved the host's widened world pixel for
   pixel against the passes' shadow runs (it replaced them). Ported as is, M27 fails its proof (shots md5 identical to RAC3's
   current widened passes); with the tolerance it changes Original's widened picture, which the rules forbid.
2. **RAC3's tie pass is its own and runs VU0 micro programs per instance.** The tie pass 0x4af6d0 uploads VU0 code (two VIF0
   sends) and its cull tree calls VU0 micro programs: 0x4b0990 issues VCALLMS 0x2a, 0x0, 0x94, 0x54 (six calls). xmatch: the tie cull
   0x4afa28 maps to rac1's `world_tie_cull` at medium confidence only (0.55, by order); 0x4b0990, 0x4b1d60, 0x4b2aa0, 0x4b1280 have
   no rac1 counterpart; the tie draws carry RAC3's own instance qwords (`tie_trace.h`: rows, morph and alpha, fog, colours, the Q
   found, the culling's bits, lists the game writes anew). The shrub and tfrag culls do map (0x4a2200 -> `world_shrub_cull` 0.95,
   0x4adc98 -> `world_tfrag_cull` 0.99, high), but rac1's host copies of them are the inexact ones of point 1.
3. **An exact host world is a hand port of the three passes' decisions.** The functions reachable from the passes in level 1's
   generated unit: tie 16 functions, ~4,600 generated lines (one per MIPS instruction); shrub 5, ~2,150; tfrag 10, ~2,000: ~8,800
   lines, with the VU0 programs' calls (on their generated ports, `vu0_set_c9` / `vu0_set_d4`) and the VU0 macro operations in the
   VU's arithmetic (`vu0l_ops.h`), statement for statement where floats are made, so the rows come out the same bits. That is rac1's
   exact hand-written culls (`world_cull_{tfrag,tie,shrub}.cpp`, native/1.0, checked by `RAC1_WORLD_CULL_FAST=2`) done for RAC3,
   i.e. M30's kind of work for the world passes, not a port of `mrp_world_static`.
4. **It gains nothing until M29**: the double run still runs every world pass twice (the game's run for its state, the picture's
   run's chain until the renderer takes the host's draws and M29 drops the run). The saving M29 could take is ~1.8 ms a widened
   frame on level 1 (less the host's own cost).

Part 0 (performance.md "M27's baseline") also showed that the world passes are not what holds "playable" back:

- Level 1 Original reaches 60 at 4:3 (12 to 15 ms) and is at the limit widened (16 to 21 ms, the game thread); its GPU fits (13 ms).
- Enhanced is GPU-bound (20 ms at 4:3, 23 to 25 widened): the GPU's own stages are the work there, not the CPU's.
- **Levels 2, 4, 14 and 17 are held at 17 to 27 frames a second, in every setting, by VU1 micro programs with no port, run on the
  VU interpreter on the DMA sink's thread (30 to 51 ms a frame; two micro images at start 0x000). The same log line is in levels 5,
  9, 12, 18, 19, 20, 22 and 29's logs: their cost still to measure.**

Proposed order instead (for Daino):

1. **Port the unported VU1 programs** (start 0x000: `b4806dac8d192647` on levels 4 and 17, `9af450868eac942e` on level 2; check
   each level's images first). Through
   `gen_world_vu.py` this is a regeneration (the fingerprint); a build-time generator outside `tools/codegen/` as M25's VU0 copies
   may avoid it (to verify). Proof: `RAC3_VU_SELFCHECK=1` (each start also on the interpreter), RAMHASH, shots, the gate.
2. **The GPU's stages measured** (per-pass Vulkan timestamps in the world renderer, the lighting, the occlusion): Enhanced's limit.
3. **Level 1 widened's game thread**: M28 (skinning off the game thread) helps on its own, at 4:3 and widened; then decide between an
   exact host world (point 3: hand ports of the passes, with their `=2` check against the generated passes) plus M29, or other
   game-thread work (the packet kick off the thread, M30's hand ports).

#### M28a status (2026-11-28): points 1 and 2 done

- **Point 1**: the census of every story level found one program, not two: the core's set at 0x116078 (0x1d6 instructions,
  `543aeb367bbe1acd`; both micro images are it), on levels 2, 4, 5, 9, 12, 14, 17, 18, 19, 20, 22 and 29. Ported at build time by
  `tools/vu1local/gen_vu1l.py` (tools/codegen's translators imported as they are; no regeneration, the fingerprint unchanged, no
  level unit rebuilt). Proved by its own check (`RAC3_VU1L_CHECK`: 6,798 starts, 0 differ; a mutated port caught), RAMHASH and the
  trace identical on the 24 runs of the 12 levels (defaults and widened), shots identical on 23 of 24 (level 4 widened: a 1-level
  difference at one pixel in some runs, performance.md "M28a"), and the gate. Levels 2, 4, 14 and 17 go from 21-31 to 38-72
  frames a second (Original 4:3 58-72). The VU interpreter has no EFU (P register): this program's ESADD / ESUM / MFP do nothing on
  main and in the port alike; the PS2's results would change its picture (a decision of its own).
- **Point 2**: six GPU stages in the profiler (shadow maps, world, mobys, effects, lighting post, ambient particles). Enhanced's
  GPU on level 1 at 4:3 is mostly the shadow maps' casters (7.9 ms) and the world (7.3 ms) of 20.6.
- The next limit on those levels after the port: the main thread's drawing (CPU 11-21 ms a frame), then the GPU with Enhanced.

### M28: moby skinning off the game thread (GPU skinning from the poses)
- Port rac1 main's GPU skinning (moby vertex shader = VU0 skinning + VU1 program; `g_moby_mrp_skip` to skip the VU0
  skinning), or as a first step the CPU reference on the moby scene's worker; bit for bit the reference's output.
- Perf (estimate): real on its own at 4:3 and widened: skinning ~16 % of ~23 ms = ~3.5 ms widened (both runs), its 4:3
  share at the defaults; less DMA sink work. Also what makes M29's moby shadow run cheap.
- Proof: behaviour traces identical (RAMHASH differs only in the packet ring / scratch pages, listed); skinned vertices
  GPU readback vs CPU reference (`=2` check mode); pictures within the M23-style threshold.

#### M28 status (M28d, 2026-11-29): the CPU reference on worker threads; GPU skinning not exact

- **Route**: rac1's GPU skinning (its moby vertex shader from the poses, `g_moby_mrp_skip` skipping the VU0 skinning) is checked
  in rac1 with tolerances (X / Y within 1, Z within 1 / 1024, S / T / Q 1e-5 relative); RAC3's reference rounds toward zero with
  FTZ / DAZ, takes a correctly rounded square root and division, and the walker reads the chain's CPU vertices: not exact on a
  GPU without emulating each operation. Taken: the same CPU reference on two worker threads inside the skinning loop 0x43e998
  (performance.md "M28d"), the writes made at the loop's end in the records' order.
- **What stays identical**: everything: behaviour traces, the pictures, VU0, the scratchpad and EE RAM at every frame, unmasked
  (the vertex cache, the poses' scratch too, written back around the poses' writes by sentinel words). The check
  `RAC3_PERF_SKIN_THREAD=2`: 0 differences. The gate's `--ramhash-mask packets` (goldens `scratch/native/golden_packets`) was added
  on the way and is not needed.
- **Gate and timing**: the gate PASS (unmasked, 2dc1b17). Level 1 widened, on a loaded machine: Enhanced's game thread 28.5-28.9 -> 24.8-25.1
  ms; Original's 0.7 to 5.6 ms less in five of seven interleaved pairs, more in two; levels 2, 4, 14, 17 within the noise. The estimate (~3.5 ms widened) is not reached: the
  shadow-mesh records (about four a loop) stay in place and the loop's writes cost ~0.5 ms; and the jobs on the game's thread
  (`RAC3_PERF_SKIN_THREADS=0`) measured about as fast on the loaded machine.
- **Left of M28**: the records with a shadow mesh (about four a loop on level 1, mid-loop) run in place and make the game's thread
  wait for the loop's pending records; the poses (0x439e00) stay on the game's thread (rac1's hand-ported, SIMD `moby_joints`
  is the exact next step: M30); M29's moby-only shadow run would now skin off the thread too.

### M29: one draw frame + a moby-only shadow run (rac1's widened view)
- Replace the double run of the whole draw frame (`view_widen.cpp`) by rac1's: the game's own draw frame once, the moby
  pass / effects / lists / sky re-run as journaled shadows for the wide picture, pose memo (`mrp_pose_memo`) and records
  memo for the second pass.
- Perf (estimate): with M27 + M28 the wide picture's run is the moby pass without skinning, effects, lists and sky, no
  world passes; the widened game thread from ~23 ms toward ~12-15 ms (guess), plus less journal / picture / merge work.
- **Risk to beat: M15.** rac3's own single run (`RAC3_VIEW_RUNS=1`, M15) was exact except packet-buffer bytes and *slower*
  (tour 337 s single vs 316 s double), because it re-ran every step of the draw frame twice. This attempt differs: rac1's
  shape re-runs only the moby pass / effects / lists / sky, and only after M27 (no world passes in the re-run) and M28 (no
  skinning in it). If those two are not in, M29 should not start.
- Proof: RAMHASH identical every frame vs the double run **outside the packet buffers** (M15's "packets" mask: MB7 /
  the level packet buffers' far end differed there); behaviour traces identical; pictures identical (single == double).

### M30: engine hot routines by hand, as shared ports on every level
- rac1's hand ports via xmatch, stage-4 "families" method: pose 0x439e00 (rac1 `moby_joints` with SIMD), moby shadows
  0x437b48 / drop shadows 0x4a0830 / clipping, world culls, the moby update loop 0x45b2b8, mobys_in_sphere; installed under
  level 1's address and mapped through `LV()` to all 34 levels (no regeneration).
- Perf (estimate): the remaining generated-code form of those routines (the VU0 copies already took cop2_fmac); a few ms
  widened; helps every level, not only level 1 (M25's copies are level 1 only).
- Proof: `RAC3_PORT_CHECK` (hand vs generated in place, every call or one in n) on all levels, oracle batches, RAMHASH
  identical, traces identical.

#### M30a status (2026-11-29): the pose by hand on all 34 levels; the shadows and the pose memo sized

- **Done**: the pose 0x439e00 (rac1's `moby_joints_pose`) by hand, `src/perf/pose_hand.cpp` (performance.md "M30a"): its hot
  loops on SIMD locals, the routine's registers and memory as it leaves them. It reads no level address and is the same on every
  level (the generated bodies compared, `scratch/m30a/tools/same_fn.py`; at run time its words hashed, jumps made offsets): one
  port on all 34 levels. `RAC3_PERF_POSE_HAND=0` as before, `=2` the generated function and the port compared in place: 0
  differences on every level. No oracle batch: the oracle's interpreter has no DMA and no level image (the pose's toSPR
  transfers and sentinel waits).
- **Sized, left (M30b)**: the moby / drop shadows are 27 functions (~3,500 generated lines) under the two hook points 0x437b48 /
  0x4a0830, partly matching rac1's (0x4a0830 0.51, ten callees with none); each the same on every level but for the map's
  addresses. Cheaper first steps: the three hot leaves (0x43c028, 0x4a1340, 0x4a12a8, 6 % of level 1's game thread) by hand
  inside M25's build-time copies; M25's copies per level with the map's addresses (also the other levels' `cop2_fmac`, 22 % of
  level 4's game thread).
- **Not taken**: rac1's pose memo replays only the joint matrices because rac1's MRP skips the CPU skinning; RAC3's skinning reads
  the pose's whole state, so a hit must replay everything it writes; ~0.4 ms at best on level 1 widened after the port. Worth it
  with M29.
- **M28d's open items**: the shadow-mesh records still run in place (not changed); the skin workers stay the default
  (`RAC3_PERF_SKIN_THREADS=0` measured slower widened Original at load 8-9.5, about even Enhanced widened).

#### M30b status (2026-11-29): M25's VU0 copies on every level; the shadows' four leaves on local registers

- **Done**: M25's build-time copies made for all 34 levels from each level's own unit (the roots through the level's map, checked
  against the unit's hook call sites; `rac3_vu0l`, no level unit rebuilt); the moby / drop shadows' leaves 0x43c028, 0x43cf90,
  0x4a1340, 0x4a12a8 in those copies on a local register file (`src/perf/vu0r.h`, the generated statements as they are). Exact:
  `RAC3_PERF_VU0L=2` 0 differences on every level where the roots run, RAM every frame and shots as main's, the gate PASS
  (performance.md "M30b").
- **Measured**: the out-of-line VU0 operations went from 18-25 % of levels 2-17's game thread to ~4 %, the passes barely faster:
  in the copies VU0's registers are a global every store may alias, so an inline operation costs about what the call did. What is
  left in those routines is the generated code's own form (the accessors, the 128-bit GPRs, the copy's registers in memory), which
  only a port organised by what the routine does removes (rac1's culls, drop shadows: M30's hand ports). The local-register
  rewrite helps hot thin loops (the shadows' leaves) and hurts large functions (the shrub / tfrag culls: slower, left as copied).
- **Next**: the world passes' culls by hand (tie 0x4afa28, shrub 0x4a2200, tfrag 0x4adc98: 7-12 % each of levels 2-17's game
  thread, the same code on every level but for the map's addresses), with the `=2` check against the generated function; they are
  also M27 point 3's exact host world, which M29 needs.

#### M29a status (2026-11-29): the shrub and tfrag culls by hand on every level; the tie's sized

- **Done**: the shrub cull 0x4a2200 and the tfrag cull 0x4adc98 by hand on all 34 levels (performance.md "M29a"), each installed at
  its pass's hook (0x4a2198 / 0x4adbc0: the culls are direct calls of their passes), the pass's own statements by hand and its other
  callees as the level's generated functions; the EE's registers (128 bits), memory and VU0 state as the routine leaves them; every
  level address through `LV()`; the routine's words hashed per level with the relink's immediates masked (lui-built and gp-relative
  bases): all 34 level 1's. `RAC3_PERF_WORLD_CULL_HAND=2`: 0 differences on every level; RAM every frame and the shots as main's on
  the twelve pairs; the gate PASS (5a8ee93 the shrub, 34bfa4f both). Merged (c9bcf46, 160948a).
- **Measured**: the shrub pass a third lower on level 2 (8.4 % -> 6.1 % of the game thread), about a fifth on levels 4, 14, 17 and a tenth on level 1;
  the tfrag pass within the runs' spread (its loop faster, its lighting 0x4ada10 now generated where M25's copy ran it). Frame times
  within the noise of the loaded machine (load 9 to 18).
- **The tie cull 0x4afa28: sized, not ported in this wave**: 1,109 generated lines with 347 VU0 operations itself; its pass 0x4af6d0,
  the only hook point, also calls 0x4b0990 (1,313 lines, six VCALLMS), 0x4b1d60, 0x4b2aa0, 0x4af5e0 and 0x4b1280 (~4,600 lines in all),
  which a pass-level port runs as the level's generated functions (losing M25's copies there, a small loss by M30b's measure). Next
  for M29: the tie cull the shrub's and tfrag's way, then the picture's world from the host's culls.

#### M29b status (2026-11-29): the tie cull by hand on every level

- **Done**: the tie cull 0x4afa28 by hand on all 34 levels (performance.md "M29b"), at its pass's hook 0x4af6d0 as the shrub's and
  tfrag's; the pass's statements by hand (its per-level helpers as the level's entries), its other callees (0x4af5e0, 0x4b2aa0, the
  VU0 micro-program routine 0x4b0990, 0x4b1d60) as the level's generated functions; the cull's callee 0x4b0964 inline. With M29a the
  three world passes' culls are exact host code on every level: M27 point 3's host world. `RAC3_PERF_WORLD_CULL_HAND=2`: 0
  differences on every level for all three passes; a mutated port caught; RAM every frame and the shots as main's on the twelve
  pairs; the gate PASS. Merged.
- **Next for M29**: the picture's world from the host's culls (the widened run without its world passes), the shadow-mesh records off
  the game's thread and the pose memo for the moby-only re-run.

#### M29c design (2026-11-29): no exact single draw frame is faster than the double run; stopped at the design

The question: run the game's own draw frame once and, for the wide picture, re-run only what the widening changes (rac1's shape: the
moby pass, the effects, the lists and the sky as journaled shadows, the world from the hand-ported culls called with the wide view),
proved against the double run (RAM outside the packet buffers, the traces, the shots). Studied on main 6eec925 (its binary), level 1
widened Original (1920 x 1080 Fill Screen, Vulkan headless, the reference run), one run at a time on the loaded machine (load 5 to 7:
rac1's oracle batches beside). The runs and tools: `scratch/m29c` (`run.sh`, the logs).

**What the game thread does widened now** (the sampler, frames 3001..3700, the game thread's stacks, inclusive shares; one run):

| Part | Share | What it is |
|---|---|---|
| the draw frame 0x4010d0, both runs | 74.0 % | the hand-ported frame (render_frame.cpp), its steps below; 20.0 % of it is the previous frame's packet parts sent from its DMA waits |
| the previous frame's packet sent (`on_kick`) | 24.8 % | the DMAC's walk of the widened parts (`hw_dma_walk_copy`), the world scene's capture (`scene_vif1_stream` 9.4 %), the sink's queue; once a frame, not per run |
| the double run's own host work | ~13 % | the picture from the runs' pages (`picture_make_pages` 4.1 %), the journals' page saves (`journal_touch` 3.5 %), the parts' pages put in and back (`part_send` 3.4 %), the frame hook's page copies (2.1 %) |
| the game's update 0x4b5368 | 9.8 % | |

(The shares are inclusive and overlap: most of the packet's sending runs inside the draw frame's DMA waits.)

The draw frame's steps (render_frame.cpp's `frame_step`, both runs together), and whether the widened projection changes what each
makes:

| Step | Share | Depends on the projection |
|---|---|---|
| 16 the mobys (0x438120: the draw loop, poses, skinning, moby and drop shadows) | 29.0 % | yes: the cull and LOD, more mobys posed and skinned, the shadows |
| 14 the ties (0x4af6d0, the cull by hand) | 7.4 % | yes: the cull, the clip test, the transforms |
| 13 the sky and tfrag (0x405768, 0x4adbc0) | 3.7 % | yes |
| 15 the shrubs (0x4a2198) | 3.1 % | yes |
| 9 the effects' block (lists 0x1e8500 / 0x1e8700 / 0x1dfa18, the flare, decals, particles, the screen effects) | 2.9 % | yes: the callbacks' clip tests, the particles' cull, the flare's occlusion |
| 2 the ties' lighting and end (0x4b3368, 0x4af610) | 2.8 % | yes: they read the cull's lists |
| 10 the HUD block (the GUI's draw 0x433370, the HUD, the screens) | 2.1 % | its 2D no; but the GUI's draw sets the projection block up again from the x tangent +0xb0 (the world's own), and its packet lands at the cursor |
| 5 the frame's start (render_view_setup 0x3fe8f8: the view's and clip matrices) | 0.2 % | yes |
| 4 the mobys' textures' slots, 12 the fog, 1 / 3 the tfrag / shrub ends, 6 / 7 / 8 the markers and the lists between the world passes (empty on level 1), 11 the tints | 0.5 % together | the ends and the slots yes (the culls' lists, the mobys drawn); the fog, tints and markers no |
| the VU0 programs sent, the frame's time | 0.4 % | no |

`RAC3_VIEW_PASS_PROF=1` agrees (ms a draw frame, the widened run / the game's own): the mobys 2.39 / 1.85, tie 0.58 / 0.56, shrub
0.27 / 0.28, sky 0.23 / 0.23, tfrag 0.16 / 0.18, the effect lists 0.15 / 0.17, the GUI's draw 0.07 / 0.08, flare + decals + particles +
screen effects 0.04 / 0.05; the whole frame hook 11.5 ms (the parts sent inside it). **What does not depend on the projection is the HUD
block, the tints, the fog, the markers and the VU0 send: about 2.7 % of the game thread over both runs, so at most ~1.35 % (about 0.24 ms
a frame) is what any design that runs them once can take off.** Everything else must be made again in the wide view.

**The exactness constraint that rac1's shape breaks.** rac1's shadows each start from the game's own state at that point: cheap, but its
picture is not the widened frame's (rac1 also decides its world on the host within a tolerance and skins its mobys on the GPU within
one: M27 status, M28 status). Here the proof is the double run's picture, whose passes each start from the widened passes before them.
They differ there: `RAC3_VIEW_ORACLE=1` (the double run, its first run the widened frame alone; the reference run to 4000, 1,461 draw
frames) finds the widened frame's memory outside the packet buffers different from the game's own **on every draw frame**: the passes'
counters and cursors (0x1df9f0.., 0x1e0090.., 0x1e0e30.., 0x1e0f30.., the ties' counts 0x1e0f6c..), the shrub classes' records
(0x23a090..0x23a470, read by the shrub end 0x4a3d80 from 0x23a070), the tie lists (0x240880.., 0x241880.., 0x242080..0x2427b0,
0x242880..), 0x23e880..0x23f4f0, 0x820080..0x867650 (1,230 frames), the mobys' records (0x1a7aef0.., 0x1a80e90.., 0x1ae3ef0..,
1,190 frames), and VU0 on every frame. (M7 met the same: the tie pass's values depend on the earlier passes' widened state.) So a wide
shadow must start from the wide state the shadows before it left: memory, the scratchpad, VU0, the registers, the DMA channels' registers
carried from shadow to shadow. That is M15's single run's carry, and it was measured again on this build: `RAC3_VIEW_RUNS=1` (all 16 steps
in both worlds with the carry) 32.45 ms of game code a frame against the double run's 16.42 (the profiler, frames 3001..3600); its own
timers: the carry's save, apply, commits, undo, restore, marks and the frame's close about 7.7 ms a draw frame.

**Can the hand culls run a second time with the wide camera into host buffers only?** No. Each writes game state that the level's
generated code reads after it, beside the packet:
- the tie cull 0x4afa28: the frame packet (through the scratchpad's 0x0000 and fromSPR to *(0x1e10e8)), the LOD lists (scratchpad
  0x1000..), the relight list (0x3400), the LOD changes (0x1800), the class records of the lists (0x800.., 0x2000..), the classes'
  counts in their records (+0xf: the clipped instances), the counts 0x1e0f6c.., the lists sent to RAM (0x242080, 0x240880, 0x242880,
  0x242c80, 0x241880), VU0's registers and flags, the scratchpad channels' registers, the packet's cursor; read after it by the pass's
  0x4b0990 (VU0 micro programs), 0x4b1d60, 0x4b2aa0 and by the ties' end 0x4b3368 / 0x4af610 (step 2);
- the shrub cull 0x4a2200: the packet, the lists (0x2000 billboards, 0x2c00 opaque, 0x3700 faded, 0x3d00 clipped), the relight list
  (0x3200), the classes' counts, tags and depths (0x3600.., 0x3000, 0x3100), VU0; read by 0x40bde0, 0x4a1f88 and the shrub end
  0x4a3d80 / 0x4a2090 (step 3, from 0x23a070);
- the tfrag cull 0x4adc98: the packet, the relight list (0x3000), the morph lists (0x3400 / 0x3780, sent to 0x23bd80), the clip list
  (0x3d00), VU0; read by the lighting 0x4ada10, 0x40bde0 and the tfrag end 0x4aec50 / 0x4adb20 (step 1, from 0x23c180).
A wide call writing only host buffers would need those consumers ported to read them (the tie's VU0 micro-program routine among them).
Called on game memory it must be journaled and its writes carried to its consumers: the widened run's journal, which the double run
already pays; and the culls are the passes' work itself (the passes are the culls by hand since M29a / M29b), so "the world from the
culls" costs the widened world passes' time, not less.

**The most compact exact arrangement and its cost.** The steps that can run once (HUD, tints, fog) sit between widened steps: the
effects before them, the world ends and the mobys' slots after them, which read the widened lists. So the widened frame becomes two
groups (steps 5..9, then 1..4), the wide world handed from the first to the second (its pages put in before the second and back after,
a second journal), the HUD's packet bytes moved to the wide packet's cursor between the two (and checked for tags that point into
themselves), and the picture made from both. That hand-off is another page pass of the size of the picture's or the journal's (4.1 %,
3.5 % each), against a ceiling of ~1.35 %. **No exact arrangement of the single draw frame is faster than the double run on level 1**,
and the other levels' shares are of the same shape (the world and moby passes most of the draw frame: M29a / M29b). Nothing was built.

**The memos do not change this.** rac1's pose memo (`mrp_pose_memo`) and the records' skinning memo (M25) serve whichever run comes
second: in the double run they cut the game's own run's moby work as they would a single frame's wide shadow (the records' memo already
does: the moby pass 2.39 ms in the widened run, 1.85 in the game's own). The pose memo, sized at about 0.4 ms at best on level 1 widened
(M30a status: the CPU skinning reads the pose's whole state), is a candidate for the double run's second run, not a reason for one frame.

**What would make the widened view faster instead** (proposals, not started; each needs its own proof):
- **The packet's sending** (24.8 %, the largest part not doubled): the world scene's capture and the sink's queue copies made by the
  sink's thread from the packet's pages ("Parallel tracks"); `part_send`'s page saves (3.4 %) by walking the widened run's pages in place.
- **The double run's own host work** (~13 %): the picture's packet pages compared and copied (`picture_make_pages`) although
  `part_send` sends the packet's span whole; the frame hook's copies of the widened run's pages (2.1 %) handed over instead.
- **A lean second run**: the game's own run's work whose only output is the packet buffers (the moby skinning's records: the skinning
  loop is 18 % of the game thread over both runs, the second run's the smaller part through the records' memo) left out of that run,
  proved by M15's "packets" mask (`golden_packets`). Open before it can be tried: VU0's and the scratchpad's state at the frame's end (not
  in RAMHASH), and the skin ring / work area in the packet buffers' far end (0x1dfbf0 / 0x1dfbf8), which the next frame's widened run
  reads: the pictures must show it changes nothing.

#### M31 status (2026-11-29): the packet kick's copies off the game thread, the double run's page work cut

M29c design's first two proposals, measured first and then built (performance.md "M31"); each behind a switch, `=0` as before:
- **Profile** (main 0c34c49, level 1 widened Original, the sampler): `on_kick` 24.8 % of the game thread = the walk's own copy from
  memory ~25 %, the world capture's copies ~24 % (vectors made new every frame: regrowth, zero-fill, page faults for ~1.2 MB a frame),
  the sink's queue copy 9 %, `part_send`'s page saves / patches / restores 15.5 %, the pieces' classification ~10 %. 83 % of it is the
  parts kicked from the draw frame's DMA waits.
- **Moved / cut**: the stream handed to the sink's thread by its buffer (`RAC3_PERF_SINK_HANDOFF`); the capture kept as slices of those
  buffers, copied by the scene's workers (`RAC3_PERF_CAPTURE_SLICES`, `=2` compared); the parts walked from the picture's pages beside
  memory, memory never written (`RAC3_PERF_VIEW_OVERLAY`, `=2` streams and memory compared); the game run's journal not saving the
  widened run's pages again (`RAC3_PERF_VIEW_KNOWN`, `=2` compared); the picture's diff by memcmp first (`RAC3_PERF_VIEW_DIFF`). The
  classification stays on the game's thread (it reads the game's state at the kick); the walk's own copy stays (memory changes after).
- **Proofs**: the check modes 0 differences on five level / setting pairs; RAM every frame unmasked, the traces, the shots and the
  scene's counters as main's on 12 Vulkan pairs and 7 OpenGL pairs (level 4 widened Enhanced on OpenGL: M28b's race, main's binary
  gives the same two pictures); every switch `=0` as main; the gate PASS (883b22a).
- **Result**: `on_kick` against the update 2.40 -> 1.66 and 1.65 -> 1.26 (two sampler pairs; share 24.8 -> 16.5 % and 17.7 -> 13.9 %);
  levels 2, 4, 14, 17 0.5 to 2 ms less game thread in nearly every pair, 4:3 included; level 1 within its noise in the rounds.
- **Open**: one signal 11 in ~170 runs of M31's binary (level 1's first frames, a profiler run), not reproduced in 70 targeted repeats,
  not attributed (the handoff / slices are the only cross-thread parts). Left: the pieces' classification (an index of the notes),
  the picture's copies out of the widened pages, `parts_of`.

#### M32 status (2026-11-30): the rare signal 11s hunted, two causes fixed

Stability before speed (performance.md "M32"):
- **Tools**: the crash reporter (`RAC3_CRASH_REPORT=1|gdb`: registers, maps, stack; gdb every thread's), the hunt scripts
  (`scratch/m32`: taskset contention, the crash's shape cut at frame 2800), ASan and ThreadSanitizer builds of the host code only
  (the level units and rac3_game linked as built, not instrumented; a few minutes each).
- **The sampler's crash** (M29a, M29b; reproduced once): its own backtrace() in SIGPROF, landing in swapcontext's window (the game's
  coroutine) where the unwind tables describe the other stack; shown by a standalone test (8 faults in 10 at the same libgcc
  instruction). Fixed: a sample in swapcontext / setcontext keeps its pc, not its stack.
- **Crash 3** (M31, level 1's first frames): ThreadSanitizer's one host race, on every run: the scene walkers' VU1 program table
  filled with no lock by the world's worker and the mobys' helper at their first starts, together at a process's first world frame -
  that crash's window and threads (not reproduced: its likely cause). Older than M31 (M5). Fixed: a thread-safe static.
- **Latent, fixed**: the scene build waits for the mobys' helper on every way out; the VU1 fallback note under its mutex; the world
  renderer's once-a-scene test reads the capture's serial (ThreadSanitizer's second, benign report).
- **Proofs**: against main, 12 Vulkan and 7 OpenGL pairs: RAM every frame unmasked, shots, traces, counters (and the world renderer's
  inputs) the same; the reporter on the same; ThreadSanitizer no host race on 8 runs after (the table's on 5 of 5 before); the gate
  PASS (869528b); 300 crash-shape runs and 40 guarded sampler runs clean.
- **Open**: the sanitizers do not see rac3_game and the level units (hand ports, skinning hooks, VU0 copies, generated code); the
  crash-3 fix rests on ThreadSanitizer, not on a reproduction (1 run in about 240 before).

#### M33 status (2026-11-30): VU1's EFU (the P register) on the interpreter and in the ports

performance.md "M33":
- **Census**: one program in all the game's VU micro code uses the EFU, the core's VU1 set at 0x116078 (11 instructions: 4 ESUM,
  1 ESADD, 6 MFP); no other MPG packet (core, every level image, VU0 or VU1), no port, no EE macro code.
- **Implementation**: `runtime/vu/vu_efu.h` (new, not reached by the level units) from the VU manual's definitions: the 13 ops, MFP,
  WAITP, the latencies, the busy unit (an op waits for the one in flight), the last result landing at the run's end; the op in flight
  kept per thread by pipe (VuPipe / VUState unchanged). The interpreter decodes the ops; `gen_vu1l.py` translates them as calls at
  the instruction's issue index. rac1 has no EFU to port; PCSX2 was read for the edge cases only. No level unit rebuilt.
- **Proofs**: 85 unit checks; the ports against the interpreter 6,798 starts 0 differ (fast and exact forms, P compared), an
  ESUM mutation caught at every start; the picture changes only in what the program draws (9 of the 12 levels at the tours' shots);
  the traces the same on all 33 levels and the 12 widened; RAM differs only in the
  frame the game reads back from the GS (MBs 6-7); goldens updated for 9 levels' `_d`, `l2_w` and the tour's last shot; the gate PASS
  (03f32c7).
- **Open**: ESIN / EATAN / EEXP not the hardware's series (unused). The PCSX2 comparison: done in M33b (below).

#### M33b status (2026-11-30): M33's EFU picture checked against PCSX2

performance.md "M33b":
- **Method**: PCSX2 2.6.3 headless under Xvfb (its own config in scratch, the Software renderer, presented by Vulkan on the 890M),
  driven by PINE and XTest along the tours' route (the front end left for level 1, level 1's exit to the level, Start at the native
  run's frame counts); the camera matched (identical on levels 2 and 17, within 0.2 on 9 and 12); the native old picture from main
  with M33's three files put back, built aside (its shots the old goldens'). PCSX2's own EFU switched off by writing the six MFPs
  of the set's micro image as NOPs through PINE, so each emulator's EFU on - off is compared from the same savestate.
- **Result**: the new picture is the closer one. Level 2's ground behind the pause menu: k (the share of M33's change PCSX2 shows)
  1.14 / 1.17, where the change is 4+ levels MAE 5.4 -> 2.7; PCSX2's own on - off correlates 0.93 with ours there. Level 17's pale
  pieces: k 0.99 / 1.06, 6.7 -> 2.5; correlation 0.73. Level 12's shift: where ours is 4+, the same patches darken in both at about
  0.6 of our size (against PCSX2 with its EFU new is nearer, 2.38 vs 4.05; without it old is, 2.33 vs 3.78); over its whole region
  k 0.26. **Disagreement**: the 1-level part of the change (all of level 9's 66,043 pixels, three quarters of level 12's) does not
  appear in PCSX2: from the same savestate PCSX2's own EFU changes none of level 9's.
- **Not fixed**: where the change is large its shape agrees, and the size ratio (1.2, 0.8, 0.6) lies on both sides of 1: nothing
  points at the EFU's arithmetic, latencies or busy rule. Hypotheses (not checked): the old pictures' leftover registers differ
  between the emulators; native's GPU rasterising shows 1-level differences the GS's fixed point does not.
- **Open**: level 9's xgkick packets old against new (do they differ in what the GS sees?); levels 4, 5, 14, 18, 19, 22 not compared;
  PCSX2's gameplay frames about 1.13-1.22 x brighter than native's on levels 2 and 17 (old and new alike; not M33's, not looked at).

#### M33c status (2026-11-30): the two picture questions M33b left open

performance.md "M33c":
- **B, PCSX2's gameplay pictures 1.3 x brighter: fixed.** Not PCSX2's presentation (every picture setting at its default; the
  savestate's screenshot is the merged output; the pause shots 1 x on the same path) and not the read circuits (PMODE 0xffa1:
  circuit 1 as it is). The frame's own drop shadows: the 3D target's alpha marked (DATE), the shadows drawn into the alpha, the
  unmarked pixels darkened to 0.75 (DATE, FIX 0x20). The GS replica left DATE out in a render target, so the whole 3D was
  darkened. Now a DATE primitive in a 32-bit target reads that target's copy (its box) at the fragment: level 2 / 17 at 3700 against
  PCSX2 17.9 -> 6.1 / 13.8 -> 4.7 (MAE), the pause pictures 4.1 -> 3.0 / 3.4 -> 2.8. Proofs: `RAC3_GS_RT_DATE=0` main's shots byte for
  byte and the gate PASS on the old goldens; the goldens of the tours it changes updated; the gate PASS (e92f54d, binary 93cf39a034f3, 1,636 s; `scratch/m33c/gate_fix`).
- **A, M33's 1-level part: the replica's GS fog.** The program's packets differ a lot old against new (Q 2.2 x, the texture
  stretched), but on levels 9 and 12 they draw a sky / haze layer the GS fogs to 80-100 % fog colour (FGE, F 0..56 / 127), and the
  replica draws no GS fog by default (`RAC3_GS_FOG`, as rac1's replica). With it the 1-level part goes (level 9: 95 % of its
  pixels). The default stays off (findings only): with it the pictures are nearer PCSX2's in 7 of 8 scenes (levels 2, 17, 12,
  and 9 in play), not on level 9's paused sky, and on 9 and 12 PCSX2 goes about 4 x further than the fog: a change of its own,
  later. Levels 5, 19, 22 confirm the DATE fix (13.2 -> 7.0, 11.7 -> 6.0, 8.6 -> 7.6 from PCSX2).
- **Open**: the fog default; the front end against PCSX2 (PCSX2 stops at "No Memory Card" without one); ours 2-3 levels brighter than PCSX2's after the fix (the GS's
  truncating arithmetic the first suspect); the screen's own DATE reads an incomplete texture by default (older, untouched).

#### M34 status (2026-11-30): Enhanced's GPU time on the 890M

performance.md "M34":
- **Measured first** (main's binary, Vulkan and OpenGL, levels 1, 2, 4, 14, 17, 4:3 and widened, Original and Enhanced's three
  presets, 1080p): Enhanced's GPU was the shrub / tie / moby vertices' VU arithmetic in the vertex shaders, done again by every
  caster pass (3 cascades, up to 24 cube faces) and by both passes of each split world batch - not the pixels (Lighting Low's 1024
  maps cost nearly High's 4096 ones; the world costs as much in Original).
- **Changed** (each `=0` as before, exact): the frame's first caster pass keeps each such vertex (64 bytes: world point, drop, both
  colours, S T Q, X Y Z F, w; set 0 binding 5), the other caster passes and the world's lit passes take them
  (`RAC3_PERF_CASTER_REPLAY`, `RAC3_PERF_WORLD_REPLAY`); casters that cannot discard without a fragment stage
  (`RAC3_PERF_CASTER_DEPTH`); GPU stages by cascade, cubes and the occlusion; testing `RAC3_SHADOW_HASH`, `RAC3_SHADOW_EXP_VP`.
- **Proofs**: against main's binary 15 Vulkan and 7 OpenGL pairs (Original, every preset, Lighting Original, 4:3 and widened):
  RAM every frame, 14 shots a run, traces, counters (and on Vulkan the world renderer's inputs) the same; the shadow maps hashed
  frame by frame against the old paths (`=0`) on 9 pairs, the cube levels included: the same; the counters show the paths running;
  level 4 widened's OpenGL race (M28b) main 1/8, M34 0/8 (main's own); the gate PASS (789c4f2).
- **Timings** (interleaved, two rounds, a loaded machine): Enhanced's GPU an eighth to nearly a half lower on Vulkan (level 1 High
  20.7 to 13.6 ms, widened 24.4 to 14.7; Low 14.2 to 7.8), OpenGL level 1 High 30.9 to 20.3; level 1 Vulkan High 44-48 to 51-63 fps;
  Original unchanged (its programs are the old ones).
- **Open**: Original's world (the same vertex work, no caster pass to keep it: a compute pass making the frame's vertices once
  would serve both modes); the first caster pass (most of the shadow maps' time now); rac1's occlusion depth in place (Vulkan); the
  picture-changing options (rac1's strict second pass, far cascades' mobys every other frame, the static cache) documented, not built.

### Parallel tracks
- **GPU profiling** (rac1's "GPU rounds"): 20.7 ms busy at 1080p Enhanced blocked 60 FPS whatever the CPU did; M34 (above): the
  stages by cascade, cubes and occlusion, and the vertex work done once a frame (level 1 High on Vulkan 17.4 to 10.4 ms of GPU at a quiet moment).
- **Packet kick off the game thread**: done in M31 (above) for the copies; the walk's own copy and the pieces' classification
  stay on the game's thread.

### Then, in outline (the native/1.0 track applied to RAC3)
1. Stage-2 equivalent: unify per-level variants of engine code that differ across RAC3 levels (hero, cameras, GUI pages,
   sky/water) into shared ports; then retire their generated copies per level (rac1 R tasks).
2. Stage-3 equivalent: RAC3's weapons and gadgets (its own arsenal; no rac1 counterpart).
3. Stage-4 equivalent: class code by families across the 34 levels, then each level's own code; retire level units one by
   one (build time drops: 34 units at -j1 today). Multiplayer program (I5BOOTN.ELF, own core) as its own track.
4. Stage-5 equivalent: collision module + scene + results facade, `lvd::`-API level registry on RAC3's layouts, level
   cache, asset root.
5. Follow rac1's stages 6-10 as they land there (native moby pool, RenderSnapshot, UiDrawList, SDK, IEEE floats), sharing
   code through the engine repo from then on.
