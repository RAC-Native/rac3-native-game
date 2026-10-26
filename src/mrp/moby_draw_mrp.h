// The MRP's mobys drawn by the GPU (milestone M3): the moby program's plain draw starts (micro 0x00e, the moby's data at
// XTOP; 0x00c, the same at the fixed base 0x164) drawn inside the GS replica's primitive order as MRP batches (mrp_batch.h,
// gs_emu.h HostBatch), without running the program and without the replica reading its kicks.
//
// The program (micro 0x25c.., software pipelined; disassembly: the M3 notes in docs/status.md) at buffer base B reads:
//   - per slot s (1..97): the position B + s - 1 (V3-16: s32 x, y, z), the colour B + 0x60 + s (V4-8: r, g, b, a), the UV
//     B + 0xc1 + s (x, y, z: ITOF12'd); the index list from B + 0x12f (signed bytes as words: s, or s - 128 for a vertex sent
//     with ADC, 0 a texture switch: the next texture prim's A+D, then the slot the "secret" index names, 0 the end), its
//     header B + 0x12d / 0x12e (the texture prims' offset, the first secret index, the first four indices);
//   - the constants: B + 0x123 the A+D GIF tag (x: the fog's floor), B + 0x124 the vertices' GIF tag (x: the projection's
//     numerator), B + 0x128 the screen offset (w: the fog's offset), B + 0x129..0x12b the rows R0 R1 R2, B + 0x12c T (w the fog);
// and kicks, through two output buffers (vf27), GIF packets of strips: per vertex STQ = ITOF12(uv) Q, RGBAQ the colour qword
// as it is, XYZF2 = FTOI4(P Q + offset) with P = T + R0 x + R1 y + R2 z (x y z or z y x: the pipeline's order) and
// Q = numerator / P.w (the pipeline's DIV: another slot's, or the Q the program found), F = FTOI4(min(max(T.w + offset.w,
// floor), 255)) (+ 3072 with ADC).
//
// What the kicks are made of depends on the index list, the header, the texture prims, the UVs and the tags only (the program
// branches on nothing else): a template per such content (interned: the words the program read, compared), traced once on the
// game's own VU1 state with tagged inputs (the ported program run on a copy: which slot's position, Q, colour, UV each kicked
// vertex took, the order of its sums), its GS stream read as the replica reads it (the plan: the strips' triangles in runs of
// one drawing state, ADC vertices closing none). Per draw start the record: the slots' positions and colours, the rows, the
// offset, the numerator, the two fog values, the Q found; drawn by a vertex shader that works each kicked vertex out as the
// program does (mrp_batch.h kVuGlsl). The GS's registers then as the kicks leave them (the stream read for its writes alone,
// the last vertices worked out on the CPU), the VU1 state as the program leaves it in what later starts read (skip_state).
// The clipping starts (0x00a / 0x008: data dependent) are left to the program.
//
// RAC3_MRP_MOBY (moby_mrp.h moby_mode): 0 off; 1 on (the default); 2 the skinning's check (moby_mrp.h; the draws as the program makes them);
// 3 the draw check: the program runs and draws as always, and at every plain draw start the batch is made too and checked:
// the CPU's kicks against the program's, qword by qword (as the GS reads them), the batch's triangles against the replica's
// primitives of the kicks, the GS's register state, the VU1 state skip_state leaves (each difference followed through the
// later starts on both states, whose kicks must not differ); 4 the GPU check: as 1, the vertex shader's outputs read back and
// compared with the CPU's; 5 dual: the batches and the program's kicks both made, the frame drawn with either and compared
// (gs_display.cpp dual_draw). A summary at exit.
// Host code (`// orig: (none)`).
#ifndef RAC3_MRP_MOBY_DRAW_MRP_H
#define RAC3_MRP_MOBY_DRAW_MRP_H

namespace rac3::mrpm {

// Installs the moby draw starts' hook (vu1::g_start_hook, chained after the one before it) and the batch drawer, for
// RAC3_MRP_MOBY 1, 3, 4, 5. The host, after the shrubs' (shrub_mrp.h), with the GL context current.
void moby_draw_install();
// The summary to stderr (the host, at exit).
void moby_draw_report();

}  // namespace rac3::mrpm

#endif
