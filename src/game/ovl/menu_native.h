#pragma once

// orig: (none) A read-only view of the current player's GUI. The same
// element names are used by the front end and by the level overlays.
#include <game/common.h>
#include <game/level_map.h>
#include <game/ovl/gui_pages.h>
#include <game/ovl/menu_snapshot.h>

#include <algorithm>
#include <bit>
#include <cmath>

namespace rac3 {
class NativeMenu {
    uint32_t bank = 0;
    bool front;

    static bool valid(uint32_t p, uint32_t size) { return p >= 0x80000 && p <= 0x2000000 - size; }
    // Read the active dictionary like 0x511e28 / 0x511690. A deleted
    // entry points to an empty record, with no widget type at +8.
    uint32_t widget(uint32_t id) const {
        if (!bank) return 0;
        for (unsigned i = 0; i < 1024; ++i) {
            const auto slot = (id + i * (1 + id % 1023)) & 1023;
            const auto at = bank + 0x1cc + slot * 8, p = lw(at + 4);
            if (!p) break;
            if (lw(at) == id) return valid(p, 0x64) && lw(p + 8) ? p : 0;
        }
        return 0;
    }
    static float coord(uint32_t p, int offset) { return p ? std::bit_cast<float>(lw(p + offset)) : 0.f; }
    static std::string label(uint32_t p, unsigned limit = 256) {
        std::string s;
        if (!valid(p, limit)) return s;
        // The text bank's accented capitals (inverse of font_accent).
        constexpr char accents[] = "ÀÁÂÄÇÈÉÊÌÍÎÏÑÓÔÖÙÚÛÜß";
        for (unsigned j = 0; j < limit; ++j) {
            unsigned c = lbu(p + j);
            if (!c) break;
            if (c == 0x80 && j + 1 < limit) {
                unsigned n = lbu(p + (++j));
                if (n >= 11 && n <= 31) s.append(accents + 2 * (n - 11), 2);
            } else if (c >= 16 && c < 127)
                s += char(c);
            else if (c == 10 || c == 1)
                s += ' ';
        }
        while (!s.empty() && (s.back() == ' ' || s.back() == ':')) s.pop_back();
        return s;
    }

    std::string textBox(uint32_t a) const {
        const auto data = lw(a + 0x2c);
        return valid(data, 20) ? label(lw(data + 16), 1024) : std::string{};
    }
    std::string text(uint32_t id) const {
        auto a = widget(id);
        return a ? label(lw(a + 0x3c)) : std::string{};
    }

    void slots(MenuFrame& m, uint32_t cursor) const {
        m.page = MenuPage::Slots;
        m.path = gui_text(front ? "Main menu" : "OPTIONS") + " >";
        float nearest = 10;
        for (int i = 0; i < 4; ++i) {
            const float distance = std::abs(coord(widget(0x4c0004 + i), 20) - coord(cursor, 20));
            if (distance < nearest) {
                nearest = distance;
                m.selected = i;
            }
            const auto empty = widget(0x4c0040 + i);
            PauseRow row{text(0x4c0010 + i), {}, {}, RowType::Choice, 0};
            if (empty && !(lw(empty + 12) & 1)) {
                row.value = text(0x4c0014 + i) + "   " + text(0x4c0018 + i);
                row.help = text(0x4c001c + i);
                auto extra = widget(0x4c0044 + i);
                if (extra && (lw(extra + 12) & 1)) row.name += "  " + text(0x4c0044 + i);
            }
            m.list.rows.push_back(std::move(row));
        }
    }

    void hub(MenuFrame& m, uint32_t cursor) const {
        m.page = MenuPage::Hub;
        m.title = gui_text(front ? "Main menu" : "Pause");
        float nearest = 10;
        for (int i = 0; i < (front ? 5 : 8); ++i) {
            auto a = widget(0xd000c + i);
            if (!a || !(lw(a + 12) & 1)) continue;
            // The two-line tutorial is a text box instead of a label.
            auto name = front && i == 3 ? textBox(a) : label(lw(a + 0x3c));
            if (name.empty()) continue;
            float distance = std::abs(coord(a, 20) - coord(cursor, 20));
            if (distance < nearest) {
                m.selected = int(m.list.rows.size());
                nearest = distance;
            }
            m.list.rows.push_back({name, {}, {}, RowType::Choice, i});
        }
    }

