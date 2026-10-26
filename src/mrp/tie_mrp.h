// The MRP's ties drawn by the GPU (milestone M4): tie A's plain instance draws (micro 0x000) drawn inside the GS replica's
// primitive order as MRP batches (mrp_batch.h, gs_emu.h HostBatch), without running the program and without the replica
// reading its kicks.
//
// Tie A (RAC3's own program) keeps in VU1 memory, after a class's set-up start
// (0x008, or 0x00a / 0x00c / 0x00e / 0x010 its variants: the class's vertex lists unpacked, ITOF'd, in place):
//   - the class's vertex list from vi2 (48): per vertex its position qword (x y z floats, w the vertex's offset in the
//     output buffer, as a float) and its UV qword (s t q floats); a morphing vertex three (position A, position B, UV: the
//     position A m + B); the lists' ends in vi4 / vi6 / vi7 / vi8 (output addresses, rebased per instance through vi15),
//     vi5 / vi14 their kinds;
//   - two output buffers (vf21.x / .y, as floats 2^23 + address; rotated by MR32 at each instance start) holding the class's
//     GIF packet: its tags and A+D written by the set-up start, its vertex slots (STQ RGBAQ XYZF2) by the instance start;
//   - two instance buffers (vf22.x / .y; vi3 the current): an instance's rows R0 R1 R2 T (+0..3), +4 x the morph factor m,
//     y the alpha (0x80, else the program rewrites the colours first), +5 z the culling's sign, w the fog; from +6 one colour
//     qword per vertex the program works out (a vertex of the dual list sharing its colour with its twin).
// The instance draw (0x000; 0x002 the same with the back faces' ADC bits set by the culling loop 0x3bd, data dependent: left
// to the program; 0x012 / 0x014 the colours first replaced) works each vertex of the list out (software pipelined):
// P = T + R0 x + R1 y + R2 z (MULAw / MADDAx / MADDAy / MADDz), Q = 1 / P.w (DIV, the pipeline's: another vertex's, or the
// Q the program found), STQ = UV Q, RGBAQ the colour qword, XYZF2 = FTOI4(P Q) with F = FTOI4(fog); stores it into the slot
// its w names (two for a dual vertex), and kicks the buffer.
//
// What the kick is made of depends on the class's list, the buffer's skeleton (tags, A+D), the list ends and the start: a
// template per such content (interned: the words the program read, compared), traced once on the game's own VU1 state with
// tagged inputs (the ported program run on copies: which list qword each kicked vertex's position, Q, STQ's Q and UV come
// from, which colour, which positions morph), checked against a run on the real inputs, its GS stream read as the replica
// reads it (the plan). Per instance the record: the rows, m, F, the Q found, the colours; drawn by a vertex shader that works
// each kicked vertex out as the program does (mrp_batch.h kVuGlsl). The GS's registers then as the kick leaves them, the
// VU1 state as the program leaves it in what later starts read (skip_state). Tie B (the clipping program) is left to it.
//
// RAC3_MRP_TIE: 0 off; 1 on (the default); 2 the draw check: the program runs and draws as always, and at every plain
// instance draw the batch is made too and checked: the CPU's kicks against the program's, qword by qword (as the GS reads
// them), the batch's triangles against the replica's primitives of the kicks, the GS's register state, the VU1 state
// skip_state leaves (each difference followed through the later starts on both states, whose kicks must not differ); 3 the
// GPU check: as 1, the vertex shader's outputs read back and compared with the CPU's; 4 dual: the batches and the program's
// kicks both made, the frame drawn with either and compared (gs_display.cpp dual_draw). A summary at exit (and every
// RAC3_MRP_TIE_EVERY checked draws in mode 2).
// Host code (`// orig: (none)`).
#ifndef RAC3_MRP_TIE_MRP_H
#define RAC3_MRP_TIE_MRP_H

namespace rac3::mrpt {

// Installs the ties' start hook (vu1::g_start_hook, chained after the one before it) and the batch drawer, for RAC3_MRP_TIE
// 1..4. The host, after the mobys' (moby_draw_mrp.h), with the GL context current.
void tie_mrp_install();
// The summary to stderr (the host, at exit).
void tie_mrp_report();

}  // namespace rac3::mrpt

#endif
