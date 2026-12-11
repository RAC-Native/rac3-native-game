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
