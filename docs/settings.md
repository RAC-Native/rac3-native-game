# Settings

What a player can set, where it is kept, and the debug tools. rac3-native follows rac1-native-game's
[Settings](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/settings.md): its Graphics, Controls and Advanced pages
come over as the port reaches them (M7, [renderer-port.md](renderer-port.md)). The controls' bindings are in
`~/.config/rac3-native/controls.txt` ([`reversing/pad.md`](reversing/pad.md)), the memory card in
`~/.local/share/rac3-native/memcard` (another with `RAC3_MEMCARD_DIR`, a testing variable).

## Graphics

`src/enhance/graphics.{h,cpp}` (rac1's `src/game/enhance/graphics.cpp`, its preferences' file and keys). Every row changes only
what the host draws, never the game's state; every default is the original's picture ("Original": with the defaults the frame is
drawn as before M7, checked to the pixel, [rendering.md](rendering.md#the-graphics-settings-m7)). Until the in-game Graphics page
exists (below) the rows are set in the preferences file or in the debug menu's Rendering tab (its "Graphics" section, which writes
the preferences as rac1's page does).

| Row (file key) | Values | Default | State |
|---|---|---|---|
| Display (`display`) | Window, Fullscreen (the primary monitor at its mode) | Window | done |
| Window Size (`window w h`) | 640x480 to 3840x2160, rac1's 16 sizes | 960x720 | done |
| V-Sync (`vsync`) | Off, On | On | done (the swap interval; the game still paced to 60 Hz, `Pacer`) |
| Frame Rate Cap (`fps_cap`) | 30, 60, 120, 144, 240, Unlimited | 60 | done: 30 shows every second game frame (two game frames a picture); above 60 nothing changes (the game makes 60 pictures a second) |
| Render Resolution (`render_scale`) | Original (the GS's: 512 x 448), x0.50 to x2.00 of the window's | Original | done: the 3D's targets (below) |
| Aspect Ratio (`aspect`) | 4:3 Original, 16:9, Fill Screen (the window's shape, 4:3 to 32:9) | 4:3 Original | the picture done; the game's state not yet the same as at 4:3 (below) |
| Fit to Screen (`fit`) | Black Bars, Stretch | Black Bars | done |
| HUD (`hud`) | 4:3 Original, 16:9, 21:9, 32:9, Fit Screen | 4:3 Original | the 4:3 HUD only (below) |
| Field of View (`fov`) | x0.75 to x1.50 of the original's, both angles | x1.00 | as Aspect Ratio (the widened view's) |
| Level of Detail (`lod`) | Original, Low, Medium, High, Maximum | Original | Original only (below) |
| Texture Detail (`texture_detail`) | Full (the GPU's mip choice over every level), Original (PS2: the GS's level from Q) | Original | done in rac1's renderer (`RAC3_RENDERER=mrp1`); the batch MRP always Original |

- **The widened view** (Aspect Ratio, Field of View; `src/render/view_widen.h`): built on rac2-native-game's widescreen
  (its docs/widescreen.md) rather than rac1's: the game only ever sees its own 4:3 projection; a wider one (Hor+) exists only while
  a draw frame runs. At the draw frame's start (0x4010d0's hand port) the projection block 0x1e7600 is set up again by a hand port of
  RAC3's projection set-up 0x3ffac8 (rac1's 0x1f7980) with its x tangent times the widening and the field of view, its y tangent
  times the field of view (the game derives y from x: the original function cannot widen one alone); the bytes it changed are
  journaled and put back at the draw frame's end. Everything the frame draws is culled and projected in that view (the world, the
  mobys, the VU programs' constants, the EE's effects); rac1's renderer's projection 0 and the GS replica's projected 3D are drawn
  over the view's whole width, the 2D (HUD, menus, text) on the 4:3 frame in its middle (`Viewport::xscale`). Movies keep their
  4:3 box. The view's shape is 4:3, 16:9 or the window's (Fill Screen), shown with black bars or stretched (Fit to Screen).
