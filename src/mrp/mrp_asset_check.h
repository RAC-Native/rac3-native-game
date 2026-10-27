// (testing) RAC3_MRP_ASSET_CHECK=1 (or =<dir>, default assets/generated/mrp): the world asset the setup exports
// (src/formats/world_mrp.h, `rac3-worldexport`) against what the running game feeds its VU1 programs, byte for byte:
//   - shrubs: at each shrub A set-up start (0x011 / 0x015) whose packet the batch MRP traces (shrub_mrp.cpp: one per packet
//     content), the packet's VU1 image as the chain left it (the qwords the exported packet's VIF list writes) against the
//     exported packet's image, and the run-time trace's kick program (its ops and kicked vertices) against the exported one.
//     The texture prims' A+D data, which the level load and the frame rewrite (TEX0 / CLAMP / MIPTBP: the GS addresses), are
//     compared by their register only, their data counted apart;
//   - shrub B's set-up starts too (its packets traced on shrub A, as the world check does);
//   - ties: at each tie A draw start (0x000 / 0x002) whose template the batch MRP traces (tie_mrp.cpp: one per content), the
//     run-time trace (the list, skeleton, culling table, kicks) against the exported draw's (check_tie);
//   - mobys: at each moby draw start whose template the batch MRP traces (moby_draw_mrp.cpp), the run-time trace against the
//     exported packet's (check_moby); at each skinning part the replacement decodes, the part's records against the exported
//     packet's of the same vertex data (check_moby_skin);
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

namespace rac3::mrpt {
struct TieTrace;  // (tie_trace.h)
}
namespace rac3::mrpm {
struct MobyTrace;    // (moby_trace.h)
struct SkinPacket;   // (moby_mrp.h)
}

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
// A tie A draw start's template traced at run time (tie_mrp.cpp, once per new content: `t`, its trace on the game's state;
// `setup` the set-up start before it, `buf` the output buffer): against the exported draws of the level's tie classes, field
// by field (the list as the set-up start converted it, the skeleton, the culling table, the kick program); the list qwords' x y z
// and the A+D data the game writes anew each frame (scrolled UVs, morph targets, TEX0 / MIPTBP1) counted apart. `vu_mem` (a
// template made of another whose words alone differ, tie_mrp.cpp words_change): the list, the skeleton and the culling table as
// VU1 memory has them now, the rest the trace's.
void check_tie(uint32_t start, uint32_t setup, uint32_t buf, const mrpt::TieTrace& t, const uint8_t* vu_mem = nullptr);
// A moby draw start's template traced at run time (moby_draw_mrp.cpp, once per new content: `t`, its trace on the game's state at
// buffer base `b`): against the exported packets of the level's moby classes and the hero's armors (moby/level<N>, moby/armor),
// the words the program read (the texture prims' A+D data counted apart, by register) and the kick program.
void check_moby(uint32_t start, uint32_t b, const mrpm::MobyTrace& t);
// A skinning record's part decoded at run time (moby_skin_mrp.cpp; `vd` its vertex data in EE RAM, `qwc` quadwords, `pk` the
// decode): the exported packet of the same vertex data, its skinning's records compared. Once per distinct vertex data.
void check_moby_skin(const uint8_t* vd, uint32_t qwc, const mrpm::SkinPacket& pk);
void asset_check_report();

}  // namespace rac3::mrpa

#endif
