# The MRP

The MRP (the Modern Rendering Pipeline, decisions 4 and 10) draws level 1's 3D on the GPU from what the VU1 programs are
given, instead of running the programs and letting the GS replica read their kicks. The picture is the faithful one, pixel
for pixel: every vertex is worked out with the VU's arithmetic (round toward zero, denormals flushed, operands clamped), in
the order the program works it out, and drawn inside the replica's own primitive order with the replica's GS state. It is
host code (`src/mrp/`, `// orig: (none)`); what it stands for is the ported VU1 programs (`src/game/vu/vu_programs.h`),
which remain the reference and the fallback.

## How

```mermaid
flowchart LR
    VIF["VIF1: the chain's unpacks<br/>into VU1 memory"] --> S{"a VU1 start<br/>(vu1::g_start_hook)"}
    S -->|"a draw the MRP takes"| T["template (interned)<br/>+ record (per draw)"]
    S -->|"the rest"| P["the ported program"] --> R["the GS replica<br/>reads the kicks"]
    T --> B["MRP batch (Primitive type 9)<br/>in the replica's order"]
    T --> ST["GS registers after,<br/>VU1 state after (skip_state)"]
    B --> D["the frame's draw: the batch's segments<br/>with the replica's GS state"]
    R --> D
```

- **The start hook.** Each part hooks the VU1 starts of its program (known by the hash of its micro code) and decides
  per start: the batch, or the program (a state the batch does not draw: FST, DATE, the frame sampled as a texture).
- **Templates.** What does not change from one draw to the next: a model's kick program (which source each kicked
  vertex's position, Q, UV and colour come from), traced once on the game's own VU1 state with tagged inputs (the
  ported program run on copies whose inputs name their source), checked against a run on the real inputs, and its GS
  stream read as the replica reads it (the plan: the runs of one drawing state, their triangles' corners). Interned by
  the words the program reads; uploaded once into a storage buffer (`mrp_batch.h` `GpuWords`).
- **Records.** What a draw changes (an instance's rows, colours, fog, morph factor; the terrain's whole image): a few
  words per draw appended to the frame's buffer (`FrameWords`), uploaded once per frame.
- **Batches.** A `gs::HostBatch` (type 9) put where the kicks' primitives would have gone (`Gs::add_host_batch`): its
  groups are the drawing states the replica would have given the kicked triangles, its segments are drawn by the part's
  drawer with the replica's state set (depth, alpha test and AFAIL's two passes, blending, fog, texture function,
  clamp, scissor), in the replica's runs of one state. The vertex shader does the program's arithmetic
  (`mrp_batch.h` `kVuGlsl`) and writes what the replica's vertex shader writes. Consecutive draws of one template and
  state are merged into instanced segments.
- **What the program leaves.** The GS registers as the kicks leave them (the stream's register writes and vertex queue,
  `gif_state_only`); the VU1 state later starts read (`skip_state`, written by hand from the program's end and shown
  complete by the check below).

## What it draws