    // Inventory, missions, help and extras use a common GUI bank. Keep
    // positions, captions and the moving cursor, without copying frame art.
    void content(MenuFrame& m) const {
        using Part = MenuPart;
        const auto labelType = front ? front_addr(0x1d97d8) : LV(0x1dc228);
        if (!bank || !labelType) return;
        const bool weapons = widget(0xe0010), gadgets = widget(0xf0004), ring = widget(0x190010);
        const bool items = widget(0x1d) && widget(0x22);
        // Missions use a dedicated scrolling list below the planet banner.
        const bool missions = widget(0x160003) && widget(0x160007);
        const auto clip = widget(missions ? 0x160000 : 0x4f00a8), cursor = widget(missions ? 0x160008 : 0x4f00af);
        if (!(weapons || gadgets || ring || items || (clip && cursor))) return;

        const auto focus = weapons ? widget(0xe000b) : gadgets ? widget(0xf0002) : ring ? widget(0x19000e) : 0;
        const float cx = coord(focus, 16) * 512, cy = coord(focus, 20) * 416;
        const float top = (coord(clip, 20) - coord(clip, 28) * .5f) * 416, bottom = top + coord(clip, 28) * 416;
        const float selected = coord(cursor, 20) * 416;
        const auto active = [&](float x, float y) {
            return focus && (lw(focus + 12) & 1) && std::abs(x - cx) < 3 && std::abs(y - cy) < 3;
        };
        bool visible = false;
        for (int i = 0; i < 1024; ++i) {
            const auto id = lw(bank + 0x1cc + i * 8), a = lw(bank + 0x1d0 + i * 8);
            // Ammo, health and bolts are also in the bank. 0x0000 is the
            // Items dictionary. 0x000d belongs to the outer menu shell.
            if ((id < 0xe0000 && !(items && id && id <= 0x3f)) || !valid(a, 0x64) || !(lw(a + 12) & 1)) continue;
            const float x = coord(a, 16) * 512, y = coord(a, 20) * 416;
            if (!(x > 34 && x < 478 && y > 48 && y < 368)) continue;
            const float w = coord(a, 24) * 512, h = coord(a, 28) * 416;
            const auto type = lw(a + 8);
            if (missions && id == 0x160007 && type == labelType) {
                m.parts.push_back({Part::Banner, x, y, 400, 22, label(lw(a + 0x3c))});
            } else if (missions && id == 0x160006 && type == labelType + 0x30) {
                m.parts.push_back({Part::Heading, x, y, w, h, textBox(a)});
            } else if ((id >= 0x4f0000 && id < 0x500000) || (missions && id >= 0x160011 && id < 0x170000)) {
                if (type != labelType || !clip || y < top - 4 || y > bottom + 4 || !cursor) continue;
                auto line = label(lw(a + 0x3c));
                if (!line.empty()) {
                    m.parts.push_back({Part::Row, x, y, coord(clip, 24) * 512, coord(cursor, 28) * 416,
                                       std::move(line), std::abs(y - selected) < 10});
                    visible = true;
                }
            } else if (type == labelType - 0x60 && w >= 18 && h >= 15 && w <= 444 && h <= 310) {
                if (a == focus || (ring && id == 0x19000d)) continue;
                const bool cell = w < 60 && h < 60;
                const bool lit = items && cell ? (lw(a + 0x30) >> 24) > 0x50 : cell && active(x, y);
                const auto kind = cell ? Part::Cell : id == 0x190003 ? Part::Ring : Part::Panel;
                m.parts.push_back({kind, x, y, w, h, {}, lit});
            } else if (type == labelType + 0x60 && ((weapons && id >= 0xe0017 && id <= 0xe002b) ||
                                                     (ring && id >= 0x190025 && id <= 0x190038))) {
                m.parts.push_back({Part::Cell, x, y, 41, 49, {}, active(x, y)});
            } else if (type == labelType || type == labelType + 0x30) {
                auto value = type == labelType ? label(lw(a + 0x3c)) : textBox(a);
                if (value.empty()) continue;
                if (type != labelType && !(w > 12 && h > 10 && w <= 440 && h < 340)) continue;
                m.parts.push_back({type == labelType ? Part::Label : Part::Paragraph, x, y, w, h, std::move(value)});
            }
        }
        if (!visible && !(weapons || gadgets || ring || items)) m.parts.clear();
    }

