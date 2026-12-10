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
