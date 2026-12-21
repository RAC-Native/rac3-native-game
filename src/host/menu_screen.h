#pragma once

// orig: (none) Extended menus. Emit a dedicated GS display list.
// Only the game thread touches the list or font table.
#include <enhance/graphics.h>
#include <enhance/page_text.h>
#include <game/ovl/menu_snapshot.h>
#include <host/menu_mouse.h>
#include <host/menu_exit.h>
#include <runtime/gs/gs_emu.h>

#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace rac3 {
namespace host::options {

using Colour = uint32_t;
constexpr Colour gold = 0xffce70, ivory = 0xfff1bc, amber = 0xe9aa50, copper = 0xb57429;
constexpr Colour dim = 0x805023, ink = 0x100d0b, dark = 0x2a180b;

struct Point {
    float x, y;
};

struct Glyph {
    unsigned u, v, w, h, top;
    explicit Glyph(uint64_t m) : u((m >> 16) & 511), v((m >> 32) & 511), w((m >> 55) & 63), h((m >> 49) & 63), top((m >> 41) & 255) {}
    uint64_t clamp() const { return 0xau | (u << 4) | ((u + w - 1) << 14) | (uint64_t(v) << 24) | (uint64_t(v + h - 1) << 34); }
};

} // namespace host::options

// The boot font is common to the title and every level. Read it once, on
// the game thread, when the first menu is published. Glyphs sharing an
// indexed texture use different palettes. Put the pad sheet in the lower
// half so a single immutable GS snapshot can carry both sheets.
struct MenuFont {
    std::array<uint64_t, 0xbe> metrics{};
    std::shared_ptr<const gs::TexImage> image;
    // Modal boxes use the small font. Its CLAMP rectangles identify
    // individual glyphs, even when the GS texture moves in VRAM.
    std::unordered_map<uint64_t, unsigned char> small;
    MenuFont() {
        constexpr uint32_t table = 0x143e40, bank = 0x144440;
        auto tex = std::make_shared<gs::TexImage>();
        tex->id = 1ull << 63; // outside the replica's sequential texture ids
        tex->w = tex->h = 256;
        tex->px.resize(256 * 256);
        for (unsigned i = 16; i < metrics.size(); ++i) {
            const uint32_t entry = 0x14a244 + 8 * i;
            const uint64_t word = ee_read<uint32_t>(entry) | (uint64_t(ee_read<uint32_t>(entry + 4)) << 32);
            const host::options::Glyph glyph(word);
            if ((word & 65535) < 12 && glyph.w && glyph.h) {
                const auto pad = ee_read<uint8_t>(0x14a850 + 2 * (word & 65535));
                small.emplace(glyph.clamp() | (uint64_t(pad) << 63), i);
            }
            uint32_t at = table + 4 + 8 * i;
            uint64_t m = ee_read<uint32_t>(at) | (uint64_t(ee_read<uint32_t>(at + 4)) << 32);
            const unsigned slot = m & 0xffff;
            if (slot >= 12) continue;
            const auto sheet = ee_read<uint8_t>(bank + 0x10 + 2 * slot);
            const auto palette = ee_read<uint8_t>(bank + 0x11 + 2 * slot);
            if (sheet > 1 || palette >= 12) continue;
            const auto pixels = bank + ee_read<uint32_t>(bank + 0xd0 + 4 * sheet);
            const auto colours = bank + ee_read<uint32_t>(bank + 0x90 + 4 * palette);
            const host::options::Glyph g(m);
            if (g.u + g.w > (sheet ? 64 : 256) || g.v + g.h > (sheet ? 64 : 128)) continue;
            for (unsigned y = g.v; y < g.v + g.h; ++y) {
                for (unsigned x = g.u; x < g.u + g.w; ++x) {
                    unsigned index;
                    if (sheet) {
                        // PSMT8, CSM1: swap palette bits 3 and 4.
                        const unsigned n = ee_read<uint8_t>(pixels + y * 64 + x);
                        index = (n & 0xe7) | ((n & 8) << 1) | ((n & 16) >> 1);
                    } else {
                        index = (ee_read<uint8_t>(pixels + y * 128 + x / 2) >> (4 * (x & 1))) & 15;
                    }
                    tex->px[(y + 128 * sheet) * 256 + x] = ee_read<uint32_t>(colours + 4 * index);
                }
            }
            metrics[i] = m + (uint64_t(128 * sheet) << 32);
        }
        image = std::move(tex);
    }
};

