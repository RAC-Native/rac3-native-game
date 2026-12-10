# Option 1 for the widened view: one draw frame, the wide picture from shadows (plan)

Status: plan only, on `perf/rac3-hotspots`. Nothing here is built. It is written so the work can be scheduled with the RAC3 native
stages, which own the tie, shrub and tfrag code (`src/perf/world_*_hand.cpp`, the tie formats), without stepping on them.

## 1. Where this starts from

- **The cost.** At Daino's settings (3440 x 1440 widened, Original, lod 4, fov 100; level 1) the game thread runs the draw frame
  0x4010d0 twice: run 1 (the widened frame, the picture) 55 % of the game thread, run 2 (the game's own, its state) 16 %, the
  picture made from both runs' pages 10 %, the parts 1.5 % (`docs/perf.md`, milestone W). Run 2, the picture and most of the parts'
  walks exist only because the view is widened.
- **The cheap options are spent.** Step 3 (the walks) and step 2 (run 2's moby pieces) are measured in `docs/perf.md`: the walks'
  copies are 4 % and cannot be avoided cheaply; run 2's moby pieces add up to at most ~5 %, and the records' memo already takes every
  record whose inputs match (`RAC3_PERF_SKIN_RECMEMO_WHY=1`: every miss is a record whose light rows or joints differ from every
  kept entry - each frame's new poses, and the run-2 records that see other values than run 1's).
- **The exact single draw frame was already studied and rejected** (`docs/native-plan.md`, "M27 status" and "M29c design"):
  - the widened frame's memory differs from the game's own on every draw frame (the passes' counters, cursors and lists, the shrub
    classes' records, the tie lists, the mobys' records, VU0): each widened pass starts from the widened passes before it;
  - so an exact wide shadow must carry the whole widened state from shadow to shadow. That is M15's single run, measured twice:
    `RAC3_VIEW_RUNS=1` costs about twice the double run (32.5 against 16.4 ms of game code in M29c; 36.3 against 22.9 ms of game CPU
    in this branch's pairs);
  - the hand culls (M29a / M29b) cannot be called a second time into host buffers: each writes game state its pass's other routines
    read (the tie's VU0 micro-program routine 0x4b0990 among them);
  - what does not depend on the projection (the HUD, tints, fog, markers, the VU0 send) is ~1.35 % at most.

  **Conclusion carried over: no exact arrangement of one draw frame beats the double run.** Option 1 only pays if the wide picture
  is allowed to differ from today's widened picture.

## 2. The decision this needs (Daino's)

Option 1 keeps **the game's state exact by construction**: only the game's own draw frame runs on game memory, so RAM every frame,
the oracle, the tours and the behaviour traces stay as they are (better than today, where the widened run is journaled and undone).
What changes is **the widened picture**: the extra width (and anything a wider frustum or a different LOD adds) would come from
host-side shadows started from the game's own state, as rac1 does, not from the widened passes. In the 4:3 centre the picture can stay
the game's own frame; outside it, objects could differ slightly from today's widened picture (rac1 measured its host world against
its passes at 4:3: "close, not the same" - one shrub fade in 677 draws of 4.5 million).

The rule today is "RAC3 byte-identical unless Daino agrees". Original at 4:3 is not touched by option 1. Before anything is built,
Daino has to agree that **the widened picture may differ from the current widened picture by a measured, bounded amount** (with the
measure below), or option 1 stops here. Without that agreement the remaining work on the widened view is the GPU side (at 3440 x 1440
the 890M is busy 18-20 ms a frame) and moving the picture and the parts off the game thread.

## 3. The design, if agreed (rac1's shape)

One draw frame a game frame: the game's own, unchanged. After it, on a journal of EE memory that is always undone (as the widened run
is now), shadows made from **the game's own state at that point**, each independent:

| Piece | What makes the wide part | Source to follow | Owner of the code it touches |
|---|---|---|---|
| A. the world (tfrag, tie, shrub) | host decisions from the level's tables with the wide frustum, no passes run | rac1 `mrp_world_static.cpp` stage 2, `mrp_world_scene.cpp` (rac1 native/1.0, read only) | RAC3 native (tie formats, `world_*_hand.cpp`) |
| B. the mobys | the moby pass re-run as a journaled shadow with the wide cull (pose, skin, shadows), its chain kept, its writes undone | rac1's moby shadow; this repo's journal (`view_widen.cpp`) | this branch |
| C. the effects, lists, sky | re-run as journaled shadows (small: ~0.5 ms a run today) | rac1's shadows | this branch |
| D. the picture | the game's own frame's packet plus the shadows' chains for the wide region, no page comparison | `picture_make_pages` replaced | this branch |

What it removes: run 1's world passes and everything that only exists to compare two full runs (the picture's page comparison 10 %,
the second journal, most of the parts' page overlay). What it adds: the shadows' own cost (B is most of it: ~2-2.5 ms a run today)
and A's host decisions (rac1: a fraction of the passes' cost).

**No gain without two preconditions (M25, performance.md).** Run rac1's way with the world still from the widened passes and the
mobys skinned on the CPU, the shadows cost what the widened run costs: the own packet is drawn in the narrow projection, so the wide
picture is rebuilt entirely from shadows (world passes widened, moby pass, effects), which is run 1's work again, each piece started
from the own state instead of chained. Something is saved only once (1) the host decides the world (A, no world passes in the
shadows) and (2) the moby skinning leaves the game's thread (rac1 skins on the GPU from the poses). Until then B and C alone save
nothing.

**The GPU floor.** At Daino's settings the 890M is busy ~20.5 ms a frame (level 1, frame 25.7 ms). A frame takes about the larger of
the game thread and the GPU, so no game-thread saving brings the frame under ~20 ms at 3440 x 1440 on this GPU. (An earlier version
of this plan estimated "25 -> 15-17 ms": that was game-thread time, too optimistic, and is withdrawn.)

### The tie problem (why A needs the native stages)

RAC3's tie pass is its own: the cull 0x4afa28 is by hand (M29b) but its pass also runs 0x4b0990 (VU0 micro programs, six VCALLMS),
0x4b1d60, 0x4b2aa0 and 0x4b1280, which have no rac1 counterpart, and the draws carry RAC3's own instance qwords (`tie_trace.h`). A host
tie decision needs RAC3's tie instance records and classes read by host code, which is exactly what the native stages will port for
the native renderer. So A should not be written twice: it should use the native stage's tie records when they exist. Shrub and tfrag
map to rac1 (`world_shrub_cull` 0.95, `world_tfrag_cull` 0.99) and can go first.

## 4. Stages, each with its proof

0. **A measured ceiling, no prototype** (no code). `RAC3_VIEW_PASS_PROF=1` at Daino's settings on level 1 and one other level: what
   any single-frame design can remove (run 1's world passes, the picture's page comparison, the second journal) taken as the
   ceiling, without subtracting the host world's own cost; what stays while the skinning is on the CPU (the wide moby pass, the
   effects, the walks of whatever packet is drawn). Frame gain = today's frame - max(game thread - ceiling, GPU busy), all from the
   same run. *Stop at the plan if that is under ~3 ms of frame time*; then Daino's question on the picture need not be asked. If it
   is above, the next stage is the picture comparator (the 4:3 centre identical; outside it differing pixels and draws, per frame).
1. **B and C as the default for the widened view** (only together with stage 2's host world and the skinning off the game's thread:
   alone they save nothing) behind `RAC3_VIEW_SHADOWS=1` (the double run stays as `=0` and as the reference).
   Proof: RAM every frame, oracle and tours identical; the comparator within the agreed bound; the gate on a full build.
2. **A for shrub and tfrag** from rac1's host decisions on RAC3's tables (the passes skipped in the shadows), checked against the hand
   culls' decisions at 4:3 with a `=2` mode (named instances, LODs, fades; rac1's `RAC1_MRPW_STATIC_CHECK` shape).
