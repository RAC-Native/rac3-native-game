#pragma once

#include <game/ovl/pause_list.h>

#include <memory>

namespace rac3 {
struct MenuFont;

// A single frame's Options screen. The game thread snapshots the font metrics
// and strings with the input state. Drawing never follows a pointer into EE RAM.
struct MenuFrame {
    PauseList list;
    Section section;
    int selected, first, language;
    bool front, root, confirming;
    const MenuFont* font = nullptr;
};

void menu_publish(PauseList list, Section section, int selected, int first, bool front, bool root, bool confirming);
std::unique_ptr<MenuFrame> menu_take();
std::string menu_glyphs(const std::string& utf8);

}  // namespace rac3
