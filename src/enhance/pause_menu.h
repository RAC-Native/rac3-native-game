#pragma once
#include <enhance/advanced.h>
#include <enhance/graphics.h>
#include <enhance/graphics_page.h>
#include <enhance/language.h>
#include <enhance/page_text.h>
#include <game/level_map.h>
#include <host/host_pad.h>

namespace rac3::enhance {

// orig: (none) A projection of the existing settings. action == -1 is read-only.
// The main menu has the rows that only the front end can change too (Sound,
// Subtitles, Corrected Texts).
inline PauseList pause_menu(Section section, int action, int direction) {
    PauseList list;
    const bool front = dispatch_front();
    auto add = [&](const GuiPage& page, int i, const char* help) {
        std::string name, value;
        page.row(i, name, value);
        if (name.empty()) return;
        if (action == static_cast<int>(list.rows.size())) page.step(i, direction);
        list.rows.push_back({page_text(name), page_text(value), page_text(help),
                             name == "V-Sync" || name == "Dynamic Shadows" || section == Section::Gameplay
                                 ? RowType::Toggle : RowType::Choice});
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
        if (display) {
            // Presentation is local to these pages. Preserve the graphics
            // page's indices for the existing settings and their shortcuts.
            if (action == 0) {
                auto g = graphics();
                g.hd_menus = !g.hd_menus;
                graphics_set(g);
            }
            list.rows.push_back({page_text("HD Menus"), page_text(graphics().hd_menus ? "On" : "Off"),
                                 page_text("Switch between full-screen and classic menus."), RowType::Toggle});
        }
        for (int i = display ? 0 : split; i < (display ? split : page.rows); ++i) {
            if (i > split && !graphics().enhanced) break;
            add(page, i, i < static_cast<int>(std::size(hints)) ? hints[i] : page.name);
        }
        break;
    }
    case Section::Sound:
        if (front) {
            add(sound_main_page(), 0, "Output mode");
            add(sound_main_page(), 1, "Audio mix");
            add(sound_main_page(), 2, "Output channels");
            break;
        }
        add(sound_page(), 0, "Audio mix");
        add(sound_page(), 1, "Output channels");
        break;
    case Section::Language: {
        const int text = pause_language(action == 0 ? (direction < 0 ? -1 : 1) : 0);
        constexpr const char* names[] = {"English", "French", "German", "Spanish", "Italian"};
        list.rows.push_back({page_text("Text"), page_text(names[text]), page_text(front ? "Menus and subtitles" : "On return to title")});
        add(advanced_page(), 0, "Voice language");
        break;
    }
    case Section::Gameplay:
        if (front) {
            const auto& page = advanced_main_page();
            add(page, 0, "Subtitles in the movies");
            add(page, 2, "Inactive window");
            add(page, 3, "Opening movies");
            add(page, 4, "Transition speed");
            if (page.rows > 5) add(page, 5, "The PAL version's texts");
            break;
        }
        add(advanced_page(), 1, "Inactive window");
        add(advanced_page(), 2, "Opening movies");
        add(advanced_page(), 3, "Transition speed");
        break;
    default: return host::pause_controls(section, action, direction);
    }
    if (section == Section::Graphics && list.rows.size() == 1) list.guide = {page_text("Enable Enhanced for more")};
    return list;
}
} // namespace rac3::enhance