- **The game's own 16:9 option** (Options > 16:9 (WIDESCREEN), its byte 0x1439fd: the projection's y tangent over 4/3, an
  anamorphic picture for a 16:9 TV; 0x3ffac8 reads it) is not followed, as rac2's (its 10935a8): the byte is left as the game has
  it (the game's state), and while the widened view's window is open its crop is undone (y times 4/3). Its menu row and Progressive
  Scan's are to be removed with the in-game pages (below).
- **Render Resolution**: RAC3 draws its 3D into a frame-sized render target (512 x 512, page 244 on level 1) that it copies to the
  screen in 32-pixel strips; the GS replica made that target at the GS's resolution, so the 3D was 512 x 448 scaled to the window
  whatever the window's size (both renderers). Original keeps that (the default: the pictures as before). Another value makes the
  frame-sized targets that fraction of the view's pixels (`Viewport::rt_kx / rt_ky`, `gs_draw.cpp` `RenderTarget::kx / ky`: the
  targets' drawing, scissors, the strips' sampling, the lens flare's depth reads and the pause menu's stored picture in the GS's
  pixels as before); the 2D is drawn at the window's resolution as it always was. (rac2's c0e3e73a: the same split.)
- **The game's state in a widened view**: the game must see only its own 4:3 projection (rac2's proof: every `rand` call the same).
  Done so far: the projection block 0x1e7600 and the copies the set-up writes are the game's own again at the draw frame's end (the
  set-up run again from the game's own x tangent: the frame's last set-up is the GUI's, from that tangent); the moby draw loop's
  drawn flag +0x31 (which the mobys' updates read the next frame) is set as the 4:3 view decides it (the side test done again on VU0
  with the game's own constants, `moby_draw.cpp` `moby_outside_own`). Checked over the tour at 16:9 against 4:3 (`RAC3_STATE_LOG=50`:
  Ratchet's position, the bolts, the mode): the same to frame 4400; at 4450 the bolts differ by one (EE memory at 3100 the same but
  for the drawing's own data; at 3700 the sound driver's command buffers 0x15c3c0 / 0x15d3c0 are a frame apart and objects at
  0x1a3170.. (0x80 bytes each) differ). The view's matrices (0x1e2900.., 0x1e7880..: the draw frame's `render_view_setup` 0x3fe8f8, from the
  widened projection) are made again from the game's own at the end too; that changed nothing in the check. At 3300 the sound
  driver's command buffers (0x15c3c0.., pointed at by 0x1d4dc0..) already differ: the game asked for other sounds between 3100 and
  3300, so something the frame's drawing leaves and the update reads is still the widened view's (candidates: the world passes'
  lists 0x23a000..0x243000, the effects' and particles' state; the mobys' flags other than +0x31): not found yet. Until it is, Aspect Ratio and Field of View change the game's course (not its rules) and are
  for trying out; at 4:3 and x1.00 nothing of this runs.
- **HUD**: rac1 and rac2 move the HUD's side elements toward the picture's edges from notes of the HUD's packets taken where the
  game draws each element (rac1: its 13 slots, rac2: its slots and widgets). RAC3's HUD is a widget tree in the GUI object
  `*(0x1d67c8)` (`docs/reversing/main_loop.md`: `BackAmmo`, `BoltText`, `QSelBack` ..., drawn by 0x433370); its elements' anchors
  are not found yet, so the HUD stays on the 4:3 frame in the middle (the row's other values are kept in the file, not applied;
  the debug menu shows the row disabled).
- **Level of Detail**: rac1's slider runs the passes a second time on a journal of EE memory with their distances scaled (shadow
  runs) and the world's per-instance decisions in C++ copies (`mrp_lod`, `mrp_world_static`); not ported yet (the row stays
  Original, shown disabled).
