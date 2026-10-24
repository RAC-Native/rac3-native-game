// The host's controller: the window's keyboard and the first mapped gamepad (GLFW) through the bindings of
// host_input.h (~/.config/rac3-native/controls.txt) made into port 0's DualShock 2, the pad libpad's stand-in gives the
// game (src/game/lib/libpad.h). Host code, carried over from rac1-native-game's orig_main.cpp.
#ifndef RAC3_HOST_HOST_PAD_H
#define RAC3_HOST_HOST_PAD_H

#include <cstdint>

struct GLFWwindow;

namespace rac3::host {

// The controller database and the bindings (a headless run uses neither: its pad is idle, or RAC3_PAD_SCRIPT's)
void host_pad_init(GLFWwindow* win, bool headless);
// Once a host frame, before the game's frame: the devices read into the game's pad. `idle`: the game gets an idle pad
// (the debug menu has the input)
void host_pad_frame(GLFWwindow* win, uint64_t frame, bool idle);

}  // namespace rac3::host

#endif
