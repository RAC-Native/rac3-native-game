# Settings

What a player can set, where it is kept, and the debug tools. rac3-native follows rac1-native-game's
[Settings](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/settings.md): its Graphics, Controls and Advanced pages
come over as the port reaches them (M7, [renderer-port.md](renderer-port.md)). The controls' bindings are in
`~/.config/rac3-native/controls.txt` ([`reversing/pad.md`](reversing/pad.md)), the Advanced page's rows in `advanced_options.txt`
and the console's language in `console.txt` (M17, below), the memory card in `~/.local/share/rac3-native/memcard` (another with
`RAC3_MEMCARD_DIR`, a testing variable). What rac1 has and rac3 does not yet: [port-inventory.md](port-inventory.md).

## Graphics

`src/enhance/graphics.{h,cpp}` (rac1's `src/game/enhance/graphics.cpp`, its preferences' file and keys). Every row changes only
what the host draws, never the game's state; every default is the original's picture ("Original": with the defaults the frame is
drawn as before M7, checked to the pixel, [rendering.md](rendering.md#the-graphics-settings-m7)). The rows are set on the in-game
Graphics page (Pause > Options > Graphics, below), in the preferences file, or in the debug menu's Rendering tab (its "Graphics"
section, which writes the preferences as the page does).

| Row (file key) | Values | Default | State |
|---|---|---|---|
| Renderer (`renderer`, `renderer_set`) | OpenGL, Vulkan, and on Windows DirectX 12 where the build has it (`renderer auto` until chosen) | auto: Vulkan in a window, OpenGL headless | done (M23, rac1's row, first on the page): read once at the start, a change takes effect at the next start; OpenGL when Vulkan cannot start or its last run failed, the reason in the log's `[renderer]` line and the row showing `Vulkan (OpenGL)`; `RAC3_RENDERER=vulkan\|d3d12\|opengl\|auto` for one run ([vulkan.md](vulkan.md)); DirectX 12 falls back to Vulkan, then OpenGL. **Not verified** in a window (every run headless) |
| GPU (`gpu <name>`, `gpu_uuid`) | Automatic, then the Vulkan devices by a short name ("Radeon 890M", "RTX 4070 Ti"; two alike " #2") | Automatic: the best one that can run the renderer | rac1's row: read once at the start, a change takes effect at the next start; kept by UUID, then by name; one not there at the start, or that cannot run the renderer: the automatic choice, the reason in the log's `[gpu]` lines, the row still showing it. With the Renderer row on OpenGL it shows `Not with OpenGL` and does not step. `RAC3_GPU=<number, part of the name or UUID, auto>` for one run, over the row. The names' rules are the engine's (`rac/vk/gpu_name.h`). **Not verified** in the game |
| Display (`display`) | Window, Fullscreen (the primary monitor at its mode) | Window | done |
| Monitor (`monitor <name>`) | Primary, then the connected monitors by name (GLFW's; two of one name told apart by their place) | Primary | done (M17, rac1's row): fullscreen on it at its mode, a window centred on it (on Wayland the compositor places windows); its refresh for the pacing; kept by name, a monitor not connected at the start falls back to the primary. **Not verified** in a window (every run headless: no monitors listed, the row shows Primary) |
| Window Size (`window w h`) | 640x480 to 3840x2160, rac1's 16 sizes | 960x720 | done |
| V-Sync (`vsync`) | Off, On | On | done (the swap interval; with Vulkan (M23) the present mode, a picture held for several refreshes paced by the clock; the game still paced to 60 Hz, `Pacer`) |
| Frame Rate Cap (`fps_cap`) | 30, 60, 120, 144, 240, Unlimited | 60 | done: 30 shows every second game frame (two game frames a picture); above 60 nothing changes (the game makes 60 pictures a second) |
| Game Speed (`game_speed`, percent; written only when not 100) | x0.50 to x1.20, steps of x0.10 | x1.00 | in play only, [below](#game-speed); rac1's and rac2's row, last on the Display page. **Not verified** with the game |
| Render Resolution (`render_scale`) | Original (the GS's: 512 x 448), x0.50 to x2.00 of the window's | Original | done: the 3D's targets (below) |
| Aspect Ratio (`aspect`) | 4:3 Original, 16:9, Fill Screen (the window's shape, 4:3 to 32:9) | 4:3 Original | done: the game's state the same as at 4:3 but the sun flare's occlusion (below) |
| Fit to Screen (`fit`) | Black Bars, Stretch | Black Bars | done |
| HUD (`hud`) | 4:3 Original, 16:9, 21:9, 32:9, Fit Screen | 4:3 Original | done (M8): the ammo and bolts panels to the HUD's box's corners in a widened view (below) |
| Field of View (`fov`) | x0.75 to x1.50 of the original's, both angles | x1.00 | as Aspect Ratio (the widened view's) |
| Level of Detail (`lod`) | Original, Low, Medium, High, Maximum | Original | done (M8): the passes' LOD distances x2 / x4 / x8 / x16 in the picture's run (below) |
| Texture Detail (`texture_detail`) | Full (the GPU's mip choice over every level), Original (PS2: the GS's level from Q) | Original | done in rac1's renderer (`RAC3_RENDERER=mrp1`); the batch MRP always Original |
| Anti-Aliasing (`fxaa`; written only when on) | Off, FXAA | Off | written: the 3D's jagged edges smoothed, the HUD and the text sharp ([below](#anti-aliasing)); rac1's row. **Not verified** with the game |
| **Graphics** (`graphics`) | Original, Enhanced | Original | done (M18, rac1's switch): Original the PS2's picture, every row below ignored (kept, hidden); [below](#graphics-original--enhanced-and-the-presets-m18) |
| **Preset** (none: what the rows below match) | Low, Medium, High (Custom when they match none) | High | done (M18, rac1's presets) |
| Lighting (`lighting_quality`; `lighting` before M18) | Low, Medium, High, Original | High | done (M12, rac1's renderer): the sun's cascaded shadows, the world and the mobys relit by the sun ([lighting.md](lighting.md)); the sun off in the interiors (M13, [a table](lighting.md#interiors-m13)); Original (M18): the sun off everywhere, the other rows on top |
| Shadow Strength (`shadow_strength`) | 50 .. 100 % | 70 % | done (M12) |
| Shadow Distance (`shadow_distance`) | Low, Medium, High, Maximum | Maximum | done (M12): how far the mobys cast |
| Dynamic Shadows (`dynamic_shadows`) | Off, On | On | built (M12): the point lights' cube shadows; seen with All's zone lights (M13), the game's dynamic lights never lit in the runs made |
| Secondary Lights (`secondary_lights`) | Off, Game's, All | All | built (M12): the game's point lights per pixel (their shadows); All (M13): the level's zone lights added, their reach ours ([lighting.md](lighting.md#point-lights-m13)) |
| Ambient Occlusion (`ambient_occlusion`) | Off, SSAO, SSAO+, HBAO, GTAO, GTAO 1/2, SSAO 1/2, SSAO+ 1/2, HBAO 1/2, MXAO, MXAO 1/2 (rac1's values 0..10) | MXAO | done (M12 SSAO; M18 rac1's other modes, [lighting.md](lighting.md#the-other-occlusion-modes-m18)) |
| AO Intensity (`ao_intensity`) | 25 .. 125 % | 75 % | done (M17): the occlusion's weight in the picture (75 % the weight it had before the row; rac1's row, which scales its modes' strength); nothing without Ambient Occlusion. Proof (Lighting High, SSAO, the reference run to 3600): 75 % the pictures 3000 / 3500 the same as before the row (0 px), 125 % / 25 % darker / lighter (up to 11 / 10 levels, 30 % of the pixels); RAM the same at every frame |
| Sun Rays (`sun_rays_quality`) | Off, Low, Medium, High | Low | done (M12) |
| Ambient Particles (`ambient_particles`) | Off, Low, High | High | done (M14, rac1's renderer): our dust, ash, motes, fireflies in the air of the levels a table names ([particles.md](particles.md)); independent of Lighting |
| Surface Detail (`surface_detail`) | Off, On | Off | done (rac1's renderer), experimental: the materials and their numbers a level's light file names ([materials.md](materials.md)); no level has such lines yet; nothing with Lighting Original; not in the presets |
| Per-Pixel Lighting (`pixel_lighting`) | Off, On | Off | done (rac1's renderer), experimental: the sun and the lamps smooth over the characters and objects ([lighting.md](lighting.md#per-pixel-lighting)); nothing with Lighting Original; not in the presets |

- **The widened view** (Aspect Ratio, Field of View; `src/render/view_widen.h`): built on rac2-native-game's widescreen (its
  docs/widescreen.md) and rac1's shadow runs: the game only ever sees its own 4:3 projection. When the view is not the original's,
  each draw frame (0x4010d0, the outermost hook there) runs twice from the same state. First the picture: on a journal of EE memory,
  the projection block 0x1e7600 set up again by a hand port of RAC3's projection set-up 0x3ffac8 (rac1's 0x1f7980) with its x
  tangent times the widening and the field of view, its y tangent times the field of view (the game derives y from x: the original
  function cannot widen one alone); everything the frame draws is culled and projected in that view (the world, the mobys, the VU
  programs' constants, the EE's effects); then every byte it changed is put back with the registers, VU0, the hardware's and the
  kernel's state (`src/host/ee_run_state.h`). Then the game's own: the same frame in its own projection, nothing of it shown (the
  transfers it starts silent, the FIFOs' quadwords dropped, no observer of its drawing): what it leaves is the game's state, as at
  4:3. The packet both runs built is sent later, in parts (the next frame's start, 0x4c1d30, sends the first; the game's DMA handler
  each next one, the DMAC stopping at the packet's IRQ tags 0x92010000 .. 0x92080000): at each part's start (`g_dma_kick_observer`)
  the widened run's part is sent first, from memory as that run left it (the packet and the scratchpad; elsewhere its bytes where
  memory still holds the game's run's), memory is put back and the game's own transfer runs silent. rac1's renderer's projection 0
  and the GS replica's projected 3D are drawn over the view's whole width, the 2D (HUD, menus, text) on the 4:3 frame in its middle
  (`Viewport::xscale`). Movies keep their 4:3 box. The view's shape is 4:3, 16:9 or the window's (Fill Screen), shown with black
  bars or stretched (Fit to Screen). The cost: the draw frame's EE work twice (the reference run to 4000: 48 s at 4:3, 74 s at
  16:9, headless and unpaced).
- **The game's own 16:9 option** (Options > 16:9 (WIDESCREEN), its byte 0x1439fd: the projection's y tangent over 4/3, an
  anamorphic picture for a 16:9 TV; 0x3ffac8 reads it) is not followed, as rac2's (its 10935a8): the byte is left as the game has
  it (the game's state), and while the widened view's window is open its crop is undone (y times 4/3). Its menu row and Progressive
  Scan's are not offered (Pause > Options > Audio / Visual, below), as rac2's 176415d: with the enhancements (a window), never in a
  headless run.
- **Render Resolution**: RAC3 draws its 3D into a frame-sized render target (512 x 512, page 244 on level 1) that it copies to the
  screen in 32-pixel strips; the GS replica made that target at the GS's resolution, so the 3D was 512 x 448 scaled to the window
  whatever the window's size (both renderers). Original keeps that (the default: the pictures as before). Another value makes the
  frame-sized targets that fraction of the view's pixels (`Viewport::rt_kx / rt_ky`, `gs_draw.cpp` `RenderTarget::kx / ky`: the
  targets' drawing, scissors, the strips' sampling, the lens flare's depth reads and the pause menu's stored picture in the GS's
  pixels as before); the 2D is drawn at the window's resolution as it always was. (rac2's c0e3e73a: the same split.)
- **The game's state in a widened view**: the same as at 4:3, byte for byte, but for one value the picture itself gives (below). Before
  the two runs above the widened projection was undone at the frame's end and the moby draw loop's drawn flag +0x31 kept as the 4:3
  view's, and the game still went another way from about frame 3100 of the tour (the frame's drawing leaves more than the update
  could be kept from reading). Proved with `RAC3_RAMHASH=1` (EE RAM hashed after every frame, the IOP clock's BCD bytes 0x140b00..
  and 0x1d4be0.. left out, the only bytes two runs of the same input differ in) and `RAC3_RAMDUMPS` (EE RAM and the scratchpad at
  some frames), 4:3 against 16:9, 32:9 (Fill Screen at 1920 x 540) and the field of view x1.50, one run at a time:
  - the reference run (scratch/pads.txt) to frame 4000: every frame's hash the same; the dumps at 3000, 3500, 4000 the same but for
    the IOP clock's bytes;
  - the tour (scratch/fix/tour.sh's input) to frame 20,000: every frame's hash the same but frames 10,425 to 10,428 (all three
    views); the dumps at 10,000 and 20,000 the same but for the IOP clock's bytes.

  **The exception: the sun's lens flare's occlusion.** The flare (0x34ee28) asks the GS how much of the sun's 16 x 8 pixels nothing
  was drawn at (an occlusion query, 0x405580 at the next frame's start: the GS's depth read back into EE memory) and keeps the share
  at 0x1e1a88, which scales its sprites. The GS holds the widened picture, which has the sun elsewhere and narrower: the query reads
  where the widened picture has the 4:3 frame's point (`src/host/gs_display.cpp` `store_z_hook`, `view_picture_scale`), so the share
  is the 4:3 one wherever the sun is wholly seen or wholly hidden; while it is partly hidden the two pictures' pixels differ and so
  may the share (the tour: four frames, 0x1e1a88 and the flare's sprites in the packet, the game's course the same afterwards).
  Exact would need the 4:3 picture's depth, which is not drawn. Without the mapping the flare read the wrong place of the widened
  picture (552 frames of the tour differed, and the flare was drawn dimmed or hidden wrongly).

  **Another picture read back (M10).** Skipping a level's first scene (levels 2, 4, 9 at the START that skips it) the game
  copies the frame from the GS into EE memory (level 2: 0x6ac000..0x748000); in a widened view that is the widened picture. The
  game's course stays the same (the state log, every other MB of EE memory, levels 2, 4, 9 to frame 5,400 at 32:9); exact would
  need the 4:3 picture, as for the flare. Open. Tried in M11 (branch `wip/m11-readback43`, not merged): the frame's transfers
  logged as the game's own run made them, and at a read back of a widened frame-sized target the shown frame run again on the
  replica from its start state and drawn at 4:3 into the targets, the widened picture shown where the game puts the read one
  back. Level 2's scene skip at 32:9 against 4:3 (batch MRP, `RAC3_CLOCK` fixed): the copy (52 CT24 tiles of 64 x 64 the game
  draws from the frame at sbp 10048.. and reads back) then differs by 2,112 bytes, values off by 1..2 in the last tiles, instead
  of 625,102; not exact, so left out.

  **The single run (M15; `RAC3_VIEW_RUNS=1`, not the default).** The draw frame runs once, as a sequence of steps, each
  run twice in a row: first in the game's own world, quietly, then widened for the picture. The steps are every pass at its hook point
  and the draw frame's own code between them (`render_frame.cpp` `frame_step`: its start with render_view_setup, the markers and the
  draw lists between the world passes, the sky and tfrag, the ties, the shrubs, the mobys, the effects' block, the HUD block, the tints,
  the world passes' lighting and ends, the mobys' textures' slots, the fog). Memory holds the picture's world; the own world is kept
  beside it where the two differ: EE memory and the scratchpad by byte, the frame packet buffers by page, the registers the draw frame
  hands from step to step (the EE's and its own `OrigRegs`, with f0), VU0's registers and data and the hardware's registers. What runs
  once between the steps (the DMA waits, the VU0 programs' upload, the frame's time) is both worlds'; the packet's write pointer is
  carried by what it appends. At the draw frame's end the own world is put in memory - the game's state as the double run's second run
  leaves it, its packet and write pointer included - and the picture's bytes are kept apart as the double run keeps them, sent with the
  packet's parts. Each widened step starts from what the own world left at the frame before and from what the widened steps before it
  left: the double run's first run, so the same picture.

  How it was found (M7 part 3 had the targeted fixes - the moby drawn flag, the particles' drawn bit, the tie instances' fields - and was
  not exact): `RAC3_VIEW_ORACLE=2` runs the single run's frame and the game's own run of it from the same state every frame and lists
  what differs at the end (`RAC3_VIEW_ORACLE_SHOW=<lo>-<hi>,..` the words, `RAC3_VIEW_ORACLE_ALL=1` the packets too), so each frame's
  difference is its own; `RAC3_VIEW_TRACE_ADDR=<hex>` follows a byte through the steps (which step's own and widened runs wrote what).
  In order: the tie and shrub passes leave visibility lists (0x240880 .., DMA'd from the scratchpad) the next frame reads; the world
  passes' lighting and ends (0x4aec50 / 0x4b3368 / 0x4a3d80 and 0x4adb20 / 0x4af610 / 0x4a2090) write the instances' lighting caches
  (0x1a7.., 0x1ae.., 0x18fe3e0) from the widened lists; the moby pass's mobys drawn only widened are skinned (their joints' matrices,
  0x14f5660 .. on the tour), their texture groups uploaded (the slots 0x2002f0, the classes' TEX0 0x188edd0 ..), their drop shadows
  listed (0x21f0e0); the draw frame's own code and the steps' registers carry packet pointers (0x1df9f4, 0x201d80, the low memory
  0x0..0x6f a particle record at 0 writes); the steps' f0. Running every pass in both worlds made each of these exact by construction;
  the cost is the steps' second runs and their journals, not a whole second frame's: the moby pass's own run is most of it.

  Proofs (`RAC3_RAMHASH=1` with `RAC3_RAMHASH_FILE`, every frame, one run at a time, 4:3 against 16:9, 32:9 at 1920 x 540 and the
  field of view x1.50, `RAC3_RAMHASH_MASK=packets`: the two frame packet buffers, the packet's write pointer and statistics): the
  reference run to 4000 the same at every frame; the tour to 20,000 the same but frames 10,425..10,427 (the sun flare's occlusion
  share 0x1e1a88, as the double run) and 18,791..19,192 (MB 7, below); levels 2, 3, 8, 20 (the warp at 3100, to 4600) the same but
  for MB 7 from the warp until the new level's data covers it (to 3502, 3502, 4006, 3475). Without the mask the reference run is the
  same at every frame but for those MBs (6..8) from frame 2560: a few hundred bytes the moby pass's skinning leaves at the far end of
  the frame packet buffers (b + 0x1626ec .., floats; b + 0x10321c ..) differ from the 4:3 run's. They are the drawing's own data,
  written by the moby pass and read by nothing outside the draw frame; MB 7's differences at a level change are the same bytes, left
  in level 1's buffers after the level's map moved them. Not traced further (the double run leaves them as the 4:3 run). Pictures:
  the single run's and the double run's the same, 0 pixels (16:9: the reference run's 3000 / 3500 / 4000, the tour's 5000 / 9000 /
  13,000 / 17,000; 32:9 the tour's four; the field of view x1.50 the reference run's three).

  **Not the default: it is not faster where it matters.** Seconds, unpaced, headless, one run at a time, the machine shared (load about
  4..5; an earlier batch at load 11..32 is not counted): the reference run to 4000 at 4:3 21.2, the single run (16:9) 35.8, the double
  run 43.2 (the widened view's cost 14.6 s against 22.0); the tour to 20,000 at 4:3 192, the single run 337, the double run 316. The
  steps' second runs are most of a second frame's work (the moby pass's own run above all), and the per-step bookkeeping (the
  registers', VU0's and the hardware's states saved and compared, the journals' pages, the own world's bytes) costs more than the
  double run's two whole journals on the tour's heavier frames. With the bytes of the packet buffers above left over, the double
  run stays the default; the single run stays selectable for testing and as the base for a cheaper one (its moby pass's own run is
  where the time is: a moby pass whose own run only redoes what the own view decides differently would be the next step).
- **HUD** (M8, `src/render/hud_wide.h`; rac2's "HUD in a wide picture" and rac1's `render_view_hud_note`, adapted): in a widened view
  the 2D stays on the 4:3 frame in the middle; with the row wider than 4:3 the HUD's panels anchored to a corner are moved to the
  corners of the HUD's box (its width the row's aspect, never wider than the view; Fit Screen the view's): the ammo panel (the weapon's
  icon, its ammo, its level and the bar below) to the left, the bolts (the counter, the bolts just picked up) to the right; the health
  in the middle, the quick select ring, the subtitles, the help messages and menus stay in the central 4:3 area. RAC3's HUD is not rac1's 13 slots (they
  are there, 0x2e6110, and unused on level 1's routes) nor the GUI object's HUD widgets (`BackAmmo` .. at `*(0x1d67c8)` + 0x21548,
  not drawn): its panels are GUI screens (the screen records 0x221480 bolts, 0x221d18 ammo, 0x221804 health on level 1) drawn by
  the GUI screens' list 0x4752b8 through their draw 0x519d48, called by address. Found with `RAC3_HUD_LOG=1` (testing): each call
  of the draw frame's HUD block and each call by address inside it, with the bytes it appended to the frame's packet, and the GS
  replica's box of those bytes' primitives. A screen's side comes from its elements' places (+0x10 / +0x14, fractions of the 4:3
  frame; not its 3D models, placed by their models): all in the top band (y < 0.3) and the left part (x < 0.4) the left corner's,
  the right part (x > 0.6) the right's. The bytes each screen's draw appends to the frame's packet (the cursor 0x1e10e8 before and
  after) are noted in the widened draw frame's run (the picture's), and when the packet is sent the VIF1 stream's pieces whose tag is
  in them are handed to the GS replica with their side (`Gs::set_stream_hud`, `Primitive::hud`); the drawing moves those primitives
  by the frame's half width times the HUD's widening less one before narrowing them (`Viewport::hud_widen`), in whole window pixels,
  in the frame-sized target or on the screen. In any widened view the draw frame's 3D section and its HUD block are noted the same
  way, so that the frame-sized target's 2D is the HUD block's alone (rendering.md "The sky gap"). Nothing of the game's state is
  written: the reference run's RAM the same at every frame (below). Not offered on other levels yet (level 1's addresses); the bottom
  corners hold nothing on level 1's routes.
- **Level of Detail** (M8, `src/render/view_lod.h`): rac1's slider runs the world passes and the moby pass a second time (shadow runs
  on a journal of EE memory, their chain to a host region) with the distances they read scaled. RAC3's widened view already runs each
  draw frame twice, the picture's run on a journal: the distances are scaled in memory at that run's start (and put back with the rest
  after it), so the frame shown is drawn with the nearer models further away and the game's own run decides as the original. Low,
  Medium, High, Maximum scale them x2, x4, x8, x16 (the bands keep their order); with a level other than Original the double run is
  made at 4:3 too (its cost, the draw frame's EE work twice). Scaled (level 1's addresses, RC1's in rac1's `mrp_lod.cpp`, the same
  passes): tfrag's LOD bands' distances 0x1e0f20.. (the bands and the morph's terms made again by 0x4ad818), the ties' classes'
  (0x23c580, *(0x1e0f50)) three LOD distances +0x10..+0x18, the shrubs' far variants' switch (instance byte +0x17; at Maximum the
  far variants off), the mobys' far model's distance +0x62. **The draw distances are not scaled** (the ties' instance byte +0x1c
  and the pass's maximum 0x1e0f94, the shrubs' instance +0x10 and 0x1e0e58, the mobys' +0x32 and 0x1e00d0; `RAC3_LOD_DRAW=<x>`,
  testing, scales them too): the frame's packet has room for about the game's own count of instances and mobys (1.5 MB a buffer,
  0x51e000 / 0x69e000, the moby pass's limit 64 KB before the skinning's ring); with them x8 / x16 the world passes filled it and the
  moby pass, which comes after them, dropped the mobys at its list's end, the hero among them (rac1 gave its shadow runs a host region
  for their chain; here the picture's run writes the game's buffer). `RAC3_LOD_PARTS=<bits>` (testing: 1 tfrag, 2 tie, 4 shrub, 8
  mobys) the parts scaled.
- Headless runs keep every setting at its default: the preferences file is neither read nor written (`RAC3_GRAPHICS="key value,.."`,
  a testing variable, sets rows for a test run; `RAC3_DEVMENU_DO=<frame>:gfx:<key>=<value>` from the debug menu's actions).

**Where they are kept**: `~/.config/rac3-native/graphics_options.txt` (`$XDG_CONFIG_HOME` when set; `%APPDATA%\rac3-native\` on
Windows; `RAC3_GRAPHICS_FILE` another file), rac1's keys (`display`, `window`, `render_scale`, `aspect`, `fit`, `lod`, `fov`,
`vsync`, `fps_cap`, `texture_detail`, `hud`, the lighting's, `ao_intensity`, `monitor`), written when a row changes. `RAC3_WINDOW`, `RAC3_FULLSCREEN` and `RAC3_VSYNC` (the
player's variables before M7) still apply over the file. rac1 also keeps the picture rows in each save's `save<N>.pc`: not yet.

### Anti-Aliasing

FXAA over the 3D (`src/render/mrp_fxaa.{h,cpp}`), the last row of the Display page; `fxaa 1` in `graphics_options.txt`. It works with
Graphics Original and Enhanced and is in no preset.

- **Where**: after the frame's last moby place, the lighting's post pass and the ambient particles, before the game's effects and the
  2D. The 3D's target is copied and drawn back over itself through the engine's filter (`rac/look/glsl.h` `kFxaaBody`,
  rac2-native-game's), on the target's own pixels: with Render Resolution Original those are the GS's 512 x 448, so the edges get
  softer rather than finer; at x1.00 and over it smooths the window's.
- **What it leaves alone**: the target's alpha (the GS's blending reads it), and the rows outside the 3D's scissor box, neither drawn
  nor sampled. A frame the batch MRP does not draw, and one without mobys, has no FXAA.
- **Off**: nothing copied, nothing drawn, no program made. The profiler's stage: `GPU: FXAA`.
- For a test run: `RAC3_GRAPHICS="fxaa 1"`.

**Checked without the game**: the pass on a picture of ours in OpenGL and Vulkan (Mesa's software drivers): the slanted edge smoothed,
flat areas, alpha and everything outside the box unchanged, the two renderers' pictures the same to the byte. **Not verified**:
everything with the game. To look at: Off the same picture as before; FXAA at Render Resolution Original and x1.00, OpenGL, Vulkan and
DirectX 12, Graphics Original and Enhanced; the HUD and the menus sharp; the pause menu's picture; the cost on an integrated GPU.

### Game Speed

An accessibility option, as rac1's and rac2's: the game in play at x1.00 (the default), down to x0.50 for who wants more time, or up
to x1.20 for who wants a faster game. Last on the Display page, title and pause; kept as `game_speed <percent>` in
`graphics_options.txt` (written only when it is not 100), in no save. A value between two steps becomes the nearest.

- **How**: the host gives the game fewer of its frames a second (`Pacer`, src/host/main.cpp): 30 instead of 60 at x0.50, each on the
  clock's own step. The world, the hero and the timers slow together; nothing of the game's code or memory changes, and at the same
  input each game frame is the one it would have been. The EE's timer 1, by which the main loop decides to catch up, is an ideal
  PS2's (the engine's `rac/ps2/ee_timer.h`), so the game does not try to make up the time.
- **Over x1.00** (rac1's x1.10 and x1.20): with a Frame Rate Cap over 60 and a display that shows them (or V-Sync off) the clock gives
  66 or 72 pictures a second, a game frame each. Otherwise the pictures stay as they are and one of them holds one more game frame now
  and then (`Pacer::frames`; every fifth at x1.20), a small unevenness in the movement.
- **In play only** (`game_speed_now`, src/host/game_speed.h): a level in memory, its game mode 0
  ([main_loop.md](reversing/main_loop.md), 3.1) and its main loop going round. The pause menu and the map (3), the movies (1), the
  cutscenes (2), the ring while it holds the game (4), the travels (6), the other modes, the title, and the loads and fades that wait
  in a loop of their own run at full speed. Never in online play.
- **The sound**: the device plays 60 vsyncs of sound a second and the slowed game gives fewer; the mirror ([audio.md](audio.md)) plays
  alone between them, up to the queue's target. The music and the voices keep their pitch and tempo, and each effect starts at the
  game's moment. Over x1.00 the game gives more than 60: some are not queued for the mirror (the engine's `snd989_mirror_set_speed`),
  and what the game sent in one goes with the next one's. A voice line in play then lasts longer than the game's own count of it: the
  next may cut it or start over it.
- **V-Sync and Frame Rate Cap** keep their meaning: while the clock paces the game's speed they still limit the pictures, then the swap interval does again.
- `RAC3_SPEED_LOG=1` prints each change (`[speed] frame N: 50 %`).

**Checked without the game**: the gate (`tests/game_speed/run.sh`) and the host's code compiled. **Not verified**: everything with
the game. To look at: x0.50 in play, then the pause menu, the map, a vendor, a cutscene, a movie and a travel at full speed; the
music's pitch, and no clicks; V-Sync on and off; `RAC3_RAMHASH` with `RAC3_GRAPHICS="game_speed 50"` equal to the run without it.
At x1.10 and x1.20: the same list, with the caps 60 and 120, and the voice lines.

### Graphics: Original / Enhanced and the presets (M18)

rac1's switch (its settings.md "Graphics"), over the rows RAC3 has from Lighting on (the lighting, the occlusion, the rays, the ambient
particles); the Display rows above it apply in both.

- **Graphics: Original** (the default) is the PS2's picture: the rows under it are ignored, not reset, and hidden on the page (their
  rows shown empty: the game's list widget keeps the length it was made with at the page's start; stepping one does nothing).
  **Enhanced** shows them and they apply. The one gate is `enhance::graphics_enhancements()` (`src/enhance/graphics.h`; rac1's
  `graphics_enhanced()`): the renderer reads the rows only through it (`mrp_lighting.cpp` `lighting_settings`, `mrp_particles.cpp`).
- **Preset** sets every row under it at once (rac1's table, the rows RAC3 has; rac1's Surface Detail, Grass and Water Reflections are
  not ported). Not kept: it shows what the rows match, Custom when none; stepping it from Custom goes to Low (right) or High (left).

  | Row | Low | Medium | High |
  |---|---|---|---|
  | Lighting | Low (1024) | Medium (2048) | High (4096) |
  | Shadow Strength | 70 | 70 | 70 |
  | Shadow Distance | Medium | High | Maximum |
  | Dynamic Shadows | Off | Off | On |
  | Secondary Lights | Game's | All | All |
  | Ambient Occlusion | Off | GTAO 1/2 | MXAO |
  | AO Intensity | 75 | 75 | 75 |
  | Sun Rays | Off | Low | Low |
  | Ambient Particles | Low | High | High |

- **The rows' defaults** are the preset High (what Enhanced first shows); they do not matter while Graphics is Original.
- **What the presets cost** (M34, [performance.md](performance.md) "M34"): measured on the 890M at 1920 x 1080 on five levels; the
  presets and their values are unchanged (rac1's, row for row). M34's exact changes lower every preset's GPU time (the shadow maps and
  the world's vertex work) without changing any picture; options that would change Enhanced's picture (rac1's strict second pass, the
  far cascades' mobys every other frame, its static shadow cache) are documented there, not offered.
- **Lighting: Original** (rac1's): the game's own light with the effects on top - the sun off everywhere (as M13's interiors), so no
  sun's shadows, no point lights' shadows, no rays; Secondary Lights, the occlusion and the particles still act. Shadow Strength,
  Shadow Distance, Dynamic Shadows and Sun Rays show "No Sun" and cannot be stepped (rac1 greys them), their values kept. The presets
  never choose it.
- **The preferences** (rac1's "Before the switch"): the new keys `graphics` (0 Original, 1 Enhanced) and `lighting_quality` (0 Low ..
  2 High, 3 Original); the old `lighting` is still written (0 when Graphics or Lighting is Original, else the row + 1) and read only
  from a file without `graphics`: 0 Graphics Original with the Lighting row at its default, 1..3 Enhanced at Low..High, every other row
  kept. A file without `graphics` (RAC3's before M18) also has its Ambient Occlusion 2 (SSAO 1/2 then) read as 6 (rac1's SSAO 1/2), and
  is written again in the new form at the first frame. `RAC3_GRAPHICS` (testing) takes the old `lighting` key at once: `lighting 3`
  is Enhanced at High with the other rows at their defaults (the preset High), no longer Lighting High alone. Checked with a scratch
  test of `graphics.cpp` (a file of M17's with `lighting 0`, one with `lighting 2`, one of the new form with Lighting Original, an
  empty one).
- The debug menu's Rendering tab has Graphics, Preset, Lighting and Ambient Occlusion beside the Display rows.

**Proofs** (2026-11-09, `scratch/m18/`, RAM hashed every frame, against main's binary 62cecff run the same way):

| Run | Settings | EE RAM | Pictures |
|---|---|---|---|
| reference run to 4000 | defaults (Graphics Original) | the same at every frame (also the final build, with the sound variables) | 1649, 3000, 3500, 4000: 0 pixels differ |
| tour to 20,000 | defaults | the same at every frame | 5000, 9000, 13,000, 17,000: 0 pixels differ |
| reference run to 4000 | Enhanced, the preset Low's rows | the same at every frame | 3000 / 3500 / 4000: 18 % of the pixels differ (the sun's shadows, the particles), mean luma 70.6 -> 69.1 |
| reference run to 4000 | Enhanced, Medium (GTAO 1/2, rays Low) | the same at every frame | 49 % differ, 70.6 -> 67.4 |
| reference run to 4000 | Enhanced (the rows' defaults: High, MXAO) | the same at every frame | 50 % differ, 70.6 -> 67.5 |
| reference run to 4000 | Enhanced, Lighting Original (the rest High) | the same at every frame | 45 % differ, 70.6 -> 69.2 (no sun: the log's 1460 frames "inside an interior", no cascades; the occlusion, the secondary lights and the particles drawn) |
| tour to 20,000 | Enhanced (High) | the same at every frame (the 3D picture read backs gave nothing different here) | 5000 / 9000 / 13,000 differ (61 %, 55 %, 6 %), 17,000 the same (no lit 3D) |
| reference run to 4100, the pause menu's Graphics page | the page stepped: Graphics to Enhanced, Preset High -> Low, Lighting to Original | (paused: the game's own menu run) | `scratch/m18/page_grid.png`: Graphics Original / Enhanced, Preset Low, Custom with Lighting Original, Shadow Strength and Distance "No Sun" |

Pictures: `scratch/m18/presets_3000.png` (main | Low | Medium | High | Lighting Original), `high_tour.png`, `ao_modes_grid.png`,
`ao_ratio.png`, `page_grid.png`.

## HD menus and grouped Options (M3, revision C)

In a window, or with `RAC3_GUI_PAGES=1` in headless tests, the title and pause menus share five sections.
They are **Controls, Display, Graphics, Audio and Language, Gameplay**. Pause adds Save and Load at the beginning
and Quit Game at the end. `RAC3_GUI_PAGES=0` keeps the original game tables. The M7, M10, M17 and M20
notes below describe earlier revisions.

- Controls opens Controller, Style, Camera, Buttons, Mouse and Feedback. Controller chooses the gamepad that plays (input.md:
  Auto, one pad, Cross and a press). Buttons starts with the device whose assignments it edits, gamepad or keyboard and mouse,
  and ends with that device's reset. Mouse includes vertical inversion.
- On Style, L1 / R1 from any row changes the active mode. Third Person, Lock-Strafe and
  First Person use the saved mode at 0x1439f4, put in force with 0x510530 as the game's Camera page does when it closes (0x49cb48).
  Modern uses mode zero with the control profile's Modern flag. The page reads both on entry. The engine's `shown` filters aim
  options, including the shoulder offsets and DualSense triggers. Clank keeps the game's mode restriction.
- Camera contains the axes and rotation speed for the current mode. It is available in a level. The grouped
  page updates the saved settings and their live copies together. Feedback exposes one vibration strength
  control including Off, keeping the native motor gate in sync when the player changes the value.
- Display starts with HD Menus, then the 13 screen and view settings. Graphics shows the switch first
  and reveals the picture settings when Enhanced is active.
- Audio and Language combines music volume, effects volume, Mono/Stereo, mix, channels, text, voice and
  subtitles. Corrected Texts is available at the title with PAL data. Text changes in a level are kept
  in console.txt and take effect on return to the title. Gameplay includes focus, movies, fades,
  Quick Select pause, help text and spoken help, then a row for each of the [Bug fixes](bug-fixes.md).
- Cross opens a section, toggles a switch, listens for a controller or assigns a button. Defaults asks for a second
  Cross. Triangle cancels the confirmation. Left and Right adjust values, including sliders, and do nothing on
  links and actions. Triangle restores the parent row, including when leaving Camera. Start closes pause.
  The game handles stick and D-pad repeat and the sounds.

**Display → HD Menus** switches immediately between the extended lists (default) and the classic revision B
layout at the title and in pause. The classic version keeps the native list, scrolling help and artwork fix from #11.
Both versions use the same controls and settings. The game writes `hd_menus 0` to `graphics_options.txt` only
when Classic is selected. This choice is independent of Graphics Original / Enhanced and gameplay resolution.

The title grows the compact game plate uniformly by 22 percent, with six rows between its crossbars.
On standalone card questions without the usual header, three matching bevels replace the narrow message box.
The extended list uses RAC3's three metal plates. The upper plate carries the path, title and position.
The middle plate shows up to twelve settings. Buttons pins the device and reset around ten assignments.
Style offers two tabs at the title and four in a Ratchet level. Help has its own two lines below the list.
The three pockets at the bottom carry the available commands. R1 on the title Options root opens Adjust Screen.
Exit to Desktop follows the title links and the eight Pause > Options links. Its confirmation starts on No.
Quit Game returns to the title.

The model is in `enhance/pause_menu.h` and `host/host_pad.cpp`. The two native widgets still drive input, including
the disabled spacer cells that keep the same repeat and scrolling behaviour as revision B. HD reads the model directly,
so its strings are independent of the native cells’ limits. The original picture stays hidden every frame. Temporary ids 0x7e20..0x7e24 and strings
from 0xf0200 are for pause. Title strings begin at 0xf0800. Camera follows the same selection and return path as the other children of Controls.
The grouped pages no longer install the two Camera redirect hooks at 0x49c590 and 0x49cc58.

The menu maps the game's 512 × 416 GUI to a centred 640 × 480 display area. The scale follows the
window height. Wider windows show more of the game at the sides. HUD width still controls the gameplay
counters. Pointer targets and menu drawing share the same transform.

Options publishes a single-frame `MenuFrame`. For the other pages, `game/ovl/menu_native.h` reads the
active player's GUI dictionary at display handoff. Title and pause keep the game's cursor and labels.
Save and Load keep the four slots on the active card, including the live thumbnails. The game owns card
I/O, navigation, previews and sound. The first extended frame reads the resident font table (0x143e40),
indexed font and pad sheets (0x144440) and small glyph rectangles (0x14a240) on the game thread.

Both display paths in `host/gs_display.cpp` present the scene and submit a separate GS list for the menu.
The menu never draws back into the saved scene. `host/menu_list.h` reuses the 0x4c bevels, 128 × 128
metal inlays and 32 × 32 corner stamps, darkening the centre for contrast. The shared eight bars at
0x1d8dac..0x1d8dc4 keep their original geometry. A modal replaces its parent for the frame. The text
and actions come from the game's small-font commands. Pause, inventory, missions, help, Quick Select,
special pages and preview screens keep their own GUI geometry, including the scrolling clips and artwork.
No new hooks, shared engine changes, graphics API calls or asset files are required.

The per-save modes and Camera need a loaded game. Text language changes immediately at the title.

### Input regression checks

Use a fresh profile in a window. Repeat with mapped keys (arrows, Space for Cross, E for Triangle,
Q and Left Shift for L1 and R1, Enter for Start). Check each prompt against the selected row.

1. At the title, open Options. Check all five links and R1 Adjust Screen. Back out and enter Options again.
   In pause select Controls. Wait for the old artwork delay. No illustration should appear.
2. On Controls, Style and Buttons links press Left, Right and Right with Cross. The selection must stay on the
   link. Cross alone opens it. Triangle goes back to that link.
3. On Style switch tabs from a page with no aim rows, then from a lower row. Check that Modern reveals aim
   settings and the selected tab stays framed. Cross on a choice or slider leaves it alone. Left and Right
   adjust the value. Cross toggles a switch. Check two modes at the title and four in a Ratchet level.
4. In pause open Camera, change an axis and the speed, then press Triangle. Controls must
   reopen on Camera. Start on Camera should resume without reopening Controls on the next visit.
5. Scroll Buttons to Defaults and back. Try single D-pad taps and a held stick across the scroll boundary.
   The cursor must skip all blank cells. Switch devices with Left and Right. On a binding Cross starts assignment.
   Left and Right on Defaults do nothing. Cross then Triangle cancels. In a disposable profile only, press Cross
   twice and verify that just the chosen device resets.
6. On Display toggle HD Menus off and back on from the title and from pause. Keep the same selection.
   Reopen with the option off, including after a restart. Check the original picture stays hidden.
   Go to the last row, then back. On Graphics switch from Original to Enhanced and back.
   Down must not reach hidden settings. Start resumes play. At the title check that no Resume help is offered.
7. At 640 × 480 check that the window fits without letterboxing. On an ultrawide output try every HUD
   width and Fit Screen. Verify the plates and click targets stay centred at 4:3. Repeat with gameplay letterboxed.
8. Open Missions, Weapons, Gadgets, Quick Select, Items, Help and Special. Check the selection and previews.
   Cycle pages with L2 / R2, switch quick-select rings with Square and leave each page.
9. Change the two volumes and sound mode at the title and in pause. Check subtitles beside text and
   voice. Change the two help settings and Quick Select pause under Gameplay. In Feedback start with
   a save with vibration disabled. Raise the strength once and check that the native motor gate opens.
10. Use an isolated test memory card. Cancel creation, then create a save, change slot, save and decline an
   overwrite. Load the occupied slot. Cancel Quit, then confirm and return to the title. Check for any
   parent menu behind each confirmation. Repeat R1 Adjust Screen from the title.
11. Compare all 4,000 lines of a fixed headless pad run without opening Options, using `RAC3_RAMHASH=1` and
   separate `RAC3_RAMHASH_FILE` paths for the base, `RAC3_GUI_PAGES=0` and `RAC3_GUI_PAGES=1`.

12. On an eligible upgraded weapon, check the original lock-on combination in the original controls.
    Repeat with Modern. While aiming L2 is consumed by the port and R2 fires if Trigger Fire is enabled.
    Changing the control style must never grant a weapon upgrade.

### Automated settings checks

Use a fresh profile and an isolated memory card for each run. Set `RAC3_GUI_PAGES=1`, `RAC3_HEADLESS=1`,
`RAC3_CLOCK=1762400000` and `RAC3_PAD_SCRIPT` to the contents of the indicated file in `tools/checks`.
Save the dumps in separate working directories with access to the game assets.

| Script | Language | Frames | RAC3_RAMDUMPS |
| --- | --- | --- | --- |
| [menu_pause.txt](../tools/checks/menu_pause.txt) | it | 7550 | `3260,3840,4410,6010,6580,7390:ram` |
| [menu_title.txt](../tools/checks/menu_title.txt) | de | 5010 | `2180,2470,3030:ram` |

Run `python3 tools/checks/menu_settings.py PAUSE_DIR TITLE_DIR` to verify the changes to the game settings,
including the camera's live copy. The script assumes the NTSC-U game's initial settings and an empty card.

### Extended menu captures

Use the same headless setup, an empty profile per run and `RAC3_GRAPHICS="aspect 2,hud 0,hd_menus 1"`.
Set `RAC3_SHOTS` to the frames to inspect. Use a disposable save directory for the card test.

| Path | Pad script | Last frame | What to inspect |
| --- | --- | --- | --- |
| Title | [Title tour](../tools/checks/menu_extended_title.txt) | 5140 | 1520 six entries, 1820 Options, 2190 Style, 2700 Buttons, 3140 Display, 3570 Graphics, 4030 Audio, 4350 Gameplay, 4600 Adjust Screen, 4840 title |
| Pause | [Inventory tour](../tools/checks/menu_inventory.txt) | 4422 | 3292 Weapons, 3492 Gadgets, 3602 Quick Select, 3712 Items, 3822 Options, 3932 Help, 4042 Special |
| Save and Load | [Slot tour](../tools/checks/menu_slots.txt) | 5360 | 3410 creation, 3730 empty slots, 4060 saved game, 4140 overwrite, 4230 cancellation, 4600 Load, 4810 loading |

Scripted game input feeds the native buttons directly. On a windowed run also check the host's Exit to Desktop
selection and the keyboard and pointer shortcuts of each confirmation. In particular, click Confirm with No
selected and check that the original dialog receives its cancel button.

## Original menus and implementation history

The following M7–M20 notes describe the original widgets, earlier navigation and the underlying settings providers.
For current paths at the title and in pause, see [HD menus and grouped Options](#hd-menus-and-grouped-options-m3-revision-c).
Both presentations use that structure.

rac1 and rac2 add their pages to the game's Options built from the game's own widgets (rac1: copies of the Camera page and its
settings widget; rac2: the Options display list, its icon table and count). RAC3's menu is another system, not rac1's: the
cross-game map pairs almost none of rac1's menu code with RAC3's (`assets/generated/xmatch/functions.txt`: `menu_update`,
`menu_draw`, `title_menu_*` unpaired), its pages are GUI pages of the GUI object `*(0x1d67c8)` (main_loop.md). What was found
(level 1's code, a RAM dump of the reference run at frame 3500; the texts in the English bank at 0x1c48000, its id table at
0x1c35000.., 16 bytes an entry: the string's address, its id):

| | RAC3 | |
|---|---|---|
| The Audio / Visual page's rows (Pause > Options > Audio / Visual) | a table of 8 entries of 0xc bytes at **0x2eb078** (level data): the row's text id, its action function, its number | Sound 0x146 (0x48d9e8), Subtitles 0x148 (0x48da30), Music Volume 0x234 (0x48da70), Effects Volume 0x233 (0x48dae8), **16:9 (WIDESCREEN) 0x508 (0x48dbe0)**, **PROGRESSIVE SCAN 0x509 (0x48dc28)**, Text 0x18e (0x48db60), Voice 0x18d (0x48dba0) |
| Their count | **0x1d8d90**, set to 8 by the page's start 0x48ce58 (called by 0x48c378, a GUI callback: registered, reached by address) before it makes the rows' widgets (0x494dd0 / 0x4950a8 / 0x495f40) | |
| The rows' values each frame | 0x48d1a8: per entry, by its text id, the value's text (0x175 / 0x176 On / Off) from the settings | 16:9: byte **0x1439fd** (0x143950 + 0xad); Progressive Scan: word **0x1d5520** (the 480p mode); Voice 0x143954, Text 0x143955 (On / Off) ... |
| The 16:9 action | 0x48dbe0 toggles 0x1439fd and runs the projection set-up 0x3ffac8 | |

**16:9 and Progressive Scan removed (done).** The page's start 0x48ce58 is a hook point (`tools/codegen/gen/hooks.txt`) with a hand
port (`src/game/ovl/options_page.{h,cpp}`, `options_page_start`, installed with the other hand ports): with the rows trimmed it
moves the table's Text and Voice rows (entries 6, 7) up over 16:9 and Progressive Scan (4, 5) and writes the count 6 instead of 8,
before the page's list widget is made; the rest of the page (its values 0x48d1a8, the cursor, the rows' actions by the table) follows
the count and the table. The page shows Sound, Subtitles, Music Volume, Effects Volume, Helpdesk Text, Helpdesk Voice, two empty
bars below (the frame keeps its 8 bars, as rac2's page keeps an empty one: see below); the cursor stops at Helpdesk Voice, whose toggle is
0x143954's. The bytes 0x1439fd and 0x1d5520 stay as the game has them (a save may hold 16:9 on: the widened view undoes its crop).
On with the enhancements (a window); off in headless runs, where the port does the original's work: checked against 0x48ce58
(`RAC3_PORT_CHECK=options_page_start`, the page opened twice: 2 calls, 0 differ, 4,037 bytes). Testing: `RAC3_OPTIONS_TRIM=1 / 0`.
The level's table is level data: other levels' pages need their own addresses (only level 1's code is generated).

**The two empty bars (not changed, 2026-11-04).** The frame and its bars are the menu's, not the page's: the page's callback
0x48c378 draws the frame from the menu's geometry 0x1d8dac..0x1d8dc4 (the rows' left 0.445, row height 0.0532, top 0.115,
bottom 0.885, the picture's 0.53, ...), the same for every Options page, and the page's start 0x48ce58 only gives the rows' list
(0x494ee0) its rows, their count and their place. The list's own words do not change the frame: tried on the page
(`RAC3_OPTIONS_DESC`, testing: the description's words written before 0x494ee0 reads them), the visible rows (+0x10) 8 with 6
rows, the list's height (+0x38) x0.75 and the visible rows 4 each showed the same frame and bars (scratch, not versioned). So a
6-row page in the game draws the 8-row frame with the space below its rows empty; making the frame fit would mean drawing the
menu's frame otherwise (its geometry is shared by the pages and their callbacks), not reachable from the page's start: left as
it is.

**The Graphics page (done, 2026-11-04).** Pause > Options lists Save, Load, Controls / Camera, Audio / Visual, **Graphics**, **Controls**, Quit
Game (5 rows shown, the list scrolling); Graphics opens the Audio / Visual page's own screen (its frame, title, picture, rows' list,
cursor, Toggle / Back) with our rows: Display, Window Size, V-Sync, Frame Rate Cap, Render Resolution, Aspect Ratio, Fit to Screen,
HUD, Field of View, Level of Detail, Texture Detail, and since M12 Lighting, Shadow Strength, Shadow Distance, Dynamic Shadows,
Secondary Lights, Ambient Occlusion, Sun Rays, since M14 Ambient Particles and since M17 AO Intensity after Ambient Occlusion (20 rows; 18 until M14 as the Controls page's; a headless pad script, `scratch/m12/page_pads.sh`,
scrolled to Lighting, stepped it to High, scrolled to Sun Rays and closed the menu: the game drawn lit at once) (8 shown, the list scrolling; HUD and Level of Detail since M8, 2026-11-04: a
headless pad script at 4:3 stepped HUD to 32:9 and Level of Detail to Low and scrolled to Texture Detail). Left / Right step a row to its ends, Cross steps it round; the game's toggle sound; each step is `graphics_set` (the
window, the widened view, the 3D's resolution change at once, as from the debug menu; written to the preferences with a window,
not in a headless run). Triangle goes back to Options with Graphics selected, Start / Select close the menu, as on the game's pages.
The picture above the rows is the Audio / Visual page's 16:9 one; the title GRAPHICS.

Built from the game's code (`src/game/ovl/gui_pages.{h,cpp}`, the rows `src/enhance/graphics_page.cpp`), at seven new hook
points (`tools/codegen/gen/hooks.txt`):

| Hook | The game's function | Ours |
|---|---|---|
| 0x4181a0 | the text lookup by id (a linear search of the level's bank `*(0x1dfd40)`, 0x418130) | our ids (0x7e00 ..) answered with strings in a block of EE RAM nothing uses (0xf0000 .., the PS2 kernel's megabyte, all zero in the game's runs; rac2's rc_menu used the same); the Audio / Visual title 0xcbd is our page's while ours is shown |
| 0x48e948 | the Options list made from its table 0x2eb338 (5 entries of 0x10 bytes: text id, enabled byte, action, picture; then a 0 entry, then the page's element table 0x2eb398 that its start 0x48de38 reads) | for the call, our entries put in the table's place (each the Audio / Visual entry's action 0x48ef90 and picture 4, our text id), Quit Game after them, then the bytes there put back (the game's own four entries left as the call leaves them: the Load entry's enabled byte is the game's); the list's rows shown set to 5 (the call shows up to 6, the sixth under the frame's edge) |
| 0x48e830, 0x48e670 | the Options page's picture of the selected row, its input (Cross: the selected entry's action) | the same table swap; Cross on Graphics marks our page as the one the Audio / Visual screen shows, on Audio / Visual the game's own (also at each Options list made) |
| 0x48d1a8 | the Audio / Visual rows' texts and values (by the row's text id, from the settings) and the selected row's picture | while ours is shown: our rows' "NAME:" and value written into the list's cells (0x44 bytes each, at `*(0x236868 + 0xb0)`), the picture as the original does it (0x5131a0 / 0x512d70 on 0x1e0003, 30 frames after the cursor stops) |
| 0x48d0c8 | the Audio / Visual input: Left / Right / Cross the row's action from the table 0x2eb078, Triangle back, Start / Select close | while ours is shown: Left / Right / Cross step our row and play the toggle sound (0x4a7368(4)); the rest the game's |
| 0x48d720 | the music / effects volume sliders placed (the bars 0x1e0007 .. 0x1e000c, at fixed rows 2 and 3) | while ours is shown: hidden (0x512d70(id, 0)) |

The Audio / Visual page's start 0x48ce58 (hand-ported, above) gives the list our rows' count (9; 8 shown). What else was read:
the pages are GUI screens of 0x20 bytes made by 0x511fe0(screen, start, leave, update, enter, draw) (Audio / Visual:
0x48c378, 0x48caf8, 0x48c7d8, 0x48cb38, 0x48cb58; four of each, one per player, 0x48d818 / 0x48dcd8 choose by 0x513698); a page's
update reads the presses at `*(0x1d52fc) + 0x1c4` (0x40 Cross, 0x10 Triangle, 0x2000 / 0x8000 Right / Left, 0x900 Start / Select),
runs the list's input 0x495868 and takes its selection (`+4 + +8`, 0x494e58); 0x513758 shows a screen, 0x5120b8 leaves one.

Proofs: the reference run to 4000 with `RAC3_RAMHASH` (headless, the pages present): every frame's hash the same as before the
pages (a5a9f1d) and as with `RAC3_GUI_PAGES=0` (3,982 frames compared; the dumps at 3000 / 4000 the same but the IOP clock's bytes):
a run that does not open Pause > Options is unchanged. The Audio / Visual page's start checked against the original with the pages
on (`RAC3_PORT_CHECK=options_page_start`; Audio / Visual opened, then Graphics, then Audio / Visual again): the game's two calls 0
differ, the Graphics one differs by design (the count 9). Pad scripts (headless) with screenshots: the Options list with Graphics,
scrolled to Quit Game and back; the Graphics page, scrolled to Texture Detail and stepped to Full; Aspect Ratio stepped to 16:9 on
the page (the view widened at once, the menu on the 4:3 frame), back to Options, the menu closed with the view widened; Audio /
Visual afterwards with its own rows and sliders. Headless runs keep every row at its default (the preferences neither read nor
written); stepping a row there changes the run's settings only.

**The Controls page (done, 2026-11-04).** Pause > Options > Controls (after Graphics), the same screen: Device (Gamepad, Keyboard /
Mouse: which device's bindings the rows show), the 15 remapping rows of `controls.txt` (Cross ... Right Stick, rac1's: the pad's
buttons drawn with the game font's glyphs, the keys by name), Invert Look (Y), the device's Defaults (Cross). Cross on a binding row
starts rac1's rebinding (`host_input.h` `Remapper`: the value reads "Press a button / key", the game's pad is held idle until the new
input is pressed and everything let go; a swap with the control that had it), fed by the host's frame (`host_pad_frame`), which
writes `controls.txt` when a row changed. The rows live with the bindings in `src/host/host_pad.cpp` (`controls_page`, one mutex
between the game's thread and the host's). Headless: no devices, the rows show the defaults and rebinding is not offered; the
headless screenshots show the page, both devices' rows and Invert Look stepped. **Not verified**: the rebinding itself (it needs
a window and a device; every run here is headless). **M21** adds Next Weapon and Previous Weapon (17 remapping rows), Mouse Look
(Off by default), Mouse Sensitivity (0.25 to 4) and Vibration Strength (Off, 25 % .. 100 %, of the game's own motors): the mouse,
the wheel, the weapon actions and the rumble in [input.md](input.md). **M22** adds Mouse Mode (Stick, the default; Direct: rac1's,
the follow camera turned by the mouse's movement through a hook point at cam0_turn, [input.md](input.md#mouse-direct-m22)).

**The Advanced page (M17, below).** Pause > Options > Advanced (after Controls), the same screen: the global rows (Pause on
Focus Loss, Intro Movies). rac1's gameplay rows (Quick Select pause, aiming, movement, Buy All Ammo, skip cutscenes) are either
RAC3's own options already or not ported ([port-inventory.md](port-inventory.md)).

**Other levels (M10).** The pages and every hook above are written against level 1's addresses and read them through the level
map (`src/game/level_map.h`: `LV(0x2eb338)` is the Options table of the level in memory); on a level whose code is generated
(tools/codegen/level_unit.py `LEVELS`) the same hooks run on that level's copies of the functions.

### The main menu's Options (M10)

The front end's Options screen is the boot module's own code (`src/game/front/fe_pages.h`): a list of the table 0x37f8b0, five
entries of 0x10 bytes {text id, 1, the handler Cross calls, its help}: 16:9 (0x508, the byte 0x1439fd), Progressive Scan (0x509),
0x148 (the byte 0x143956), 0x146 (the word 0x143958) and the language (0x14f, `language_cycle_ntsc` 0x3b64d8). Its screen is
0x3b5640; its frame 0x3b5978 runs the list widget's own input (Up / Down), the selected row's help (0x3b5ee0), the input
(0x3b5dc8: Cross the row's handler, Triangle back to the main menu) and the texts (0x3b6220: the names, the values ON / OFF and the
language's name written into the widget's two columns, `0x3ba110(list, column, row)` a cell's text). The table has the screen's
element records right after it: it cannot grow. So our pages take the places of 16:9 and Progressive Scan, which the port does
not offer (the widened view and the window's own modes stand for them, as the pause menu's Audio / Visual page):
**Graphics, Controls, 0x148, 0x146, Language**.

- Hook points (`tools/codegen/gen/hooks.txt`, tagged `main`: the boot module's own code): 0x3b5f78 (the list made), 0x3b6220,
  0x3b5ee0, 0x3b5dc8. The text lookup's hook is level 1's 0x4181a0 marked `+main`: also the boot module's copy 0x3823f0.
- The game's list: each of the four runs the original with our two entries put in the table (our text ids, our handler at
  0xf0f00, an address no code has: registered with the dispatcher) and the table's bytes put back after; the values the original
  wrote for 16:9 and Progressive Scan are emptied.
- Cross on ours: the handler notes the row, the input's hook then makes the list again with our page's rows (0x3b5f78 ported,
  its count a parameter: `list_make`) and the refresh writes our rows' names and values in the two columns, the page's name as
  the screen's title (element 0x1c0004). Left / Right / Cross step the selected row, Triangle makes the game's list again.
- (M17) The Subtitles entry's place is the Advanced page's: the list reads **GRAPHICS, CONTROLS, ADVANCED, SOUND, LANGUAGE**; the
  main menu's Advanced page has the game's Subtitles row first (its byte 0x143956, stepped by its own handler 0x3b6530), then the
  global rows. The Language entry's handler is the host's with the five languages (below).
- (M20) The Sound entry's place is our Sound page's ("Sound (M20)" below): the game's Sound row (Mono / Stereo) first, stepped by its
  own handler, then Mix and Speakers. The list still reads GRAPHICS, CONTROLS, ADVANCED, SOUND, LANGUAGE, in the game's language.
- Nothing of this runs before the Options screen is opened: the reference run (which does not open it) gives EE memory the same as
  M9's at every frame, but the IOP clock's bytes (the host's date). Opened (headless screenshots, scratch/m10's fe_b): the list
  read GRAPHICS, CONTROLS, SUBTITLES, SOUND, LANGUAGE until M17; Cross on Graphics shows Display, Window Size, V-Sync, Frame Rate Cap,
  Render Resolution .. with their values, Right steps Window Size (960 x 720 to 1024 x 768), Triangle the list again, Controls
  shows the device and the bindings, Triangle twice the main menu. **Not verified**: in a window (every run headless).

### Advanced (M17)

`src/enhance/advanced.{h,cpp}`: the global rows, the machine's settings, kept in `~/.config/rac3-native/advanced_options.txt`
(rac1's file; `RAC3_ADVANCED_FILE` another); Fades and the control style go with each save too (next section). The pause menu's page has the two
rows; the main menu's has the game's Subtitles row first (above). Headless runs keep both at their defaults (the file neither read
nor written; `RAC3_ADVANCED="key value,.."`, testing, sets them for a run). rac1's gameplay rows: RAC3 has Quick Select pause,
the strafe, Buy All Ammo's vendor, its cutscenes' START skip and a vibration switch as its own options; Modern aiming, Fades and the
rest are listed with estimates in [port-inventory.md](port-inventory.md).

| Row (file key) | Values | Default | What it does |
|---|---|---|---|
| Pause on Focus Loss (`focus_pause`) | Off, On | Off | On: while the window does not have the focus (another window chosen, minimised) the host's loop runs no game frame, draws and presents nothing (the last picture stays on the screen) and holds the sound (the IOP's mirror does not play alone, as for the debug menu's pause); the game goes on from the same frame when the focus comes back. A line in the log at each change |
| Intro Movies (`skip_intro`) | Original, Skip | Original | Skip: the movies the front end plays on its own are ended at their first picture by the movie player's own skip (the return value START gives): the logos at the start (sector 0x63444, the front end's mode 0x80: START cannot skip them in the original) - the game then goes to the main menu without the intro (0x9d5), as when START skips the intro - and the attract loop's movies when the main menu waits. "On its own": no button pressed in the front end since the start or since its movie before; NEW GAME's movie (0x47d0) and the multiplayer tutorial follow a press and play, the levels' movies always play |
| **Voice** (`voice_language`: `same`, `en`, `fr`, `de`, `es`, `it`; M19) | Same as Text, English, French, German, Spanish, Italian | Same as Text | the spoken language apart from the text's (below, "Voice and Fades (M19)") |
| **Fades** (`fades`: 1 Original, 0 Fast; M19) | Original, Fast | Original | Fast: the screen fade's frames run inside one host frame, the screen cuts (below) |
| **Ratchet's Skin** (`skins.txt`: `player1 <id>`, rac1's) | Original, the skins found | Original | the look Ratchet wears; the row only when there is a skin ([skins.md](skins.md)) |
| **Tap Triangle** (`quick_tap`: 0 Off, 1 two items, 2 three; rac1's) | Off, 2, 3 | Off | a short press of Triangle takes the item used before, a hold opens the quick select ([input.md](input.md#the-wheel-and-the-weapon-actions)) |
| the control style and its settings (`control_styles.txt`; the old keys `control_style`, `aim_view`, `aim_distance`, `aim_side`, `trigger_fire`, `aim_fixed_cameras`, `adaptive_triggers` still read) | on the Controls page, and the game's own Camera Mode row | Third Person | [input.md](input.md), "The Modern control style" |
| **First Agents** (`first_agents`: 0, 1) | Off, On | Off | the Agents of Doom with the robot they had before the released one, still in level 7's data; from the next level loaded (below, "First Agents") |
| **Corrected Texts** (`corrected_texts`: 0, 1; rac1's key) | Off, On | Off | the main menu's page only, shown only when the PAL disc is a data disc: the North American texts as the PAL disc corrects them (below, "Corrected Texts") |
| **Fix: ...** (`bugfix_<name>`: 0, 1) | Off, On | Off | the original game's own bugs, a row each ([bug-fixes.md](bug-fixes.md)) |
| the earlier games' saves (`earlier_saves`: 1, 0) | no row, the file only | 1 | 1: the saves of rac1-native and rac2-native are found when the game starts and shown on the memory card, read only, so the game rewards them as the original does for saves on the same card; 0: they are not looked for. `RAC3_RC1_SAVES` / `RAC3_RC2_SAVES` name a folder for one run (empty: none) |

Proofs (`RAC3_RAMHASH`, every frame, headless, one run at a time; scratch/m17):

| Run | Against | Result |
|---|---|---|
| defaults: the reference run to 4000, the tour to 20,000 | main (376bf39), the same input | EE memory the same at every frame (4,000 and 20,000 frames); the pictures 1649 / 3000 / 3500 / 4000 and 5000 / 9000 / 13,000 / 17,000 the same, 0 pixels |
| Pause on Focus Loss On, the window seen without the focus for 100 turns of the loop at frame 3000 (`RAC3_TEST_UNFOCUSED=3000,100`) | main | the same at every frame and the pictures 3000 / 3500 / 4000 the same: the game held, nothing of it changed (the log: lost at frame 3000, back after 100 turns) |
| the same, the row Off | main | the same (no pause) |
| Intro Movies: Skip, the reference run's input | main | differs from the logos on, as it must: the logos skipped at their first picture, the intro not played, the main menu at frame 500 (the original: the intro until START at 1350); NEW GAME's movie played, level 1 reached with the reference input (frame 2950 the vendor's greeting) |

### Settings kept with each save

As in rac1-native, a playthrough's settings go with its save: Fades and the control style (its aim view, distance, side, height,
speeds, trigger and fixed-camera rows). They are in `BASCUS-97353RATCHET-save<N>.pc` beside the `memcard` folder, one for each save
(the form: rac-engine `docs/kept-settings.md`). The save is the game's own and holds nothing of ours: an older build and an emulator
load it as before.

- Loading a save puts its settings in force. A save without the file takes the general ones, and so does the front end when the game
  goes back to it, for a new game.
- What the player changes becomes the general setting too, and goes with the next save written. `advanced_options.txt` and
  `control_styles.txt` hold the general settings: loading a save never changes them.
- The other rows, the pad's vibration and adaptive triggers, and the Graphics and Sound pages are the machine's and are not kept.
- A headless run keeps and applies nothing.

The code: `advanced_keep_with_saves()` in `src/enhance/advanced.cpp`, told of the saves by the engine's memory card
(`mc_card_on_save`: a save loaded is told from one listed by how far the game reads it). The log has an `[advanced]` line for each
save written, loaded or deleted, and one with the settings put in force.

### Voice and Fades (M19)

Two rows of rac1's that needed hook points in the generated code: one regeneration (`tools/codegen/gen/hooks.txt`, both `+main`)
and every level unit rebuilt once (33 level units and level 1's at -j1: about 2 h 10 min, the generation about 1 h 55 min at two
jobs; the disk's free space stayed at 22 GB: the objects are replaced in place). Both rows are on the Advanced page, in the pause
menu and the main menu (after the game's Subtitles row there); Voice is the machine's (advanced_options.txt), never a save's; Fades goes with each save too.

**Voice** (`src/enhance/voice.{h,cpp}`; rac1's row, its key `voice_language` and names `same`, `en`, `fr`, `de`, `es`, `it`): the
spoken language apart from the text. RAC3 has one language byte, 0x143a07, for both; the host keeps the voice language beside it.
`asset_lookup_by_id` (level 1's 0x45b5a0, its copy in every level and the boot module's 0x3a1630; [languages.md](reversing/languages.md)
§4; a leaf, called only by the stream player 0x45b800 / its copies) is a hook point: for the ids it looks up by the language (the
scenes' soundtracks, < 1000 and 4000..4999, by `lang`; the voice lines 1000..2999 and from 6000, by `lang'`) the hook runs it with the
byte set to the voice language and puts the byte back; an empty entry there (the global lines: 259 in English, 233..234 in the other
languages) is looked up again in the text language, as rac1 plays a line the voice lacks in the text language. The movies' sound track
(the player's third argument, the language: `movie_open_hyp`, `movie_set_track`) is the voice language's (each PSS has six tracks). The
subtitles stay the text's (the scene record's slot 1 and the tables' columns are read elsewhere). Same as Text (the default): nothing
is changed or read. Japanese (rac1's with its Japanese data disc) is not offered: RAC3's Japanese disc is not surveyed.

**Fades** (`src/enhance/fades.{h,cpp}`; rac1's row and key `fades`, 1 Original, 0 Fast): the screen fade (level 1's 0x402a10, every
level's copy, the boot module's; rac1's 0x1f9838) waits for n + 2 vsyncs through sceGsSyncV 0x12c908. **Original is RAC3's default**
(rac1's is Fast): each of the fade's frames shown as on the PS2. Fast: the fade is a hook point that runs it with its vsyncs not
shown (`lib_gs_vsync_hidden`, `src/game/lib/gs_vsync.h`: `ee_thread_vsync(kind, false)`), so its loop runs whole inside one host frame
(the same memory writes, the frame counter by n + 2, the sound's vsyncs) and the screen cuts. 30 calls in level 1's code, 32..43
in the other levels', 13 in the boot module's.

`RAC3_ADVANCED="voice_language de,fades 0"` sets them for a test run; `RAC3_ADVANCED_HOOKS=0` leaves both hooks out (the generated
callees called as they are).

Proofs (`RAC3_RAMHASH` every frame, headless, one run at a time; scratch/m19; the baseline made with main's binary 171a187 before
the regeneration):

| Run | Against | Result |
|---|---|---|
| defaults: the reference run to 4000, the tour to 20,000 | main's binary, the same input | EE memory the same at every frame (4,000 and 20,000); the pictures 1649 / 3000 / 3500 / 4000 and 5000 / 9000 / 13,000 / 17,000 the same (hashes of the pixels) |
| the hooks not installed (`RAC3_ADVANCED_HOOKS=0`), the reference run and the tour | the defaults | the same at every frame, the same pictures |
| Voice English, Fades Original given (`voice_language en,fades 1`: the hooks' own paths with the text's language) | the defaults | the same at every frame, the same pictures |
| levels 2, 3, 8, 20, 31 by the warp at 3100, 4,500 frames | main's binary | the same at every frame, the pictures 3900 / 4400 the same |
| the Advanced page (main menu, `scratch/m19/page_pads.txt`) | - | Voice steps Same as Text, English, French, German; Fades Original -> Fast; the other rows as before |
| **Voice German**, English text, the reference run | the defaults | the pictures 3000 / 4000 the same; the movies with track 3 (the logos, the intro, NEW GAME's); the sound differs only in seconds 32..34 (NEW GAME's movie) and 48..54 (level 1's first lines, the vendor's greeting); the state line every 50 frames (mode, Ratchet's position, his state, bolts, level) the same to 4000; EE memory differs from frame 2945 on (the first voice line), at frame 3300 in 27 KB: the stream player's records and the sound's (0x140b05, 0x1d4be1, 0x1a35f4..0x1a37c3, 0x1a8524, 0x2e5f74) and 0x5ba7d0.. (buffers of the stream's data) |
| **Fades Fast**, the reference run and the tour | the defaults | EE memory the same to frame 371, then from the first fade (the front end's, frame 372) frame f is the Original run's f + 6 exactly (the fade's n + 2 = 6 vsyncs in one host frame) until the scripted START at 1350 lands 6 frames later in the game's time; from there the runs' input (pads by host frame, the tour's pokes and autopilot) meets the game at other moments: the tour plays the same route to level 2 (positions the same at most state lines, bolts differ by what the steering picked up). The pictures differ (shifted). Not checked: a window (all runs headless) |

### Language (M17)

`src/enhance/language.{h,cpp}`. The main menu's Options > Language row (the game's own, 0x14f) steps through **English, French,
German, Spanish, Italian**: its handler (the table's 0x3b64d8, NTSC's English / French / Spanish cycle) is the host's for the PAL
build's handler 0x3b65b8 (`if (lang == 0) lang = 1; lang = (lang + 1) % 6`, then text_bank_load 0x3b6560, as both builds). The NTSC
disc carries the five languages' texts, voices and subtitles and its code handles German (3) and Italian (5) on every path
([languages.md](reversing/languages.md) §6): only its console mapping and its menu leave them out. In the port's runs: the front
end's menus, the level's subtitles and texts in German and Italian (umlauts, ß, accents drawn by the game's font), NEW GAME's movie
with its language's track (track 3 in German). As in the game the level's texts and voices follow at the next level load.

The language is kept as the console's (rac1's `console.txt`: `language <0|2|3|4|5>` in `~/.config/rac3-native/`): the one last
chosen is the console's at the next start; the first time the system's language when the disc has it, else English. It is set at
the end of the first frame the front end's text bank is loaded in (frame 3), as the menu's row sets it (the byte 0x143a07 and
text_bank_load), not through the console's GetOsdConfigParam (the host's word has its version field 0, with which the game reads
no language from it, and the NTSC mapping would leave German and Italian out). So a German start is the game's state after a
player chose German in the menu at frame 3 (the bank loaded twice), not a German console's byte for byte.

Headless runs start in English, keep nothing and have the game's own three-language row; `RAC3_LANGUAGE=en|fr|de|es|it`
(testing) sets the language of a run, `RAC3_TEXT_LANGUAGES=5` the five-language row. Proofs: the defaults are the table's above
(the reference run and the tour the same as main's at every frame); `RAC3_LANGUAGE=de` / `it` / `fr`: the reference run differs
from frame 3 on (the text bank) and plays through to level 1 (frame 2950: the vendor's greeting in that language); a headless pad
script on the main menu (scratch/m17 `fe_pads.txt`, `RAC3_TEXT_LANGUAGES=5`): Options lists GRAPHICS, CONTROLS, ADVANCED, AUDIO
/ SON / SPRACHE .., Cross on the language steps FRANÇAIS, DEUTSCH, ESPAÑOL, ITALIANO, ENGLISH, the screen's own texts in each
language at once; the Advanced page's Subtitles Off -> On, Pause on Focus Loss and Intro Movies stepped; the main menu in German
after Triangle.

**Limits.** (Before M20 our pages were English in every language: "Our pages' languages (M20)" below.) The NTSC layout was not
made for German: the Options screen's button bar had UMSCHALTEN under the R1 box; M20 answers the PAL build's own shorter R1 help
(below). Voice apart from the text (rac1's Voice row): M19, the Advanced page's Voice row ("Voice and Fades (M19)" above).

### Our pages' languages (M20)

`src/enhance/page_text.{h,cpp}`: our pages' names, rows and values in the game's text language (the byte 0x143a07, read at each
lookup: the pages follow the Language row at once), English, French, German, Spanish and Italian. The code keeps the English text,
the table gives the others (`page_text`, the translator `gui_pages_set_translator` hands to the pages' writers in
`src/game/ovl/gui_pages.cpp` and `src/game/front/fe_pages.cpp`); a text not in it (a number, a size, a monitor's or a key's name,
the occlusion modes' names) is shown as it is.

- **Where the words come from**: rac1-native-game's own pages (its `graphics.cpp`, `controls.cpp`, `advanced.cpp`, `language.cpp`
  tables: German, Spanish, Italian; French in English there) where RAC3 has the same row, with the accents rac1's font lacked put
  back (Fenstergröße, Auflösung, Resolución, Modalità ...); French, and the rows only RAC3 has (Pause on Focus Loss, Intro Movies,
  No Sun, Primary, the Defaults rows, Speakers), ours; the game's own words where it has them (its bank's 0x175 / 0x176 ON / OFF:
  OUI / NON, EIN / AUS, SÍ / NO, SÌ / NO; 0x237 STEREO: STÉRÉO, ESTÉREO; 0x148 SUBTITLES, 0x18d VOICE, 0x146 SOUND: SON, AUDIO,
  SONIDO; COMMANDES as its CONTROLS / CAMERA).
- **The font's letters** (`gui_put`, `gui_pages.h`): the game's texts write an accented letter as a pair 0x80 xx; read from its
  level 1 banks in the four languages: 0x0b..0x1e the capitals À Á Â Ä Ç È É Ê Ì Í Î Ï Ñ Ó Ô Ö Ù Ú Û Ü, 0x1f ß (kept in its
  capitals too: SCHLIEßEN), 0x20.. the small letters (not used: our pages are in capitals, as before). The UTF-8 text is decoded
  and each letter written as its capital's pair; anything the font has not (Ò, Œ, a monitor's other letters) as '?'. Plain ASCII
  is written as before (the same bytes).
- **German's R1 help**: on the Options screens the NTSC build's German R1 help, "R1 BILDPOSITION ANPASSEN" (id 0x1ebd), is too wide
  for the bar: Cross's UMSCHALTEN ran under the R1 box (M17). The text lookup's hook (0x4181a0, the boot module's copy too) answers
  the PAL build's own text for it in German, "R1 BILD. ANPASSEN" (the PAL bank's 0x1ebd): the bar then reads UMSCHALTEN, R1 BILD.
  ANPASSEN, ZURÜCK apart. The other languages' are the game's.
- **Fit**: the pages' two columns: a name too long for its column and a value for its own are drawn narrower by the game's list
  widget (its own fitting, as for its long texts): in German STEUERKREUZ as a value, in French BANDES NOIRES, COMME LE TEXTE; the
  longest names (UMGEBUNGSVERDECKUNG, PARTÍCULAS AMBIENTALES, INTENSITÉ DES OMBRES) fit at full width. Checked in pictures of
  every page in each language, the main menu's and the pause menu's (`scratch/m20/{fe,pause}_<lang>_grid.png`, headless runs:
  `RAC3_LANGUAGE`, the pad scripts `scratch/m20/fe_pads.txt`, `pause_pads.txt`).

Proofs: with English (every headless run, the reference run and the tour) EE memory the same as main's at every frame and the
pictures the same ("Sound (M20)" below, the defaults' row); the translated pages in the pictures above.

### Sound (M20)

The Sound page (rac1's Options > Sound rows that the host keeps; `src/enhance/advanced.{h,cpp}`, `advanced_options.txt` with rac1's
keys): in the pause menu after Advanced (Pause > Options lists Save, Load, Controls / Camera, Audio / Visual, Graphics, Controls,
Advanced, Sound, Quit Game), in the main menu in the game's Sound entry's place with the game's own Sound row first (0x146, Mono /
Stereo: its word 0x143958, its handler 0x3b6548). The sound's design: [audio.md](audio.md#the-high-precision-mix-m20).

| Row (file key) | Values | Default | What it does |
|---|---|---|---|
| Sound (the game's) | Mono, Stereo | the game's | the game's own row (main menu only; the pause menu's Audio / Visual has it) |
| Mix (`audio_mix`: 0, 1) | Original, High Precision | Original | High Precision: the voices summed in float without the SPU2's 16-bit steps, a look-ahead limiter at the end, the device in f32 |
| Speakers (`audio_channels`: 2, 6, 8) | Stereo, 5.1, 7.1 | Stereo | 5.1 / 7.1: the device opened with 6 / 8 channels, the world's sounds placed around the listener by their pan, the speech on the centre |

Changing Mix or Speakers opens the device again (a moment of silence). Nothing the game reads changes: its byte and word stay its
own, every reply of the sound driver is the same. Testing: `RAC3_AUDIO_MIX=hp|original`, `RAC3_AUDIO_CHANNELS=2|6|8` (rac1's), or
`RAC3_ADVANCED="audio_mix 1,audio_channels 6"`; `RAC3_AUDIO_WAV` then writes the mix in that form (the proofs: audio.md).

Proofs (`RAC3_RAMHASH` every frame, headless, one run at a time; scratch/m20; the baseline made with main's binary 08ab3c8 first):

| Run | Against | Result |
|---|---|---|
| defaults (English, Original, Stereo): the reference run to 4000, the tour to 20,000, with `RAC3_AUDIO_WAV` | main's binary, the same input | EE memory the same at every frame; the pictures 1649 / 3000 / 3500 / 4000 and 5000 / 9000 / 13,000 / 17,000 the same (hashes of the pixels); the WAV files byte for byte the same (12.8 MB, 64 MB) |
| Mix High Precision: the reference run and the tour | the defaults | EE memory the same at every frame, the same pictures; the sound: audio.md |
| Speakers 5.1, 7.1, High Precision with 7.1: the reference run; 7.1: the tour | the defaults | the same at every frame, the same pictures; the sound: audio.md |
| the null device's mirror (`RAC3_AUDIO_DEVICE=null`), Stereo and High Precision 7.1 | the defaults | the same at every frame, the same pictures |
| the pages (`scratch/m20/fe_pads.txt`, `pause_pads.txt`; `RAC3_LANGUAGE` en, fr, de, es, it) | - | every page in each language (the pictures `scratch/m20/ffe_<lang>_grid.png`, `fpause_<lang>_grid.png`); the Sound page's Mix Original -> High Precision, Speakers Stereo -> 5.1 -> 7.1 stepped |

### First Agents

Cut content, `src/enhance/first_agents.{h,cpp}` (`// orig: (none)`), off by default, never in a save. The disc still has the Agents
of Doom's first robot whole, in level 7 only: class 6228's model, texture and code, which nothing makes any more. The released agents
are class 6874; the glove (6226), its egg (6227) and the maker are shared, and the maker leaves every field and the state the first
robot's code starts from. So nothing is invented: with the row on, the released maker makes them and the first robot's own code moves them.

**How.** As a level loads (`src/game/level_load_notes.h`: its code just in memory, its data just unpacked), before the game relocates
and uploads anything: class 6874's model and its texture's two larger mips are overwritten with the robot's, the texture's smallest mip
(1 KB) becomes the robot's palette, and the robot's code goes in what is left of the model's room, its addresses made this level's. It
is run by the engine's R5900 interpreter; what it calls is the level's generated code. The model, texture and code are read from level 7
on the player's disc and checked by size and FNV-1a sum. The robots are heard as they come out (the maker's sound); their code plays
none of its own five sounds, the first five of class 6874's records, so their steps are silent.

**Room.** Measured in all the 34 story levels: class 6874's model takes 173,696 bytes, the robot's 127,936 and its code 8,152 with a table
of 36; one 128 x 128 texture each. No memory is added, in RAM or in the GS. A level that is not as measured keeps the released agents (a
line in the log).

**What stays as released.** The online trials (`RAC3_NET`): the row does nothing there, some of its state is outside the game's memory. Level 11, the round world, where the robot's code cannot walk; the multiplayer levels (no agents). From
the weapon's fourth version on, the released agents also make four guards around Ratchet, poses the robot does not have: with the row on
their places read as taken, and the glove throws the egg each time, as the game itself does when they are. The robots cannot climb a
raised platform: they walk against its edge.

Proofs (headless, the debug menu's level exits, one run at a time):

| Run | Result |
|---|---|
| Off against dev (f103ba9), 5,990 frames, level 7, three throws | EE memory the same at every frame, 82 pictures the same |
| On, level 7, three throws, an enemy held in front | 12 robots made, 12 exploded, 3 enemies killed; the count and both lists back to zero |
| the same with the fourth version | robots made, enemies killed, no guard made |
| A save made, overwritten and loaded in level 1, the weapon owned, on against off | every file of the card the same |
| On, every story level loaded | the robot in place in the 33 levels but 11; thrown and seen in 1 to 8, 10, 13, 14, 16 to 18, 24 |
| On against off, level 7, five throws in a row | the same: eight at most, the throws past eight use no ammo, all gone at their time, the lists empty |
| On, level 2: thrown, Ratchet dies with four out, thrown again | the four gone as he comes back, the count and the list at zero; four new ones |
| On, the pause menu's Weapons page | the glove whole, with its own texture |
| On against off, level 18: thrown beside the parked Hovership, then he gets in and flies | on: the robots take the ship as a target and explode by it, its health stays 100 of 100, the lists empty. Off: the released agents leave it alone, and are gone when he leaves it |


### Corrected Texts

rac1's row, the same way (`src/enhance/corrected_texts.{h,cpp}`, `// orig: (none)`): main menu > Options > Advanced > **Corrected
Texts: Off / On**, off by default, a global setting kept in the preferences only (`corrected_texts 0|1` in `advanced_options.txt`,
never with a save), shown only when the PAL disc (SCES-52456) is a data disc (`assets/iso/data-discs.txt`, decision 14) and the
game's disc is the North American one. With it on, the strings the PAL disc corrects are shown as the PAL disc has them, in every
language the game shows (English, French, German, Spanish, Italian). `RAC3_CORRECTED_TEXTS=1` / `0` overrides the row for testing.

**Which strings.** Only real corrections, never the PAL release's own wording. The census and the review (scratch/ct/PLAN.md:
every bank the game relocates, NTSC against PAL by id; 1,749 distinct differing strings; the ids the same on both discs, PAL only
adds new ones) classed each difference as a correction, regional, broken in PAL or unclear. Taken: the corrections the
single-player game shows, 324 of them: English 9, French 99, German 121, Spanish 43, Italian 52 (about 307 strings, 28 KB). For
example: the vid-comic challenges' "?:??" target times, "(optional)" missing from optional missions, untranslated placeholders
("DO NOT TRANSLATE", raw string ids, "[left analog stick]" where the glyph belongs), names made the ones the rest of the language's
game uses (German's Liquid Nitrogen Gun family, the front end's older names), the ellipsis the level banks store as "&" (which the
font draws as an ampersand), French "œ" stored as "S", wrong accents (French "RÈGLER L'ÈCRAN" on the Options screen), the Spanish
quotation marks the North American text stores as 0x1c / 0x1d (which the font draws as nothing). Not taken: the PAL wording of the
buttons ("START button"), its network and customer-service messages, its memory card terms, its titles, strings it blanked, its
credits (a bank of its own build: no id in common), new texts (its costumes); the Italian "Ratchet e Clank 3" (the PAL title); 74
corrections of multiplayer and online texts (the port never shows them: kept in the list for when multiplayer is ported); one German
mission name whose "(optional)" takes three lines of the Missions page's title box. The list (`corrected_texts_list.cpp`, generated
by `scratch/ct/gen_list.py`) holds numbers only: the language, the id, the FNV-1a 32 hash of the North American string (the front
end's bank has older versions of some ids than the levels'; only the reviewed version is taken) and a group. Nothing of the discs
is in the repository: the strings are read at run time from the PAL disc's front end banks (global header 1's file, its five WAD
banks, which hold every id of every level's bank with the same strings). The PAL disc's level 30 keeps the North American text
unchanged; matching by the string corrects it as the others.

**How.** The strings are written to an EE block the game never uses, **0xf2000..0xfc000** (the PS2 kernel's first megabyte, as
our pages' strings at 0xf0000..0xf0f10; checked zero before the first write), and the records of the relocated text tables point
at them. The game relocates its tables in generated code: the front end's in `boot_main` 0x381280 and `text_bank_load` 0x3b6560
(`*(0x1d9a20)`, count `*(0x31cd2c)`), a level's in its setup 0x4252f0 (`*(0x1dfd40)`, `*(0x2e5f9c)`), and the help log (pause >
Help > Help Log) swaps in the global bank (global header 7: every level's text) with 0x49f628 and puts the level's back with
0x49eb00. No hook point of its own (no regeneration): the table in use is checked at each text lookup (the hook point 0x4181a0
`+main`, chained before the Options pages' hook) and after each game frame (the help messages 0x4182c8 and the help log 0x49f068 read
the records without the lookup). Before anything is written the table is checked (a sane count, inside EE RAM, every record's
string after it): a level's load leaves the old pointer on memory being written over, and that is left alone (logged). A record
of the first patched kept as a sentinel tells a table relocated again. Only the records' string pointers (+0) change; their +8,
+0xc (an alternate id) and +0xe (a speaker icon) stay the North American ones. A change of the row on the main menu acts at once
(the main menu's records patched, or put back and the block cleared). Headless runs keep the row off.

The main menu's Advanced page has six rows with it; our main menu pages now show 5 rows and scroll (the list's sixth row was drawn
under the frame's edge, as the pause menu's: Graphics' rows too).

Testing: `RAC3_CT_LOG=1` logs each corrected id the lookup answers and each corrected help message shown; `RAC3_CT_SHOW=<shown>=
<source>,..` points the record of text id `<shown>` at the string of `<source>` (a string drawn on a screen easy to reach: its
glyphs and its layout).

Proofs (headless, the integrated GPU, one run at a time; scratch/ct):

| Run | Against | Result |
|---|---|---|
| the gate (`tools/native/gate.sh`, the row off: the defaults) | the goldens | RAM hash of every frame, the traces and the shots identical on the 14 tours (see status.md) |
| German, row on (`RAC3_CORRECTED_TEXTS=1`): the reference run, RAM dumps at 1000 (front end), 2600 (level 1 loaded), 3500 | the same, row off | only the block (6,937 words) and the patched records' pointers differ: 117 in the front end's table, 65 in level 1's; nothing else |
| German, the help log opened (pause > Help > Help Log at 4300): dumps 4302, 4304, 4400 | row off | the block, level 1's 65 and the global bank's 71 pointers (patched at 4303); no other word, no copy of a pointer elsewhere |
| Italian, level 1 -> level 2 (the debug menu's level exit at 3100): dumps 3200, 3700, 4400, 5400 | row off | during the load only the block differs (the old pointer left alone, 20 checks logged); level 2's 34 pointers from 3503 |
| the main menu's row in French and Spanish: Off -> On -> Off | - | the Options screen's R1 label "RÈGLER L'ÈCRAN" -> "RÉGLER L'ÉCRAN" (Spanish "AJUSTAR" -> "AJUST.") at once, back at Off (90 / 41 records put back) |
| the Missions page (`RAC3_CT_SHOW`): Spanish 0x1c quotes, row off and on; the longest "(optional)" names in German, French, Italian, Spanish | - | the North American 0x1c / 0x1d draw as nothing, PAL's quotes draw; the names fit their two lines but German 4551's (three: left out) |

## The launcher's progress

`src/host/progress.{h,cpp}` writes `progress.json` in the data folder (`~/.local/share/rac3-native`, `%APPDATA%\rac3-native` on
Windows) for the RAC Native launcher: the planet played, the planets reached, their percentage and the time played. The file is
the engine's `rac::progress` ([engine/docs/progress.md](../engine/docs/progress.md)); RAC3's part is the table of its levels'
planets. The museum and the vid-comics are no planet of the map: the planet before stays, the time counts.

The game itself never reads it: deleting it loses only what the launcher shows. It starts again with a new game (from the title to
Veldin without the Shock Blaster: a save made on Veldin later on is not one). A headless run
writes none, unless `RAC3_PROGRESS=<file>` names one (testing); `RAC3_PROGRESS=0` writes none.

## PS2 saves

The saves of the PS2 game go to and from the port with three commands. `<card>` is a memory card image (`.ps2`), one of PCSX2's
folder memory cards, or a plain folder with the save's folder in it. Close the game and the emulator first.

```bash
./build/rac3-native --save-list <card>      # what is on it
./build/rac3-native --save-import <card>    # its saves to the port
./build/rac3-native --save-export <card>    # the port's saves to it (a .ps2 file that does not exist is made)
```

The game's save folders move whole, with every slot in them (`--dir <name>`: one folder only). One already there is replaced
only with `--force`, and the old one is kept (`memcard-backup` beside the port's `memcard`). Only the North American disc's saves are imported; the
European disc's are listed. The commands are the engine's
([engine/docs/ps2-card.md](../engine/docs/ps2-card.md)).

## Debug tools

The debug tools are for development and testing. They are off unless asked for with `--debug-tools` on the command line or
`RAC3_DEBUG_TOOLS=1` in the environment (the gate is `debug_tools_gate` in `src/host/main.cpp`, which runs before anything
else):

```bash
./build/rac3-native --debug-tools
```

| | Without the debug tools | With `--debug-tools` |
|---|---|---|
| The debug menu (F1, or R3 on the pad) | not available; R3 is the game's | open / close |
| Moving Ratchet by hand (F2, or L3) | not available; L3 is the game's | on / off |
| Pause, single step, the game's speed, the stats overlay, the language, a state snapshot | not available | the debug menu's Game tab |
| Health, bolts, god mode, infinite bolts, killing Ratchet, teleporting him, saved positions | not available | the Player tab |
| Giving, equipping and taking back items and weapons, their ammo, infinite ammo | not available | the Items tab (the game's own `give_item`) |
| The mobys: the list, inspecting one, freezing, retiring, going to one | not available | the Mobys tab |
| The game camera's numbers | not available | the Camera tab |
| The Graphics settings (also on the in-game Graphics page), the renderer (batch MRP or rac1's), the MRP's drawers on or off (the VU1 programs' own path instead), layers hidden, the GS replica's primitives by kind | the in-game page and the preferences file; the MRP, everything drawn | the Rendering tab |
| The sound's gain, the movies' volume, the 989snd trace | not available | the Audio tab |
| Reloading the level, going to another (only level 1's code is generated) | not available | the Levels tab |
| The unported calls reached, an EE memory viewer | not available | the Engine tab |
| The Profiler (frame time, CPU and GPU per stage, the workers, the threads, the memory, CSV and Chrome trace exports) | not available | the Profiler tab, and its overlay |
| `RAC3_*` testing variables | removed from the environment at start, with a message | honoured (the list: `src/host/main.cpp`'s header) |

What each tab does and the RAC3 addresses it uses (each checked in a run): [`src/_devtools/README.md`](../src/_devtools/README.md).
rac1's Lights, Sun, Textures and Unlocks tabs, its hoverboard and its free camera have no RAC3 counterpart yet; the README says
what each waits for.

The debug menu's code is in `src/_devtools/` and can be left out of the build entirely with `-DRAC3_DEVTOOLS=OFF`; the
profiler (the engine's `rac::profiler`) stays in the program, its zones one atomic load each while nothing records.

**Environment variables a player may use** (always honoured: `PLAYER_ENV` in `src/host/main.cpp`): `RAC3_ISO` (the disc
image's path), `RAC3_WINDOW`, `RAC3_FULLSCREEN`, `RAC3_VSYNC`, `RAC3_NO_AUDIO`, `RAC3_PIPELINE`,
`RAC3_SINK_THREAD`, `RAC3_RENDERER`, `RAC3_GRAPHICS_FILE`, `RAC3_ADVANCED_FILE`, `RAC3_GPU` (the card, over the GPU row), `RAC3_MODS`, `RAC3_MODS_DIR` ([Mods](mods.md)). `RAC3_HEADLESS` runs without a visible window for automated tests, and also allows the testing variables.
