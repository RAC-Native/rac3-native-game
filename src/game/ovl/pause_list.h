#pragma once

#include <string>
#include <vector>

namespace rac3 {

// orig: (none) The host model of the grouped Options pages: the pause menu's
// (gui_pages.cpp) and the main menu's (front/fe_pages.cpp). Only the list
// widget and its cells live in EE memory.
enum class Section { Controls, Display, Graphics, Sound, Language, Gameplay, Controller, Style, Buttons, Mouse, Feedback };
constexpr int kSections = 6; // those the Options list itself shows
constexpr int kLinkCamera = -2; // PauseRow::link: the game's own Camera page
struct PauseRow {
    std::string name, value, help;
    bool adjustable = true;
    int link = -1; // the Section that Cross opens, kLinkCamera, or -1
};
struct PauseList {
    std::vector<PauseRow> rows;
    int tab = -1;
    std::vector<std::string> guide; // lines for the bars left free
};
using PauseModel = PauseList (*)(Section section, int action, int direction);
void gui_pause_set(PauseModel model);
PauseModel gui_pause_model();
// orig: (none) A help text of any length on one line: longer ones turn at word
// breaks, three seconds each, while the same setting is selected.
struct HintLine {
    std::string text;
    unsigned ticks = 0;
    std::string line(const std::string& help, size_t limit);
};
// The section's title, English.
const char* section_title(Section section);
// Its picture: the number in the two screens' bank (the nearest of the game's own: 2 subtitles, 3 music, 4 effects, 5 the wide
// view, 6 Progressive Scan, 9 the language). The pages of Controls have theirs.
int section_picture(Section section);

} // namespace rac3
