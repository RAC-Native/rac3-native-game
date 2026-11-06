# Ambient particles

rac1-native-game's ambient particles ([its docs/particles.md](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/particles.md)),
ported to RAC3 and adapted (M14): our own dust, ash, embers, fireflies, motes in the light, rain and snow in the air around the camera.
Purely visual. Code: `src/render/mrp_particles.{h,cpp}` (rac1's `src/game/render/mrp_particles.{h,cpp}`), the levels' lines
`src/render/mrp_particles.inc`, hooked into rac1's renderer as RAC3 has it (`src/render/mrp_world_renderer.cpp`).

> **Optional, off by default.** Options > Graphics > Ambient Particles (`ambient_particles` in `graphics_options.txt`, rac1's key):
> Off (the default), Low (half the particles), High. Off: nothing of it runs, the picture and the game's RAM are main's, byte for
> byte (the proofs below). On, it only draws: it reads the frame's view and lights and writes nothing to EE memory. Host code, outside
> `src/game/`; nothing regenerated. It does not need the Lighting row: it works with Lighting on Original too.

## What a level has

rac1 takes a level's lines from its light file (`particles <kind> <density> ...`, our art). RAC3 has no files: the lines are a table of
ours, `mrp_particles.inc`, `{level, kind, density, wind x, wind y, gust, the fog colour's share}` - level numbers and parameters only,
nothing from the disc - chosen by looking at each level (the survey's pictures, `scratch/m13/survey_orig.png`, and runs with the
particles on and off, `scratch/m14/`).

| Level | Particles | Why |
|---|---|---|
| 1 Veldin | dust (sand) on a wind with gusts, half the fog's colour | the desert |
| 2 Florana | motes (1.3), fireflies (0.6) | the forest's light under the trees |
| 8 Aquatos | dust (1.2), 70 % the water's colour | specks in the sea (the station is an interior: dust is not a kind that falls from the sky, so it stays) |
| 9 Tyhrranosis | dust (1.6) on a strong wind with gusts, a quarter the fog's colour | the sand storm (a darker speck reads against its haze: with most of the fog's colour it vanished in it) |
| 14 Koros | ash (1.0) | the dark, stormy planet |
| 17 the crash site | ash (0.7) | the wreck under a dusk sky |
| 18 Aridia | dust (1.2) on the wind | the desert (not reached by the warp's run: not seen) |
| 19 Qwark's hideout | fireflies (0.8) | the dark swamp |
| 28 Aquatos's sewers | dust (0.8), 70 % the fog's green | the sewers' air |

Left without: the interiors' levels with nothing in their air (3, 6, 21, 23, 24), the cities and arenas (4, 7, 10, 11, 12, 13, 16, 22),
Daxx (5: its start is daylight, the fireflies did not belong), the vid-comics (30 .. 36), the battle missions (20, 26, 29). A line in the
table adds some. `RAC3_PARTICLES_LINES="kind density [wx wy gust tint];..."` (testing) replaces the table's lines on every level.

## What is read from the game (not written by hand)

- **The light**: the zone's, as rac1's (`lighting_zone_light`, `mrp_lighting.cpp`: the hero's light sets 0x1f17c0, both lights'
  colours summed, blended by the hero's moby +0x3a; rac1's `mrp_lighting_zone_light`): the particles are as bright as the game lights
  the place; the motes brighter toward the game's sun (game_sun's direction), the fireflies brighter in the dark.
- **The air's colour and the fog**: the fog the frame draws with (0x1e7600 + 0x250 .. 0x258 the colour, + 0x228 / + 0x22c its near and
  far in units x 1024, + 0x238 / + 0x23c the GS FOG there, 255 none: set by 0x3fec2c from the level block's 0x1dfa64.., which 0x4252f0
  copies at the load, or from a zone's). A line's share of the fog's colour tints its colour (dust in a haze takes the haze's colour:
  Aquatos's blue, the sewers' green); the particles fade toward the fog's colour with their distance as the scene does.
- **Indoors**: what falls from the sky (ash, rain, snow) is not drawn in the interiors' table's places (`mrp_interiors.inc`, M13's
  `interior_here`), faded over 18 frames as the lighting's sun.
