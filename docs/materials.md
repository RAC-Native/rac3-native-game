# Materials, water and grass: what RAC3 would need (M14 study)

rac1-native-game's Surface Detail (materials: metal, wet, puddle, lava, water, mud, quicksand), its water held still and Water
Reflections, and its Grass ([its docs/materials.md](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/materials.md)) are
**not ported**. This page is the study M14 made of what they depend on and what RAC3 has in its place, and a proposal. Nothing of it is
built.

## What rac1's depend on

All three are driven by **hand-tagged textures**: a `material <tfrag|tie|shrub|moby|surface> <class> tex <n> <type> [a b c]` line in a
level's light file (`data/lights/levelNN.txt`, 254 slots a level, plus `classes.txt` for the moby / tie classes every level shares),
written with the debug menu's Lights tab (aim at a surface, give it a type, Save). Each tagged texture gets a slot carried in the
world draw's texture word (bits 24..31), the mobys' draw command and the seas' vertices; the shaders read the slot's type and
parameters (`sh_material`, `mrp_materials_glsl.inc`). Besides the tags:

- the **seas** (water, lava, sand) are VU1 program 7's surfaces in rac1, drawn by its MRP from the program's input, keyed by their
  effect texture; the water held still needs the heights the game moves them through; Water Reflections draws a mirrored view;
- **rain rings** need `rain on` and the ambient particles' sky grid (the collision seen from above);
- **Grass** draws tagged tfrags again as shells, with a stencil pass over the world's tfrags;
- all of it runs inside rac1's lit programs (Graphics: Enhanced, the modern lighting on).

## What RAC3 has

- **The lit programs and the frame's world point**: yes (M12, [lighting.md](lighting.md)): the face normal, the sun and its shadow, the
  point lights, the view are what `sh_material` needs.
- **Each world run's texture**: yes. The scene's writes carry the level texture of each TEX0 (`SceneWrite::tex`, `table`: 0 tfrag, 1
  tie, 2 shrub; `mrp_world_scene.h`), and `bind_run_texture` (`mrp_world_renderer.cpp`) binds the level's texture array layer from it.
  So a slot per (table, texture) could be put into the draw descriptor (`Desc`'s spare word) the same way rac1 puts it into its
  texture word. The mobys: their textures come per class from the setup's moby assets (M5), the same.
- **The textures' pixels**: yes, the level's textures are read at the level's load into the texture arrays (`world_assets`,
  `formats/mrp_textures`), so statistics of each texture (mean colour, saturation, contrast, alpha) are at hand on the host.
- **The seas**: not known yet. Which of RAC3's programs draws its large water (Florana's pools, Aquatos's sewers' green liquid,
  Blackwater City's water, Koros's) has not been looked at: the survey pictures show them, but whether they are tfrag / tie with a
  scrolling texture, an effect drawn by the GS streams (the particles' / effects' ranges the replica draws, M6), or a program of
  their own, is to be found (the debug menu's Rendering tab's per-program tint, `RAC3_SHADOW_DEBUG=6`, tells at once).
- **The collision**: not read. rac1 reads its collision tree for the sky grid (rain under roofs) and the lava; RAC3's collision
  layout is not reversed.
- **Tags**: none. RAC3 has no level files and no Lights tab; nothing in the game's data says "metal" or "grass" (as nothing said
  "indoors", M13's survey).

## Can it be derived from the data?

Partly, and not provably:

- *By texture statistics* (computed at the level's load from the textures the assets read): lava as bright, saturated red-orange
  texels; grass as mid-dark, green-dominant, high-frequency texels on tfrag (ground) textures; water as blue-green textures drawn
  blended (the run's ALPHA / its alpha test) or with a scrolling UV. This would pick candidates on every level with no hand work, but
  it would also pick a green wall, a red sign, a blue floor: wrong materials are worse than none (rac1's lesson: "metal rendering
  freaks out", the Water row removed after four playtests). There is no oracle for "this texture is grass": only eyes.
- *By the game's own effects*: textures the game animates itself (UV scrolling set per frame in its packets) are likely water, lava or
  conveyor belts; a census of the runs whose TEX0 / UV offsets change from frame to frame would list them. Still a candidate list.
- *By the hero's surface*: rac1's lava is the collision's kill surface kind 1 (the game's own data, provable). RAC3 likely has the same
  (the engine is rac1's, relinked: [xmatch.md](reversing/xmatch.md)), once its collision is read; that gives "lava / deadly liquid"
  places, not textures.

So a data-derived approach is **not clearly workable and provable** for metal, wet, puddle or grass; it is plausible for lava (the
collision's kind) and for "animated" surfaces as candidates.

## Proposal

1. **A tag table of ours**, as the interiors' (`mrp_interiors.inc`) and the particles' (`mrp_particles.inc`): `{level, table, texture,
   type, a, b, c}`, numbers only, nothing from the disc (rac1's `material` lines are the same kind of data: our art, by number).
2. **A candidate finder** to fill it (testing, not shipped): at the level's load print each texture with its table, index, size, mean
   colour, saturation and the classes using it (rac1's `RAC1_LIGHTS_TRACE`), and flag the statistics' candidates and the animated ones;
   `RAC3_PICK_SCREEN=u,v` (rac1's) to name the texture under a point of a headless picture. Then pick by eye, as M13 did for the
   interiors.
3. **The plumbing**: the slot per (table, texture) into the draw descriptor; rac1's `sh_material` and its uniforms' table (a storage
   buffer of 256 slots) into the lit programs; Surface Detail (`surface_detail`, Off / Low / High) on the Graphics page, off by default,
   acting only with Lighting not Original. Low first (specular, wet, lava's glow and pulse, the water's glint and ripples: no extra
   pass); High's last-frame reflections after.
4. **The seas** after finding which program draws them; the water held still only if RAC3's seas move as rac1's do.
5. **Grass** last (the shells and the stencil pass over the tfrags: the costliest part, and the one needing the most tags).
6. **Lava from the collision** with the collision's reversing (which would also give the particles their sky grid and lava sources).

Proofs as M12 .. M14's: defaults the same RAM and pictures as main; on, RAM the same but for the read back picture.
