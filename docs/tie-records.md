# Native tie records

The plan (T1-T4) is in `docs/perf.md` on `perf/rac3-hotspots`: native tie records unlock the widened picture from shadows
(option 1, ~3-4 ms at Daino's settings). This branch (`native/tie-records`, from `native/1.0`) carries the steps.

## T1: the tie pass's remaining routines by hand (done, 11 December)

- `tools/perf/tie_rest_port.py` turns level 1's generated code for the 15 routines the tie pass calls (roots 0x4af5e0, 0x4b0990,
  0x4b1d60, 0x4b2aa0 and their closure) into `src/perf/world_tie_rest_hand.cpp`: level addresses through the map (`LV`, `LVHI` for a
  kept lui half, `LV(outer)+offset` for an entry inside another routine's copy), masks such as 0x3f0000 left alone, the two computed
  callees as a choice between the ports, host routines through `lve::`.
- Switch: `RAC3_PERF_TIE_REST_HAND=1` (default 0). `world_tie_hand.cpp`'s tie pass calls the ports instead of the generated callees.
- Per level, once per overlay change, `world_tie_rest.cpp` checks that every address maps and that each routine's code hashes as
  level 1's; else that level runs the generated code. The hash is `norm_hash` with jump targets outside the routine taken as their
  level-1 address (a callee each level lays out elsewhere is the same call); the world culls keep the old hash.

Proofs (`scratch/proof.sh`, ref plus levels 2/23/26/29, each at the defaults and at Daino's settings, binary at bfac019+):
- check mode (`RAC3_PERF_WORLD_CULL_HAND=2`, the hand pass against the generated one every call): every level by hand, 0 differ
  in all 10 runs;
- switch off against on: RAM hash every frame and shots identical in all 10 runs.

T1 changes no frame time by itself (the ports are the generated code over the map); it is the base T2 rewrites.

## Next

- T2: name the tie records the ports read and write, and rewrite the ports over them (still proof.sh-identical).
- T3: the tie decision as a pure function into host buffers.
- T4: option 1 (`RAC3_VIEW_SHADOWS`) on T3, with the comparator (4:3 centre identical, side bands bounded).

## T2 survey (11 December): what the ports touch

`tools/perf/tie_rest_trace.py` builds a variant of the ports that logs each access site's address range. Levels 1 and 2 (3,700
frames): 547 sites, 399 run.

| region | sites | accesses | what |
|---|---:|---:|---|
| scratchpad 0x70000000.. | 219 | 9.3 M | the staging: the lists toSPR'd, the per-instance matrices and lights, the saved registers |
| EE heap 0x0174..0x01c8 | 58 | 2.6 M | the classes' data (pointer chains through `s4`, `t8`: 0x0174..0x01ab) and the instance records (+0x14 lhu/sh, +0x16, +0x1f: 0x01b9..0x01c7) |
| level data 0x1d5680.. | 61 | 0.54 M | the pass's globals 0x1e0f50..0x1e0f94 and the packet cursor 0x1e10e8, the lists 0x240880.., the frame packet (0x4fab..0x6b29, written by 0x4b27f0 at +0x24..+0x6c) |
| DMA / VU registers 0x1000.. | 54 | 89 k | toSPR / fromSPR (D8 / D9) set-ups and waits |
| core | 7 | 45 k | 0x1d4bb0 (0x4af5e0), 0x10b320 (0x4b1d60) |

Naming order: the globals first (one accessor each, read and written through the map), then the instance record (32 bytes, the
fields the cull and the lighting already describe: `world_tie_hand.cpp`, `tie_light_hand.cpp`), then the class record, then the
scratchpad layout the pass stages into (named offsets, the state stays in the scratchpad).

### T2 names so far

`src/perf/tie_records.h`: the pass's globals 0x1e0f50..0x1e0f94 and the packet cursor, its lists and class tables, and the tie
instance's fields. The ports read them by name (`tie_rest_port.py` writes `LV(tie_rec::kTies)`, and the instance's fields at the
sites the trace found on an instance: `tools/perf/tie_rest_trace.py` now also logs which sites land in the instance array and at
which offsets). Each step compiles to the same object code (the ports' `.text` compared byte for byte).

What reading 0x4b2aa0 gave: it is the ties' colour cache. Slots of 8-byte links (head, tail, free at 0x1e0f7c..0x1e0f84, the
links in RAM at *(0x1e0f88), staged at the scratchpad's 0x2000), the colours at *(0x1e0f8c) + slot * 16. Each frame it marks the
near list's ties, drops the slots of ties not drawn (instance +0x14 = 0xffff, +0x1f = 0xff), then gives each tie on the relight
list a slot of its size (+0x16), evicting from the tail, or marks it uncached when there is no room. 0x4b27f0 is the classes'
texture set-up for the frame packet; 0x4b0990 and 0x4b1d60 draw the near and middle lists.

### What the pass's rest writes (the state a second, wide run must not leave changed)

From the trace (every store site's range, levels 1 and 2) and the fromSPR transfers in the code:

| what | where | by |
|---|---|---|
| the frame packet and its cursor | *kCursor on (fromSPR from the scratchpad), kCursor | 0x4b0990, 0x4b1d60, 0x4b27f0 |
| the colour cache's head, tail, free | kCacheHead / kCacheTail / kCacheFree | 0x4b2aa0 |
| the colour cache's links | *kCacheLinks (fromSPR from the scratchpad's 0x2000, up to 0x2000 bytes) | 0x4b2aa0 |
| the instances' slot and uncached mark | instance +0x14, +0x1f | 0x4b2aa0 |
| the classes' texture state for the frame | 0x2404c0..0x243a9c (kClassTexWord, kClassTexFlag, kClassLod, ...) | 0x4b27f0 |
| (one word) | 0x1dbce0 | 0x4b0990 |

The colours themselves (*kCacheColours) are written by the lighting 0x4b3368 (tie_light_hand.cpp) for the relight list's ties.
The colour cache is the one piece of state that lives across frames: a tie's colours stay in their slot while it keeps being drawn.
For correctness this needs nothing new: option 1's shadows run on the EE journal that is always undone (docs/perf-option1-plan.md on
perf/rac3-hotspots), so a wide tie run's slots are rolled back with everything else. It is a cost and picture question: a tie that
appears only in the side bands has no slot (or a stale one) after the game's own run, so a host decision must light it (the lighting
journaled for just those ties), reuse what its slot holds, or use a flat fallback. Each gives a different cost and side-band
difference; T3 settles it after the decision itself.