namespace host::options {
inline std::unique_ptr<MenuFrame> take() {
    auto m = menu_take(enhance::graphics().hd_menus);
    menu_exit.append(m.get());
    if (m) {
        static const MenuFont font;
        m->font = &font;
    }
    return m;
}

class Screen {
    const MenuFrame& menu;
    std::vector<gs::Primitive>& out;
    // What the mouse can point at, as it is drawn (menu_mouse.h): published when the screen is done
    menu_mouse::Screen hits;
    uint32_t page_id = 0;
    void hit_row(float x, float y, float w, float h, int group, int index, uint32_t action = 0) {
        rac::ui::Item it;
        it.owner = page_id;
        it.index = group << menu_mouse::kGroupShift | index;
        it.box = {x, y, w, h};
        it.action = action;
        hits.items.push_back(it);
    }
    void hit_button(float x, float y, float w, float h, uint16_t buttons) {
        if (!buttons) return;
        rac::ui::Item it;
        it.kind = rac::ui::Item::Kind::kButton;
        it.owner = page_id;
        it.index = 2 << menu_mouse::kGroupShift | int(hits.items.size() & 255);
        it.box = {x, y, w, h};
        it.action = buttons;
        hits.items.push_back(it);
    }
    // The pad's glyph a prompt starts with (the font's 0x10..0x17): the buttons it stands for (libpad's bits)
    static uint16_t glyph_buttons(const std::string& codes) {
        for (unsigned char c : codes) {
            if (c == ' ') continue;
            constexpr uint16_t bits[] = {0x0040, 0x0020, 0x0010, 0x0080, 0x0004, 0x0008, 0x0001, 0x0002};  // X O /\ [] L1 R1 L2 R2
            return c >= 0x10 && c <= 0x17 ? bits[c - 0x10] : 0;
        }
        return 0;
    }
    gs::DrawState flat;
    static constexpr float height = 480;
    float width, sx, sy, left, right;
    std::string tr(const std::string& s) const { return enhance::page_text_in(s, menu.language); }

    gs::Vertex vertex(Point p, Colour c) const {
        gs::Vertex v;
        v.x = p.x * sx;
        v.y = p.y * sy;
        v.r = c >> 16;
        v.g = c >> 8;
        v.b = c;
        v.a = 128;
        return v;
    }

    void triangle(gs::Vertex a, gs::Vertex b, gs::Vertex c) {
        auto& p = out.emplace_back();
        p.wide = true;
        p.type = 3;
        p.st = flat;
        p.v.push_back(a);
        p.v.push_back(b);
        p.v.push_back(c);
    }

    void quad(Point a, Point b, Point c, Point d, Colour top, Colour bottom) {
        auto A = vertex(a, top), B = vertex(b, top), C = vertex(c, bottom), D = vertex(d, bottom);
        triangle(A, B, C);
        triangle(C, B, D);
    }

    // The paused game dimmed under the window (no backdrop): black at `a` / 128 over the whole screen, blended
    void shade(uint8_t a) {
        const size_t at = out.size();
        rect(0, 0, width, height, 0);
        for (size_t i = at; i < out.size(); ++i) {
            out[i].st.prim |= 0x40;  // ABE
            out[i].st.alpha = 0x44;  // (Cs - Cd) * As + Cd
            for (auto& v : out[i].v) v.a = a;
        }
    }

    void rect(float x, float y, float w, float h, Colour c) { quad({x, y}, {x + w, y}, {x, y + h}, {x + w, y + h}, c, c); }

    void sprite(Glyph g, float x, float y, float w, float h, Colour colour) {
        auto& p = out.emplace_back();
        p.wide = true;
        p.type = 6;
        p.tex = menu.font->image;
        p.st = flat;
        p.st.prim = 0x156; // sprite, texture, alpha, fixed UV
        p.st.alpha = 0x44;
        // TEX0: 256 square, modulate RGBA. Non-page-aligned TBP
        // distinguishes this host texture from a sampled render target.
        p.st.tex0 = 1ull | (4ull << 14) | (8ull << 26) | (8ull << 30) | (1ull << 34);
        p.st.tex1 = 0x60; // linear
        p.st.clamp = g.clamp();
        auto v = vertex({x, y}, colour);
        v.u = g.u;
        v.v = g.v;
        p.v.push_back(v);
        v.x = (x + w) * sx;
        v.y = (y + h) * sy;
        v.u += g.w;
        v.v += g.h;
        p.v.push_back(v);
    }

    float measure(const std::string& codes) const {
        float advance = 0;
        for (unsigned char c : codes) advance += Glyph(menu.font->metrics[c]).w + 1;
        return std::max(1.f, advance - 1);
    }

