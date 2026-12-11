# RAC3 performance on native/1.0 (December 2026)

A findings report for the branch `perf/rac3-hotspots` (off `native/1.0` 56bb808, engine at `engine-1.0` 433a309). The long running
log of what was done before is [performance.md](performance.md) (M24..M59); this page is where RAC3 stands after the engine's
attachment, measured with the player's own settings, and what to do next. Scripts and logs: `scratch/` of the worktree
(`tm.sh`, `pairs.sh`, `proof.sh`; not in the repository).

## How it was measured

- Headless Vulkan on the Radeon 890M (RADV), the profiler's 600-frame windows (`RAC3_FRAME_PROF=1 RAC3_PROFILER_DUMP=600`), the
  same pad script and windows as M59 (level 1 frames 3001..3600; other levels by the warp at 3100, `scratch/m59/windows.txt`).
- The game thread's own profile from the sampler (`RAC3_SAMPLE_PROF`, `RAC3_SAMPLE_STACKS=rac3-game`), inclusive and self shares
  with M24's `incl.py`.
- A build with five levels only (1, 2, 23, 26, 29: a `generated_sources.cmake` overlay listing the other levels out, pointed at by
  `RAC3_GENERATED_SRC`): the program is the same for those levels, and a full build costs ~10 GB a level unit and hours.
- **The machine was heavily loaded throughout** (RAC1's gate, RAC2's runs, other compiles: 10 to 13 other cores busy, load 15 to
  22). The same binary's level 1 game thread ranged 21.9 to 30.8 ms a frame between runs; a change under ~10 % cannot be told
  from that noise by timing. Shares from the sampler are steadier, and they are what the findings below lean on.

## The player's settings

`~/.config/rac3-native/graphics_options.txt`: Original graphics, **3440 x 1440, aspect 2 (widened)**, render scale 100, lod 4
(Maximum), fov 100 (the original's), fps cap 60, Vulkan. The runs below set those keys with `RAC3_GRAPHICS` (the headless logs show no `[graphics] preferences:` line, so the file itself
was not read there).

