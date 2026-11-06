# Lighting

rac1-native-game's modern lighting ([its docs/lighting.md](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/lighting.md)),
ported to RAC3 and adapted (M12): the sun's cascaded shadow maps, the world relit by the sun, the game's point lights' cube shadows,
the ambient occlusion and the sun's rays. Code: `src/render/mrp_lighting.{h,cpp}` (rac1's `src/game/render/mrp_lighting.{h,cpp}` and
its shader snippets), hooked into rac1's renderer as RAC3 has it (`src/render/mrp_world_renderer.cpp`, `mrp_moby_renderer.cpp`).

> **Optional, off by default.** With Options > Graphics > Lighting on Original (the default) nothing of it runs and the renderer binds
> its original programs: the picture and the game's RAM are the same as before M12, byte for byte (the proofs below). It only reads the
> game's memory, never writes it: with everything on, EE memory is the same at every frame as with everything off. Host code, outside
> `src/game/`; nothing regenerated.

## The rows

On the in-game Graphics page (Pause > Options > Graphics, and the main menu's Options) after Texture Detail, and in
`graphics_options.txt` (rac1's keys). Each is off / Original by default.

| Row (file key) | Values | Default | What |
|---|---|---|---|
| Lighting (`lighting`) | Original, Low, Medium, High | Original | the sun's three cascades at 1024 / 2048 / 4096 texels (High: the near one at 4096, the far two at 2048 in a corner of their layer, rac1's); the world and the mobys relit by the sun |
| Shadow Strength (`shadow_strength`) | 50 .. 100 % | 70 % | the share of the key light a shadow hides (rac1's) |
| Shadow Distance (`shadow_distance`) | Low, Medium, High, Maximum | Maximum | how far the mobys cast into the sun's shadows: 40 / 80 / 140 units, or as far as the cascades reach |
| Dynamic Shadows (`dynamic_shadows`) | Off, On | Off | the game's point lights' cube shadows (the nearest 4 within the middle cascade's reach) |
| Secondary Lights (`secondary_lights`) | Off, Game's, All | Off | the game's 8 dynamic point lights per pixel (below: their term is in the vertex colours already; what changes is where their cube shadow hides them). All: the same (no RAC3 data for rac1's automatic emitters and lights placed by hand) |
| Ambient Occlusion (`ambient_occlusion`) | Off, SSAO, SSAO 1/2 | Off | a depth-only SSAO (12 taps), at the 3D's resolution or half of it |
| Sun Rays (`sun_rays_quality`) | Off, Low, Medium, High | Off | rac1's shafts of light from the sky's openings toward the sun |

All but Lighting act only with Lighting not Original. Testing overrides (environment, over the rows): `RAC3_LIGHTING`,
`RAC3_SHADOW_STRENGTH`, `RAC3_SHADOW_DISTANCE`, `RAC3_POINT_SHADOWS`, `RAC3_SECONDARY_LIGHTS`, `RAC3_AO`, `RAC3_SUN_RAYS`;
`RAC3_SUN_DIR=x,y,z` turns the sun (world, z up; a weight of 1 where the game has none); `RAC3_SUN_TRACE=1` prints the hero's light
sets and the level's sets when they change; `RAC3_SHADOW_DEBUG` 1 the cascades as tints, 2 the sun's visibility, 3 the point lights'
term, 4 the world point as a 4-unit grid, 5 the distance to the camera (grey, 64 units white), 6 the drawing program per pixel
(red the GS streams, green tfrag, blue shrub, yellow tie, magenta the mobys); `RAC3_LIT_PROBE=1` prints the frame's depth mapping,
screen scales and lights.

## RAC3's light data

Read on the game's thread at each draw frame's end with the view (`render_view.h` `LightSnap`, taken by `render_view_snapshot`, carried
with the frame it drew), never written. Level 1's addresses (the level map's for the others); rac1's in brackets.

| What | Where | Found by |
|---|---|---|
| 16 directional light sets, 0x40 each: colour 1 (w the back-light factor), direction 1 (the light's travel), colour 2, direction 2 | 0x1f17c0 (0x17fec0) | the moby draw loop 0x43ea78 sends 0x50 qwords from it to the scratchpad's 0x2000 (`src/game/ovl/moby_draw.cpp`) |
| the 8 dynamic point lights, 0x20 each: colour, position at +0x10, radius at +0x1c; in use when the position's first doubleword is not 0 | 0x1f1bc0 (0x1802c0) | the same transfer's last 0x10 qwords; the draw loop packs the ones in use (+0x10 non-zero); the world's lighting 0x4aec50 (tfrag) and 0x4a3d80 (shrub) read them too |
| the light sets a moby uses: set A, set B, their blend / 256 | moby +0x38, +0x39, +0x3a (the same) | the draw loop's `ld s8 + 0x38` (0x43f260: low nibble A, bits 8..11 B, bits 16..23 the blend) |
| the hero's moby | *(0x1a71a0) (*(0x15ffd8)) | the player block 0x1a4be0 + 0x25c0 (the debug menu's HERO_MOBY) |
| the zones' point lights (not used) | *(0x1dfef0) of them at *(0x1dfef4) + 0x800, 0x10 each | read at the level's load (0x4252f0); only the draw loop uses them (0x440330, the mobys of a cell of the zones' grid); their radius halfword reads 0 on levels 3 and 8, so they are not used (`RAC3_LIT_PROBE` prints them) |

Level 1 (Veldin) at the start: the hero lit with set 0; set 0's first light colour (0.96, 0.96, 0.81) from (0.707, 0, 0.707) toward it
(45 degrees above the horizon), its second (0.30, 0.28, 0.22) from (-0.84, 0, 0.54); sets 1, 2 and 13 for other places.

## The sun

rac1's `set_sun` / `game_sun` / `fit_cascades` as they are: of a set's two lights the brightest coming from above (z >= 0.2 of the
direction toward it), its weight its share of the set's brightest; set 0's direction and key light whenever set 0 has a sun, the weight
the hero's sets' (blended by +0x3a); turned at most 1 degree a frame, its weight faded 1 / 30 a frame; no sun where the zone's light
comes from below. Three cascades at 18 / 60 / 220 units, each slice's bounding sphere in an orthographic box snapped to its texels,
reaching 400 units toward the sun. What rac1 adds from its level files (the level's own sun, interiors, lights placed by hand,
emissive surfaces, materials, particles) has no RAC3 files yet.

## How it is drawn (what differs from rac1)

rac1 draws the world from its resident assets in its own GL projection; RAC3's renderer draws what the VU programs would, in their
screen coordinates (projection 0: the VU's screen point taken to the host's projection). So the lighting's world point is taken back
from the VU's output:

- **The screen point**: the view's x / z and y / z from the vertex's XYZ (12.4) minus the screen's centre (0x1e77a0: 2048, 2048) over
  the screen's scales Fx, Fy. Those come from a moby record of the frame (the rows' columns are the moby's axes in the projection's
  frame: Fx = |numerator| |column 0| / |column 3|): on level 1, 412.88 and 432.86 GS pixels, that is the tangents 0.620 / 0.480 over
  half extents of 256 x 208 (the 3D's 416 rows, not the frame's 448 or the target's 512: the first try took the target's rows and put
  the world 20 % off vertically).
- **The view depth**: the VU's w where it is the view's (tfrag A's compute program, the mobys' |P3|); for the GS streams of the
  clipping programs, shrub A and tie A (whose w is in their own scale: a tie's origin had w 7914) the GS Z's, Z = A + B / w, shared by
  every program since their pictures meet in one Z buffer. A and B come from the same moby record (the projection's z row
  P2 = alpha w + beta, Z = off + num P2 / w): on level 1 Z = -480 + 401,114 / w, which the streams' own Z against their Q confirm
  (Z = 2^24 Q - 480, Q = |num| / w).
- **The world point**: the camera's position plus its rotation's axes times (x w, y w, w) (`render_view.h`), interpolated as w times
  the point and 1 / w (noperspective, the GS's way) and divided per pixel. Checked with `RAC3_SHADOW_DEBUG=5`: Ratchet 5.0 units from the
  camera at the reference run's 3500 (the camera 2 units above and 5 behind him), the ground at his feet 3.4 .. 4.7, the cliffs 52.
- **The lit programs**: each of the world renderer's programs (the GS streams, tfrag, shrub, tie, the mobys; with and without the early
  fragment tests) has a lit variant, `MRP_LIT` defined and the lighting's GLSL spliced in (`kLitVs`, `kLitFs`): the original programs'
  source after the preprocessor is the text it was. The lit variants are bound for the world's and the mobys' places of a lit frame; the
  sky and the effects keep the original ones.
- **The shadow pass**: at the frame's first world place, before anything of it is drawn, every world and moby run of the frame's scene
  (the scene's passes 0..3, the GS states as the ranges' writes make them; consecutive runs casting whole - their alpha test off or
  unable to fail - in one batch, the others by their state) drawn again into each cascade,
  depth only (`uShPass` 1: the same vertex into the light's clip space), the alpha test's cut-outs discarded, a state that writes no Z
  or tests none left out, depth clamped toward the sun (rac1's cut plane), a polygon offset. No static cache and no casters outside the
  view (rac1's `mrp_world_static` capsules and caches are not ported): what the frame draws casts, every frame.
- **The receivers** (rac1's `sh_prepare` / `sh_apply`, SH_POINTS): the face's normal from the world point's derivatives, the first
  cascade that holds the point (a normal-offset bias, a band blended with the next), 3 x 3 PCF; then the vertex colour, before the GS's
  texture function: `c + w (K(n, sun) v - K(n, key))`, K the key light's term (`128 / 255 colour max(n.l, k n.l)`), v the visibility
  with the strength applied, w the sun's weight. The mobys get the same: their colours are the EE skinning's, lit already (rac1's mobys
  are lit on its GPU and mix the colour with and without the key light, SH_SPLIT; RAC3's skinning stays the game's, M5).
- **Shadow Distance**: a moby whose origin's view depth (its record's T.w) is past the distance casts nothing (rac1: per part).
- **Point lights** (Secondary Lights): the game's dynamic lights are already in the world's and the mobys' vertex colours (0x4aec50,
  0x4a3d80, the draw loop). rac1 holds the world's colours while one is lit (`mrp_lighting_points_freeze`); RAC3's colours come lit
  through the chain each frame, so the shader takes the light's per-pixel term (rac1's: colour x 0.5 x max(n.l, 0) x (1 - d / r)) off
  only where its cube shadow hides it. Without Dynamic Shadows the row changes nothing. The cubes: 512 texels a face, the world and the
  mobys cast (rac1's 4-tap lookup and its depth reference).
- **The post pass** (Ambient Occlusion, Sun Rays): after the frame's last moby place, on the 3D's render target (its colour and depth
  copied: the depth is a renderbuffer, blitted into a texture), before the effects and the 2D; the target's alpha kept (the GS's
  blending reads it). The occlusion: 12 taps on a disc in the view (2.5 units, wider far away, at most 12 % of the view's height), each
  occluding by its direction to the face's normal past a bias, faded to the reach and past 120 units, blurred 3 x 3 by depth, applied at
  75 % (rac1's AO Intensity default). The rays: rac1's steps (a quarter of the target; 24 / 32 / 48 taps; gain 3.5 / 5 / 7 times the
  sun's weight; a soft limit of 0.28 / 0.36 / 0.45 as a screen blend) on a mask of the sky's texels (depth 1) near the sun's place,
  half tinted by the key light; only with the sun in front of the camera (rac1's measure of the sky at the view's edge is not ported).

## Proofs (2026-11-06)

Headless, `scratch/m12/` (ref.sh, tour.sh, lv.sh, batch.sh; cmp.py the pictures, m10/hcmp.sh the RAM hashes; the baselines from main
5ae238b's binary built just before):

- **Defaults** against main: the reference run to 4000, EE RAM hashed every frame: 3,999 frames, 0 differ; the pictures at 3000 / 3500
  / 4000: 0 pixels. The tour to 20,000: 19,993 frames, 0 differ; its pictures at 4500 .. 18,000 (8): 0 pixels. Levels 2, 3, 8, 20 (the
  warp at 3100, to 4600): 4,600 frames each, 0 differ; the pictures at 4400: 0 pixels.
- **Lighting on, RAM** (against main's, `scratch/m12/mbcmp.py`: per frame the MBs whose hash differs): the reference run with Low,
  Medium, High, and High with every other row on: 3,978 frames, 0 differ each. The tour to 20,000 with everything on: 19,500 frames,
  0 differ. Level 8 (Medium; everything on): 0 differ. Levels 2 and 3: from frame 3803 the hashes of MBs 6 and 7 alone differ (796
  frames), level 20 from 3515 MB 7 (1,081 frames): the picture the game reads back from the GS into EE memory (0x6cca81..0x744046, the
  status's M10 note: the frame copied as CT24 tiles), which holds the lit pixels; every other MB the same at every frame, the game's
  course unchanged. The same class of difference as the batch MRP against rac1's renderer and the widened view's read backs
  (settings.md "Another picture read back": giving the read back the original picture was tried in M11 and is not exact).
- **The pictures** (`scratch/m12/pic_*.png`, the montages; 960 x 720, the reference run's 3500): level 1 Original against Low / Medium
  / High: 126,696 / 126,431 / 127,903 pixels differ (at most by 82 .. 85, the mean 70.8 -> 69.0 / 68.9 / 68.8): the same shadows at the
  three resolutions, sharper from Low to High. Ratchet's shadow falls to his left on the sand, attached at his feet; the rocks' and the
  crates' shadows the same way; the rocks' and cliffs' faces turned from the sun lose the key light's term (rac1's relighting), the
  ones toward it keep their colour (the sun is where the game's key light is). Shadow Strength 100 darker shadows; Shadow Distance Low
  (40 units) drops the far robots' shadows; SSAO darkens the creases (Ratchet's feet, the rocks' bases, the cliff's corners: at most 11
  of 255); the sun's rays need the sun in view (level 1's is behind the camera at the start: tested with `RAC3_SUN_DIR=0,1,0.4`, shafts
  through the sky's gaps, `scratch/m12/rays3/shot_3500.png`). The page: `scratch/m12/page12/strip.png`.
- **Other levels** (Original against Medium and High with every row, at 3700 .. 4400 after the warp, `scratch/m12/pic2_l*.png`,
  `pic_l8.png`): level 2 (the forest) the foliage and the platform shaded, looks as rac1 intends outdoors; level 3 (a hall) and level 8
  (an underwater station) are interiors lit by a key light from above: the roof's shadow covers the floor and the walls lose the key
  light's term (level 8's pillars turn greener, its mean 42.9 -> 39.5) - rac1 marks such places interiors in its level files (the sun
  off there), RAC3 has none yet: **these look wrong**. Level 20's run stays in its battle missions' menu (no 3D to compare). The tour
  (14,039 lit frames): shadows of the mobys and the terrain from above at 12,000, the end's cutscene at 18,000.
- **Cost** (the machine near idle, load about 2 on 24 cores, GPU idle; `RAC3_FRAME_PROF`, the reference run's level frames, ms a frame,
  the drawing thread's "display" and the world renderer's CPU): Original 3.7 / 2.9; Low 9.9 / 9.1 and High 10.5 / 9.8 before the
  casters were batched by their alpha (a run whose alpha test cannot fail cast with the solid ones: 4.8 -> 1.2 thousand caster batches
  a frame), High after 6.5 / 5.7; High with SSAO and Sun Rays Medium 12.1 / 11.5 (before the batching). The GPU's time was not
  measured (no timer queries). Peak RSS 0.72 .. 1.05 GB a run.

## Not done / not verified

- rac1's GPU skinning and its "original lighting" in the vertex shader (the mobys' colour with and without the key light): RAC3's
  mobys are relit like the world, from their lit colours.
- The static shadow cache and the casters outside the view; the covered views' probe; interiors; the level files (the level's own
  sun, lights placed by hand, emissive surfaces, materials); the automatic emitters; the point lights' screen tiles (32 lights at most
  are walked per pixel; the game has 8).
- The drop shadows: rac1 hides the game's with the lighting on; RAC3's (0x437b48 / 0x4a0830) are still drawn. None showed on level
  1's reference frames.
- The game's dynamic point lights per pixel and their cube shadows were never lit in the runs made (level 1's reference run and tour:
  no slot in use at the frames sampled; `[lighting] ... with point lights per pixel` counts them): the path is built and compiles,
  not seen working.
- "Looks right" is judged against rac1's intent, not the PS2 (the PS2 has none of it).
