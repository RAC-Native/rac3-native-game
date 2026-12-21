#pragma once

#include <game/ovl/pause_list.h>

#include <memory>

namespace rac3 {
struct MenuFont;

enum class MenuPage { Options, Hub, Slots, Camera, AudioVideo, Game };

// A single frame's active menu. The game thread snapshots the font metrics
// and strings with the input state. Drawing never follows a pointer into EE RAM.
struct MenuPart {
    enum Kind { Panel, Ring, Cell, Label, Paragraph, Row, Heading, Banner };
    Kind kind;
    float x, y, w, h; // centres and extents in the 512 x 416 GUI
    std::string text;
    bool selected = false;
};
struct MenuFrame {
    PauseList list;
    std::vector<MenuPart> parts;
    Section section = Section::Controls;
    int selected = 0, first = 0, language = 0;
    bool front = false, root = false, confirming = false;
    bool independent = false;
    MenuPage page = MenuPage::Options;
    std::string title, path;
    std::vector<std::string> prompts;
    int hud = 0;
    const MenuFont* font = nullptr;
};

void menu_publish(PauseList list, Section section, int selected, int first, bool front, bool root, bool confirming);
std::unique_ptr<MenuFrame> menu_take(bool hd);
std::string menu_glyphs(const std::string& utf8);

}  // namespace rac3
