// The host's extras of libpad's stand-in (src/game/lib/libpad.h), kept out of that header (it names originals: an input of the
// generators). Host code (M21): what host_pad.cpp reads beside the pad's state.
#ifndef RAC3_GAME_LIB_LIBPAD_HOST_H
#define RAC3_GAME_LIB_LIBPAD_HOST_H

#include <cstdint>

namespace rac3 {

// How many times the game set the motors (scePadSetActDirect) so far: the host stills the pad when the game stops setting them
// (a load, a pause of the host's loop), as rac1's vibration does after 150 ms without a game frame
uint64_t pad_host_motor_sets();

}  // namespace rac3

#endif