3. **A for the ties**, after the native stage that ports RAC3's tie instance records; until then the shadows run the tie pass (hand
   cull) journaled. Coordinated through the coordinator with the RAC3 native thread.
4. **Into the engine**: the shadow mechanism (journal, shadow chains, the comparator) is game-independent and belongs in rac-engine
   once rac1 and RAC3 both use it (rac1 already has its own version).

## 5. What it does not touch

- main; the RAC3 native branches and worktrees (only read); rac1 (read only, native/1.0).
- Original at 4:3 (no shadows run without the widened view or a raised LOD).
- `world_*_hand.cpp` and the tie formats: stage 3 waits for the native stage instead of editing them here.

## Also pending on this branch

- Switch `RAC3_ARCH` to the engine's `rac_engine_arch(CACHE_VAR RAC3_ARCH)` (rac-engine dc3f19b) when this branch's engine pin
  moves past it (it is on native/1.0's 433a309 now); the flags are identical.

## 6. Stage 0's result: the measured ceiling (2026-12-10)

`RAC3_VIEW_PASS_PROF=1`, Daino's settings, the x86-64-v3 build, ms per draw frame (run 1 widened / run 2 the game's own; level 26 ran
beside a proof run, so its absolute times are high, its shares are what count):

| | sky | tfrag | tie | shrub | moby | lists | whole frame hook |
|---|---|---|---|---|---|---|---|
| level 1 | 0.27 / 0.28 | 0.19 / 0.25 | 0.73 / 0.73 | 0.32 / 0.35 | 4.01 / 3.15 | 0.27 / 0.25 | 23.6 |
| level 26 | 0.20 / 0.19 | 0.18 / 0.21 | 0.85 / 0.66 | 0.44 / 0.45 | 1.68 / 1.25 | 0.12 / 0.14 | - |