| Program | Starts | MRP | Switch | Milestone |
|---|---|---|---|---|
| tfrag A (the terrain; RC1's word for word) | 0x004 / 0x006 / 0x00c / 0x014 raw records, 0x008 / 0x00a / 0x00e / 0x010 / 0x012 LOD morph | compute shader + vertex shader (`tfrag_mrp`) | `RAC3_MRP_TFRAG` | M5 |
| shrub A | 0x063 a packet's instances | templates per packet (`shrub_mrp`) | `RAC3_MRP_SHRUB` | M2 |
| tie A (RAC3's own) | 0x000 an instance; 0x002 the same with the culling | templates per class list (`tie_mrp`); the culling in the vertex shader | `RAC3_MRP_TIE` | M4, M5 |
| mobys | 0x00e (0x00c) the plain draws | templates per part (`moby_draw_mrp`) | `RAC3_MRP_MOBY` | M3 |
| (VU0 / EE) the mobys' skinning, 0x3f6ff0 | a skinning record | its CPU reference in its place (`moby_skin_mrp`, `moby_mrp`) | `RAC3_MRP_MOBY` | M1, M3 |

Every switch: `0` the program (the faithful path), `1` the batches (the default), `2` the draw check, `3` the GPU check,
`4` dual (below); `RAC3_MRP_MOBY` has its skinning's check at 2 and the draws' at 3, 4, 5 (6 / 7 the skinning replacement's:
`src/mrp/moby_draw_mrp.h`, `moby_skin_mrp.h`). The set-up starts (tfrag A 0x000; shrub A 0x011 / 0x015; tie A 0x006 / 0x008 / 0x00a / 0x010 / 0x016;
mobys 0x000) still run: they convert the class's data in place for the draws that follow.

### The terrain (M5)

tfrag A is not a function of a few inputs per draw: it transforms the entry's records through the view, morphs the finer
LODs' vertices toward their parents by the view depth, substitutes a parent's vertex info past the band, fixes the lists
up, and sends its strips with ADC near the guard band (the last three vertices' clip flags). As rac1-native-game's
`mrp_tfrag_gpu`: the template is the image's structure (the header, the lists, the vertex infos, the strip table, the
texture prims' A+D, the pass's tags 0x292 / 0x294) with its plan (the steps T / M / MS / F, run in order when an iteration
reads another's output; the emission's walk); the record is the image itself as the chain left it in VU1 memory (up to
0x146 qwords) and the pass's 14 constants. At the frame's first terrain segment one dispatch runs a workgroup per draw:
the steps on the image in shared memory, then each sent vertex's STQ / RGBA / XYZF2; the segments' vertex shader makes the
replica's vertices of them and drops a triangle whose closing vertex has ADC. The program's addresses wrap in the 16 KB
memory (a vertex info's record 0x1000 is the image's qword 0), and the compute shader wraps them so. Only the GPU knows the
last strip's vertices, so the vertex queue and the vertex in progress the batch leaves in the replica are poisoned; mode 3
counts the primitives that read them (none: every later packet sets PRIM and each vertex's STQ / RGBAQ). `skip_state`
clears the clip flag, as the program's last strip change does: tfrag B's start 0x002 reads the flags it finds.

### The ties' culling (M5)

Tie A's 0x002 is 0x000 followed by a loop (0x3bd..0x3fb) over a table at VU1 qwords 30.. (per strip of the packet its
end, start and winding bits): for each strip triangle (A, B, C), with the vertices' XYZF2 ITOF4'd, E1 = B - A, E2 = C -
B, the MAC flags the test reads four instructions late are the cross product's z, E1.x E2.y - E2.x E1.y for an even triangle
and its opposite for an odd one (OPMULA, then OPMSUB into vf0: an FMAC into vf0 sets the flags as any other; until M61 the ports
set none there, and the plain ties' triangles were judged by the first product alone, so that visible faces went missing); when their sign and zero bits (0x22) equal the
strip's bits XOR the instance's (its qword 5's z), C gets ADC. Read from the generated port and checked offline first
(400 draws' culling against a model of the loop, instruction by instruction). The template keeps, per kicked vertex that
closes a strip triangle, the two before it, the parity and the strip's bits; the vertex shader makes the test. A run all
of whose triangles are culled is no segment (found on the CPU, testing the run's triangles until one is kept): with it,
the replica's runs of one state, which the AFAIL split draws as one, were not the kicks' (the dual check found one
pixel).

### The ties' templates over a long session

A tie template's identity is the words its kicks depend on and nothing more. Before, a long session grew templates without
end (21,391 in a 5-minute interactive session, 18,420 frames; a key's bucket full at 256, the rest of its draws left to the
program, 222,468 of them) and never dropped one. What changed from one template of a key to the next (logged per word):

- **the culling table's unread words**: qword 30's y z w (another region's leftovers: a colour, integers) and the qword after the
  last strip, which the loop loads but does not use. The identity now has the words the loop reads (qword 30's x, each strip's
  x z w, 16 bits each); `skip_state` takes vf9 (that last qword) from memory.
- **a morph target the game writes each frame** (a class whose list's last qwords, a morphing vertex's position A, move a little
  every frame) and **UVs written anew** (a scrolling texture);
- **a texture placed anew in the GS's memory each frame**: the A+D TEX0 / MIPTBP1 of the skeleton, their base pointers
  changing frame to frame.

A start whose words differ from a template of its key in those only (a list qword's x y z with its w the same; an A+D's data
with its register the same, not PRIM) gets a template made of that one (`words_change` / `with_dyn`): those list qwords' x y z
go into the record (the vertex shader's `lwv` reads them there through the template's map, the CPU's paths from the draw's
copy of the list), those A+D values are the draw's (`wval`: the run states, the groups' GS state, the kicks of mode 2, the GS
state after), as long as they rewrite their registers where the template's values did (`same_dedup`: the runs are then the
template's). A list qword whose x y z no kicked vertex reads (shown by runs with them poisoned) is in no identity but by its w.
The key hashes the list's first qword and the w of the next three only. A template not drawn for 600 frames is dropped, its
words in `GpuWords` released and reused (`GpuWords::release`, the reused ranges uploaded again); the frames counted, and what is
still read kept, as for the other parts (below).

The playtest's teleport tour (`scratch/play/t5env.sh`, 20,000 frames to level 2's load):

| | Templates made | Lookups missed | Kept at most / at the end | Left to the program |
|---|---|---|---|---|
| before | 34,199 | 50,477 | 34,199 (none dropped) | 16,278 draws (too many templates of one key) |
| after | 7,522 (1,730 made of another) | 7,522 | 1,316 / 792 | none |

The pictures every 500 frames and EE memory at frame 12,000 are the same as before (but for the IOP clock's BCD minutes and
hours); to frame 12,700, the draw check (mode 2, 4.63 million draws, 795 million qwords, 164 million triangles, the GS state
after: 0 differences), the GPU check (514 million vertices: 0) and dual (11,520 frames: the whole frames 0 pixels; the batches
alone one frame, 10,679, 10 pixels at the target's right edge, max 38: open). The following through later starts found 78 shrub
A starts (0x063, frames 11,818..11,936, level 1's end scene) kicking otherwise: each read one qword of a tie's output buffer
(a kicked vertex's RGBAQ, the colour the program stores there) that the shrub's data does not unpack anew. `skip_state` now
writes the kicked vertices' RGBAQ into the buffer as the program does (the template's `rgbaq`: per kicked vertex its qword
and colour; the STQ and XYZF2 qwords, which no later start was found reading, are left): the following, 4.70 million later
starts, 0 (with `RAC3_MRP_TFRAG=0`, as the check asks: with the terrain's batches on, one later start 0x002 (a clipping program's) between frames 2,000 and 3,000 kicks
otherwise from the CLIP flags the terrain's skipped starts leave); the GPU check 514 million vertices 0, dual as before, the
pictures (38, to 12,700, every part on against every part off) the same. The tower's few pixels the
playtest found 5 levels apart at its frames 9,780..9,890 (10,230..10,340 now that the movies run at their speed) do not show:
the batches against the program every 10 frames over 10,150..10,400 the same pictures (at 48dbf77 too), the dual check none
there.

### The other parts' templates, and the levels' assets, over a long session

The terrain's, the shrubs' and the mobys' templates (`tfrag_mrp`, `shrub_mrp`, `moby_draw_mrp`) were never dropped: each level
visited, each camera, left its own. They now go when no draw used them for 3,600 frames (a minute; `RAC3_MRP_TPL_KEEP`), looked
for every 600 (`mrp::TemplateClock`, `mrp::drop_unused`). The report's `dropped unused` counts them.

- **Nothing still read is freed.** A template is owned (`std::shared_ptr`) by its table and by every batch that draws it, and its
  words in `GpuWords` go back with it (`mrp::OwnedWords`): they are reused once neither has it. A shrub's plan holds its template
  and that one its trace, so the addresses their keys are made of stay theirs. A reused range is uploaded in order on OpenGL, and
  on Vulkan into a frame slot's own copy, written once that slot's frame is off the GPU.
- **A pause ages nothing**: the clock counts the frames in which the VU1 ran, not those shown again (`mrp::frame_serial` does).
- **A level come back to** finds its templates gone and makes them again: a template is a function of the VU1 memory it is looked
  up by, so the same words give the same template.
- `GpuWords::release` joins neighbouring free ranges: big templates find room again, and the buffer stops growing.

The MRP's world renderer kept each visited level's assets (`WorldAssets`, `MobyAssets`, with the GPU templates' words) to the end
of the game. Two levels' now stay (`RAC3_MRPW_LEVELS`; `src/render/level_assets.h`): the level left and the one gone to. An older
one is held by the frames built of it (`WorldFrame::assets`), its walker and the preload's thread, and freed with the last of
them. While any of them has it, its level gets that very one again, so there are never two of a level. A level whose assets are
gone reads its files again, on the preload's thread at its load, as at its first visit (`[mrpw] level N's assets read ahead at
its load in N ms`; `let go` when they go).

`tests/mrp_memory/run.sh <build directory>` checks the words, the clock and the levels, with no game data. The savings, the
frame times and the pictures are still to be measured in the game.

## The checks

The same for every part, at 0 differences before a part is on by default:

- **2, the draw check.** The program runs and draws as always; at each draw the batch is made too, and compared: the CPU's
  kicks (the template's expansion, or the CPU reference) against the program's, as the GS reads them; the batch's
  triangles against the replica's primitives of the kicks; the GS register state after; the VU1 state `skip_state`
  leaves against the program's, each difference followed through the later starts on both states (their kicks must
  not differ) until the states are the same again. A check runs with the MRP parts outside its hook off (the terrain's is
  outermost: `RAC3_MRP_TFRAG=0` when checking the ties), so that its following sees every start.
- **3, the GPU check.** As 1, the GPU's vertices (or the compute shader's words) read back and compared with the CPU's.
- **4, dual.** Both the batches and the program's kicks are made; the host draws the frame both ways, alone and whole,
  and compares the pictures (`gs_display.cpp` `dual_draw`). (A render target made while drawing was cleared under the
  drawing's scissor box and colour mask, the rest of it the GPU's memory as it was: made anew for each of the four drawings,
  the bloom's half-size target, sampled past what the frame draws into it, showed a different garbage band each time - the
  whole frames' alpha and colour differences of about one frame in 400 in the bloom's targets - and one run in a few showed it
  across the frame's bottom. `gs_draw.cpp` `clear_whole` clears a new target, and a new depth buffer, whole.)
- **The pictures.** Frames 2300 / 2500 / 2800 with every part on, against every part off: the same files (with real-speed movies those frames have no 3D: 3500 / 4000 too).
- `RAC3_WORLD_MRP_CHECK=1` (M0): rac1-native-game's CPU references of tfrag A / B and shrub A / B (`world_mrp.h`) against
  the programs' kicks at every start; `RAC3_MRP_MOBY=2` (M1) the skinning's reference against the game's.

Level 1 to frame 2800 (`scratch/pads2.txt`):

(These frame numbers predate the movies running at their real speed: level 1's gameplay now starts at about frame 2900,
and a run to 2800 draws no 3D at all. The checks are run to frame 4000 with `scratch/pads.txt`; the figures below are the
old run's.)

| Part | Draw check (2) | GPU check (3) | Dual (4) |
|---|---|---|---|
| M0 world references | 130,139 starts, 59 million qwords: 0 | | |
| M1 skinning | 24,805 records, 202,285 parts: 0 | | |
| M2 shrub A | 67,767 starts, 8.2 million triangles, GS state, later starts: 0 | 24.7 million vertices: 0 | 2,160 frames: 0 pixels |
| M3 mobys 0x00e | 656,741 kicks, 16.3 million triangles, GS state, later starts: 0 | 48.9 million vertices: 0 | (the pictures at 2300 / 2500 / 2800 identical; EE memory at 2500 too) |
| M4 tie A 0x000 | 513,592 draws, 89.9 million qwords, 19.1 million triangles, 483,200 later starts: 0 | 57 million vertices: 0 | 0 pixels |
| M5 tfrag A | 56,897 draws, 12.7 million qwords (the CPU reference against the program), 2.52 million triangles, GS state, 1.06 million later starts: 0 | 3.70 million vertices: 0; the poisoned tail read by 0 of 3.42 million primitives | 2,160 frames: 0 pixels |
| M5 tie A 0x000 + 0x002 | 576,598 draws (63,006 culled), 100.3 million qwords, 20.1 million triangles, GS state, 420,274 later starts: 0 | 63.8 million vertices (and the culling's verdicts): 0 | 2,160 frames: 0 pixels |

## What still runs a VU1 program

Per gameplay frame (frames 2500..2800, `RAC3_MRP_PROF=1`; the GS replica's share of it in brackets):

| Program | Starts per frame | ms per frame | Why |
|---|---|---|---|
| mobys 0x00a (the clipping draw) | 11.5 | 0.20 (0.08) | the clipper's output is not in any reference |
| particles 0x015 | 3.9 | 0.14 (0.13) | cheap: the time is the replica's, a few sprites |
| tfrag B 0x002 (clipping) | 3 | 0.12 (0.04) | the references cover its unclipped triangles only |
| tie B (clipping) | 16 | 0.12 (0.02) | as tfrag B |
| shrub B 0x063 (clipping) | 4 | 0.09 (0.02) | as tfrag B |
| tie A 0x012 (the colours replaced) | 5 | 0.04 (0.02) | rare |

The clipping programs together cost about half a millisecond a frame; drawing them would mean writing their clippers'
output exactly (on the GPU, or expanded on the CPU from references that do not cover it yet), for at most that. The sky
has no VU1 program: its shells are the EE's own GIF packets through VIF1's DIRECT, with the HUD and the other 2D 2,733 of
the replica's 5,174 primitives a frame (an estimated 0.5 ms of the replica's time); not taken.

## The timings

A gameplay frame of level 1 (frames 2500..2800, `RAC3_FRAME_PROF=1`: the game's update, then the frame's display):

| When | Update | Display | The replica's primitives |
|---|---|---|---|
| the VU1 programs first ported (status at the time) | ~150 ms | | |
| before M3 | 71.6 ms | | |
| M3 (the mobys, their skinning replaced) | 58.4 ms | | |
| before M4 (the replica's texture cache, 6663c2b, between) | 30.0 ms | 8.1 ms | 43,200 |
| M4 (tie A 0x000) | 27.2 ms | 5.0 ms | 12,000 |
| M5 (tfrag A, tie A 0x002) | 27.0 ms | 4.9 ms | 5,200 |
| (the same build, every part off) | 45.7 ms | 12.8 ms | 88,900 |

M5 alone: tfrag A 1.14 -> 0.35 ms a frame, tie A 0x002 0.69 -> 0.45 ms, the DMA sink (VIF1, VU1, the replica) 9.4 ->
8.5 ms. What is left of the update is mostly the game's own code and the mobys' VU0 / COP2 work (`RAC3_SAMPLE_PROF`).

## Switches (testing)

- `RAC3_MRP_SHRUB`, `RAC3_MRP_MOBY`, `RAC3_MRP_TIE`, `RAC3_MRP_TFRAG`: as above; `RAC3_MRP_SHRUB_EVERY`, `RAC3_MRP_MOBY_EVERY`, `RAC3_MRP_TIE_EVERY`,
  `RAC3_MRP_TFRAG_EVERY=<n>` a draw check's summary every n checked draws.
- `RAC3_MRP_PROF=1` (`src/mrp/mrp_prof.h`): each VU1 start timed by program and micro address (the program's run or the
  batch made in its place, the replica's share of its kicks), the DMA sink, the replica's primitives by source; from
  frame `RAC3_MRP_PROF_FROM` (2500).
- `RAC3_MRP_ASSET_CHECK=1` (or `=<dir>`; `src/mrp/mrp_asset_check.h`): the setup's world asset (shrub packets, tie draws,
  tfrag images) and moby asset (packets, skinning) against what the game feeds shrub A / B and tfrag A / B, the tie and moby
  templates the batch MRP traces (the same traces, `src/mrp/tie_trace.h`, `moby_trace.h`) and the skinning parts it decodes
  ([level-core.md](formats/level-core.md) "The world asset", "The mobys").
- `RAC3_VU_FALLBACK=1`: the starts no port ran. `RAC3_FRAME_PROF=1`, `RAC3_SAMPLE_PROF=<file>` with `RAC3_SAMPLE_FROM`.
