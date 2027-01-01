# Graphics Enhanced on the native world

## What the engine supplies

The dev pin (0.1.36) includes the level reader and the scene path used for
Original. LevelDrawer already uploads the texture arrays, tracks moving ties
and relit colours, and submits terrain, ties, shrubs and their distant images
to the GS colour and depth attachments. WorldRenderer can select a lit variant
with set_light. The scene shaders have a world-space eye vector, sun cascades,
a key light, additive points and a small set of surface and glow parameters.
rac/look also supplies the lighting and material functions used by RAC3.

## What RAC3 still owns

* **Light receivers.** RAC3's light block includes the light already baked into
  game colours. A lamp can darken an occluded surface by removing that share.
  Adding the scene point lights on top would count some lights twice. The game
  also samples a cube array for local shadows. The generic scene receiver takes
  a sun array and has no corresponding cube input.
* **Materials.** The game maps each (terrain, tie or shrub bank, texture index)
  to a slot in its material table. The packed array layer alone is ambiguous.
  LevelDrawer does not fill the scene glow offsets. Even with offsets, a glow
  record cannot express the full table, including water, grass and quicksand.
  Preserve the bank and index from the level mesh and resolve the slot for the
  active material settings. Leave unclassified layers at slot zero.
* **Casters.** PR 76 supplies off-camera world geometry for sun maps on the
  shared Vulkan device. It loads asynchronously. The game still owns moby
  casters, the fallback during loading and the per-light cube passes. Avoid
  dropping the last source of geometry for a shadow pass when skipping chains.
* **Depth and post-processing.** The GS target and its depth convention must
  remain shared. The native draw must publish the target and depth writes even
  when there is no Classic world batch. The existing game pass still applies
  ambient occlusion and rays at the moby boundary.

## Integration and checks

Keep the game-specific receiver and resource bindings in RAC3. Reuse the
existing lighting frame, shadow images and material table on the same device.
Keep the scene geometry, cutouts, fog and reflections. Native is the
default since January 2027. Exercise a live graphics switch, level changes and missing data.
Compare Enhanced against Classic Enhanced for lighting and against the PS2
reference for geometry. Check masked RAM and behaviour, Vulkan validation,
off-mode identity and alternating CPU/GPU timings separately.