Level 1, the same binary (native/1.0's), one run each on the loaded machine:

| settings | fps | 1 % low | game thread (ms) | GPU busy (ms) | world scene (ms) |
|---|---:|---:|---:|---:|---:|
| 1920x1080 widened (M59's OW) | 45.2 / 58.4 | 31.8 / 40.7 | 21.9 / 17.0 | 12.7 / 11.1 | 8.9 / 6.7 |
| 3440x1440 widened, lod Max (the player's) | 36.6 / 38.8 / 41.6 / 33.9 | 18.5 / 29.4 | 27.1 / 25.5 / 23.8 / 29.2 | 19.0 / 20.5 / 18.4 / 18.9 | 11.6 / 10.6 |
| the same, lod Original | 37.4 / 46.5 | - | 26.5 / 21.3 | 20.6 / 17.9 | 12.0 / 9.0 |
| 1920x1080 widened, lod Max | 46.7 / 43.3 | - | 21.2 / 22.9 | 12.1 / 10.3 | 8.0 / 7.8 |

Level 2 with the player's settings: 41.5 fps (1 % low 26.0), game thread 23.4 ms, GPU 19.9 ms, the DMA sink 13.9 ms.

**What this says.** Under 60 frames a second the game runs slower than real time (one game frame per host frame), which is what
"RAC3 runs slowly" looks like. With the player's settings two limits sit near each other: the **game thread** (21-29 ms here, ~17
on M46's quiet machine at 1080p) and, at 3440 x 1440 on the 890M, the **GPU** (~19-20 ms; 11-12 ms at 1080p). `lod` costs
little. If the game picks the RTX 4070 Ti (the device selection prefers a discrete GPU, `vk_context.cpp`), the GPU limit goes away
and the game thread alone decides; on the 890M both must come down. Other programs' load moves the game thread by a fifth or more:
the affinity map (M39) puts the frame's threads on the four fast cores, which are also where the scheduler puts everybody else's
busiest threads.

## Where the game thread goes (player's settings, level 1)

Inclusive shares of the game thread's samples (12,612 samples, `s_l1_DW`):

| item | share | notes |
|---|---:|---|
| the draw frame 0x4010d0 (both runs of the widened view) | 74 % | `render_frame` |
| the moby pass (both runs) | 30 % | the records' skinning 19 % (`moby_skin_all`; the shadow-mesh records' `replace_shadow` 7 %), the moby shadows 0x437b48 6.5 % |
| the packet's kick: the DMAC's walks of the widened parts | 21 % | `on_kick` -> `part_walk_overlay` 20.6 % (the copies of the transfers 12 %, the parts' merges 1.7 %) |
| the interrupt handler 0x4c2908 (the parts' handler) | 20 % | mostly the same walks (it starts them) |
| the picture (`picture_make_pages`) | 10 % | the widened run's pages against the game's own |
| the game's update 0x4b5368 | 6 % | |
| the ties' lighting (M55's port) | 6 % | |

Self time, the largest: libc (`memcpy`: the walks' copies, the skinning's records) 17 %, the walk's copy lambda 7.5 %, the
picture 4 %, `part_walk_overlay` 3.3 %, `diff_runs` 2.8 %, `ee_read` 4.6 %, the skinning's SIMD reference 2.6 %, the journal's
page notes 2.5 %, the world culls by hand 3.2 %, `jobs_sync` (waiting for the skinning workers) 1.5 % + its libc share 1.9 %.

So: about **35-40 % of the game thread is the widened view's own host work** (the parts' walks and copies, the picture, the
journal) and ~30 % the moby pass; the generated code's own statements are spread thin.

## What was tried and changed

| change | status | evidence |
|---|---|---|
| The DMA walk's noted copies built in place (`runtime/kernel/ee_hw.cpp`, `pend.emplace_back`) | **kept** (always on: the same pieces, copies and stream) | the copy lambda's hottest instruction was the store-forwarding stall of a temporary aggregate (two 8-byte stores, one 16-byte load of them): 784 of the lambda's 950 samples. After: that instruction gone, the lambda 7.5 % -> 5.0 % of the game thread |
| `RAC3_ARCH` (CMake cache option, `-march=` for every unit; empty = the compiler's x86-64 as before) | **kept as an option** (`-DRAC3_ARCH=x86-64-v3` for one's own builds; release builds keep the default) | x86-64-v3 (AVX2, BMI2, MOVBE, LZCNT), 8 interleaved pairs at the player's settings, level 1: fps median 35.3 -> 39.3, the game thread's CPU median 27.6 -> 25.1 ms, 6 of 8 pairs faster: **indicative, not proven** under this load (6 of 8 is not significant on a sign test; the noise is ~20 %); exact (below). `-frounding-math -ffp-contract=off` hold at any `-march`: no float operation is contracted or reordered |
| The program's code on 2 MB pages (an anonymous huge-page copy of the 126 MB text, moved over it with `mremap`) | **dropped** | worked (124 MB on THP); 8 interleaved pairs: game thread median 30.3 ms with, 26.3 without (spread 22.8-33.3), 6 of 8 slower: **inconclusive** under this load, no gain shown; dropped to keep the branch small, kept in `scratch/attic/` |

## Proof

`scratch/proof.sh`: EE RAM hashed every frame (`RAC3_RAMHASH=1`) and the screenshots' hashes, the reference run to 4000 and levels
2, 23, 26, 29 by the warp (to 5400), each at the defaults (`RAC3_GRAPHICS_FILE=/dev/null`) and the player's settings; native/1.0's
binary against the branch's. Every run the same: EE RAM at every frame (4,000 or 5,400 frames) and the three screenshots, in all
10 runs, for the in-place pieces (`rac3-p1`) and for the x86-64-v3 build (`rac3-v3`, which also has them). The hashes differ between
levels and between the two settings (the runs are not trivially alike).

**Not run: the full gate** (the oracle, the tours, the golden shots, the 20,000-frame tour): the five-level build cannot run it. The
only change on by default is the in-place pieces (`emplace_back`, the same values written); the gate should still pass on a full
build before this branch is merged anywhere.

## What to do next (ranked)

1. **The widened view's host work** (35-40 % of the game thread at the player's settings). The parts' walks copy every transfer's
   bytes of the widened packet into a stream each part (2-3 MB a frame at 1080p, more at 3440), the picture compares the two runs'
   pages, the journal notes every page written. The structural fix is M25's: one draw frame plus the host deciding the world from
   the level's tables with the widened frustum (rac1's `mrp_world_static`, `tfrag_decide`), so that only the mobys, the effects and
   the lists run twice; it needs RAC3's tie / shrub records ported pixel for pixel. Smaller, exact steps: the walk's copies of the
   live pages handed to the sink by reference where the sink reads them before the game writes them again (M43 found 74 % of the
   bytes live), and the picture's comparison on the pages the journal saw written only.