    // Width is in actual atlas advances. Fit on one axis only, retaining
    // cap height, baseline, accents and the whole string even in 4:3.
    void text(float x, float y, const std::string& s, float height, Colour c, float available, float align = 0) {
        glyphs(x, y, menu_glyphs(s), height, c, available, align);
    }
    void glyphs(float x, float y, const std::string& codes, float height, Colour c, float available, float align) {
        const float span = measure(codes), ky = height / 11, kx = std::min(ky * .90f, available / span);
        x -= span * kx * align;
        for (unsigned char ch : codes) {
            const Glyph g(menu.font->metrics[ch]);
            const bool key = ch < 32;
            if (g.h) {
                const float gy = key ? y - g.h * ky * .5f : y + ((g.top - 12.f) * .25f - 5.5f) * ky;
                if (!key && c != dark) sprite(g, x + 1, gy + 1.4f, g.w * kx, g.h * ky, 0x090605);
                sprite(g, x, gy, g.w * kx, g.h * ky, key ? 0xc0c0c0 : c);
            }
            x += (g.w + 1) * kx;
        }
    }

    void button(float x, float y, int code, float h) {
        const Glyph g(menu.font->metrics[code]);
        const float w = h * g.w / std::max(1u, g.h);
        sprite(g, x - w * .5f, y - h * .5f, w, h, 0xc0c0c0);
    }

    enum Key { Choose, Change, Cross, Style, Adjust, Back, Resume };
    struct Prompt {
        Key key;
        const char* label;
    };
    std::vector<Prompt> prompts() const;
    void list(const std::vector<gs::Primitive>& source);
    void metal(const std::vector<gs::Primitive>& source, bool native);
    void list_tabs();
    void list_rows();
    void list_hint();
    void list_bar();
    bool dialog(const std::vector<gs::Primitive>& source);
    void slots(const std::vector<gs::Primitive>& source);
    void native_bar(bool draw);

