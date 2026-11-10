# Performance

After rac1-native-game's [Performance](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/performance.md) page: where a
frame's time goes in RAC3, what was changed to bring it down (M24, November 2026), how a change is measured and proved, and what is
left toward 60 frames a second with the view widened and Graphics Enhanced.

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

## What is left toward 60 frames a second

The game thread after M24 (the sampler, level 1 widened Enhanced, inclusive shares): the moby skinning's replacement 12 % (the
reference itself, both runs), the moby shadows 0x437b48 12 % (with the clipping 0x4a0b88 / 0x43c028), the pose 0x439e00 10 %, the
drop shadows 0x4a0830 8 %, the tie pass 6 % (its cull 0x4afa28 4 %), the shrub pass 5 % (0x4a2200), the ties' lighting 0x4b3368 4 %,
the game's update 0x4b5368 5 %, the packet parts' walks 15 % (the stream to the sink and the world scene's capture: work the 4:3
frame has too, for the game's own packet). Most of the routines' own time is the VU0 macro ops (`cop2_fmac`, out of line, the flags
made at every op: 18 % of the samples).

- **The second draw frame**: a view wider than 4:3 still runs the whole draw frame twice. rac1 re-runs only the moby pass, the
  effects, the draw lists and the sky (its world drawn from the host's decisions, `RAC1_PERF_DIRECT_WORLD`); RAC3's world renderer
  still decodes the widened world passes' chain. That port (the direct world, then a shadow run of the moby pass only) is the largest
  item left.
- **rac1's hand ports**: the culls (`RAC1_WORLD_CULL_FAST`), the drop shadows and the moby shadows, the pose's loops in SIMD
  (`moby_joints`): rac1 measured 30-45 %, 9-14 % and a quarter off those stages. Each is a port of 300 to 1,700 generated lines with
  an oracle batch.
- **VU0 ops without flags** (`vu0_nf`): one regeneration and every level unit rebuilt. The flags are about a third of a `cop2_fmac`'s
  work, so at most about 6 % of the game thread; not done in M24.
- The skinning memo (above) and a finer journal were measured or weighed and left.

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
| `RAC3_GL_ZFX_SCISSOR=1` | (testing) OpenGL's Z buffer views copied under the scissor test, as before M24 (rendering.md "M24") |
| `RAC3_SAMPLE_STACKS=<thread>` | (testing) the sampler's call stacks of that thread |
