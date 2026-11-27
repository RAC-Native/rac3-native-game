// The behaviour trace (RAC3_BEHAV_TRACE=<file>, M26; docs/native.md): what the game does, frame by frame, in a form that
// does not depend on where its state lives - the player and the hero, the live mobys, the camera, the random number
// generator's state, the GUI's list, the sound driver's events - so that a run of a later build (state moved out of EE
// memory, packets drawn another way) can be compared with a golden run of this one where RAMHASH no longer can.
//
// rac1-native-game's recorder (native/1.0, src/host/behav_trace.{h,cpp} at 9fa51610: the R1BT v1 format, byte for byte) on
// RAC3's addresses; the file header's last word is the game (3). tools/behav_trace/verify_trace.py reads both games' traces.
// Recorded at the end of each host frame, where RAC3_RAMHASH hashes the RAM (the game's thread, after the frame's update).
#ifndef RAC3_HOST_BEHAV_TRACE_H
#define RAC3_HOST_BEHAV_TRACE_H

#include <cstdint>

namespace rac3 {

// RAC3_BEHAV_TRACE read; the file opened and its header written, the sound driver's hook set (nothing when unset)
void behav_trace_init();
// the file flushed and closed
void behav_trace_shutdown();
bool behav_trace_active();
// one frame's record (and the sound events since the last one); `frame` the host's frame count, as RAMHASH's lines
void behav_trace_frame(uint64_t frame);

}  // namespace rac3

#endif  // RAC3_HOST_BEHAV_TRACE_H
