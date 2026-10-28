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
- **M2** hand ports checked against their originals in place: `render_frame`, the moby pass group, `moby_draw_loop`.
- **M3** the assets: the container and core, textures, shrub and tfrag, ties, mobys.
- **M4** the world on rac1's renderer (`mrp_world_scene`, `mrp_world_renderer`, `mrp_tfrag_gpu`), lighting stripped.
- **M5** the mobys (`mrp_scene`, `mrp_moby_renderer`): done.
- **M6** effects, set 8, the sky; the shared depth; the replica's skips.
- **M7** drop shadows, the EE work skip, then LOD, widescreen, the lighting.

## Progress

**M0 (done).** One regeneration (and a second one for four entries put back as helpers, below):

- **Hook points** (`tools/codegen/gen/hooks.txt`, 23): the draw frame 0x4010d0 (called by the modes' draws 0x4017f8 /
  0x401820 / 0x401848 / 0x401878 / 0x4018d8, all with a0 0 and the pass mask stored in 0x1df9c4 first, and by 0x3ef910,
  0x4ab708, 0x4ac3f0, 0x4bcce0, 0x4c6c60), sky, tfrag, tie, shrub, the moby pass 0x438120 and its mode-2 form 0x4009b8
  (0x1d6694 == 2), the draw loop 0x43ea78, the moby shadows 0x437b48, the drop shadows 0x4a0830, particles, decals, lens
  flare, screen effects, set 8's setup 0x4051b8, **five** draw lists (0x4024e8 / 0x4025b0 / 0x402628 and also 0x4026f0:
  0x1e8700, count 0x1dfa0c, after the particles, and 0x4027b8: 0x1dfa18, count 0x1dfa38, before the screen effects), the
  GUI's draw 0x433370, the camera update 0x3f3660 (the free camera, later). The generator refuses a hook point that is an
  entry; `dispatch_hook_call` (src/game/dispatch.h) is how a hand port calls one, `dispatch_hook_of` chains them.
- **Entries** (41, `src/game/render/packet.h`, `render_frame.h`, `src/game/ovl/moby_pass.h`, `src/game/math/vecmath.h`):
  every callee of 0x4010d0, of the moby pass group and of 0x43ea78 that is not a hook point (0x43ea78 calls none), their
  signatures read from their live-in registers and their callers' use of v0 (`packet_ad` 0x4c1fe8 takes a 64-bit value).
  The group calls four more than the table above names: 0x437ef8 / 0x437f50 / 0x437f20 (rac1's spr_moby_fill / load /
  save) and 0x437c88 (the end's last call). Four hand-written routines stay helpers, called through `dispatch_tr`: they
  save the caller's s-registers outside their stack frame (0x4aec50 and 0x4a3d80, the tfrag / shrub lighting, in the
  scratchpad 0x70000800 / 0x70003fe0; 0x439e00, the joints' pose, in VU0's vf29..vf31; 0x4b3368, the ties' lighting, in
  the registers' upper halves): as entries the first two left zeros in the scratchpad (the first regeneration's dumps).
- `src/jobs` (rac1's job pool, `RAC3_JOBS`), the profiler's job workers' row, `runtime/vk/vk_context.h`
  (`vk::is_active()` false). The profiler was ported with the debug menu. The GS replica's chain APIs (substitutes, skip
  ranges, fx ranges) are there from rac1, not wired yet.
