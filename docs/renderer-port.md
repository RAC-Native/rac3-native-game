# Porting rac1's renderer

The plan for bringing rac1-native-game's renderer (its MRP: `src/game/render`, assets exported by the setup, observers on
the ported moby pass, the world chain walked on a private VU1) to RAC3, adapted, with the game code it hangs on ported
by hand from rac1's. The first target leaves out the modern lighting and the PC enhancements. Addresses are RAC3 level
1's; the RC1 → RAC3 pairs come from the cross-game map ([xmatch](reversing/xmatch.md)), the low ones checked by hand.

Until this renderer reaches the mobys and the effects, the batch MRP ([mrp.md](mrp.md)) stays the default; afterwards it
stays as the reference the pictures are compared with, as rac1 keeps its VU path.

## The frame

RAC3's draw frame is `0x4010d0` (`docs/reversing/main_loop.md`), rac1's `render_frame` 0x1f85b8 almost call for call:
the bits of `0x1df9c4` select the sky `0x405768`, tfrag `0x4adbc0`, tie `0x4af6d0`, the effect passes, shrub `0x4a2198`
(after the effect block, unlike rac1), the mobys `0x438120` (`0x4009b8` in mode 2), then the lens flare `0x3f4068`,
decals `0x402830`, particles `0x45e810`, screen effects `0x3f4fe0`, `0x4130d8`, the HUD / GUI `0x433370`, the tints
`0x4035f8`, and the lighting / end pairs `0x4aec50`+`0x4adb20`, `0x4b3368`+`0x4af610`, `0x4a3d80`+`0x4a2090`.

## The game code the renderer needs

| rac1 | RAC3 | |
|---|---|---|
| `render_frame` 0x1f85b8 | `0x4010d0` | hand port |
| draw lists 0x1f9430 / 0x1f94a8 / 0x1f9520 | `0x4024e8` / `0x4025b0` / `0x402628` | tables `0x1e8500` / `0x1e8900` / `0x1e8b00`, counts `0x1dfa08` |
| world passes | tfrag `0x4adbc0`, tie `0x4af6d0`, shrub `0x4a2198`, sky `0x405768` | generated; hooks note each pass's range of the chain |
| `moby_pass` 0x250038 | `0x438120` (start `0x437f80`, list `0x438040`, end `0x4380c0`) | hand port |
| `moby_draw_loop` 0x2559c0 | `0x43ea78` | hand port, with `g_moby_draw_observer`: fields +0x68/+0x6c/+0x72/+0x73/+0x84/+0x88 → +0x58/+0x5c/+0x62/+0x63/+0x70/+0x74; scratchpad +0x2500 → +0x3400, +0x3000 → +0x1000, +0x3300 → +0x1800 |
| `moby_skin` 0x1ee858 | `0x3f6ff0` (hooked already) | pose observer, skip-next |
| `moby_shadows` / `drop_shadows_draw` | `0x437b48` / `0x4a0830` (rewritten, through the clipping routines) | later |
| particles / quads / decals / program 7 setup | `0x45e810` / `0x405a58` / `0x402830` / `0x4051b8` | set 8 is rac1's program 7 word for word |

Moby record: +0x50..+0x7c down by 0x10 (update +0x74 → +0x64), class +0xa6 → +0xaa, +0xa4 → +0xa8, +0x94 → +0x98.
Globals: ring `0x1e0098`, packet cursor `0x1e10e8`, deferred end `0x1e00e4`, camera `0x1e2a40`, view rows `0x1e2940`,
light sets `0x1f17c0`, projection block `0x1e7600`, screen size `0x1cfec0`.

## Assets

rac1's setup exports each level's world (`world.mrpw`), mobys (`<class>.mrpm`) and textures (`.mrpt`), tracing the
ported VU programs on tagged inputs. RAC3's level container and core follow Going Commando's more than RC1's:
rac2-native-game's decoders (`src/formats/{level_core,wad_lz,mrp_textures,tie_class,shrub_class,tfrag,moby_class}`,
`docs/formats/level-core.md`) are the starting point. tfrag and shrub B trace as rac1's; shrub A differs by one
instruction; the tie program is RAC3's own (a new packet variant, `src/mrp/tie_mrp.cpp` its model); the mobys use GC's
vertex layout. Each exported asset is checked against the batch MRP's templates traced at run time.

## Milestones

- **M0** one regeneration: hook points on the frame, the passes, the moby pass and draw loop, the effects; the callees
  the ports call exposed as entries; `jobs/`, `profiler/`, a Vulkan stub, the GS replica's keep-aside APIs.
- **M1** the passes' ranges and the poses observed without hand ports; checked against the starts the batch MRP counts.
- **M2** hand ports with oracle batches: `render_frame`, the moby pass group, `moby_draw_loop`.
- **M3** the assets: the container and core, textures, shrub and tfrag, ties, mobys.
- **M4** the world on rac1's renderer (`mrp_world_scene`, `mrp_world_renderer`, `mrp_tfrag_gpu`), lighting stripped.
- **M5** the mobys (`mrp_scene`, `mrp_moby_renderer`).
- **M6** effects, set 8, the sky; the shared depth; the replica's skips.
- **M7** drop shadows, the EE work skip, then LOD, widescreen, the lighting.

Risks: each change to `hooks.txt` or a glued header rebuilds the 43 MB level unit (batch them); the low pairs of the map
on central functions; RAC3's rewritten parts (ties, drop shadows, the GUI HUD); the depth the lens flare and the pause
menu read back; the sink thread (skips and captures fixed before the frame's kick); level overlays' data moving per level.
