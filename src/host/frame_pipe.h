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

}  // namespace rac3::host
