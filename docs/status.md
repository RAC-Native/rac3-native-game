# Status

**In testing.** The game runs from the boot to its levels, story and saves, with its sound and movies, on Linux and
Windows. A complete playthrough from the start to the end has not been confirmed yet. The known bugs are in the
[issues](https://github.com/RAC-Native/rac3-native-game/issues).

## The work so far, step by step

The notes below were written as each step was done: an early one may describe a limit that a later one removed.

**Phases 0 to 2 under way.** The skeleton is in place, and the first code of the disc is ported and proved:
the boot ELF's loader, which unpacks the game.

- The hardware layer (`runtime/`: EE memory, the coroutine, the EE's float rounding, timer 1, the
  R5900 and VU interpreters, the GS replica for the 2D) is carried over from rac1-native-game and builds.
- The setup checks the disc (North American `SCUS-97353` or European `SCES-52456`), links it, extracts
  the boot ELF and builds the game. Other discs can be listed as data discs ([Decisions](decisions.md#14-several-discs-one-code-disc-other-discs-as-data)).
- `rac3-native` loads the boot ELF into EE memory and runs it on the game's coroutine:
  - the loader (`src/game/loader/`), proved by [oracle](oracle.md) batch 1;
  - the crt0, `_InitSys` and `main` (`src/game/core/`, the unit `core_init` generated), batches 3 and 4;
  - the front end's start `boot_init` 0x3982e0 and its ~300 callees (the unit `front_init`, generated from the game's
    code by `tools/codegen`): proved by batch 4 against the original over the whole of EE memory. It reads SYSTEM.CNF
    and the TOC, sends the IOP its modules, starts the CD, the pad, the memory card, the sound driver, the stash.
  - the front end's loop `boot_main` 0x381280 (the unit `front_main`, generated; not proved yet: it needs a batch per
    frame): the splash text, the opening movies (the host's stand-in for the movie player, `src/game/lib/libmovie.h`,
    FFmpeg; START skips them, as the game's own test), the main menu, NEW GAME with its save prompts, the new game's
    cinematics, the level's read;
  - level 1's code (the unit `level1`, generated from the level's own image, `tools/codegen/level_image.py`): loaded
    by `load_overlay` 0x13aff8, its functions apart from the boot module's in the dispatcher (overlay 1). It loads and
    runs its frame loop; its 3D is drawn by the MRP (decision 4, [`docs/mrp.md`](mrp.md)) from what the VU1 programs
    are given, pixel for pixel the picture of the VU1 programs ported (decision 5, `src/game/vu/vu_programs.h`: the
    reference, and the path of what the MRP does not draw). Every function the level's code reaches by address (its
    modes' enter / leave functions, the GUI pages' callbacks, the mobys' update pointers: a pointer taken in its code or
    held in its data) is generated too, 5483 functions. The pause menu (START, mode 3) and the map (SELECT) work, the pause menu over the frame stored when
    it opened (the GS's local -> host transfer, `runtime/gs/gs_store.h`, the host's render target written into the
    replica's memory). The same transfer of a Z format reads the host's depth buffer mapped back to GS Z: the occlusion
    queries (0x405580, a 16 x 8 Z32 area each) by which the sun's lens flare (0x34ee28) fades behind the scenery; before,
    they read 0 and the flare showed whole behind walls and rocks. The HUD (health, experience, bolts), the quick select ring and the dialogue's subtitles show.
    A new game starts with the wrench and gadgets only: the Shock Blaster (item 0x27) comes from the vendor once
    Ratchet walks into the first scene's trigger ahead of the start, its scene played (`docs/reversing/main_loop.md`,
    "The inventory"); then the WEAPONS page and the quick select show it, as on the PS2. Played to its end (the triggers
    along the route reached by a test's teleport, `RAC3_POKE`; the first by walking, `RAC3_AUTOPILOT`): the fights,
    damage, death and the respawn at the start (also from a fall), bolts, the Rangers' scenes, the dropship's flight, the
    end's scene and movie, Ratchet's ship leaving; then level 2's overlay loads and stops at its entry 0x3c78c8, not
    generated yet ([main_loop.md](reversing/main_loop.md#level-1s-route-and-its-end)). Walking about level 1 runs its
    hand-written clipping routines (0x4a16e8 / 0x4a16f8 / 0x4a1c40, which call their own code by `jalr t1,t0` and
    `jalr a2,a3`): generated since the generator handles those (`tools/codegen/README.md`); before, walking ahead from
    the start ended the run (`TODO_PORT` 0x4a1754, then a store to 0x10000000).
  - the sound ([`docs/audio.md`](audio.md)): the IOP's 989snd driver on OpenGOAL's reimplementation (rac1-native-game's,
    with what RAC3's driver adds: its group volume, the duckers), the banks (the front end's, level 1's), the music and
    dialogue streams (stereo pairs), the movies' sound; heard through miniaudio, or written to a WAV file
    (`RAC3_AUDIO_WAV`). The front end plays no music: its code asks for none ([Audio](audio.md#open)).
  - the VU1 programs of the 3D (tfrag, tie, shrub, mobys, particles, set 8) are generated from the core's MPG data
    (`tools/codegen/gen_world_vu.py`, rac1-native-game's vu2cpp): tfrag A and B and shrub B are Ratchet & Clank 1's,
    word for word; shrub A and the mobys' differ by a few instructions; the ties' are RAC3's own. Set 8 (0x10f508,
    uploaded by 0x4051b8 for 16 mobys' draws: textured strips, the ships' exhausts and heat strips) was skipped until it
    had its port; a program no port stands for now runs on the VU interpreter (decision 5) instead of being skipped. `RAC3_VU_SELFCHECK=1`
    runs every start on the VU interpreter as well: about a million starts of level 1, none different. The VU0 sets
    (the mobys' skinning, Ratchet & Clank 1's word for word, and the three beside it) are generated too: EE memory at
    frame 2500 is the same, byte for byte, with them and with the VU0 interpreter (`RAC3_VU0_INTERP=1`).
  - the MRP ([`docs/mrp.md`](mrp.md), `src/mrp/`): tfrag A (a compute shader runs its steps), shrub A, tie A (with
    its culling) and the mobys' plain draws drawn by the GPU as batches inside the GS replica's order, the mobys'
    skinning replaced by its CPU reference; each checked at 0 differences (the CPU against the program's kicks, the GPU
    against the CPU, both pictures each frame). Still on their programs: the clipping draws (tfrag B, shrub B, tie B,
    the mobys' 0x00a), the particles, tie A's colour-replacing starts: about 0.7 ms a frame. The sky has no VU1
    program (the EE's own packets).
  - a gameplay frame of level 1 (`RAC3_FRAME_PROF=1`, frames 2500-3000) on three threads: the game's code about 8 ms
    (the mobys' VU0 / COP2 skinning the most of it), the DMA sink (VIF1 / VU1 / GS replica / MRP batches) about 8.5 ms
    on its own thread, the drawing about 4-5 ms; a frame every 9-11 ms unpaced, the 60 Hz pacing with no picture late
    (all on one thread before: 15.6 + 4.3 ms, about 20 ms; about 150 ms before the MRP). `RAC3_SAMPLE_PROF=<file>` with
    `RAC3_SAMPLE_FROM=<frame>`: a sampling profiler (`src/_devtools/`; each named thread's samples in `<file>.<name>`
    too); `RAC3_MRP_PROF=1`: the VU1 starts' time.
  - the pipelined frame (`src/host/frame_pipe.h`, on by default, `RAC3_PIPELINE=0` the frames in a row): the game's
    frames run on a thread of their own, the host's thread draws frame N while frame N + 1 updates (one frame of input
    latency); a frame's time is the longer of the two instead of their sum. The pictures, screenshots and RAM dumps are
    those of the frames in a row, byte for byte. Off in the testing modes that draw from the update (`RAC3_GS_DISPLAY`,
    `RAC3_WORLD_MRP_CHECK`, the MRP's checks); the debug menu open runs the frames in a row. A render target the drawing makes is
    cleared whole (before, under the drawing's scissor box: the rest was the GPU's memory, a garbage band across the frame's bottom
    in one run of a few, `gs_draw.cpp` `clear_whole`): runs are the same, pipelined or not.
  - the DMA sink on a thread of its own (`src/host/gs_display.h`, on by default, `RAC3_SINK_THREAD=0` on the game's
    thread): the VIF1 / VU1 / GS replica / MRP batches run on the DMA transfers' copies in their order while the game's
    code goes on; the frame is taken there at a mark the game's frame end leaves in the queue. The game's thread waits for
    it only where it reads what the sink makes: a GS -> EE transfer, CSR (FINISH). Off in the same testing modes and with
    `RAC3_MRP_PROF`.
  - the frame pacing (`Pacer`, `src/host/main.cpp`): the game runs at 60 Hz whatever the display's refresh -- the monitor
    the window is on, followed when it is moved (on Wayland, which hides a window's place, the Monitor row's) --: a refresh
    that divides into 60 Hz sets the swap interval (60 Hz: 1, 120 Hz: 2 ...); any other (75, 144, 165 Hz ...), or
    `RAC3_VSYNC=0`, presents each picture at the next 1/60 s step of a clock. `RAC3_PACE=1` paces a headless run so
    (`RAC3_FRAME_PROF` counts the pictures late).
  - the wait for the display before the pad is read (`src/host/input_wait.h`, the engine's `rac::platform::FrameWait`, its
    docs/input-delay.md; with an engine that has it, after 0.1.31): with V-Sync on at 60 Hz nothing but the full swapchain held the loop
    back, so each picture was shown several refreshes after its pad was read. `RAC3_FRAME_QUEUE=0`: no wait, as before; `=<n>`: n pictures in
    the queue; `RAC3_LATENCY=1`: the delay measured, a line every 10 s. Vulkan and Direct3D 12; OpenGL as before.
  - the renderer's port from rac1-native-game ([`docs/renderer-port.md`](renderer-port.md)): the draw frame's hook points
    and the passes' ranges (M0, M1); level 1's draw frame 0x4010d0, its moby pass group (0x438120 and its mode-2 form
    0x4009b8 among them) and the moby draw loop 0x43ea78 ported by hand from rac1's (M2, `src/game/render/`,
    `src/game/ovl/`), on by default: checked call by call against the generated originals in place (`RAC3_PORT_CHECK`,
    `src/host/port_check.h`), 0 differences over frames 2900-4500 and the tour to frame 20,000; EE memory and the pictures
    at frames 3500 / 4000 the same with them on and off. M4: rac1's world renderer (`src/render/`, [`docs/rendering.md`](rendering.md);
    `RAC3_RENDERER=mrp1` or the debug menu's Rendering tab, the batch MRP the default): tfrag, tie and shrub drawn from the setup's
    assets with the scene a private VU1 decodes from the world passes' chain, inside the GS replica's order; its scene checked
    against the real programs' kicks (6 million draw starts of the tour, 13 tfrag B starts differing by an ADC bit) and its terrain's
    compute program against the CPU reference (29 million vertices, 0 differing). M5: rac1's moby renderer (`src/render/mrp_scene`,
    `mrp_moby_renderer`): with `RAC3_RENDERER=mrp1` the mobys too, from the setup's moby assets with the scene M2's hand ports'
    observers give and a private VU1 decodes from the draw loops' chain (the replica runs it dry); the clipping draws and the packets
    the assets lack on their program, drawn as the replica draws them; checked against the real moby program's kicks (the tour to
    frame 20,000: 3.0 million moby draw starts, 0 differing). The level's assets are read at its load, not at its first frame. M6 (done): the sky and the
    particles drawn by it too (their ranges walked, the replica's pictures as textures), projection 0 from the game's view
    (`src/render/render_view.h`) with the GS's Z as the shared depth; rac1's renderer is now the default (`RAC3_RENDERER=batch` the
    batch MRP). M7 (in progress): the Graphics settings ([settings.md](settings.md#graphics)): the window's rows, the 3D at the
    window's resolution, the widened view (16:9 to 32:9, the field of view; the game's state the same as at 4:3, EE memory byte for
    byte at every frame: each draw frame run twice, widened for the picture and in the game's own view; a single run with targeted
    fixes as a testing mode, not exact yet; the HUD kept 4:3 in the middle), texture detail; kept in
    `graphics_options.txt`, set from the in-game Graphics page (Pause > Options > Graphics, the game's own Audio / Visual screen with our rows) and the debug menu; the game's own 16:9 and Progressive Scan rows
    no longer offered (Audio / Visual). M8: the HUD's corner panels to the wide picture's corners (the HUD row), Level of Detail (the
    passes' LOD distances scaled in the widened view's picture run), two of rac1's performance changes ([rendering.md](rendering.md#m8-the-huds-wide-layout-level-of-detail-the-sky-gap-performance-2026-11-04)).
    M9: the pause menu in a widened view (was black), the right edge's black band, the level-end cutscene's letterbox bars in a
    widened view, rac1's last two performance items (the world's alpha test held opaque, the instances' memo): rendering.md from
    "The pause menu in a view already widened".
  - **M10: the levels after level 1 and the main menu's Options.** Levels 2..13 (the story's first planets after Veldin) are
    generated as level 1 is, each from its own image (`tools/codegen/level_unit.py`, no hand-written input per level: its
    callbacks found as level 1's were, level 1's listed ones at their copies), an object library of its own. The host's code
    written against level 1's addresses (the hand ports, the hooks, the renderer's observers, the widened view, the HUD's wide
    layout, LOD, the pages, the debug menu) reads them through the level map (`src/game/level_map.h`, `LV()`;
    `tools/codegen/level_map.py`: level 1's functions and globals paired with each level's, the README's "The other levels"), and
    each hook is installed once under level 1's address. Reached by the debug menu's level exit (`RAC3_DEVMENU_DO=<frame>:level:<n>`)
    and level 1's own end (the tour: level 1 played to its end enters level 2 at frame 19,191 and plays it; level 1's part the same
    RAM at every frame as M9's binary). Proofs (headless, levels 2..13, 5,400 frames each from the reference run's input, the
    warp at 3100): no unported call, no address the map lacks; the hand ports checked call by call against their generated
    originals on every level (`RAC3_PORT_CHECK`, render_frame 533..1,614 calls a level, moby_draw_loop 533..1,614; on level 3
    also moby_pass 785 and moby_pass_mode2 51): 0 differ; EE memory with the hooks on and off (`RAC3_LEVEL_MAPS=0`, the batch
    MRP in both) the same at every frame on all twelve. With rac1's renderer the game's state differs from the batch MRP's by a
    picture some levels read back from the GS into EE memory (level 3 at 3803, 0x6cca81..0x744046): the two renderers' pixels,
    not the hooks. The widened view (32:9) on levels 2, 4, 9: the game's course the same (its state log, every MB of EE memory
    but the one holding that picture: the widened picture read back, as the lens flare's occlusion). Level 8's picture was wrong
    in both renderers and with the hooks off (white, striped): the GS's views of the Z buffer its depth haze draws (rendering.md
    "Level 8's white, striped picture"), drawn on the host's depth buffer since M11. Peak RSS 0.5..0.9 GB a run. The main menu's
    Options has the Graphics and Controls pages (`src/game/front/fe_pages.h`, settings.md "The main menu's Options").
  - **M11: every story level (2026-11-06).** Levels 14, 16..24, 26..36 generated and built as levels 2..13 (`level_unit.py`
    LEVELS; 15, 25, 37, 38 are empty slots): all 33 levels after level 1 run. Proofs as M10's (headless, 5,400 frames each,
    the warp at 3100): no crash, no unported call, no address the map lacks, no instruction the interpreter lacks; the port
    checks 0 differ on every level (render_frame 788..1,230 calls a level; levels 20, 26, 29 pause early: 32 render_frame and
    390 moby_pass calls from frame 3101); EE memory with the hooks on and off the same at every frame on all 23, the clock
    fixed (`RAC3_CLOCK`). Found on the way: the interpreter lacked PMAXH / PMINH (level 31's code: an "unsupported MMI" flood
    from frame 3603); the hooks-off reference called 0x0 at the in-level movies of levels 31..35 (the movie player's pad read
    now mapped with or without `RAC3_LEVEL_MAPS`); level 16 reads the clock (`sceCdReadClock`), so two runs started at
    different times differed from frame 3515 whatever the settings. Level 1's reference run: RAM the same as before at every
    frame, frame 4000 the same picture. Peak RSS 0.5..0.95 GB a run. The widened view's 4:3 picture for the scene skip's read
    back was tried and is not exact (settings.md "Another picture read back").
  - **M12: rac1's modern lighting (2026-11-06)**, [lighting.md](lighting.md): Lighting (Original, Low, Medium, High: the sun's
    cascaded shadows from the hero's light sets 0x1f17c0, the world and the mobys relit by the sun), Shadow Strength, Shadow Distance,
    Dynamic Shadows and Secondary Lights (the game's point lights' cube shadows; never lit in the runs made), Ambient Occlusion, Sun
    Rays, on the Graphics page and in the preferences, all off by default. Defaults: RAM and pictures the same as main's on the
    reference run, the tour and levels 2, 3, 8, 20; everything on: RAM the same at every frame.
  - **M13: the interiors and the point lights (2026-11-06)**, [lighting.md](lighting.md#interiors-m13): the sun off in the
    interiors (a table of ours: levels 3, 6, 8, 21, 23, 24, 28 whole, level 10 where the hero is lit with set 1: nothing in the game's
    data says indoors, a survey of every level found none), faded as rac1's; the point lights reversed: the zone lights' radius is 0
    in every level's data (the game never lights with them), the dynamic lights come from `light_add` 0x421f08 in ten mobys'
    functions and were never in use in the runs; Secondary Lights All adds the zone lights with a reach of ours. Defaults: RAM and
    pictures the same as main's (reference run, tour, levels 2, 3, 8, 20); everything on: RAM as M12 (the read back alone).
  - **M14: rac1's ambient particles (2026-11-06)**, [particles.md](particles.md): Ambient Particles (Off, Low, High) on the Graphics
    page and in the preferences, off by default: dust, ash, motes, fireflies around the camera on the levels a table of ours names
    (1, 2, 8, 9, 14, 17, 18, 19, 28), lit by the zone's light, tinted and fogged by the fog the frame draws with, kept out of the
    interiors' table's places; soft against the 3D's depth. Defaults: RAM and pictures the same as main's (reference run, tour, levels
    2, 3, 8, 20); High: RAM the same but for level 2's read back picture (MBs 6, 7). Materials, water and grass: studied, a proposal
    ([materials.md](materials.md)), not built.
  - **M15: the widened view's single run (2026-11-08)**, settings.md "The single run", rendering.md "M15": the draw frame run once as
    steps, each run in the game's own world then widened, the own world kept beside the picture's (memory, the packet buffers, the
    registers, VU0, the hardware's registers) and put in memory at the frame's end. Against 4:3 (16:9, 32:9, field of view x1.50; the
    reference run, the tour, levels 2, 3, 8, 20): the game's state the same at every frame but for the sun flare's known frames and
    some bytes of the frame packet buffers (the moby skinning's area at their far end; seen at level changes); the pictures the
    double run's. Not faster than the double run on the tour (337 s against 316 s, 4:3 192 s): the double run stays the default,
    `RAC3_VIEW_RUNS=1` the single run. A fix for both: a packet part's kick goes to the newest picture of its buffer (the tour's
    level load at 9074 left one half sent).
  - **M16: the multiplayer levels assessed by a run (2026-11-09)**, [multiplayer.md](reversing/multiplayer.md) §0: the main
    menu's MULTIPLAYER leaves the game by LoadExecPS2 for another executable of the disc, `I5BOOTN.ELF` (argv: the boot
    options, `BOPT=`; nothing else handed off), packed by the same stub; levels 39..55 run on its core (0x100000..0x241b80,
    SCUS's relinked with the network's libraries, 3.5 times its code), and the region below their records is that core's
    data. `rac3-unpack` unpacks it (the setup: `assets/dumps/rac3_mp_main.bin`). Not ported: the host's LoadExecPS2, the second
    program (its core and front end as units, the dispatcher per program, its IOP modules), then the levels; MULTIPLAYER
    stops the game at the menu (scePadEnd 0x12ef10, no host stand-in, retries its RPC for ever).
  - **M17: rac1's player features inventoried, the first global ones ported (2026-11-09)**, [port-inventory.md](port-inventory.md):
    every rac1 option against rac3's (have, missing, kind, estimate, order). Ported: the Advanced page (Pause > Options and the main
    menu's Options, in the Subtitles entry's place: Subtitles moved onto it) with Pause on Focus Loss and Intro Movies (ours,
    `advanced_options.txt`), the Language row's five languages (the PAL build's cycle on the NTSC code; German and Italian run from
    the NTSC disc) and rac1's `console.txt` ([settings.md](settings.md#advanced-m17)). Defaults: RAM every frame and the pictures the
    same as main's (reference run, tour); Pause on Focus Loss on and held 100 turns: the same; the others' differences listed there.
  - **M18: rac1's Graphics switch and presets, its other occlusion modes (2026-11-09)**: Graphics: Original / Enhanced (the PS2's
    picture, every enhancement row ignored and hidden; the one gate `enhance::graphics_enhancements`), Preset Low / Medium / High
    (rac1's table, Custom when the rows match none), Lighting Original (the sun off everywhere, the effects on top), rac1's keys
    `graphics` / `lighting_quality` with the old `lighting` read and written ([settings.md](settings.md#graphics-original--enhanced-and-the-presets-m18));
    Ambient Occlusion's SSAO+, HBAO, GTAO, MXAO and their 1/2 in the view's space of the post pass ([lighting.md](lighting.md#the-other-occlusion-modes-m18));
    the sound's player variables. Defaults: RAM every frame and the pictures the same as main's (reference run, tour). Fades
    studied: the screen fade 0x402a10 needs a hook point, a regeneration ([port-inventory.md](port-inventory.md)).
  - **M19: Voice and Fades, one regeneration (2026-11-09)**: two hook points (`+main`): the asset lookup 0x45b5a0 / 0x3a1630 and the
    screen fade 0x402a10, every level unit rebuilt once. The Advanced page's Voice (rac1's `voice_language`: the scenes' soundtracks,
    the voice lines and the movies' track in another language than the text) and Fades (Original, the default; Fast: the fade's
    frames in one host frame) ([settings.md](settings.md#voice-and-fades-m19)). Defaults and the hooks left out: RAM every frame and
    the pictures the same as main's (reference run, tour, levels 2, 3, 8, 20, 31). Corrected Texts studied (the PAL disc's English
    differences are regional wording): a decision first.
  - **M20: our pages translated, the Sound page (2026-11-09)**: our pages' names, rows and values in the game's text language
    (rac1's German / Spanish / Italian with their accents, French and RAC3's rows ours; the font's accented letters as the game's
    0x80 pairs; German's R1 help the PAL build's shorter text) ([settings.md](settings.md#our-pages-languages-m20)); the Sound page
    (pause menu; main menu in the game's Sound entry's place): Mix Original / High Precision and Speakers Stereo / 5.1 / 7.1, rac1's
    ([audio.md](audio.md#the-high-precision-mix-m20)). No regeneration. Defaults: RAM every frame, the pictures and the sound's WAV
    the same as main's (reference run, tour); High Precision, 5.1, 7.1: RAM every frame and the pictures the same, only the sound.
  - **M21: the Controls items (2026-11-09)**: the mouse (rac1's Stick mode: Mouse Look, off by default, captures the cursor on a
    click; Mouse Sensitivity), the wheel's notches, Next / Previous Weapon (the quick select's rings put in hand as its release does,
    or the open ring's selection moved), the host's vibration (the game's own motors to the gamepad, rac1's `rumble.h`, Vibration
    Strength) ([input.md](input.md)). No regeneration. Defaults: RAM every frame and the pictures the same as main's (reference
    run, tour); scripted host input (`RAC3_HOST_INPUT`) proves the pad states and the weapon switches. Direct mouse designed: a hook
    point on `cam0_turn` 0x3e7668, a regeneration.
  - **M22: the Direct mouse, one regeneration (2026-11-09)**: `cam0_turn` 0x3e7668 a hook point (every level's copy; every level
    unit rebuilt once): rac1's `advanced_mouse_camera` on RAC3's offsets (the follow camera's offset turned by the mouse's yaw with
    the game's rotation 0x40cca0, the pitch spring held where the mouse put it), the angles given only when player 0's follow camera
    ran in gameplay; the Controls page's Mouse Mode row (Stick, the default; Direct) in the five languages ([input.md](input.md#mouse-direct-m22)).
    Defaults, the hook left out, Direct with the mouse still: RAM every frame and the pictures the same as main's (reference run,
    tour, levels 2, 3, 8, 20, 31); scripted movement: 0.0025 rad a pixel times the sensitivity, the view turned with the mouse.
  - **M23: the Vulkan renderer (2026-11-10)**, [vulkan.md](vulkan.md): rac1's Vulkan backend (its context, safety net, shaders built by
    glslc at build time) under every module of the picture: the GS replica's drawing, the world renderer, the terrain's compute program,
    the lighting, the ambient particles, the pictures put back, the debug menu, the profiler's GPU stages. The Graphics page's Renderer row
    (five languages; `renderer auto`: Vulkan in a window, OpenGL headless, OpenGL with the reason logged when Vulkan cannot start),
    `RAC3_RENDERER=vulkan|opengl|auto`. OpenGL unchanged: RAM every frame and the pictures the same as main's (reference run, tour, levels
    2, 3, 8, 20, 31). Vulkan, headless, against OpenGL: vulkan.md "Results" (the same pictures within a level or two of 255 but level 8's
    haze, where OpenGL's depth copy is the wrong one: rendering.md "M23"). No regeneration; the level units not rebuilt.
  - **M24: the game's update made faster (2026-11-10)**, [performance.md](performance.md): measured first with the sampler (now with
    call stacks, `RAC3_SAMPLE_STACKS`): the DMA sink's byte hash (the port check's only), byte-loop appends, the widened view's journals
    and picture byte by byte, and the moby skinning's shadow-mesh records (Ratchet's) running the hand-written routine with its VU0
    program: those replaced (the journals as pages, the picture's runs and merges eight bytes at a time, the packet parts' pages put in
    as their walk reads them, the shadow-mesh records' parts by the CPU reference and their mesh by the routine's own tail ported by
    hand, the reference's rows in SSE). OpenGL's Z buffer views copied whole (level 8's haze, now Vulkan's picture). RAM every frame
    and the pictures the same as main's (reference run, tour, levels 2, 3, 8, 20, 31, defaults and widened Enhanced; level 8's haze
    frames the fix's). Game code on level 1: 12-14 to 7-8 ms at the defaults, 43 to 24 ms widened Enhanced (level 2: 29-35 to 15-16 ms widened).
  - **M25: the widened view's game thread, measured again (2026-11-10)**, [performance.md](performance.md#m25-the-second-draw-frame-measured-the-vu0-routines-on-a-copy-of-vu0s-registers-the-records-skinning-memo):
    the second draw frame weighed against rac1's moby-only shadow run (it saves nothing here until the host decides the world and the
    moby skinning leaves the game's thread: both listed); ported instead: level 1's hottest VU0 routines (the pose, the moby / drop
    shadows, the tie / shrub / tfrag passes, the sky, the particles, the decals: 83 functions) copied from the generated unit at build
    time (`tools/vu0local/`, never kept), their VU0 operations on a copy of VU0's registers with the flags made only where read; the
    moby skinning's records taken from the picture's run's when their inputs are the same; the parts' vertex data decoded once; the
    sink's queue not zero-filled. RAM every frame and the pictures the same as main's (reference run, tour, levels 2, 3, 8, 20, 31,
    defaults and widened Enhanced); the check modes 0 differing. Game code on level 1 widened Enhanced 23.6-25.3 to 22.7-23.9 ms; the
    defaults and the other levels within the noise. Vulkan's whole frame there: the GPU busy 20.7 ms (1920 x 1080, the 890M), a limit too.
  - **M26: RAC3 Native's verification base (2026-11-27)**, [native.md](native.md) (the plan: [native-plan.md](native-plan.md)): rac1
    native/1.0's method on RAC3. The behaviour trace (`RAC3_BEHAV_TRACE`, rac1's R1BT format) records each frame: the player, the hero,
    the live mobys, the camera, rand's state, the pause menu's list, and the sound driver's events, read at RAC3's addresses, each one
    checked in a run. The tours (`tools/behav_trace/run_tours.py`: the reference run, the tour to 20,000, the level warps 2, 3, 8, 20
    and 31; also every story level; defaults and widened) record the trace, the RAM hash and the screenshots. rac1's bridge guard
    (`RAC3_BRIDGE_GUARD`, census and trap) costs nothing when off. The gate (`tools/native/gate.sh`) runs the codegen fingerprint,
    the build, the oracle, the tours against goldens kept as text (`scratch/native/golden`) and the guard, and prints a PASS / FAIL
    table. The recorder leaves RAM as main's binary has it at every frame. Two runs give the same traces, and so does a build
    configuration with the same RAM hash. Each level's trace at the defaults equals the widened view's. No regeneration; the level
    units were not rebuilt.
  - **M27: the baseline on the 890M; the host-decided world stopped before code (2026-11-28)**, [performance.md](performance.md)
    "M27's baseline", [native-plan.md](native-plan.md) "M27 status". Vulkan, 1920 x 1080, every run pinned to the Radeon 890M: level 1
    Original 12-15 ms at 4:3 (fits), 16-21 ms widened (the game thread); Enhanced GPU-bound (20 ms at 4:3, 23-25 widened). Levels 2, 4,
    14 and 17 at 17-27 frames a second in every setting: VU1 programs with no port (two images) run on the interpreter on the DMA
    sink's thread (30-51 ms a frame; the same line in 12 levels' logs, 8 not measured yet). M27 as planned cannot give pictures identical to the passes (rac1's host
    decisions are its own floats, within 1e-4; RAC3's tie cull runs VU0 micro programs and has no rac1 counterpart): an exact host
    world is a hand port of ~8,800 generated lines, and gains nothing before M29. No code changed.
  - **M28a: the VU1 program with no port, ported at build time; the GPU's time by pass (2026-11-28)**, [performance.md](performance.md)
    "M28a". The census of every story level found one program on the VU interpreter (the core's set at 0x116078, both of M27's micro
    images), on levels 2, 4, 5, 9, 12, 14, 17, 18, 19, 20, 22 and 29. `tools/vu1local/gen_vu1l.py` ports it at build time with
    tools/codegen's own translators (no regeneration: the fingerprint and the level units unchanged). Its check (`RAC3_VU1L_CHECK`)
    finds 0 differences in 6,798 starts; RAM and the trace are main's on the 12 levels at the defaults and widened, the pictures too
    but level 4 widened (one pixel off by one in 4 of 13 runs, main 0 of 10: a renderer timing race the faster sink exposes, open).
    Levels 2, 4, 14 and 17 went from 21-31 to 38-72 frames a second (Original 4:3 58-72); the main thread's drawing is their limit now.
    The profiler splits the GPU's time into six stages (shadow maps, world, mobys, effects, lighting post, particles).
  - **M28b: level 4's picture race narrowed; the main thread's drawing lighter (2026-11-28)**, [performance.md](performance.md) "M28b".
    Level 4 widened Enhanced's one-pixel race is OpenGL-only and on the GPU's side (Vulkan 12 of 12 the same; every input the CPU
    hands the GPU - the world renderer's, `RAC3_MRPW_INHASH`, and the GS replica's primitives with their texels, `RAC3_GS_INHASH` -
    hashed the same in good and bad runs); not localized (the post pass suspected), not fixed; Original and the gate unaffected. Found on the way: the tfrag compute's OpenGL barrier lacked the storage buffers' bit (fixed). The main thread,
    sampled on levels 1, 2, 4, 14 and 17: on the levels after M28a a third of it was freeing the drawn frame's ~20,000 primitives
    (now on a thread of its own), then the replica's own loop; Vulkan's per-batch descriptor sets and render targets made again every
    frame are kept now. Exact (RAM every frame and the shots, Vulkan, ten level / setting pairs; the gate). On a loaded machine levels
    2, 14 and 17 gain 1 to 11 frames a second; level 4 Enhanced is slower (27-29 against 30-32 widened; with the set cache off
    30-32: not explained) and waits for the scene's workers. The shadow maps (Part 3) not started.
  - **M28c: the scene's workers faster, the batches planned on them (2026-11-28)**, [performance.md](performance.md) "M28c". The
    scene's wait explained: on level 4 the mobys' walk (16-22 ms a frame, its packet lookup scanning every class ~190 times a frame:
    the miss memo's two lookups overwrite each other) - now through an exact index of each class's packets, 7 ms; on level 1 the
    world's walk (11-13 ms, tie A's matching: its per-draw facts now made at the asset's load). rac1's structure ported: the places'
    batches, the draw commands and the tfrag frame made on the scene's workers (a place's plan from the registers its place had the
    frame before, taken where its state registers are the same: 98.6-99.7 % of places). The casters' batches made once a frame for every
    cascade; the replica's loop: bits for the sampled pages and prefetches tried, no gain (off by default). Each behind a switch with `=0` and a `=2` check (0
    differences). Exact: RAM every frame, the shots, the scene's counters and the renderer's inputs on twelve level / setting pairs
    (Vulkan); the gate PASS. Level 4 +9 to +17 frames a second in every setting (Original 4:3 68, Enhanced widened 42-45); levels 2,
    14, 17 within the noise to +4; level 1 even to +11 (widened: the game thread, noisy). M28b's set-cache slowdown gone (the cache
    now gains on level 4). rac1's static shadow cache is not exact (its boxes 1.25 times wider, and RAC3 has no off-view casters):
    not ported. The OpenGL race not looked at.
  - **M28d: the moby skinning's records on worker threads (2026-11-29)**, [performance.md](performance.md) "M28d". rac1's GPU
    skinning is not exact (its own check allows a pixel, 1 / 1024 of depth); the same CPU reference runs on two worker threads
    instead, inside the skinning loop 0x43e998, while the game's thread poses the next records; the records' writes are made at the
    loop's end in their order (VU0's rows, the chain, the output buffers with the poses' transfers replayed over them). Measured
    first: no record reads what an earlier record of its loop wrote. The records with a shadow mesh (Ratchet's) stay in place. The
    vertex cache, which the poses use as scratch between records, is written back around their writes (sentinel words). Exact: RAM
    every frame unmasked, traces, shots, the scene's counters and the renderer's inputs as main's; the check `=2` 0 differences;
    the gate PASS. The gate also gained `--ramhash-mask packets` (goldens `scratch/native/golden_packets`), not needed in the end.
    Timed on a loaded machine: level 1 Enhanced widened's game thread 28.5-28.9 -> 24.8-25.1 ms (34 -> 36-39 fps), Original widened
    0.7 to 5.6 ms less in five of seven interleaved pairs, 2 to 5 ms more in the other two (41.8-43.6 -> 43.1-49.2 fps in the last
    three), the skinning's share of the
    game thread 15.8 -> 12.8 %; levels 2, 4, 14, 17 within the noise. The jobs run on the game's thread instead
    (`RAC3_PERF_SKIN_THREADS=0`) measured as good there: most of the gain is the removed overhead.
  - **M30a: the pose by hand on every level (2026-11-29)**, [performance.md](performance.md) "M30a". The skinning loop's pose
    0x439e00 (rac1's `moby_joints_pose`) ported by hand from RAC3's own listing: its hot loops (the keys' blend, the joints'
    matrices, the bind) on SIMD locals with VU0's flags kept exactly, the routine's 128-bit registers and memory as it leaves
    them. It reads no level address and is the same code on all 34 levels (compared per level; hashed at run time): one port
    everywhere, where before only level 1 had M25's copy and the others the generated function. `RAC3_PERF_POSE_HAND=2` (the
    generated function and the port compared in place) 0 differences on every level; RAM every frame and the shots as main's
    on twelve level / setting pairs; the gate PASS. The pose's share of the game thread (the sampler, widened Original): level 1 6.1 -> 4.1-5.5 %,
    level 4 3.1 -> 1.8 %, level 2 3.5 -> 2.6 %, level 17 3.4 -> 2.7 %, level 14 even; the frame times within the noise of the
    loaded machine, in both directions.
    The moby / drop shadows (27 functions under two hook points) and rac1's pose memo (which RAC3's CPU skinning cannot use as
    it is) were sized and left for M30b / M29; the skin workers stay the default.
  - **M30b: M25's VU0 copies on every level; the shadows' leaves on local registers (2026-11-29)**, [performance.md](performance.md)
    "M30b". The build-time copies of the draw frame's VU0 routines (the moby / drop shadows, the tie / shrub / tfrag passes, the sky,
    the particles, the decals), level 1's only since M25, are now made for each of the 34 levels from that level's own unit, the
    roots found through the level's map (`rac3_vu0l`, an object library of their own: no level unit rebuilt; ~25 minutes of
    build at -j2 on the loaded machine, the binary 58 MB larger). The moby shadows' clipping 0x43c028 / 0x43cf90 and the drop
    shadows' leaves 0x4a1340 / 0x4a12a8 run in those copies with VU0's registers on a local register file the compiler keeps in its
    registers (`src/perf/vu0r.h`: the same statements, the operations decoded from their words). `RAC3_PERF_VU0L=2` (the level's
    generated function and the copy compared in place) 0 differences on every level; RAM every frame and the shots as main's; the
    gate PASS. The generated code's out-of-line VU0 operations fell from 18 to 25 % of levels 2 to 17's game thread to about 4 %, but
    the passes they were in barely sped up (the inline operations cost about what the calls did); the shadows' and passes' shares a
    tenth to a third lower on levels 4, 14 and 17, levels 1 and 2 within a run's spread. Frame times within the noise of the
    loaded machine (load 7 to 18).
  - **M29a: the shrub and tfrag culls by hand (2026-11-29)**, [performance.md](performance.md) "M29a". The shrub cull 0x4a2200 and
    the tfrag cull 0x4adc98 ported by hand from RAC3's listings on all 34 levels (`src/perf/world_shrub_hand.cpp`,
    `world_tfrag_hand.cpp`, at their passes' hooks; the per-instance tests on SIMD locals; every level address through the map, the
    routines' words hashed per level). `RAC3_PERF_WORLD_CULL_HAND=2` (the generated pass and the port compared in place) 0 differences
    on every level; RAM every frame and the shots as main's; the gate PASS. The shrub pass a third lower on level 2, a tenth to a fifth elsewhere;
    the tfrag within the noise; frame times within the loaded machine's noise. The tie cull sized, not ported in this wave. M27 point 3's exact host world, two of three.
  - **M29b: the tie cull by hand (2026-11-29)**, [performance.md](performance.md) "M29b". The tie cull 0x4afa28 ported by hand from
    RAC3's listing on all 34 levels (`src/perf/world_tie_hand.cpp`, at the tie pass's hook; the per-instance test on SIMD locals; the
    pass's VU0 micro-program routine 0x4b0990 and other callees as the level's generated functions). `RAC3_PERF_WORLD_CULL_HAND=2` 0
    differences on every level for all three culls; a mutated port caught; RAM every frame and the shots as main's; the gate PASS. The
    three world passes' culls are now exact host code (M27 point 3).
  - **M31: the packet's kick off the game thread (2026-11-29)**, [performance.md](performance.md) "M31". The previous frame's packet
    sent at the kick (24.8 % of the game thread on level 1 widened) copied every stream three times there and patched memory around
    each part: the stream now goes to the DMA sink's thread by its buffer, the world capture keeps slices of it that the scene's workers
    copy, the widened view's parts are walked from the picture's pages beside memory (memory untouched), the double run's second journal
    skips the first one's pages. Each behind a switch, exact: RAM every frame, traces and shots as main's on 12 Vulkan and 7 OpenGL pairs,
    the check modes 0 differences, the gate PASS. The kick a quarter to a third lighter against the update; levels 2, 4, 14 and 17 0.5 to
    2 ms less game thread. One unexplained signal 11 in ~170 runs (M32: its likely cause found and fixed).
  - **M32: the rare signal 11s hunted (2026-11-30)**, [performance.md](performance.md) "M32". Stability before speed. A crash reporter
    (`RAC3_CRASH_REPORT=1|gdb`, docs/native.md), taskset stress hunts, and ASan / ThreadSanitizer builds of the host code alone
    (the level units linked as built). The sampler's crashes were its own unwinder walking a stack in swapcontext's window (the
    game's coroutine): its samples there now keep the pc alone. M31's crash at level 1's first frames: ThreadSanitizer's one host
    race, on every run, was the scene walkers' VU1 program table filled with no lock by two threads at a process's first world
    frame (older than M31): made once, thread-safely. Three latent races fixed with it. RAM every frame, traces and shots as main's
    on 12 Vulkan and 7 OpenGL pairs, ThreadSanitizer clean after, the gate PASS; 300 stress runs of the crash's shape clean.
  - **M33: VU1's EFU, the P register (2026-11-30)**, [performance.md](performance.md) "M33". The VU interpreter and the build-time
    VU1 ports run the EFU (`runtime/vu/vu_efu.h`: ESADD / ESUM / MFP and the other P ops, their latencies, the busy unit, WAITP), from
    the VU manual's definitions. The census: one program uses it, the core's set at 0x116078 (4 ESUM, 1 ESADD, 6 MFP), whose MFPs
    read leftover registers before; what it draws changes on 9 of its 12 levels (level 2's ground behind the pause menu, level 4's
    distant object, level 14's strip, level 17's pale pieces, small brightness changes elsewhere). The ports match the interpreter (6,798 starts, both forms, a mutation caught); 85 unit
    checks; the traces the same on every level; RAM differs only in the frame the game reads back
    from the GS; the goldens of those tours updated; the gate PASS. No level unit rebuilt.
  - **M33b: M33's EFU picture checked against PCSX2 (2026-11-30)**, [performance.md](performance.md) "M33b". PCSX2 run headless
    under Xvfb (the Software renderer, its own config), driven along the tours' route by PINE and XTest, the camera matched; PCSX2's
    own EFU switched off by writing the program's six MFPs as NOPs. The new picture is the closer one: level 2's ground behind the
    pause menu (where the change is 4+ levels: 5.4 -> 2.7 from PCSX2, its own EFU's change 0.93 correlated with ours), level 17's
    pale pieces (6.7 -> 2.5), level 12's large changes (same place and sign, about 0.6 of our size). The 1-level part of the change
    (all of level 9's, most of level 12's pixels) does not appear in PCSX2: open, the packets to be compared next. No code changed.
  - **M33c: the two picture questions M33b left open (2026-11-30)**, [performance.md](performance.md) "M33c". Both were the GS
    replica leaving out a GS feature. PCSX2's gameplay pictures 1.3 x brighter than ours: the replica did not do the destination
    alpha test (DATE) in a render target, where RAC3 makes its drop shadows (the target's alpha marked, the shadows drawn into it,
    the cleared pixels darkened to 0.75), so the whole 3D was darkened; fixed (a copy of the target's box read at the fragment;
    OpenGL and Vulkan): level 2 / 17 in play 17.9 -> 6.1 / 13.8 -> 4.7 from PCSX2. Not PCSX2's settings, not the read circuits.
    M33's 1-level part on levels 9 / 12: the program's packets differ a lot, but there they draw a sky layer the GS fogs to 80-100 %,
    and the replica draws no GS fog by default (`RAC3_GS_FOG`): with it the 1-level part goes (level 9: 95 %). The fog stays off by
    default for now (nearer PCSX2 in 7 of 8 scenes, not on level 9's paused sky: open). Goldens of 14 gate tours and 23 levels
    updated (traces unchanged; RAM only in the frame read back); the gate PASS (e92f54d, binary 93cf39a034f3, 1,636 s; `scratch/m33c/gate_fix`).
  - **M34: Enhanced's GPU time on the 890M (2026-11-30)**, [performance.md](performance.md) "M34". Measured first on Vulkan and
    OpenGL, five levels, 4:3 and widened, Original and Enhanced's three presets: Enhanced's GPU was the shrub, tie and moby vertices'
    VU arithmetic in the vertex shaders, worked out again by every caster pass (three cascades, up to 24 cube faces) and by both
    passes of every split world batch - not the pixels. The frame's first caster pass now keeps each such vertex; the other caster
    passes and the world's lit passes take them (`RAC3_PERF_CASTER_REPLAY`, `RAC3_PERF_WORLD_REPLAY`); casters that cannot discard
    have no fragment stage (`RAC3_PERF_CASTER_DEPTH`); the profiler times each cascade, the cubes and the occlusion. Exact: the shots
    (14 a run), RAM every frame, traces and the world renderer's inputs as main's on 15 Vulkan and 7 OpenGL pairs (Original and every
    preset), the shadow maps hashed frame by frame the same as the old paths' on 9 pairs (the cube levels), the gate PASS. Enhanced's GPU an
    eighth to nearly a half lower on Vulkan (level 1 High 17.4 to 10.4 ms at a quiet moment, 56 to 78 frames a second; 20.7 to 13.6 on the
    loaded machine's rounds), OpenGL level 1 High 30.9 to 20.3; Original unchanged. Picture-changing options (rac1's strict second pass,
    far cascades' mobys every other frame, the static cache) documented, not built.
  - **M35: a census of every story level against 60 frames a second (2026-12-01)**, [performance.md](performance.md) "M35". Measured only,
    no code changed: main 083eea6, Vulkan, 1080p, the 890M, 263 runs. M27's windows were not play on most levels (in-engine scenes, the
    battle missions' menus, cartoons), so each level got a free-play window chosen from its pictures; two full rounds, quiet and
    loaded (the machine's state moves a cell by a third). Quiet round, widened: **Enhanced reaches 60 on 17 of 33 measured levels,
    Original on 21** (level 35's cartoon outlasts 9000 frames); no level holds 60 (1% lows 5 to 48 fps). The limits are several at
    once (game thread, sink, GPU, main thread each 12 to 20 ms on 8 of the 16 Enhanced levels below 60); next: the sink's cost on the 12
    levels running M28a's 0x116078 program (13.1 ms against 5.7), the widened game thread, Enhanced's drawing and level 26 (18 fps).
  - **M36: level 26's stall and the 0x116078 levels' DMA sink (2026-12-01)**, [performance.md](performance.md) "M36". Level 26's
    "wait for a GL call" is the lens flare's Z read of the frame before (frame_pipe's `gl_call`, on either renderer), which waited for the
    main thread's whole recording and then the GPU's whole frame (one submit): the frame is now handed to the GPU in parts while the game
    reads the GS back (`RAC3_PERF_SPLIT_SUBMIT`), the GPU's tail 32-34 -> 22 ms, level 26 8 to 15 % faster (still far from 60; an exact
    read must wait for the frame before). The sink of the 12 levels is the GS replica's ~25,000 primitives a frame, not the VU1 program
    (7 %): the vertices held in the primitive (no heap block each), the list's memory kept (`RAC3_PERF_PRIM_RECYCLE`), CT32 snapshots
    compared only where the write log changed them (`RAC3_PERF_SNAP_LOG`); the sink 27-37 % lower, levels 2, 4, 14, 17, 22 7-18 % faster
    on a loaded machine. Exact: RAM every frame, traces and shots identical on 19 pairs (Vulkan and OpenGL; the old paths and main's binary against M36's),
    check modes 0 differ, the gate PASS (7a966af, binary sha1 635ac7a6b851, 1,763 s).
  - **M37: the sink's uploads and CT32 remakes, the main thread's scaled pictures (2026-12-01)**, [performance.md](performance.md)
    "M37". Profiled first: the 0x116078 levels' sink was T8 uploads that really change the GS memory (0.9 of 1.1 million pixels a frame
    on level 2) and a whole copy of the CT32 frame texture before each remake; level 12's main thread a per-pixel loop putting pictures
    into scaled render targets. T8 a block row at a time by byte shuffles (`RAC3_PERF_UPLOAD_T8`), upload pieces that change nothing
    skipped (`RAC3_PERF_UPLOAD_SKIP`), CT32 remakes in a kept image (`RAC3_PERF_TEX_RECYCLE`), scaled pictures by rows
    (`RAC3_PERF_PICTURE_SCALE`), the primitive packed (432 -> 408 bytes) and made in place. The sink 17-30 % lower on levels 2, 4, 12,
    14, 17, 29; levels 12 and 29 6 % faster (main thread); 2, 4, 14, 17 now game-thread bound. M36's primitive cost not shown recovered
    (noise). Exact: check modes 0 differ on 6 levels, RAM every frame, traces and shots identical on 14 pairs (Vulkan and OpenGL; main's
    binary and the old paths against M37's), the replica's primitives and textures hashed every frame identical, the gate PASS (f98e0ab, binary sha1 eb5c1a1fcb38).
  - **M38: the widened view's game thread (2026-12-01)**, [performance.md](performance.md) "M38". Profiled by the draw frame's run
    (the sampler's stacks split at the draw frame's three call sites): widened adds 10.9 to 14.5 ms to the game thread on levels 2, 14, 17,
    20, 22, 23, of which the game's own second draw frame (run 2) 4 to 7 ms, the packet's walks 2 to 4.6, the picture's making 1.7 to 3.3,
    the wider world of run 1 1.3 to 3.3. Exact host changes: the HUD's notes looked up by an index (`RAC3_PERF_HUD_INDEX`), the
    pictures' page images kept (`RAC3_PERF_PAGE_POOL`), the common MMI instructions worked out without the R5900 interpreter
    (`RAC3_PERF_ALU_FAST`); a side thread for the picture (`RAC3_PERF_PICTURE_THREAD`) and shared walk copies (`RAC3_PERF_WALK_COPY`)
    built and proved but off (no wall-clock gain; the CPU's two clusters), a one-pass VU0 spin check taken out (slower). Loaded pairs:
    game thread -1.1 to -1.9 ms on 20, 22, 23 widened, fps +2 to +4 %; run 2 (the game's code) is the rest. Exact: check modes 0 differ,
    RAM every frame, traces and shots identical on 8 final pairs (+17 on earlier builds; Vulkan and OpenGL), the replica's input hashed
    identical, the gate PASS (eb21eb5, binary sha1 bbf84bca5934).
  - **M39: the threads on the CPU's two clusters; the tie pass's VU0 program 0xd4 as a clean run (2026-12-01)**,
    [performance.md](performance.md) "M39". Measured inside the process: on the loaded machine the scheduler ran the frame's threads
    mostly on the eight Zen 5c cores (the game thread 25 %, the main thread 15 %, the sink 10 % on the four Zen 5 cores; dozens of
    moves between the clusters). `RAC3_PERF_AFFINITY` (on by default; =0 as before): each host thread placed as it starts, from the
    sysfs top clocks (fast = within 15 % of the highest, at least four cores; nothing pinned on a CPU of one kind): the main thread, the game's, the sink, the skinning
    and scene workers on the fast cores, the job pool, the release and the IOP on the dense ones: +12 to +47 % fps loaded (levels 1,
    14, 20, 22, 23 widened); M38's two helpers still no gain placed, off. Part B: VU0's 0xd4 and 0xc9 sets ported at build time as clean
    runs (tools/vu0local/gen_vu0d.py: tools/codegen's fast form, the clamps a clean run cannot need and the per-operation flags taken out,
    the run checked clean at every call): 0xd4 a quarter of its cost (about 1 ms of level 20's and 22's game thread). Exact: the =2
    check 0 differ on 7 levels (22.5 million calls), RAM every frame, traces and shots identical on 11 pairs main's binary against M39's
    (Vulkan and OpenGL), the gate PASS (a99b26b, binary sha1 095c9539be99). Main's binary against M39's (loaded, two rounds): +14 to
    +39 % fps, the game thread 3.5 to 6.5 ms lower on levels 1, 2, 14, 17, 20, 22, 23 widened; quiet machine not measured.
  - **M40: census after M36 to M39 (2026-12-01)**, [performance.md](performance.md) "M40". Measurement only, main cc51d5b, M35's windows,
    EW and OW interleaved per level, one round at about 6 other cores busy (not quiet). Enhanced widened reaches 60 (mean) on 20 of 33 levels
    (M35: 17), Original on 26 of 33; none holds it (1% low 14 to 41). The sink fell 30 to 60 % on every level and is no longer a limit; what
    is left on the 13 Enhanced levels below 60 is the game thread and the GPU (15 to 21 ms each), the main thread's CPU (15 to 20 ms) and
    level 26 (16 fps, GL wait 48 ms, GPU 38 ms). Pinning (`RAC3_PERF_AFFINITY` 1 against 0) won all 14 pairs (+9 to +50 %); a quiet-machine
    pair was not possible.
  - **M41: the Enhanced GPU by pass, and level 26 (2026-12-01)**, [performance.md](performance.md) "M41". The profiler keeps M36's split
    idle out of GPU busy (level 26's "GPU 38 ms" held 13 ms of idle charged to the replica: the rise since M35 was that and the load, not
    M33c) and times the passes finer (`RAC3_PROF_DETAIL`, barrier / copy / upload counters). Widened Enhanced: shadow maps 5-7 ms, the
    world's lit passes 3-4, AO ~2, the replica's draws 2-3, copies ~2. Four exact Vulkan changes (`RAC3_PERF_COPY_BARRIERS`, `_DATE_RUN`,
    `_DEPTH_SHARE`, `_MERGE_DRAWS`): level 1 EW +7 / +9 % (GPU -1.3 to -1.8 ms), levels 14 / 17 / 23 / 26 and Original within the noise;
    15 pairs RAM / traces / shots identical (Vulkan and OpenGL), shadow-map hashes identical, the gate PASS (6c67807, and ee02240 after a
    review's kind check on the merged draws). The ~14 ms target is not
    reached; level 26's early Z read and Original's store-and-replay are left.
  - **M42: Original's world from kept vertices; level 26's stall was a colour read (2026-12-02)**, [performance.md](performance.md) "M42".
    Vulkan `RAC3_PERF_ORIG_REPLAY`: without the lighting the frame's first place keeps every shrub / tie / moby vertex once (a store pass,
    one barrier pair a frame), the world's passes draw from them (M41's merged draws): Original's world + mobys GPU 8-13 -> 5-8 ms (level
    26 19 -> 11). Level 26's GL wait was the store hook reading every target's pixels back for the lens flare's Z store, not the Z read:
    `RAC3_PERF_STORE_LAZY` reads the sizes, a target's pixels only when a store falls in it (L26 EW +12..20 %). The early serve
    (`RAC3_PERF_READ_EARLY`) measured no gain: off. Main's binary against M42's, two rounds, loaded: OW L26 +40/+50 %, L23 +11/+13, L29
    +16/+3, L5 +5/+9, L16 +6/+8, L1 0/+3, L22 -11/+9 (load); EW L26 +15/+15. Exact: 19 main-vs-new pairs (Vulkan, OpenGL; 4 on the final
    binary) and 14 switch pairs plus a same-settings control with the picture hashed every frame (6 of them on Part A's binary): RAM, traces,
    shots identical, every Original frame's picture identical (Enhanced: a 1-2 frame flake with every M42 path inert, the control too;
    whether it predates M42 not shown); the gate PASS (golden and golden_packets). Part C: the widened Original game thread's top items listed.
  - **M43: the Enhanced picture flake older than M42; the widened part sends' copies shared (2026-12-02)**, [performance.md](performance.md)
    "M43". The Enhanced flake (1-2 frames a run whose picture differs by one level in a few pixels, level 1's 2583..3176) predates M42:
    main's binary before it shows it on OpenGL and Vulkan; RAM, traces and shots never differ; Original shows none (L1 OW 26 runs, L23 /
    L26 OW long pairs, the picture every frame). Localised with new testing hooks (`RAC3_FBHASH_REF`: the differing frame saved and the
    lighting's intermediates hashed; `RAC3_INTER_AT`): everything up to and including the post pass's own picture identical in the flaky
    frames, the ambient particles off still flaky - the divergence is in the later drawing (effects, 2D, presentation), likely GPU-side
    (as M28b's l4_w; the replica's inputs not compared in a flaky frame); not fixed. radeonsi's optimised shader variants change two frames' OpenGL pixels deterministically (`AMD_DEBUG=nooptvariant`) but are
    not the flake. B: `RAC3_PERF_WALK_COPY` (M38's) now on by default - the widened parts' sends 0.15-0.43 ms a frame shorter (quiet) and
    0.17-1.0 (loaded) on levels 5, 16, 22 OW; non-temporal copies tried and taken out (slower); `RAC3_PERF_SKIN_FREE` (new, on) moves
    the skinning memo's frees to a worker (~0.03 ms); the shadow records' tail census (VU0 registers dead around it, the scratchpad
    buffers read: off-thread needs a last-writer scratchpad replay, not done); the walk off the thread not exact (74 % live pages).
    Main's binary against M43's: 22 timing pairs within the noise (mean +0.8 % fps). Exact: 10 main-vs-new pairs (Vulkan 7, OpenGL 3)
    and 5 switch / control pairs (`RAC3_PERF_WALK_COPY=2`: 90.6 million pieces, 0 differ): RAM every frame, traces, shots identical;
    the gate PASS (golden).
  - **M44: the main thread's drawing (2026-12-02)**, [performance.md](performance.md) "M44". Profiled (the sampler, levels 4, 12, 17, 26,
    29, widened Enhanced and Original): the world batches' recording was mostly the Vulkan driver emitting a new pipeline at every draw
    (the AFAIL split's Z and colour passes bound in turn: 5.6 million of 5.7 million binds changed it on L12), the render targets' pool
    missed almost every take (its cap of 24 below an image's wait), the world's set cache hashed its key a byte at a time; the replica's
    loop the rest. Exact Vulkan changes, each `=0` the old path: `RAC3_PERF_WORLD_DYN` / `RAC3_PERF_REPLICA_DYN` (one pipeline, the colour
    writes and the depth's write and compare as dynamic state, `VK_EXT_color_write_enable`), `RAC3_PERF_RT_KEEP`, `RAC3_PERF_SET_FLAT`,
    `RAC3_PERF_REPLICA_SET`, `RAC3_PERF_READ_STAGE`. Main's binary against M44's, 24 interleaved pairs (12 settings x 2): the main thread's
    CPU lower in all 24 (-0.6 to -6.6 ms, mean -3.3), fps mean +4.1 % (up on L2, L4 EW, L17, L26, L29; down on L12 / L14 / L22 EW where
    the GPU and the untouched game thread were higher in M44's runs, not explained). Exact: 18 main-vs-new pairs (Vulkan 13, OpenGL 5) and 3 switch
    pairs, RAM every frame unmasked, traces, shots and the picture every frame over the window identical but for two single Enhanced
    frames on L17 Vulkan, one of them in main's own run (the flake) (`RAC3_PERF_SET_FLAT=2`: 6.55 million lookups, 0 differ); the gate PASS (golden). Part B (the Enhanced flake, time-boxed): a caught
    frame (L1 EW OpenGL, 1 run of 25, one pixel) had the last world place's target and every CPU input of the 2D after it (primitives,
    texels) identical to good runs': GPU-side in the 2D / the strips' copy / the read back; main's own binary flakes on L17 EW Vulkan too.
  - **M45: M44's switches under load; the replica's records on threads (2026-12-02)**, [performance.md](performance.md) "M45". Part A: each M44
    switch `=0` against the defaults on L12 / L14 / L17 / L22 widened Enhanced, three rounds of 9-run blocks fitted with the load as a
    covariate (`RAC3_PERF_READ_STAGE`, inert there, as a placebo): no switch a loss; all six off the main thread +2.0 to +2.9 ms and fps
    -1.5 to -6.1; M44's lower fps there was the load (each busy core more up to -3.4 fps, the GPU's and the game thread's time up). Nothing
    changed. Part B: `draw_list`'s per-primitive work that reads no drawing state (vertices, the key's state, the skips) made a chunk at a
    time on three `rac3-gsprep` threads, the loop doing the stateful rest in order (`RAC3_PERF_REPLICA_PREP`, `=2` every record checked:
    295 M, 0 differ); the main thread -0.03 to -3.3 ms in 24 interleaved pairs (mean -1.5), the replica stage -1.0 to -2.9 ms on the 0x116078
    levels, `draw_list` 14-23 % of the main thread (from 31-38 %); fps flat on this quiet machine (the GPU and the game thread the limits;
    the threads' 5-6 ms of dense-core CPU measured no loss). Exact: 16 main-vs-new pairs (Vulkan 13, OpenGL 3) and 11 `=0` / `=2` pairs, RAM
    every frame, traces, shots identical, pictures but M43's Enhanced flake (single odd frames in runs drawn by the old path, M45's records off
    included, and in main's own binary: 1 in 10 runs there, 5 in 10 of M45's - not told apart at these counts); the gate PASS. One hang (cause not found; waits made polling, 117 runs since without one).
  - **M46: post-M45 census (13 sub-60 levels), quiet affinity pairs, bottleneck detail (2026-12-03)**, [performance.md](performance.md) "M46".
    Measurement-only on `main` `f8ad505` (64 Vulkan headless runs on `AMD Radeon 890M (RADV STRIX1)`, quiet machine `otherCPUcores` 0.1..1.2,
    shots after the 600-frame window). Part 1 (26 runs): **EW >= 60 fps mean on 11/13** (L1 holds 60.5 in 1% low; only L23 55.2 and L26 33.6
    remain below), **OW >= 60 fps mean on 12/13** (95.5-124.0 fps, 9/13 >= 60 in 1% low; only L26 44.6 below). Part 2 (28 runs):
    `RAC3_PERF_AFFINITY=1` won **14/14** quiet-machine pairs (EW 10/10 median +2.8 %, OW 4/4 median +5.7 %, raising 1% lows; M39's quiet risk
    closed). Part 3 (`RAC3_PROF_DETAIL=1` + 3 sampler runs): L23 EW is unkept point-lit `world` (7.83 ms + `cubes` 2.95 ms, no cascade 0;
    vs L23 OW 4.68 ms) plus `moby_pass` (5.62 of 17.15 ms game); L26 OW/EW is frame N-1 Z-read GL wait (14.2 / 20.0 ms); L3 EW `scene wait`
    11.6 ms (`wscene` 15.8 ms). Zero code changed.
  - **M47: `LIT_STORE` (+22.6 % L23 / +15.4 % L3 EW), `OPAQUE_NOSPLIT`, and L26 Z-read isolation (2026-12-03)**, [performance.md](performance.md) "M47".
    3 host C++ files (`mrp_world_renderer.cpp`, `gs_store.cpp`, `gs_draw.cpp`; zero shaders, zero level rebuilds, zero codegen).
    `RAC3_PERF_LIT_STORE=1` (Vulkan, point-light-only lit frames `lighting_cascades() == 0`) keeps unkept runs once after casters (`L23 EW`
    `58.2 -> 71.3` fps `+22.6 %`, `world` GPU `7.83 -> 3.50 ms`; `L3 EW` `72.2 -> 83.3` fps `+15.4 %`, `d_L3_EW` `75.5` / low `63.5`), lifting all 12 non-L26 EW census
    levels `>= 60` fps mean; `RAC3_PERF_OPAQUE_NOSPLIT=1` skips AFAIL 2-pass split under exact `ABE == 0` / `ALWAYS|LEQUAL` / `early != 0` (`0`
    skipped on RAC3 because 3D primitives set `ABE = 1`); `RAC3_PERF_STORE_SKIP_Z=1` skips colour `store_image_hook()` on Z reads (`1160 -> 1`
    sizes reads on L26); `zread_try` + conditional `rt_c` reset fixed (`RAC3_PERF_READ_EARLY=2`: `0 differ` across `1159` L26 / `316` L16 Z reads),
    kept `=0` default (no gain). `tools/native/gate.sh`: `GATE: PASS` (`1003s`, 14/14 tours, codegen `38603b01f036`).
  - **M48: `OPAQUE_NOSPLIT` (`PRIM.ABE=1`), `WSCENE_FAST`, and `VIF_UNPACK` (+16.0 % L26 OW / +20.0 % L3 EW) (2026-12-03)**, [performance.md](performance.md) "M48".
    4 host files (`mrp_world_renderer.cpp`, `mrp_world_scene.{h,cpp}`, `vu1.cpp`; zero shaders, zero level rebuilds, zero codegen).
    `RAC3_PERF_OPAQUE_NOSPLIT=1` unlocked for opaque `PRIM.ABE=1` via `blend_is_opaque(st, alpha_is_1)` (Vulkan-only `alpha_is_1` excluding
    `Tfrag` `form <= 1`; skips `3142.7` batches/frame on L26 OW VK; `RAC3_PERF_OPAQUE_NOBLEND` tested & kept `=0` default, no GPU gain);
    `RAC3_PERF_WSCENE_FAST=1` flattens `GpuDraw::tex`, guards `vif_dirty` on `tfa_n != 0`, binary-searches classes, and caches `tfrag`/`tie`/`tie_tex`;
    `RAC3_PERF_VIF_UNPACK=1` accelerates hot VU1 unpacks with runtime-checked SSE4.1/`memcpy`. Interleaved 2-round means (`bin_main` vs M48,
    AMD Radeon 890M, 0 NVIDIA): **OW +4.4 % mean** across 6 levels (`L26 OW 42.2 -> 49.0` fps `+16.0 %`, `L23 OW 95.1 -> 98.7` `+3.7 %`),
    **EW +6.9 % mean** across 8 levels (`L3 EW 77.2 -> 92.6` fps `+20.0 %`, `wscene` `12.82 -> 6.60 ms`; `L26 EW 30.3 -> 34.7` `+14.5 %`;
    `L29 EW 75.6 -> 81.8` `+8.2 %`). `=2` live checks all `0 differ`; `26/26` VK+GL OW/O4 + `5/6` EW + `12/12` switch pairs `0/700` `fbhash` diffs
    (`L23 EW` VK `4/700` GPU flake matching `4/4` self-controls; `0` RAM/trace/shot diffs); `tools/native/gate.sh`: `GATE: PASS` (`1009s`,
    14/14 tours, codegen `38603b01f036`).
  - **M49: Vulkan compute vertex-keep (`KEEP_CS`), state caching (`VK_STATE_CACHE`), and AFAIL/split audit (+18.9 % L26 OW / +13.0 % L26 EW) (2026-12-04)**, [performance.md](performance.md) "M49".
    `RAC3_PERF_KEEP_CS=1` replaces Vulkan Original `vk_store_kept` and Enhanced caster `CastVs` stores with six compute shaders (`kMrpw{Tie,Shrub,Moby}Keep{,Lit}Cs`, `Tie` 1 thread/tri sharing transforms); `RAC3_PERF_VK_STATE_CACHE=1` caches per-pass viewport/scissor/blend constants, O(1) `g_vk_bound_rt` / 4-slot `host_bind` targets, 32-slot `pipe_cache`, and `VkDrawState` (`pipe`, `set1`, `set2`, `dyn`, `push`). Interleaved 2-round means (`bin_main` vs M49, AMD Radeon 890M, 0 NVIDIA): **OW +6.3 % mean** across 6 levels (`L26 OW 54.0 -> 64.2` fps `+18.9 %`, `L23 OW 98.7 -> 104.8` `+6.2 %`), **EW +8.4 % mean** across 9 levels (`L26 EW 40.4 -> 45.6` fps `+13.0 %`, `L23 EW 67.7 -> 75.7` `+11.9 %`, `L29 EW 77.3 -> 84.7` `+9.5 %`). `=2` compute checks (`6` scenes, `284M..905M` verts) and `RAC3_SHADOW_HASH=100` (`L26 EW`, `L23 EW`) all `0 differ`; `26/26` VK+GL OW/O4 (`L14 OW` VK `700/700` on r2 + self-control) + `8/8` EW (`0` RAM/trace/shot diffs; M43 EW flake on `L23`/`L16` matching self-controls) + `12/12` switch pairs `0/700` `fbhash` diffs; `tools/native/gate.sh`: `GATE: PASS` (`1039s`, `14/14` tours, codegen `38603b01f036`).
- **M50: Parallel World Scene Walk (`WSCENE_MT`) and Zero-Copy Fused Post Pass (`POST_FAST`) (2026-12-04)** — Two new `RAC3_PERF_*` optimizations across `src/render/mrp_world_scene.cpp`, `src/render/mrp_lighting.cpp`, `tools/gen_vk_shaders_world.py`, `runtime/vk/vk_context.{h,cpp}`, and `runtime/gs/gs_draw.cpp` (`0` level-unit rebuilds, codegen fingerprint `38603b01f036`): `RAC3_PERF_WSCENE_MT=1` offloads `pass=0` (tfrag) and `pass=2` (shrub) onto persistent worker `rac3-wscene2` in parallel with `pass=1` (tie) on `rac3-wscene` and `pass=3` (mobys) on `rac3-mscene` (with isolated `WorldAssets::shrub_tpl`/`tie_tpl` maps, atomic walk counters, and a `tie_matches_view()` `memcmp` fast-path; cutting `Wait: the world's scene` `2.33 -> 0.68 ms` on `L26 OW` and `2.35 -> 0.67 ms` on `L26 EW`), while `RAC3_PERF_POST_FAST=1` transitions live Vulkan color/depth RTs in place (`vk::transition_pair()`, zero-copy `lighting_vk_post_depth()`) and replaces raster `BlurSep` + `Comp` with fused compute shaders `kLitPostBlurHCs` / `kLitPostCompBlurCs` / `kLitPostCompCs` (cutting `post: copies` `0.385 -> 0.000 ms` and `post: AO blurs` `0.469 -> 0.232 ms` on `L26 EW`). Live `=2` checks (`RAC3_PERF_WSCENE_MT=2`: `0 differ` across `L26 OW`/`L26 EW`/`L23 EW`/`L3 EW`/`L16 OW`/`L16 EW`; `RAC3_PERF_POST_FAST=2`: `0 differ` on `L26/L3/L1 EW` and `0 > 1 LSB` across `L23/L16 EW`), `proof_main` (`26/26` OW/O4 `0/700` `fbhash` diffs; `5/8` EW `0/700`, remaining `3` `0` RAM/shots/trace diffs and explained `<= 1 LSB` `uRays` / pre-existing GL flakes; `RAC3_SHADOW_HASH=100` `0 differ` on `L26/L23 EW`), switch-isolation proofs, and `gate.sh` (`GATE: PASS`, `1039s`, `14/14` tours, `15` oracle checks) all pass on `AMD Radeon 890M`. Benchmark (`bin_main` vs M50, 2 rounds swapped): `L26 OW` `65.0 -> 71.6` fps (`+10.1%`, `1% low 57.6 -> 60.1`), `L26 EW` `45.4 -> 52.0` fps (`+14.5%`, `1% low 40.8 -> 46.5`), `L16 EW` `+6.6%` (`73.7 -> 78.6`), `L23 EW` `+4.9%` (`74.5 -> 78.2`), `OW` mean `+0.5%`, `EW` mean `+5.2%` across all 9 EW levels (`docs/performance.md`).
- **M51: Order-Independent Shadow Caster Grouping + GPU Chunk Culling (`CASTER_OPT`) and `DATE_LOCAL_READ` Local-Read Audit (2026-12-04)** — Across `runtime/vk/vk_context.{h,cpp}`, `tools/gen_vk_shaders_world.py`, `tools/gen_vk_shaders.py`, `src/render/mrp_lighting.cpp`, `src/render/mrp_world_renderer.cpp`, and `runtime/gs/gs_draw.cpp` (`0` level-unit rebuilds, codegen fingerprint `38603b01f036`): `RAC3_PERF_CASTER_OPT=1` enables Vulkan 1.2 `drawIndirectCount` (`vk::has_draw_indirect_count()`), adds `vk::push_target_deferred()` on `vk_caster_target` (eliminating empty clear + `LOAD_OP_LOAD` render-pass splits), extends `#ifdef MRP_LIT` `_KEEP_CS_HEAD` to emit 16B `wpc_pos`, adds `kMrpwCastAabbCs` + `kMrpwCastCullCs` (8-corner `uLightVp` AABB frustum test + `sqrt(3)*uSphere.w + 0.05` cube sphere cull) + `kMrpwCastSolidVs`, coalesces solid kept `Tie`/`Shrub`/`Moby` casters across all passes into a single `vkCmdDrawIndirectCount` call, and groups frame-wide alpha-tested casters by `CasterAlphaKey` (`vkCmdDrawIndirect`). Culled `38.3%` solid / `27.2%` alpha on `L26 EW` (draws `2,066,718 -> 394,581`) and `98.7%` solid / `97.0%` alpha on `L23 EW` cubes (draws `29,784,339 -> 2,583,231`); clean `RAC3_PROF_DETAIL=1` (`=0` vs `=1`) cut `L26 EW` cascades `0.774 -> 0.556 ms` CPU / `2.377 -> 1.805 ms` GPU (`47.9 -> 51.2` fps, `1% low 37.7 -> 42.1`) and `L23 EW` point cubes `2.602 -> 0.323 ms` CPU / `2.616 -> 0.347 ms` GPU (`71.9 -> 85.2` fps `+18.5%`, `1% low 44.2 -> 50.1`), and lifted final-binary 9-level EW mean `+3.78%` (`L3 EW 72.9 -> 83.2` `+14.1%`, `shGPU 2.54 -> 0.62 ms`) even under external `rac1` build/oracle CPU/TDP load. Audited `from_rt && feedback` on `L26` (UV-shifted refraction triangles & `lin=1` `-0.25px` blur sprites, kept on `rt_read_copy`) and implemented `RAC3_PERF_DATE_LOCAL_READ` via `VK_KHR_dynamic_rendering_local_read` (`kGsDrawDateFs`, `vk::local_read_barrier()`): eliminated `0.452 ms` `DATE copies` with `0` sync hazards/diffs, but defaulted to `=0` on desktop/RADV GPUs after 3-way isolation showed CB flush + DCC decompress cost `+0.155 ms` net vs `rt_read_copy` (`=1` retained for TBDR GPUs). Verified `0` non-preexisting VVL/sync errors, `RAC3_SHADOW_HASH=100` `0 differ` (`L26/L23/L3/L1 EW`), `same.sh` `0/701` spot + full sweep (`26/26` OW/O4, `4/4` VK EW, `3/4` GL EW + `sc_main`/`sc_m51` `0/701`), and final `gate.sh` (`GATE: PASS`, binary `94212d3f541b`, `1038s`, `14/14` tours, `15` oracle checks) on `AMD Radeon 890M`.
- **M52: level 26's Z read from a fenced copy (`ZREAD_COPY`), the keep compute's split (`KEEP_SPLIT`), level 23's spike = a WAD decompression (`WAD_FAST`) (2026-12-05)** — Across `runtime/gs/gs_draw.{h,cpp}`, `runtime/vk/vk_context.{h,cpp}`, `src/host/gs_display.cpp`, `src/render/mrp_world_renderer.cpp` and `src/game/loader/loader.cpp` (`0` level-unit rebuilds, codegen fingerprint `38603b01f036`): level 26's lens-flare Z read is the game's first act, so its frame is the GPU's frame N-1 up to the read, then the game's update; a census showed no primitive after the last moby place writes the read's area (the refraction / blur primitives' alpha test NEVER keeps their Z; the particles' places write none). `RAC3_PERF_ZREAD_COPY=1` (Vulkan) copies the read's area of the target's depth there, before the post pass, with a fence of its own (`vk::read_image_region_fenced`), and the frame end's read takes it unless a later batch wrote that depth (replica over the area, Z views, depths made, world batches); `RAC3_PERF_KEEP_SPLIT=1` hands the keep compute to the GPU before the casters are recorded. Level 23's 1% low spike is frame 8166 in every run: a 2.78 MB WAD decompression (not the moby pass); `RAC3_PERF_WAD_FAST=1` runs the decompressor on the memory's own pointers where its accessors' inline cases would (`19.5-22.2 -> 4.5-4.8 ms` a call, the level load's 19.4 MB `118.6 -> 31.9 ms`). Proof: 22 `same.sh` pairs (main / M52 on 16 level-modes, VK + GL; `SHADOW_HASH=100` L26 / L1 EW; each switch 0 / 1) RAM every frame, traces, shots and 701 picture hashes each all identical, `ZREAD_COPY=2` 2,308 reads 0 differ, gate PASS. Loaded machine throughout (4.5-6.7 other cores): L26 EW `+6.0 / +11.5 / +21.1 %` (the read's wait `19.3-20.0 -> 14.4-16.0 ms`), L23 EW `+11.8 %` mean (1% low +3.3 fps, spike `~54 -> ~40 ms`), other levels within the load's drift (3-way check on L3 / L29); L26 EW at 60 quiet not shown (`docs/performance.md` "M52").
- **A0: the shared engine attached, the pad moved to it (2026-12-05)** — Stage A0 of rac-engine (its `docs/DESIGN.md` section 8, approved by the user on 2026-12-05): `engine/` is the submodule rac-engine (`../rac-engine.git`, private) pinned at `a4e3c94`; `src/host/{dualsense,rumble}.{h,cpp}` (M21's, rac1's #10) are the engine's `rac::pad` now (`engine/src/rac/pad/`, the same code, `rac3::` -> `rac::`, `getenv(RAC_ENV("DUALSENSE_OUT"))` = the same `RAC3_DUALSENSE_OUT` literal), with `rac::core` (`RAC_ENV`, header-only); `src/host/rumble.h` forwards (`rac3::rumble` an alias). `CMakeLists.txt` sets RAC3's description (`RAC_GAME_*`) and `add_subdirectory(engine)` (or `-DRAC_ENGINE_DIR=<checkout>`), links `rac::pad` PRIVATE to `rac3-native` only; `tools/setup.py` runs `git submodule update --init --recursive` on every run and has `--check`; the gate has an `engine` row. rac1's files re-checked first (native/1.0 `7d914d55`, main `4b03be95`: the same blobs, 0 code lines from rac3's). Proof: the reconfigure changed only `rac3-native`'s flags.make (the engine's include path), so make's dry run held 52 host objects and the 2 engine ones, 0 level units, `rac3_game`, `rac3_vu0l` or oracle objects (codegen fingerprint `38603b01f036`); `objdump -d -r -C` of the old and new `dualsense.o` / `rumble.o` / `host_pad.o` with `rac3::` -> `rac::`: the same 2,470 / 744 / 4,973 instructions and every `.rodata*` byte the same; the M21 `vibe` run (the tour, `vibration_strength 0.5`, `RAC3_DUALSENSE_OUT`): main's binary twice and the new one byte-identical (336 reports, RAM hash of every frame and shots the same); `gate.sh` PASS (engine, codegen, build, oracle 15 checks, 14 tours, guard; 1363 s). Open: `host_pad.cpp` straight to `<rac/pad/rumble.h>` (the forwarding header dropped), no `--update` in rac3's setup ([input.md](input.md), [architecture.md](architecture.md)).
- **M53: level 23's spike frame taken apart; the load's disc copy, prefetch and SPR DMA spans; the replica's feedback / DATE copies as boxes (2026-12-05)** — In `runtime/kernel/{disc,ee_hw}.cpp`, `runtime/iop/snd989_stream.cpp` and `runtime/gs/gs_draw.cpp` (`0` level-unit rebuilds, codegen fingerprint `38603b01f036`, `engine/` untouched). A testing event log (the game thread's host-visible events with wall and CPU time; not committed) showed level 23's frame 8166 is two game frames and a load: after two empty updates the queued 1.19 MB disc read completes, then the 2.78 MB WAD decompression, the vertex lighting bake 0x4905a8 (~5 ms loaded), the new mobys' update (~6 ms over a normal frame), then the next game frame. `RAC3_PERF_DISC_COPY=1` puts a disc read's sectors in EE RAM as one copy where `ee_write`'s inline case holds (1.9 -> 0.04 ms in the spike frame), `RAC3_PERF_DISC_PREFETCH=1` gives the read-ahead hint when the game queues a disc read, `RAC3_PERF_SPR_SPAN=1` moves scratchpad DMAs as spans; on Vulkan `RAC3_PERF_FB_BOX=1` copies a feedback run's texel box instead of the whole render target (widened, then whole, when a later primitive falls outside; copied pixels -38 % on L23, -46 % on L26 over runs that include level 1's first 3,100 frames) and `RAC3_PERF_DATE_BOX=1` the DATE runs' box. 0x4905a8's port is blocked: no hook point on its call chain (a `hooks.txt` entry + one regeneration, the user's decision); a quiet ~24 ms spike is not reachable with host code. Proof: 21 `same.sh` pairs - 14 main / M53 pairs on 10 level-modes (Vulkan and OpenGL; `SHADOW_HASH=100` L26 EW) and 7 switch pairs (each switch 0 / 1; the box switches have no `=2`: their pairs hash the picture from the level's start) RAM every frame, traces and shots identical, the picture hashes too but for two lone frames of M43's Enhanced flake (shown by reruns of each binary); `SPR_SPAN=2` / `DISC_COPY=2` 0 differ; `gate.sh` PASS on `f5ee4ac` (binary sha1 `218e03834b7b`). Timings (other cores 1.5-2.6 busy throughout, no quiet window in ~27 minutes of waiting): fps within the noise in interleaved main / M53 pairs; the box switches take the replica's copies 0.2-0.24 ms GPU a frame lower (L26 EW feedback copies 0.39 -> 0.20 ms) (`docs/performance.md` "M53").
- **M54: the user's one regeneration: hook points `0x4aec50` / `0x45b1a8`; tfrag's lighting by hand (2026-12-06)** — `tools/codegen/gen/hooks.txt` gained tfrag's lighting `0x4aec50` (the vertex light bake of a level load, level 23's `0x4905a8`, and the draw frame's step 1) and the new mobys' first update `0x45b1a8`; the code generated once (3,430 s, the 34 level units), **codegen fingerprint `110613da225f`** (was `38603b01f036`), level units rebuilt at `-j1`. With the port off the regenerated binary is main's: 10 pairs (L23 EW Vulkan / OpenGL, L26 EW, L1 OW Vulkan / OpenGL, L1 EW, L3 EW, L16 EW, L2 OW, L20 OW) RAM every frame, traces and shots identical. `src/perf/tfrag_light{,_hand}.cpp`: the routine by hand on every level (its normalised hash the same on all 34; the per-vertex loops on SIMD locals), `RAC3_PERF_TFRAG_LIGHT=1` by default (`=0` as generated, `=2` compare: 65,602 calls on 12 levels, 0 differ), `RAC3_LOAD_LOG` (testing) times both hook points. M54 against main and the switch 0 / 1: 16 pairs RAM, traces and shots identical (lone picture frames: M43's flake, shown by reruns). Gate PASS (codegen `110613da225f`). Level 23's frame 8166: the load's call 4.3 -> 2.6 ms; fps within the load's noise (4.5-4.8 other cores). Next: the ties' lighting `0x4b3368` (4.8 ms of that frame, no hook needed). Details: `docs/performance.md` "M54".
- **M55: the ties' lighting `0x4b3368` by hand (2026-12-07)** — `src/perf/tie_light{,_hand}.cpp`: the routine (the draw frame's step 2; the ties whose lighting changed, their vertices through VU0's micro programs `0x58` / `0x84` / `0xb0`, their shared vertices' colours) by hand on every level (its normalised hash the same on all 34; no hook point, no regeneration: **codegen `110613da225f`**, 0 level units rebuilt), `RAC3_PERF_TIE_LIGHT=1` by default (`=0` as generated, `=2` compare: 65,572 calls on 12 levels, 0 differ; the blend of two matrices, which no level's run takes, compared from forced input with `RAC3_PERF_TIE_LIGHT_BLEND=1`: 9,266 calls / 310,619 ties, 0 differ). M55 against main and the switch 0 / 1: 22 pairs RAM, traces and shots identical (lone picture frames shown by reruns to follow no binary: M43's Enhanced flake, and a rare Original one on L2 OW, open). Gate PASS. A call -25 % CPU (L23 EW 0.097 -> 0.073 ms, L2 OW 0.120 -> 0.088 ms); level 23's frame 8166: the 4 calls 4.7 -> 2.9 ms; fps within the load's noise. Level 23's class update `0x3a6870` assessed: not worth a port (~0 a frame, 2.8 ms once a load, level 23's own behaviour code). Details: `docs/performance.md` "M55".
- **A1: the platform, io, the limiter and the Vulkan safety net from the engine (2026-12-07)** — Stage A1 of rac-engine (its `docs/DESIGN.md` section 7, "A1 done"): `src/platform/*.cpp`, `src/io/`, `src/host/audio_limiter.h` and `src/host/vk_safety.{h,cpp}` are the engine's `rac::platform`, `rac::io`, `rac::audio` and `rac::vk` now (`engine/` pinned at `999dee2`; rac3's code apart from names, with rac1's additions beside it: `write_file_replace`, `memory_reserve`/`commit`/`discard`/`release`, `can_relaunch_self`, `relaunch_self`, two `set_environment`, macOS branches, and behind knobs rac1's coroutine and Windows thread list; RAC3 sets `RAC_KNOB_COROUTINE 0`, `RAC_KNOB_WIN32_THREAD_LIST 0`). rac1's files re-checked first (native/1.0 `c49b96ba`, main `4b03be95`; table in the engine's `docs/inventory.md`). `src/platform/platform.h` and `src/io/mapped_file.h` forward (`rac3::platform` an alias, `rac3::MappedFile` a using-declaration); `rac3_platform` is an INTERFACE target (`src/`, `$<LINK_ONLY:rac::platform>`), so `rac3_game`, the levels, `rac3_vu0l`, the oracle, the exporters and `rac3_vk` keep their flags and reach the engine's headers by their path in `engine/`; `audio_out.cpp`, `main.cpp`, `host_pad.cpp` include the engine's headers (A0's `src/host/rumble.h` dropped). `tools/setup.py` takes `--update`; the gate's engine row runs the engine's `tools/checks/game_names.py`. Proof: the reconfigure changed the flags.make of `rac3_runtime`, `rac3_profiler`, `rac3_jobs`, `rac3_formats` and `rac3_devtools` only (`rac3_vk`'s, changed by a first reconfigure and changed back, given main's mtime again; none of `rac3_game`, the levels, `rac3_vu0l`, the oracle, the exporters, `rac3_vk`, `rac3-native`); the build compiled 58 objects, the dry run's list (0 level units / generated units / oracle objects; one `rac3_game` object, `lib/libmc.cpp`, the declared exception: it includes `platform.h`); `objdump -d -r -C` of all 58 against main's (`LC_ALL=C`; names normalised, alignment nops and jump offsets inside a function, resolved rip displacements and `.LC` labels compared by content): the same, rac1's additions the only new code (`platform_posix.o`: 9 functions and a cold clone, and `/proc/self/exe` in its strings); Windows cross-compiled (mingw) the same with 8 additions; the setup's exporters (`rac3-unpack` x2, `rac3-levelcore export`, `rac3-worldexport`, `rac3-mobyexport`) main / candidate: 7,432 files byte-identical; a Vulkan tour (`tour_d`, `RAC3_RENDERER=auto`, `RAC3_VK_MARKERS=1`, `RAC3_AUDIO_MIX=hp`, `RAC3_AUDIO_WAV`; AMD Radeon 890M) main / candidate: trace, RAM every frame, shots and the WAV identical (the limiter on 12,216,204 frames in both), `RAC3_VK_FAIL=crash` (exit 70, the start marker left) and the next start (OpenGL, "the last Vulkan start did not finish") the same; `tools/native/gate.sh` on `wip/a1`: GATE PASS (1046 s: engine with the game-names check, codegen `110613da225f`, build 0 objects, oracle 15 checks, 14 tours, guard census + trap). Details: the engine's `docs/DESIGN.md` "A1 done", `docs/compat.md`.
- **M56: level 26's frame start: the world scene's tail (2026-12-07)** — `RAC3_PERF_SCENE_TAIL=1` by default (`src/render/mrp_world_{scene,renderer}.{h,cpp}`): the ~1 ms the scene's build ran in a row after its tie walk shortened (the tie places' plan made after the scene is handed over, the draw commands on three threads, the kept vertices' slots with them). 30 pairs on the final binary: RAM, traces and shots identical (Vulkan and OpenGL, Original and Enhanced; two lone L23 EW picture frames, one on each binary: M43's flake); `=2` 0 differ; gate PASS; codegen `110613da225f`, 0 level units. The scene's wait on L26 0.6-0.8 -> 0.25-0.3 ms; `L26 EW` loaded 55.3 -> 57.3 and 56.4 -> 57.7 fps: **still under 60**, no quiet window in an hour's wait. The GPU up to the Z read's copy measured by pass (7.2 ms); three exact changes to it tried and removed (none faster). Found, not fixed: `RAC3_PERF_PLAN_THREAD=2` (testing) segfaults on Vulkan, on main too. Details: `docs/performance.md` "M56".
- **A2: the profiler, the job pool and the Vulkan context from the engine (2026-12-07)** — Stage A2 of rac-engine (its `docs/DESIGN.md` section 7, "A2 done"): `src/profiler/host_profiler.cpp`, `src/jobs/` and `runtime/vk/vk_context.cpp` are the engine's `rac::profiler`, `rac::jobs` and `rac::vk` now (`engine/` pinned at `c465ecc`; rac3's code apart from names). `src/profiler/host_profiler.h` and `runtime/vk/vk_context.h` forward; the profiler's stages, workers and counters are `src/rac_game/profiler_zones.def`; `rac3_vk` is the built shaders alone, and `main.cpp` tells the engine when there are none (`vk::init_no_shaders`). Knobs `RAC_KNOB_JOBS_ONE_CALLER 0`, `RAC_KNOB_VK_RAY_TRACING 0`. Nothing in RAC3 calls the job pool (main's binary held none of it). Proof: the reconfigure changed only the engine's own flags.make (`rac_vk`; `rac_profiler` and `rac_jobs` new); the build compiled 24 objects, none of `rac3_game`, the levels, `rac3_vu0l`, the oracle or the exporters; all 24 the same machine code as main's once names are normalised (380,509 instruction and relocation lines; the one addition `init_no_shaders`, 83). main / A2 pairs, the RAM unmasked every frame, the traces and the shots all identical: Vulkan L1, L23, L26 Enhanced and L1, L2, L3 Original, OpenGL L1 Enhanced, the 20,000-frame tour on Vulkan Original and Enhanced. The pictures' hashes every frame: the six Vulkan pairs identical (7,205 pictures); lone frames in the other three comparisons, each shown to be main's own by repeats (RAM identical in all of them): OpenGL L1 Enhanced in 5 of 40 runs of each binary (M43's); `tour_w` 3 frames, main's repeats off in others of their own; `tour_d` 6 frames (below). The profiler's CSV (86 columns), summary and trace the same in structure on Vulkan and OpenGL, with GPU timestamps on both; `RAC3_VK_FAIL` (loader, check, first, lost, crash and the start after), the pipeline cache and `RAC3_VK_VALIDATION` (synchronisation checks on: 0 hazards - without the check M58 turned on -, the same 10 errors at the close) as main's; a build linked without shaders falls to OpenGL with its line; Windows cross-compiled (mingw), not run: the same code but `vk::init`'s block layout, which the added function moves (without it, identical). The gate on this commit: the engine's `docs/compat.md`. **Found, not A2's, open**: Original on Vulkan is not deterministic in the tour at frames 6027 and 9069..9085 (after the teleport at 9050): main's six runs differ among themselves there (the picture only, never RAM).
- **M57: why Original's picture varied on Vulkan (2026-12-08)**, [rendering.md](rendering.md) "M57" — On the Radeon 890M (RADV) a compressed depth tile (8 x 8 pixels) was now and then left as one triangle's plane over the whole tile, and what was drawn there after it was lost: pieces of ties missing in the 4:3 tour, other ones in every run. The draws are the same and in one rendering instance, where Vulkan keeps their order: the driver's fault or the GPU's. The render targets' depth images are now made uncompressed on AMD's GPUs (`runtime/gs/gs_draw.cpp`, the engine's `create_image_uncompressed`; `engine/` at `b5019f1`); the shadow maps keep it. main 15 runs of 15 wrong -> 0 of 15; a frame drawn over and over: 196 of 10,320 draws wrong -> 0 of 15,480 (`RAC3_REDRAW`, testing). Costs 3 to 7 % of the frame rate (level 26 Enhanced 61.4 -> 59.4). Nine main / M57 pairs RAM / trace / shots the same; gate PASS. Open: M55's level 2 frames and M43's flake are other causes; the re-begun renderings' missing barriers.
- **A3: the verification's shared parts from the engine (2026-12-08)** — Stage A3 of rac-engine (its `docs/DESIGN.md` section 7, "A3 done"): the behaviour trace's file (R1BT), the bridge guard's core (its R1BGUARD census), `verify_trace.py` and `guard_report.py` are the engine's `rac::verify` and `engine/tools/` now (`engine/` pinned at `d581898`). RAC3 keeps the trace's fields and sound commands (`src/host/behav_trace.cpp`), the guard's range sets, level map, accessors and hook (`src/game/bridge/guard.cpp`), the tours and the gate; thin files at the tools' old paths keep the commands working. The gate's guard row now also wants the census's report not empty. Proof: the reconfigure changed no flags.make (`rac_verify`'s is new); the build compiled 5 objects, none generated; `main.cpp`'s machine code is main's (18,469 lines), the other four really changed, so they are proved by what they write. main / A3: the raw traces of `ref_d`, `l2_d`, `l20_w` and `l31_d` byte-identical (224 MB; RAM, shots and digests too); the census on levels 1 and 2, two runs each, the same counts for every range, kind and function (5,635,886 and 6,519,799 accesses); 11 traps and wrong settings in the game (5 trap, a range nobody touches does not) with the same log and the same named stack; 34 more on both guards in a harness (scopes, threads, range edges, a map that changes: 14 trap). The old and new tools gave the same output and exit code on 338 cases for `verify_trace.py` (308 must fail, and do) and 25 for `guard_report.py`: one bit changed in each field, files cut or mangled, goldens altered. rac1's existing traces are read by the engine's tool, and three written again by its writer byte-identical. Vulkan pairs, L1 Enhanced and L3 Original: RAM, traces, shots and 701 pictures each identical. Windows cross-compiled, not run. The gate on this commit: the engine's `docs/compat.md`.
- **M58: the Vulkan hazards, and Original's rare odd frame on level 2 (2026-12-08)**, [rendering.md](rendering.md) "M58" — The validation layer's whole list had two causes: renderings begun again on a target with nothing ordering them after the one before (real: the engine now adds the barrier where one is needed, at no measurable cost), and the shadow casters' set naming the map drawn into (not real; cleaned). Level 2's odd frame: on the Radeon 890M a compressed colour target now and then loses a few pixels of a draw, the driver's fault or the GPU's. The render targets' colour is no longer compressed on AMD's GPUs with Graphics Original (`RAC3_COLOR_COMPRESSION`); Enhanced keeps it. Level 2 redrawn: 8 odd in 148,400 draws -> 0 in 224,000. Costs Original 2 to 9 % (level 26 71.0 -> 69.3 fps); **level 29 Original no longer holds 60** in two bursts of effects (1 % low about 61 -> 48), from the uncompressed targets. `RAC3_PERF_PLAN_THREAD=2`'s crash fixed. Nine main / M58 pairs RAM / trace / shots the same. Gate PASS. Open: level 29's bursts, Enhanced's flake on level 23 (another cause, not found), Original's bottom edge after Enhanced and back (on main too).
- **M59: census of Original; its effects' bursts (2026-12-08)**, [performance.md](performance.md) "M59", [rendering.md](rendering.md) "M59" — Every timed level's Original mean is over 60; six miss 60 in the 1 % low (12, 13, 16, 20, 26, 29). On 12, 20 and 29 bursts of particles: their AFAIL split's Z pass (every pixel discarded) is left out and their pixels that change nothing discarded, with Graphics Original in the effects' places only (Enhanced and everything else as before): 1 % low 29 45 -> 68, 20 44 -> 59, 12 53 -> 75 under load, every picture the same as main's. Found: an open GPU-side fault in main's Original (a replica layer now and then not drawn on a 2 x 2 quad; level 20 main 6 in 100,000 redraws), more frequent when that layer's Z pass was left out, which M59 therefore keeps.
- **M60: the replica's lost layer on Vulkan, fixed (2026-12-09)**, [rendering.md](rendering.md) "M60" — Now and then (Original, Vulkan, the 890M) the first layer of the replica's two-layer surfaces lost its write on one 2 x 2 quad when draws were in flight together (`RADV_DEBUG=syncshaders` 0 / 240,000; HiZ, DCC, binning, M44's dynamic state, the dual-source output ruled out). That layer's blend is a replace; drawn with blending off (`RAC3_PERF_REPLICA_REPLACE`, default on) level 20's redraws went from 17 / 300,000 (main) to 0 / 380,000, with RAM, traces, shots and every picture the same as main's on 11 pairs (levels 1, 2, 12, 20, 26, 29; Original widened and 4:3, Enhanced) and a planted error caught.
- **Corrected Texts (2026-11-28)**, [settings.md](settings.md#corrected-texts): rac1's row (main menu > Options > Advanced, off by
  default, `corrected_texts` in advanced_options.txt, shown only with the PAL disc as a data disc). The study (scratch/ct/PLAN.md):
  every bank the game relocates compared by id, 1,749 differing strings classed; 324 real corrections taken (English 9, French 99,
  German 121, Spanish 43, Italian 52), the PAL release's wording, titles and new texts left out, the 74 multiplayer / online ones kept
  for later. The strings read from the PAL disc at run time (the repository: numbers only), written to the EE block 0xf2000..0xfc000,
  the relocated tables' records pointed at them; checked at the text lookup's hook point and after each game frame (no regeneration).
  Row off: the gate (RAM every frame, traces, shots). Row on: RAM dumps differ only in the block and the patched pointers (the front end,
  level 1, the help log's global bank, a level load); shots in four languages.
- The hardware the game reaches is host code: the kernel's calls (`runtime/kernel/ee_kernel.cpp`; `_GetGsDxDyOffset`,
  syscall 128, as the BIOS's: sceGsSetDefDispEnv asks it in the 480p mode, `0x1d5520` set; every call level 1 makes
  modelled as the BIOS's or shown to need nothing, the BIOS's handlers read in a PCSX2 save state's kernel), the SIF and the
  IOP's modules ([`docs/reversing/iop.md`](reversing/iop.md), decision 15), the DMA channels, the GS's registers, the
  memory card (`src/game/lib/libmc.h`, a virtual card, in memory unless `RAC3_MEMCARD_DIR` names a folder), the pad
  (`src/game/lib/libpad.h`, [`docs/reversing/pad.md`](reversing/pad.md): the keyboard, the mouse and the first gamepad through
  the bindings in `~/.config/rac3-native/controls.txt`, rac1-native-game's; [input.md](input.md)).
- The debug menu (`--debug-tools`, F1 / R3), rac1-native-game's carried over ([Settings: debug tools](settings.md#debug-tools),
  `src/_devtools/README.md`): Game, Player, Items, Mobys, Camera, Rendering, Audio, Levels, Engine and Profiler, on RAC3's
  addresses (each checked in a run) and the game's own functions (give_item, moby_retire, the level exit); the host profiler
  (`src/profiler/`). rac1's Lights, Sun, Textures, Unlocks, hoverboard and free camera wait for their RAC3 counterparts.
- Reverse engineering notes: [`docs/reversing/`](reversing/) (the loader, the memory map, the boot to the
  main loop, the level table, the languages).

**2026-12-22 (later): regenerate the code again, rac-engine 0.1.13.** The engine's translator now keeps the EE stack's top with
sp when a function writes sp from a register (an alloca, `subu sp,sp,v0` .. `move sp,s8`): a callee's frame was taken from the
block such a function made for itself and cleared at the callee's end. About 600 such writes, in every level and the front end;
seen on level 33 (Qwark's Vid-Comic 2), whose laser beams ran from each emitter to the world's origin and are electric arcs
between the emitters again. Run `./setup.sh` (the code's fingerprint differs, so it generates it again).

**2026-12-22: regenerate the code.** `tools/codegen/level_unit.py` now finds a callback whose address passes through
another register before its `addiu` (a0240d8). Every level unit gains one function, and on level 5 the taxi's smoke ages
and clears again. The generated code changed: run `./setup.sh` (it generates the code again, as its fingerprint differs),
or build against a tree made by the current generators.

## The plan

| Phase | What | Done when |
|---|---|---|
| 0 | The skeleton: hardware layer, setup, build, rules, the pre-commit hook | the baseline runs headless |
| 1 | Reverse engineering of the basics: the loader, the memory map, the boot to the main loop, the level table and how a level's code is loaded, the languages | the notes in `docs/reversing/` |
| 2 | The oracle: the R5900 interpreter on RAC3's memory, RAM dumps, the first batches (the loader's decompressor first) | a batch passes |
| 3 | Render first: the camera, the world's render dispatch, the MRP's assets for RAC3's formats | Veldin drawn from a free camera |
| 4 | The debug menu adapted; the hero, the mobys, the game's own start | Veldin playable |
| 5 | The other planets, one at a time | |

Out of scope for now: online play (DNAS / NetGUI). Single player first; local multiplayer, the
Qwark vidcomics and the rest come after.

## The reference run

```bash
RAC3_PAD_SCRIPT="1350:start,1356:-,1550:down,1556:-,1650:cross,1656:-,1750:triangle,1756:-,1950:cross,1956:-,2050:start,2056:-,2150:start,2156:-,2250:start,2256:-,2350:start,2356:-,2450:start,2456:-,2550:start,2556:-" RAC3_HEADLESS=1 RAC3_FRAMES=3450 RAC3_SHOTS=300,1649,2950 ./build/rac3-native
```

With `RAC3_AUDIO_WAV=<file>` it also writes the sound ([Audio](audio.md#checked) has what it should hold).
It must not crash; frame 300 is the splash text, 1649 the main menu with NEW GAME selected, 2950 level 1 (NEW GAME,
"No" to the save file, "Continue anyway", START through the cinematics). The oracle: `build/tests/ovl_oracle` (all batches) must print `PASS`.

## The gate

Every change from M26 on is proved by `tools/native/gate.sh` ([native.md](native.md#the-gate-toolsnativegatesh)). It checks the
codegen fingerprint, runs the build and the oracle, then runs the 14 tours (behaviour trace, RAM hash every frame and screenshots,
all against the goldens) and the bridge guard. It prints a PASS / FAIL table (`--ramhash-mask packets`, M28d: the RAM hash
without the packet buffers, against `scratch/native/golden_packets`). Capturing new goldens and proving a wave are
covered there too.
