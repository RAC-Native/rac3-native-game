// The MRP's terrain drawn by the GPU (milestone M5): tfrag A's draw starts (0x004 / 0x006 / 0x00c / 0x014 the strips from the
// raw records, 0x008 / 0x00a / 0x00e / 0x010 / 0x012 with the LOD morph first) drawn inside the GS replica's primitive order as
// MRP batches (mrp_batch.h, gs_emu.h HostBatch), without running the program and without the replica reading its kicks.
//
// tfrag A is Ratchet & Clank 1's program word for word; its CPU reference is world_mrp.h tfrag_kick (rac1-native-game's, the
// M0 check: 0 differences in level 1). Unlike the ties' and the shrubs', what it kicks is not a function of a few inputs per
// draw: per draw it transforms the entry's records through the view, morphs the finer LODs' vertices toward their parents by
// the view depth, substitutes a parent's vertex info for a vertex past the band, fixes the lists up, and sends the strips with
// ADC near the guard band (data dependent, the three last vertices' clip flags). As rac1-native-game's mrp_tfrag_gpu
// (docs/rendering.md "tfrag on a compute shader"), the work is a compute shader's:
//   - a template per image structure and start (interned: the header, the lists, the vertex infos, the strips' table, the
//     texture prims' A+D, the pass's GIF tags 0x292 / 0x294 compared; the records' qwords are data): the plan, the program's
//     steps (T, M, MS, F: their lists, counts, bands; run in order when an iteration reads what another writes) and the
//     emission's static walk (per sent vertex its vertex info, its strip position, whether its clip flags count), and the GS
//     stream read as the replica reads it (the runs of one drawing state, the strips' triangles). Checked when made against
//     a run of the program on a copy of the state;
//   - a record per draw: the entry's image as the chain left it in VU1 memory (the image's qwords from the buffer base, the
//     view at 5..8 among them) and the pass's 14 constants (0x290..);
//   - at the frame's first tfrag segment drawn, one dispatch: a workgroup per draw runs the steps on the image in shared
//     memory and writes each sent vertex's STQ / RGBA / XYZF2 as the program kicks them (the VU's arithmetic: kVuGlsl);
//     the segments' vertex shader makes the replica's vertices of them, a triangle whose closing vertex has ADC dropped.
// The GS's registers then as the kicks leave them; the vertex queue's and the vertex in progress's values (the last strip's
// last vertices, which only the GPU works out) left poisoned: mode 3 counts the primitives that would read them (none: every
// later packet sets PRIM and each vertex's STQ / RGBAQ). The VU1 state as the program leaves it in what later starts read
// (skip_state). tfrag B (the clipping program) is left to it. (A run of one state whose triangles the ADC all drop would still
// be a segment, where the kicks have nothing: the replica's runs of one state, which its AFAIL split draws as one, could then
// differ; none in level 1, where no tfrag A triangle has ADC.)
//
// RAC3_MRP_TFRAG: 0 off; 1 on (the default); 2 the draw check: the program runs and draws as always, and at every draw the
// batch is made too and checked: the CPU reference's kicks against the program's, qword by qword (as the GS reads them), the
// batch's triangles (the CPU reference's vertices on the template's corners) against the replica's primitives of the kicks,
// the GS's register state, the VU1 state skip_state leaves (each difference followed through the later starts on both
// states, whose kicks must not differ); 3 the GPU check: as 1, the compute shader's vertices read back and compared with the
// CPU reference's, and the primitives reading the poisoned tail counted; 4 dual: the batches and the program's kicks both
// made, the frame drawn with either and compared (gs_display.cpp dual_draw). A summary at exit (and every
// RAC3_MRP_TFRAG_EVERY checked draws in mode 2).
// Host code (`// orig: (none)`).
#ifndef RAC3_MRP_TFRAG_MRP_H
#define RAC3_MRP_TFRAG_MRP_H

namespace rac3::mrpf {

// Installs the tfrag start hook (vu1::g_start_hook, chained after the one before it) and the batch drawer, for RAC3_MRP_TFRAG
// 1..4. The host, after the ties' (tie_mrp.h), with the GL context current.
void tfrag_mrp_install();
// The summary to stderr (the host, at exit).
void tfrag_mrp_report();

}  // namespace rac3::mrpf

#endif
