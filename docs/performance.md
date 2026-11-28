# Performance

After rac1-native-game's [Performance](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/performance.md) page: where a
frame's time goes in RAC3, what was changed to bring it down (M24 and M25, November 2026), how a change is measured and proved, and what
is left toward 60 frames a second with the view widened and Graphics Enhanced.

## A frame

Three threads carry a frame (status.md, [Rendering](rendering.md#the-threads)): the game's thread runs the game's update and its draw
frame (the EE's code, generated or ported by hand, with the DMA kicks walked there and handed to the sink), the DMA sink's thread runs
VIF1 / VU1 / the GS replica on those streams, the main thread draws the frame taken at the update's end (OpenGL or [Vulkan](vulkan.md))
while the next one updates. The scene workers build the world's and the mobys' scenes beside them. A frame costs the longest of these;
since M23 put the GPU's work on Vulkan, the longest is the game's thread: the profiler's `Game code (EE update)`.

On level 1 the game's thread spends most of a frame in the draw frame 0x4010d0 (the update 0x4b5368 is about a fifth of it): the moby
pass (poses, skinning, the moby and drop shadows), the world passes (tie, shrub, tfrag culls), the effects. In a view wider than 4:3
the draw frame runs twice (the [widened view](rendering.md#the-graphics-settings-m7)'s double run: widened for the picture, then in the
game's own view for the game's state), with the host's work around the two runs: the journals of EE memory, the picture (the bytes
the two runs leave differently), the packet's parts sent as the widened run built them.

## Measuring

- **The profiler** (`RAC3_FRAME_PROF=1 RAC3_PROFILER_DUMP=600`): per 600 host frames the stages' means and maxima; `Game code (EE
  update)` is the game's thread. Headless, deterministic (one game frame per host frame), so two builds run the same frames.
- **The sampler** (`RAC3_SAMPLE_PROF=<file>`, `RAC3_SAMPLE_FROM=<frame>`; `src/_devtools/sample_prof.cpp`): the program counter every
  millisecond of CPU time, per thread. M24 added `RAC3_SAMPLE_STACKS=<thread name>` (`rac3-game` for the game's thread): that
  thread's call stacks too (`<file>.stacks`, unwound by the unwind tables), for inclusive times: which caller a helper's time
  belongs to. The tools: `scratch/m24/incl.py` (inclusive shares, `-self`, `-callers`, `-under`), `hotpc.py` (the hottest
  addresses of a function, for `addr2line`), against the binary's `nm` (`addr2line` of the whole 1 GB binary is slow).
- The machine is shared (other projects' builds and games, load 6 to 9 throughout M24): a run's game code moved by up to a fifth
  from one run to the next. Timings are interleaved rounds (`scratch/m24/tm.sh`: frames 3001..3600 of the reference run, the
  defaults and the widened view with Graphics Enhanced at 1920 x 1080 Fill Screen), shares from the sampler (relative within a run,
  so steadier than times).

## Where the time went (M24, level 1)

Measured first, before porting anything. RAC3's profile was not rac1's: the largest items were the host's own work and one
skinning path, not the generated code's helpers.

| Item | Share of the game thread before | What it was |
|---|---|---|
| the DMA sink's hash | 23 % (4:3) | `sink_note` hashed every byte handed to the sink (FNV, a byte at a time); only the port check reads it |
| `vector<uint8_t>::insert` | 9 % (4:3) | GCC 15 at -O2 compiles the pointer-range insert to a byte loop: the world scene's stream captures, the journal's pages, the GS replica's queues |
| the double run's journals | ~15 % (widened) | `ee_journal_commit` turned every page the two runs wrote into byte runs, two small vectors each, made and freed every frame (malloc / free 13 %) |
| the picture and the parts | ~20 % (widened) | `picture_make` and `part_send` compared and merged byte by byte; every part saved, patched and restored every picture page |
| the shadow-mesh skinning | 37 % (4:3), 32 % (widened) | the ring records with a shadow mesh (+0x14, Ratchet's) ran the hand-written skinning 0x3f6ff0 with its VU0 program fed vertex by vertex (the EE / VU0 hand-offs: `run_until_blocked`'s spin check copying VU0's registers at every backward jump) |

## What was changed

Each behind a switch (`=0`: as before), each exact: the game's state (RAM every frame) and the pictures as before.

- **The sink's hash for the port check only** (`g_dma_sink_hash_on`, set by `RAC3_PORT_CHECK`).
- **Bytes appended by resize and memcpy** (`append_bytes`: `mrp_world_scene.cpp`, `view_widen.cpp`, `ee_memory.cpp`, `gs_emu.cpp`).
- **The DMA copy inside a journal** (`RAC3_PERF_DMA_COPY`): the chain's data read from RAM at once, also while a journal is on (a
  read saves nothing), not with a read watch or the access map on (`ee_read_watch_any`).
- **The double run's journals as pages** (`RAC3_PERF_VIEW_PAGES`): `ee_journal_end_pages` hands the journal's saved pages over; the
  widened run's pages are kept as it left them and memory put back (what `ee_journal_commit` + `ee_run_undo` did), the game's run's
  kept; `picture_make_pages` makes the same picture from them (a page's widened image is the widened run's page where its journal
  had it, else the bytes before the game's run).
- **The picture's runs** (always): eight bytes at a time (the first and last differing byte from the xor's bits: the same runs), and
  inside the widened packet's span only whether it differs (`part_send` copies that span whole and skips its runs).
- **The parts' merges** (`RAC3_PERF_VIEW_MERGE`): `m = wide where m == own` eight bytes at a time (a byte-equality mask).
- **The parts' lazy pages** (`RAC3_PERF_VIEW_LAZY`): a packet part puts a picture page in memory when its walk first reads it
  (`g_dma_read_hook`, called by the DMAC's walk before it reads RAM), not every page for every part; the pages the tail or the closing
  tag is written into first, as before. `=2`: each part walked both ways, the streams compared.
- **The shadow-mesh records replaced** (`RAC3_MRP_SKIN_SHADOW`): their parts by the CPU reference as the other records', then the
  routine's own tail (0x3f7d48, 0x3f8048..0x3f83a4: `src/game/ovl/moby_skin_shadow.cpp`, the generated statements as they are) skins
  the shadow mesh on VU0, from the registers it reads as the routine leaves them (vf25..vf27 VU0's 0xfc..0xfe, vf28..vf31 the record's
  rows 3, 4, 5, 7, the scratchpad's 0x1fd8 the record's +0x14). `=2`: the routine and the replacement from the same state at every
  such record, compared (32 MB of RAM, the scratchpad, VU0's data, the scratchpad channels' registers, the next record).
- **The reference with SSE rows** (`RAC3_PERF_SKIN_SIMD`, `src/mrp/moby_skin_simd.cpp`): skin_packet's four-lane rows as vectors, the
  same operations in the same order per lane. `=2`: both, compared per part.
- **The DMAC's walk** (always): the stream's storage kept between transfers and not zero-filled before the copy; MADR kept in a local
  while the tags are walked, written once (it was two lookups of the registers' map per tag).
- **Measured and left off**: the parts' skinning memo (`RAC3_PERF_SKIN_MEMO=1`: a part's skinning kept by the bytes it reads, the
  widened second run hitting the first's; `=2` checked, 0 differing): its key's bytes cost more than the reference it saves (widened
  33.3 -> 38.1 ms).

## Results

`Game code (EE update)` on the game thread, ms a frame (mean of the 600-frame window: level 1 frames 3001..3600 of the reference
run, the levels 3601..4200 after the warp), main's fbe17dd against M24's final build, two interleaved rounds on the loaded machine
(`scratch/m24/tm2.sh`; widened = Graphics Enhanced, 1920 x 1080 Fill Screen):

| | Defaults: main | M24 | Widened Enhanced: main | M24 |
|---|---|---|---|---|
| Level 1 | 14.0 / 12.2 | **7.7 / 6.9** | 42.8 / 43.6 | **24.2 / 24.7** |
| Level 2 | 14.6 / 9.5 | **5.2 / 5.3** | 29.1 / 34.5 | **16.1 / 15.0** |
| Level 3 | 5.9 / 5.8 | 3.2 / 3.0 | 17.9 / 17.9 | 9.0 / 10.5 |
| Level 31 | 3.5 / 4.7 | 2.6 / 3.5 | 14.6 / 15.5 | 8.8 / 9.8 |

(Level 20's window is a pause: 1.0-2.6 ms against 0.3-0.9.) The frames' maxima fell as much (level 1 widened 82-99 to 31-39 ms).
At the defaults the update now fits a sixtieth of a second on these levels; widened it does on levels 2, 3 and 31 but not on level 1
(about 24 ms: the second draw frame, below).

## Proving a change

`RAC3_RAMHASH=1` (EE RAM page by page, every frame) and the screenshots' hashes against the build before (main's binary), headless,
one run at a time: the reference run (to 4000), the tour (to 20,000: level 1 to its end and level 2), levels 2, 3, 8, 20, 31 (the
warp at 3100, `RAC3_CLOCK` fixed, to 5400), each in the defaults and widened with Graphics Enhanced (1920 x 1080 Fill Screen)
(`scratch/m24/proof.sh`); and the switches' check modes above.

Results (M24, the final build against main's fbe17dd, 14 runs each): EE RAM the same at every frame in every run (the reference run
4,000 frames, the tour 20,000, each level 5,400; defaults and widened Enhanced), every screenshot the same but level 8's 4250 and 4400
(defaults and widened): OpenGL's Z buffer views fixed (rendering.md "M24"); with `RAC3_GL_ZFX_SCISSOR=1` those are main's too.
The switches' checks: `RAC3_MRP_SKIN_SHADOW=2` the reference run to 4000, 6,246 shadow-mesh records, 0 differ;
`RAC3_PERF_SKIN_SIMD=2` widened to 4000, 924,173 parts, 0 differ; `RAC3_PERF_VIEW_LAZY=2` widened to 4000, every part (6,000+), 0
streams differ; `RAC3_PERF_SKIN_MEMO=2` 526,159 hits, 0 differ. No RAM difference accepted.

## M25: the second draw frame measured, the VU0 routines on a copy of VU0's registers, the records' skinning memo

### Measured first

The sampler on level 1 widened Enhanced (1920 x 1080 Fill Screen, frames 3000..3700, main's 1109044), inclusive shares of the game
thread: the draw frame 0x4010d0 82 % (both runs), the moby pass 42 % (its skinning 17 %, the moby shadows 0x437b48 12 % - the drop
shadows 0x4a0830 and the clipping 0x4a0b88 / 0x43c028 -, the pose 0x439e00 10 %), the next frame's packet kick 15 % (the DMAC's walk of
the widened packet's parts, the world scene's capture, the sink's queue), the tie pass 7 %, the shrub pass 6 %, the game's update
0x4b5368 7 %. `cop2_fmac` (the generated code's VU0 operations, out of line, ~150 instructions each with the flags) was most of the
routines' own time (70 to 90 % of 0x437b48's, 0x439e00's, 0x4a0830's samples). `RAC3_VIEW_PASS_PROF=1` per draw frame (ms, the
widened run / the game's own): the moby pass 3.9 / 3.9, tie 0.9 / 0.9, shrub 0.6 / 0.6, the sky 0.3 / 0.35, tfrag 0.3 / 0.3, the lists
0.2 / 0.2; the whole double run 17.5 ms, of which the passes 12.8, the packet's kick and the host's work around the runs the rest.

**The second draw frame, rac1's way, does not port as it is.** rac1 runs its draw frame once (the game's own) and re-runs only the moby
pass, the effects, the draw lists and the sky as journaled shadows; its world (tfrag, tie, shrub) is made by the host from the level's
tables with the widened frustum (`mrp_world_static`, `tfrag_decide`, the direct world), and its moby shadow pass is cheap because rac1's
MRP skins the mobys on the GPU from the poses (the shadow's skinning skipped, `RAC1_MRP_SKIP_FLIGHT` / the pose memo's records). RAC3's
renderer draws the world from the widened world passes' chain and the mobys from the CPU-skinned vertices in the chain
(mrp_scene.h: "rac1's GPU skinning from the poses is not used yet"). Run that way here, the shadows (the moby pass 3.9 ms, the world
passes 1.8 ms, the sky) cost what the widened run costs now: nothing is saved until (1) the world is decided by the host as rac1's
(RAC3's tie format is its own: the tie pass 0x4af6d0's cull 0x4afa28 and instance records to port, pixel for pixel the widened passes'
decisions for the pictures to stay the same), and (2) the moby skinning leaves the game's thread (the renderer skinning from the poses,
bit for bit the CPU reference's output, or the reference on a worker). Both are milestones of their own; M25 took the exact,
contained items first.

### What changed (each behind a switch, `=0`: as before; each exact)

- **The VU0 routines on a copy of VU0's registers** (`RAC3_PERF_VU0L`; `tools/vu0local/gen_vu0l.py`, `src/perf/vu0l_ops.h`,
  `src/perf/vu0l.cpp`). At build time a tool copies, out of level 1's generated unit (never kept in the repository: the copy is made in
  the build directory from `assets/generated/`), the functions reachable from the pose 0x439e00, the moby shadows 0x437b48, the drop
  shadows 0x4a0830, the tie 0x4af6d0, shrub 0x4a2198 and tfrag 0x4adbc0 passes, the sky 0x405768, the particles 0x45e810 and the decals
  0x402830 (83 functions), statement for statement, their VU0 macro operations rewritten onto a copy of VU0's registers (the 32 VF
  registers, ACC, Q, I, the MAC / status / clip flags) inline: an FMAC operation is cop2_fmac's steps (the operands clamped, the
  operation, the result through the MAC flag rules, the lanes written) with its flags kept as what makes them (the last operation's raw
  result and lanes, the sticky bits' lanes ORed) and made words only where read (CFC2, the copy written back); QMFC2 / QMTC2, CFC2 of the
  flags / Q / I, MOVE, MR32, ITOF, FTOI, ABS, CLIP, MAX / MINI, DIV / SQRT / RSQRT, WAITQ are done on the copy as VU0's routine
  (`vu_cop2.h`) does them; any other operation, a VU0 micro program, VIF0, a call out of the copies (the dispatcher, the kernel) and a
  hardware register's access write the copy back first and read it again after. Installed at the hook points inside the frame hooks'
  (the pose: moby_pass.cpp's moby_joints), on level 1 only (another level's code is its own). The check `=2` runs, at every call
  (`RAC3_PERF_VU0L_EVERY=n`: one in n), the unit's function and the copy from the same state and compares what each leaves: EE RAM
  (32 MB), the scratchpad, VU0 (its registers, flags, data memory, whether it runs), the exchange registers, sp, the result, the
  DMAC's scratchpad and VIF1 registers.
- **The records' skinning memo** (`RAC3_PERF_SKIN_RECMEMO`, `src/mrp/moby_skin_mrp.cpp`). The widened view's game's own run skins the
  mobys the picture's run skinned, from the same poses (M24 found the parts' inputs the same; its per-part memo gathered its key a
  vertex at a time and cost more than it saved). A record's whole work is kept (each part's positions and colours, VU0's rows it wrote,
  the vertex cache entries it wrote) with its inputs, and taken again when they are the same, compared in place: the parts' vertex
  data, the joints they name, VU0's rows read before the record writes them, the normal table, the light rows and the flat colour.
  `=2` skins every hit again on a copy and compares the positions, colours, VU0's rows and marks, the vertex cache and its marks.
  Also on every level (the skinning's hook is level-mapped) and at 4:3 (a moby not animating hits the frame before's).
- **The parts' vertex data decoded once** (always): kept by its address and size with its bytes, decoded again only when they change.
- **The DMA sink's queue not zero-filled** (always, `gs_display.cpp`): the queue's bytes appended without std::vector's zero-fill
  before the copy over them.

### Results

`Game code (EE update)`, ms a frame (mean of the 600-frame window as M24's; level 1 frames 3001..3600 of the reference run, the levels
3601..4200 after the warp), main's 1109044 against M25's final build, interleaved rounds on the shared machine (load 2 to 4; widened =
Graphics Enhanced, 1920 x 1080 Fill Screen):

| | Defaults: main | M25 | Widened Enhanced: main | M25 |
|---|---|---|---|---|
| Level 1 | 6.9 / 7.6 | 6.7 / 7.4 | 25.3 / 23.8 / 24.6 / 23.6 | **22.9 / 23.3 / 22.7 / 23.9** |
| Level 2 | 3.6 / 3.5 | 3.6 / 3.7 | 8.3 / 9.0 | 8.8 / 9.1 |
| Level 3 | 3.4 / 3.1 | 3.4 / 3.2 | 9.7 / 8.9 | 8.4 / 9.6 |
| Level 31 | 1.9 / 2.1 | 1.8 / 1.9 | 6.8 / 7.0 | 6.8 / 7.1 |

Level 1 widened: about 1 to 1.5 ms (5 %) less; the other levels within the noise (the copies are level 1's; the memo saves little
there). The sampler's view of level 1 widened after M25: `cop2_fmac` gone from the copied routines (their own statements are now
most of their time: the generated code's GPRs as 128-bit pairs, the accessors), the skinning's reference 9.2 to 4.6 % of the samples
(55 % of the records' skinning taken from the memo widened, 27 % at 4:3), the packet's kick now the largest single item (~19 %).
(Level 2's widened time here is about half M24's table's: the same window, main's binary; M24's runs were on a more loaded machine.)

The whole frame with Vulkan (headless, level 1 widened Enhanced 1920 x 1080, the window above): 45.7 frames a second, a frame 21.9 ms:
the GPU busy 20.7 ms (93 % of the frame, the Radeon 890M), the main thread's drawing 12.3 ms of CPU, the DMA sink 7.3 ms, the game
code 21.7 ms. **The GPU's work is a limit too**: under 16.7 ms of game code the frame would still be about 21 ms at this resolution
and Enhanced on this GPU (OpenGL: 32.9 ms of GPU).

### Proofs (M25)

The same as M24's (`scratch/m25/proof.sh`, `run.sh`): `RAC3_RAMHASH=1` every frame and the screenshots' hashes, main's 1109044 binary
against M25's, headless, one run at a time: the reference run (4000), the tour (20,000), levels 2, 3, 8, 20, 31 (5,400), each at the
defaults and widened Enhanced: EE RAM the same at every frame in all 14 runs (the reference run 4,000 frames, the tour 20,000,
each level 5,400), every screenshot the same (30 of them). No RAM difference accepted. The final build (comments changed since the
proved one) against the proved one: the reference run widened to 4000, every frame's RAM and its three pictures the same.

The check modes (the reference run to 3500 widened Enhanced unless said): `RAC3_PERF_VU0L=2` one call in five: the pose 12,650 calls,
the passes and the moby / drop shadows 249..384 each, 0 differ; one in three at the defaults: 9,862 and 174..320, 0 differ; level 2's
run (level 1 to the warp, every call): 35,015 and 1,122..1,510, 0 differ. `RAC3_PERF_SKIN_RECMEMO=2`: 34,984 hits widened, 7,873 at the
defaults, 28,687 on level 2's run (its own records after the warp among them), 0 differ.

## M27's baseline: the whole frame on the Radeon 890M (2026-11-28)

M25's GPU number (20.7 ms) may have been taken on the wrong GPU: the Vulkan device choice prefers a discrete GPU, and the runs did
not pin the driver then. Measured again with every run pinned to the integrated GPU (`VK_DRIVER_FILES=.../radeon_icd.json`,
`__GLX_VENDOR_LIBRARY_NAME=mesa`, `__EGL_VENDOR_LIBRARY_FILENAMES=.../50_mesa.json`); every log names `[vk] AMD Radeon 890M (RADV
STRIX1), Vulkan 1.4.335`. `scratch/m27/tm.sh <binary> <tag> <O4|OW|E4|EW> <ref|lN>`: headless, Vulkan, window 1920 x 1080, Render
Resolution x1.00, `RAC3_FRAME_PROF=1 RAC3_PROFILER_DUMP=600`, `RAC3_CLOCK` fixed; O = Graphics Original, E = Enhanced (its preset
High), 4 = Aspect 4:3 Original, W = Fill Screen (16:9, the widened view's double run). Level 1: frames 3001..3600 of the reference
run's pad script (Ratchet standing in the level). Levels 4 and 14 (the two slowest of the `levels` preset's runs): the reference run,
the debug menu's warp at 3100, frames 3601..4200, no pause presses. Main's binary (66f6bf6). ms a host frame (the frame's period;
the game thread's `Game code (EE update)`; the main thread's CPU time (the drawing's CPU side); `GPU busy`; the DMA sink thread's
busy time), two rounds where given:

| | frame | game thread | main thread CPU | GPU busy | DMA sink | limit |
|---|---|---|---|---|---|---|
| Level 1, Original 4:3 | 12.2 / 15.4 | 9.2 / 10.9 | 7.5 / 9.3 | 10.6 / 10.6 | 6.3 / 8.4 | fits |
| Level 1, Original widened | 16.0 / 20.8 | 15.5 / 20.0 | 7.1 / 10.2 | 13.2 / 13.6 | 5.9 / 7.7 | the game thread (borderline) |
| Level 1, Enhanced 4:3 | 21.0 / 23.5 | 15.2 / 15.6 | 14.5 / 15.5 | 20.3 / 20.3 | 9.0 / 10.4 | the GPU |
| Level 1, Enhanced widened | 25.6 / 30.5 | 20.9 / 27.7 | 14.2 / 17.0 | 23.3 / 25.5 | 8.9 / 11.1 | both (game thread and GPU) |
| Level 4, Original 4:3 | 39.7 / 39.1 | 5.6 / 8.3 | 9.9 / 11.9 | 18.1 / 14.1 | 37.7 / 38.7 | the DMA sink |
| Level 4, Original widened | 46.7 / 38.9 | 11.8 / 16.9 | 9.0 / 13.4 | 21.3 / 15.5 | 46.6 / 38.4 | the DMA sink |
| Level 4, Enhanced 4:3 | 55.7 | 7.9 | 16.6 | 38.2 | 52.4 | the DMA sink |
| Level 4, Enhanced widened | 38.5 | 11.7 | 10.4 | 25.9 | 38.5 | the DMA sink |
| Level 14, Original 4:3 | 50.7 / 39.3 | 5.1 / 6.1 | 8.6 / 9.4 | 14.9 / 6.9 | 50.5 / 39.0 | the DMA sink |
| Level 14, Original widened | 37.6 / 38.8 | 8.8 / 8.5 | 7.4 / 7.8 | 11.4 / 7.5 | 37.5 / 38.6 | the DMA sink |
| Level 14, Enhanced 4:3 | 37.1 | 4.9 | 8.2 | 19.8 | 36.9 | the DMA sink |
| Level 14, Enhanced widened | 37.8 | 9.5 | 9.1 | 21.3 | 37.6 | the DMA sink |

Caveats. The machine was shared (rac1's worktree builds ran throughout, load 7 to 12; the 890M shares the memory's bandwidth with the
CPU): the game thread moved by up to a third between rounds; every cell is one or two runs. Levels 4 and 14's windows are their
in-engine opening scenes (the letterboxed shots at 3900), not free play; a longer level 4 run (Original 4:3, to 7200, the free play at
7200 checked on its picture) gives the same: the DMA sink 40 to 46 ms in every window from 3601 on, the game thread 6 to 15 ms, the
GPU 15 to 22 ms. At 20 to 25 frames a second the GPU's busy time per frame is not steady (level 14 Original 4:3: 14.9 then 6.9 ms;
the iGPU's clocks): level 1's GPU numbers, near 60, are the ones to trust. The profiler has one GPU stage (`Draw: GS replica (2D, HUD,
MRP's GPU)`): which of the renderer's passes costs the GPU most is not visible yet.

What it says:

- **Level 1 Original reaches 60 at 4:3 and is at the limit widened** (16 to 21 ms, the game thread's double run; the GPU 13 ms
  fits). Original's GPU is not the limit on level 1. On level 4's free play Original 4:3 measured 14 to 22 ms of GPU, unsteady at
  22 to 25 frames a second: Original may be GPU-bound there; to judge once the sink is fixed.
- **Enhanced is GPU-bound on level 1**: 20.3 ms at 4:3, 23 to 25 widened, on the 890M. M25's 20.7 ms agrees: its logs are not
  kept, but M24's one kept Vulkan log, unpinned with two devices seen, names the 890M (`scratch/m24/g_l8_vk.log`), so the device
  choice took the 890M then. Next behind the GPU is the main thread's drawing (14 to 17 ms of CPU with Enhanced); widened, the
  game thread is over budget as well.
- **Levels 4 and 14 run at 20 to 27 frames a second in every setting, bound by the DMA sink**: a VU1 micro program with no port
  runs on the VU interpreter (`[VU1] no port for the microprogram started at 000`). `RAC3_VU_FALLBACK=1`, Original 4:3, the same
  window: level 4, micro image `b4806dac8d192647`, 766 starts in 4300 frames, 23.1 s on the interpreter (30 ms a start, about one a
  frame); level 17 the same image, 776 starts, 39.4 s (51 ms a start: the frame 57 ms, the sink 57 ms); level 2 the other image,
  `9af450868eac942e`, 777 starts, 30.8 s (40 ms a start: the frame 40 ms, the sink 40 ms; M24 / M25 timed only level 2's game
  thread, 3.6 ms); level 20's window is the pause menu (31 starts). The line is in 16 of the goldens' logs: levels 2, 4, 5, 9, 12, 14,
  17, 18, 19, 20, 22 and 29 (and the tour, on level 2); the cost is measured on 2, 4, 14 and 17, the others' still to measure.
  **This is the first thing "playable" needs**, before any of the game thread's work: those levels are held at 17 to 27 frames a
  second by it, whatever the settings. Two programs (two micro images at start 0x000) so far. A port is a VU1 set added to the generated programs
  (`tools/codegen/gen_world_vu.py`'s `SETS`), which changes the code generator's fingerprint (a regeneration: a decision for Daino);
  a port made at build time outside `tools/codegen/`, as M25's VU0 copies are (`tools/vu0local/`, into `build/`), may avoid that:
  to verify.

## What is left toward 60 frames a second

The game thread after M25 (level 1 widened Enhanced, ~23 ms): the moby pass both runs ~38 % (the skinning 16 %, the moby / drop shadows
12 %, the pose 7.5 %, the draw loop 3 %), the packet's kick ~19 % (the DMAC's walk of the widened parts, the world scene's capture, the
sink's queue, the picture's merges), the world passes ~12 %, the update 0x4b5368 7 %, the IOP's sound at the vsync ~2 %.

- **The second draw frame** (the largest): the host deciding the world as rac1 (`mrp_world_static`, `tfrag_decide`, the direct world:
  RAC3's tie and shrub records, the pictures the same as the widened passes'), then the moby pass as the only shadow - which pays only
  once its skinning leaves the game's thread: the renderer skinning from the poses (rac1's GPU skin_packet, or the CPU reference on the
  moby scene's worker, bit for bit the chain's vertices) for the picture's run, the records' memo for the game's own.
- **The packet's kick off the game's thread**: its DMAC walk must stay (the interrupts, the parts' handler 0x4c2908), but the copies of
  the stream (into the sink's queue, the world capture's ranges) could be made by the sink's thread from the packet's pages.
- **rac1's hand ports**: the copies above took the VU0 operations' share; what is left in those routines is the generated code's own
  form (the GPRs, the accessors), which a hand port organised by what the routine does (rac1's culls, drop shadows, `moby_joints`)
  removes.
- **The copies on every level** (the level map's addresses for each level's unit): not needed for levels 2, 3, 31 (under 10 ms).
- **VU0 ops without flags** (`vu0_nf`, one regeneration): for the code not copied; at most a few %.
- **The GPU** (above): 20.7 ms busy at 1920 x 1080 Enhanced on the 890M with Vulkan: its stages to profile (rac1's "GPU" rounds).

## Switches

| Variable | Off gives |
|---|---|
| `RAC3_PERF_VIEW_PAGES=0` | the double run's journals as byte runs, the picture from them (`picture_make`) |
| `RAC3_PERF_VIEW_MERGE=0` | the packet parts' merges byte by byte |
| `RAC3_PERF_VIEW_LAZY=0` | every picture page put in memory for every packet part (`=2`: both, the streams compared) |
| `RAC3_PERF_DMA_COPY=0` | the DMAC's walk reading a word at a time while a journal is on |
| `RAC3_MRP_SKIN_SHADOW=0` | the shadow-mesh records skinned by the routine (`=2`: both, compared) |
| `RAC3_PERF_SKIN_SIMD=0` | the reference's scalar skin_packet (`=2`: both, compared) |
| `RAC3_PERF_SKIN_MEMO=1` | (off by default) the parts' skinning memo (`=2`: every hit checked) |
| `RAC3_PERF_VU0L=0` | (M25) level 1's VU0 routines as generated (`=2`: the unit's function and the copy compared at each call; `RAC3_PERF_VU0L_EVERY=n` one in n) |
| `RAC3_PERF_SKIN_RECMEMO=0` | (M25) every record skinned by the reference (`=2`: every hit skinned again and compared) |
| `RAC3_GL_ZFX_SCISSOR=1` | (testing) OpenGL's Z buffer views copied under the scissor test, as before M24 (rendering.md "M24") |
| `RAC3_SAMPLE_STACKS=<thread>` | (testing) the sampler's call stacks of that thread |
