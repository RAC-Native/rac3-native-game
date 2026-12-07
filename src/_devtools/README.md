# `src/_devtools/` — openly invented development tools

Per [decision 3](../../docs/decisions.md), this directory holds code that is **openly invented** to
support development: rac1-native-game's debug menu (itself inspired by R&C1's hidden Insomniac debug
menu), carried over to RAC3 tab by tab, its addresses RAC3's. How to open it and what it changes:
[Settings: debug tools](../../docs/settings.md#debug-tools).

## Policy

- **Openly invented**: there is no `// orig:` requirement here. This code is *not* a port; do not
  pretend it is.
- **Compiled only when** the `RAC3_DEVTOOLS` CMake option is ON (the default). A build with
  `RAC3_DEVTOOLS=OFF` leaves this whole tree out.
- **Opened only with** `--debug-tools` or `RAC3_DEBUG_TOOLS=1` (or `RAC3_DEVMENU_SHOT` in a headless test).
- **No header from here may be `#include`d by** `src/game/` or `runtime/`. Only `src/host/` and
  other files in `src/_devtools/` may include them.
- **Uses ImGui freely**: that is the point.
- May read and write EE RAM and call the hardware layer in `runtime/`. It calls the game's own functions only through the
  dispatcher (`src/game/dispatch.h` `dispatch_tr`, the generated code), on the game's thread between game frames
  (`dev_menu_game_frame`, called by `src/host/main.cpp` after each game frame), with the register exchange and VU0's registers
  put back afterwards.

## The files

| file | what |
|---|---|
| `dev_menu.{h,cpp}` | the menu: its tabs, the per-frame cheats, the requests done between game frames, `RAC3_DEVMENU_DO` |
| `dev_profiler.{h,cpp}` | the Profiler tab and its overlay (the measuring: the engine's `engine/src/rac/profiler/host_profiler.{h,cpp}`) |
| `sample_prof.{h,cpp}` | `RAC3_SAMPLE_PROF`: a sampling profiler of the process (not in the menu) |

## The tabs

| tab | what it does here (RAC3) | from rac1 |
|---|---|---|
| Game | pause, single step, speed; the stats overlay; level, mode, frame; the disc and the data discs; the language byte 0x143a07 (the level's texts follow at the next level load); a state snapshot (EE RAM + scratchpad) | Game (+ Display's pipelining is RAC3_PIPELINE here) |
| Player | health 0x1a7430 and its maximum 0x142668, bolts 0x142660, god mode, infinite bolts; Kill Ratchet (health 0: the hero's own check puts him in his death state 0x39, sub-state 0x14, and the game respawns him); moving Ratchet by hand (F2 / L3); state, sub-state, movement mode, in hand; the position (a teleport), the facing, nudges, the camera, saved positions (`devmenu_positions.txt`) | Player (no checkpoint, no hoverboard: below) |
| Items | every item of the table 0x2c5640 with its name read from the level's own text (row +4, the bank `*(0x1dfd40)`): owned 0x142ca0, version 0x1425c0, ammo 0x1427f0 (the most: the version's row +0x8a); given by the game's `give_item` 0x416b38, equipped by 0x449ae8 (level 1's vendor's own pair); give all weapons / gadgets, refill, infinite ammo, take back; the quick select 0x1d4c60 | Items |
| Mobys | the list from `*(0x1e009c)` (0x100 a moby, to the state 0xff); the classes with their counts and update functions (+0x64); the mobys near Ratchet: go to, freeze (the game's own +0x34 bit 1, which the moby update 0x45b2b8 skips the update for), retire (the game's `moby_retire` 0x436220); inspect a moby (its record and its pvars +0x68) | Mobys |
| Camera | the game camera 0x1e2a40 (position, angles, matrix), Ratchet to the camera | Camera (no free camera: below) |
| Rendering | per MRP drawer (tfrag A, tie A, shrub A, the mobys' plain draws; `src/mrp/mrp_switches.h`): its batches made or the program's own path (the same picture: checked pixel for pixel), its batches drawn or hidden; the GS replica's primitives hidden by kind (`src/host/gs_display.h` `DisplayFilter`) and counted | Rendering (RAC3's renderer as it is: no world projection / mip / fog / LOD options yet) |
| Audio | the 989snd output gain, the movies' volume, the 989snd trace, the sounds playing | Audio (no option volumes / sound slots: below) |
| Levels | the 55 level slots; reload / go to: the game's own level exit (the next level 0x1dfbc4, the exit flag 0x1d6674 the main loop tests, as the game's own reload 0x4796b0 does) | Levels |
| Engine | the overlay, the moby list, the EE stack; the unported calls reached; an EE memory viewer and a word written | Engine |
| Profiler | below | Profiler |

### Left out, and where each comes back

- **Lights, Sun** (rac1's modern lighting: the light editor, the sun, interiors, ambient particles): RAC3 has no modern
  lighting yet (the MRP draws what the VU1 programs are given, `docs/mrp.md`). They come back with it, as tabs of their own
  after Rendering.
- **Textures** (rac1's texture pages and its replacement marks): RAC3's MRP has no texture set of its own yet (its batches
  sample the GS replica's textures).
- **Unlocks** (`dev_unlocks.cpp`: gold bolts, gold weapons, skill points, cheats, challenge mode, the planets): RAC3's are
  other things (titanium bolts, skill points, the Qwark vidcomics...) whose addresses are not known yet; only the challenge
  mode byte 0x142692 is (shown in Items). Comes back when their RE is done (`docs/reversing/`).
- **Hoverboard anywhere** (`dev_hoverboard.cpp`): R&C1's race board, not in RAC3.
- **The free camera**: rac1 draws its world with its own view; here the MRP draws what the VU1 programs are given, projected
  by the game's camera, which the camera update 0x3f3660 writes every frame (a direct call from the game update 0x4b5368)
  before the draw. The hook point is there now (0x3f3660 in `tools/codegen/gen/hooks.txt`; `src/mrp/frame_hooks.h`'s
  `g_after_camera` runs after the update, with the frame hooks installed): the free camera's view replaces the camera's
  there (to do).
- **The checkpoint** (rac1 0x13e090), **the option volumes** (0x15edec / 0x15edf0) and **the sound slots** (0x13e5c0): no
  matched function uses them, so tools/xmatch found no RAC3 address (`docs/reversing/xmatch.md`).
- **rac1's `item_give_quiet.h`** (an acquisition message a level's text table lacks, taken back): RAC3's `give_item` shows
  no message of its own (level 1's vendor shows its own), so the menu calls it as it is.

## The addresses, checked

Every address the menu uses was checked in a headless run (`RAC3_STATE_LOG` / `RAC3_WATCH` / `RAC3_POKE`, RAM dumps, and the
menu's own actions through `RAC3_DEVMENU_DO`), in level 1 from frame ~2950 of the reference run:

| what | RAC3 | tools/xmatch said | how it was checked |
|---|---|---|---|
| player block, position, angles | 0x1a4be0, +0x80, +0x90 | the same | Ratchet at (365.3, 103.2, 78.6), yaw 1.57; the camera 5 behind him |
| velocity, horizontal velocity | +0xf0, +0x110 | +0xe0 -> +0xf0, +0x100 -> +0x110 (the hero's diffs) | -0.015 standing |
| hero moby | +0x25c0 (0x1a71a0) | +0x2080 -> +0x25c0 | = the moby list's first moby, class 0 |
| hero state, sub-state | 0x1a71a4, +0x25cc | 0x1413d4 -> 0x1a71a4 | 0, then 0x39 / 0x14 when health is 0 |
| health | +0x2850 (0x1a7430) | +0x22a8 -> +0x2850 | 10 / 10 at the start; 0 kills him, the respawn puts 10 back |
| max health, bolts | 0x142668, 0x142660 | the same | 10, 0 |
| items owned, ammo | 0x142ca0, 0x1427f0 | the same | give_item(0x27): owned, 30 ammo; give_item(0x2f): 150 |
| item rows | 0x2c5640, **0xf0** a row | 0x179ac0 -> 0x2c5640 | the names: 0x27 "Shock Blaster", 0x2f "N60 Storm" ... (row +4, not +0x38) |
| in hand, quick select | 0x1a5e08, 0x1d4c60 | (main_loop.md) | equip(0x27): in hand 0x27; the ring 27 2f 77 |
| level, mode, frame in mode | 0x1d545c, 0x1d6694, 0x1dfbc0 | the same | 1, 0 in gameplay |
| moby list, static end | 0x1e009c, 0x1e00a0 | the same | 760 mobys to the state 0xff; class +0xaa (the vendor 3107 = 0xc23 at (359, 147, 100)), update +0x64 |
| camera | 0x1e2a40 | 0x166dc0 -> 0x1e2a40 | (365.3, 98.6, 80.6) behind Ratchet |
| language | **0x143a07** (byte) | 0x1d7be0 (1 vote: wrong) | languages.md; 0x1d7be0 holds -1 in gameplay |
| give_item, equip, moby_retire | 0x416b38, 0x449ae8, 0x436220 | moby_retire: none (rac1's 0x24eb68 unmatched) | retire found by its shape (state 0xfd / 0xfe against 0x1e00a0, the frame + 2, the grid's 0x80807f7f); 7 mobys of class 3171 retired |
| the moby no-update flag | +0x34 bit 1 | | 0x45b2b8 skips the update when set: class 3305 frozen |
| level exit | 0x1dfbc4, 0x1d6674 | | level 1 reloaded: mode 6, the loading, gameplay again at frame ~3400 |

## The profiler

The **Profiler** tab (`dev_profiler.cpp`; the measuring is the engine's `rac::prof`, `engine/src/rac/profiler/`, once rac1's, which the host's
loop, the GS replica's sink and the MRP's drawers call) shows where a host frame's time goes. It records only while the tab
is shown or its **Overlay** is on: closed, every zone is one relaxed atomic load and no GL query is made.
`RAC3_PROFILER_DUMP`, `RAC3_PROFILER_CSV` and `RAC3_PROFILER_TRACE` (`src/host/main.cpp`'s header) record without the menu,
also headless (and `RAC3_DEVMENU_SHOT=Profiler RAC3_PROFILER_OVERLAY=1` shows the tab and the overlay in a headless
screenshot).

The stages are RAC3's host as it is (`src/rac_game/profiler_zones.def`): the events and input; on the game thread (the pipelined frame,
`src/host/frame_pipe.h`) the game's code (`ee_thread_run`), the audio step, the game's waits for the DMA sink's thread, the
frame taken, the debug menu's per-frame work and the testing hooks; on the main thread the wait for the game thread, the wait
for the sink's thread to reach the frame's end, the GS replica's drawing (GPU-timed: the MRP's batches' GPU time is in it),
the MRP drawers' CPU side (terrain, ties, shrubs, mobys: CPU only, a zone per batch segment), the debug menu, the profiler's
own readback, screenshots, the 60 Hz pacing and the present. Workers: the DMA sink's thread and the game thread (busy and CPU
time per frame). rac1's game-code sub-stages (moby updates, hero, camera, the render passes) come back when the game's update
gets zones: its code is generated, without hook points there. rac1's MRP world / scene workers, GS chain worker, shadows,
AO and the rest are rac1's renderer's, not RAC3's. The GL objects are not tagged by owner yet (all "(untracked)").

Frame time graph, CPU / GPU stacked bars, a sortable table, the bottleneck (GPU-bound, the sink's thread, the game thread,
the main thread, the pacing), the threads' CPU %, the process's and the GPU's memory (Linux DRM, NVX / ATI meminfo), the GL
objects counted, CSV export and a Chrome trace: as rac1's (its README has the details).

## Testing

`RAC3_DEVMENU_SHOT=<tab>` opens the menu on that tab (the headless run's `screenshot.ppm` shows it).
`RAC3_DEVMENU_DO=<frame>:<action>[,..]` presses the menu's buttons at those game frames: `give:<hex item>`,
`equip:<hex item>`, `retire:<class>`, `freeze:<class>`, `unfreeze`, `kill`, `level:<n>`, `save`, `load`,
`move:<x>/<y>/<z>`, `select:<class>`, `mrpoff:<layer>`, `hide:<layer>`, `renderer:mrp1|batch`, `filter:vu|batches|2d`. For example, from the repository's root:

```bash
RAC3_DEBUG_TOOLS=1 RAC3_PAD_SCRIPT="$(cat scratch/pads.txt)" RAC3_HEADLESS=1 RAC3_FRAMES=3300 \
  RAC3_DEVMENU_DO="2950:equip:27,2960:give:2f,2970:retire:3171,2980:freeze:3305,3150:kill" \
  RAC3_STATE_LOG=25 RAC3_WATCH=142cc7:b,14288c,1a5e08,1d4c60,1a7430,1a71a4 ./build/rac3-native
```
