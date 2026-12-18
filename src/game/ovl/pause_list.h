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
enum class RowType { Choice, Toggle, Slider, Action, Reset, Controller, Tab };
struct PauseRow {
    std::string name, value, help;
    RowType type = RowType::Choice;
    int link = -1; // the Section that Cross opens, kLinkCamera, or -1

    float fraction = -1.0f; // slider fill, normalized by the settings provider

    bool horizontal() const {
        return link == -1 && type != RowType::Action && type != RowType::Reset && type != RowType::Tab;
    }
    bool cross() const {
        return link != -1 || type == RowType::Action || type == RowType::Reset || type == RowType::Toggle || type == RowType::Controller;
    }
    // A diagonal or simultaneous press must never activate a link or reset.
    bool accepts(int direction) const { return direction ? horizontal() : cross(); }
};
struct PauseList {
    std::vector<PauseRow> rows;
    int tab = -1;
    std::vector<std::string> guide; // lines for the bars left free
};
using PauseModel = PauseList (*)(Section section, int action, int direction);
void gui_pause_set(PauseModel model);
PauseModel gui_pause_model();
// The section's title, English.
const char* section_title(Section section);
std::string menu_title(Section section);

} // namespace rac3
