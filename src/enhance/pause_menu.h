#pragma once
#include <enhance/advanced.h>
#include <enhance/graphics.h>
#include <enhance/graphics_page.h>
#include <enhance/language.h>
#include <enhance/page_text.h>
#include <host/host_pad.h>

namespace rac3::enhance {

// orig: (none) A projection of the existing settings. action == -1 is read-only.
inline PauseList pause_menu(Section section, int action, int direction) {
    PauseList list;
    auto add = [&](const GuiPage& page, int i, const char* help) {
        std::string name, value;
        page.row(i, name, value);
        if (name.empty()) return;
        if (action == static_cast<int>(list.rows.size())) page.step(i, direction);
        list.rows.push_back({page_text(name), page_text(value), page_text(help)});
    };
    switch (section) {
    case Section::Display:
    case Section::Graphics: {
        const auto& page = graphics_page();
        constexpr int split = 13; // kGraphics, first picture setting
        constexpr const char* hints[] = {"Restart to apply",         "Window or full screen",  "Full-screen monitor",
                                         "Size in windowed mode",    "Sync to the monitor",    "Maximum frames per second",
                                         "3D resolution only",       "Width of the game view", "Black bars or stretch",
                                         "Counter placement",        "Camera viewing angle",   "Detail of distant objects",
                                         "Texture resolution",       "Picture effects",        "Apply a group of settings",
                                         "Scene lighting quality",   "Darkness of shadows",    "Shadow range",
                                         "Moving shadows",           "Extra light sources",    "Shading in corners",
                                         "Depth of contact shadows", "Sunbeam quality",        "Airborne particles"};
        const bool display = section == Section::Display;
        list.picture = display ? 5 : 6;
        for (int i = display ? 0 : split; i < (display ? split : page.rows); ++i) {
            if (i > split && !graphics().enhanced) break;
            add(page, i, i < static_cast<int>(std::size(hints)) ? hints[i] : page.name);
        }
        break;
    }
    case Section::Sound:
        list.picture = 3;
        add(sound_page(), 0, "Audio mix");
        add(sound_page(), 1, "Output channels");
        break;
    case Section::Language: {
        list.picture = 7;
        const int text = pause_language(action == 0 ? (direction < 0 ? -1 : 1) : 0);
        constexpr const char* names[] = {"English", "French", "German", "Spanish", "Italian"};
        list.rows.push_back({page_text("Text"), page_text(names[text]), page_text("On return to title")});
        add(advanced_page(), 0, "Voice language");
        break;
    }
    case Section::Gameplay:
        list.picture = 8;
        add(advanced_page(), 1, "Inactive window");
        add(advanced_page(), 2, "Opening movies");
        add(advanced_page(), 3, "Transition speed");
        break;
    default: return host::pause_controls(section, action, direction);
    }
    return list;
}
} // namespace rac3::enhance