- **The time**: the game's frame counter 0x1df9c8 / 60 s: the same in every run of a test; the pause menu shows a stored frame.
- **No terrain, no particles**: a frame whose scene has no tfrag (the flight through space at level 8's arrival, a scene of mobys
  alone) draws none (the first try drew Aquatos's dust among the stars).

## How it is drawn (what differs from rac1)

rac1 projects the particles with its GL view-projection and samples a copy of its depth buffer. RAC3's renderer draws what the VU
programs would, in their screen coordinates (projection 0, [lighting.md](lighting.md#how-it-is-drawn-what-differs-from-rac1)), so a
particle goes the way the world's vertices go:

- its world point into the view (the camera's rotation 0x1e2900, its position 0x1e2a40), the GS pixel by the frame's screen scales
  (X = offx + Fx x / z, Fx Fy from the frame's first moby record: `lighting_set_depth`, now also called for a frame with particles
  when the lighting is off), the target's pixel less the XYOFFSET, its NDC as the replica's (the target's GS size, its horizontal
  scale, projection 0's NDC scale of the widened view), its depth the GS Z = A + B / w as the shared depth's window depth 1 - Z s;
- soft against the scene: the 3D's depth (a renderbuffer) blitted into a texture, the scene's view depth from it (w = B / (Z - A)),
  each fragment faded over the kind's soft distance in front of it and hidden behind it;
- one draw per line (the GPU makes each particle from its index: no buffers), after the frame's last moby place and the lighting's
  post pass, before the effects and the 2D; the target's alpha kept (the GS's blending reads it); **inside the 3D's scissor box**:
  drawn over the whole target, the specks left in its rows past the frame (which the game never clears) came back in the pause menu's
  stored frame on another level (level 4: the GS -> EE read back of the frame, MB 7, and its bottom rows) - with the box kept, level 4
  is main's RAM and picture with the particles on.

The kinds are rac1's (counts, volumes, speeds, sizes, colours, glows) as they are.

## Proofs (2026-11-06)

Headless, `scratch/m14/proof.sh` (mbcmp.py the RAM, cmp.py the pictures) against main's (`scratch/m12/base_*`, main's defaults):

- **Defaults** (Off): the reference run to 4000, 3,978 frames, 0 differ, the pictures at 3000 / 3500 / 4000: 0 pixels; levels 2, 3, 8,
  20 (the warp at 3100, to 4600): 4,571 .. 4,572 frames, 0 differ, the pictures at 4400: 0 pixels; the tour to 20,000: 19,501 frames,
  0 differ, its 8 pictures: 0 pixels.
- **High**, RAM against main's: the reference run 0 differ; the tour 19,501 frames, 0 differ (12,539 frames with particles); levels 3,
  8, 20: 0 differ; level 2 from frame 3803 MBs 6 and 7 alone (796 frames): the picture the game reads back from the GS
  (0x6cca81..0x744046), M12's class. Level 4 (no line; level 1's particles before the warp): 0 differ, the pause menu's picture 0
  pixels, once the drawing kept the scissor box (above).
- **The page**: a headless pad script (`scratch/m14/page_pads.sh`) scrolled the in-game Graphics page to Ambient Particles (19 rows),
  stepped it to High and closed the menu: the particles drawn at once (`scratch/m14/page_strip.png`).
- **The pictures**: `scratch/m14/pics_m14.png` (Off | High, crops at 960 x 720: levels 1, 2, 8, 9, 17, 28). Faint, as rac1's: specks of
  sand on Veldin, motes under Florana's trees, Aquatos's blue specks, Tyhrranosis's darker grains in its haze, the crash site's ash,
  green specks in the sewers. The reference run at 3500: 5,813 pixels differ.
- **Cost**: the particles' CPU 0.075 .. 0.10 ms a frame (one or two draws, 2,600 .. 3,450 particles); the drawing thread's "display"
  3.36 ms a frame on the reference run's level frames both Off and High (`RAC3_FRAME_PROF`, 11 samples, load about 2 on 24 cores). The
  GPU's time was not measured (no timer queries). Peak RSS 0.67 .. 1.0 GB a run.

## Not ported

- rac1's **sky grid** (the collision seen from above: no rain, snow or ash under a roof) and **lava sources** (particles rising from
  the collision's lava faces): RAC3's collision is not read yet. Ash and the other kinds are kept out of whole interiors only (the
  table); no level of the table has rain or snow.
- The **rain's splashes** (a screen pass over the ground: no RAC3 level rains in the table) and hiding the **game's own rain / snow**
  (rac1's Batalia / Hoven: none seen in RAC3's levels).
- The debug menu's Particles tab and the profiler stage.

## Testing

`RAC3_PARTICLES=0|1|2` (over the row), `RAC3_PARTICLES_LINES` (above), `RAC3_PARTICLES_TRACE=1` (every 120 game frames: the draws, the
particles, the light, the interior, the fog, the target and the depth mapping), `RAC3_PARTICLES_FOG=0` (no fog on them).
