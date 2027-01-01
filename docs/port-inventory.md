# Port inventory: rac1-native-game's player features in rac3-native

What rac1-native-game offers a player (its docs: settings.md, advanced.md, enhancements.md, audio.md, saves.md, input.md,
launcher.md, mods.md, movie-subtitles.md, roadmap.md, env-vars.md), whether rac3-native has it, what RAC3 needs that RAC1 did not,
and the order to port them in. (rac1's own port-inventory.md is a census of the disc's functions; RAC3's function census is the
generators' and the level units', [status.md](status.md). This page is the features'.)

Written for M17 (2026-11-09). The state column is rac3-native's at main after M17.

## The two kinds

rac1 keeps two kinds of settings apart ([settings.md](settings.md), rac1's settings.md "The pages"), and so does this page:

- **Global / presentation (G)**: the machine's settings. They change what the host shows, plays or opens (the picture, the
  window, the sound device, the input devices, the menus' extra rows, which movies are skipped at the start) and never the game's
  logic in a level. Kept in the preferences only (`~/.config/rac3-native/`), never in a save. Each is proved the rac1 way: with the
  default, EE memory every frame and the pictures the same as main's on the reference run and the tour; with the option on, what
  differs is listed.
- **Gameplay (P, per playthrough)**: they change how the game plays (the hero, the camera, the vendor, the pause rules). They need
  RAC3's game logic reversed and hooked (hook points in the generated units: a regeneration, then every level unit rebuilt at -j1,
  about 34 x 4-5 min), and rac1 keeps them with each save (`save<N>.pc`, rac1's saves.md). None is ported yet; RAC3 has several of
  them as the game's own options already (below).

Estimates are working days of one agent, the proofs included, on this machine's rules (one run at a time, level units at -j1).

## Summary

| | Have (before M17) | Ported in M17 | Missing, cheap (G) | Missing, medium / large | Not applicable to RAC3 |
|---|---|---|---|---|---|
| Display / Graphics | 18 of rac1's rows (all of Display but Renderer and Monitor; the lighting, AO, sun rays, particles) | Monitor, AO Intensity; **M18**: the Graphics switch + presets, Lighting Original, the other AO modes; **M23**: Renderer (Vulkan) | - | Surface Detail / water / grass | Overscan (removed in rac1) |
| Controls | the bindings page, Invert Look | **M21**: the mouse (Stick: look, sensitivity), the wheel, Next / Previous Weapon, the host's vibration (the DualSense's actuators as rumble); **M22**: the mouse's Direct mode (a hook point at cam0_turn: a regeneration) | - | Aim Sensitivity (needs an aim mode), the DualSense's triggers / light bar (rac1's own pulses) | - |
| Advanced (global) | - | Pause on Focus Loss, Intro Movies (ours); **M19**: Fades, Voice; Corrected Texts (the PAL data disc) | - | cut content | 1.02 Fixes / Gameplay (RAC1's later build) |
| Advanced (gameplay) | the game's own Quick Select pause, strafe, vibration switch, cutscene skip, buy-all-ammo vendor | - | - | Modern aiming | Movement RAC 3 (it is RAC3's), Buy All Ammo (RAC3's vendor has it) |
| Language | the game's text row (3 languages), Subtitles | the Text row's five languages, console.txt; **M19**: Voice apart from Text (and the movies' track) | - | - | Movie Subtitles (RAC3's movies have the game's own subtitles) |
| Sound | the 989snd mirror, stereo | **M20**: the Sound page: Mix (High Precision), Speakers (5.1 / 7.1) | - | - | - |
| Front end | the main menu's Options with our pages | the main menu's Advanced page; **M20**: its Sound page; our pages in the five languages | - | New Game: Original / Modern + graphics preset, the update check | - |
| Performance (rac1's performance.md) | the pipelined frame, the sink's thread, rac1's M8 / M9 items; **M23**: Vulkan | **M24**: the game's update ([performance.md](performance.md)): the host's work around it, the shadow-mesh skinning, the reference in SSE; **M25**: level 1's VU0 routines on a copy of VU0's registers (a build-time copy of the generated unit's), the records' skinning memo | - | rac1's direct world (the host deciding RAC3's tie / shrub / tfrag) and moby-only shadow run (with the skinning off the game's thread), the packet's kick off the game's thread, the culls / shadows / pose by hand, VU0 ops without flags (a regeneration), the GPU's stages | - |
| Distribution | setup.sh | - | - | launcher, mods, saves' .pc files, progress.json | - |

## Display and Graphics (rac1: Options > Display, Options > Graphics)

| rac1 row (file key) | rac3 | RAC3 needs differently | Kind | Estimate |
|---|---|---|---|---|
| Renderer (`renderer`): Vulkan, OpenGL | **M23** ([vulkan.md](vulkan.md)) | the Vulkan back end of rac1's renderer over RAC3's world renderer, lighting and particles, and RAC3's GS replica path (rac1 drew its 2D apart); `RAC3_RENDERER` also picks the MRP (batch or rac1's) | G | done |
| GPU (`gpu`, `gpu_uuid`) | yes ([settings.md](settings.md)) | the engine's `list_gpus` and `set_gpu_choice`; no restart popup: the row's help says it | G | done |
| Display Mode (`display`) | yes (M7) | - | G | - |
| Monitor (`monitor`, by name) | **M17** | GLFW's monitors by name, fullscreen on it / a window centred on it (rac1's `host_fullscreen_monitor`), its refresh for the pacing; not checkable headless | G | done |
| Window Size, V-Sync, Frame Rate Cap, Render Resolution, Aspect Ratio, Fit to Screen, HUD, Field of View, Level of Detail, Texture Detail | yes (M7, M8) | RAC3's widened view is a double run of the draw frame (settings.md) | G | - |
| Anti-Aliasing | yes (`fxaa`) | FXAA over the 3D's target after the last moby place ([settings.md](settings.md#anti-aliasing)) | G | written, to check with the game |
| Graphics: Original / Enhanced, Preset (Low / Medium / High) | **M18** | one switch over the M12-M14 rows, the presets' table (rac1's, the rows RAC3 has); keys `graphics`, `lighting_quality` and the old `lighting` (rac1's settings.md "Before the switch"); the rows hidden as empty rows (the game's list keeps its length) | G | done |
| Lighting, Shadow Strength, Shadow Distance, Dynamic Shadows, Secondary Lights, Sun Rays | yes (M12, M13) | RAC3's interiors table, zone lights | G | - |
| AO Intensity (`ao_intensity`) | **M17** | the occlusion's weight in rac3's composite (rac1 scales its modes' strength) | G | done |
| Ambient Occlusion: SSAO+, HBAO, GTAO, MXAO (and 1/2) | **M18** (SSAO, SSAO 1/2 since M12) | rac1's other AO passes in the view's space of rac3's post pass (lighting.md "The other occlusion modes"); rac1's values for the key (RAC3's old 2 read as 6) | G | done |
| Surface Detail | yes ([materials.md](materials.md)), off by default | the engine's `rac::look`; no level's lines written yet | G | the lines, by eye |
| Per-Pixel Lighting | yes, the mobys ([lighting.md](lighting.md#per-pixel-lighting)), off by default | normals worked out from the skinned positions; the world has none | G | the world's normals |
| Skins | yes, Ratchet's in the campaign ([skins.md](skins.md)), off by default, none shipped | one player; the multiplayer levels keep the original | G | the multiplayer's players, the fur |
| Water Reflections, Grass (the blades), the last frame's reflections | no (studied: [materials.md](materials.md)) | water planes, a pass over the ground | G | large |
| Ambient Particles | yes (M14) | - | G | - |
| Lighting: Original (the game's light with the effects) | **M18** | the sun off everywhere as M13's interiors | G | done |

## Controls (rac1: Options > Controls, input.md)

| rac1 | rac3 | RAC3 needs differently | Kind | Estimate |
|---|---|---|---|---|
| Device, the 15 bindings, Defaults, Invert Look | yes (M7) | - | G | - |
| Next Weapon / Previous Weapon (PC actions), the mouse wheel | **M21** | the quick select's two rings, put in hand as its release 0x41ab20 does, or the open ring's selection moved, between game frames ([input.md](input.md#the-wheel-and-the-weapon-actions)) | G (input; equips through the game's own code) | done |
| Mouse look, Mouse Sensitivity (Stick) | **M21** | the host's mouse (capture on a click, raw motion), rac1's Stick mode; Mouse Look off by default | G | done |
| Mouse Mode Direct | **M22** | the follow camera's `cam0_turn` 0x3e7668 a hook point (a regeneration), rac1's `advanced_mouse_camera` on RAC3's offsets ([input.md](input.md#direct-how-it-is-done)); the Controls page's Mouse Mode row, Stick by default | G | done |
| Aim Sensitivity | yes | the mouse while the Modern style aims, a factor of Mouse Sensitivity ([input.md](input.md#direct-how-it-is-done)) | G (input) | done |
| Vibration (on the host) | **M21** | the game's own motors (scePadSetActDirect) to rac1's `rumble.h` (kernel FF, XInput, a DualSense's report), Vibration Strength; the game's Vibration switch stays the game's | G | done |
| Adaptive Triggers, light bar | no | rac1's are its own pulses (RAC1 has no vibration); RAC3 would need its own events | G | medium |

## Advanced (rac1: advanced.md)

| rac1 row | Kind in rac1 | rac3 | RAC3 needs differently | Kind | Estimate |
|---|---|---|---|---|---|
| Quick Select: Pause | gameplay, per save | the game's own (Controls / Camera: Quick Select pause) | nothing | - | - |
| Aiming: Modern / Modern, No Zoom | gameplay, per save | no | RAC3's lock-strafe exists; the modern aim (L2 aims, R2 fires, the right stick turns the aim, shoulder view) hooks each weapon's firing code | P | large (weeks) |
| Movement: Strafing / RAC 3 | gameplay, per save | is the game itself | - | n/a | - |
| Fades: Fast / Original | a removed compromise, per save | **M19**: the Advanced page's Fades row (`fades`, rac1's key), global (the machine's, not a save's), default Original | RAC3's screen fade 0x402a10 (rac1's 0x1f9838; n + 2 vsyncs through sceGsSyncV 0x12c908) in every level unit and the boot module's: a hook point (`+main`, M19's regeneration) that runs it with its vsyncs not shown (`lib_gs_vsync_hidden`, `ee_thread_vsync(kind, false)`). settings.md "Fades" | G | done |
| Buy All Ammo | gameplay, per save | the game's own (rac1 copied it from RAC3) | - | n/a | - |
| Vibration, Adaptive Triggers | machine | see Controls | | G | |
| Skip Cutscenes: Always | gameplay, per save | the game's own START skips its scenes and movies (the reference run skips the new game's) | check every scene kind (planet arrivals, help desks) for a condition; likely nothing to do | P | small check (0.5 d) |
| Cut Content | global | no | RAC3's own cut content found first (a census of unreached classes and code: the level units' unconnected functions) | G (per item: P) | large, research |
| Corrected Texts | global | **yes** (Corrected Texts) | the PAL disc as a data disc: the corrections of the North American texts read from its front end banks at run time, an allow-list of numbers (language, id, the North American string's hash) from the phase 1 review (scratch/ct/PLAN.md: 1,749 differing strings classed; 324 corrections taken, the PAL release's wording, its titles and new texts left out, 74 multiplayer / online corrections kept for later); the records of the relocated tables pointed at the EE block 0xf2000..0xfc000, checked at the text lookup's hook and after each game frame (no regeneration) ([settings.md](settings.md#corrected-texts)) | G | done |
| 1.02 Fixes, 1.02 Gameplay | global | n/a | RAC1's later build; RAC3's PAL build is the only other one (its own changes not surveyed) | - | research |
| Game Speed | global (`game_speed`) | the Display page's last row, x1.20 to x0.50, x1.00 the default ([settings.md](settings.md#game-speed)) | the host gives the game fewer or more frames a second in play, the sound's mirror fills the gaps or leaves some vsyncs out | G | written, to check with the game |
| **Pause on Focus Loss** (ours; rac1 has none: its game goes on when minimised) | - | **M17** | the host's frame loop gives the game no frame while the window lacks the focus, as the debug menu's pause | G | done |
| **Intro Movies: Original / Skip** (ours; rac1's Skip Cutscenes covers its intro) | - | **M17** | the front end's own movies (logos, intro, the attract loop) ended at their first picture by the player's own skip | G | done |

## Language (rac1: Options > Language, settings.md "Language", "Voice")

| rac1 row | rac3 | RAC3 needs differently | Kind | Estimate |
|---|---|---|---|---|
| Text: English, French, German, Spanish, Italian (`console.txt`) | before M17 the game's row: English, French, Spanish (NTSC's cycle); **M17: the five**, console.txt | NTSC's code handles German (3) and Italian (5) everywhere (languages.md §6): the row's handler swapped for the PAL build's cycle; German / Italian at the start set after the boot (the NTSC console mapping leaves them out) | G | done |
| Voice: Same as Text, en, fr, de, es, it (`voice_language`) | **M19**: the Advanced page's Voice row | `asset_lookup_by_id` (level 1's 0x45b5a0, each level's copy, the boot module's 0x3a1630) a hook point (`+main`): the lookup by the voice language (the scenes' slots by `lang`, the voice lines by `lang'`), a line the voice lacks the text's; the movies' track (`movie_open_hyp`'s third argument). settings.md "Voice" | G | done |
| Japanese voice (Japanese data disc) | no | RAC3's Japanese disc not surveyed | G | large |
| Subtitles (`subtitles`) | the game's (pause > Audio / Visual; the main menu's row moved to its Advanced page in M17) | rac1 applies the preference to every game read (New Game, loads): RAC3's subtitle byte 0x143956 is in its save? (not checked) | G | small |
| Movie Subtitles (speech to text files) | n/a | RAC3's movies have the game's own subtitle tables (34 of 36, all five languages) | - | - |

## Sound (rac1: audio.md, settings.md "Sound")

| rac1 | rac3 | RAC3 needs differently | Kind | Estimate |
|---|---|---|---|---|
| The mirror (sound through loads) | yes | - | G | - |
| 5.1 / 7.1 (`audio_channels`) | **M20**: the Sound page's Speakers row (rac1 has them on its game's Mono / Stereo row) | RAC3's pans are azimuths as rac1's (the tour: every angle); the speech on the centre: the dialogue (group 2) and RAC3's announcer (group 6); the device in 6 / 8 channels. audio.md "Surround" | G | done |
| Mix: High Precision (`audio_mix`) | **M20**: the Sound page's Mix row | rac1's float path (`Voice::Run`, `Synth::Tick`, the float reverb, its limiter) as it is; RAC3's streams are synth voices, its group volumes and duckers act on the volumes both mixes read. audio.md "The high-precision mix" | G | done |
| `RAC1_MOVIE_VOLUME`, `_AUDIO_DEVICE`, `_AUDIO_PERIOD_MS`, `_AUDIO_PERIODS` | **M18**: `RAC3_MOVIE_VOLUME` (there, testing only before), `RAC3_AUDIO_DEVICE`, `RAC3_AUDIO_PERIOD_MS`, `RAC3_AUDIO_PERIODS` (new) kept in a player's window (main.cpp `PLAYER_ENV`) | the player's variables | G | done |

## Front end, saves, distribution

| rac1 | rac3 | RAC3 needs differently | Kind | Estimate |
|---|---|---|---|---|
| The pages in the main menu and the pause menu | yes (M7, M10); M17 adds Advanced to both | RAC3's main menu table cannot grow: our pages take the places of 16:9, Progressive Scan and (M17) Subtitles | G | - |
| New Game: Original / Modern, then the graphics preset | no | needs gameplay rows to choose (few apply to RAC3) and the Graphics switch | P | medium, after those |
| `save<N>.pc` (the gameplay rows per save) | yes: Fades and the control style (settings.md "Settings kept with each save") | beside the card's folder, by the engine's `rac::kept` | P | - |
| Update check (Updates page) | no | the repository's releases; a menu entry (no free slot in RAC3's main menu table) | G | medium |
| Launcher (Windows / Linux) | no | rac1's launcher retargeted (setup, discs, saves) | G | large |
| Mods (disc files folder, texture replacement, Mods menu) | no | the disc layer's resolver (designed for data discs), the MRP's texture hashes | G | large |
| progress.json (for the launcher) | no | RAC3's save summary | G | small, with the launcher |
| Multi-disc: PAL / Japanese data discs | the setup lists data discs | decision 14; PAL 50 Hz not a goal | G | medium per use (Corrected Texts, Voice) |

## Suggested order

1. **Done in M17** (cheap, global, provable): Pause on Focus Loss, Intro Movies, the Text row's five languages with console.txt, the
   Advanced page in the pause menu and the main menu, Monitor, AO Intensity.
2. **Done in M18**: Graphics: Original / Enhanced + presets, Lighting Original, the other AO modes, the sound's player variables.
3. **Done in M19** (one regeneration, every level unit rebuilt once): **Fades: Fast** as an option (default Original), **Voice** apart
   from Text (the hooks on the asset lookup and the screen fade; the movies' track).
4. **Done: Corrected Texts** from the PAL data disc (settings.md "Corrected Texts"; no regeneration).
   **Done in M20**: our pages' texts translated (the five languages, settings.md "Our pages' languages").
5. **Done in M20**: **Sound**: High Precision mix, 5.1 / 7.1 (the Sound page).
6. **Controls**: the mouse (stick mode first), Next / Previous Weapon, the host's vibration (M21); **Direct** mouse (M22, one regeneration:
   no other hook point was ready to share it: Corrected Texts' hook point (later used without a new one), Aim Sensitivity for an aim
   mode, Subtitles and the cutscene check need none).
7. **M24**: the game's update toward 60 FPS (performance.md, "What is left"). **M25**: the second draw frame weighed (rac1's moby-only
   shadow run saves nothing in RAC3 until the host decides the world and the skinning leaves the game's thread), level 1's VU0 routines
   on a copy of VU0's registers, the records' skinning memo. Next: the host's world decisions and the skinning from the poses off the
   game's thread (then the moby-only second run), the packet's kick off the game's thread, rac1's hand ports, the GPU's stages.
8. Gameplay rows (per save, New Game's modes): Modern aiming; cut content after a census. Then mods, the launcher, the update check.

Proofs of each port: [settings.md](settings.md) "Advanced (M17)", "Language (M17)" and the Graphics table.
