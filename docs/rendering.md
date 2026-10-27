# Rendering

How a frame is drawn, after rac1-native-game's [Rendering](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/rendering.md)
page: what is the same, what RAC3 does otherwise, and how far the port of rac1's renderer has come
([renderer-port.md](renderer-port.md) has its plan and milestones).

In short: the game's own render code runs (level 1's draw frame 0x4010d0 and the moby pass ported by hand, the rest
generated) and decides what is drawn. Two renderers draw the 3D from those decisions:

- **the batch MRP** ([mrp.md](mrp.md), `src/mrp/`, the default): the GS replica walks the frame's chain as the PS2's VIF1 /
  VU1 / GS would, and at each draw start of a VU1 program it knows (tfrag A, shrub A, tie A, the mobys' plain draws) it puts a
  GPU batch where the kicks' primitives would have gone. Pixel for pixel the picture of the ported VU1 programs.
- **rac1's renderer** (`src/render/`, `RAC3_RENDERER=mrp1` or the debug menu's Rendering tab; M4: the world): tfrag, tie and shrub
  drawn from the setup's assets (`assets/generated/mrp/world/level<N>/`) with a scene decoded from the world passes' chain on a
  private VU1. The mobys, the particles, the effects, the sky and the 2D stay the batch MRP's and the replica's (M5, M6).

## How the PS2 drew a frame

As RC1's (rac1's page): the EE runs the game and builds DMA chains; the VIF unpacks into VU1; the VU1 programs transform,
light, fog and clip, and kick GS packets; the GS rasterises. RAC3's draw frame is rac1's `render_frame` almost call for
call (renderer-port.md "The frame"): the sky, tfrag 0x4adbc0, tie 0x4af6d0, the effects, shrub 0x4a2198 (after the
effects, unlike RC1), the mobys, then the 2D. tfrag A and B and shrub B are RC1's programs word for word; shrub A differs by one
instruction; the tie programs are RAC3's own (src/mrp/tie_mrp.h has the model).

The packet a frame builds is sent at the next frame's start (main_loop.md §3, step 3: 0x4c1d30): the draw of frame N and
its kick happen in two different passes of the game's loop.

## The threads

Three threads (status.md, `src/host/frame_pipe.h`, `gs_display.h`), and with rac1's renderer a fourth:

- **the game's thread** runs the game's code; its DMA kicks are walked there (`runtime/kernel/ee_hw.cpp`, the DMAC's tags) and
  their streams handed to the sink;
- **the DMA sink's thread** runs VIF1 / VU1 / the GS replica / the batch MRP on those streams, in their order;
- **the GL's thread** draws the frame taken at the update's end (pipelined: frame N drawn while N + 1 updates);
- **the scene's worker** (`rac3-wscene`, rac1's scene worker) builds the world's scene of a frame while the others go on.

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
(`g_vif1_stream_observer`, `ee_hw_observe.h`) before the sink has it: the pieces of the noted ranges are copied (the
capture: the bytes the DMA read, at the time it read them), and their spans go into the sink's queue ahead of the stream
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
the scene's worker, the textures on the GL's thread): to move into the level's load (M5).

## Switches

- `RAC3_RENDERER=mrp1|batch` (a player's switch; the debug menu's Rendering tab, `RAC3_DEVMENU_DO=<frame>:renderer:mrp1`):
  the world by rac1's renderer, or by the batch MRP (the default).
- `RAC3_MRPW_FOG=0|1|2`; `RAC3_MRPW_DIR` the assets' directory; `RAC3_MRPW_TFRAG_GPU=0` the terrain's draws on their program.
- Testing: `RAC3_MRPW_SCENE_CHECK=1` (the replica runs the world's programs, the batch MRP's world parts off; each draw
  start's kicks against the scene's: the CPU's of the asset draws, the walker's own of the rest, as the GS reads them);
  `RAC3_MRPW_TFRAG_VERIFY=1` (the compute program's vertices and triangles read back against tfrag_kick on the walker's VU1
  memory); `RAC3_MRPW_TEXCHECK=1` with the scene check (each draw's triangles' textures as the replica read them against the
  level textures the scene names); `RAC3_MRPW_RUN=1` (every draw start run on its program: the walker's own reference);
  `RAC3_MRPW_DEBUG=1`.
