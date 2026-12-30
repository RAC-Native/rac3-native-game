// The hand ports' check in place (docs/renderer-port.md, M2; rac1-native-game's oracle, run on the game's own frames
// instead of an interpreter's cases): at each call of a hook point with a hand port (src/game/render/render_frame_port.h)
// the generated original (the hook's `orig`) runs first on a journal of EE memory (runtime/kernel/ee_memory.h
// ee_journal_begin / ee_journal_commit: the bytes it changed, RAM and scratchpad), its results are kept, everything it
// changed is put back (the bytes, the register exchange, VU0, the hardware registers, the kernel's state, the SIF
// clients, the IOP's reads in flight, the memory card), then the port
// runs on the same state, and the two are compared: the changed bytes of RAM and the scratchpad (the frame packet's
// chain among them: the chain's range, the cursor, compared on its own too), VU0's registers and memories, the hardware
// registers, the result (v0, f0) and every register handed back. The port's results stay (the game goes on
// with them). Nested points run their ports (a call checked runs the original and the port on the same callees).
//
//   RAC3_GENERATED=all | <name>[,<name>..]   keep the original even when also listed for a check
//                                            (e.g. crate_update,moby_set_color_hi,sphere). Object names in
//                                            game/ovl/object_bridge.h. Only installed ports are checked.
//   RAC3_PORT_CHECK=all | <name>[,<name>..]   the points checked (render_frame, moby_pass, moby_pass_mode2, moby_draw_loop,
//                                              options_page_start; the collision queries: segment, sphere, capsule, mobys,
//                                              hero_mesh, compared by what they leave for the game, src/perf/collision.h)
//   RAC3_PORT_CHECK_FROM / _TO                 the frames (default 2900..4500)
//   RAC3_PORT_CHECK_DIFFS=n                    differing calls described (default 8)
// A summary per point at exit (calls checked, calls differing, bytes compared); a line per differing call.
// Testing code of the host (never in a player's run): the sink of DMA on the game's thread (RAC3_SINK_THREAD=0).
#ifndef RAC3_HOST_PORT_CHECK_H
#define RAC3_HOST_PORT_CHECK_H

#include <cstdint>

namespace rac3::host {

// Installs the check over the hand ports' hooks (after render_ports_install, before the observers' hooks). Whether on.
bool port_check_install();
// The host's frame counter (each frame's start).
void port_check_frame(uint64_t frame);
// The summary (stderr, at exit). Returns the number of differing calls.
uint64_t port_check_report();

}  // namespace rac3::host

#endif