- Checked: EE memory and the scratchpad at frames 2300 / 2500 / 2800 / 3500 / 4000 (`scratch/pads.txt`; before ~2900 there
  is no 3D) of the build before M0, of M0's without the hooks and of M0's with every hook installed
  (`RAC3_FRAME_HOOKS=1`): the same bytes (but for the IOP clock's BCD minutes and hours), the same pictures. The MRP's
  checks (`docs/mrp.md`: the world references, the skinning, shrub / moby / tie / tfrag modes 2..5) to frame 4000: the
  same reports as before M0. Hook calls to 4000: 1461 draw frames, each pass once a frame, 47,657 poses; 0x4009b8, 0x4051b8,
  0x4025b0 and 0x402628 are not called on that route.

**M1 (done).** `src/mrp/frame_hooks.h`: each hook notes its range of the frame's chain (the cursor 0x1e10e8 around the
call; rac1's numbers for tfrag / tie / shrub / sky, `g_pass_observer` for the scene), the poses at 0x3f6ff0 (record and
work, `g_moby_pose_observer`, chained in front of the MRP's skinning), `g_after_camera`. `RAC3_FRAME_HOOKS_CHECK=1` places
each VU1 start in the chain (the DMA tag its MSCAL came with, `hw_dma_sources`, at the chain's own level) and so in the
innermost noted range. Frames 2000..4500: every start of tfrag A / B, tie A / B, shrub A / B and the mobys' program is
inside its pass's ranges (0 frames differing, 4.34 million starts; the mobys' all inside the draw loop's ranges), the
particles' inside the particles' range; the 17,237 starts while the boot module's code is in memory (the loading screen's
mobys, frames ~2000..2085) are left out (its code is not level 1's: no hook of it).

**M2 (done).** The hand ports, from rac1-native-game's code adapted to RAC3's listing (`// orig:` on each definition, no
`orig:` on their declarations: no regeneration), installed at their hook points for level 1's code
(`render_ports_install`, `RAC3_HAND_PORTS=0` the generated originals):

- `render_frame` 0x4010d0 (`src/game/render/render_frame.cpp`): its passes and effects through `dispatch_hook_call` (the
  frame hooks see them as before), the world passes' second halves through `dispatch_tr`;
- the moby pass group (`src/game/ovl/moby_pass.cpp`): 0x438120, 0x4009b8 (mode 2), 0x437f80, 0x438040, 0x4380c0,
  0x4378f0, 0x43e6e8, 0x4379e0, 0x437eb0, 0x43e998; 0x437ef8 / 0x437f50 / 0x437f20 / 0x437c88 stay the generated entries;
- `moby_draw_loop` 0x43ea78 (`src/game/ovl/moby_draw.cpp`): its 1680 words of hand-written VU0 code kept in their control
  flow (labels by address), its VU0 operations through `src/game/ovl/vu0_macro.h` (the generated code's `cop2_k`: the
  same results and flags), with rac1's `g_moby_draw_observer` (rac1's arguments; no effect).

What the ports had to carry that rac1's did not: **the original's registers** (`src/game/lib/orig_regs.h`). Their
callees are generated helpers that read registers from the exchange, and the hand-written ones keep the caller's
s-registers, sp and ra in memory (0x43e998 at 0x201d80, 0x4aec50 in the scratchpad, the draw loop on the scratchpad's
top), in VU0 (0x439e00: vf29..vf31, whole 128-bit registers) or in upper halves (0x4b3368). So a port sets the registers
its original sets, allocates its original's frame sizes (the same sp for its callees), enters as the generated function
does (its live-in registers kept, `kLive_*`; a0..t3 their lower halves; the rest zero) and, at each call, takes back
exactly the registers the generated caller takes back there — regflow's per-call-site liveness, not the callee's exports
(0x437eb0 takes nothing back from 0x43e998, whose 0x439e00 leaves floats in s0..s2's upper halves; 0x438120 nothing
from 0x4380c0). The first checks found exactly that: memory the same, VU0 vf22 and the s-registers' upper halves not.

The proof, rac1's oracle run on the game's own frames (`src/host/port_check.h`, `RAC3_PORT_CHECK`): at each call the
generated original runs on a journal of EE memory, its results are kept and undone (the bytes, the register exchange,
VU0, the hardware registers, the kernel, SA, the SIF clients, the IOP's reads in flight, the memory card), the port runs
on the same state, and the two are compared: RAM and the scratchpad, the chain's cursor, VU0's registers / flags /
memories, the hardware registers, v0 / f0, every register handed back, the transfers to the DMA sink (count and hash).
`RAC3_PORT_ORIG=<addr>,..` runs a port's inner callees as their originals (how the register bug above was cornered).
Results, one point checked per run (`RAC3_SINK_THREAD=0`):

| point | frames 2900..4500 (`scratch/pads.txt`) | the tour to frame 20,000 |
|---|---|---|
| `render_frame` | 1601 calls, 0 differ (1.0 GB of chain compared) | 12,900 calls, 0 differ |
| `moby_pass` | 1601 calls, 0 differ | 10,689 calls, 0 differ |
| `moby_draw_loop` | 1601 calls, 0 differ | 15,887 calls, 0 differ (the mode-2 lists' with them) |
| `moby_pass_mode2` | not called | 4622 calls, 0 differ (frames of mode 2, the cinematics) |

Plus EE memory and the scratchpad at frames 3500 and 4000 (`RAC3_RAMDUMP`) with the ports on and off: the same bytes at
4000, at 3500 but for the IOP clock's BCD minutes (0x140b05, 0x1d4be1); the pictures at 3500 and 4000 the same.

The tour's first run found one difference in `render_frame` at frame 3531: a callee waits on the sound driver's disc read
(the time point 0x13cdf0) and the original's run let the IOP finish it; the check now puts the IOP's reads back too.

For M3 on: a hand port's declaration carries no `orig(level1):` (the generator would glue its callers to it); its header
needs no regeneration (`tools/codegen/generate_all.py`: the fingerprint covers only the headers with an `orig:` or
`time point:` line, and not the generators' `.md`). The four entry headers above (`packet.h`, `render_frame.h`,
`moby_pass.h`, `vecmath.h`) are inputs: changing them regenerates and rebuilds the level unit. The masks a port needs
(live-in registers, per-call readback) are read from the generated code: they follow regflow, and a regeneration that
changed them would show in the check.

**M3a (done)** the container, the core, the textures (`docs/formats/level-core.md`). **M3b (done)** the tfrags and the
shrub classes as rac1's `world.mrpw`, byte for byte (`rac3-worldexport`, run by the setup after the code generation: it
traces the shrub packets on the generated shrub A program): 51 levels, 4,699 shrub packets, 27,582 tfrags.
`RAC3_MRP_ASSET_CHECK=1` checks every shrub packet the game sets up and every tfrag image it draws against the export:
the reference run 110 packets and 78,350 draws, the tour 236 packets and 667,744 draws, 0 differences, none missing (the
texture prims' A+D data, which the load and the frame rewrite, compared by register). It found tfrag A's 0x014 drawing
the near image (fixed in `tfrag_lod_of`). The shrub class's +0x2c is its 24 normals (the lit colours').
**M3c (done)** the tie classes in `world.mrpw` (its version 2: a tie record of RAC3's own), traced on the generated tie A by
the code the batch MRP traces its templates with (`src/mrp/tie_trace.h`, moved out of `tie_mrp.cpp` unchanged): 51 levels,
2,743 classes, 43,187 packets (134 draws of levels 3 and 6 not traced: their last DIV is of no list qword). The tie pass's
chain, the packet's head and entry, the set-up starts (0x008 and 0x00a leave the same list): level-core.md. `RAC3_MRP_ASSET_CHECK`
compares every template the batch MRP traces (and makes of another) with the export: the reference run 716, the tour 7,522, 0
differences, none missing; the game wrote no list word anew on those routes (the TEX0 / CLAMP / TEX1 / MIPTBP1 data, counted
apart, it does).
**M3d (done)** the mobys as rac1's `<class>.mrpm` (its version 2), `rac3-mobyexport`: 51 levels' 7,031 classes (77,782
packets), the hero's 35 armors from the TOC's fifth global header (its armor file: meshes and PIF2 textures, as MRPT) and
three classes of its fourth; each packet's VIF list decoded, its skinning decoded by the replacement's decoder, its draw start
0x00e traced on the generated moby program by the batch MRP's trace (`src/mrp/moby_trace.h`, moved out of `moby_draw_mrp.cpp`
unchanged). Found on the way (level-core.md): the class header's `+0x48` is Going Commando's sequence table (`+0x0c` its
count), not a new record; a class can have packets past its metal ones (to its `+0x10`); the 12 moby textures with no data
are not the hero's (a global set in VRAM, its file not found). `RAC3_MRP_ASSET_CHECK` compares every moby template the batch
MRP traces and every skinning part with the export: the reference run 258 templates and 212 parts, 0 differences, none
missing; the tour 2,004 templates and 702 parts, 0 differences, 191 and 96 missing (classes the export does not have yet: the
first skinned after the level's end trigger, from data not raw on the disc). Set 8 (rac1's program 7) does not start on level 1's routes (the strips 16 mobys' code builds each frame,
no class data): no trace of it is exported or checked.

**M4 (done, `RAC3_RENDERER=mrp1`; the default stays the batch MRP).** rac1's `mrp_world_scene`, `mrp_world_renderer` and
`mrp_tfrag_gpu` ported to `src/render/` (outside `src/game/`: no regeneration), adapted to RAC3 ([rendering.md](rendering.md) has
how): the world passes' ranges captured from the VIF1 stream at the packet's kick (the DMAC's walk on the game's thread,
`g_vif1_stream_observer`) and run dry in the replica (`Gs::set_stream_dry`, a `WorldMark` at each range); the capture walked on a
private VU1 on the scene's worker (rac1's walk: set-ups on the ported programs, draws found in `world.mrpw`, what they leave
applied by hand as the batch MRP's `skip_state`s; the clipping programs and what the asset lacks run on their program); drawn at
the marks onto the game's frame (rac1's projection 1) with the replica's GL state (`gs_draw.h` `host_bind`). tfrag A on rac1's
compute program and plans (RC1's word for word; its vertices now XYZF2's words), tie A on RAC3's model (`tie_trace.h`, its
culling in the vertex shader), shrub A as `shrub_mrp`'s; the fragment shader the replica's on the assets' texture arrays.
Stripped for now: the modern lighting, `mrp_lod`, `mrp_world_static`, the shadows' casters, projection 0, Vulkan, the resident
colours; rac1's `texture_decode` / `shader_manager` (its legacy renderers') and `render_view` (projection 0's) not needed yet.
A packet the asset has in two classes (the same geometry, their textures apart: shrub 2/45..49 and 2/50..54, ties) is told
apart by the class whose data its UNPACK read (the capture keeps each REF's EE address; level 1's class pointer tables).

The proofs (details in rendering.md): the compute program against `tfrag_kick` on the walker's VU1 memory, 0 of 29.0 million
vertices and 21.6 million triangles differing over the tour (8.8 million / 6.1 million over the reference run to 4000); the
scene's draws against the real passes' starts and kicks (`RAC3_MRPW_SCENE_CHECK`, the replica running the world's programs):
the reference run 1.65 million draw starts, 352 million qwords, 0 differ; the tour 6.06 million starts, 1.26 billion qwords, 13
tfrag B starts differ by an XYZF2's ADC bit (25 qwords: the clip flags tfrag A's drawn starts leave, the batch MRP's own
residual, mrp.md). The pictures against the batch MRP: rendering.md "The pictures".

**M5 (done, with `RAC3_RENDERER=mrp1`; `RAC3_MRPM=0` the batch MRP's mobys as M4; the default stays the batch MRP).** rac1's
`mrp_scene` and `mrp_moby_renderer` ported to `src/render/` (no regeneration: nothing in `src/game/` or a glued header changed),
adapted to RAC3 as M4's world ([rendering.md](rendering.md) "rac1's moby renderer in RAC3" has how): the scene from M2's hand
ports' observers (`g_moby_draw_observer`: the moby, its class at +0xaa, its chain parts, its record; the pose observer at 0x3f6ff0
matching each pose to its moby); the moby passes' ranges (0x438120, 0x4009b8) captured from the VIF1 stream, the draw loops'
(0x43ea78) run dry in the replica (the double buffer still turned at each skipped start), a mark per stretch; the range walked on a
VU1 of its own beside the world's; each plain draw start (0x00e / 0x00c) found in the setup's moby assets (the classes, the armors,
the fourth header's) and checked word for word against what the program reads, drawn from the asset's kick program with the
skinning's positions and colours as the chain holds them; the clipping starts and the packets the assets lack run on the program
(the real path, their kicks drawn as the replica draws them). Textures: the asset's by the class's remap (or the armor's file),
the GS replica's picture of the TEX0 at its UNPACK where the asset names none. Stripped for now (M7): rac1's GPU skinning from the
poses and its lighting in the vertex shader (the skinning stays the EE's), the modern lighting, the LOD slider, the shadows' casters,
projection 0, Vulkan. M4's asset and texture files are read at the level's load now (`rac3-preload`), not at its first frame.

The proofs (details in rendering.md): the scene's moby draws against the real moby program's starts and kicks
(`RAC3_MRPW_SCENE_CHECK`): the reference run 471,479 starts to frame 4000, the tour 2,998,721 to frame 20,000, 0 differ (the tour's
one frame with another count is the level change); the replica's fallback 470,547 starts, 0 differ; batch mode's picture the same as
before (0 pixels), M4's mode's too. The pictures against the batch MRP: the mobys alone differ by 0..1,029 pixels at the reference and
tour frames compared (one by 7,861 at tour 10,500, by up to 4), from the textures' streamed levels as the world's (rendering.md). The
timings: the frame the same as the batch MRP's, the sink's thread a third of its work.

Risks: each change to `hooks.txt` or a glued header rebuilds the 43 MB level unit (batch them); the low pairs of the map
on central functions; RAC3's rewritten parts (ties, drop shadows, the GUI HUD); the depth the lens flare and the pause
menu read back; the sink thread (skips and captures fixed before the frame's kick); level overlays' data moving per level.
