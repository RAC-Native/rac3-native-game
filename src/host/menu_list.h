#pragma once

// orig: (none) The active GUI bank supplies the backing plate, the corner
// stamps and, on game-owned screens, the complete contents of the frame.
namespace rac3::host::options {

inline void Screen::list(const std::vector<gs::Primitive>& source) {
    if (menu.page == MenuPage::Hub && !menu.front) {
        // Keep the game's complete opening and index, but send them to
        // the display, never to the saved scene reused by the next page.
        metal(source, true);
        for (int i = 0; i < int(menu.list.rows.size()); ++i)
            hit_row(left + 180, 124 + 28.5f * menu.list.rows[i].link, 280, 28.5f, 0, i);
        return;
    }
    metal(source, false);
    const auto& page = menu.list;
    if (menu.page == MenuPage::Hub) {
        // The title bank has its own compact three-piece plate, centred
        // on (256,208). Keep the six choices between its two crossbars.
        const float mid = width / 2;
        text(mid - 36, 94, menu.title, 14, gold, 236, .5f);
        char pos[32];
        const int count = int(page.rows.size());
        std::snprintf(pos, sizeof pos, "%02d / %02d", menu.selected + 1, count);
        text(mid + 119, 94, pos, 11, ivory, 76, .5f);
        const float pitch = 216.f / count;
        for (int i = 0; i < count; ++i) {
            const auto& row = page.rows[i];
            const float y = 131 + pitch * i, cy = y + pitch / 2;
            const bool active = i == menu.selected;
            hit_row(mid - 178, y, 356, pitch, 0, i);
            if (active) {
                rect(mid - 178, y + 1, 356, pitch - 2, gold);
                rect(mid - 173, y + 2, 351, pitch - 4, 0x9b500a);
            }
            if (row.horizontal()) {
                text(mid - 160, cy, row.name, 13, ivory, 217);
                text(mid + 109, cy, row.value, 13, ivory, 66, .5f);
                for (int d : {-1, 1}) {
                    const float x = mid + 109 + d * 49;
                    text(x, cy, d < 0 ? "<" : ">", 13, ivory, 14, .5f);
                    hit_row(x - 13, y, 26, pitch, 0, i, d < 0 ? 0x8000 : 0x2000);
                }
            } else {
                text(mid, cy, row.name, 13, active ? ivory : gold, 325, .5f);
            }
        }
        list_bar();
        return;
    }
    const bool tabs = page.tab >= 0;
    const int count = int(page.rows.size()) - int(tabs);
    const float mid = width / 2;
    const auto title = menu.title.empty() ? tr(menu.root ? "OPTIONS" : section_title(menu.section)) : menu.title;
    text(mid, 34, title, 14, gold, 304, .5f);
    if (!menu.path.empty()) {
        text(left + 93, 34, menu.path, 10, ivory, 116, .5f);
    } else if (menu.page == MenuPage::Options && !menu.root) {
        const bool sub = controls_page(menu.section);
        text(left + 93, sub ? 27 : 34, tr("OPTIONS"), 10, ivory, 115, .5f);
        if (sub) text(left + 93, 40, "> " + tr("CONTROLS"), 10, ivory, 118, .5f);
    }
    if (count) {
        char position[32];
        std::snprintf(position, sizeof position, "%02d / %02d", menu.selected + 1 - int(tabs), count);
        text(right - 93, 34, position, 12, ivory, 104, .5f);
    }
    if (tabs) list_tabs();
    list_rows();
    list_hint();
    list_bar();
}

inline void Screen::metal(const std::vector<gs::Primitive>& source, bool native) {
    // Before the first caption RAC3 emits untextured bevels and the metal
    // inlays. The four corner stamps follow the captions. Never submit the
    // widget's text, illustration, highlight or dividers from the old list.
    const bool title = menu.front && menu.page == MenuPage::Hub;
    bool labels = false;
    const auto start = out.size();
    bool has_header = false;
    for (const auto& p : source) {
        if (native && menu.independent && p.vu && (p.type == 3 || p.type == 9)) {
            out.push_back(p);
            continue;
        }
        if (p.vu || p.type != 3 || p.v.empty()) continue;
        const auto prim = p.st.prim;
        if (prim == 0x154) labels = true;
        const bool stamp = prim == 0x15c && p.tex && p.tex->w == 32 && p.tex->h == 32 &&
                           (p.v.front().y < 42 || p.v.front().y > 372);
        const bool metal = !labels && (prim == 0x4c || (prim == 0x5c && p.tex && p.tex->w == 128 && p.tex->h == 128));
        if (native) {
            if (prim != 0x4c && prim != 0x5c && prim != 0x154 && prim != 0x15c) continue;
        } else if (!metal && !stamp) continue;
        if (p.v.front().y < 42) has_header = true;
        auto& copy = out.emplace_back(p);
        copy.wide = true;
        copy.st.frame = flat.frame;
        copy.st.zbuf = flat.zbuf;
        copy.st.test = 0;
        // The side ornaments extend beyond the 512-wide target. Clip the
        // new packet at its own boundaries even on a 32:9 display.
        const auto x0 = uint64_t(std::max(0.f, std::round(left * sx)));
        const auto x1 = uint64_t(std::round(right * sx)) - 1;
        copy.st.scissor = (flat.scissor & 0xffffffff00000000ull) | x0 | (x1 << 16);
        if (native) {
            // Keep the native list's scrolling clip in the new viewport.
            auto edge = [&](int bit) { return float((p.st.scissor >> bit) & 2047); };
            auto x = [&](float a) { return uint64_t(std::round((left + std::min(a, 512.f) * 640 / 512) * sx)); };
            auto y = [&](float a) { return uint64_t(std::round(std::min(a, 416.f) * 480 / 416 * sy)); };
            copy.st.scissor = x(edge(0)) | ((x(edge(16) + 1) - 1) << 16) |
                              (y(edge(32)) << 32) | ((y(edge(48) + 1) - 1) << 48);
        }
        for (auto& v : copy.v) {
            v.x = (left + (v.x + .5f) * 640 / 512) * sx;
            v.y = (v.y + .5f) * 480 / 416 * sy;
            if (title) {
                // Grow the entire title plate uniformly by 22 percent.
                v.x += (v.x - width * .5f * sx) * .22f;
                v.y += (v.y - 240 * sy) * .22f;
            }
        }
        // The native row cursor is a pair of broad triangles. Its amber
        // pulse varies from black at alpha 32 to full colour at alpha 64.
        // Match the focus rail of the host rows without moving the label.
        if (native && prim == 0x4c && p.v.size() == 3) {
            const auto& a = p.v[0];
            const auto& b = p.v[1];
            const auto& c = p.v[2];
            const float dy = std::abs(a.y - b.y);
            const int pulse = a.a - 32;
            if (pulse >= 0 && pulse <= 32 && std::abs(a.r * 32 / 222 - pulse) <= 1 &&
                std::abs(a.g - a.r * 153 / 222) <= 1 && std::abs(a.b - a.r * 34 / 222) <= 1 &&
                std::abs(a.x - c.x) > 120 && a.y == c.y && dy > 10 && dy < 42) {
                for (auto& v : copy.v) {
                    v.r = 0x9b;
                    v.g = 0x50;
                    v.b = 0x0a;
                    v.a = 91 + pulse / 2;
                }
                if (a.y > b.y) {
                    const float x = copy.v[0].x / sx, y = copy.v[1].y / sy;
                    const float w = (copy.v[2].x - copy.v[0].x) / sx, h = dy * 480 / 416;
                    if (w > 0) {
                        rect(x, y, w, 1, gold);
                        rect(x, y + h - 1, w, 1, amber);
                        rect(x, y, 4, h, ivory);
                    }
                }
            }
        }
    }
    if (native) return;
    if (title) {
        if (out.size() == start) rect(left + 128, 69, 384, 342, dark);
        return;
    }
    if (!has_header) {
        // A standalone card notice supplies only a narrow message box.
        // Match the three bevels of the options bank at the list size.
        out.resize(start);
        auto plate = [&](float inset, float y, float h) {
            for (int i = 0; i < 2; ++i) {
                float l = left + inset + 2 * i, r = right - inset - 2 * i;
                float t = y + 2 * i, b = y + h - 2 * i;
                const Colour a = i ? 0x613209 : copper, z = i ? 0x381c06 : dim;
                quad({l + 10, t}, {r, t}, {l, t + 10}, {r, t + 10}, a, a);
                quad({l, t + 10}, {r, t + 10}, {l, b - 10}, {r, b - 10}, a, z);
                quad({l, b - 10}, {r, b - 10}, {l, b}, {r - 10, b}, z, z);
            }
        };
        plate(19, 17, 34);
        plate(48, 58, 360);
        plate(19, 428, 34);
    }
    rect(left + 54, 64, 2, 348, dim);
    rect(right - 58, 64, 2, 348, dim);
    rect(left + 54, 63, 530, 2, dim);
    rect(left + 54, 411, 530, 2, dim);
    if (menu.root && !menu.front) {
        text(left + 19, 239, "L2", 12, gold, 25, .5f);
        text(right - 19, 239, "R2", 12, gold, 25, .5f);
    }
}

inline void Screen::list_tabs() {
    constexpr const char* names[] = {"MODERN", "3rd", "Strafe", "1st"};
    const float x = left + 99;
    const int count = menu.front ? 2 : 4;
    const float span = (right - left - 198) / count;
    for (int i = 0; i < count; ++i) {
        const bool chosen = menu.list.tab == i;
        const float a = x + span * i;
        auto label = tr(names[i]);
        rect(a + 1, 73, span - 3, 32, chosen ? gold : dim);
        rect(a + 3, 75, span - 7, 28, chosen ? 0x8c4a0f : 0x412209);
        if (chosen) rect(a + 4, 101, span - 9, 3, ivory);
        hit_row(a, 71, span, 36, 1, i, menu_mouse::kNoConfirm);
        text(a + span / 2, 89, label, 12, chosen ? ivory : gold, span - 11, .5f);
    }
    button(left + 80, 89, 20, 17);
    button(right - 81, 89, 21, 17);
    hit_button(left + 62, 70, 36, 38, 4);
    hit_button(right - 99, 70, 36, 38, 8);
    rect(left + 66, 111, 506, 1.5f, copper);
}

inline void Screen::list_rows() {
    const auto& page = menu.list;
    const int n = int(page.rows.size());
    const int sel = menu.selected;
    const bool tabs = page.tab >= 0;
    const bool buttons = !menu.root && menu.section == Section::Buttons;
    const bool pin = buttons && n > 2;
    const int start = int(tabs || pin);
    const int items = n - start - int(pin);
    const int count = std::min(pin ? 10 : 12, items);
    const int first = std::clamp(sel - count / 2, start, start + items - count);
    const bool scroll = count < items;
    const float top = tabs ? 117 : pin ? 98 : 69;
    const float bottom = pin ? 333 : 363;
    const float pitch = (bottom - top) / std::max(count, 5);
    const float mid = width * .5f;

    if (!count) {
        text(mid, 198, page.rows.front().value, 19, ivory, 478, .5f);
        float y = 266;
        for (auto& hint : page.guide) {
            text(mid, y, hint, 13, gold, 470, .5f);
            y += 24;
        }
        return;
    }
    auto row = [&](int i, float y, float h, bool fixed) {
        const auto& r = page.rows[i];
        const bool active = i == sel;
        const float a = left + 61, b = right - (scroll && !fixed ? 81 : 65);
        const float cy = y + h * .5f;
        const float label = a + 13;
        const float cap = std::min(h * .49f, fixed ? 12.5f : 14.f);
        const Colour name = active ? ivory : gold;
        const Colour value = active ? ivory : 0xffdb94;
        hit_row(a, y, b - a, h, 0, i, r.cross() ? 0 : menu_mouse::kNoConfirm);
        if (active) {
            const size_t from = out.size();
            rect(a, y + 1, b - a, h - 2, 0x9b500a);
            for (size_t j = from; j < out.size(); ++j) {
                out[j].st.prim |= 0x40;
                out[j].st.alpha = 0x44;
                for (auto& v : out[j].v) v.a = 106;
            }
            rect(a, y, b - a, 1.25f, gold);
            rect(a, y + h - 1.25f, b - a, 1.25f, amber);
            rect(a, y + 1, 5, h - 2, ivory);
        } else if (fixed) {
            rect(a, y + 1, b - a, h - 2, 0x46240a);
        }
        if (!active && (!buttons || fixed)) rect(a + 5, y + h - 1, b - a - 10, 1, dim);

        if (r.type == RowType::Reset) {
            text(mid, cy, menu.confirming ? tr("Confirm reset") : r.name, cap, name, 460, .5f);
            return;
        }
        if (r.link != -1) {
            const auto& note = r.value.empty() ? r.help : r.value;
            if (note.empty() || r.link == MenuExit::link) {
                text(mid, cy, r.name, cap, name, b - a - 54, .5f);
            } else {
                text(label, cy, r.name, cap, name, 224);
                text(b - 31, cy, note, 11.5f, value, 223, 1);
            }
            text(b - 15, cy, ">", cap, name, 13, .5f);
            return;
        }

        const bool change = r.horizontal();
        const float vx = b - 190, end = b - 9;
        text(label, cy, r.name, cap, name, vx - label - 12);
        if (change) {
            if (!active) {
                text(vx, cy, "<", 13, name, 12, .5f);
                text(end, cy, ">", 13, name, 12, 1);
            }
            hit_row(vx - 11, y, 26, h, 0, i, 0x8000);
            hit_row(end - 17, y, 26, h, 0, i, 0x2000);
        }
        if (r.type == RowType::Slider && r.fraction >= 0) {
            const float length = 81;
            const float thumb = length * std::clamp(r.fraction, 0.f, 1.f);
            const float x = vx + 18;
            rect(x - 1, cy - 3, length + 2, 7, ink);
            rect(x, cy - 2, length, 5, dim);
            rect(x, cy - 2, thumb, 5, gold);
            rect(x + thumb - 1.5f, cy - 6, 3, 13, ivory);
            hit_row(x, y, thumb, h, 0, i, 0x8000);
            hit_row(x + thumb, y, length - thumb, h, 0, i, 0x2000);
            text(end - 19, cy, r.value, cap, value, 57, 1);
        } else if (change) {
            const auto v = r.type == RowType::Toggle ? "[ " + r.value + " ]" : r.value;
            text((vx + end) / 2 - 3, cy, v, cap, value, end - vx - 46, .5f);
        } else if (r.value.size() == 1 && uint8_t(r.value[0]) >= 16 && uint8_t(r.value[0]) <= 25) {
            button(b - 93, cy, r.value[0], r.value[0] < 20 ? 17 : 14);
        } else {
            text(b - 93, cy, r.value, cap, value, 165, .5f);
        }
    };
    if (pin) row(0, 68, 29, true);
    for (int j = 0; j < count; ++j) row(first + j, top + j * pitch, pitch, false);
    if (pin) row(n - 1, 334, 29, true);
    if (scroll) {
        const float x = right - 72, travel = bottom - top - 26;
        rect(x - 1, top + 12, 2, travel, dim);
        rect(x - 2, top + 12 + travel * (first - start) / items, 4, travel * count / items, gold);
        for (int d : {-1, 1}) {
            float y = d < 0 ? top + 5 : bottom - 6;
            triangle(vertex({x - 5, y - d * 3}, gold), vertex({x + 5, y - d * 3}, gold), vertex({x, y + d * 3}, gold));
        }
    }
}

inline void Screen::list_hint() {
    static HintLine mods_hint;
    const auto& row = menu.list.rows[menu.selected];
    const auto help = menu.confirming ? tr("Confirm reset")
                    : menu.section == Section::Display && menu.selected == 0 ? tr("Use longer lists in the game menus.")
                    : menu.section == Section::Mods ? mods_hint.line(row.help, 110)  // (a mod's own words, of any length)
                    : row.help;
    const float mid = width / 2;
    rect(left + 61, 366, 514, 1.5f, copper);
    const float space = 488;
    auto length = [&](const auto& str) { return measure(menu_glyphs(str)); };
    float best = length(help);
    size_t split = std::string::npos;
    if (best * 1.08f > space) {
        for (auto i = help.find(' '); i != std::string::npos; i = help.find(' ', i + 1)) {
            const float longer = std::max(length(help.substr(0, i)), length(help.substr(i + 1)));
            if (longer < best) best = longer, split = i;
        }
    }
    const bool two = split != std::string::npos;
    text(mid, two ? 380 : 388, help.substr(0, split), two ? 11 : 12, ivory, space, .5f);
    if (two) text(mid, 397, help.substr(split + 1), 11, ivory, space, .5f);
}

inline void Screen::list_bar() {
    // RAC3's footer has three existing pockets. Keep each action in its
    // pocket even when translated, and give clicks the same pad action.
    std::array<std::vector<Prompt>, 3> groups;
    const auto commands = prompts();
    int command = 0;
    for (auto p : commands) {
        const int group = p.key == Choose || p.key == Change ? 0 : p.key == Back || p.key == Resume ? 2 : 1;
        groups[group].push_back(p);
    }
    // A single action in the middle makes more room for Start and Back.
    if (groups[1].empty() && groups[0].size() == 2) {
        groups[1].push_back(groups[0].back());
        groups[0].pop_back();
    }
    if (groups[1].size() < 2 && groups[2].size() == 2) {
        groups[1].push_back(groups[2].front());
        groups[2].erase(groups[2].begin());
    }
    constexpr float edges[] = {29, 201, 450}, sizes[] = {158, 238, 162};
    const bool title = menu.page == MenuPage::Hub;
    const float y = title ? 385 : 445;
    for (int g = 0; g < 3; ++g) {
        const auto& group = groups[g];
        if (group.empty()) continue;
        // The title has a single footer strip. Keep the two actions centred.
        const int n = int(commands.size());
        const float step = title ? 346.f / n : sizes[g] / group.size();
        for (size_t i = 0; i < group.size(); ++i) {
            const auto [key, label] = group[i];
            const float x = title ? width / 2 - 173 + step * command++ : left + edges[g] + step * i;
            const auto word = tr(label);
            const float icon = key == Style ? 48 : key == Resume ? 39 : key == Adjust ? 26 : 19;
            const float w = std::min(measure(menu_glyphs(word)), step - icon - 7);
            const float cx = x + (step - w - 4) * .5f;

            if (key == Cross || key == Back) button(cx, y, key == Cross ? 16 : 18, 17);
            if (key == Style) {
                button(cx - 12, y, 20, 13);
                button(cx + 12, y, 21, 13);
            }
            if (key == Adjust) button(cx, y, 21, 14);
            if (key == Resume) button(cx, y, 1, 13);
            if (key == Choose || key == Change) button(cx, y, key == Choose ? 2 : 3, 17);
            text(cx + icon / 2 + 4, y, word, 11, gold, w);
            hit_button(x, y - 13, step, 26, key == Cross ? 0x40 : key == Back ? 0x10 : key == Resume ? 0x800 : key == Adjust ? 8 : 0);
        }
    }
}
} // namespace rac3::host::options
