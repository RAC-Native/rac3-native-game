#pragma once
// _devtools/dev_menu.h — openly-invented debug menu for rac3-native (decision 3; not a port), after rac1-native-game's.
// Only with --debug-tools or RAC3_DEBUG_TOOLS=1. R3 on the pad or F1 opens it. Its tabs grow with the port: today the
// game's speed / pause / single step, and the engine (the unported calls reached, an EE memory viewer). rac1's Player,
// Items, Mobys, Camera, Rendering, Levels, Audio, Lights and Sun tabs come back as the RE finds RAC3's addresses.

struct GLFWwindow;

namespace rac3::devtools {

struct DevSettings {
    bool open = false;
    bool block_game_input = true;  // the pad goes to the menu while it is open
    bool pause_when_open = false;
    bool paused = false;
    bool step_once = false;
    float speed = 1.0f;  // game frames per 1/60 s
    bool show_stats = false;
};

DevSettings& dev_settings();

// with_menu: the debug tools (--debug-tools / RAC3_DEBUG_TOOLS=1): the menu (ImGui) and its hotkeys; without, poll / draw
// do nothing and dev_menu_owns_input is false.
void dev_menu_init(GLFWwindow* window, bool with_menu);
void dev_menu_shutdown();
// Polls R3 / F1 (edge): opens or closes the menu. Call once per host frame before the game frames.
void dev_menu_poll(GLFWwindow* window);
// Whether the game should get no pad input this frame (the menu has it).
bool dev_menu_owns_input();
// How many game frames to run this host frame (pause, single step, speed): 0, 1 or more.
int dev_menu_game_frames();
// Draws the menu (and the stats overlay) over the frame. update_ms: the game's update time.
void dev_menu_draw(double update_ms, double frame_ms);

}  // namespace rac3::devtools
