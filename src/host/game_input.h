// What RAC3 says of its controls to the engine's host controls (rac/input/host_input.h: the bindings, controls.txt, the remapping page;
// engine docs/a5.md "The host's controls"): its defaults and the two actions that are no PS2 control. Host code.
#ifndef RAC3_HOST_GAME_INPUT_H
#define RAC3_HOST_GAME_INPUT_H

#include <rac/input/host_input.h>

namespace rac3::host {

// (host) RAC3's words on the engine's defaults: the mouse's right button swings the wrench (no Modern aim on L2), one key for R1, the
// mouse left alone until Mouse Look is turned on, and then as a stick
inline void game_input_defaults(rac::host_input::Bindings& b) {
    namespace hi = rac::host_input;
    const auto set = [&](hi::PadControl c, std::initializer_list<hi::HostInput> in) { b.map[static_cast<size_t>(c)] = in; };
    using K = hi::InputKind;
    set(hi::PadControl::kL2, {{K::kPadAxis, hi::AXIS_LEFT_TRIGGER, 1}, {K::kKey, hi::KEY_Z, 1}});
    set(hi::PadControl::kR1, {{K::kPadButton, hi::PAD_RIGHT_BUMPER, 1}, {K::kKey, hi::KEY_LEFT_SHIFT, 1}});
    set(hi::PadControl::kSquare, {{K::kPadButton, hi::PAD_X, 1}, {K::kMouseButton, hi::MOUSE_RIGHT, 1}, {K::kKey, hi::KEY_F, 1}});
    b.mouse_look = false;
    b.mouse_mode = hi::MouseMode::kStick;
}

// (host) RAC3's defaults, the engine told of the game first (set_game: before anything else of the module)
inline rac::host_input::Bindings game_input_start() {
    namespace hi = rac::host_input;
    hi::Game g;
    g.actions[static_cast<size_t>(hi::PadControl::kNextItem)] = "The quick select's next item (its ring's while it is open)";
    g.actions[static_cast<size_t>(hi::PadControl::kPrevItem)] = "The quick select's previous item";
    g.defaults = game_input_defaults;
    g.vibration = true;
    hi::set_game(g);
    return hi::default_bindings();
}

}  // namespace rac3::host

#endif
