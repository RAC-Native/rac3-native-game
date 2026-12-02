// The pipelined frame (host code, `// orig: (none)`): the game's frames run on a thread of their own (the game's thread: its
// coroutine, runtime/ee/ee_thread.h, lives there), so that the host's thread - the window, the input, the GL - draws frame N
// while the game's thread updates frame N + 1. The frame time is then the longer of the two instead of their sum; the
// picture shows one frame later than the update that made it (one frame of input latency, as rac1-native-game's pipelining).
//
// The two threads meet once a frame (game_thread_run / game_thread_wait): the update of a frame starts after the host
// read the input for it and ends with the frame handed to the drawing (gs_display_take). Nothing else of the game's state
// is shared while the update runs, but for the GL work the update asks for (the store hook's render targets read back,
// gs_display.cpp): gl_call runs it on the host's thread, after the frame before was drawn, as the frames in a row do.
#pragma once

#include <cstdint>
#include <functional>

namespace rac3::host {

// The game's thread started (the calling thread is the GL's from now on); its FPU modes the EE's (ps2_fpu.h).
void game_thread_start();
// The game's thread there (the pipelined frame on).
bool game_thread_on();
// `job` run on the game's thread (which must be idle: the last job waited for).
void game_thread_run(std::function<void()> job);
// The job waited for; meanwhile the game's thread's GL requests (gl_call) served. An exception the job threw is rethrown here.
void game_thread_wait();
// The game's thread stopped (idle).
void game_thread_stop();
// `fn` run on the GL's thread: at once there (or without the game's thread), else asked of it and waited for (served by its
// next game_thread_wait).
void gl_call(const std::function<void()>& fn);
// (M42, RAC3_PERF_READ_EARLY) gl_call for a read of the GS's Z buffer at page `zbp` (gs_display.cpp store_z_hook): served by the next
// game_thread_wait as gl_call's (`fn(0)`), or earlier by the host's drawing of the frame (zread_serve_early, gs_draw.cpp: once nothing
// later in that frame can change what it reads): `fn(1)` there; `fn(2)` there in the check (=2): read, kept, the game not let go - the
// read made again at game_thread_wait (`fn(0)`), the two compared by `fn`'s owner
void gl_call_z(uint32_t zbp, const std::function<void(int)>& fn);
// (M42) the Z read waiting: its serial (0: none, or served), its page; served now (`hold`: the check's read, the request left waiting)
uint64_t zread_live();
uint32_t zread_block();
void zread_serve_early(uint64_t serial, bool hold);
// (M42) the Z reads so far: asked, served early, held by the check; the time from the ask to its serve (ms, summed), the serves' own
struct ZReadStats {
    uint64_t asked = 0, early = 0, held = 0;
    double wait_ms = 0, serve_ms = 0, early_wait_ms = 0;
    uint64_t other = 0;  // (gl_call's other requests: the store hook's colour reads; their ask to serve, their serves)
    double other_wait_ms = 0, other_serve_ms = 0;
};
ZReadStats zread_stats(int kind);  // (0 the Z reads, 1 the targets' sizes)
// (M42) gl_call_z's page for the store hook's read of the targets' sizes (gs_display.cpp): served early once no primitive left may make
// or remake a target
inline constexpr uint32_t kZReadSizes = 0xffffffffu;

}  // namespace rac3::host