2. **The moby pass's skinning off the game thread** for the records with a shadow mesh (M43's last-writer replay of the scratchpad);
   the other records already run on workers, and `jobs_sync` (3-4 %) is the game thread waiting for them when the machine is loaded.
3. **The GPU at 3440 x 1440 on the 890M** (~19-20 ms): the replica's draws and the world's are most of it (M41's split); on the
   RTX 4070 Ti this limit is gone. A render scale under 100 at that window, or the discrete GPU, are the player's levers today.
4. **Engine-side** (ask through the coordinator): the `RAC3_ARCH` / `-march` choice belongs in the engine's build description
   (`RAC_GAME_REQUIRED_OPTIONS` sits there already) so every game gets the same switch, and the affinity map (M39) could move into
   `rac::platform` with a "leave one fast core free" mode for machines that run other work.

## Design note: the widened view's second draw frame (milestone W)

### Where the double run's time goes (player's settings, level 1, native/1.0's binary)

The game thread's samples (12,612) by the call of the draw frame they sit under (`frame_hook`'s return addresses in this binary:
0x2be583 run 1, 0x2be955 run 2, 0x2bee09 the picture, 0x2be6bd the parts):

| part | share | inside it |
|---|---:|---|
| run 1, the widened draw frame (the picture) | 55 % | the previous picture's parts walked in its DMA waits 20 % (`on_kick` -> `part_walk_overlay`), the moby pass 18 %, the ties' lighting 6 %, the world passes and the rest 11 % |
| run 2, the game's own draw frame | 16 % | the moby pass 9 % (its skinning 6 %: the record memo's hits and the shadow-mesh records' tails 2.2 %; the moby shadows 0x437b48 2.8 %), the rest 7 % |
| the picture (`picture_make_pages`) | 10 % | |
| the parts of the game's packet (`parts_of`) | 1.5 % | |
| outside the draw frame | 17 % | the update 0x4b5368 6 %, the parts walked at the frame's start 1.3 % |

So the widened view costs, over a 4:3 frame: run 2 (16 %), the picture (10 %), the parts (1.5 %), and the parts' walks' extra over
the 4:3 packet's single walk (about half of the 20 %).

### What was measured against it (interleaved pairs, the player's settings, the x86-64-v3 build)

- **The single run** (M15, `RAC3_VIEW_RUNS=1`, lod Original - lod Maximum forces the double run): 6 pairs, the game thread's CPU
  median 22.9 -> 36.3 ms, 5 of 6 slower. The per-step bookkeeping (each pass's own and widened runs, the journals, the own world's
  bytes: 58.9 M bytes put back over 1161 frames) costs more than it saves. Not a base to build on as it is.
