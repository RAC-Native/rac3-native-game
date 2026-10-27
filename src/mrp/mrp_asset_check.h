// (testing) RAC3_MRP_ASSET_CHECK=1 (or =<dir>, default assets/generated/mrp): the world asset the setup exports
// (src/formats/world_mrp.h, `rac3-worldexport`) against what the running game feeds its VU1 programs, byte for byte:
//   - shrubs: at each shrub A set-up start (0x011 / 0x015) whose packet the batch MRP traces (shrub_mrp.cpp: one per packet
//     content), the packet's VU1 image as the chain left it (the qwords the exported packet's VIF list writes) against the
//     exported packet's image, and the run-time trace's kick program (its ops and kicked vertices) against the exported one.
//     The texture prims' A+D data, which the level load and the frame rewrite (TEX0 / CLAMP / MIPTBP: the GS addresses), are
//     compared by their register only, their data counted apart;
//   - shrub B's set-up starts too (its packets traced on shrub A, as the world check does);
//   - tfrags: at every tfrag A draw start and tfrag B's 0x002 (tfrag_mrp.cpp), the image as the start finds it (from the buffer base: the qwords
//     the exported entry's lists write, for the start's LOD) against the exported image; the view (qwords 5..8, the chain's)
//     and the texture prims' A+D data counted apart, as above.
// The level's asset is read when the game's level changes (the LEVEL header's level, 0x1685e8). A summary at exit (the
// shrubs' and the tfrags' reports): the packets and images found, those that differ (the first few printed), those the
// export lacks. Host code (`// orig: (none)`).
#ifndef RAC3_MRP_MRP_ASSET_CHECK_H
#define RAC3_MRP_MRP_ASSET_CHECK_H

#include <mrp/world_mrp.h>

#include <cstdint>

namespace rac3::mrpa {

bool asset_check_on();
// A shrub A set-up start: `vu_mem` the VU1 memory before it runs, the packet at `base` (world_mrp.h shrub_packet_at) and
// its run-time trace (`traced`: shrub_trace on the game's state). Once per traced packet.
void check_shrub(const uint8_t* vu_mem, uint32_t base, uint32_t start, const mrpw::ShrubPacket& traced);
// A shrub B (the clipping program's) set-up start, on its VU1 state before it runs: the packet traced on shrub A (`step_a`;
// shrub B draws the plan shrub A's trace makes, as mrp_world_check.cpp checks it), once per packet content and start, and
// checked as check_shrub.
void check_shrub_b(const VUState& st, uint32_t start, VuNativeStep step_a);
// A tfrag A draw start (`start`, a LOD's: world_mrp.h tfrag_lod_of) with the image at buffer base `base`; `tfrag_b`: a tfrag B
// start (0x002, the near image).
void check_tfrag(const uint8_t* vu_mem, uint32_t base, uint32_t start, bool tfrag_b = false);
void asset_check_report();

}  // namespace rac3::mrpa

#endif
