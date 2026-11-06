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
- **M6** effects, set 8, the sky; projection 0 and the shared depth: done.
- **M7** the PC version's basic options (Graphics: the window, the widened view, the render resolution, texture detail; docs/settings.md),
  then drop shadows, the EE work skip, LOD, the HUD's wide layout, the lighting.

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

**M6 (done, 2026-11-03; with `RAC3_RENDERER=mrp1`).** Done and checked:

- **The sky and the particles** (`src/render/mrp_world_scene.cpp`, commit c611112): the frame hooks' sky (0x405768), particles
  (0x45e810) and set 8's setup (0x4051b8) ranges captured like the world's and walked on a VU1 of their own (`rac3-fxscene`): the
  sky's DIRECT GIF streams, the particles' program (set 8's if it starts there) on the ported code, their kicks GS streams (sprites
  as the replica's two triangles, FST's UV), drawn at their WorldMarks. The replica takes those spans as usual (registers, uploads,
  the programs run) but makes none of their primitives (`gs_emu.h` `DrySpan::gif`) and records each textured kick's TEX0 picture in
  the mark (the textures they are drawn with; no asset: rac1 decodes the sky from EE memory, RAC3's sky record is not decoded yet).
  The packet's last transfer (the particles, the 2D) is sent after the next draw frame: the effects are captured apart
  (`Capture::fx`), kept open past the frame drawn, built when the stream passes them, merged into the frame's scene
  (`WorldFrame::ready`). `RAC3_MRPW_FX=0`: left to the replica, as M5. Set 8: its setup range starts it (29,411 times on the tour)
  but no set 8 start kicks anything on level 1's routes; it is built each frame by the 16 mobys' code, so the setup has nothing of
  the disc to export for it.
- **The capture's level and class tables are the draw frame's** (not the kick's). The level-change frame (tour 13,252) is now built
  as level 1: 31 of its 38 starts match, 7 moby 0x00e starts at its end are still missing from the scene.
- **Projection 0** (`src/render/render_view.{h,cpp}`, rac1's render_view adapted: the camera 0x1e2900 / 0x1e2a40, the tangents
  0x1e76b0, the screen offset 0x1e77a0; `g_view_widen` / `g_view_fov_scale` 1 until M7, `RAC3_VIEW_FOV_SCALE` testing): the
  default of mrp1 now (`RAC3_MRPW_PROJ=1` or the Rendering tab: projection 1). Every vertex this renderer draws goes through the
  GL projection the host builds from the frame's view (`Capture::view`): the VU's screen point's NDC times the host's tangents
  over the game's, w the vertex's view depth (the VU's homogeneous w for tfrag / shrub / tie / mobys, rounded to a power of two so
  that the screen point and the depth stay exact), the attributes noperspective (the GS's interpolation); the shared depth is the
  GS's Z as the replica writes it (`render_gs_depth`), one buffer for this renderer's 3D and the replica's.
- **tfrag B after GPU-drawn tfrag A draws** gets the state those draws leave: the A draws since the last start run on the program
  (up to 16, `RAC3_MRPW_TFA_REPLAY`) are replayed on copies of the states they started from, each copy taking the registers, flags
  and memory the replay before it left except the qwords the VIF's UNPACKs wrote between them (tracked per qword by the walker), and
  the walker's state then takes the last replay's the same way (`Build::tfa_replay`). Over the tour 10,225 tfrag B starts follow A
  draws, 142,464 draws replayed. It removed the differing starts of the tour's first 7,000 frames (frames 947, 4891 .. 6110: 11 of
  the 373); the 362 left (frames 7292, 9759 .. 9781) start from VU1 state no world pass leaves: `RAC3_MRPW_TFBDBG=<serial>` compares
  every tfrag B start's whole VU1 state with the real one's, and the first start of a group already differs in vf28 and memory
  (0x05d..0x0a4, 0x323..0x34f, 0x3dd..0x3ff) that the previous frame's moby / particle / set 8 programs left on the real VU1 (vf28
  0x28, 4, 0x45001000, 0; with the mobys walked on the world's VU1, `RAC3_MRPM_PARALLEL=0`, the mobys' 4.0, 4.0, 1.0, 1.0): tfrag B
  reads them before writing them (an ADC bit of its first strip's vertices). Exact only with the walkers chained (the effects of
  frame N, then the world of N + 1, on one VU1): not done, it would serialise the three walks.
- **The level change** (tour capture 13,252): still 38 real starts against the scene's 31, the 7 missing moby 0x00e starts in the
  last dry stretch of the moby range (stream offsets 137,916..145,820), the packet arriving in two kicks (the second carrying the
  tfrag and tie ranges); the check's starts are now attributed to the capture of the span they are in (a stream can carry the
  frame drawn before's effects and the next packet), which did not change it. One frame, not resolved; `RAC3_MRPW_SCENE_CHECK`
  prints the spans and the real starts' offsets for such a frame.
- **What rac1's renderer draws and what stays the replica's**: rac1 draws its particles, quads, decals, sparkles and program 7's
  surfaces itself (`mrp_fx`: the effects' GS packets taken back to world space, in its own projection and depth). Here the sky, the
  particles and set 8 are this renderer's (above); the EE's other effects (decals 0x402830, the lens flare 0x3f4068, the screen
  effects 0x3f4fe0, the draw lists' callbacks) and the 2D stay the replica's: in projection 0 they are already in the frame's
  projection and the shared GS depth (the game projects them on the EE with the same view), so drawing them again from world space
  buys nothing until the modern lighting or a 3D apart from the 2D needs them (M7's later steps).

Proofs: the reference run to 4000, the pictures at 3000 / 3500 / 4000: projection 1 the same as M5's mrp1 (0 pixels, with the sky's
436,132 and the particles' 210,506 kicks drawn by this renderer); projection 0 against projection 1: 0, 8, 8 pixels (by 1); batch mode
0 pixels against M5's. The tour to 12,100 at 4500 / 6000 / 7500 / 9000 / 10500 / 12000: projection 1 = M5's mrp1 (0 pixels each),
projection 0 against projection 1 0 / 0 / 0 / 12 / 33 / 0 pixels (by 1), batch = M5's batch (0 each), projection 0 against batch 79 /
1,039 / 0 / 21 / 147,928 / 29,686 (M4's texture causes). The scene check (`RAC3_MRPW_SCENE_CHECK=1`): the reference run 2,115,817
world starts and 471,479 moby starts, 0 differ, particles 0 of 4,375; the tour to 20,000: 11.2 million world starts (373 tfrag B
differ by the ADC bit, as M5), 2,998,752 moby starts 0 differ, particles 0 of 151,375, one frame with another count (13,252, above).
Timings (tour to 12,100, `RAC3_FRAME_PROF=1`, a second run on the machine at the same time: about twice an idle machine's), update /
sink / display / wall ms: projection 0 mrp1 22.4 / 8.0 / 16.1 / 26.5, batch 22.6 / 19.5 / 12.7 / 28.2; the effects' walk 0.37 ms a
frame on its own thread. Not measured yet: the interleaved timings on an idle machine.

**M6's proofs (final, 2026-11-03)**: the tour to 20,000 with `RAC3_MRPW_SCENE_CHECK=1`: 13,252 captures, 11,231,599 world draw
starts (9,783,201 from the assets, 1,448,398 on their program, 2.82 billion qwords), 362 tfrag B starts differ (496 qwords; M6's
pause: 373 / 517), tfrag A 0 / 583,267, tie A 0 / 5,877,845, tie B 0 / 543,415, shrub A 0 / 966,230, shrub B 0 / 26,238; the mobys 0 /
2,998,752; particles 0 / 151,375; one capture with another count (the level change, above). The pictures at defaults: M6's (0
pixels, batch and mrp1, reference 3000 / 3500 / 4000). Timings: rendering.md "The timings (M6)".

**M7 (in progress, from 2026-11-03).** The basic options of rac1's Graphics page, adapted (docs/settings.md "Graphics", rendering.md
"The Graphics settings (M7)"); widescreen built on rac2-native-game's (the game sees only its own 4:3 projection), not rac1's:

- done: `src/enhance/graphics.{h,cpp}` (rac1's preferences file and keys, `~/.config/rac3-native/graphics_options.txt`; nothing read
  or written headless), the debug menu's Rendering tab's Graphics section (beside the in-game page); Display, Window Size, V-Sync,
  Frame Rate Cap; Render Resolution (the 3D's frame-sized targets at the window's pixels: before, the 3D was 512 x 448 at any window);
  Aspect Ratio, Fit to Screen and Field of View (the widened view: the projection set-up 0x3ffac8 hand-ported and checked; each
  draw frame run twice, widened for the picture then in the game's own view for the game's state, the packet's parts sent as the
  widened run built them: EE memory the same as at 4:3 at every frame, settings.md); Texture Detail Full (rac1's renderer).
  Defaults: the pictures 0 pixels from before, both renderers. The game's own 16:9 and Progressive Scan rows off the Audio / Visual
  page (its start 0x48ce58 hand-ported at a new hook point, settings.md "The in-game pages").
- part 3 (2026-11-04): the HUD kept on the 4:3 frame in a widened view (it is drawn into the frame-sized target with the 3D; the 2D
  drawn there narrowed, rendering.md); the single run with rac2's targeted fixes as a testing mode (`RAC3_VIEW_RUNS=1`: the moby
  drawn flag on both paths, the particle pass's drawn bit and the tie pass's instance fields kept as the game's own view leaves them
  by running those passes in it first; not exact yet, settings.md "The single run"), the double run kept as the default; the oracle,
  access maps and read / write watches it was found with; the Options page's empty bars documented (the menu's frame, not the page's).
- part 4 (2026-11-04): the in-game Graphics and Controls pages (Pause > Options > Graphics / Controls: the Audio / Visual page's screen with our rows,
  seven hook points over the game's GUI code, settings.md "The Graphics page"); the reference run's RAM the same with it.
- M8 (2026-11-04, rendering.md "M8"): the HUD's wide layout (the ammo and bolts panels, GUI screens, to the HUD box's corners:
  `src/render/hud_wide.h`); Level of Detail (the passes' LOD distances scaled in the widened view's picture run: `src/render/view_lod.h`);
  the level-end cutscene's sky gap (the frame-sized target's 2D now the HUD block's primitives, the draw frame's sections noted);
  rac1's performance work that applies: the EE journal's pages appended as they are (rac1's PERF_COPIES; the picture's run journals
  every draw frame) and the XGKICK's packet read in place (PERF_XGKICK); the VU1 port lookup cache was there already (`code_is`), the
  GS replica's page tables and CLUT decoding too.
- M9 (2026-11-04 / 05, rendering.md from "The pause menu in a view already widened" to "Performance (M9)"): the pause menu in a
  widened view (was black); the 1-2 pixel black band at the right edge and bottom row (the copy strips' last half pixel,
  `gs_draw.cpp`); the level-end cutscene's letterbox bars in a widened view (drawn by 0x403120 after the draw frame in mode 2: the
  widened view's last part now carries the game's packet tail, `view_widen.cpp` `packet_tail`); the gate's dark inside at Level of
  Detail Maximum found to be the tie's near model (the batch MRP draws it the same: not a bug); rac1's last two performance items
  (the world's alpha test held opaque, the tie / shrub instances' memo). Every change proved with the pictures and
  `RAC3_RAMHASH` on the reference run and the tour (4:3, 32:9). Open: the timings on a quiet machine (`scratch/m9/batch9.sh`: the
  machine was never quiet), the gate seen from near, a sliver of the monitor quad below the top bar at the cutscene's left (the
  scene's own geometry the wider view shows).
- M10 (2026-11-06): every level whose code is generated: the ports and observers read level 1's addresses through the level map
  (`LV()`, `src/game/level_map.h`; the lui halves the ports leave in registers `LVHI()`), level 1's entries they call are each
  level's own entries (`<name>_l<N>`, `src/game/level_entries.h`), the hook points are level 1's addresses in every level's
  unit. The main menu's Options with our pages (settings.md).
- not yet: the in-game Advanced page; the pictures' settings in the saves.

Risks: each change to `hooks.txt` or a glued header rebuilds the 43 MB level unit (batch them); the low pairs of the map
on central functions; RAC3's rewritten parts (ties, drop shadows, the GUI HUD); the depth the lens flare and the pause
menu read back; the sink thread (skips and captures fixed before the frame's kick); level overlays' data moving per level.

## Resume notes (M11, paused 2026-11-06 at the user's request; branch wip/m11)

**Done and on main** (merge 5dfc286): level 8's white, striped picture (rendering.md "Level 8's white, striped picture"): proved.

**On wip/m11, not on main:**

1. **Levels 14..36** (`tools/codegen/level_unit.py` LEVELS: 14, 16..24, 26..36; 15, 25, 37, 38 are empty slots). Generated
   (71 min, jobs 3; level 1's and levels 2..13's generated files byte for byte unchanged: scratch/m11/gen_before.md5 /
   gen_after.md5) and **all built** (each `rac3_level<N>` alone at -j1: 213..444 s, peak 5.6..6.5 GB; binary 1.06 GB from 0.60).
   Proofs (`scratch/m11/prove.sh`, results in scratch/m11/prove.txt; shots in scratch/m10/lv_<N>/):
   - 14, 17, 18, 19, 20: no crash, 0 TODO_PORT, 0 unmapped, 5,400 frames; port checks render_frame / moby_draw_loop / moby_pass
     1,230 calls and moby_pass_mode2 185, 0 differ; hooks on / off the same at every frame.
   - **16: hooks on / off differ** from frame 3515 (1,886 frames; MB 1, 5..8, 29, 30 of RAM): the port checks are 0 differ, so
     the suspect is another hook. Next: `scratch/m10/onoff.sh build/rac3-native 16` with `RAC3_MRP_MOBY_SKIN=0` added to both runs
     (the skinning's CPU reference) - edit onoff.sh's run line or run the two `run.sh` lines by hand; then
     `scratch/m10/dumpdiff.sh 16 3515` (RAM lines that differ) to find the writer.
   - 21..24, 26..36: not proved yet. Resume: `scratch/m11/prove.sh build/rac3-native 21 22 23 24 26 27 28 29 30 31 32 33 34 35 36`
     (about 10 min a level on a loaded machine; one run at a time, 8G cap, headless).
   - Level 1's reference run with this binary: RAM the same as M10's at every frame, frame 4000 the same picture.
2. **Task 3, the widened view's read backs at 4:3** (`src/host/gs_display.cpp` FrameLog / ReplicaSnap / `pictures_4x3`,
   `view_widen.cpp` on_kick's `gs_display_log_walk`, `gs_draw.cpp` `rt_picture_substitute`, `gs_emu.h` `frame_save`,
   `take_primitives_from`, `restore_vram`, `set_replay`): written, **never run**. The binary in build/ has it but not the last
   edit (the replay keeps the GS transfer state and store_seq: gs_emu.{h,cpp}): rebuild first
   (`systemd-run --user --scope -p MemoryMax=14G make -C build rac3-native -j2`; no level unit rebuilds). Then the proof: level 2
   with the scene skip at 32:9 against 4:3, the batch MRP, `RAC3_RAMHASH=1` (`scratch/m10/run.sh ... RAC3_DEVMENU_DO=3100:level:2
   RAC3_RENDERER=batch RAC3_GRAPHICS="aspect 2,window 1920 540"` vs without RAC3_GRAPHICS; `scratch/m10/hcmp.sh`). Expected
   limits: exact only against a 4:3 run with the batch MRP (the frame run again draws the world with the VU programs, not rac1's
   renderer's assets); `RAC3_VIEW_READBACK_43=0` turns it off. If it does not hold, revert it from the branch before merging.
3. **Task 4** done as an assessment: docs/reversing/multiplayer.md.

Also open: rac1's renderer on level 8 leaves out some objects the batch MRP draws (rendering.md).