  public:
    Screen(const MenuFrame& m, std::vector<gs::Primitive>& p, float winW, float winH, float fbw, float fbh, uint64_t frame)
        : menu(m), out(p) {
        // A 512 x 416 GS frame maps to 640 x 480 in display space.
        // On wide screens the game fills the sides of the window.
        width = std::max(640.f, height * winW / winH);
        sx = fbw / width;
        sy = fbh / height;
        left = width * .5f - 320;
        right = left + 640;
        flat.prim = 0xb; // Gouraud triangles
        flat.frame = frame;
        flat.zbuf = 1ull << 32;
        flat.scissor = (uint64_t(fbw - 1) << 16) | (uint64_t(fbh - 1) << 48);
        flat.colclamp = 1;
        // (the page's identity for the mouse: a new page drops what it was doing)
        uint32_t h = 2166136261u;
        auto mix = [&h](uint32_t v) { h = (h ^ v) * 16777619u; };
        mix(uint32_t(menu.page));
        mix(uint32_t(menu.section));
        mix(menu.root | menu.front << 1 | menu.confirming << 2);
        mix(uint32_t(menu.list.rows.size()));
        for (unsigned char c : menu.title) mix(c);
        page_id = h | 1;
    }
    void draw(const std::vector<gs::Primitive>& source) {
        draw_page(source);
        hits.canvas_w = width;
        hits.canvas_h = height;
        hits.chosen[0] = hits.affirmative ? (menu_mouse::yes_selected(page_id) ? 0 : 1) : menu.selected;
        hits.chosen[1] = menu.list.tab;
        if (hits.items.empty() || hits.items.front().owner != page_id) {  // (the page's identity even with nothing to point at)
            rac::ui::Item none;
            none.kind = rac::ui::Item::Kind::kButton;
            none.owner = page_id;
            none.index = 3 << menu_mouse::kGroupShift;
            hits.items.insert(hits.items.begin(), none);
        }
        menu_mouse::publish(std::move(hits));
    }
    void draw_page(const std::vector<gs::Primitive>& source) {
        shade(56);
        if (dialog(source)) return;
        if (menu.page == MenuPage::Game) {
            metal(source, true);
            native_bar(false);
        } else if (menu.page == MenuPage::Slots) {
            metal(source, false);
            slots(source);
            native_bar(true);
        } else {
            list(source);
        }
    }
};

inline std::vector<Screen::Prompt> Screen::prompts() const {
    const auto& row = menu.list.rows[menu.selected];
    const bool closing = (menu.root || menu.page == MenuPage::Hub) && row.type == RowType::Controller;
    std::vector<Prompt> prompts;
    if (menu.list.rows.size() > (menu.list.tab >= 0 ? 2u : 1u)) prompts.push_back({Choose, "Select"});
    if (row.horizontal()) prompts.push_back({Change, "Change"});
    if (row.cross()) {
        const char* toggle = row.value == tr("On") ? "Disable" : row.value == tr("Off") ? "Enable" : "Toggle";
        const char* action = closing ? "Confirm" : menu.page == MenuPage::Camera || menu.page == MenuPage::AudioVideo ? "Toggle"
                             : row.link != -1                                                   ? "Open"
                             : row.type == RowType::Action                                      ? "Assign"
                             : row.type == RowType::Reset  ? (menu.confirming ? "Confirm" : "Reset")
                             : row.type == RowType::Toggle ? toggle
                                                           : "Select";
        prompts.push_back({Cross, action});
    }
    if (menu.list.tab >= 0) prompts.push_back({Style, "Style"});
    if (menu.front && menu.root) prompts.push_back({Adjust, "Adjust screen"});
    if (closing || menu.page != MenuPage::Hub || !menu.front) prompts.push_back({Back, closing || menu.confirming ? "Cancel" : "Back"});
    if (!menu.front) prompts.push_back({Resume, "Resume"});
    return prompts;
}

inline bool Screen::dialog(const std::vector<gs::Primitive>& source) {
    auto begin = std::find_if(source.begin(), source.end(),
                              [](const auto& p) { return p.st.prim == 0x144 && p.v.size() == 3 && p.v[0].z == 0xfffff0; });
    if (begin == source.end()) return false;
    std::string body;
    std::vector<std::string> actions;
    float lastX = 0, lastY = 0;
    for (auto it = begin; it != source.end(); ++it) {
        const auto& p = *it;
        if (p.st.prim != 0x154 || p.v.size() != 3) continue;
        const auto& a = p.v[0];
        const auto& b = p.v[1];
        if (a.u >= b.u || a.r < 25) continue; // second triangle or shadow
        const bool pad = ((p.st.tex0 >> 26) & 15) == 6;
        const auto g = menu.font->small.find(p.st.clamp | (uint64_t(pad) << 63));
        if (g == menu.font->small.end()) continue;
        unsigned char ch = g->second;
        if (ch < 32 && (a.y > lastY + 7 || a.x - lastX > 16 || body.empty())) actions.emplace_back();
        auto& line = actions.empty() ? body : actions.back();
        if (!line.empty() && (a.x - lastX > 2 || a.x < lastX - 4 || a.y > lastY + 9) && ch != '.' && ch != ',' && ch != '?')
            line += ' ';
        line += char(ch);
        lastX = b.x;
        lastY = a.y;
    }
    if (body.empty() && actions.empty()) return false;


    auto title = menu.title;
    if (menu.page == MenuPage::Options && menu.root)
        title = menu.front ? tr("Adjust screen") : menu.list.rows[menu.selected].name;
    if (menu.page == MenuPage::Game && menu_glyphs(title) == menu_glyphs(tr("OPTIONS")))
        title = tr(menu.front ? "Adjust screen" : "Quit Game");
    metal(source, false);
    const float mid = width * .5f, span = 470;
    text(mid, 34, title, 14, gold, 304, .5f);
    // Reflow whole words into the available width. Keep the final prompt
    // and its controls separate even in a narrow German dialog.
    std::vector<std::string> lines;
    for (size_t start = 0; start < body.size();) {
        auto end = body.find(' ', start);
        if (end == std::string::npos) end = body.size();
        auto word = body.substr(start, end - start);
        if (lines.empty() || measure(lines.back() + " " + word) * 1.32f > span)
            lines.push_back(word);
        else
            lines.back() += " " + word;
        start = end + 1;
    }
    const float pitch = std::min(29.f, 208.f / std::max(1, int(lines.size())));
    float y = 206 - (float(lines.size()) - 1) * pitch * .5f;
    for (const auto& line : lines) {
        glyphs(mid, y, line, pitch * .58f, ivory, span, .5f);
        y += pitch;
    }

    // Map the confirmation to the actual button pair published by this overlay.
    // Leave one-button notices and prompts with other actions alone.
    if (actions.size() == 2 && glyph_buttons(actions[1]) == 0x10) {
        const auto yes = glyph_buttons(actions[0]);
        if (yes == 0x20 || yes == 0x80 || yes == 0x40) {
            for (unsigned char c : body) page_id = (page_id ^ c) * 16777619u;
            page_id |= 1;
            hits.affirmative = yes;

            constexpr float step = 194;
            for (int i = 0; i < 2; ++i) {
                const float x = mid - step + i * step;
                const bool active = menu_mouse::yes_selected(page_id) == (i == 0);
                rect(x + 2, 315, step - 4, 38, active ? gold : copper);
                rect(x + 4, 317, step - 8, 34, active ? 0x9b500a : dark);
                text(x + step * .5f, 334, tr(i ? "No" : "Yes"), 14, active ? ivory : gold, step - 20, .5f);
                hit_row(x + 2, 315, step - 4, 38, 0, i);
            }
            button(mid - 157, 445, 16, 16);
            text(mid - 140, 445, tr("Confirm"), 11, gold, 120);
            hit_button(mid - 174, 430, 154, 30, 0x40);
            button(mid + 34, 445, 18, 16);
            text(mid + 51, 445, tr("Cancel"), 11, gold, 120);
            hit_button(mid + 18, 430, 154, 30, 0x10);
            return true;
        }
    }
    const float step = 550.f / std::max(1, int(actions.size()));
    for (size_t i = 0; i < actions.size(); ++i) {
        const float x = left + 45 + i * step;
        glyphs(x + step * .5f, 445, actions[i], 12, ivory, step - 16, .5f);
        hit_button(x, 430, step, 30, glyph_buttons(actions[i]));
    }
    return true;
}

inline void Screen::slots(const std::vector<gs::Primitive>& source) {
    text(width * .5f, 34, menu.title, 14, gold, 304, .5f);
    text(left + 93, 34, menu.path, 10, ivory, 115, .5f);
    text(right - 93, 34, "0" + std::to_string(menu.selected + 1) + " / 04", 12, ivory, 104, .5f);
    const float x = left + 61, w = 514;
    constexpr float preview = 208;
    for (int i = 0; i < 4; ++i) {
        const auto& row = menu.list.rows[i];
        const float y = 69 + i * 84, cy = y + 41;
        const bool active = i == menu.selected;
        const Colour fg = active ? ivory : gold;
        if (active) {
            rect(x, y, w, 82, gold);
            rect(x, y + 2, w, 78, 0x9b500a);
            rect(x, y + 2, 5, 78, ivory);
        } else rect(x, y + 81, w, 1, dim);
        hit_row(x, y, w, 82, 0, i);
        text(x + 24, cy, "0" + std::to_string(i + 1), 14, fg, 30, .5f);
        const float a = x + 47, b = a + preview + 16;
        if (!row.value.empty()) {
            rect(a - 2, cy - 28, preview + 4, 56, dark);
            // Keep only the live save thumbnail, never the blank-slot skin.
            for (const auto& p : source) {
                if (p.st.prim != 0x154 || p.v.size() != 3 || p.v[0].r != 128 || !p.tex) continue;
                if (std::abs(p.v[0].y - (61 + i * 76)) > 5 && std::abs(p.v[0].y - (125 + i * 76)) > 5) continue;
                if (std::abs(p.v[0].x - p.v[1].x) < 220 && std::abs(p.v[0].x - p.v[2].x) < 220) continue;
                auto& q = out.emplace_back(p);
                q.wide = true;
                q.st.scissor = flat.scissor;
                q.st.frame = flat.frame;
                for (auto& v : q.v) {
                    v.x = (a + (v.x < 160 ? 0 : preview)) * sx;
                    v.y = (cy + (v.y < 95 + i * 76 ? -26 : 26)) * sy;
                }
            }

        }
        const float span = x + w - b - 14;
        text(row.value.empty() ? x + w / 2 : b, row.value.empty() ? cy : cy - 14, row.name, 14, fg, span, row.value.empty() ? .5f : 0);
        if (!row.value.empty()) {
            text(b, cy + 14, row.value, 11, fg, span * .65f);
            text(b + span, cy + 14, row.help, 11, fg, span * .31f, 1);
        }
    }
}

inline void Screen::native_bar(bool draw) {
    const int count = int(menu.prompts.size());
    const float step = 580.f / std::max(1, count);
    for (int i = 0; i < count; ++i) {
        const float x = left + 30 + i * step;
        if (draw) text(x + step * .5f, 445, menu.prompts[i], 12, ivory, step - 16, .5f);
        hit_button(x, 430, step, 30, glyph_buttons(menu_glyphs(menu.prompts[i])));
    }
}
} // namespace host::options
} // namespace rac3

#include <host/menu_list.h>
