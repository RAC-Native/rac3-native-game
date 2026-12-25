#pragma once

#include <string>
#include <vector>

namespace rac3 {

// orig: (none) The host model of the grouped Options pages: the pause menu's
// (gui_pages.cpp) and the main menu's (front/fe_pages.cpp). Only the list
// widget and its cells live in EE memory.
enum class Section { Controls, Display, Graphics, Sound, Gameplay, Controller, Style, Camera, Buttons, Mouse, Feedback, Mods };
constexpr int kSections = static_cast<int>(Section::Controller); // those the Options list itself shows
// A page of Controls (Mods is the main menu's own, shown when there are mods).
constexpr bool controls_page(Section s) { return s >= Section::Controller && s <= Section::Feedback; }
enum class RowType { Choice, Toggle, Slider, Action, Reset, Controller, Tab };
struct PauseRow {
    std::string name, value, help;
    RowType type = RowType::Choice;
    int link = -1; // the Section that Cross opens, or -1

    float fraction = -1.0f; // slider fill, normalized by the settings provider

    bool horizontal() const {
        return link == -1 && type != RowType::Action && type != RowType::Reset && type != RowType::Tab;
    }
    bool cross() const {
        return link != -1 || type == RowType::Action || type == RowType::Reset || type == RowType::Toggle || type == RowType::Controller;
    }
    // A diagonal or simultaneous press must never activate a link or reset.
    bool accepts(int direction) const { return direction ? horizontal() : cross(); }
    std::string label(bool active) const {
        if (link != -1) return value.empty() ? ">" : value + "  >";
        if (type == RowType::Reset) return "\x10";
        if (type == RowType::Toggle) return "[ " + value + " ]";
        if (horizontal() && active) return "< " + value + " >";
        return value;
    }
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
std::string row_prompt(const PauseRow& row);
std::string menu_title(Section section);

} // namespace rac3
