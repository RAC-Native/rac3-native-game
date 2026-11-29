// The MRP's mobys (milestone M3): the moby skinning (level 1's 0x3f6ff0, one ring record a call; moby_mrp.h) replaced by
// its CPU reference (moby_mrp.h skin_packet / pack_output, native code) through the generator's hook point
// (src/game/dispatch.h dispatch_set_hook): for a record without a shadow mesh, the hand-written routine, its VU0 program and
// its scratchpad transfers are not run; what they leave is written as they leave it:
//   - each part's output (colours, positions) at its chain address (what the VIF unpacks for the moby draw), and in the
//     scratchpad's output buffer (0x3000 / 0x3400 in turn), the part's vertex data in its input buffer (0x2000 / 0x2800);
//   - the vertex cache entries (EE RAM, the second argument) and VU0's matrices (its data memory) the parts write;
//   - the record's copy at the scratchpad's 0x1c00, the routine's variables at 0x1fc0..0x1fdf and 0x1ff0;
//   - VU0's 0xfb..0xff (the light rows the EE stores first), and the last slot's w past an output block in its buffer.
// With these the check (below) finds the memory the routine leaves (VU0's data, the scratchpad, the cache, the chain) the
// same at every record; what differs is only the registers it leaves (the GPRs it hands back, VU0's vf / vi / ACC / Q /
// flags): dead (RAC3_MRP_SKIN_POISON=1 sets them all to garbage: EE RAM and the scratchpad at frame 2500 and the pictures
// stay the faithful run's, byte for byte).
// Records with a shadow mesh (+0x14 non-zero) and anything the reference does not decode run the routine.
//
// RAC3_MRP_MOBY (moby_mrp.h moby_mode): the replacement is on in modes 1, 3, 4, 5 (RAC3_MRP_MOBY_SKIN=0: off); 6 the check:
// at each record the routine runs on the state as it is, its results kept aside, the state put back, the replacement run,
// both results compared (VU0's registers and data memory, the scratchpad, the vertex cache, the parts' chain data, the
// registers the call hands back), then the routine's results kept; 7 the same with the replacement's kept (it is active: the
// later records still compared). A summary at exit.
// (M28d) Inside the skinning's loop 0x43e998 (src/perf/skin_batch.h) the records without a shadow mesh are skinned by the same
// reference on worker threads while the game's thread poses the next ones, their writes made at the loop's end in the records'
// order (VU0's rows, the chain, the output buffers; moby_skin_mrp.cpp "the records' skinning on worker threads"): memory, the
// scratchpad and VU0 as before but the vertex cache, which only the record writing an entry reads (the loop's cache is the
// poses' scratch too). RAC3_PERF_SKIN_THREAD=0: every record in place as before; =2: both, compared. RAC3_PERF_SKIN_THREADS=n
// workers (2). RAC3_SKIN_CENSUS=1 (testing): what a loop's records read that its earlier records wrote.
// Host code (`// orig: (none)`).
#ifndef RAC3_MRP_MOBY_SKIN_MRP_H
#define RAC3_MRP_MOBY_SKIN_MRP_H

namespace rac3::mrpm {

// Installs the hook at 0x3f6ff0 (the host, before the game starts).
void moby_skin_install();
// The summary to stderr (the host, at exit).
void moby_skin_report();

}  // namespace rac3::mrpm

#endif