- Headless runs keep every setting at its default: the preferences file is neither read nor written (`RAC3_GRAPHICS="key value,.."`,
  a testing variable, sets rows for a test run; `RAC3_DEVMENU_DO=<frame>:gfx:<key>=<value>` from the debug menu's actions).

**Where they are kept**: `~/.config/rac3-native/graphics_options.txt` (`$XDG_CONFIG_HOME` when set; `%APPDATA%\rac3-native\` on
Windows; `RAC3_GRAPHICS_FILE` another file), rac1's keys (`display`, `window`, `render_scale`, `aspect`, `fit`, `lod`, `fov`,
`vsync`, `fps_cap`, `texture_detail`, `hud`), written when a row changes. `RAC3_WINDOW`, `RAC3_FULLSCREEN` and `RAC3_VSYNC` (the
player's variables before M7) still apply over the file. rac1 also keeps the picture rows in each save's `save<N>.pc`: not yet.

## The in-game pages (Graphics, Controls, Advanced): what RAC3's menu is, and the plan

rac1 and rac2 add their pages to the game's Options built from the game's own widgets (rac1: copies of the Camera page and its
settings widget; rac2: the Options display list, its icon table and count). RAC3's menu is another system, not rac1's: the
cross-game map pairs almost none of rac1's menu code with RAC3's (`assets/generated/xmatch/functions.txt`: `menu_update`,
`menu_draw`, `title_menu_*` unpaired), its pages are GUI pages of the GUI object `*(0x1d67c8)` (main_loop.md). What was found
(level 1's code, a RAM dump of the reference run at frame 3500; the texts in the English bank at 0x1c48000, its id table at
0x1c35000.., 16 bytes an entry: the string's address, its id):

| | RAC3 | |
|---|---|---|
| The Options page's rows | a table of 8 entries of 0xc bytes at **0x2eb078** (level data): the row's text id, its action function, its number | Sound 0x146 (0x48d9e8), Subtitles 0x148 (0x48da30), Music Volume 0x234 (0x48da70), Effects Volume 0x233 (0x48dae8), **16:9 (WIDESCREEN) 0x508 (0x48dbe0)**, **PROGRESSIVE SCAN 0x509 (0x48dc28)**, Text 0x18e (0x48db60), Voice 0x18d (0x48dba0) |
| Their count | **0x1d8d90**, set to 8 by the page's start 0x48ce58 (called by 0x48c378, a GUI callback: registered, reached by address) before it makes the rows' widgets (0x494dd0 / 0x4950a8 / 0x495f40) | |
| The rows' values each frame | 0x48d1a8: per entry, by its text id, the value's text (0x175 / 0x176 On / Off) from the settings | 16:9: byte **0x1439fd** (0x143950 + 0xad); Progressive Scan: word **0x1d5520** (the 480p mode); Voice 0x143954, Text 0x143955 (On / Off) ... |
| The 16:9 action | 0x48dbe0 toggles 0x1439fd and runs the projection set-up 0x3ffac8 | |

**The plan.** (1) Remove 16:9 and Progressive Scan as rac2's 176415d: before the page's start makes its widgets, the table's last
two rows (Text, Voice) moved up into 4 and 5 and the count made 6. The count is written inside 0x48ce58, which is called directly
(not through the dispatcher), so it needs either a hook point at 0x48ce58 (`tools/codegen/gen/hooks.txt`: one regeneration of the
level unit) or a hand port of 0x48c378 (a dispatcher callback: no regeneration) that runs 0x48ce58's work with the table rewritten.
The bytes 0x1439fd and 0x1d5520 stay as the game has them. (2) Graphics, Controls and Advanced as rows of that table pointing to pages
of ours made as the game makes its Options page (a GUI page from the same widgets: the page's start's calls above, its title, its
rows' label / value widgets), their values from `graphics.h`; Left / Right stepping a row as the volume rows do (0x48da70). This
needs RAC3's GUI page and widget structures read (0x494dd0, 0x4950a8, 0x4962e0, 0x494450, 0x513548 / 0x5136d8 / 0x514d50): a step
of its own (not started).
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
| The Graphics settings (until the in-game page), the renderer (batch MRP or rac1's), the MRP's drawers on or off (the VU1 programs' own path instead), layers hidden, the GS replica's primitives by kind | the preferences file; the MRP, everything drawn | the Rendering tab |
| The sound's gain, the movies' volume, the 989snd trace | not available | the Audio tab |
| Reloading the level, going to another (only level 1's code is generated) | not available | the Levels tab |
| The unported calls reached, an EE memory viewer | not available | the Engine tab |
| The Profiler (frame time, CPU and GPU per stage, the workers, the threads, the memory, CSV and Chrome trace exports) | not available | the Profiler tab, and its overlay |
| `RAC3_*` testing variables | removed from the environment at start, with a message | honoured (the list: `src/host/main.cpp`'s header) |

What each tab does and the RAC3 addresses it uses (each checked in a run): [`src/_devtools/README.md`](../src/_devtools/README.md).
rac1's Lights, Sun, Textures and Unlocks tabs, its hoverboard and its free camera have no RAC3 counterpart yet; the README says
what each waits for.

The debug menu's code is in `src/_devtools/` and can be left out of the build entirely with `-DRAC3_DEVTOOLS=OFF`; the
profiler (`src/profiler/`) stays in the program, its zones one atomic load each while nothing records.

**Environment variables a player may use** (always honoured: `PLAYER_ENV` in `src/host/main.cpp`): `RAC3_ISO` (the disc
image's path), `RAC3_WINDOW`, `RAC3_FULLSCREEN`, `RAC3_VSYNC`, `RAC3_NO_AUDIO`, `RAC3_PIPELINE`,
`RAC3_SINK_THREAD`, `RAC3_RENDERER`, `RAC3_GRAPHICS_FILE`. `RAC3_HEADLESS` runs without a visible window for automated tests, and also allows the testing variables.
