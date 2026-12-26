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
// RAC3_AUDIO_WAV=<file> each vsync's mix of the game's IOP written to a WAV file (48 kHz stereo s16, or (M20) the speakers' / the
// high-precision mix's form chosen at the start; headless runs too:
// a headless run opens no device); (testing) RAC3_AUDIO_DEVICE=null miniaudio's null device (nothing heard, the
// mirror and the queue run), RAC3_IOP_VERIFY=1 the mirror's output compared with the game's IOP's every vsync.
#pragma once

#include <cstdint>

namespace rac3::host {

// Opens the device (unless `headless` or RAC3_NO_AUDIO) and the WAV file (RAC3_AUDIO_WAV). Before the game's first
// command to the sound driver (the mirror records from it). (M20, rac1's Sound page) `channels`: 2, or 6 / 8 (5.1 / 7.1: the
// mirror renders each voice on the speakers, the device opened with that many channels, the WAVE order FL FR FC LFE, then SL SR /
// BL BR SL SR; a device that cannot take them in stereo); `hp`: the high-precision mix (the voices summed in float, a look-ahead
// limiter at its end, the device in f32). The WAV file keeps the form chosen at the start (6 / 8 channels; f32 with `hp`).
void audio_out_start(bool headless, int channels = 2, bool hp = false);
// (M20) The Sound page's Speakers / Mix changed: the device opened again in that form (a moment of silence); the host's thread,
// between game frames, every frame: it also opens the device again when it stopped (unplugged) and when one is there at last.
void audio_out_set(int channels, bool hp);
// The game's thread enters (true) / leaves (false) a game frame: a stall is a frame that lasts.
void audio_out_step(bool in_step);
// The host holds the game (the debug menu's pause): the mirror does not play alone meanwhile.
void audio_out_hold(bool held);
// Game Speed slows the game (fewer vsyncs a second than the device plays): the mirror plays alone between its vsyncs, so the music
// and the voices keep their pitch and tempo and each effect starts at the game's moment (rac1's and rac2's way).
void audio_out_set_slowed(bool on);
// Closes the device and finishes the WAV file (its header's sizes).
void audio_out_stop();

}  // namespace rac3::host