Level 1, the same run: frame 31.1 ms, game code 30.8 ms, GPU busy 23.1 ms (the machine loaded; on quieter runs 25.7 / ~25 / 20.5).

What a single draw frame with the host's world could remove at most (level 1, game thread): run 1's tie, shrub and tfrag passes
1.24 ms, the ties' lighting in run 1 (6 % of the game thread in the sampler, ~1.5 ms: it reads the cull's lists), the picture's page
comparison (10 %, ~2.5 ms) and part of the journals (~0.5 ms): **~5.5 ms of game thread**, before the host world's own cost and the
shadows' composition. The sky, the mobys (CPU skinning), the effects and the walks stay.

Frame gain = today's frame - max(game thread - ceiling, GPU busy): on the quieter numbers 25.7 - max(~25 - 5.5, 20.5) = **~5 ms at
the very most**, and on the loaded run 31.1 - max(25.3, 23.1) = ~5.8 ms; with the host world's cost and the composition subtracted,
and the GPU at 20-23 ms, the realistic gain is **2-3 ms of frame time** for a multi-stage port that also waits on the native stage's
tie records. That is at or below this plan's 3 ms threshold.

**Recommendation: stop option 1 at the plan.** The next limit at Daino's settings is the GPU (20-23 ms busy: the world 8.1 ms, the GS
replica 8.4 ms, the effects 4.2 ms on the 890M), which bounds every CPU-side gain; it is the better next milestone. Option 1 becomes
worth revisiting once the moby skinning leaves the game's thread (the native stages' GPU skinning) and the tie records are ported,
which together lift its ceiling.

**Correction (same evening): the GPU floor above is the 890M's, not Daino's.** `scratch/tm.sh` forces the Radeon's Vulkan driver;
the engine picks the discrete GPU by default and Daino's preferences name no device, so with the eGPU attached he plays on the RTX
4070 Ti. Level 1 at his settings there (the GPU otherwise idle): 34.8 fps, frame 28.7 ms, game thread 28.4 ms, **GPU busy 8.5 ms**,
bound by the game thread. Without a GPU floor the ~5.5 ms game-thread ceiling turns almost directly into frame time (realistically
3-4 ms after the host world's own cost and the shadows' composition): above the 3 ms threshold. The stop recommendation is withdrawn;
option 1 still needs the native stage's tie records and Daino's agreement on the widened picture, and is left for scheduling.
