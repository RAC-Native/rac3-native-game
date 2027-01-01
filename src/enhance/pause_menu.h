#pragma once
#include <enhance/advanced.h>
#include <enhance/bug_fixes.h>
#include <enhance/graphics.h>
#include <enhance/graphics_page.h>
#include <enhance/language.h>
#include <enhance/mods_page.h>
#include <enhance/page_text.h>
#include <game/level_map.h>
#include <host/host_pad.h>
#include <render/skins.h>
#include <runtime/kernel/ee_memory.h>
#include <algorithm>
#include <cstdio>
#include <iterator>

namespace rac3::enhance {

// orig: (none) A projection of the existing settings. action == -1 is read-only.
// Language correction patches are available in the front end only.
inline PauseList pause_menu(Section section, int action, int direction) {
    PauseList list;
    const bool front = dispatch_front();
    auto add = [&](const GuiPage& page, int i, const char* help) {
        std::string name, value;
        page.row(i, name, value);
        if (name.empty()) return;
        if (action == static_cast<int>(list.rows.size())) page.step(i, direction);
        list.rows.push_back({page_text(name), page_text(value), page_text(help),
                             name == "V-Sync" || name == "Dynamic Shadows" || name == "Surface Detail" || name == "Per-Pixel Lighting" || section == Section::Gameplay
                                 ? RowType::Toggle : RowType::Choice});
    };
    // The bytes and volume words used by 0x48d1a8. Use the same state
    // on both screens. Reading the model never changes the loaded save.
    auto toggle = [&](uint32_t at, const char* name, const char* help) {
        bool on = ee_read<uint8_t>(at) != 0;
        if (action == static_cast<int>(list.rows.size())) {
            on = direction ? direction > 0 : !on;
            ee_write<uint8_t>(at, on);
        }
        list.rows.push_back({page_text(name), page_text(on ? "On" : "Off"), page_text(help), RowType::Toggle});
    };
    auto volume = [&](uint32_t at, const char* name) {
        int value = std::clamp(int(ee_read<uint32_t>(at)), 0, 1024);
        if (action == static_cast<int>(list.rows.size())) {
            value = std::clamp(value + direction * 30, 0, 1024);
            ee_write<uint32_t>(at, value);
        }
        list.rows.push_back({page_text(name), std::to_string((value * 100 + 512) / 1024) + "%", page_text(name), RowType::Slider});
        list.rows.back().fraction = value / 1024.f;
    };
    switch (section) {
    case Section::Display:
    case Section::Graphics: {
        const auto& page = graphics_page();
        constexpr int split = 16; // kGraphics, first picture setting
        constexpr const char* hints[] = {"Restart to apply",         "Restart to apply",       "Window or full screen",  "Full-screen monitor",
                                         "Size in windowed mode",    "Sync to the monitor",    "Maximum frames per second",
                                         "3D resolution only",       "Width of the game view", "Black bars or stretch",
                                         "Counter placement",        "Camera viewing angle",   "Detail of distant objects",
                                         "Texture resolution",       "Choose how the levels are drawn.", "Smooth edges, sharp HUD",
                                         "Picture effects",          "Apply a group of settings",
                                         "Scene lighting quality",   "Darkness of shadows",    "Shadow range",
                                         "Moving shadows",           "Extra light sources",    "Shading in corners",
                                         "Depth of contact shadows", "Sunbeam quality",        "Airborne particles",
                                         "Metal, wet floors, lava",  "Smooth light on models"};
        const bool display = section == Section::Display;
        if (display) {
            // Keep presentation local to the player. Preserve the graphics
            // page's indices for the existing settings and their shortcuts.
            if (action == 0) {
                auto g = graphics();
                g.hd_menus = !g.hd_menus;
                graphics_set(g);
            }
            list.rows.push_back({page_text("HD Menus"), page_text(graphics().hd_menus ? "On" : "Off"),
                                 page_text("Use HD menus, HUD text and button icons."), RowType::Toggle});
        }
        for (int i = display ? 0 : split; i < (display ? split : page.rows); ++i) {
            if (i > split && !graphics().enhanced) break;
            add(page, i, i < static_cast<int>(std::size(hints)) ? hints[i] : page.name);
        }
        if (display) {  // Game Speed, last: the graphics page's indices stay as they are
            auto g = graphics();
            auto at = std::find(std::begin(kSpeeds), std::end(kSpeeds), g.game_speed);
            if (at == std::end(kSpeeds)) at = std::find(std::begin(kSpeeds), std::end(kSpeeds), 100);
            int i = static_cast<int>(at - std::begin(kSpeeds));
            if (action == static_cast<int>(list.rows.size())) {
                const int n = static_cast<int>(std::size(kSpeeds));
                i = direction ? std::clamp(i + (direction > 0 ? 1 : -1), 0, n - 1) : (i + 1) % n;
                g.game_speed = kSpeeds[i];
                graphics_set(g);
            }
            char value[16];
            std::snprintf(value, sizeof value, "x%d.%02d", kSpeeds[i] / 100, kSpeeds[i] % 100);
            list.rows.push_back({page_text("Game Speed"), value, page_text("Slower or faster, not in menus"), RowType::Choice});
        }
        break;
    }
    case Section::Sound: {
        volume(0x14395c, "Music volume");
        volume(0x143960, "Effects volume");
        add(sound_main_page(), 0, "Output mode");
        add(sound_main_page(), 1, "Audio mix");
        add(sound_main_page(), 2, "Output channels");
        const int text = pause_language(action == static_cast<int>(list.rows.size()) ? (direction < 0 ? -1 : 1) : 0);
        constexpr const char* names[] = {"English", "French", "German", "Spanish", "Italian"};
        list.rows.push_back({page_text("Text"), page_text(names[text]), page_text(front ? "Menus and subtitles" : "On return to title")});
        add(advanced_page(), 0, "Voice language");
        toggle(0x143956, "Subtitles", "Subtitles in the movies");
        if (front && advanced_main_page().rows > 7) {
            add(advanced_main_page(), 7, "The PAL version's texts");
            list.rows.back().type = RowType::Toggle;
        }
        break;
    }
    case Section::Gameplay:
        add(advanced_page(), 1, "Inactive window");
        add(advanced_page(), 2, "Opening movies");
        add(advanced_page(), 3, "Transition speed");
        if (const int skins = skins::count(); skins > 0) {  // (docs/skins.md; no row when there is none)
            if (action == static_cast<int>(list.rows.size())) {
                const int turn = skins + 1, at = skins::worn() + 1;  // (0 the original's look)
                skins::wear(direction == 0 ? (at + 1) % turn - 1 : std::clamp(at + direction, 0, turn - 1) - 1);
            }
            const int worn = skins::worn();
            std::string shown = worn < 0 ? page_text("Original") : skins::name(worn);
            if (shown.size() > 24) {  // (cut between two characters, the box is narrow)
                size_t n = 22;
                while (n > 0 && (static_cast<unsigned char>(shown[n]) & 0xc0) == 0x80) --n;
                shown = shown.substr(0, n) + "..";
            }
            list.rows.push_back({page_text("Ratchet's Skin"), shown, page_text("The look Ratchet wears."), RowType::Choice});
        }
        toggle(0x143a06, "Quick Select pause", "Pause while choosing a weapon.");
        add(advanced_page(), 4, "Short press: a recent item");
        list.rows.back().type = RowType::Choice;  // (Off, 2, 3)
        toggle(0x143955, "Help text", "Show gameplay tips.");
        toggle(0x143954, "Spoken help", "Play spoken tips.");
        add(advanced_page(), 5, "Prototype robot on next level load");
        for (size_t i = 0; i < bug_fixes().count(); ++i) {
            const auto& fix = bug_fixes()[i];
            bool on = bug_fixes().row(fix.number);
            if (action == static_cast<int>(list.rows.size())) {
                on = direction ? direction > 0 : !on;
                bug_fixes().set(fix.number, on);
                advanced_changed();
            }
            list.rows.push_back({page_text(fix.name), page_text(on ? "On" : "Off"), page_text(fix.help), RowType::Toggle});
        }
        break;
    case Section::Mods: return mods_page(action, direction);
    default: return host::pause_controls(section, action, direction);
    }
    if (section == Section::Graphics && list.rows.size() == 1) list.guide = {page_text("Enable Enhanced for more")};
    return list;
}
} // namespace rac3::enhance
