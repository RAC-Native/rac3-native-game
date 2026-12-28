// The host's controller: the window's keyboard, mouse and the first mapped gamepad (GLFW) through the bindings of
// host_input.h (~/.config/rac3-native/controls.txt) made into port 0's DualShock 2, the pad libpad's stand-in gives the
// game (src/game/lib/libpad.h); (M21) the mouse captured for its stick bindings, the wheel's notches, the PC's weapon actions
// (src/enhance/controls.h), the game's motors given to the gamepad's rumble (rumble.h). Host code, carried over from
// rac1-native-game's orig_main.cpp. docs/input.md.
#ifndef RAC3_HOST_HOST_PAD_H
#define RAC3_HOST_HOST_PAD_H

#include <game/ovl/gui_pages.h>
#include <game/ovl/pause_list.h>

#include <cstdint>

struct GLFWwindow;

namespace rac3::host {

// The controller database and the bindings (a headless run uses neither: its pad is idle, or RAC3_PAD_SCRIPT's; testing:
// RAC3_HOST_INPUT scripts the devices through the bindings, host_pad.cpp)
void host_pad_init(GLFWwindow* win, bool headless);
// The controller database alone, for a window before the game's (main.cpp: the question after a crash)
void host_pad_mappings();
// The gamepad's motors stilled and its device let go (the game's end)
void host_pad_shutdown();
// Once a host frame, before the game's frame: the devices read into the game's pad. `idle`: the game gets an idle pad
// (the debug menu has the input)
void host_pad_frame(GLFWwindow* win, uint64_t frame, bool idle);
// (online, src/net/online.h) the PC's next / previous item and the look host_pad_frame gave the game last
void host_pad_local(bool& next, bool& prev, float& look_x, float& look_y);

// The in-game Controls page (Pause > Options > Controls, src/game/ovl/gui_pages.h; M7, docs/settings.md): the bindings of
// controls.txt shown and rebound one device at a time (rac1-native-game's remapping, host_input.h's Remapper: Cross on a row waits
// for the new input, the game's pad held idle meanwhile), the look's inversion, the device's defaults. Its rows are read and
// stepped on the game's thread; the host's frame (host_pad_frame) feeds the rebinding and writes controls.txt when it changed
// (with a window; a headless run has no devices: its rows show the defaults and rebinding is not offered).
const GuiPage& controls_page();
PauseList pause_controls(Section section, int action, int direction);

}  // namespace rac3::host

#endif