- **The picture and the parts on the side thread** (M38, `RAC3_PERF_PICTURE_THREAD=1`): 6 pairs, the game thread's CPU median 27.2 ->
  25.0 ms, 3 of 6 pairs faster in fps; 8 more pairs: CPU median 31.8 -> 30.8 ms, fps 31.0 -> 32.0, 4 of 8 faster. Inconclusive under
  this load (M38 measured it slower at 1920 x 1080 on a quiet machine); at most ~1 ms. Worth one quiet-machine re-measure at
  3440 x 1440, where the picture is larger.

### The options

1. **rac1's way** (M25's plan): one draw frame (the game's own); the world (tfrag, tie, shrub) decided by the host from the level's
   tables with the widened frustum (rac1's `mrp_world_static` / `tfrag_decide`), only the moby pass, the effects, the lists and the sky
   run again as journaled shadows for the picture. Removes run 2 and most of the picture, but needs RAC3's tie and shrub instance
   records ported (the tie pass's cull 0x4afa28 is by hand since M29b, its records and the micro program 0x4b0990 are not) and the
   picture pixel for pixel the same as the widened passes'. Several milestones; the largest gain (run 2 16 % + picture 10 % + parts).
2. **A cheaper run 2's moby pass** (M15's own "next step"): run 2's moby pass redoes, for every moby, what run 1 did from the same
   state; only the mobys the two views decide differently need their own run. Exact by an oracle as M15's (`RAC3_VIEW_ORACLE=2`
   lists what differs). The inputs that make a moby's work view-dependent are known from M15: the drawn flag, the drop shadows' list
   0x21f0e0, the texture slots 0x2002f0, the skinning of mobys drawn only widened. A pose memo (as the records' memo, M25) for the
   mobys drawn in both views takes the pose 0x439e00 and the moby shadows 0x437b48 from run 1's results when their input bytes are
   the same. Up to the moby pass's 9 %, staged, each step with a `=2` check mode.
3. **The parts' walks** (20 %, in run 1's DMA waits): the widened packet's parts are walked and copied into the sink's stream because
   74 % of the bytes are live pages the game writes after the kick (M43). The sink reads its stream on its own thread, later, so a
   page can only be handed by reference if the game's next write to it waits for (or first copies it for) the sink: a copy-on-write
   per page, from the write path's page notes. Exact if done that way (the stream's bytes are the same), checked by
   `RAC3_PERF_VIEW_OVERLAY=2`'s comparison; the risk is the write path's cost on every frame's first write to such a page. To be
   prototyped and measured by the walks' byte counters before any timing.

### Recommendation

Start with **3** (exact by construction, contained in `ee_hw.cpp` / `view_widen.cpp`, measurable by the walks' byte counters, not only
by timing), then **2** (the pose memo first, then the moby shadows), and keep **1** as the milestone after RAC3's tie records are
ported for the native stage. Each step proved as this branch's first: RAM every frame and the screenshots on the five levels and the
two settings, plus its check mode; the full gate on a full build before any merge.

### Step 3 done: the parts' walks (W3)

- **Copy-on-write: not built; the case against it is an estimate, not a measurement.** The walk's copies are already made at the
  walk's end (M38), and the stream is then handed to the render thread (M31's handoff), which reads it while the game runs on: so the
  copies are needed unless every source page the game writes afterwards is saved first. M43 found ~74 % of the walked bytes (1080p
  widened) are memory's own pages the game rewrites after the kick. Measured at the player's settings (level 1, base binary): the
  game thread's memcpy under `walk_pend_run` is 509 of 12,612 samples, **4.0 % (~1 ms a frame)** - the ceiling of copy-on-write.
  Guarding the pages instead costs either a check in every store of the generated code or a page fault plus `mprotect` per rewritten
  page (estimated, not measured: ~400+ pages a frame at a few us each, of the order of the copies themselves), plus the write path's
  risk. Not measured: how many pending source bytes are rewritten before the sink reads them. At best a trade of ~1 ms for ~1 ms;
  left as is.
