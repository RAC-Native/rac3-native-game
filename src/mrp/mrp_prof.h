// Testing (RAC3_MRP_PROF=1): where the VU1 path's time goes, per program and micro start: every start's time (the program's
// run, or the MRP's batch made in its place) and, inside it, the time its kicks spend in the GS replica; the DMA channels'
// time in the host's sink around them (the VIF's unpacks, the GIF's path 3); from the frame RAC3_MRP_PROF_FROM (default
// 2500), a summary per frame at exit. Installed as the outermost start hook (vu1::g_start_hook,
// the others chained inside it). Off (the switch unset), nothing is installed.
// Host code (`// orig: (none)`).
#ifndef RAC3_MRP_MRP_PROF_H
#define RAC3_MRP_MRP_PROF_H

#include <cstdint>

namespace rac3::mrp {

// Installs the hook (the host, after the other MRP hooks).
void prof_install();
// The host's frame counter (the host, at each frame's start).
void prof_frame(uint64_t frame);
// The DMA's data the host's sink takes (gs_display.cpp: channel 1 the VIF1 stream, its unpacks and the VU1 starts; 2 the GIF's
// path 3): its time, in the frames timed.
void prof_sink(int channel, uint64_t bytes, uint64_t ns);
// The replica's primitives of the frame about to be drawn counted by source: kicked by VU1, the EE's own packets, MRP batches
// (gs_display.cpp, before the frame's draw).
void prof_prims();
// The summary to stderr (the host, at exit).
void prof_report();

}  // namespace rac3::mrp

#endif
