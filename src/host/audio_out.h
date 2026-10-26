// The host's audio output (the SPU2's): the IOP's sound (runtime/iop/snd989_iop.h) played on the system's default
// device with miniaudio, 48 kHz stereo, and / or written to a WAV file.
//
// The sound is made on the game's time, not the device's: the game's IOP advances 1/60 s (800 sample frames) at each
// vsync of the game (iop_vsync, on the game's thread), so what the game reads back from it (a sound still playing, a
// stream's time left) depends on the game's frames only. What is heard is the IOP's mirror (decision 13), replayed on a
// thread of its own ("the IOP thread") into a queue the device pulls; when the game's thread stalls (a load) and the
// queue runs low, the mirror plays alone, as the PS2's IOP did.
//
// Environment: RAC3_NO_AUDIO=1 no device; RAC3_IOP_MIRROR=0 the game's IOP's own output queued (no mirror);
// RAC3_AUDIO_WAV=<file> each vsync's mix of the game's IOP written to a WAV file (48 kHz stereo s16; headless runs too:
// a headless run opens no device); (testing) RAC3_AUDIO_DEVICE=null miniaudio's null device (nothing heard, the
// mirror and the queue run), RAC3_IOP_VERIFY=1 the mirror's output compared with the game's IOP's every vsync.
#pragma once

#include <cstdint>

namespace rac3::host {

// Opens the device (unless `headless` or RAC3_NO_AUDIO) and the WAV file (RAC3_AUDIO_WAV). Before the game's first
// command to the sound driver (the mirror records from it).
void audio_out_start(bool headless);
// The game's thread enters (true) / leaves (false) a game frame: a stall is a frame that lasts.
void audio_out_step(bool in_step);
// The host holds the game (the debug menu's pause): the mirror does not play alone meanwhile.
void audio_out_hold(bool held);
// Closes the device and finishes the WAV file (its header's sizes).
void audio_out_stop();

}  // namespace rac3::host