- **Merged pieces** (`RAC3_PERF_WALK_MERGE`, default on, commit 768dbaa): a noted piece that continues the last one in the stream and
  in its source extends it (to 64 KB). Exact: RAM hashes and shots identical to the x86-64-v3 build in all 10 proof runs, and
  `RAC3_PERF_WALK_COPY=2` compared every piece with its source (0 of 8-28 M differ per run). It removes only 7 % of the pieces (level 1,
  23.5 M -> 21.8 M over the whole run: the pieces average ~190 bytes, one per tag's data, scattered in memory - not the page table's 4 KB
  splits). 6 pairs: fps median 29.8 -> 33.2, game CPU 33.4 -> 29.8 ms, 4 of 6 faster - inside this machine's noise; kept as harmless,
  not counted as a win.
- What remains in the walks is the tag walking itself (`word_at` / `page_at` per tag, the tag decode), not the bytes moved. Next: step 2.

### Step 2's ceilings (run 2's own samples, player's settings, level 1, base binary)

Run 2 is 2,062 of 12,612 game-thread samples (16.3 %). Its moby pass is 9.0 %: the skinning hook 4.7 % (the jobs' memo already
takes ~52 % of the jobs, about every run-2 record: what remains is the memo's keys and `jobs_sync`), the shadow records'
`replace_shadow` 2.2 % (9,644 records, skinned in place and never memoized), the moby shadows 0x437b48 2.0 %, the pose 1.2 % (by
hand already). So the moby pieces are **at most ~5 % of the game thread** (~1 ms a frame): option 2 cannot remove run 2's cost; only
option 1 can. Increments in order: a shadow-record memo (as M25's records' memo, with a `=2` check), the moby shadows, the pose.

Also seen in the same samples: libc is 16.6 % of the game thread (memmove, memcmp, memset): the walks' copies 4.0 %, the skinning
hook and `jobs_sync` 3.8 %, `diff_runs` 1.7 %, `std::vector<uint8_t>::resize` 1.3 %, the scratchpad spans 1.0 %.

Each increment is judged by its subtree's share of the game thread in the same window, sampled before and after, and its hit, miss
and check counters - not by fps pairs, which on this machine cannot see 1 ms.

### Step 2a: the shadow records (measured, nothing to build)

The shadow records (`replace_shadow`, 7 % of the game thread over both runs, 2.2 % in run 2) already go through M25's records' memo
(`skin_record`): 3,497 hits and 6,147 misses on level 1 (frames to 3700). `RAC3_PERF_SKIN_RECMEMO_WHY=1` (new, a diagnostic: off by
default) counts each miss by how far the closest kept entry with the same parts got: no entry 7, vertex data 0, **light rows 3,108,
joints 3,032**, VU0's rows 0, normal table 0. With every record skinned once per run, a perfect memo would hit ~4,800 (half); it hits
3,497. The remaining misses in run 2 see light rows or joints other than run 1's for the same record (likely because the record's +0x40 rows and the
scratchpad's joints are made by the pass from the view and differ with the widened projection - not checked): not a memo's to take. The
records' own overhead (the 4 KB VU0 copy, the 8 KB vertex cache gathered per record in `replace`) is a few tenths of a percent.
Step 2 ends here; the moby shadows 0x437b48 and the pose (2.0 % and 1.2 % in run 2) are view-dependent in the same way (M29c's table)
and are left. Option 1's plan: `docs/perf-option1-plan.md`.

### W4: the journal's pages saved without a zero-fill (exact by construction)

`journal_touch` appended each saved page with `append_bytes` (a `resize`, which zero-fills, then a `memcpy`). The journal's storage is
now written over at an index and only grown past its largest size yet; `ee_journal_end_pages` hands it out at that size (the bytes
past the pages' unspecified: the callers index by pages only, `ee_journal.h` says so) and gets the caller's last storage back.
`RAC3_PERF_JOURNAL_NOFILL=0`: as before. (A first version shrank the storage to its pages when handing it out: every frame then grew
it again with a fill, and `resize` went from 1.0 % to 2.5 % - measured and fixed before committing.)

Sampled, level 1 at Daino's settings, same build otherwise: `journal_touch` 3.6 % -> 2.7 % of the game thread, `vector::resize` 1.0 %
-> gone. Proof: RAM every frame and the shots identical to the x86-64-v3 build in all 10 runs.

### Which GPU Daino plays on

Every timing in this report was taken with `scratch/tm.sh`, which forces the Radeon 890M's Vulkan driver. The engine picks the
discrete GPU by default (`vk_context.cpp`: discrete before integrated) and Daino's preferences name no device, so with the eGPU
attached he plays on the **RTX 4070 Ti**: level 1 at his settings there 34.8 fps, frame 28.7 ms, game thread 28.4 ms, GPU busy 8.5 ms
(`scratch/tm_auto.sh`, the GPU otherwise idle). So for him the game thread is the only limit; the 890M's GPU figures above apply
only without the eGPU. W4's saving is the 3.6 -> 2.7 % of `journal_touch` (its `resize` was inside it): ~0.9 points.

## 11 December: option 1 re-costed, the picture's side thread and the diff runs' storage (on the RTX 4070 Ti)

All timings below come from `scratch/tm_auto.sh` (the engine's own GPU choice, the RTX 4070 Ti), level 1 at Daino's settings, the
x86-64-v3 build of W4. The machine was loaded (load 9-10, about 7 other cores busy). The gate on the full build passed (`gate_perf4`,
`--no-build` after `gate_perf3`'s build: the oracle, 14 tours, guard census and trap).

- **Option 1, re-costed now that Daino has agreed the side bands may differ.** rac1's shadows are journaled reruns of each pass, made
  before the real pass and substituted in the chain by range. They need no page comparison, but every pass still runs twice. With the
  ties still run by the game (their instance records are not ported: the native stage is still on the camera), what a shadow design
  removes is the picture's page comparison (~2.5 ms), part of the journals (~0.5 ms) and run 1's shrub and tfrag passes (~0.5 ms),
  minus the substitution's own cost. That is **~2-2.5 ms of game thread**, below the plan's 3 ms threshold, for a rewrite of the
  picture. Parked until the native tie records exist, which bring the tie pass (0.73 ms) and the ties' lighting (~1.5 ms) into reach.
- **The picture and the parts on the side thread** (`RAC3_PERF_PICTURE_THREAD=1`, M38): 12 interleaved pairs. First 6: frame median
  20.9 -> 19.6 ms, 4 of 6 faster. Next 6: 2 of 6 faster, the medians the other way. **Inconclusive, stays off.**
- **The sampler's shares on the 4070 Ti** (12,470 game-thread samples, frames 3001-3700): the draw-frame hook 82 %, the moby pass 26 %
  (the skinning hook 14 %), the DMA walks' copies (`part_send` -> `hw_dma_walk_copy`) 20 %, the picture 8.8 %, the game's update 8.4 %.
  Self: libc 15 %, `memcpy` 8.6 %, `diff_runs` 2.5 %. About 9 % of self time is inlined SIMD helpers (`_mm_and_si128` and the like).
  Traced to their callers, these are spread over the VU0 emulation (the pose's joint matrices, `vu0d_set_c9`, `vu0_skin_fast`, the
  hand culls), with no single target.
- **The diff runs' storage** (tried, reverted): `picture_make_pages` made a new runs vector each page. A version that kept one vector
  from page to page and copied it into the pooled image's own was exact (RAM every frame and the shots identical to W4 in all 10 proof
  runs) but saved nothing: the picture stayed at 8.5-8.8 % of the game thread either way. The `std::vector<pair<uint16_t,uint16_t>>`
  self samples (1.2-1.8 %) are its readers, not its growth. One sampled run of that build crashed (SIGSEGV at frame ~3333). Four more
  sampled runs, two of that build and two of W4's, did not, so the crash was not reproduced. The change is reverted either way.

Next candidate: the walks' copies (20 %). The step is to hand the sink the pages that stay live until it reads them by reference
(M43 found 74 % of the bytes live), not to copy them. It needs the sink's read point ordered before the game's next write of those
pages.

## Plan: the moby skinning off the game thread, exactly (11 December)

**GPU skinning does not fit the Original picture.** Daino plays Original, which draws through the GS replica. The replica runs the
moby draws' VU1 programs on the CPU, on the vertices the skinning leaves in the frame packet, and those bytes are EE RAM. Skinning on
the GPU would leave EE RAM without them, which breaks the RAM-every-frame proof. It would also need a native moby renderer that is
pixel-identical to the replica. rac1 can do it because its MRP renderer draws the mobys itself. So "option 2" is done here as the
exact CPU version: the same bytes, made off the game thread. It does not touch `gs_gpu` or the engine.

**Where the skinning's game-thread time is** (12,470 samples on the 4070 Ti, frames 3001-3700, level 1):

- the skinning hook: 14.3 % in all;
- the shadow-mesh records (`replace_shadow`): 7.0 %. All 9,644 of them run in place, and each first waits for the loop's pending jobs
  (9,336 waits, 404 ms waited and 927 ms writing over the run);
- the other records: already on the workers (36,190 jobs) or taken by the memo (38,600 hits);
- the poses: 3.5 %;
- `jobs_sync`: 1.1 %.

**The ceiling:** the parts of the shadow records (`replace` inside `replace_shadow`, ~3.5 %) plus most of the waits. That is
**~1 ms a frame** at Daino's settings. The shadow tail (moby_skin_shadow_tail, ~2.8 %) stays on the game thread.

**Steps, each behind `RAC3_PERF_SKIN_SHADOW_JOB` (0 = today) and each proved with the RAM hash every frame plus the shots (proof.sh,
10 runs) and the loop check `RAC3_PERF_SKIN_THREAD=2`:**

1. **Census (testing).** For each shadow record, record what its tail reads: the scratchpad and VU0 ranges, and the cache entries
   that the record's own parts, the pending records, or the poses since then wrote. This decides whether the tail can be deferred.
2. **The parts as a job.** A shadow record whose rows and cache entries do not meet the pending records' becomes a job, as the other
   records are. Its tail is deferred to the loop's end and run there in the records' order, on the inputs it reads: vf25..vf31 as
   `replace_shadow` sets them, plus the parts' outputs from the job's results. The poses' later scratchpad writes stay as masks, the
   way M28d replays them.
3. **No wait at a shadow record** that has no dependency. The `sync()` before it goes, and only the loop's end writes.
4. **Measure** with sampler shares (the skinning hook's subtree before and after, in the same window) and interleaved pairs on the
   4070 Ti. Make it the default only if the proof is identical and the share falls.

**Step 1's result (11 December, from the code and M43's census; nothing built): the plan stops here.**

- **Deferring the tail needs its exact inputs.** M43's poison census showed the shadow tail reads the scratchpad's buffers
  (0x2000..0x37ff) as the loop's pending records leave them. It also reads VU0's data memory, which the later poses use too. So the
  tail can only run at the loop's end on a sandbox: the scratchpad and VU0 memory as they were at the record, with the pending
  records' outputs replayed into them up to that record. The sync loop can build that sandbox in order.
- **Putting the tail's writes back exactly is the blocker.** That needs to know, byte by byte, what the later poses, the later
  records' own writes and the loop's code wrote after the tail, on the scratchpad and in VU0 memory. A snapshot diff cannot tell: a
  later write of the same value is invisible to it, and the real run would keep that later value over the tail's. Tracking every
  scratchpad and VU0-memory write (the generated code's inline stores, the toSPR transfers, the hand-ported pose) is the per-byte
  last writer that M43 costed and declined.
- **The exact variant without deferral saves nothing.** It would make the shadow record's parts a job, wait, then run its tail in
  place. That only fills the game thread's waits at the syncs: 404 ms over 3,700 frames, ~0.1 ms a frame at most.

**Conclusion.** With the bytes kept exact, the skinning's remaining game-thread time cannot be moved for less than a write tracker on
the scratchpad and VU0 memory, and that tracker would cost a large part of the ~1 ms it frees. The levers left on this branch are
the native stages, which replace the emulated routines themselves, and option 1 once the native tie records exist.

## Plan: the native tie records (11 December)

**The goal.** Option 1's world piece A for the ties: a host tie decision for the wide frustum. It reads the level's tie instance
records and classes from host code and writes only host buffers, so it can run a second time without touching game state. Today the
ties are the obstacle (M29c): the hand cull 0x4afa28 is exact host code (M29b), but it writes game state that the rest of its pass
reads. That rest is still generated code.

**What the tie pass 0x4af6d0 (level 1) still runs as generated code** (lines are generated statements, about one per MIPS instruction):

| routine | lines | what it is | callees still generated |
|---|---:|---|---|
| 0x4b0990 | 1,312 | the VU0 micro-program routine (six VCALLMS, 198 VU0 operations) | 0x4b1280, 0x4b1d10, 0x4b1d38 |
| 0x4b1d60 | 772 | integer code | 0x4b1280, 0x4b279c, 0x4b27c4 |
| 0x4b2aa0 | 561 | integer code | 0x4b31e8, 0x4b3210 (150), 0x4b3330 (52) |
| 0x4af5e0 | 44 | | 0x4b27f0 (234) |
| 0x4b1280 | 110 | VU0 (36 operations) | |
| leaves | 34 each | 0x4b1d10, 0x4b1d38, 0x4b279c, 0x4b27c4, 0x4b31e8 (32) | |

Already by hand: the pass's own statements and the cull 0x4afa28 (`world_tie_hand.cpp`, M29b), the cull's callee 0x4b0964, and the
ties' lighting 0x4b3368 (`tie_light_hand.cpp`, M55). About 3,400 generated lines are left.

**Stages, each behind a knob, each proved with `=2` (the port against the generated routine on the same state, every call, on several
levels), then proof.sh (RAM every frame and the shots, 10 runs), the gate at the end of a stage:**

- **T1. The pass's remaining routines by hand, on every level through `LV()`,** the way M29b did the cull: 0x4b1280 and the leaves
  first, then 0x4b0990 (the VU0 one, on the VU0 ports `vu0_set_c9` / `vu0l_ops.h`, statement for statement where floats are made),
  0x4b1d60, 0x4b2aa0, 0x4af5e0. Knob `RAC3_PERF_TIE_REST_HAND` (0 = generated). Exact by construction and checked. By itself it
  saves only the dispatcher's and the generated code's overhead (the pass is ~5 % of the game thread with its lighting).
- **T2. The tie records.** The instance records, the classes, and what the pass writes per instance (the lists, the rows, the LOD,
  the fade, the culling's bits: the qwords in `tie_trace.h`) named and read through accessors (rac1's `lvd::` naming on RAC3's
  addresses), with the ported routines rewritten over them. The RAM layout stays as it is; this is a change of names, not of state.
- **T3. A pure tie decision.** The pass split into a decision (from the records and a view: which instances, which LOD, the fades,
  the rows) and its writes into game memory. The decision can run with a host view into host buffers. Proof: called with the game's own
  view, its buffers equal what the pass writes (`=2`); the game's own run is unchanged (RAM every frame).
- **T4. Option 1** on it (`RAC3_VIEW_SHADOWS`): the wide ties from T3's decision, shrub and tfrag from their hand culls the same way,
  and the mobys, effects and lists as journaled shadows. The comparator reports the 4:3 centre (must be identical) and the side
  bands (the bounded difference Daino accepted).

**Where.** On a branch of its own off `native/1.0` (`native/tie-records`), not on `perf/rac3-hotspots`: it is part of the native port.
It adds new files (`src/perf/world_tie_rest_hand.cpp` and its header) and touches `world_tie_hand.cpp` (the calls) and the build list.
The RAC3 thread is told those files before the first commit.
