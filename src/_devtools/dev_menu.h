#pragma once
// _devtools/dev_menu.h — openly-invented debug menu for rac3-native (decision 3; not a port), rac1-native-game's carried
// over to RAC3's addresses (docs/reversing/xmatch.md, each one checked in a run: src/_devtools/README.md).
// Only with --debug-tools or RAC3_DEBUG_TOOLS=1. R3 on the pad or F1 opens it: the game's speed / pause / single step, its
// language and a state snapshot; the player (health, bolts, cheats, moving him by hand, teleport, saved positions); the
// items (give, equip, ammo, through the game's own give_item); the mobys (list, inspect, freeze, retire through the game's
// own retire); the camera; the levels (the game's own level exit); rendering (the MRP's drawers, the GS replica's
// primitives); audio; the engine (unported calls, an EE memory viewer); the profiler (src/profiler).
// rac1's Lights, Sun, Textures, Unlocks and its hoverboard and free camera have no RAC3 counterpart yet: README.md says
// where each comes back.

struct GLFWwindow;

namespace rac3::devtools {

struct DevSettings {
    bool open = false;
    bool block_game_input = true;  // the pad goes to the menu while it is open
    bool pause_when_open = false;
    bool paused = false;
    bool step_once = false;
    float speed = 1.0f;  // game frames per 1/60 s
    bool god_mode = false;
    bool infinite_ammo = false;
    bool infinite_bolts = false;
    bool show_stats = false;
};

DevSettings& dev_settings();

// with_menu: the debug tools (--debug-tools / RAC3_DEBUG_TOOLS=1): the menu (ImGui) and its hotkeys; without, poll / draw
// do nothing and dev_menu_owns_input is false.
void dev_menu_init(GLFWwindow* window, bool with_menu);
void dev_menu_shutdown();
// Polls R3 / F1 (edge): opens or closes the menu; F2 / L3 toggles moving Ratchet by hand and moves him. Call once per host
// frame before the game frames (the game's thread idle).
void dev_menu_poll(GLFWwindow* window);
// Whether the game should get no pad input this frame (the menu has it, or Ratchet is moved by hand).
bool dev_menu_owns_input();
// How many game frames to run this host frame (pause, single step, speed): 0, 1 or more.
int dev_menu_game_frames();
// After each game frame, on the game's thread (also once a host frame while paused): the cheats that hold every frame, and
// what the menu asked of the game's own code (an item given, a moby retired, the level left, a snapshot), done between frames.
void dev_menu_game_frame();
// Draws the menu (and the stats / profiler overlays) over the frame. update_ms: the game's update time.
void dev_menu_draw(double update_ms, double frame_ms);

}  // namespace rac3::devtools
