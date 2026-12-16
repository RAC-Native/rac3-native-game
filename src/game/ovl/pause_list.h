#pragma once

#include <string>
#include <vector>

namespace rac3 {

// orig: (none) The pause screen's host model. Only the list widget and its
// cells live in EE memory. The front end still uses its own four GuiPages.
enum class Section { Controls, Display, Graphics, Sound, Language, Gameplay, Controller, Style, Buttons, Mouse, Feedback };
struct PauseRow {
    std::string name, value, help;
    bool adjustable = true;
};
struct PauseList {
    std::vector<PauseRow> rows;
    int picture = 1;
    int tab = -1;
};
using PauseModel = PauseList (*)(Section section, int action, int direction);
void gui_pause_set(PauseModel model);

} // namespace rac3
