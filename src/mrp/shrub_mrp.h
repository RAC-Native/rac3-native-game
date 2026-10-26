// The MRP's shrubs (milestone M2): shrub A's draw start (micro 0x063, the no-clipping program; world_mrp.h) drawn by the
// GPU inside the GS replica's primitive order, without running the program and without the replica reading its kicks.
//
// At a set-up start of shrub A (0x011 / 0x015) the packet the start finds is traced once per content (world_mrp.h
// shrub_trace: its kick program, which of the packet's vertices each kicked vertex takes). At a draw start (0x063):
//   - the template: the packet as the draw start reads it (its vertex arrays after the set-up, the kick program), interned
//     by content, uploaded once (its arrays and the kicked vertices' sources);
//   - the plan: the kick program read as the GS replica reads the kicks (the GIF tags' PRIM, the texture prims' A+D, the
//     strips' vertex queue): the triangles, in order, in runs of one drawing state, and the register writes before each run;
//     per template and A+D values, its triangles' corners uploaded once;
//   - the record: per instance its rows, its 24 lit colours with the alpha, its fog (worked out as the program does), into
//     the frame's records;
//   - a batch (gs_emu.h HostBatch, Primitive type 9) where the kicks would have gone: its groups the drawing states the
//     replica would give the runs' triangles (instance 0 from the GS's registers now, the others after an instance's
//     writes), its segments the draws in the kicks' order (one for all the instances when the packet has one run). The
//     GS's registers then as the last instance's kick leaves them (that kick, worked out on the CPU, read for its register
//     writes only); the VU1 state as the program leaves it in what later starts read (skip_state in the .cpp);
//   - drawn (gs_draw.h BatchDrawer): the vertex shader works out each kicked vertex as the program does (mrp_batch.h
//     kVuGlsl): the rows' transform, Q, STQ, the XYZ through FTOI4, the colour and the fog, then the replica's vertex
//     (the XYOFFSET taken off, the colour as the drawing's bytes / 255, the window depth), its fragment shader the replica's.
// Shrub B (the clipping program, data dependent) is left to the program (the faithful path).
//
// RAC3_MRP_SHRUB: 0 off (the faithful path); 1 on (the default); 2 check: the program runs and draws as always, and at
// every draw start the batch is made too and checked against it: the CPU's kicks (the record's vertices worked out on the CPU
// as the shader does) qword by qword against the program's; the batch's triangles (the CPU expansion, as the replica makes
// them) against the primitives the replica made of the kicks; the GS's register state the batch leaves against the kicks';
// the VU1 state skip_state leaves against the program's, every difference there followed through the later starts (any
// program's), run on both states: their kicks, as the GS reads them, must not differ. 3 GPU check: as 1, the vertex shader also
// writes what it hands the fragment shader, read back the next frame and compared with the CPU's. 4 dual: the batches and the
// program's kicks both made, the frame drawn with either and the pictures compared (src/host/gs_display.cpp dual_draw). A
// summary at exit (and every RAC3_MRP_SHRUB_EVERY draw starts in mode 2).
// Host code (`// orig: (none)`).
#ifndef RAC3_MRP_SHRUB_MRP_H
#define RAC3_MRP_SHRUB_MRP_H

namespace rac3::mrps {

// Installs the shrubs' start hook (vu1::g_start_hook, chained after the one installed before it) and the batch drawer,
// unless RAC3_MRP_SHRUB=0. The host, after vu1_programs_register and the other hooks, with the GL context current.
void shrub_mrp_install();
// The summary to stderr (the host, at exit).
void shrub_mrp_report();

}  // namespace rac3::mrps

#endif
