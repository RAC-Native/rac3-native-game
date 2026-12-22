#pragma once

// orig: (none) A study of the pause list, using the current level's GS
// frame and the settings model already consumed by Screen.
namespace rac3::host::options {

inline void Screen::pause_list(const std::vector<gs::Primitive>& source) {
    // The test runner can capture the simpler alternative. No new preference.
    static const bool plain = [] {
        const auto* test = std::getenv("RAC3_LIST_STUDY");
        return test && test[0] == 'A' && std::getenv("RAC3_HEADLESS");
    }();
    // Work in 640x480 display coordinates within the window. Keep the
    // picture's aspect and mouse mapping independent of the GS pixel shape.
    const float k = height / 480;
    width /= k;
    sx *= k;
    sy *= k;
    height = 480;
    left = width * .5f - 320;
    right = left + 640;
    if (menu.page == MenuPage::Hub) {
        // Keep the game's complete opening and index, but send them to
        // the display, never to the saved scene reused by the next page.
        metal(source, true);
        for (int i = 0; i < int(menu.list.rows.size()); ++i)
            hit_row(left + 180, 124 + 28.5f * menu.list.rows[i].link, 280, 28.5f, 0, i);
        return;
    }
    metal(source, plain);
    const auto& page = menu.list;
    const bool tabs = page.tab >= 0;
    const int count = int(page.rows.size()) - int(tabs);
    const float mid = width / 2;
    const auto title = tr(menu.root ? "OPTIONS" : section_title(menu.section));
    text(mid, 34, title, 14, gold, 304, .5f);
    if (!menu.root) {
        const bool sub = menu.section >= Section::Controller;
        text(left + 93, sub ? 27 : 34, tr("OPTIONS"), 10, ivory, 115, .5f);
        if (sub) text(left + 93, 40, "> " + tr("CONTROLS"), 10, ivory, 118, .5f);
    }
    if (count) {
        char position[32];
        std::snprintf(position, sizeof position, "%02d / %02d", menu.selected + 1 - int(tabs), count);
        text(right - 93, 34, position, 12, ivory, 104, .5f);
    }
    if (tabs) list_tabs(plain);
    list_rows(plain);
    list_hint();
    list_bar();
}

inline void Screen::metal(const std::vector<gs::Primitive>& source, bool plain) {
    // Before the first caption RAC3 emits untextured bevels and the metal
    // inlays. The four corner stamps follow the captions. Never submit the
    // widget's text, illustration, highlight or dividers from the old list.
    const bool index = menu.page == MenuPage::Hub;
    bool labels = false;
    bool found = false;
    for (const auto& p : source) {
        if (p.vu || p.type != 3 || p.v.empty()) continue;
        const auto prim = p.st.prim;
        if (prim == 0x154) labels = true;
        const bool stamp = prim == 0x15c && p.tex && p.tex->w == 32 && p.tex->h == 32 &&
                           (p.v.front().y < 42 || p.v.front().y > 372);
        const bool metal = !labels && (prim == 0x4c || (prim == 0x5c && p.tex && p.tex->w == 128 && p.tex->h == 128));
        if (index) {
            if (prim != 0x4c && prim != 0x5c && prim != 0x154 && prim != 0x15c) continue;
        } else if (!metal && !stamp) continue;
        found = true;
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
        for (auto& v : copy.v) {
            v.x = (left + (v.x + .5f) * 640 / 512) * sx;
            v.y = (v.y + .5f) * 480 / 416 * sy;
            if (index || prim != 0x4c) continue;
            if (v.r == 0xb7 && v.g == 0x65) {
                // Darken the translucent amber fill so the long help and
                // bindings remain distinct against bright scenery.
                v.r = plain ? 128 : 92;
                v.g = plain ? 67 : 46;
                v.b = 12;
                v.a = plain ? 70 : 88;
            } else if (v.r == 0xde && v.g == 0x99) {
                v.a = plain ? 57 : 77;
            }
        }
    }
    if (index) return;
    if (!found) {
        // A transition may already have the text but no frame packet yet.
        rect(left + 19, 17, 602, 34, dark);
        rect(left + 48, 58, 544, 360, dark);
        rect(left + 19, 428, 602, 34, dark);
    }
    rect(left + 54, 64, 2, 348, dim);
    rect(right - 58, 64, 2, 348, dim);
    rect(left + 54, 63, 530, 2, dim);
    rect(left + 54, 411, 530, 2, dim);
    if (menu.root) {
        text(left + 19, 239, "L2", 12, gold, 25, .5f);
        text(right - 19, 239, "R2", 12, gold, 25, .5f);
    }
}

inline void Screen::list_tabs(bool plain) {
    constexpr const char* names[] = {"MODERN", "3rd", "Strafe", "1st"};
    const float x = left + 99;
    const float span = (right - left - 198) / 4;
    for (int i = 0; i < 4; ++i) {
        const bool chosen = menu.list.tab == i;
        const float a = x + span * i;
        auto label = tr(names[i]);
        if (plain) {
            if (chosen) label = ">" + label + "<";
        } else {
            rect(a + 1, 73, span - 3, 32, chosen ? gold : dim);
            rect(a + 3, 75, span - 7, 28, chosen ? 0x8c4a0f : 0x412209);
            if (chosen) rect(a + 4, 101, span - 9, 3, ivory);
        }
        hit_row(a, 71, span, 36, 1, i, menu_mouse::kNoConfirm);
        text(a + span / 2, 89, label, 12, chosen ? ivory : gold, span - 11, .5f);
    }
    button(left + 80, 89, 20, 17);
    button(right - 81, 89, 21, 17);
    hit_button(left + 62, 70, 36, 38, 4);
    hit_button(right - 99, 70, 36, 38, 8);
    rect(left + 66, 111, 506, 1.5f, copper);
}

inline void Screen::list_rows(bool plain) {
    const auto& page = menu.list;
    const int n = int(page.rows.size());
    const int sel = menu.selected;
    const bool tabs = page.tab >= 0;
    const bool buttons = !menu.root && menu.section == Section::Buttons;
    const bool pin = buttons && !plain && n > 2;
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
        const float cap = std::min(h * .49f, fixed ? 12.5f : plain ? 13.f : 14.f);
        const Colour name = active ? ivory : gold;
        const Colour value = active ? ivory : 0xffdb94;
        hit_row(a, y, b - a, h, 0, i, r.cross() ? 0 : menu_mouse::kNoConfirm);
        if (active) {
            const size_t from = out.size();
            rect(a, y + 1, b - a, h - 2, plain ? 0xbb781a : 0x9b500a);
            for (size_t j = from; j < out.size(); ++j) {
                out[j].st.prim |= 0x40;
                out[j].st.alpha = 0x44;
                for (auto& v : out[j].v) v.a = plain ? 65 : 106;
            }
            if (!plain) {
                rect(a, y, b - a, 1.25f, gold);
                rect(a, y + h - 1.25f, b - a, 1.25f, amber);
            }
            rect(a, y + 1, 5, h - 2, ivory);
        } else if (fixed) {
            rect(a, y + 1, b - a, h - 2, 0x46240a);
        }
        if (!active && (plain || !buttons || fixed)) rect(a + 5, y + h - 1, b - a - 10, 1, dim);

        if (r.type == RowType::Reset) {
            text(mid, cy, menu.confirming ? tr("Confirm reset") : r.name, cap, name, 460, .5f);
            return;
        }
        if (r.link != -1) {
            if (plain) {
                text(mid, cy, r.name + "  >", cap, name, b - a - 25, .5f);
            } else {
                text(label, cy, r.name, cap, name, 224);
                text(b - 31, cy, r.value.empty() ? r.help : r.value, 11.5f, value, 223, 1);
                text(b - 15, cy, ">", cap, name, 13, .5f);
            }
            return;
        }

        const bool change = r.horizontal();
        const float vx = b - 190, end = b - 9;
        text(label, cy, r.name, cap, name, vx - label - 12);
        if (change) {
            if (!plain || active) {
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
            button(plain ? end - 16 : b - 93, cy, r.value[0], r.value[0] < 20 ? 17 : 14);
        } else {
            text(plain ? end : b - 93, cy, r.value, cap, value, 165, plain ? 1 : .5f);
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
    const auto& row = menu.list.rows[menu.selected];
    const auto& help = row.help;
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
    for (auto p : prompts()) {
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
    for (int g = 0; g < 3; ++g) {
        const auto& group = groups[g];
        if (group.empty()) continue;
        const float step = sizes[g] / group.size();
        for (size_t i = 0; i < group.size(); ++i) {
            const auto [key, label] = group[i];
            const float x = left + edges[g] + step * i;
            const auto word = tr(label);
            const float icon = key == Style ? 48 : key == Resume ? 39 : 19;
            const float w = std::min(measure(menu_glyphs(word)), step - icon - 7);
            const float cx = x + (step - w - 4) * .5f;
            const float y = 445;
            if (key == Cross || key == Back) button(cx, y, key == Cross ? 16 : 18, 17);
            if (key == Style) {
                button(cx - 12, y, 20, 13);
                button(cx + 12, y, 21, 13);
            }
            if (key == Resume) text(cx, y, "START", 9, ivory, 37, .5f);
            if (key == Choose || key == Change) {
                for (int d : {-1, 1}) {
                    auto p = [&](float a, float b) { return key == Choose ? Point{cx + b, y + d * a} : Point{cx + d * a, y + b}; };
                    triangle(vertex(p(8, 0), ivory), vertex(p(2, -4), ivory), vertex(p(2, 4), ivory));
                }
            }
            text(cx + icon / 2 + 4, y, word, 11, gold, w);
            hit_button(x, 432, step, 26, key == Cross ? 0x40 : key == Back ? 0x10 : key == Resume ? 0x800 : 0);
        }
    }
}
} // namespace rac3::host::options
