#pragma once
// orig: (none) The mouse in the full-screen menus (docs/menu-mouse.md; the engine's rac::ui, its docs/menu-pointer.md).
// Enhancement: not a port, the PS2 had no mouse.
//
// The full-screen menus are drawn by src/host/menu_screen.h: as it places each row, tab, slot, dialog answer and prompt it
// gives its box here (publish, on the drawing's thread). Once a host frame, before the game's (the host's thread), the
// pointer is read against the boxes last drawn and answered with the pad: Up / Down (L1 / R1 for the tabs) until the row
// pointed at is the chosen one, then Cross; a prompt or an answer is its own button; the right button is Triangle (Back).
// The game's own menu code runs as it always did: a row it skips is skipped, its sounds play.
//
// The classic layout (hd_menus off) draws the game's own menus: nothing is published, the mouse is the game's as before.
#include <rac/ui/menu.h>

#include <cstdint>
#include <vector>

struct GLFWwindow;

namespace rac3::host::menu_mouse {

// A list's items: Item::index = group << 8 | its index there. Group 0: the rows (or the save slots), Up / Down; group 1: the
// tabs, L1 / R1. A kChoice item's `action`: what a click does once it is the chosen one: 0 Cross, kNoConfirm nothing (a value
// changed with Left / Right), else those buttons (an arrow beside a value: Left or Right on its row).
// A kButton's `action`: the pad's buttons it presses (libpad's bits, 1 = pressed).
constexpr int kGroupShift = 8;
constexpr uint32_t kNoConfirm = 0x80000000u;

struct Screen {
    float canvas_w = 0.0f, canvas_h = 0.0f;  // the menu's logical units (menu_screen.h: width x 540)
    int chosen[2] = {-1, -1};                 // the chosen row, the chosen tab
    std::vector<rac::ui::Item> items;
    uint16_t affirmative = 0; // original action, only for binary questions
};

// --- the drawing's thread: a menu drawn this frame
void publish(Screen s);

// --- the host's thread, once a host frame
// The window's pointer (null: none, a test's script only). `on`: Mouse in Menus (the Controls page, menu_mouse in controls.txt):
// off, the mouse stays the game's and the menus the pad's and the keyboard's, their Yes / No too. `cursor_free`: the debug menu has the mouse. Returns whether a menu
// the pointer works in is open (the capture is then let go).
bool poll(GLFWwindow* win, bool on, bool cursor_free, uint64_t frame);
void wheel(double dy);  // the window's wheel while a menu is open (positive away from the player)
// The pad's buttons from the devices this frame (1 = pressed): the pointer's presses added
uint16_t pad(uint16_t buttons);
bool open();      // (the pointer's menu: never with `on` false)
bool question();  // a Yes / No is asked, the pointer on or off
bool yes_selected(uint32_t page);
bool used();  // clicked in the menu open now or the last one (the capture taken back when it closes)

}  // namespace rac3::host::menu_mouse