## Baseline on the iGPU (11 December, Daino's rule: performance is signed off on the 890M)

`scratch/tm.sh rac3-tie4 igpu_dw_l1 DW 1 RAC3_VIEW_PASS_PROF=1` (3440 x 1440 widened, lod 4, fov 100, Original, level 1, 890M,
load ~7): frame 19.59 ms (51 fps, p99 22.5), game thread 19.5 ms and the frame bound by it, GPU busy 15.8 ms. Per draw frame, run 1
(the widened run) / run 2 (the game's own): tie 0.52 / 0.57 ms, tfrag 0.13 / 0.20, shrub 0.25 / 0.28, moby 2.55 / 2.17, sky 0.23 /
0.26; the whole draw-frame hook 15.4 ms.

So on the iGPU a game-thread saving moves the frame until the GPU's ~15.8 ms: up to ~3.8 ms. The ties' share of run 1 (0.52 ms plus
their lighting) is what T3's host decision can take out of run 1; the rest of option 1's ceiling is the picture's comparison, the
second journal and run 1's other passes (perf-option1-plan.md).

## T3 step 1: the tie decision alone (11 December)

`Cull::decide` (world_tie_hand.cpp) is the cull's decision without its writes: the classes and instances as the cull takes them, the
same bounding-sphere test (on the same SIMD locals), the same clip test and LOD choice on a copy of VU0's registers (as setup()
leaves them: the view), the lists' room and the pass's maximum counted the cull's way. Out, a tie each: its class and instance, LOD,
whether it needs clipping, alpha, morph factor and fade (VU floats' bits), world matrix index. It writes nothing but its vector and the
copy, which the caller restores.

`RAC3_PERF_TIE_DECIDE=2` runs it before the cull on every pass and compares with what the cull leaves in the scratchpad (the classes'
records and their LOD lists, LIFO; the ties to clip), the list words' packet slot bits excluded. proof.sh, all 10 runs: 0
differences (2.9 million ties decided in all), RAM every frame and shots identical to the switch-off run.

Next (T3 step 2): the decision from a view the host gives (the widened run's registers, or a wider frustum made from the game's
own), checked against the widened run's cull the same way; then the side bands' ties' colours.

## T3 step 2: the decision for a given view (12 December)

`Cull::decide` takes a `TieView`: VU0's registers as setup() leaves them in that view, the pass's maximum distance, the scale of the
classes' LOD distances. `RAC3_PERF_TIE_DECIDE=3` keeps the widened run's view and decision (run 1, itself checked against that run's
cull), then makes the wide decision again in the game's own run (run 2) from the game's own state and that view, and compares every
field in order. proof.sh, 10 runs, RAM every frame and shots identical to the switch-off run; the five at Daino's settings:
1,138,616 wide ties over 4,908 frames, 0 differences. So the wide decision needs nothing of the widened run but its view. The view is
still captured from that run: making it on the host (projection_setup_scaled's outputs without the run) is left.

| level (Daino's settings, lod 4) | wide ties only in the wide view | wide ties at another LOD than in the own run |
|---|---:|---:|
| 1 | 22.8 % | 49.2 % |
| 2 | 23.2 % | 56.3 % |
| 23 | 14.9 % | 56.8 % |
| 26 / 29 | 20.2 % | 51.2 % |

**What this means for the colours.** A slot holds a tie's colours for one LOD (instance +0x1f, its size +0x16), so the ties at
another LOD have no usable colours in the game's cache either: at these settings about 70 % of the wide ties (72-80 %), not only the
side bands'. Whether the widened run relights
them every frame today (its slots are undone with its journal) is to be measured. The candidate is a host cache of lit colours by (instance, LOD), kept across frames and relit on the cull's own
conditions (the relight bit, point lights); to be costed before it is built.

**Cost.** 150-290 us a decision on the loaded machine (load 10-12, not a sign-off figure), against ~520 us for the widened run's whole
tie pass at load ~7: a large part of what it would replace. It has to be made cheaper (or run off the game's thread) to pay.

## The wide run's lit colours kept (12 December)

The widened run lit every wide tie on every frame (about 175 a frame on level 1 at Daino's settings, against about 0.5 in the game's
own run): the slots it lights are undone with its journal. `RAC3_PERF_TIE_KEEP=1` (src/perf/tie_light.cpp) keeps a tie's colours on
the host by instance and LOD and puts them back in the slot that run gave it, while what they were made of is the same: the world
matrix, the light it picks (0x1f17c0 + 64 * the low nibble of +0x18), the sphere, the fields, the class's word at +0x4c, the size.
A tie with its relight bit is lit again (its other LODs forgotten); one with a blend or point lights is always lit by the routine;
another level forgets everything. The tie's source colours are not compared: they are taken to change only with the relight bit.

| level (widened, lod 4) | put back | lit | compared (=2) | differ |
|---|---:|---:|---:|---:|
| 1 | 254,948 | 1,380 | 254,948 | 0 |
| 2 | 285,047 | 1,708 | 285,047 | 0 |
| 23 | 130,614 | 1,323 | 130,614 | 0 |
| 26 | 85,178 | 1,128 | 85,178 | 0 |
| 29 | 85,148 | 1,095 | 85,148 | 0 |

proof.sh with =1 and with =2: RAM every frame and shots identical to the switch-off run, 10/10 each. Not covered by these runs: blends
and point lights (none met; both go to the routine). Off by default until its gain is measured on the 890M: the lighting it removes
took 1.06 ms of the game's thread a widened frame on a loaded machine (load 11, not a sign-off figure).

Two traps met on the way:
- `ee_ram_ptr_write(a, n)` has the journal look at the first and last page of a write only: a copy over three pages can leave the
  middle one unsaved, so not put back. Bulk writes go a page at a time.
- Never leave the lighting out to time it: the unlit slots hold other data and the packet made of them stopped the GPU (a ring reset
  on the 890M). `RAC3_PERF_TIE_LIGHT_AGAIN=n` makes it n times more instead, on the same picture.
