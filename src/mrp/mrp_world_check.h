// Testing (RAC3_WORLD_MRP_CHECK=1): the in-game kick check of the world's CPU reference (world_mrp.h), as
// rac1-native-game's RAC1_WORLD_MRP_CHECK (src/mrp/mrp_world_check.h). At every start of tfrag A / B and shrub
// A / B (known by the hash of their instructions) the CPU reference runs on a copy of the VU1 state and the ported
// program runs as always, its XGKICK packets captured on their way to the GS; the two are compared (the A programs
// qword by qword, the clipping programs B by the triangles their clip test leaves alone). The faithful picture is not
// changed: the program's own kicks go on to the GS. A summary goes to stderr every RAC3_WORLD_MRP_CHECK_EVERY draw
// starts (default 5000) and at exit; the first 20 differences as they are found. Off (the switch unset), nothing is installed.
#ifndef RAC3_MRP_MRP_WORLD_CHECK_H
#define RAC3_MRP_MRP_WORLD_CHECK_H

namespace rac3::mrpw {

// Installs the check as the VU1 backend's start hook (vu1::g_start_hook) when RAC3_WORLD_MRP_CHECK is set (the host,
// after vu1_programs_register).
void world_check_install();
// The check's summary to stderr (the host, at exit; nothing when the check is off).
void world_check_report();

}  // namespace rac3::mrpw

#endif
