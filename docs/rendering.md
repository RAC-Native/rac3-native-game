# Rendering

How a frame is drawn, after rac1-native-game's [Rendering](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/rendering.md)
page: what is the same, what RAC3 does otherwise, and how far the port of rac1's renderer has come
([renderer-port.md](renderer-port.md) has its plan and milestones).

In short: the game's own render code runs (level 1's draw frame 0x4010d0 and the moby pass ported by hand, the rest
generated) and decides what is drawn. Two renderers draw the 3D from those decisions:

- **rac1's renderer** (`src/render/`, the default since M6's end; M4: the world, M5: the mobys, M6: the sky, the particles,
  projection 0): tfrag, tie, shrub and the mobys drawn from the setup's assets (`assets/generated/mrp/world/level<N>/`,
  `assets/generated/mrp/moby/`) with a scene decoded from the world passes' and the moby draw loops' chain on private VU1s; the sky
  and the particles from its walk of their ranges, the replica's pictures as their textures; projection 0 (`render_view.h`). The
  EE's other effects (decals, lens flare, screen effects) and the 2D stay the replica's (renderer-port.md M6). Without the setup's
  assets, and for the batch MRP's own checks, the batch MRP.
- **the batch MRP** ([mrp.md](mrp.md), `src/mrp/`, `RAC3_RENDERER=batch` or the debug menu's Rendering tab): the GS replica walks
  the frame's chain as the PS2's VIF1 / VU1 / GS would, and at each draw start of a VU1 program it knows (tfrag A, shrub A, tie A, the
  mobys' plain draws) it puts a GPU batch where the kicks' primitives would have gone. Pixel for pixel the picture of the ported VU1
  programs: the reference the pictures are compared with.

Both draw into the GS replica's targets: the 3D into the frame-sized render target the game draws it in (page 244 on level 1), which
the game copies to the screen in 32-pixel strips. Until M7 that target had the GS's resolution (512 x 512, the picture 512 x 448
scaled to the window); Options > Graphics > Render Resolution now draws it at the window's (rendering's "The Graphics settings").

## How the PS2 drew a frame

As RC1's (rac1's page): the EE runs the game and builds DMA chains; the VIF unpacks into VU1; the VU1 programs transform,
light, fog and clip, and kick GS packets; the GS rasterises. RAC3's draw frame is rac1's `render_frame` almost call for
call (renderer-port.md "The frame"): the sky, tfrag 0x4adbc0, tie 0x4af6d0, the effects, shrub 0x4a2198 (after the
effects, unlike RC1), the mobys, then the 2D. tfrag A and B and shrub B are RC1's programs word for word; shrub A differs by one
instruction; the tie programs are RAC3's own (src/mrp/tie_mrp.h has the model).

The packet a frame builds is sent at the next frame's start (main_loop.md §3, step 3: 0x4c1d30): the draw of frame N and
its kick happen in two different passes of the game's loop.

## The threads

Three threads (status.md, `src/host/frame_pipe.h`, `gs_display.h`), and with rac1's renderer a fourth and a fifth:

- **the game's thread** runs the game's code; its DMA kicks are walked there (`runtime/kernel/ee_hw.cpp`, the DMAC's tags) and
  their streams handed to the sink (since M31 by their buffers, not copied: `DmaStream`, `ee_hw_observe.h`);
- **the DMA sink's thread** runs VIF1 / VU1 / the GS replica / the batch MRP on those streams, in their order;
- **the GL's thread** draws the frame taken at the update's end (pipelined: frame N drawn while N + 1 updates);
- **the scene's worker** (`rac3-wscene`, rac1's scene worker) builds the world's scene of a frame while the others go on;
- **the mobys' walk** (`rac3-mscene`, M5) builds the mobys' part of it at the same time, on a VU1 of its own (and, once a level,
  `rac3-preload` reads the level's assets and textures ahead, at its load).

## rac1's world renderer in RAC3 (M4)

```mermaid
flowchart TD
    subgraph GAME["the game's thread"]
        DF["draw frame 0x4010d0 (hand port)"] -->|"frame hooks: each world pass's<br/>range of the packet"| NOTES["notes (scene_note_pass)"]
        KICK["next frame: the packet's kick<br/>(the DMAC's walk, ee_hw.cpp)"] -->|"the stream's pieces<br/>(g_vif1_stream_observer)"| CAP["capture: the world ranges'<br/>VIF bytes, as the DMA read them"]
        NOTES --> CAP
        CAP -->|"dry spans, marks"| Q["the sink's queue"]
    end
    subgraph SINK["the sink's thread"]
        Q --> GSR["GS replica: the world ranges dry<br/>(no UNPACK / MPG / program start;<br/>DIRECT as always), a WorldMark<br/>(type 10, the GS registers) at each"]
    end
    subgraph WORKER["the scene's worker"]
        CAP --> WALK["private VU1: the set-up starts run,<br/>the draws found in the asset<br/>(skip_state by hand), the clipping<br/>programs run (GS streams)"]
    end
    subgraph GL["the GL's thread"]
        GSR --> DRAW["gs_draw: the replica's primitives in order;<br/>at a WorldMark the pass's runs<br/>(Viewport::world_3d, host_bind)"]
        WALK --> DRAW
        TF["tfrag compute program<br/>(rac1's, its plans)"] --> DRAW
    end
```

**Where the world goes.** rac1 draws its world first, into its own depth buffer, in its own projection. Here the world is
drawn where the chain has it, inside the GS replica's order, onto the game's frame (rac1's projection 1, "the VU's onto the
game's frame"): the effects between tie and shrub, the mobys the batch MRP still draws, the lens flare's occlusion queries
and the 2D find the world's colour and depth as the faithful path leaves them. Each world pass's range in the chain gets a
**WorldMark** (`gs_emu.h`, a type-10 primitive): the GS registers as the range starts. The world renderer draws the pass
there, its GS state those registers changed by the range's own writes (the DIRECT packets' A+D, the kicks' PRIM and A+D),
its GL state the replica's own for that GS state (`gs_draw.h` `host_bind`: the render target, viewport, scissor, colour
mask, blending, depth test and writes; the AFAIL split's two passes as the replica's `issue`).

**The capture and the skips are fixed before the kick.** The frame hooks (`src/mrp/frame_hooks.h`) note each world pass's
range of the packet as the draw frame builds it (`scene_note_pass`). The packet is sent at the next frame's start; the DMAC's
walk of it (on the game's thread) hands its stream and its pieces (each piece's tag at the chain's own level) to the scene
(`g_vif1_stream_observer`, `ee_hw_observe.h`) before the sink has it: the pieces of the noted ranges are taken (the
capture: the bytes the DMA read, at the time it read them; since M31 as slices of the stream's buffer, which stays unwritten, copied
out by the scene's workers before their walks: `CaptureRange::slices`, `RAC3_PERF_CAPTURE_SLICES`), and their spans go into the sink's queue ahead of the stream
(`gs_display_vif1_dry`), so the replica runs them dry (`Gs::set_stream_dry`): their UNPACK, MPG and program starts not run,
the VIF's registers set, DIRECT (the GS's registers, the texture uploads, the EE's own GIF primitives: the shrubs' far
billboards) as always. Once the stream goes past the last world range the capture is complete and its build starts on the
scene's worker; the frame taken at the update's end carries it (`DisplayFrame::world`), and the drawing waits for it at its
first WorldMark.

**The walk** (`mrp_world_scene.cpp`, rac1's): the capture's VIF codes on a private VU1 (the same VIF unpacking), the set-up
and constants starts run on the ported programs, each start's program known by its micro code. At a draw start:

| Program | Start | Drawn by | What the draw leaves, by hand |
|---|---|---|---|
| tfrag A | the LOD starts 0x006 / 0x008 / 0x00a / 0x00c / 0x00e / 0x010 / 0x014 | the compute program (`mrp_tfrag_gpu.h`, rac1's plans), the entry found by its image | the clip flag cleared (tfrag_mrp.cpp `skip_state`) |
| shrub A | 0x063 | the packet's template (found at its set-up start, 0x011 / 0x015, by its header and tags), an instance record each | the instance block toggle, vf17..22, vf28 (shrub_mrp.cpp) |
| tie A | 0x000, 0x002 (the culling) | the draw's template (`TieDraw`, found by its registers, list and skeleton), its record | vf21 / vf22 rotated, the lists' ends, the colours in the buffer, the Q left, the culling's registers (tie_mrp.cpp) |
| tfrag B, shrub B, tie B; tie A 0x012 / 0x014, an alpha not 0x80, a fog with ADC; any draw the asset lacks | | the program, on the private VU1: its kicks as GS streams | (the program's own) |

The texture of a draw is the level texture its packet's prim names (the asset's `TexturePrim::texture`; a tie's by the prim
VU1 1 + 5 k whose TEX0 the buffer's A+D carries), never what the GS memory holds at the time: the game streams its
textures' levels 0 and 1 into a few slots each frame.

Which packet a tie's draw is: its list, tags and registers as the asset has them, among the packets of the class whose data the
list's UNPACK read, **and the packet that data belongs to** (`own_packet`; 15/12). Two packets of a class can be the same but for
their positions, which the matcher allows to differ (`dyn`: the game writes lists anew), and name other textures: 84 pairs in level
2 alone. By the class alone (`RAC3_MRPW_TIE_PACKET=0`) the first one found gave its textures to the other's triangles.
`tools/tie_twins` counts such pairs per level.

A shiny tie's second pass (start 0x012, additive) sends the class's last texture prim, the reflection, over the packet's: its texture
is told by the address the UNPACK read it from in the class's table (`tie_prim_texture`), not by the packet's list, which gave the
first texture again (level 2's round windows with rings instead of the reflected sky).

**The drawing** (`mrp_world_renderer.cpp`): per run of one GS state (the replica's runs), a multi-draw per kind: the GS
streams' vertices, the compute program's (its vertices XYZF2's words, STQ and RGBA as tfrag A kicks them), shrub A's and
tie A's templates evaluated in the vertex shader with the VU's arithmetic (the batch MRP's GLSL: `mrp_batch.h` kVuGlsl, tie
A's culling), each made into the replica's vertex as `gs_draw.cpp`'s `mk` makes it (the XYOFFSET off, the colour's bytes by
the drawing's own table, the window depth in double then toward zero) and placed by the replica's own vertex shader's
expressions. The fragment shader is the replica's (the texture functions, the alpha test and its fail modes, the GS's mip
level from Q, the fog, the render target's raw alpha and the blend's source alpha), sampling the level's textures from the
assets (texture arrays per size, every mip; level 0 with MMAG's filter, the levels below with MMIN's, as the replica's level
textures). The fog: `RAC3_MRPW_FOG` 1 (default) the GS's as the packets enable it, as rac1; 0 none; 2 as the replica
(`RAC3_GS_FOG`, off by default there).

Left out for now (rac1 has them; M7): the modern lighting, the LOD slider and the host's world decisions
(`mrp_world_static`, `mrp_lod`), the shadows, rac1's world projection (0) with its shared depth (M6), Vulkan, the resident lit
colours (the colours come with each draw).

### The proofs

- **The terrain's compute program against the CPU reference** (`RAC3_MRPW_TFRAG_VERIFY=1`, rac1's: each frame's vertices and
  triangles read back and compared with `tfrag_kick` run on the walker's VU1 memory at each draw, as the GS reads them: STQ,
  RGBA, XYZF2 with F and ADC; a triangle (c - 2, c - 1, c), or (c, c, c) where the reference's closing vertex has ADC): the
  reference run to frame 4000, 1302 frames, 8,808,602 vertices and 6,059,906 triangles, 0 differ; the tour to 12,100, 8095
  frames, 29,037,422 vertices and 21,594,092 triangles, 0 differ.
- **The scene against the real passes** (`RAC3_MRPW_SCENE_CHECK=1`, after rac1's `mrp_world_check`: the replica runs the
  world's programs, nothing dry, the batch MRP's world parts off; each draw start in the world ranges with its kicks recorded
  where the sink runs it, `vu1::g_start_hook`; the scene's draw starts in order with the kicks the CPU makes of them: tfrag
  A's by `tfrag_kick`, shrub A's by `shrub_kick`, tie A's from the asset's template by `tie_trace.h`'s `kick_vertex` and culling,
  the rest the walker's own program's; compared as the GS reads them: a PACKED register's bits, the tags whole):

  | Run | Frames | Draw starts (from the assets / run) | Qwords | Differ |
  |---|---|---|---|---|
  | the reference run, to 4000 | 1470 | 1,652,223 (1,614,782 / 37,441) | 352 million | 0 (no frame with another count or order) |
  | the tour, to 12,100 | 9512 | 6,063,513 (5,538,233 / 525,280) | 1.26 billion | 13 tfrag B 0x002 starts, 25 qwords |

  The 13: an XYZF2's ADC bit in tfrag B's first strip vertices, from the clip flags the program finds (tfrag A's drawn starts
  leave the flag register cleared, as the batch MRP's `skip_state`; its own residual, mrp.md "The ties' templates": one such
  start then). The scene's draw starts are the real ones in count and order everywhere.

### The pictures

Against the batch MRP (the same build, the replica's picture of the same frame; `RAC3_GS_FOG=1` for the batch MRP, so that both
apply the GS's fog), 960 x 720:

| Frame | Pixels differing | Max | What |
|---|---|---|---|
| reference 3500 | 20,473 (3.0 %) | 152 | textures of ties and shrubs (lamps, the buildings' tops) |
| reference 4000 | 20,335 | 148 | the same |
| tour 4500 | 79 | 18 | a tie's edge |
| tour 6000 | 17,891 | 42 | a building's texture (top right) |
| tour 7500 | 0 | | |
| tour 9000 | 9 | 1 | |
| tour 10500 | 155,783 | 198 | the dropship of the Rangers' scene (its textures) and the glows over it |
| tour 12000 | 64,375 | 154 | the round rocks, the domes' lamps, a cliff |

Pictures (PNG, scratch, not versioned): `scratch/m4/ref_mrp1_3500.png` / `ref_batch_3500.png` and `tour_{mrp1,batch}_<frame>.png`,
side by side with the difference in `scratch/m4/cmp_*.png`.

The cause is the textures' content, not the geometry (the scene's kicks are the programs'), the colours, the depth or the GS
state: where the pictures differ, the batch MRP samples what the replica's GS memory holds at the kick, the world renderer the
level texture the draw's packet names, from the assets. RAC3 streams its textures' levels 0 and 1 into a few slots of GS memory
each frame (level-core.md "The check": TBP 0x31fc..0x341c; a level not placed there gets base block 0). `RAC3_MRPW_TEXCHECK=1`
(with the scene check) pairs each draw start's triangles in the replica with the scene's runs of that start and compares the
replica's picture with the named level texture's: the reference run, 1,527,725 (draw, TEX0, picture): 479,554 the same;
1,009,182 at block 0 (never sampled: a debug colour for such levels changed no pixel of the frame); 38,626 in the streaming slots
where the replica's picture is no exported texture of the level, nor the named one's texels under another palette (a slot read
while its texels were being replaced: level-core.md found 37 such pictures in the replica's cache). The tour: 9,607,783 pairs, 2,530,130 the same, 3,082,172 at block 0, 3,995,481 in the streaming slots (50,498 of them another
level texture's picture: the slot's texture before), the levels below them the asset's at level 2 in 96 % of the cases and at
level 1 in 12 %. Most of those levels are not what the pixels sample (the GS's level from Q: tour frames 7500 and 9000 are the
same pictures), so these counts bound the cause rather than measure the pixels; which of the two the PS2 shows where they
differ (the slot's texels in time, or not) is level-core.md's open question, the replica's ordering of the uploads.

Found by these pictures and fixed: a packet the asset has in two classes (the same geometry, other textures) was taken for the
first (the near rocks of frame 3500, a pillar of 7500); the walker now tells them apart by the class whose data the packet's
UNPACK read (the capture keeps each REF's EE address; level 1's class pointer tables, level-core.md).

Other sources, small: the AFAIL split's runs begin again at a WorldMark (the replica's run before it and the world's first are
two runs, not one: only where they overlap with the alpha test's fail mode writing one buffer); a culled-out tie run still
splits the batches (the batch MRP drops it, mrp.md); the 13 tfrag B starts above.

With the defaults (the batch MRP draws no fog, `RAC3_GS_FOG` off; the world renderer the GS's, `RAC3_MRPW_FOG=1` as rac1's) the
fog adds its own difference: about 318,000 pixels at frame 3500, by up to 37 (`RAC3_MRPW_FOG=2` follows the replica's switch).

### The timings

`RAC3_FRAME_PROF=1`, gameplay frames 3000..3720, three runs of each interleaved on a machine shared with other builds (its
load 6..15 out of 24 threads: every figure is about twice an idle machine's), milliseconds a frame:

| Run | Batch MRP: update / sink / display / wall | rac1's world: update / sink / display / wall |
|---|---|---|
| 1 | 21.9 / 20.7 / 11.0 / 25.8 | 14.7 / 8.5 / 7.3 / 15.3 |
| 2 | 24.6 / 19.0 / 10.3 / 26.3 | 25.0 / 11.8 / 9.3 / 25.2 |
| 3 | 13.0 / 11.9 / 7.2 / 15.8 | 13.4 / 6.4 / 6.8 / 14.1 |
| the tour, to 12,100 | 17.8 / 14.7 / 8.4 / 20.0 | 15.6 / 7.8 / 6.7 / 16.5 |

The DMA sink's thread does about half the work (the world's ranges dry: no UNPACK, no program, no batch); the drawing about the
same; the frame (wall) no slower in any pair. The scene's worker (its own thread): 3.9 ms a frame over the tour (the reference
run's busier gameplay 5..6), rac1's walk on the bytes the DMA read: the VIF unpacking, the set-up starts on their programs (tie A's
0x008 / 0x00a most), the asset lookups. The drawing: about 1000..1500 runs of one GS state a frame, 2000..3000 multi-draws.

First sight: nothing is traced at run time (the batch MRP traces a tie or shrub template, or decodes a texture from GS memory,
the first time one is drawn); the level's asset and textures are read once, at its first world frame (the asset 60..200 ms on
the scene's worker, the textures on the GL's thread): read at the level's load since M5 (`rac3-preload`; the textures' GL arrays
still made at the first frame, 11 ms).

## rac1's moby renderer in RAC3 (M5)

rac1's `mrp_scene` and `mrp_moby_renderer` ported to `src/render/` (`mrp_scene.{h,cpp}`, `mrp_moby_renderer.{h,cpp}`), drawn the way
M4 draws the world: captured from the VIF1 stream at the packet's kick, run dry in the replica, walked on a private VU1, drawn at
marks in the replica's order with its GL state. On with the world (`RAC3_RENDERER=mrp1`; `RAC3_MRPM=0` or the Rendering tab's
checkbox leave the mobys to the batch MRP, as M4).

- **The scene** (`mrp_scene`, rac1's observers on M2's hand ports): `g_moby_draw_observer` (the draw loop 0x43ea78, at each moby's
  skinning record) gives the moby, its class (+0xaa), flags, its chain parts [begin, end) in the frame packet, the record (the
  scratchpad's copy: parts, light rows), the detail and the deferred pass; the frame hooks' pose observer (0x3f6ff0) matches each
  pose to its moby by the ring's place. Kept with the draw frame's pass notes, it travels with the capture of that packet.
- **The capture** (`mrp_world_scene.cpp` `scene_vif1_stream`): the frame hooks now note the moby passes (0x438120, 0x4009b8) and
  the draw loop (0x43ea78) too. The pieces of a moby pass's range are captured whole (its program's MPG, its constants, the textures'
  upload jump); those inside a draw loop's range are dry (each piece knows the scene's moby whose chain it is), a mark (a type-10
  `WorldMark`) at each stretch of dry pieces. In those spans the replica still turns the VIF's double buffer at each skipped program
  start (`DrySpan::dbuf`: TOPS / TOP / ITOP as a start does), and it reads the pictures of the TEX0s the V4-32 UNPACKs carry (the
  texture prims' A+D) from its GS memory there (`WorldMark::textures`).
- **The walk** (`rac3-mscene`, beside the world's): the moby range on a VU1 of its own (the moby program reads nothing the world's
  ranges leave: the scene check below finds the same 0 differences walked apart as walked after them, `RAC3_MRPM_PARALLEL=0`). The
  set-up starts (0x000) run on the ported program. At a plain draw start (0x00e at XTOP, 0x00c at 0x164) the packet the buffer
  holds is found in the assets (`mrp_moby_renderer.cpp` `moby_find_packet`: first where the header's UNPACK read it last, else in
  the scene's moby's class, else in any class) and checked word for word against what the program reads (the words the setup's
  trace recorded, but the texture prims' A+D data, which the load and the frame rewrite); its template is the asset's kick program
  (`make_moby_tpl`: the batch MRP's plan of the runs, each A+D qword placed in the prims, its register lanes as kicked: the program
  writes a prim's first register itself); its record the constants (rows, offset, numerator, fog's floor, the Q found) and the
  slots' positions and colours as the skinning left them in the chain. What it leaves is the batch MRP's `skip_state` (vi13 and
  0x3d0.x, the header's first index, vf27 per kick, Q). The clipping starts (0x00a / 0x008) and any packet the assets lack run on
  the program, their kicks GS streams (M4's), their textures named by the packet's prims.
- **The textures**: the level's moby textures (`moby/level<N>/textures.mrpt`, table 3) through the class's remap, an armor's own
  (`moby/armor/<k>.mrpt`, tables 4..) by the prim's local index; a prim the assets do not name (its stored TEX0 -1 / -2 / -3, a remap
  of 0xff, the 12 textures with no data, the TOC's fourth header's classes) takes the replica's picture of its TEX0 read at its
  UNPACK (level 0; a GL texture per picture, kept while used).
- **The drawing** (`mrp_world_renderer.cpp`, the world's): a run kind more (`RunKind::Moby`), its vertex shader the batch MRP's
  moby model on the world renderer's descriptors (`mrp_moby_renderer.cpp` `kMobyVsMain`), the replica's vertex and fragment.

**The fallback.** A moby whose class the assets lack (on level 1, class 71: no packet table, its mesh elsewhere; class 3412 and
6306, whose packets are the fourth header's and class 7938's, are found there) is drawn by its real program: its starts run on the
walker's VU1, their kicks drawn as the replica draws them (GS streams, the GS memory's pictures). `RAC3_MRPM_FALLBACK=replica`
leaves instead the whole frame's moby ranges to the replica when a moby's class is not in the assets (rather than one moby's
draws: the moby program's starts leave state the next start reads - the Q, vi13, the output buffers - which the replica would not
have for a moby after a dry one), and so does a frame whose assets are not loaded yet.

Left out (rac1 has them; M7): rac1's GPU skinning from the poses and its "original lighting" in the vertex shader (the skinning
stays the EE's, the game's routine or the batch MRP's CPU reference in its place; the poses are observed and matched, not used), the
modern lighting, the LOD slider, the shadows' casters, the emissive surfaces, projection 0, Vulkan.

### The proofs (M5)

- **The scene against the real moby program** (`RAC3_MRPW_SCENE_CHECK=1`, the check M4's world has, now over the moby ranges too:
  the replica runs every program, `RAC3_MRP_MOBY=0`; each moby draw start in the would-be dry spans recorded with its kicks; the
  scene's: the CPU's kicks of the asset's template (`moby_trace.h` `kick_vertex`, the draw's A+D values), the walker's own for the
  program runs; compared as the GS reads them, a GIF tag's REGS words past NREG left out - the moby program's A+D tag carries in its
  high half what its buffer held, other programs' leftovers, which the walker's VU1 does not have):

  | Run | Frames | Moby draw starts (from the assets / run) | Differ | The world's |
  |---|---|---|---|---|
  | the reference run, to 4000 | 1460 | 471,479 (454,589 / 16,890 the clipping's) | 0 | 0 of 1.64 million |
  | the tour, to 20,000 | 13,252 | 2,998,721 (2,409,600 / 284,574 the clipping's, 304,547 the packets the assets lack) | 0 | 373 tfrag B starts (517 qwords: M4's ADC bit) |

  One frame of the tour has another count of starts: 13,252, the level change (the capture reads level 2 at the kick, its scene is
  not built; the replica's 7 moby starts there have no scene's). The moby range walked after the world's on one VU1
  (`RAC3_MRPM_PARALLEL=0`) or on its own: the same 0 on the reference run.
- **The replica's fallback** (`RAC3_MRPM_FALLBACK=replica RAC3_MRPM_FALLBACK_CHECK=1`: the frames whose moby ranges are left to the
  replica, their starts against the walker's runs of them, which has the whole stream): the reference run to 4000, 1438 of 1460
  frames left to it (classes 71 and 3412), 470,547 starts, 0 differ.
- **The textures** (`RAC3_MRPW_TEXCHECK=1` with the scene check, now for the mobys): the reference run to 4000, 100,737 (draw, TEX0,
  picture) the named level texture is the replica's picture; 309,371 not, all of them at TBP 0 (level 0 not resident, never
  sampled: M4's world's case); 96,593 named the GS's picture. Their level 1 (MIPTBP1, the level the game streams) the asset's in
  66,304 of 208,284 pairs to 3600, level 2 in 205,128: the streaming slots' question of M4.
- Batch mode unchanged: the default run's picture at 3500 is M4's final one, 0 pixels; `RAC3_MRPM=0` (the world alone) M4's mrp1
  picture, 0 pixels.

### The pictures (M5)

Against the batch MRP (`RAC3_GS_FOG=1`) and against M4's mode (`RAC3_RENDERER=mrp1 RAC3_MRPM=0`: the world the same, the mobys the
batch MRP's), 960 x 720:

| Frame | vs the batch MRP | vs M4's mode (the mobys alone) | M4's mode vs the batch MRP | What |
|---|---|---|---|---|
| reference 3000 | 19,439 (max 152) | 717 (max 2) | 20,101 | the world's textures (M4); a small moby's colours |
| reference 3500 | 19,488 (152) | 1,029 (34) | 20,473 | a small moby at the right (its level 1, streamed) |
| reference 4000 | 19,514 (152) | 880 (21) | 20,346 | the same |
| tour 4500 | 79 (18) | 0 | 79 | a tie's edge (M4) |
| tour 6000 | 1,039 (42) | 16,852 (23) | 17,891 | M4's "building's texture top right" is a moby's: now the replica's picture |
| tour 7500 | 0 | 0 | 0 | |
| tour 9000 | 9 (1) | 0 | 9 | |
| tour 10500 | 147,922 (198) | 7,861 (4) | 155,783 | the dropship (M4); a Ranger under the smoke, by up to 4 (not identified) |
| tour 12000 | 64,091 (154) | 284 (2) | 64,375 | the rocks, the domes' lamps (M4) |

Pictures (scratch, not versioned): `scratch/fix/m5t_{mrp1,batch,m4}/shot_<frame>.ppm`, `scratch/m5r/{a5,b5,m4_}_<frame>.ppm`.

### The timings (M5)

`RAC3_FRAME_PROF=1`, milliseconds a frame (update / the sink's VIF, VU1, replica / display / wall), the machine's load 2.5..5.6:

| Run | Batch MRP | rac1's world (M4's mode) | rac1's world and mobys |
|---|---|---|---|
| reference 3000..3720, run 1 | 9.5 / 8.5 / 5.8 / 11.7 | 11.0 / 4.0 / 3.5 / 11.0 | 11.7 / 3.3 / 5.7 / 11.7 |
| run 2 | 10.2 / 8.7 / 4.3 / 9.3 | 11.3 / 5.3 / 4.8 / 11.7 | 11.0 / 3.3 / 6.7 / 11.3 |
| run 3 | 9.7 / 9.0 / 5.0 / 11.3 | 10.8 / 7.0 / 4.8 / 9.7 | 11.7 / 3.3 / 5.2 / 9.8 |
| the tour, to 12,100 | 7.3 / 6.4 / 3.2 / 8.3 | | 8.2 / 2.6 / 4.0 / 8.3 |

The sink's thread does a third of the batch MRP's work (the mobys' ranges dry as well); the drawing about 1 ms more (it waits for
the scene at its first mark); the frame (wall) the same. The scene: the world's walk 3.8 ms a frame over the tour, the mobys' 3.2 ms
beside it on `rac3-mscene` (before it was walked apart, after the world's: 9..11 ms, the drawing waiting for it; about a quarter
of the mobys' walk is the packets' word-for-word check). The level's world and moby assets and texture files are read at the level's load
(115 ms on `rac3-preload`); the textures' arrays are made at the first frame drawn (11 ms on the GL's thread).

## The sky, the particles, projection 0 (M6)

renderer-port.md M6 has how (the effects' ranges captured and walked on a VU1 of their own, the shared depth in the GS's Z,
projection 0 from the game's view). Its end (2026-11-03): the tfrag A draws' replay before a tfrag B start, the check's starts
attributed to their span's capture, rac1's renderer the default.

### The proofs (M6)

| Run | Captures | World draw starts (assets / run) | Differ | Mobys | Particles |
|---|---|---|---|---|---|
| the reference run, to 4000 | 1460 | 2,115,817 (2,057,351 / 58,466) | 0 | 0 of 471,479 | 0 of 4,375 |
| the tour, to 20,000 | 13,252 | 11,231,599 (9,783,201 / 1,448,398) | 362 tfrag B starts, 496 qwords (M6's pause: 373 / 517) | 0 of 2,998,752 | 0 of 151,375 |

The 362: tfrag B's first strip's ADC bits, from VU1 state the previous frame's moby and effect programs left (vf28, three memory
ranges), which the world's walker, walked apart from them, does not have (renderer-port.md M6). One tour capture has another count
(the level change: 7 moby starts). Pictures: the defaults are M6's pause's (0 pixels at 3000 / 3500 / 4000, rac1's renderer and the
batch MRP with `RAC3_GS_FOG=1`, both before and after M7's code).

### The timings (M6)

`RAC3_FRAME_PROF=1`, the reference run's gameplay frames 3000..3720, three runs of each interleaved on an idle machine (load
2.4..3.0), milliseconds a frame (update / the sink's VIF, VU1, replica / display / wall):

| Run | Batch MRP | rac1's renderer |
|---|---|---|
| 1 | 10.4 / 9.4 / 5.9 / 12.3 | 11.6 / 3.3 / 7.0 / 11.9 |
| 2 | 10.3 / 8.4 / 5.4 / 11.3 | 11.9 / 3.6 / 7.0 / 12.1 |
| 3 | 9.7 / 9.1 / 5.7 / 11.5 | 11.7 / 3.7 / 7.6 / 12.1 |

The frame (wall) the same; the sink's thread does 40 % of the batch MRP's work; the game's thread about 1.5 ms more (the capture at
the kick, the tfrag A draws' snapshots) and the drawing about 1.5 ms more (it waits for the scene at its first mark: the world's
walk 4.5..4.7 ms a frame, the mobys' beside it). Headless, unpaced: at 60 Hz both leave the frame half idle.

## The Graphics settings (M7)

[settings.md](settings.md#graphics) has the rows; here what they do to the drawing.

- **The view's shape** (`src/host/gs_display.cpp` `frame_viewport`): 4:3 (as before), 16:9 or the window's, with black bars or
  stretched. Wider than 4:3: `Viewport::xscale` = 4:3 over the view's shape (the 2D drawn on the 4:3 frame in the middle, rac1's
  rule; a 2D primitive over the frame's whole width or height reaches the view's edges), `xscale_3d` 1 (the projected 3D, and now
  the strips that copy the 3D's frame-sized target to the screen, over the view's whole width). Movies keep their 4:3 box.
- **The widened view** (`src/render/view_widen.{h,cpp}`; the double run, the default): the draw frame (0x4010d0, the outermost hook) runs twice from the same
  state: widened on a journal (RAC3's projection set-up 0x3ffac8 run again as a hand port, `projection_setup_scaled`: the game
  derives its y tangent from x, so the original cannot widen x alone; x times the widening and the field of view, y times the field
  of view; the frame draws in that view: the VU programs' constants, the passes' culling, the EE's effects, the frame hooks' notes
  and the observers), its bytes and the registers, VU0, the hardware's and the kernel's state then put back; then in the game's own
  view, quietly (`hw_dma_quiet`: the FIFOs' quadwords dropped; its transfers silent, `hw_dma_silence`; the frame hooks quiet, the
  moby draw observer off). The packet (sent at the next frame's start in five parts, the DMAC stopping at its IRQ tags; the game's
  DMA handler starts each next part) goes to the sink as the widened run built it: at each part's start (`g_dma_kick_observer`) the
  widened run's part is walked from memory as that run left it (`hw_dma_walk_copy`: the DMAC's registers left as they are, no
  interrupt; the packet, the scratchpad and the bytes the game has not written since), memory put back, and the game's own transfer
  walked silent. (Since M31 the part's walk reads those bytes from images beside memory - a page table the walk reads through,
  `g_dma_page_table` - and memory is not written at all: `RAC3_PERF_VIEW_OVERLAY`, performance.md "M31".) The port of 0x3ffac8 is checked against the original at every draw frame (`RAC3_VIEW_PROJ_CHECK=1`: the reference
  run to 4000, over 1,000 draw frames, every byte both write the same). Projection 0 takes the widened run's tangents
  (`view_window_tangents`), so its NDC scale stays 1: the VU's screen points are already the widened view's. Testing:
  `RAC3_VIEW_DEBUG=1` (every 60 draw frames: the runs' bytes, the pages that differ, the packet's parts), `RAC3_VIEW_FORCE=1` (the two
  runs at 4:3 too: the picture as the game's own).
- **The single run** (M15, `RAC3_VIEW_RUNS=1`, not the default; settings.md "The single run"): the draw frame once, as steps each run twice in a row - in
  the game's own world, quietly, then widened - with the own world kept beside the picture's (memory and the scratchpad by byte, the
  packet buffers by page, the registers, VU0, the hardware's registers) and put in memory at the frame's end, the picture's bytes kept
  for the packet's parts as the double run keeps them: the game's state the 4:3 game's but for bytes of the frame packet buffers, the
  pictures the double run's, not faster on the tour. The tools: `RAC3_VIEW_ORACLE=1` (the
  double run, its first run the single run without the own runs; `[view-oracle]` lines), `RAC3_VIEW_ORACLE=2` (the single run against
  the game's own run of each frame from the same state; `_SHOW`, `_ALL`), `RAC3_VIEW_TRACE_ADDR`, the access map and the read / write
  watches (`runtime/kernel/ee_read_watch.h`), `RAC3_RAMHASH_MASK`, `RAC3_RAMHASH_FILE`.
- **The HUD in the frame-sized target** (`runtime/gs/gs_draw.cpp`, M7 part 3; M8: with the frame's sections noted, the 2D there is the
  HUD block's primitives only, below "The sky gap"): RAC3 draws its HUD into the frame-sized target with
  the 3D, then copies the target to the screen in strips over the view's whole width: in a widened view the HUD was stretched with
  the 3D (at 32:9 to the picture's left). The 2D drawn into that target (FBW the display's; not a VU kick, not Z-tested inside the
  view's depth, not a copy of the target, not a piece of an effect over the frame's height: the haze and the clears are drawn in
  32-pixel strips from line 0 to 415) is narrowed there about the target's centre (`Viewport::xscale`, as the screen's 2D), so the
  strips bring it back to the 4:3 frame in the middle. Defaults: nothing changes (only with `xscale` < 1 and `xscale_3d` != `xscale`).
- **Render Resolution**: the frame-sized render targets (FBW the display's) at the view's pixels times the percentage
  (`RenderTarget::kx / ky`; a target's GS size kept as `lw / lh`, its drawing's `uFb`, its sampling's texel units, its scissors scaled,
  its depth read back for the lens flare and its colour for the pause menu's stored picture in GS pixels, the nearest). Before M7 the
  3D was drawn at 512 x 512 whatever the window (found here: the world renderer's marks into that target, `RAC3_MRPW_TARGETDBG=1`).
- **The HUD's side elements** (M8, `src/render/hud_wide.h`, settings.md "HUD"): with the HUD row wider than 4:3 in a widened view,
  the primitives a corner panel's GUI screen drew (`Primitive::hud` 1 / 2, from the frame packet's bytes noted where the screen's
  draw ran, handed to the replica with the VIF1 stream's pieces: `Gs::set_stream_hud`) are moved by `FB_W / 2 x (min(hud_widen, 1 /
  xscale) - 1)` frame pixels, rounded to whole window pixels, before the 2D's narrowing (in the frame-sized target, `rt_2d`, or on the
  screen, the scissor moved with them); not the projected 3D, not a primitive over the frame's whole width or height. Defaults:
  nothing noted, nothing moved.
- **Texture Detail Full** (rac1's renderer): the GPU's level of detail from the texture coordinates' derivatives over the levels
  the texture has (`textureQueryLod`, clamped to its `uMipN`); Original the GS's level from Q, as before.
- **The window** (`src/host/main.cpp`): Display, Window Size, V-Sync and the Frame Rate Cap applied at the start and when they
  change (`Pacer::apply`; at 30 two game frames a picture, the game still 60 a second).

### The proofs (M7)

- The defaults: the reference run's pictures at 3000 / 3500 / 4000, rac1's renderer and the batch MRP (`RAC3_GS_FOG=1`), against M6's
  pause's: 0 pixels each, before and after the render targets' scaling and the widened view's code. A headless run reads no
  preferences.
- Render Resolution x1.50 and Texture Detail Full at 1280 x 960: EE memory at frame 3500 the same as the defaults' (8 bytes: the IOP
  clock's minutes, as between any two runs).
- The widened view, pictures at frame 3500 (scratch, not versioned: `scratch/m7/s*_3500.png`): 16:9 (1280 x 720), 21:9 (1680 x 720),
  32:9 (2560 x 720), 16:9 with the field of view x1.50, the batch MRP at 16:9, 16:9 at x0.50 / x1.00: the scene wider, its proportions
  the 4:3 picture's, the subtitles' box and the HUD on the 4:3 frame in the middle. With the two runs (scratch/m7c): 16:9 and 32:9 at
  3500 / 4000 the scene wider with every moby (Ratchet, the enemies, the crates, the shots).
- The widened view's game state (settings.md): `RAC3_RAMHASH=1` and `RAC3_RAMDUMPS`, 4:3 against 16:9, 32:9 (Fill Screen at
  1920 x 540) and the field of view x1.50, one run at a time: the reference run to 4000, every frame's hash the same, the dumps at
  3000 / 3500 / 4000 the same but for the IOP clock's 4 bytes (0x140b05, 0x140b06, 0x1d4be1, 0x1d4be2); peak memory 0.60 GB at 4:3,
  0.65 GB widened (48 s at 4:3, 70 - 84 s widened, unpaced). The tour to 20,000: every frame's hash the same but frames 10,425 to
  10,428 in each widened view (the sun flare's occlusion share 0x1e1a88 and the flare's sprites: settings.md), the dumps at 10,000
  and 20,000 the same but for the IOP clock's bytes; peak memory 0.88 GB at 4:3, 0.90 - 0.94 GB widened (244 s at 4:3, 476 - 506 s
  widened). The 4:3 runs before and after this work: the same hashes at every frame (the hand port of the Options page's start, off
  headless, does the original's work).
- M7 part 3 (2026-11-04, the HUD in the frame-sized target, the single run's code beside the default double run): the same proofs
  again with the double run, one run at a time: the reference run to 4000, every frame's hash the same at 16:9, 32:9 and FOV x1.50,
  the dumps at 3000 / 3500 / 4000 the same but for the IOP clock's 4 bytes (36.5 s at 4:3, 62.7 / 67.9 / 64.6 s widened; peak
  0.62 / 0.65 GB); the tour to 20,000, every frame the same but 10,425 to 10,428 in each widened view (the flare), the dumps at
  10,000 / 20,000 the same but for the IOP clock's bytes (206 s at 4:3, 384 / 416 / 395 s widened; peak 0.88 / 0.92 - 0.94 GB).
  Pictures: 4:3 the same as before (0 pixels: the reference run's end, the tour's 5000 / 9000 / 13,000 / 17,000; FOV x1.50 in a 4:3
  window too); 16:9, 21:9 (1680 x 720) and 32:9 (1920 x 540) at the tour's 5000 / 9000: the world, the mobys (the enemies, the
  crates, the shots), the sky and the particles (the acid's green clouds) over the bands, the HUD on the 4:3 frame in the middle
  (before: stretched with the 3D). Seen and not fixed: at the tour's 13,000 (the level's end cutscene) a narrow column without
  the sky left of the middle at 16:9 and 32:9. Narrowed down (2026-11-04, headless tour to 13,000 at 32:9, 1920 x 540): the
  column is black (nothing drawn: neither the sky nor anything behind), x 849..867 at the picture's row 30, 838..873 at row 200,
  just right of the edge of the big dark moby on the left, with a 4-pixel black band at the right edge (x 1916..1919) too; **the
  same pixels with the batch MRP** (`RAC3_RENDERER=batch`): not rac1's renderer's (M8 traced it further: the EE / VU1 output there is
  the same as at 4:3, below "The sky gap"). Not fixed; the next step
  would be the draws covering that column in the replica's trace (`RAC3_GS_DISPLAY`) at frame 13,000. (`RAC3_DEVMENU_DO`'s
  `hide` / `filter` did not act in that headless run: the debug menu's actions need its tools.)
  The single run (`RAC3_VIEW_RUNS=1`), the tour 4:3 against 16:9 with `RAC3_RAMHASH_MASK` (settings.md "The single run"): 3,540
  frames of 19,531 differ, the first at 3079 (378 s at 4:3, 418 s at 16:9).
- The lens flare's occlusion queries in a widened picture (`store_z_hook`): read where the widened picture has the 4:3 point; the tour
  at 16:9 differed from 4:3 at 552 frames without that, 4 with it.

## M8: the HUD's wide layout, Level of Detail, the sky gap, performance (2026-11-04)

[settings.md](settings.md#graphics) has the rows (HUD, Level of Detail); here what they do to the drawing and how they were proved.
Every run headless, one at a time, capped (`systemd-run --scope -p MemoryMax=8G`); the machine shared with other projects' builds
and runs throughout (load 4 to 7), so no timing below is a measurement of an idle machine.

- **The HUD's corner panels** (`src/render/hud_wide.h`): found with `RAC3_HUD_LOG=1` on the tour (the HUD block's calls and the
  calls by address inside them, with the bytes each appended and the replica's box of their primitives): the GUI's draw 0x433370
  draws the quick select ring (its 8 sliders 0x4c9208, sprites 0x4c9528: x 34..214, y 110..312), the slots 0x41d750 nothing on level
  1's routes, the GUI screens' list 0x4752b8 four screens through 0x519d48: 0x221480 the bolts (x 390..500, y 14..59), 0x221d18 the
  ammo (x 12..169, y 14..123), 0x221804 the health (x 179..332), 0x22222c (nothing drawn there). The bolts' and the ammo's screens are
  moved to the HUD box's corners, the rest stays (the ring included, as rac2 keeps its quick select).
- **Level of Detail** (`src/render/view_lod.h`): the picture's run with the passes' LOD distances scaled (settings.md); the draw
  distances not scaled, the packet's room (with them scaled x8 at 4:3 and x16 at 32:9 the moby pass dropped the hero and the enemies
  at its list's end: the world passes before it had filled the 1.5 MB buffer). The packet's use at the reference run's 4000, 32:9,
  Maximum: 0.94 MB widened against the game's own 0.62 MB (the double run's debug line, `RAC3_VIEW_DEBUG=1`).

### The proofs (M8)

- The defaults: the reference run's picture at 4000 (4:3) 0 pixels from before M8 (e56b6f5's binary), RAM the same at every frame
  (`RAC3_RAMHASH`). In a widened view with the HUD 4:3 Original: before the sky gap's fix the pictures at the tour's 5000 and 9000 were
  0 pixels from before M8; the fix changes the EE effects' places there (below, "The sky gap").
- The HUD at 32:9 / HUD 32:9 and 16:9 / Fit Screen: the reference run to 4000, every frame's hash the same as 4:3 (3,994 frames); the
  tour to 20,000 at 32:9 / HUD 32:9, every frame the same as 4:3 but the four flare frames 10,425..10,428 (M7's exception), the 4:3
  tour the same as M7's (19,983 frames). Pictures (scratch, not versioned): the ammo panel at the left edge, the bolts and the bolts
  just picked up at the right edge, the health in the middle (tour 3000..3650 and 9000).
- Level of Detail: the reference run to 4000 at 4:3 / High and 32:9 / Maximum, every frame's hash the same as Original's (3,994
  frames each); the tour to 13,100 at 4:3 / Maximum, every frame the same as Original's (13,087 frames). Pictures at 4000: the cliffs'
  edges and the distant ties at their nearer models (201,349 pixels differ at 4:3 / Maximum, 168,889 at 32:9), the mobys all there.
  The scene check at Maximum (`RAC3_MRPW_SCENE_CHECK=1`, the reference run to 4000): 2,735,023 world draw starts (2,669,362 from the
  assets, 65,661 on their program; at Original 2,115,817), 0 differ; the mobys 0 of 663,175 (at Original 471,479).
- The performance changes below: in every run above (the defaults' pictures and hashes the same as before M8).

### Performance (M8)

rac1's performance work (its docs/performance.md) that applies to what RAC3 ported: the VU1 port lookup's cache was there already
(`vu1.cpp` `code_is`: a range's content seen before is a memcmp), the GS replica's page tables and an indexed texture's CLUT decoded
once per entry too. Ported:

- **The EE journal's pages appended as they are** (rac1's PERF_COPIES; `runtime/kernel/ee_memory.cpp` `journal_touch`;
  `RAC3_PERF_COPIES=0` as before): a page saved by the journal is appended to its store, not zero-filled first and copied over. The
  widened view's picture run (and Level of Detail's) journals every draw frame (about 370..480 pages a frame at the reference run's
  4000, `RAC3_VIEW_DEBUG`).
- **The XGKICK's packet read in place** (rac1's PERF_XGKICK; `runtime/vu/vu1.cpp`; `RAC3_PERF_XGKICK=0` as before): the packet is
  handed to the GS from VU1's data memory when it does not wrap past its end, not copied into a vector allocated for each kick.

Both leave the pictures and the game's state as they were (the defaults' runs above). **Not measured**: the machine was never quiet
during this work (other projects' compilers and runs, load 5 to 16), so no timing is given; rac1 measured them below its noise
(< 0.1 ms) on its own machine. The world's alpha test held opaque and the tie / shrub instances' memo: ported in M9 (below,
"Performance (M9)").

### The sky gap at the level-end cutscene (fixed)

At the tour's 13,000 (the level-end cutscene, mode 2) at 16:9 and 32:9 a column right of the big dark wall moby on the left was pure
black (32:9, 1920 x 540: x 849..867), with both renderers. Traced with `RAC3_GS_PROBE` (testing: the primitives covering a point of the
last drawing, their vertices, textures and notes; `RAC3_GS_PROBE_SKIP` leaves primitives out) and `RAC3_HUD_LOG=2` (every frame's
elements): the EE's and VU1's output there is the same as at 4:3 (the sky's EE triangles, the wall's side face from its clipping
draws, start 0x00a: the same vertices but for x, the same ST, Q, Z, colours and texture content) - M7's guess, "the widened run's
output", did not hold. The column was the host's doing: the frame-sized target's 2D test (M7 part 3: not a VU kick, not Z-tested inside
the view's depth, not over the frame's height) also took for 2D what the frame's 3D section draws by the EE without a depth test, and
narrowed it; among it a quad the effects' quad drawer 0x405a58 draws in the 3D section (a dark box with a face at the frame's top left:
*hypothesis*, a monitor outside the 4:3 view, drawn only in the widened one; at 4:3 nothing there). Narrowed toward the middle, its
right edge came out 5 target pixels past the wall's: the black column. The fix (`gs_draw.cpp`, `src/render/hud_wide.h`): in a widened
view the draw frame's sections are noted as the HUD's elements are - its 3D section (from its start to the HUD block, render_frame's
part 10) and the HUD block (the GUI's draw, the slots, the GUI screens, the help messages, the cutscene's subtitles 0x402d50) - and
with the frame noted (a type-11 marker among its primitives, `Gs::set_stream_hud`) the frame-sized target's 2D is the HUD block's
primitives only; a frame not noted (another level's code, `RAC3_HAND_PORTS=0`) keeps M7's test. The 4-pixel black band at the
picture's right edge (x 1916..1919) is now 2 pixels (1918..1919): fixed in M9 (below, "The black band at the right edge"). The same test had narrowed other EE effects of
the 3D section in widened views (M7's pictures): at the tour's 9000 at 32:9 the glow inside the glass case was drawn out of it, left of
the case, and the green beam's piece toward the middle; now at their places in the widened view (8,483 and 33,803 pixels changed at the
tour's 5000 and 9000). At 4:3 nothing changes (the target's 2D is narrowed only in a widened view).

### The pause menu in a view already widened (fixed, 2026-11-04)

Pausing (START) while the view was already widened (16:9 or 32:9) gave a fully black picture for as long as the menu was open
(`scratch/m8/pause_test.sh`; the same with the build before M8). The cause: the pause menu (mode 3, 0x401918) draws without the draw
frame 0x4010d0, so no new picture was made, and the widened view's kick observer (`view_widen.cpp` `on_kick`) took the pause menu's
packets - built in the same two packet buffers - for the last two draw frames' packets: their first part already sent, so nothing was
sent, and the game's own transfer silenced. The fix: a frame start (0x4c1d30) sending a packet from a buffer whose picture's first part
went already is a packet no draw frame built: that picture and the earlier ones are dropped and the transfer goes as it is. The HUD's
notes (`hud_wide.cpp`) had the same stale match - the menu's primitives taken for the 3D section (side 5) and not narrowed, the menu
stretched with the view - and are dropped there too (`hud_wide_packet_unnoted`).

Proofs (`scratch/m9`, the reference run's pads, START at 3000 and 3300): the pictures at 16:9 (1280 x 720) and 32:9 (1920 x 540): the
stored frame (the widened scene, darkened) over the view, the menu on the 4:3 frame in the middle; back in the game at 3400 the widened
scene. 4:3: the pause pictures at 2990 / 3100 / 3200 0 pixels from before (main 33e7f2f), RAM the same at every frame (3,216 frames);
the reference run to 4000, 4:3 against 33e7f2f and 32:9 against 4:3, every frame the same. **The game's state during and after a pause
in a widened view**: the pause menu stores the frame (512 x 416, CT24) into EE memory at 0x6dc000..0x778000 (the second packet buffer's
end), read back from the host's picture, so those 638,976 bytes are the widened picture's pixels; they are only sent back to the GS
and stay in memory after the pause until packets overwrite them. They differ between the two renderers at 4:3 as well (rac1's renderer
against the batch MRP, the same run: 797 frames differ there and only there): they are the picture, not the game's state. With them
left out (`RAC3_RAMHASH_MASK=6dc000-778000`), the run with the pause to 3800: 16:9 and 32:9 the same as 4:3 at every frame (3,799 /
3,798 frames). Peak 0.64 / 0.67 / 0.69 GB (4:3 / 16:9 / 32:9). **Not verified in a window** (every run headless).

### The black band at the right edge (fixed, 2026-11-05)

A column (1 at 960 wide, 2 at 1920) at the picture's right edge and a row at its bottom stayed black, at 4:3 too. The strips that
copy the frame-sized target to the screen are drawn with the HUD's half-pixel offset, x -0.5 .. 511.5, y -0.5 .. 447.5: the GS samples
each pixel at its integer coordinates, so they cover every column and row of the frame; GL samples at the pixel's centre, so the
frame's last half pixel was left out. The fix (`gs_draw.cpp`): the strip reaching that last half pixel is carried to the frame's edge,
its texture box with it (the target's last texels).

Proofs (`scratch/m9`, headless, capped, one run at a time; main 0a84626 against the fix):
- the reference run to 4000: RAM the same at every frame at 4:3 (against main) and at 32:9 (against 4:3); the pictures differ only in
  the last column and row (now filled) and by 1 level in a few pixels (526 at 4:3, 490 at 32:9);
- the tour to 20,000 with `RAC3_RAMHASH=1`: 4:3 against main, every frame the same (19,987 frames), the dumps at 10,000 / 20,000 the
  same but for the IOP clock's bytes; 32:9 (1920 x 540) against main's 32:9, every frame the same (19,986), and against 4:3 the same
  but M7's four flare frames 10,425..10,428. The pictures at 5000 / 9000 / 13,000 / 17,000: at 4:3 1,678 pixels of the last column /
  row filled (542 at 13,000, the cutscene's bars black either way), at 32:9 2,996 of the last two; elsewhere 280..618 pixels 1 level
  apart (the extended strips' texture interpolation), none more; 17,000 (a dark frame) 0 pixels. Peak 0.87 / 0.88 GB at 4:3
  (main / fix), 0.92 / 0.94 GB at 32:9; 330 / 322 s at 4:3, 611 / 744 s at 32:9 (the machine loaded, load 10 - 19).

### The level-end cutscene's letterbox bars in a widened view (fixed, 2026-11-05)

At the tour's 13,000 (the level-end cutscene) the 4:3 picture has black bars at the top and the bottom (52 of the GS's 448 lines
each); in any widened view they were missing, and a monitor quad with the President's face (a depth-tested 3D quad textured from an
offscreen 256 x 256 target, outside the 4:3 view) showed at the picture's top left. Found with `RAC3_GS_PROBE` (4:3: the bars are
primitives #86 / #87 of the drawing, triangles x 0..512, y 0..52, Z 0xfffff3; at 32:9 they are not in the drawing at all),
`RAC3_VIEW_FORCE=1` (the double run at 4:3 lost them too; the single run, `RAC3_VIEW_RUNS=1`, kept them) and `RAC3_DMA_SEGS=1` (the
widened copy of the packet's last part stopped 0x80 bytes before the game's own: one CNT tag and its 7 quadwords). The bars are drawn
by 0x403120 (rac1's screen_bars: a VIF DIRECT of two triangle strips, their height 0x1df9e0 growing to 0x34 while 0x1df9dc is set).
The draw frame calls it in its HUD block, which is off in the cutscene; in mode 2 the main loop's draw (0x3eef48..) calls it itself,
after the draw frame (0x401848). The widened view's last part put its closing tag at the widened run's end, so what the game appended
to the packet after the draw frame was never sent. The fix (`src/render/view_widen.cpp` `packet_tail`, `part_send`): the last part
carries the game's tail - its CNT / REF / REFS tags up to the closing END, read from memory before the widened bytes go over it -
after the widened packet (a tail with another tag would be left as before: none met, `RAC3_VIEW_DEBUG=1` counts them). The bars'
triangles are not among the HUD block's noted primitives, so the frame-sized target draws them across the widened view, as rac2 does
for what spans the screen's width: the bars over the whole picture, the same share of its height as at 4:3 (66 / 67 of 540 rows at
32:9, 88 / 90 of 720 at 4:3 and at 16:9). The monitor quad is now under the top bar but for its lowest rows (a sliver of the face
at the left, below the bar): the scene's own geometry, which the wider view shows.

Proofs (`scratch/m9`, headless, capped, one run at a time; main 6ddf835 against the fix):
- the tour to 20,000 with `RAC3_RAMHASH=1`: 4:3 against main, every frame the same (19,987 frames), the pictures at 5000 / 9000 /
  13,000 / 17,000 0 pixels apart; 32:9 against main's 32:9, every frame the same (19,980), against 4:3 the same but M7's four flare
  frames 10,425..10,428; the dumps at 10,000 / 20,000 the same but for the IOP clock's bytes. Pictures at 32:9: 5000 / 9000 / 17,000
  0 pixels apart, 13,000 the bars (217,517 pixels). 1,754 tails carried over the tour (224,512 bytes: the cutscene's frames), none
  left out. Peak 0.87 GB at 4:3, 0.94 GB at 32:9; 291 s at 4:3, 514 s at 32:9.
- 16:9 (1280 x 720) at 12,900 / 13,000: the bars over the whole width.
**Not verified in a window** (every run headless).

### Level of Detail: the gate whose inside turns dark (not a bug, 2026-11-05)

At Level of Detail Maximum the gate left of the middle at the reference run's 4000 (4:3) has a dark inside where Original shows a
lighter one (M8's pictures). Checked (`scratch/m9`, the reference run to 4000, the crop x 150..450, y 170..400): with
`RAC3_LOD_PARTS` only the ties' distances scaled (2) give the dark inside, the terrain's (1), the shrubs' (4) and the mobys' (8) not;
and the batch MRP (`RAC3_RENDERER=batch`: the game's own tie programs on VU1, their output drawn by the GS replica) draws it the same
at Maximum (the inside's mean level 40.3 against rac1's renderer's 43.2; at Original 50.9 and 53.3; the two renderers 3.9 / 3.5 levels
apart on average there at Maximum / Original, as everywhere). So it is the gate tie's nearer LOD model as the game's own programs draw
it - the scaled distance makes the game pick the model it picks when the camera is near - not this renderer's doing. **Not verified**:
the gate seen from near at Original (no route of the scripted runs passes it).

### Performance (M9, 2026-11-05)

rac1's two remaining performance items (its docs/performance.md, "Found while profiling a low-end target"), in RAC3's renderer:

- **The world's alpha test held opaque** (`RAC3_PERF_OPAQUE`, `src/render/mrp_world_renderer.cpp` `alpha_state`): every world run
  goes through the replica's fragment shader, whose alpha test discards, so none had the GPU's early depth test. A run whose pixels
  cannot fail the test - the test off, or GEQUAL / GREATER below 0x80 with every texel its texture's sampled levels hold
  (`TexRef::opaque`, made when the level's textures are uploaded: the palette's CSM1 entries as uploaded) and every vertex colour
  it draws with (a tfrag draw's lit colours, `TfragDraw::vopq` from the walker; a shrub instance's alpha; a tie instance's colours
  in its record) at 0x80 or more, where the texture function uses them - is drawn with the same shader declaring the early
  fragment tests (`g_prog[kProgs + i]`). rac1 also left those runs out of its second pass (the failing pixels'); RAC3's two passes
  are the replica's AFAIL split (the Z, then the colour with LEQUAL), both kept: the same depth, colour and order, only the test
  before the shader. The mobys' and the streams' runs are held opaque only with the test off. `=0` as before; `=2` also draws each
  such run again with nothing written, its failing pixels counted by an occlusion query (the report's count must be 0).
- **The tie / shrub instances' memo** (`RAC3_PERF_PKT_MEMO`, `mrp_world_draw_mark`): the instances of a shrub packet, and a tie
  class's draws in a row, are drawn by one template with the same A+D values; an instance whose GS registers as it starts and
  whose writes are the instance before's takes that one's run states (`RunKey`) and their sameness to the run before, instead of
  making each from the registers (`state_of`) and comparing it with the batch's: the same batches. rac1's memo also skipped its
  texture units' search and its batch keys, which RAC3's renderer has not. `=2` makes every state anyway and compares.

Proofs (`scratch/m9`, headless, capped, one run at a time; main against main with the two): the reference run to 4000, RAM the same
at every frame at 4:3 (3,996 frames) and at 32:9 (3,996), the pictures at 3000 / 3500 / 4000 (4:3) and 4000 (32:9) 0 pixels
apart; the tour to 20,000 at 4:3 with `RAC3_RAMHASH=1`, every frame the same (19,987), the dumps at 10,000 / 20,000 the same but for
the IOP clock's bytes, the pictures at 5000 / 9000 / 13,000 / 17,000 0 pixels apart. The checks (`RAC3_PERF_OPAQUE=2
RAC3_PERF_PKT_MEMO=2`, the reference run): 1,858,756 spans of held runs drawn again, 0 with failing pixels; 7,049,106 memo states
compared, 0 differ; its pictures 0 pixels apart too. How much they apply (the reference run to 4000): of 15.3 million world runs
drawn, 0.38 million with the test off and 11.5 million that cannot fail it now test the depth before the shader, 3.4 million can
fail; 1.11 of 1.92 million tie / shrub instances took the instance before's states (the tour to 20,000: 53.2 + 2.3 of 79.5 million
runs; 5.8 of 9.3 million instances). Peak memory 0.61 GB (4:3), 0.65 GB (32:9), 0.88 GB on the tour (as before).

**Timings: not measured on a quiet machine.** The runs waited for a load below 4 with no compiler running (`scratch/m9/batch9.sh`);
over about 45 minutes another project's runs kept the load at 4..9, so one round was made and the rest stopped. That round
(`RAC3_FRAME_PROF=1`, the reference run's frames 3000..3720, milliseconds a frame: update / sink / display / wall, the load at each
run's end): all on 16.8 / 6.3 / 11.5 / 17.5 (4.7); the two M9 items off 12.1 / 5.4 / 11.3 / 13.9 (4.5); M8's two off 13.7 / 5.2 /
9.9 / 14.7 (4.1); all four off 18.8 / 6.6 / 11.4 / 19.7 (5.8); the batch MRP 22.2 / 17.7 / 8.4 / 23.4 (9.0). The spread between
set-ups is the machine's, not the changes' (on 4 points apart from all off one way, B 4 points the other): no gain or loss can be
read from it. To measure: `scratch/m9/batch9.sh` (and `perfsum.py`) when the machine is idle.

### Level 8's white, striped picture: the GS's views of the Z buffer (fixed, 2026-11-06)

Aquatos (level 8) showed a white picture with 8-pixel vertical stripes in both renderers and with the hooks off: the replica's
drawing, not the hand ports. Its screen effect after the particles is a depth haze done on the GS's memory (the frame dumped with
`RAC3_GS_DISPLAY=1 RAC3_GS_DUMP_FRAME=<n>`, which now prints PRIM, UV / ST, ZBUF and TEXA too):

1. a white sprite into page 140 as CT24, `(Cs - Cd) * 0x80 + 0`: page 140 is the frame-sized target's (page 244) Z buffer (Z24), so
   this is Z' = 0xffffff - Z;
2. 32 strips 8 pixels wide (x = 8 + 16k, 832 rows) into page 244 as **CT16**, FBMSK 0x3fff, textured with page 140 as **Z16**
   (u = x - 8): a CT16 strip at x mod 16 >= 8 is the high halves of a column of CT32 blocks, and u = x - 8 reads the low halves of
   the same blocks (the Z formats' blocks are the colour ones' swizzled alike), so each pixel's B / A bytes get its own Z's low 16
   bits through the 5:5:5:1 texel, under FBMSK's 16-bit form: alpha = (Z' >> 8) & 0x7f;
3. a sprite at Z 0xff83ff, ZTST GREATER, alpha only: alpha 0 where Z > 0x7c00 (near);
4. a blurred half-size copy blended over the frame by that destination alpha: the far pixels hazed.

The host keeps the target's Z as a depth buffer (window depth 1 - Z 2^-24) and the target as an RGBA8 texture, so step 1 went to the
screen as an inversion of the picture (the white), and step 2 drew garbage from the replica's memory over the target (the stripes).
`gs_draw.cpp` (`zfx_try`, `g_zfx`) now does both on the host's buffers: a draw into the pages of a target's Z buffer as colour (the
inversion only: Z' = 0xffffff - Z, written as depth (Z + 1) 2^-24, exact in float), and a run of CT16 strips textured with the
target's own Z buffer as Z16 (the 32-bit blocks each strip covers worked out from the GS's layouts, `ct16_half_block`; a run covering
the whole frame drawn as one quad over the target's whole width, so the widened view's too), each pixel's half computed from its
own depth and its colour's copy (the texel's 5:5:5:1, TEXA, TFX modulate / decal, the 16-bit pack, FBMSK). Steps 3 and 4 were
already drawn as the GS does (the target's Z test on its depth buffer, the blend by Ad). Any other form of these draws is not drawn
and logged (`[gs_draw] Z buffer view not drawn`); the first one drawn logs once.

Proofs (headless): level 8 at frames 3700..5300 with rac1's renderer, the batch MRP and the widened view (32:9): the scene, the far
pixels hazed, no stripes (scratch/m11/l8_before_after.png: before; rac1's after; rac1's with the hooks off; the batch MRP). Level 8's
5,400 frames: no crash, no unported call, no address the map lacks; EE memory with the hooks on and off the same at every frame (the
batch MRP). Level 1's reference run: RAM the same as M10's at every frame, its frame 4000 the same picture (it has no such draw).

**The objects behind level 8's windows (not a bug, 2026-11-06).** rac1's renderer seemed to leave out some of the scene the batch MRP
draws (the orange creatures behind the windows, the machine in the right window; with the level map off the replica draws the frame
and they showed). They are drawn, and fogged: rac1's renderer draws the GS's fog as the packets enable it (`RAC3_MRPW_FOG=1`, as
rac1), and Aquatos's underwater fog takes those far objects to its blue; the batch MRP draws no fog by default (the replica's
`RAC3_GS_FOG` is off, as it always was). Frame 4300 of level 8 (warp at 3100, scratch/m11/l8_fog.png: rac1's; rac1's with
`RAC3_MRPW_FOG=0`; the batch MRP with `RAC3_GS_FOG=1`; the batch MRP), pixels differing of 691,200: rac1's against the batch MRP
583,361 (174,443 by more than 8); rac1's against the batch MRP with the replica's fog 31,827 (17,649); rac1's without fog against
the batch MRP 34,268 (22,286): the two renderers agree once both fog or neither does, and with the fog both hide the objects alike.
The fog is the GS's (FGE, FOGCOL, the vertices' F bytes the VU programs compute); a picture of the PS2 itself was not compared.

## M15: the single run made exact (2026-11-08)

settings.md "The single run" has what it does, how it was found, the proofs and the timings. Here what changed in the drawing's code:

- `render_frame.cpp`: every stretch of the draw frame between and around its passes is a step (`frame_step`, through
  `g_frame_step_wrap`, render_frame_window.h; nothing changes with the wrapper's default, the port check's original untouched); each
  step's run starts from the registers the step started with, the own world's run from the own world's (`StepRegs`: where they are as
  the last step's widened run left them, as its own run left them; f0 too).
- `view_widen.cpp`: the own world (`OwnWorld`, `g_pkt_own`, `g_own_regs`, `g_own_vu`, `g_own_hw`), the steps' two runs (`rerun_pass`,
  `own_view_run`), the frame's end as a Picture (`own_close`), the packet's write pointer carried (`own_refresh`); `RAC3_VIEW_ORACLE=2`,
  `RAC3_VIEW_TRACE_ADDR`, `RAC3_VIEW_PASS_PROF`.
- `runtime/kernel/ee_memory.cpp` `ee_journal_skip`: a journal's pages in a range left out of its runs (put back, or not saved), each
  handed to a callback: the packet buffers' pages, whose byte runs were most of the journals' cost.
- A fix for both runs (`on_kick`): a part's kick goes to the newest picture of its buffer. A level's load on the tour (frames 9074..
  9082) left a picture half sent; the next one drawn into the same buffer had its first part sent as the game's own (no picture),
  the rest widened: the scene's tfrag draws missing for its runs, rac1's renderer crashed at 9085 in the single run (the double run
  drew a mixed frame there).
- `src/host/main.cpp`: `RAC3_RAMHASH_FILE` (the hash lines to a file, never cut by other threads' output); `RAC3_RAMHASH_MASK`'s
  `packets` leaves out the packet's write pointer and statistics too (the level's own addresses).

Defaults (4:3) and the double run: the reference run's RAM the same as M14's at every frame and its pictures at 3000 / 3500 / 4000
0 pixels; the double run at 16:9 against 4:3 the same at every frame, unmasked.

## M23: the Vulkan renderer (2026-11-10)

rac1's Vulkan backend ([vulkan.md](vulkan.md)): Options > Graphics > Renderer, `renderer auto` (Vulkan in a window, OpenGL headless),
`RAC3_RENDERER=vulkan|opengl|auto`. Every OpenGL module keeps its code and gains a Vulkan branch: the GS replica's drawing
(`runtime/gs/gs_draw.cpp`: the targets on vk_context's stack, a pipeline per GL state, `gs_draw_vk.h` the contract for the drawers at
its places), the world renderer, the terrain's compute program, the lighting (cascades, cube shadows, the AO modes and MXAO, sun rays,
the composite), the ambient particles, the frame's picture put back and the movies (`gs_display.cpp`), the debug menu (ImGui's Vulkan
backend), the profiler's GPU stages (rac1's `GpuApi`). The batch MRP's drawers stay OpenGL's (not drawn with Vulkan: the default
renderer draws none).

Vulkan against OpenGL, headless, the same runs (the pictures `scratch/m23/imgcmp.py`, the game's RAM every frame): vulkan.md
"Results". Level 8's aquarium room from frame ~4210 differs, and OpenGL's picture is the wrong one: `zfx_copy_depth` (the Z buffer
views, "Level 8's white, striped picture" above) copies the target's depth with `glBlitFramebuffer` while the scissor test is on, so
the copy holds only the last primitive's 256 x 256 scissor box and the haze's inversion writes depth 1.0 over the rest (seams at
x / y 256 and a see-through Ratchet in OpenGL); Vulkan's copy is whole. One line fixes OpenGL (`glDisable(GL_SCISSOR_TEST)` before
that blit; checked: the two then agree, mean 0.018 of 255): not made in M23 (the OpenGL picture and its proofs unchanged), left for a
decision. `rt_read_copy`'s blit in `zfx_draw` mode 1 is worth the same check.

## M24: the game's update, OpenGL's Z buffer views (2026-11-10)

[performance.md](performance.md) has the update's work: the widened view's double run keeps its form (two draw frames), its host work
around them is cheaper (the journals ended as pages, `ee_journal_end_pages`; the picture from them, `picture_make_pages`; the packet
parts' pages put in memory as the DMAC's walk reads them, `g_dma_read_hook` in `ee_hw_observe.h`; the merges eight bytes at a time).

OpenGL's Z buffer views (M23's open item): `zfx_draw` now turns the scissor test off before its copies (the depth, and in mode 1 the
colour), which `glBlitFramebuffer` clips, so they are whole as Vulkan's `copy_image`. Level 8 at 4250 / 4400: OpenGL's picture now
Vulkan's within rounding (mean 0.018 of 255, max 16; before mean 9.9, max 205); every other picture of the proofs and RAM unchanged.
`RAC3_GL_ZFX_SCISSOR=1` (testing): as before.

## M25: the widened view's second draw frame weighed (2026-11-10)

[performance.md](performance.md) "M25": the double run keeps its form. rac1's way (its draw frame once, the moby pass, effects, lists
and sky as journaled shadows) leans on two things RAC3's renderer does not do yet: the world drawn from the host's own decisions (here
the scene is the widened world passes' chain, decoded) and the mobys skinned from the poses (here the CPU-skinned vertices in the
chain). M25 made the runs' routines cheaper instead (level 1's VU0 routines on a copy of VU0's registers, the skinning's records
taken from the picture's run's); the pictures and RAM are main's.

## M27: the host-decided world weighed (2026-11-28)

rac1's host-decided world (`mrp_world_static`, `tfrag_decide`, the direct world; rac1 native/1.0 b5a4274f) was not ported: its
decisions are close to the passes' but not the same bits (rows within 1e-4, a fade in 677 draws), so the widened picture would
change, and RAC3's tie pass runs VU0 micro programs per instance with no rac1 counterpart. The facts and the order proposed instead:
[native-plan.md](native-plan.md) "M27 status"; the frame on the 890M: [performance.md](performance.md) "M27's baseline". The
renderer is unchanged.

## M31: the packet's kick off the game thread (2026-11-29)

[performance.md](performance.md) "M31": the streams the DMAC's walk builds go to the sink's thread by their buffers (no copy into its
queue); the world capture keeps slices of them, copied by the scene's workers; the widened view's packet parts are walked from the
picture's pages beside memory, which stays untouched; the double run's second journal does not save the first one's pages again. The
pictures, RAM and the traces are main's.

## M33: VU1's EFU, the P register (2026-11-30)

[performance.md](performance.md) "M33": the VU interpreter and the build-time VU1 ports run the EFU (ESADD / ESUM / MFP and the
other P ops, their latencies, the busy unit, WAITP; `runtime/vu/vu_efu.h`). One program uses it, the core's set at 0x116078 (levels
2, 4, 5, 9, 12, 14, 17, 18, 19, 20, 22, 29), whose MFPs read leftover registers before. What it draws changes, in Original and
Enhanced alike: on level 2 a ground layer behind the pause menu (level 5: a band of the same rows), on levels 9 and 12 the whole picture by 1 or 2 levels
(up to 287,564 pixels at 960 x 720), bands on 19 and 22, level 4's distant object at its opening, level 14's strip, level 17's pale
pieces near the ground (performance.md "M33", the table). The rest of
the picture, RAM and the game's course are main's. Not yet compared with PCSX2 (it cannot run headless here).

## M33c: the destination alpha test in a render target (2026-11-30)

[performance.md](performance.md) "M33c": RAC3 draws its 3D into a frame-sized render target and makes its drop shadows there with
the GS's destination alpha test (DATE): the target's alpha marked, the shadows drawn into the alpha alone, the pixels they cleared
darkened by FIX 0x20. The replica did the test only on the screen, so in the target the darkening covered the whole 3D: Original's
3D was 0.75 of the PS2's on every level with drop shadows (PCSX2's pictures 1.3 x ours). A DATE primitive in a 32-bit target now
reads a copy of that target (its box) at the fragment's own position, bit 7 of the raw alpha; OpenGL and Vulkan;
`RAC3_GS_RT_DATE=0` (testing) as before. The same check found the replica's GS fog (`RAC3_GS_FOG`) still off by default: M33's
1-level change on levels 9 and 12 is a fogged sky layer drawn unfogged; the fog's default is left off until level 9's sky is
checked with the camera matched (performance.md "M33c").

**The count of the shadows' volumes** (15/12). Between the mark and the darkening, a character's shadow is a volume drawn into the
alpha alone (FBMSK 0xffffff) with the target itself as texture, modulated: the far faces multiply it by 130/128, the near ones by
127/128, from 0x80, so bit 7 is clear only where the near face is seen and the far one is not. Every face needs what the one before
wrote, and the replica copies the target once a run: each face read 0x80 and the last one won, the whole volume dark (upright boxes
at the characters' feet). `alpha_count` (`runtime/gs/gs_draw.cpp`) knows these draws and counts with the blending, one up and one
down, without a copy; `RAC3_GS_ALPHA_COUNT=0` (testing) as before.

## M34: the casters' and the world's lit vertices once a frame (2026-11-30)

[performance.md](performance.md) "M34": with Graphics Enhanced, the shrub, tie and moby vertices' VU arithmetic (the vertex shaders'
`kVuGlsl`) was the GPU's cost, done by every caster pass (three cascades, up to 24 cube faces) and by both passes of every split world
batch. The frame's first caster pass now keeps each such vertex (`sh_store`: its world point, its triangle dropped, both colour
choices, S T Q, X Y Z F, its w; a buffer at set 0's binding 5, a slot per vertex named by the command's free word b.w); the other
caster passes (`kVsReplay`) and the world's lit passes (`kVsReplayW`) take them: the same values through the same products and the same
emit. Casters that cannot discard have no fragment stage. Original's programs are the old ones. The pictures, the shadow maps, RAM and
the traces are main's (Vulkan and OpenGL); level 1 High on Vulkan: GPU 17.4 to about 10.4 ms a frame.

## M57: the depth targets without the driver's compression (2026-12-08)

**Original's picture on Vulkan varied from run to run.** A2 found it in the 4:3 tour (frames 6027, 9069..9085); RAM never varied. What
varied: single 8 x 8 tiles of the render target (512 x 512 there) in which a tie's face was missing, the terrain behind it showing, by
up to 84 levels.

**The cause: a compressed depth tile goes wrong, on the Radeon 890M with Mesa's RADV 26.0.8; the fault is the driver's or the GPU's**
(which of the two is not known). Observed:

- The depth left in a bad tile is the plane of one tie triangle over the whole tile, past that triangle's edges, where nothing was drawn
  at that depth; the colour is the terrain's, drawn before. What is drawn there later fails the depth test. That is what a tile stored
  as one plane with its coverage lost looks like (the last step is inference: the tiles' stored form cannot be read).
- With the tiles' compression off (`RADV_DEBUG=nohiz`) it is never seen. The colour's compression, the binning and the NGG culling do
  not matter (`nodcc`, `nobinning`, `nonggc`: bad in 4 runs of 4).
- The sky, the terrain and the ties are drawn in one rendering instance, where Vulkan keeps their order. Barriers for the depth, the
  colour or both at every rendering's beginning change nothing (12 runs of 12 bad).
- The same frame drawn over and over from the same data (`RAC3_REDRAW`, below) gives different depths.

Enhanced has it too. It is older than it looked: M48's unsplit batches (`RAC3_PERF_OPAQUE_NOSPLIT`) and M49's state cache made it common
at the tour's frames (either one off and those are right, 4 runs of 4), but with the unsplit batches off two other frames still varied.
A depth barrier after the terrain, tried first, cured 9069..9085 and left 6027.

| the same frames drawn 60 times each (frames 4256..4295 after a teleport to the tour's 9050 place, and the tour's 5990..6035) | draws | wrong |
|---|---:|---:|
| as before, 512 x 512 (the default, Original's resolution) | 5,160 | 175 |
| as before, 960 x 617 (widened, Render Resolution x0.50) | 5,160 | 21 |
| as before, 960 x 823, 1440 x 1234, 1920 x 1234 Original, 1920 x 1234 Enhanced | 5,160 each | 0 |
| as before, `RAC3_PERF_OPAQUE_NOSPLIT=0`, 512 x 512 | 5,160 | 9 |
| `RADV_DEBUG=nohiz`, 512 x 512 and 960 x 617 | 10,320 | 0 |
| **M57**, 512 x 512 Original and Enhanced, 960 x 617 | 15,480 | 0 |

At 1920 x 1080 it was not seen in 26,640 more draws of 1,776 frames on levels 1, 2, 3 and 26. That does not show it cannot happen: at
512 x 512 only some 7 of the tour's 6,300 frames are touched, and none of 2,000 on each of eleven other levels.

**The fix**: the render targets' depth images are made without the driver's compression (`VK_EXT_image_compression_control`: the
engine's `vk::create_image_uncompressed`) on AMD's GPUs, at every size. Exact: a depth buffer's compression is not meant to change its
contents. The shadow maps keep theirs: they were not looked at for the fault. `RAC3_DEPTH_COMPRESSION=1` (testing): as before; `=0`:
uncompressed on any GPU that can. A driver without the extension: as before, with a line in the log.

**Which picture is right**: the one with no such tile, the one picture every stable configuration gives (HiZ off, shader waits, every
`RAC3_PERF_` switch off, `OPAQUE_NOSPLIT=0`, `VK_STATE_CACHE=0`: 20 runs, the same frame for frame). OpenGL's agrees: at frames
4268..4273 of the reproducer, on the pixels where main's picture and M57's differ by more than 2 levels, OpenGL's is within 1 level of
M57's and up to 43 off main's.

**Proof** (main's binary `3df3b68fd6dd` against M57's `94fcb52e4e04`, interleaved, the 890M, no NVIDIA string in any log):

- The short reproducer: main 15 runs of 15 wrong, M57 0 of 15. The tour's frames 6000..6040: M57 0 of 24. The tour to 9200, every
  picture from 2900 and the RAM every frame: main 6 of 6 wrong, M57 0 of 6; RAM the same in all twelve. The tour at 4:3 Enhanced: M57 0 of 3.
- Eleven levels at 4:3 (2, 3, 4, 8, 12, 16, 20, 22, 26, 29, 31), 2,001 pictures each: M57's the same as with HiZ off, and as main's.
- Nine main / M57 pairs (Vulkan: L1, L2, L26 Original widened, L1 Original 4:3 at 1080, L1, L23, L26 Enhanced; OpenGL: L1 both modes): RAM
  unmasked every frame, traces and shots the same; 701 pictures each the same but one on L23 Enhanced (below).
- `tools/native/gate.sh` PASS (1,011 s). Its tours draw with OpenGL, which M57 does not reach.

**The cost** (the same binary, `RAC3_DEPTH_COMPRESSION=1` then the default, order swapped in round 2; 1.3 to 1.8 other cores busy; fps, GPU ms;
means of two rounds):

| | compressed | M57 |
|---|---|---|
| L26 Original / Enhanced | 74.5 (5.38) / 61.4 (9.88) | 71.8 (5.72) / 59.4 (10.28) |
| L1 Original / Enhanced | 103.4 (6.39) / 82.5 (9.83) | 100.5 (6.82) / 77.1 (10.79) |
| L3 Original | 138.8 (5.10) | 128.7 (5.53) |
| L23 Enhanced | 88.4 (8.79) | 85.5 (9.44) |

**Not this**: M55's lone Original frames on level 2 (one such frame, 4145, came in a run with HiZ off: another cause, open) and M43's
Enhanced flake (it shows on OpenGL too, predates M48, and is a few pixels by one level). The flake is as it was: the L23 Enhanced pair's odd frame is
one, and with repeats 3 of main's 10 runs there and 4 of M57's 10 had one (1 to 15 pixels by one level; in the five saved, all at x 220 to 253).

**Also found**: rendering begun again on a target with no barrier since it last ended is a hazard by Vulkan's rules
(`SYNC-HAZARD-READ-AFTER-WRITE` at `vkCmdBeginRendering`: colour, depth, stencil). The validation layer reports it only with
`khronos_validation.syncval_load_op_after_store_op_validation = true` in its settings file, off by default: the "0 hazards" of M51,
M56 and A2 were without it. No effect seen on RADV; fixed in M58.

### Since 2026-12-14: compressed again with Graphics Original (M57 and M58)

Daino's choice, the fault known: with both compressions off a 5120 x 1440 frame in two missed 60 Hz on the Radeon 890M. Now the colour targets
are compressed with both Graphics settings, the depth targets with Original when wider than 1280 pixels (M57's fault was only seen at 960 and
less: those, and Enhanced's at every size, stay without). `RAC3_COLOR_COMPRESSION=0` and `RAC3_DEPTH_COMPRESSION=0`: as before, without.

At 5120 x 1440 (widened, LOD 4, field of view 100, headless, fps off -> on): level 1 53 -> 76, 2 48 -> 67, 23 57 -> 75, 26 39 -> 44, 29 61 -> 78.
Level 1 played by a script (4,516 frames): 51.8 % of the frames over 16.7 ms -> 0.1 %. The game's RAM the same every frame (levels 1, 2, 26).
The fault at that size: 2 pictures of 36,900 redraws (12 and 20 pixels, both of level 2's 26,700), none of 26,400 with the depth's alone.

## M58: the re-begun renderings' barriers; Original's colour targets without the driver's compression (2026-12-08)

**The hazards.** The validation layer's whole list, its limit of ten messages of a kind off
(`khronos_validation.enable_message_limit = false`) and its shader accesses on: eleven runs on levels 1, 2, 12, 23 and 26, Original and Enhanced,
widened and 4:3, a pause menu, a teleport. Two causes, both in every run or in every Enhanced one:

- A rendering begun on a target another one stored, with no barrier between (the replica's, the world's places, the frame's parts handed
  over early, a target kept from the frame before). Real: the order Vulkan keeps is one rendering instance's own. The engine's
  context now keeps the attachments stored since a transition of their image, and a rendering that begins on one gets a memory barrier
  (attachment writes before it, reads and writes after); the others get none. `RAC3_VK_BEGIN_BARRIER=0` (testing): none. Some 20 a frame on level 26.
- The shadow maps' casters reported as sampling the map they draw into. Not real: their programs return before any sampling (`uShPass`
  not 0), and the layer tells by what a shader names, not by what it does. Their set now holds placeholder maps, so the list is clean.

Left: the two hazards the testing mode plants, caught in every run, and the known message at the close about objects not freed. The cost is
within the noise (the same binary, the barrier off / on, 3 rounds: level 26 Enhanced 59.5 / 59.2, Original 71.2 / 71.4, level 1 Enhanced 77.5 / 77.3 fps).
The barriers change no picture: they did not cure anything below.

**Original's rare odd frame on level 2 (M55's, M57's).** Observed:

- The same frame drawn over from the same data varies (`RAC3_REDRAW`): 8 times in 148,400 draws of level 2, never in 200,000 of levels 1,
  16, 26 and 29. Nothing of ours varies, so it is the GPU's side.
- What varies is a target's colour, a few pixels (a 4 x 2 block most often). In the odd draws looked at closely these are
  pixels of the game's last full-screen draw, the 3D's target drawn over itself a quarter of a pixel aside; its source was right. One of the eight looks lost before that draw.
- That draw alone, repeated: 2 to 8 passes in 100,000 leave 2 x 2 to 4 x 4 pixels **as they were before it**, and they stay so when read again.
- It stays with the GPU idle before the draw, with no depth test, with no `discard` in the program, with the copy before it left out, with HiZ or the
  binning off, and without the target's storage usage. With a blend that changes nothing it is five times as frequent.
- It is gone with the colour's compression (DCC) off for every image (0 of 240,000) and for the render targets alone (0 of 200,000, where the
  rate predicts 16).

Inferred: a compressed colour block loses part of a write, the driver's fault or the GPU's, as M57's depth tiles. Drawing that one draw
twice cures what can be seen of it (0 of 400,000), but blended draws lose pixels too, so only the visible case would be gone.

**The fix**: the render targets' colour images are made without the driver's compression on AMD's GPUs **with Graphics Original**. Enhanced keeps
it: there it would cost 4 to 8 %, and level 26 is at 60. The targets follow the setting when it changes (made again with what
they hold). Level 2, whole frames: 0 odd in 224,000 draws, where the old rate predicts 12. The window's own image stays
compressed: it never varied alone in 560,000 draws.

**Enhanced's flake (M43's)**, the cause not found:

- It has this fault too: 1 odd draw in 12,000 on level 1, 1 in 42,000 on level 23, of the same kind.
- Level 23's flake is another: with the colour targets uncompressed 4 runs of 24 still had an odd frame (2 of 12 compressed). Redraws did not
  show it in 42,000 draws, where its rate predicts about 10, so what varies is not the GPU's work on the same data.
- Its pixels (3 and 35 in the two saved, by up to 6 levels) are at the edge of a spinning film reel at the top left, as M57's were.
- 16 runs with the world's inputs hashed had none: the hashing seems to hide it, as M43 and M44 found.

For the proofs (proposed): RAM, traces, shots and every Original picture exact. A lone odd Enhanced picture: both sides run again, a failure only if
that frame differs again.

**M57's fault on the shadow maps**: 2,400 remade draws (levels 1 and 23, four frames each) gave the same maps. It is not common there; a rare fault
would not have shown.

**`RAC3_PERF_PLAN_THREAD=2`** (testing) crashed on Vulkan: its check compared the commands left in the vectors M49's swap emptied. Only that mode
runs it. Fixed: level 1, 760 frames compared, 0 differ.

**Proof** (main's binary `f96a584bb1e0` against M58's `56d0e05b96dc`, the Radeon 890M, no NVIDIA string in any log):

- Nine pairs, RAM unmasked every frame, traces, shots and 701 pictures each: Vulkan Original levels 1, 2, 26 widened and 1 at 4:3, Enhanced 1, 23, 26; OpenGL
  level 1 both modes. All the same but one picture each on levels 23 and 26 Enhanced. Run twice more on each side: level 23's odd ones are main's,
  level 26's (4866) is not repeated.
- The 4:3 tour to 9200, two pairs: RAM and all 6,301 pictures the same. M57's reproducer: 15 runs, no picture varies.
- Graphics switched four times in one run: the targets made again each time, RAM the same as never switched, the 601 pictures main's own.
- The validation list above, and that switch, on the final binary.

**The cost** (3 rounds, the order swapped in the second, 1.4 to 1.6 other cores busy; mean fps, 1 % low, GPU ms):

| | main | M58 |
|---|---|---|
| L26 Enhanced | 59.0, 50.7, 10.32 | 59.3, 51.3, 10.29 |
| L1 Enhanced | 77.4, 62.3, 10.81 | 76.6, 60.8, 10.81 |
| L26 Original | 71.0, 60.5, 5.92 | 69.3, 59.3, 6.32 |
| L29 Original | 114.1, 59.6, 6.76 | 103.3, **47.7**, 7.65 |
| L16 Original | 99.5, 62.0, 5.85 | 94.7, 61.0, 6.35 |
| L2 Original | 114.5, 79.8, 6.63 | 107.9, 72.5, 7.20 |
| L1 Original | 101.2, 81.8, 6.80 | 94.7, 78.1, 7.41 |

Every Original mean stays over 60, but **level 29 Original no longer holds 60** in two bursts of effects (performance.md "M58").

**What is left**:

- A cheaper way to draw heavy blended effects on uncompressed targets (level 29's bursts).
- `vk_targets_original`: if no image can be made when Graphics changes (video memory short), the old kind's pooled images are not freed
  and the making is tried every frame with no line in the log. The picture stays right.
- After Enhanced and back, Original's bottom edge differs from a run never switched (level 2: 4,866 pixels, up to 70 levels), on main too. The cause
  is not proved; probably rows of the target outside the drawn area, which keep what they held.
- Level 23's Enhanced flake: the cause not found (above). Level 26 Enhanced's frame 4866: odd once, not repeated in two more runs.
- The shadow maps' check is only 2,400 draws.

## M59: Original's effects without the draws that change nothing; a lost layer in the replica (2026-12-08)

[performance.md](performance.md) "M59" has the speed. With **Graphics Original** only, and only in the world renderer's effects' places (the
sky, the particles, set 8: `fx_range`):

- **The Z pass left out** (`RAC3_PERF_FAIL_ZPASS`, both renderers). The particles' TEST is alpha test NEVER with AFAIL RGB_ONLY and Z writes
  on, so the AFAIL split drew them twice: a Z pass every pixel of which is discarded (the program's `!pass && uPass == 1 && uAfail != 2`),
  then the colour without Z writes. Now the colour pass alone; it sets every state it draws with (uPass, depth write and compare,
  colour writes), so the pass left out leaves nothing behind.
- **The pixels that change nothing discarded** (`RAC3_PERF_FX_DROP`, Vulkan). Of the pixels the effects' colour pass blends on level 29's bursts,
  77 to 92 % have a source alpha of exactly 0, 80 to 96 % alpha 0 or a black source (occlusion queries over frames 4300..4310, 4541..4557,
  4720..4734): the uncompressed targets (M58) read and write each of them. Exact where the batch writes no alpha (its colour mask), no Z,
  and the blend is the source alpha F for the source and 1 (added) or 1 - F for the target (`drop_of`): F = 0 gives Cd x 1 +- Cs x 0 = Cd;
  with the factor 1 a black source too. Two programs of their own (`kMrpwDropFs`, `kMrpwDropAddFs`: gen_vk_shaders_world.py inserts
  the discard into the world's program; the other 70 programs and OpenGL's sources are main's word for word).
- Graphics Enhanced draws as main, with main's programs; the replica's own primitives and the world's and mobys' places too, with both settings.
  The Graphics setting is the frame's as `vk_targets_original` is given it (M58); on the frame it goes Original -> Enhanced the effects' places
  may still take these paths once (the lighting reads the setting later).
- `RAC3_FX_COUNTS=1` (testing): a line a frame, the Z passes left out and the draws with a discarding program (0 in every Enhanced frame
  of the proofs, and of the switched runs' Enhanced frames).

**A lost layer in the replica: an open fault in main's Original.** The first M59 left the Z pass out of the replica's own draws of that kind too.
Redrawing level 29's frame 4728 (RAC3_REDRAW) then gave, now and then, a few pixels of the 3D's target (page 244) in another colour; depths
and other targets unchanged. Observed:

- The copy that the frame's last full-screen draw samples (`k244`) differs in one 2 x 2 quad (x even, y even); that draw's bilinear spreads it to
  4 to 8 pixels of the target and 6 to 12 of the picture (shown a draw later). Two events were the same quad with the same values.
- Every draw into the target recorded at those pixels (a testing copy after each of 4,422 / 3,312 draws): the odd values are, to a level,
  what follows if one replica draw had **no effect** there - the first layer of a surface drawn in two (ALPHA FIX 0x80 = Cs; TEST alpha NEVER,
  AFAIL FB_ONLY, ZTE GEQUAL), the second (ALPHA FIX 0x40, Z written) then blending with what was under the first. Level 29 frame 4728: draws
  3108 / 3109 of 4,422, 11,394 triangles a layer in batches of 64, all 202 pairs in one rendering, nothing begun between, fixed-function blending,
  the same commands every redraw; level 20 frame 6535: draws 2011 / 2012 and 1813 / 1814 of 3,312. Not a stale blend constant (it predicts
  a third of the change). Inferred: the GPU's or the driver's, as M57's and M58's.
- Counts, redraws of one frame (draw numbers within a block of 10,000 where logged):

| binary, frame | redraws | odd |
|---|---:|---:|
| level 29, 4728 (and 4720..4734): the first layer's Z pass left out (the first M59, its test builds) | 536,800 | 5 (draws 8611, 9987, 6875, 4919; one not logged) |
| level 29, 4728: that Z pass drawn (main 124,000; the discard alone 200,000; the effects' skip alone 200,000; the final binary 200,000) | 724,000 | 0 |
| level 20, 6535: main | 100,000 | 6 (two pairs the same quad and values) |
| level 20, 6535: the final binary (the replica as main's) | 130,000 | 4 |
| level 12, 4523: the final binary | 50,000 | 0 |

  On level 20 main shows it as often: the fault is main's; leaving the Z pass out made it more frequent on level 29 (0 against 5). Rows
  998-999 (level 29), 958-959 and once 798-799 (level 20), x 17..1087; in one of main's events one pixel of a small target (page 403) too.
  Two of main's six level 20 events were not traced.
- Left for the next milestone (not tried): whether HiZ / HTILE stays on for the uncompressed depth targets (M57); RADV's `nohiz`, `nodcc`,
  `nofmask` (RADV_DEBUG, our runs only) on these redraws; the rate with and without the Z pass before the first layer.

**Other pictures looked at.** OpenGL can depend on Mesa's shader cache: level 29 Enhanced, 12 frames of main's runs differed from the
first M59's, the same in every run (5 / 5); main without the cache (`MESA_SHADER_CACHE_DISABLE=true`) drew M59's pictures on the 6 of them tested
(4280..4545; the other 6 not tested) - an older cached compile of the same program. The proofs give each run an empty cache of its own
(`MESA_SHADER_CACHE_DIR`). Level 20 OpenGL Original frame 6381 differed once on main (1 of 6 runs; M59 0 of 6): not explained. Level 12's
target varies on redraw in its bottom rows (target rows 1000-1001, its copy's 1001, page 404 row 255; picture rows 0..3), the same in
main and M59: the rows past the drawn area (rows 0..1002 of 1234) fed back into themselves. Level 29 OpenGL Enhanced frame 4656 odd once
on main (1 of 4), 4212 once on M59 (1 of 4): lone frames.

**`vk_targets_original`** (M58's review): when no colour target can be made on a switch, the other kind's pooled images are freed all the
same (their memory found again a few frames later, the creation tried every frame) and the failure is logged once (tested by a forced
failure: 4 targets kept, logged once, made 300 frames later); no erase predicate modifies its element.

**Proofs** (main's binary `56d0e05b96dc` against `fead930f4af1`, the 890M only): 22 Original pairs (widened 1, 2, 12, 13, 16, 20, 26, 29 and
4:3 1, 29, Vulkan and OpenGL), two with Graphics switched seven times in the run, 8 Enhanced pairs, a 4:3 tour each renderer: RAM every frame,
traces, shots, every picture the same (but the OpenGL Enhanced frame above); planted errors (a wider discard, an effect left out now and then)
differ in all three pairs that carry them; effects' places held no world or moby piece (0 of 1.9 million batches over the proof levels);
sync validation with the load-after-store check: no hazard but the two planted; the redraws above and both ways by turns (=2) on the bursts.

## M60: the replica's lost layer on Vulkan (2026-12-09)

**Result: fixed by `RAC3_PERF_REPLICA_REPLACE` (default on).** A replica blend that is a replace (CONSTANT_ALPHA / ONE_MINUS_CONSTANT_ALPHA, ADD,
the constant 1.0: ALPHA FIX 0x80 and up, the first layer of the two-layer surfaces) is drawn with blending off: Cs x 1 + Cd x 0 = Cs, so the
picture is the same (alpha was already ONE / ZERO). Which unit lost the write is not known (the Mesa lead below fits: blended single-sample
draws); the blended draw is simply no longer there. `=0` draws it blended as before.

- **Exp4** (after a reboot, one binary, main's drawing and the variant by turns, 30 blocks each): main **17 / 300,000** (9 of 30 blocks),
  the variant **0 / 300,000**; with exp2-3's 0 / 80,000, 0 / 380,000 (Poisson at main's rate about 5e-10; by blocks 0.25^38). The final code
  (`bin_fix`, sha256 `e3badb72d690`): 0 in its redraw blocks (`e5_fix_*`, scratch/m60/fin60.out).
- **Proofs** (scratch/m60/pair60.sh, the same binary A against B, each with its own empty shader cache; RAM every frame, behaviour traces, shots,
  every picture from the window's start): the variant against main's drawing on level 20, 12, 29 widened Original, 29 4:3 Original, 1, 2, 26
  widened Original, 29 widened Enhanced - **8 / 8 SAME**; the final code against `RAC3_PERF_REPLICA_REPLACE=0` on 20, 29, 12 - **3 / 3 SAME**;
  planted error (`RAC3_GS_AFAIL_SPLIT=0` on B, level 20): DIFFER (RAM 3,136 lines, 586 pictures), so the pairs see a change.
- Cost: none measured or expected (a pipeline without blending; the same draws).
- The TEMP variants (`RAC3_T60`) are gone from the code; their patch is `scratch/m60/t60_variants.patch`.

What follows is the hunt as it stood before exp4. M59 found the fault on main: now and then, on Vulkan and with Graphics Original, the first layer of the replica's
two-layer surface has no effect on one 2 x 2 quad of the 3D target (page 244). The second layer then blends with what was there before it.
M60 looked for the cause by redrawing level 20's frame 6535 (OW, `RAC3_REDRAW=10000:6535-6535`, blocks of 10,000 redraws, the arms by turns,
the 890M only). An event is a redraw whose copy `k244` differs. Exp3 compares `k244` alone (`RAC3_REDRAW_IMAGES=k244`, about 1.4 times faster).

**Counts** (events / redraws; per block, the events of each 10,000):

| experiment, arm | events | blocks with one | per block |
|---|---:|---:|---|
| exp1, main (control) | 3 / 80,000 | 2 / 8 | 0 0 2 0 0 1 0 0 |
| exp1, `RADV_DEBUG=nohiz` | 2 / 80,000 | 2 / 8 | 1 0 1 0 0 0 0 0 |
| exp1, `RADV_DEBUG=nobinning` | 1 / 80,000 | 1 / 8 | 0 0 0 0 0 0 0 1 |
| exp1, `RADV_DEBUG=syncshaders` | 0 / 80,000 | 0 / 8 | |
| exp2, main (control) | 0 / 80,000 | 0 / 8 | |
| exp2, `RAC3_PERF_REPLICA_DYN=0` (dropped after 3 blocks) | 2 / 30,000 | 2 / 3 | 1 1 0 |
| exp2, `RAC3_T60=2` (dropped after 2 blocks) | 1 / 20,000 | 1 / 2 | 0 1 |
| exp2, `RAC3_T60=1` | 0 / 80,000 | 0 / 8 | |
| exp2, `RAC3_T60=4` | 0 / 80,000 | 0 / 8 | |
| exp2, `RADV_DEBUG=syncshaders` | 0 / 80,000 | 0 / 8 | |
| exp3, main (control) | 6 / 80,000 | 4 / 8 | 0 1 1 0 1 3 0 0 |
| exp3, `RAC3_T60=8` | 0 / 80,000 | 0 / 8 | |
| exp3, `RAC3_T60=9` (8 + 1) | 0 / 80,000 | 0 / 8 | |
| exp3, `RAC3_T60=12` (8 + 4) | 0 / 80,000 | 0 / 8 | |
| exp3, `RADV_DEBUG=syncshaders` | 0 / 80,000 | 0 / 8 | |

- Main in M60: 9 / 240,000 (3.8e-5); with M59's level 20 counts (6 / 100,000 main, 4 / 130,000 M59's binary, same replica) 19 / 470,000 (4.0e-5).
- **The events cluster by run.** Main's 24 blocks: 18 with none, 4 with one, one with 2, one with 3 (variance 0.57 against a mean of 0.38).
  Exp2's control had 0 in 8 blocks while exp3's had 4 in 8, so the rate varies from run to run or with the machine's state. The same quad
  came back with the same values: (34..35, 990..991) twice in one block, and (18..19, 799) in exp1 and exp3. So the chance of a 0 is given
  two ways: Poisson at main's rate, and from blocks (a block has an event with probability 6 / 24 = 0.25):
  80,000 redraws: Poisson 0.04-0.05, blocks 0.10; 160,000: 0.002 / 0.01; 240,000: 0.0001 / 0.001.
- Signature as M59's in every event: `k244` one quad (x even, y even; some events 2 or 3 of its pixels), `c244` 4-8 pixels and the picture
  6-12 pixels through the last full-screen draw's bilinear, depths (`z244`) the same. Rows 958-959 most often, also 798-799 and 990-991; once a pixel of page 403.

**Ruled out:**

- **HiZ / HTILE.** Mesa 26.0.8 (the installed `26.0.8-1ubuntu0.3`, source from Launchpad's `applied/26.0.8-1ubuntu0.3`): `radv_use_htile_for_image`
  (src/amd/vulkan/radv_image.c, 383-396) returns false when `VK_IMAGE_COMPRESSION_DISABLED_EXT` is chained, as M57's depth targets have it,
  so the image has no HTILE and no HiZ. At runtime, `RADV_DEBUG=img` on level 20 shows the 1920 x 1234 target's Z32 and RGBA8 images (and every other render
  target of the replica) with no HTile and no DCC; the only images with them are the 1920 x 1080 D32S8 (HTile) and RGBA8 (DCC), not the replica's
  targets. Events with `nohiz` too (2 / 80,000).
- **DCC**: off on Original's colour targets since M58 (radv_image.c 257-260 for the extension; seen at runtime above). `nodcc` / `nofastclears` not run: nothing of theirs on the target.
- **FMASK**: MSAA images only (radv_image.c 312). **Out-of-order rasterization**: `has_out_of_order_rast = 0` on this GPU (`RADV_DEBUG=info`) and
  only with `VK_RASTERIZATION_ORDER_RELAXED_AMD` (radv_pipeline_graphics.c 3498), which RAC3 never asks for. **DFSM**: `DB_DFSM_CONTROL` punchout
  `FORCE_OFF` (radv_cmd_buffer.c 11663). RADV 26.0.8 has no RADV_DEBUG or RADV_PERFTEST option for either (radv_instance.c 30-128; docs.mesa3d.org envvars).
- **Primitive binning**: on by default (radv_device.c 1340, `pbb_allowed`), but an event with `nobinning` (1 / 80,000).
- **The dynamic depth / colour-write state** of M44: events with `RAC3_PERF_REPLICA_DYN=0` (two pipelines; 2 / 30,000).
- **The replica program's second (dual-source) output**: events with it left out (`RAC3_T60=2`, 1 / 20,000). The two layers' blends do not read it
  (CONSTANT_ALPHA factors), so RB+ dual quad stays on (radv_cmd_buffer.c 12074-12077).

**`RADV_DEBUG=syncshaders`** (the driver waits for each draw's shaders to finish before the next): **0 / 240,000** over the three experiments
(Poisson 0.0001, blocks 0.001). So the fault needs draws in flight together; it says timing, not which unit loses the write. Its cost was not measured (it is a debug option of the driver, not a fix).

**A lead in Mesa, not tested** (it cannot be set from outside the driver): `has_export_conflict_bug = info->gfx_level == GFX11`
(src/amd/common/ac_gpu_info.c 1154). With it RADV (radv_cmd_buffer.c 11699-11706) and radeonsi (src/gallium/drivers/radeonsi/si_state.c 1796-1801)
set `DB_SHADER_CONTROL.OVERRIDE_INTRINSIC_RATE` for blended draws with one sample. The Radeon 890M is GFX11_5 (`gfx_level = 15`, amd_family.h),
so neither driver applies it here; 26.2.8's ac_gpu_info.c (Launchpad `applied/ubuntu/devel`) is the same. If GFX11.5 had the same fault, it would
match: blended draws, one sample, consecutive draws over the same quads (the surface's 64-triangle batches share edges).

**The variants** (testing code on wip/m60, marked `TEMP M60`, in `vk_flush_draw` of runtime/gs/gs_draw.cpp and in tools/gen_vk_shaders.py):
`RAC3_T60` is a bit mask, 0 = main's drawing.

- `1`: a replica blend that is a replace (CONSTANT_ALPHA / ONE_MINUS_CONSTANT_ALPHA, ADD, the constant 1.0: the first layer's ALPHA FIX 0x80) drawn
  with blending off. Cs x 1 + Cd x 0 = Cs, so the picture should not change (not proved).
- `2`: the replica program without its second output (`kGsDrawFsNd`) where neither blend factor reads it.
- `4`: the rendering ended after an AFAIL split's colour pass (the first layer); the next draw begins it again, with the engine's barrier (M58).
- `8`: the split's Z pass left out where it discards every pixel (alpha test NEVER, AFAIL not ZB_ONLY), as the first M59 did on level 29 (there it
  made the fault more frequent); on level 20 it did not (0 / 80,000). So `9` and `12` say nothing more than `8` alone.
- Scripts (scratch/m60): `t60.py` + `t60b.py` (the variants, already in wip/m60's tree), `build.sh <tag>`, `one.sh`, `rd.sh` (one redraw run and its summary),
  `exp1.sh` / `exp2.sh` / `exp3.sh` (the schedules), `tally.py`, `blocks.py` (the counts above); logs `exp*.out`, `r/*.log`, `runs.txt`.
  For example `bash scratch/m60/rd.sh <binary> <tag> 10000:6535-6535 OW 20 k244 RAC3_T60=1`.

**Next steps** (not done):

1. `RAC3_T60=1` and `=4`, each against main by turns, to 300,000 redraws each. `=1` is exact and costs nothing if it holds. `=4` serializes the
   two layers and costs a re-begun rendering and barrier per pair (about 200 a frame on level 20). Then the proofs, the timings and the gate.
2. A pixel history of one event with the variants (M59's `hist*.py`): which draw lost its write, the first layer's or the one after the second layer.
3. Whether other blended pairs lose quads where it shows less: redraws on levels 12 and 29 with `syncshaders` against main.
4. Lead 4 (OpenGL): level 20 OpenGL Original frame 6381, run several times with a picture dump. Is it radeonsi with the same quad? Not done.
5. Secondary, not looked at: level 12's bottom rows (target rows 1000-1001) vary between redraws; Original's bottom edge after Enhanced and back.
6. Report the export conflict question to Mesa (the user's decision).

## The flight between planets (2026-12-15)

The game flies from planet to planet with code of its own, in every level (the loop 0x4d3e20) and in the front end (0x3bd798: a save
loaded at the title). Its frames do not go through the draw frame 0x4010d0: a small one, 0x4d3460 (the front end's 0x3bcdd8), sets the
4:3 projection up by itself (0x3ffac8) and draws the stars, the mobys (the ship, the planets), the lists and the particles. The widened
view never reached it, so the 2D rule narrowed it all to 4:3 with the clear colour beside it; for a while the sides were only made black.

Now 0x4d3460 is a hook point (`tools/codegen/gen/hooks.txt`) and `src/render/view_flight.cpp` draws that frame by hand inside the widened
view (`view_widen_flight`): the same passes, the projection of the picture's shape, the field of view the flight's own. In the front end
the host's level-1 addresses go through a small map of the boot module's copies (`lv_front_map`), only while the frame is drawn. At 4:3
the hook passes through to the game's code. `RAC3_VIEW_FLIGHT=0`: as before, the flight in 4:3 with black sides.

In a flight that starts in a level the two packet buffers are 0x100000 apart, not 0x180000: the 2D marked after a frame's end
(`hud_wide_frame_end`) is bounded by the other buffer's start (`packet_end`), or that frame's later parts (the particles, the planet)
are taken for the HUD and narrowed. `tools/checks/flight_wide.py <shots>` checks the stars at both sides and the planet's roundness.

## The models in the vendor and the pause menu (2026-12-25)

At 16:9 Ratchet in the vendor's armour page came out a third too wide and off his box (issue 52). The vendor (mode 5, 0x4bcce0) goes
through the draw frame 0x4010d0 only as it opens; then, at each frame, it puts the paused picture back and draws its model over it: the
x tangent 0.62 at 0x1e7600 +0xb0, the set-up 0x3ffac8, the moby pass's parts 0x437f80, 0x438040, 0x4380c0. The Trophy Room, a page of
the pause menu (mode 3), does the same in 0x497828. Nothing widens those projections, and the replica took their VU1 primitives for the
widened world's: over the whole view, not in the 4:3 middle where the panel and the texts are.

Now a frame of mode 3 or 5 that no draw frame was widened for (`gs_display.cpp` `menu_models_shown`; one frame later, as its packet is
sent) has `Viewport::vu_flat`: its VU1 primitives are narrowed as the 2D and end at the 4:3 picture's sides. Unlike the flight's 4:3 frame
(`Viewport::flat_frame`) its other primitives keep the 2D's rules: a darkening over the frame still reaches the view's sides. At 4:3
nothing changes.

By reading, not run yet: the vendor's armour, ship and skin pages (its types 3, 2 and 5; the weapons' page draws no such model) and the
Trophy Room at 16:9 and 32:9. The first frame of the vendor's opening, drawn with the draw frame, may still show the model wide.

## The vid-comics' stages (2026-12-16)

Levels 30 to 36 are side-scrollers: a stage ends where the 4:3 picture no longer looks, and a wide picture showed nothing there (black, or
level 35's grey clear colour). `src/render/stage_ends.cpp` puts the drawn camera along the stage for the frame, as a side-scroller's does at
the edge of its map: the picture's side stops at the stage's end and the hero is off the middle, never nearer to the side than 0.85 of the
half picture (at the very end of a stage a thin black strip stays). A stage narrower than the picture (level 35's shafts) is in its middle,
black beside it. The game's camera is put back after the frame, so the game plays as before; at 4:3 nothing changes. The ends are in a
table, by level and height, measured with `RAC3_STAGE_AT=<along>:<height>,...` (the drawn camera 40 frames at each place) and from the
ground's vertices; levels 31 to 34 have a backdrop behind everything and need none.

## Switches

- M60's: `RAC3_PERF_REPLICA_REPLACE=0` (Vulkan) the replica's replace blends drawn blended as before (default: blending off for them, above, "M60").

- M59's: `RAC3_PERF_FAIL_ZPASS`, `RAC3_PERF_FX_DROP` (0 off, 1 with Graphics Original (default), 2 testing: with Original on and off by turns a frame
  each on Vulkan - with RAC3_REDRAW the same frame drawn both ways, Original only -, 3 testing: with Enhanced too); `RAC3_FX_COUNTS=1` (testing).

- M58's: `RAC3_COLOR_COMPRESSION=1|0` (testing: the render targets' colour images compressed with both Graphics settings, as before / with
  neither, on any GPU); `RAC3_VK_BEGIN_BARRIER=0`; `RAC3_VK_VALIDATION=2` (the layer's errors counted by the calls that led to them; `=3` two hazards
  planted too: a run that does not report them proves nothing); `RAC3_REDRAW_IMAGES=<name>,..` (`RAC3_REDRAW` of those images alone: `z<page>`, `c<page>`, `k<page>`,
  `picture`), `RAC3_REDRAW_LIT=1` (the kept vertices and the shadow maps made again each time).

- M57's: `RAC3_DEPTH_COMPRESSION=1|0` (testing: the render targets' depth images compressed as before / uncompressed on any GPU);
  `RAC3_REDRAW=<n>:<from>-<to>` (testing, Vulkan: each of those frames drawn n more times before its own drawing, the render targets'
  depths (M58: and colours, and the picture) compared, `[redraw]` lines; slow; those frames' pictures are not a normal run's).
- M33c's: `RAC3_GS_RT_DATE=0` (testing: the destination alpha test left out in render targets, as before M33c);
  `RAC3_GS_PRIMDUMP=<f1>,..` (`RAC3_GS_PRIMDUMP_DIR`; testing: the replica's primitives of those frames as text, every register
  and vertex as the GS takes them); `RAC3_GS_PCRTC=1` (testing: PMODE, SMODE1 / 2, DISPFB / DISPLAY 1 and 2, EXTBUF, EXTDATA,
  BGCOLOR logged when they change).
- M34's: performance.md "Switches" (`RAC3_PERF_CASTER_REPLAY`, `_WORLD_REPLAY`, `_CASTER_DEPTH`; testing `RAC3_SHADOW_HASH`,
  `RAC3_SHADOW_EXP_VP`).

- M31's: performance.md "Switches" (`RAC3_PERF_SINK_HANDOFF`, `_CAPTURE_SLICES`, `_VIEW_OVERLAY`, `_VIEW_KNOWN`, `_VIEW_DIFF`).
- M25's: performance.md "Switches" (`RAC3_PERF_VU0L`, `_VU0L_EVERY`, `RAC3_PERF_SKIN_RECMEMO`).
- M24's: performance.md "Switches" (`RAC3_PERF_VIEW_PAGES`, `_VIEW_MERGE`, `_VIEW_LAZY`, `_DMA_COPY`, `_SKIN_SIMD`, `_SKIN_MEMO`,
  `RAC3_MRP_SKIN_SHADOW`, `RAC3_GL_ZFX_SCISSOR`).
- `RAC3_PERF_OPAQUE=0|1|2`, `RAC3_PERF_PKT_MEMO=0|1|2` (M9: rac1's held opaque runs and the instances' memo; 2 their checks),
  `RAC3_PERF_COPIES=0`, `RAC3_PERF_XGKICK=0` (M8's) - each on by default, `=0` as before.
- `RAC3_RENDERER=vulkan|opengl|auto` (M23: the graphics API for one run, [vulkan.md](vulkan.md); comma-separated with the words below),
  `RAC3_VK_FAIL=loader|check|first|crash|lost`, `RAC3_VK_MARKERS=1`, `RAC3_VK_VALIDATION=1`, `RAC3_VK_PIPELINE_CACHE=0|1` (rac1's).
- `RAC3_RENDERER=mrp1|batch` (a player's switch; the debug menu's Rendering tab, `RAC3_DEVMENU_DO=<frame>:renderer:mrp1`):
  rac1's renderer (the default when the setup exported its assets) or the batch MRP (the default for the batch MRP's checks).
- `RAC3_GRAPHICS="key value,.."` (testing) the Graphics settings for a run (settings.md); `RAC3_VIEW_PROJ_CHECK=1` the projection
  set-up's hand port against 0x3ffac8 at each draw frame; `RAC3_VIEW_DEBUG=1`, `RAC3_VIEW_FORCE=1` the widened view's two runs (above);
  `RAC3_VIEW_RUNS=1` the single run (M15), `RAC3_VIEW_ORACLE=1` (`_EVERY`, `_SHOW`), `RAC3_VIEW_ORACLE=2`
  (`_SHOW`, `_ALL`), `RAC3_VIEW_RERUN=0` (the single run's steps once, widened: not exact), `RAC3_VIEW_TRACE_ADDR=<hex>`,
  `RAC3_VIEW_PASS_PROF=1` (the passes' and the single run's host time), `RAC3_VIEW_DEBUG_ALL=1` (with `RAC3_VIEW_DEBUG`: every frame's
  picture and packet kick), `RAC3_RAMHASH_FILE=<file>` (above);
  `RAC3_READ_WATCH`, `RAC3_WRITE_WATCH`, `RAC3_WATCH_EXACT=1`, `RAC3_ACCESS_MAP=<file>` (`RAC3_ACCESS_MAP_TO=<frame>`), `RAC3_RAMHASH_MASK`;
  `RAC3_RAMHASH=1`, `RAC3_RAMDUMPS=<f1>,..:<prefix>` EE RAM hashed after every frame, dumped at those frames; `RAC3_CLOCK=<unix
  seconds>` the clock the game reads (sceCdReadClock) fixed, for runs compared frame by frame (level 16 reads it; M11); `RAC3_MRPW_TARGETDBG=1` where the world renderer's marks draw.
- `RAC3_MRPW_PROJ=1` projection 1 (M4 / M5's), default 0 (render_view.h); `RAC3_MRPW_FX=0` the sky and particles left to the replica;
  `RAC3_MRPW_LINES=1` (testing) the GS lines among the sky's, the particles' and set 8's primitives drawn, one GS pixel thick: this
  renderer leaves them out otherwise, and the replica does not draw them either. The exit report says how many each range had, of
  which PRIM, and where the first was;
  `RAC3_VIEW_FOV_SCALE` (testing) projection 0's field of view.
- `RAC3_MRPW_FOG=0|1|2`; `RAC3_MRPW_DIR` the assets' directory; `RAC3_MRPW_LEVELS=<n>` the levels whose assets stay in memory (2); `RAC3_MRPW_TFRAG_GPU=0` the terrain's draws on their program.
- `RAC3_MRPM=0` the mobys left to the batch MRP (M4's mode; the Rendering tab's checkbox); `RAC3_MRPM_FALLBACK=replica` a frame whose
  mobys' classes the assets lack left whole to the replica (default: those draws run on their program by the walker);
  `RAC3_MRPM_PARALLEL=0` the moby range walked after the world's on its VU1; `RAC3_MRPM_DIR` the moby assets' directory.
- Testing: `RAC3_MRPM_FALLBACK_CHECK=1` (the replica's moby starts in the ranges left to it against the walker's runs of them);
  `RAC3_MRPW_SCENE_CHECK=1` (the replica runs the world's programs, the batch MRP's world parts off; each draw
  start's kicks against the scene's: the CPU's of the asset draws, the walker's own of the rest, as the GS reads them);
  `RAC3_MRPW_TFRAG_VERIFY=1` (the compute program's vertices and triangles read back against tfrag_kick on the walker's VU1
  memory); `RAC3_MRPW_TEXCHECK=1` with the scene check (each draw's triangles' textures as the replica read them against the
  level textures the scene names); `RAC3_MRPW_RUN=1` (every draw start run on its program: the walker's own reference);
  `RAC3_MRPW_DEBUG=1`; `RAC3_MRPW_TFA_REPLAY=<n>` the tfrag A draws replayed before a tfrag B start (16; 0 none);
  `RAC3_MRPW_TFBDBG=<capture>` (with the scene check) each tfrag B start's VU1 state against the real one's, 15 captures from that one.
