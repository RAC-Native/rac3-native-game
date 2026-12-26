# Lighting

rac1-native-game's modern lighting ([its docs/lighting.md](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/lighting.md)),
ported to RAC3 and adapted (M12): the sun's cascaded shadow maps, the world relit by the sun, the game's point lights' cube shadows,
the ambient occlusion and the sun's rays. Code: `src/render/mrp_lighting.{h,cpp}` (rac1's `src/game/render/mrp_lighting.{h,cpp}` and
its shader snippets), hooked into rac1's renderer as RAC3 has it (`src/render/mrp_world_renderer.cpp`, `mrp_moby_renderer.cpp`).

> **Optional, off by default.** With Options > Graphics > Graphics on Original (the default; M18, rac1's switch: before it, Lighting
> on Original) nothing of it runs and the renderer binds
> its original programs: the picture and the game's RAM are the same as before M12, byte for byte (the proofs below). It only reads the
> game's memory, never writes it: with everything on, EE memory is the same at every frame as with everything off. Host code, outside
> `src/game/`; nothing regenerated.

## The rows

On the in-game Graphics page (Pause > Options > Graphics, and the main menu's Options) after Graphics and Preset (M18), and in
`graphics_options.txt` (rac1's keys). They act only with Graphics: Enhanced (M18; [settings.md](settings.md#graphics-original--enhanced-and-the-presets-m18));
their defaults are rac1's preset High, what Enhanced first shows.

| Row (file key) | Values | Default | What |
|---|---|---|---|
| Lighting (`lighting_quality`; the old `lighting` read for files before M18) | Low, Medium, High, Original | High | the sun's three cascades at 1024 / 2048 / 4096 texels (High: the near one at 4096, the far two at 2048 in a corner of their layer, rac1's); the world and the mobys relit by the sun. Original (M18, rac1's Lighting Original): the game's own light, the sun off everywhere as in an interior (no sun's shadows, no point lights' shadows, no rays), the other rows on top |
| Shadow Strength (`shadow_strength`) | 50 .. 100 % | 70 % | the share of the key light a shadow hides (rac1's) |
| Shadow Distance (`shadow_distance`) | Low, Medium, High, Maximum | Maximum | how far the mobys cast into the sun's shadows: 40 / 80 / 140 units, or as far as the cascades reach |
| Dynamic Shadows (`dynamic_shadows`) | Off, On | On | the game's point lights' cube shadows (the nearest 4 within the middle cascade's reach) |
| Secondary Lights (`secondary_lights`) | Off, Game's, All | All | the game's 8 dynamic point lights per pixel (below: their term is in the vertex colours already; what changes is where their cube shadow hides them). All: besides, the level's zone lights, added (their place and colour the game's data, their reach ours: [Point lights](#point-lights-m13)) |
| Ambient Occlusion (`ambient_occlusion`, rac1's values 0..10) | Off, SSAO, SSAO+, HBAO, GTAO, GTAO 1/2, SSAO 1/2, SSAO+ 1/2, HBAO 1/2, MXAO, MXAO 1/2 | MXAO | M12's depth-only SSAO (12 taps); M18 rac1's other modes ([below](#the-other-occlusion-modes-m18)); the 1/2 ones at half the 3D's resolution. RAC3's files before M18 had 2 for SSAO 1/2: read as 6 |
| Sun Rays (`sun_rays_quality`) | Off, Low, Medium, High | Low | rac1's shafts of light from the sky's openings toward the sun |
| Surface Detail (`surface_detail`) | Off, On | Off | the materials the level's light file names ([materials.md](materials.md)) |
| Per-Pixel Lighting (`pixel_lighting`) | Off, On | Off | the light on the models' smooth normals ([below](#per-pixel-lighting)) |

Testing overrides (environment, over the rows as they act: with Graphics Original all off): `RAC3_LIGHTING` (0 off, 1..3 Low..High),
`RAC3_LIGHTING_SUN` (0: Lighting Original's sun off), `RAC3_AO` (rac1's values, M18: 2 is SSAO+ now, 6 SSAO 1/2),
`RAC3_SHADOW_STRENGTH`, `RAC3_SHADOW_DISTANCE`, `RAC3_POINT_SHADOWS`, `RAC3_SECONDARY_LIGHTS`, `RAC3_AO`, `RAC3_AO_INTENSITY` (M17), `RAC3_SUN_RAYS`;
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
| the zones' point lights (Secondary Lights All only) | *(0x1dfef0) of them at *(0x1dfef4) + 0x800, 0x10 each: x y z r unsigned halfwords / 64, colour r g b a halfwords / 4096 | read at the level's load (0x4252f0, the level's block +0x80); only the draw loop uses them (0x440330, the mobys of a cell of the zones' grid); r is 0 on every level, so the game never lights with them ([Point lights](#point-lights-m13)) |

Level 1 (Veldin) at the start: the hero lit with set 0; set 0's first light colour (0.96, 0.96, 0.81) from (0.707, 0, 0.707) toward it
(45 degrees above the horizon), its second (0.30, 0.28, 0.22) from (-0.84, 0, 0.54); sets 1, 2 and 13 for other places.

## The sun

rac1's `set_sun` / `game_sun` / `fit_cascades` as they are: of a set's two lights the brightest coming from above (z >= 0.2 of the
direction toward it), its weight its share of the set's brightest; set 0's direction and key light whenever set 0 has a sun, the weight
the hero's sets' (blended by +0x3a); turned at most 1 degree a frame, its weight faded 1 / 30 a frame; no sun where the zone's light
comes from below. Three cascades at 18 / 60 / 220 units, each slice's bounding sphere in an orthographic box snapped to its texels,
reaching 400 units toward the sun. Of what rac1 adds from its level files, RAC3 reads the level's own sun, the
lights placed by hand, the interiors (below) and the surfaces' materials and glow ([materials.md](materials.md)); lights on objects and
particles not yet.

## The level's light file

`data/lights/levelNN.txt`, rac1's format, read by the engine's `rac::look` when the level changes (`look_ensure` in
`src/render/mrp_lighting.cpp`; `RAC3_LIGHTS_DIR`: another folder). Our numbers only, nothing from the disc. What RAC3 draws of it:

| line | what |
|---|---|
| `light x y z  r g b  intensity radius flicker on` | a lamp placed by hand, with Secondary Lights All, beside the zone lights |
| `sun <azimuth> <elevation>` | the sun's direction (degrees), where the game has a sun |
| `sun_rays off`, `sun_rays_strength <0..2>` | the sun's rays on this level |
| `interior x0 y0 z0 x1 y1 z1`, `interior_set <n>` | the interiors (below): a box around the camera, or the hero's light set |
| `material ...`, `emissive ...` | a texture drawn as a material, or glowing: [materials.md](materials.md). An armor's go into `classes.txt`, read on every level |

The others of rac1's (lights on objects, particles) are read and counted in the log, not drawn yet. A
mod's `look/levelNN.txt` is a layer over the file, with the changed lines only ([mods.md](mods.md)). With Graphics: Original none of
it is seen. The files ship with the game: a package must have `data/lights` beside the program.

## Interiors (M13)

rac1's choice, not the game's: a hall, a ship's hold or a station is lit by its zone's key light coming from above, so the sun's shadow
of the roof covers the floor and the relighting takes the key light off the walls (level 3's floor went dark, level 8's pillars
green). In an interior the sun is off - its weight faded to 0 over 18 frames (rac1's `kInteriorFade`, about 0.3 s), at once on a new
level - and the picture is the original's lighting, with the point lights and the occlusion on top. Code: `interior_here` in
`src/render/mrp_lighting.cpp`, the places `data/lights/levelNN.txt`.

**Which places.** rac1 marks them in its level files (`interior` boxes around the camera, `interior_set` light sets). The survey
(below) found nothing in the game's data that says "indoors", so the places are our choice, in the level's light file: a box larger than
the level for the whole of it, or the hero's light set (moby +0x38). `RAC3_INTERIORS=0` (testing) turns them off.

| Level | Mark | Why |
|---|---|---|
| 3 | whole | the Starship Phoenix's halls (the floor under the ceiling's shadow) |
| 6 | whole | the Phoenix again, at the assault |
| 8 | whole | Aquatos's station under the sea (the pillars turned green) |
| 10 | light set 1 | the covered hall at the start (the hero lit with set 1 there) |
| 21 | whole | its halls |
| 23 | whole | the Phoenix's bar |
| 24 | whole | the museum's rooms |
| 28 | whole | Aquatos's sewers |

**The survey** (2026-11-06, `scratch/m13/survey.sh`, `summ.py`, `dark.py`, `sheet.py`): every story level reached by the warp at 3100,
Original and Medium, pictures at 3500 .. 4500, `RAC3_SUN_TRACE` (now printed at each level change too: the light sets, the sun's lens
flare, the zone lights). Candidates for data: the light sets (an interior's key light comes from 30 .. 60 degrees above, as outdoors:
level 3's set 0 at 60, level 2's forest at 30, level 1 at 45); the lens flare's moby (0x1e2f40, its state 0x1e2f44: a sun in the sky)
is there on levels 1, 2, 5, 16 and 26 only, and outdoor levels without it (Marcadia 4, 9, 11, 12, 14, 17) would lose their shadows;
the level block's first fields (0x4252f0: the background colour 0x1e785c, the fog 0x1dfa64.., and 0x1dfcd0, which turned out to be a
start position copied to the player, not a sun); the env transitions (0x1dfef8 spheres at 0x1f05c0, records at 0x1f07c0 with the hero's
two light sets at +0x48 / +0x4c and the fog's values: they blend the zones, they do not say indoors). None separates the halls from the
open air, so the table is judged by eye: the levels where Medium darkened the most (`dark.py`: pixels darkened by more than 12, 13 ..
45 %) were looked at side by side with the Original. Kept outdoors: 4 (Marcadia), 13 (the studio's street: the buildings' shadows read
right), 27 (an open-topped corridor), the vid-comics 30 .. 36 (their key light (-1, 1, -1), not normalised; barely changed). Not
reached by the warp's run: 15, 18, 20 (the battle missions' menu), 25. Other closed places of outdoor levels: to add to the table when
seen.


## Point lights (M13)

Read-only reversing of where RAC3's point lights come from (level 1's code; the other levels' copies by the level map):

- **The dynamic lights** (0x1f1bc0, the 8 slots the draw loop and the world's lighting read): added by `light_add` 0x421f08 (a0 the
  position, f14..f16 the colour, f13 into +0xc, f12 the radius into +0x1c; a free request of 0x1f1cc0's eight, 0x30 each, its state
  +0x10 = 1); each frame 0x422048 walks the requests and, for a new one or one moved or grown by more than a unit, relights the world's
  colours through 0x4221e0 (tfrag 0x4b4578, shrub 0x4a4330, tie 0x4af350), the state then 2. Ten of level 1's functions call it, all in
  the mobys' code (0x300820, 0x3098f8, 0x317fb8, 0x322a80, 0x36d5a0, 0x373990, 0x376b88 twice, 0x3805b0, 0x390208, 0x398e58). The
  layout is the one M12 reads, so Game's needs no change; a census of the slots (`[lighting] frames .. with a dynamic light's slot in
  use`, the raw slots whatever their radius; the first ones printed with `RAC3_SUN_TRACE`) found **none in use** in the tour to 20,000
  (14,039 lit frames, the fights included) nor at the starts of levels 3, 8, 10, 24: the classes that call it were not met. So the
  path is still not seen lit by the game.
- **The zone lights** (*(0x1dfef0) at *(0x1dfef4) + 0x800: the level block's +0x80 entry, copied at the load with 0x800 bytes of cell
  masks before them): the draw loop (0x440330, a moby with +0x7e & 1) loads x y z r as halfwords zero-extended (`pextlh` with zero),
  `psllw 6`, `itof12`: units / 64; the colour by `itof12` alone: / 4096; a light is out when d^2 - r^2 > 0. Their radius is **0 in
  every level's data** (the survey's traces, levels 2 .. 36: 0 to 8 lights a level, positions and colours plausible - level 3's six
  along its hall, (0.74, 0.71, 0.44) beside the hero's start -, r always 0), so the game itself never lights a moby with them. M12 read
  the halfwords signed (wrong past 512 units); now unsigned, as the draw loop.
- **What Secondary Lights does with them**: Game's, the dynamic lights as M12 (no data change). **All** adds the zone lights (rac1's
  All adds its automatic emitters and its lights placed by hand: ours are these), their place and colour the game's, their reach ours
  (10 units, `kZoneRadius`; `RAC3_ZONE_RADIUS` for testing), added to the picture as rac1's lights not in the vertex colours (colour x
  0.5 x n.l x (1 - d / r)); with Dynamic Shadows the nearest four cast cube shadows, cast by the mobys alone (rac1's rule for its
  lights placed by hand). Level 3 (`scratch/m13/za_3`): a faint warm glow along the hall (at most 10 of 255); level 2: the hut by the
  hero's start lit from inside its door (at most 51).

## Per-Pixel Lighting

Options > Graphics > Per-Pixel Lighting (Off, On; key `pixel_lighting`, rac1's; `RAC3_PIXEL_LIGHT` 0 / 1 over it, testing). Off by
default, not in the presets, experimental; with Graphics Enhanced and Lighting not Original. On, the sun's relighting and the lamps
turn smoothly over the characters and the objects, where the triangles' own normals show the triangles.

- **What it covers**: the mobys (Ratchet, enemies, crates, ships ...). The world (tfrag, tie, shrub) keeps the triangle's normal: its
  draws carry none. A moby cut by the picture's edge is drawn by the game's clipping program for the cut parts: those keep it too.
- **The normals** (`src/render/mrp_moby_normals.{h,cpp}`): the chain has no normals, only the colours lit with them on the EE. They are
  worked out from the skinned positions, on the scene's worker: the triangles' normals summed over the vertices at one place, over all
  the packets of the moby. The class's own normals (two angle bytes a vertex) tell a triangle's outer side and keep the hard edges
  hard. They go after the colours in the moby's record, only with the option on: off, the records are as they were.
- **The shaders**: `MRP_PX`, forms of the lit programs of their own (`kPxProgs`): the vertex program turns the normal into the world as
  `sh_vertex` does the point; the fragment's is the engine's `px_world` (`rac/look/light_glsl.h`): the key light taken off with the
  normal as the vertices' colour has it, the sun put back with the pixel's. The game's other lights stay in the vertices' colours.
- **The cost**: the mobys' vertices are not taken from the ones the shadow pass keeps (`RAC3_PERF_CASTER_REPLAY`: those have no normal),
  so their VU arithmetic runs once more a pass; the normals take about 0.05 microseconds a vertex on the worker (a sphere of 126
  vertices, measured in the cloud). Not measured in the game yet.

At the run's end: `[lighting] N draws of mobys lit per pixel`.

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
  or tests none left out, depth clamped toward the sun (rac1's cut plane), a polygon offset. No static cache (rac1's `mrp_world_static`):
  the maps are drawn anew every frame.
- **What casts** (`src/render/sun_casters.cpp`, on the engine's `rac/level/casters.h`): the game draws and poses only what its view takes, so
  maps made from its draws alone lost shadows as the camera turned or an object left the view. In the sun's maps the level's own geometry
  (terrain, ties, shrubs) is therefore the engine's, read from the level's tables and the extracted assets, wherever the view looks; what the
  level hides or its zones leave out does not cast. The mobys in the view cast from their own draws, those the draw loop left out from their
  model in the last pose they were drawn in, placed where they are now. The hero's armors cast while they are drawn. Vulkan only, and once
  the level's files are read (a thread, some tens of ms): on OpenGL and Direct3D 12, or built without glslc, the frame's own draws cast, as
  before. The point lights' cubes keep casting from the frame's draws. Testing: `RAC3_SUN_CASTERS=0` the frame's own draws alone, `2` every
  moby from the models; `RAC3_SUN_STATS=N` prints every N frames what each map had (things, mobys, draws, triangles);
  `RAC3_SUN_KEPT=<a bit a cascade>` (7: all) begins those cascades' maps from one kept between frames, with what never moves of the level in it.
- **The receivers** (rac1's `sh_prepare` / `sh_apply`, SH_POINTS): the face's normal from the world point's derivatives, the first
  cascade that holds the point (a normal-offset bias, a band blended with the next), 3 x 3 PCF; then the vertex colour, before the GS's
  texture function: `c + w (K(n, sun) v - K(n, key))`, K the key light's term (`128 / 255 colour max(n.l, k n.l)`), v the visibility
  with the strength applied, w the sun's weight. The mobys get the same: their colours are the EE skinning's, lit already (rac1's mobys
  are lit on its GPU and mix the colour with and without the key light, SH_SPLIT; RAC3's skinning stays the game's, M5).
- **The game's own shadows** under the mobys (0x437b48 / 0x4a0830) are not drawn while the cascades are: the moby pass's end calls them with
  their count at 0 (`moby_pass_end`, `g_moby_no_shadows`). Every frame drawn says it anew, so they are back within some frames wherever the
  cascades are not drawn: an interior, Lighting Original, Graphics Original. Before, they were always drawn, under the new ones.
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

## The other occlusion modes (M18)

rac1's Ambient Occlusion modes besides SSAO (its `kAoFs` modes 2..4, `kMxaoCommon` / `kMxaoPyrBody` / `kMxaoBody`, `kAoBlurSepFs`),
in `mrp_lighting.cpp` (`kAoModesFs`, `kMxao*`, `kAoBlurSepFs`, `ao_mode`, `mxao_levels`). Adapted: rac1 rebuilds world points from its
view-projection inverted; this pass has no matrix but the GS's view (`view_at`, `uv_of`: the view's depth w from the window depth, the
screen's centre and scales, the camera at the origin), so every mode runs in the view's space: rac1's `world(uv, d)` is `view_at`, a
point's projection `uv_of`, "behind the stored depth" a view depth 0.2 % nearer, MXAO's camera rays `ray(uv)` the view's point at
depth 1 and `ray_t` the view's depth. rac1's numbers kept: the radius 1.5 (SSAO+) / 3 (HBAO, GTAO) / 2.5 (MXAO) units, the strength
1.2 / 2.0 / 2.5 / 2.8 times AO Intensity (as rac1, the intensity in the strength, not the composite's weight as SSAO's), the bias 0.02
along the normal (MXAO's 0.3 to the smooth normal), the reach capped at 4 % of the view (MXAO 12 %), 12 / 12 / 18 taps, MXAO's
pyramid (levels 1..4, RGBA16F, level 0 never stored) and 4..12 Vogel taps; then rac1's 9-tap separable bilateral blur (horizontal into
the target's size, the upsample of a half-size occlusion, then vertical), its depth weight by the view's depth (relative, x 40) where
rac1's is the window depth's. Added as M12's SSAO: faded out past 120 units. Not ported: rac1's mobys' share (its stencil mark, 40 %),
MXAO's bounce (off in rac1 too), its GPU timer. SSAO and SSAO 1/2 are M12's, unchanged.

Seen (the reference run's frame 3000, Lighting High, no rays or particles): each mode darkens the creases (the rocks' bases, Ratchet's
feet, the walls' corners); against Ambient Occlusion Off the mean luma 68.9 goes to 68.5 (SSAO), 67.3 (SSAO+), 66.3 (HBAO), 66.9
(GTAO), 67.2 (GTAO 1/2), 67.4 (MXAO, MXAO 1/2); `scratch/m18/ao_ratio.png` (the picture's share kept: SSAO+, HBAO / GTAO, MXAO).
EE memory the same at every frame as with the occlusion off (a post pass of the host's picture).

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

## Proofs (M13, 2026-11-06)

Headless, `scratch/m13/` (proof.sh; mbcmp.py the RAM, cmp.py the pictures), against main's (M12's `scratch/m12/base_*`, main's
defaults):

- **Defaults**: the reference run to 4000, 3,978 frames compared, 0 differ, the pictures at 3000 / 3500 / 4000: 0 pixels; levels 2, 3,
  8, 20 (the warp at 3100, to 4600): 4,572 .. 4,574 frames, 0 differ, the pictures at 4400: 0 pixels; the tour to 20,000: 19,501
  frames, 0 differ, its 8 pictures: 0 pixels.
- **Everything on** (High, SSAO, Sun Rays Medium, Secondary Lights All, Dynamic Shadows), RAM against main's: the reference run 0
  differ; the tour 19,500 frames, 0 differ; level 8 0 differ; levels 2 and 3 from frame 3803 MBs 6 and 7 alone (796 frames), level 20
  from 3515 MBs 6 and 7 (1,081 frames): the picture read back from the GS (0x6cca81..0x744046), M12's class (level 3 is an interior
  now, the read back still holds the occlusion's and the zone lights' pixels).
- **The pictures**: an interior with Medium (no occlusion) is the Original's picture, 0 pixels differ (levels 3, 8, 10, 24 at 3700 and
  4100, `scratch/m13/in_m_*`). `pic_l3.png` (level 3 at 4100: Original | M12's Medium | M13's Medium | All's zone lights),
  `pic_l8.png` (level 8 at 4400: Original | M12 everything on | M13 everything on: the pillars no longer green, at most 8 of 255 from
  the Original: the occlusion and the zone lights), `pic_l10_l24.png` (levels 10 and 24, M12's Medium | M13's), `pic_zone_l2.png`
  (level 2: Medium | Medium with All's zone lights and their cubes).
- **Cost** (`RAC3_FRAME_PROF`, load about 3 on 24 cores, 4 .. 5 samples a run from frame 3700, noisy): the world renderer's CPU a
  frame on level 3, Original 2.1 ms, everything on 4.8 ms, everything on without the interiors' table 5.8 ms (the interior skips the
  cascades' casters); level 2 everything on with Secondary Lights Game's 5.2 ms, All 6.1 ms (the zone lights' cubes). Peak RSS
  0.86 .. 0.98 GB a run.

## Not done / not verified

- rac1's GPU skinning and its "original lighting" in the vertex shader (the mobys' colour with and without the key light): RAC3's
  mobys are relit like the world, from their lit colours.
- The static shadow cache; the covered views' probe; the level files (the level's own sun, lights
  placed by hand, emissive surfaces, materials); the interior boxes (only whole levels and light sets so far); the automatic emitters;
  the point lights' screen tiles (32 lights at most are walked per pixel).
- The game's dynamic point lights per pixel and their cube shadows were never lit by the game in the runs made (M13's census: no slot
  in use in the tour; [Point lights](#point-lights-m13)): the per-pixel path and the cubes are seen working with the zone lights
  (Secondary Lights All), not with a dynamic light of the game.
- "Looks right" is judged against rac1's intent, not the PS2 (the PS2 has none of it).
