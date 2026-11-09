// The vsync waits the host does not show (M19, Fades: Fast, src/enhance/fades.h): while set, sceGsSyncV's stand-in
// (lib_gs_sync_v_hyp, libhw.cpp) passes its vsync without suspending the game's thread (ee_thread_vsync(kind, false): the
// per-vsync work done, the frame not shown). Kept out of libhw.h, the generators' input (tools/codegen/generate_all.py). Host code.
#ifndef RAC3_GAME_LIB_GS_VSYNC_H
#define RAC3_GAME_LIB_GS_VSYNC_H

namespace rac3 {

// Nested: each true matched by a false. On the game's thread.
void lib_gs_vsync_hidden(bool hidden);

}  // namespace rac3

#endif
