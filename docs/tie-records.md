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