    void settings(MenuFrame& m, uint32_t list, bool camera) const {
        if (!list) return;
        const int n = int(lw(list + 12));
        if ((n != 6 && (camera || n != 8)) || lw(list + 20) != 2) return;
        const auto cells = lw(list + 0xb0);
        if (!valid(cells, 2 * n * 0x44)) return;
        m.page = camera ? MenuPage::Camera : MenuPage::AudioVideo;
        m.path = gui_text("OPTIONS") + " >";
        if (camera) {
            m.path += " " + gui_text("CONTROLS") + " >";
            m.title = gui_text("CAMERA");
        }
        m.selected = std::clamp(int(lw(list + 4) + lw(list + 8)), 0, n - 1);
        for (int i = 0; i < n; ++i) {
            const auto cell = cells + i * 0x88;
            PauseRow row{label(cell, 64), label(cell + 0x44, 64), {}, RowType::Controller};
            if (i == 3 || (!camera && i == 2)) {
                const auto bar = camera ? 0x54003b : i == 2 ? 0x1e0007 : 0x1e000a;
                const auto base = widget(bar), thumb = widget(bar + 2);
                const float length = coord(base, 24);
                if (thumb && length > 0) {
                    row.type = RowType::Slider;
                    row.fraction = std::clamp((coord(thumb, 16) - coord(base, 16)) / length, 0.f, 1.f);
                    row.value = std::to_string(int(row.fraction * 100 + .5f)) + "%";
                }
            }
            m.list.rows.push_back(std::move(row));
        }
    }

    // Some lists (including Skins) instantiate their own title and
    // action labels instead of the pause frame's 0x0d group. The shared
    // list widget gates this lookup so gameplay never walks the table.
    std::unique_ptr<MenuFrame> independent(int language) const {
        if (!widget(0x4f0000)) return {};
        const auto type = front ? front_addr(0x1d97d8) : LV(0x1dc228);
        if (!type) return {};
        auto m = std::make_unique<MenuFrame>();
        m->page = MenuPage::Game;
        m->independent = true;
        m->language = language;
        m->front = front;
        m->path = gui_text(front ? "Main menu" : "Pause") + " >";
        std::vector<std::pair<float, std::string>> prompts;
        for (int i = 0; i < 1024; ++i) {
            const auto id = lw(bank + 0x1cc + i * 8);
            if (id < 0xd0000) continue; // ammo, bolts and health share the bank
            const auto a = lw(bank + 0x1d0 + i * 8);
            if (!valid(a, 0x64) || lw(a + 8) != type || !(lw(a + 12) & 1)) continue;
            const float x = coord(a, 16), y = coord(a, 20);
            if (std::abs(y - .07f) < .03f && std::abs(x - .5f) < .04f) m->title = label(lw(a + 0x3c));
            if (std::abs(y - .93f) < .035f && x >= 0 && x <= 1) {
                auto s = label(lw(a + 0x3c));
                if (!s.empty() && s[0] >= 16 && s[0] <= 25) prompts.emplace_back(x, std::move(s));
            }
        }
        if (m->title.empty() || prompts.empty()) return {};
        std::sort(prompts.begin(), prompts.end());
        for (auto& hint : prompts) m->prompts.push_back(std::move(hint.second));
        return m;
    }

  public:
    explicit NativeMenu(bool fe) : front(fe) {
        const auto gui = front ? front_addr(0x1da9b8) : LV(0x1e1660);
        if (!gui) return;
        const auto players = lw(gui + 4);
        if (!valid(players, 24) || lw(players + 20) >= 5) return;
        const auto active = lw(players + 4 * lw(players + 20));
        if (valid(active, 4) && valid(lw(active), 0x21cc)) bank = lw(active);
    }
    std::unique_ptr<MenuFrame> snapshot(int language, int mode) const {
        if (!widget(0xd000b)) return independent(language);
        auto m = std::make_unique<MenuFrame>();
        m->front = front;
        m->language = language;
        m->page = MenuPage::Game;
        if (auto t = widget(0xd0005)) m->title = label(lw(t + 0x3c));
        if (auto cursor = widget(0x4c0038); cursor && widget(0x4c0010))
            slots(*m, cursor);
        else if (auto cursor = widget(0xd0028); cursor && widget(0xd000c))
            hub(*m, cursor);
        else if (!front && widget(0x540000))
            settings(*m, LV(0x236868), true);
        else if (!front && mode < 0 && widget(0x1e0000))
            settings(*m, LV(0x236868), false);
        if (m->list.rows.empty()) {
            m->page = MenuPage::Game;
            m->path = gui_text(front ? "Main menu" : "Pause") + " >";
        }
        if (m->page == MenuPage::Game) content(*m);
        if (m->page == MenuPage::Game || m->page == MenuPage::Slots) {
            for (auto id : {0xd0006, 0x190008, 0xd0007, 0xd0009, 0xd000a}) {
                auto p = widget(id);
                if (!p || !(lw(p + 12) & 1)) continue;
                auto hint = text(id);
                if (hint == "L2") hint = std::string(1, char(22));
                if (hint == "R2") hint = std::string(1, char(23));
                if (!hint.empty()) m->prompts.push_back(std::move(hint));
            }
        }
        return m;
    }
};
} // namespace rac3
