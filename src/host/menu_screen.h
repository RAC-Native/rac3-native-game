#pragma once

// orig: (none) Full-screen menus. Emit a dedicated GS display list.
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
#include <cstdlib>
#include <initializer_list>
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
        m->hud = enhance::graphics().hud;
        static const MenuFont font;
        m->font = &font;
    }
    return m;
}

enum class Icon {
    Save,
    Load,
    Pad,
    Av,
    Display,
    Cube,
    Speaker,
    Globe,
    Sliders,
    Exit,
    Aim,
    Camera,
    Buttons,
    Mouse,
    Pulse,
    Eye,
    Person,
    Strafe,
    Modern,
    Expand,
    Stick,
    Dpad,
    Play,
    Previous,
    Next,
    Key,
    Missions,
    Weapon,
    Bag,
    Tools,
    Help,
    Star
};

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
    // 1280 x 720 logical pixels. The drawing grid uses typographic points
    // (three points to four pixels). Width follows the physical output.
    static constexpr float canvasH = 720, point = 4.f / 3.f;
    float width, sx, sy, left, right;
    float height = canvasH / point;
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
        rect(0, 0, width, canvasH / point, 0);
        for (size_t i = at; i < out.size(); ++i) {
            out[i].st.prim |= 0x40;  // ABE
            out[i].st.alpha = 0x44;  // (Cs - Cd) * As + Cd
            for (auto& v : out[i].v) v.a = a;
        }
    }

    void rect(float x, float y, float w, float h, Colour c) { quad({x, y}, {x + w, y}, {x, y + h}, {x + w, y + h}, c, c); }

    void line(Point a, Point b, float weight, Colour c) {
        float dx = b.x - a.x, dy = b.y - a.y;
        float k = weight * 0.5f / std::max(0.01f, std::hypot(dx, dy));
        float x = dy * k, y = -dx * k;
        quad({a.x + x, a.y + y}, {b.x + x, b.y + y}, {a.x - x, a.y - y}, {b.x - x, b.y - y}, c, c);
    }

    void path(std::initializer_list<Point> points, float weight, Colour c) {
        for (auto i = points.begin() + 1; i != points.end(); ++i) line(i[-1], *i, weight, c);
    }

    void ring(float x, float y, float radius, float weight, Colour c, int steps = 24) {
        Point last{x + radius, y};
        for (int i = 1; i <= steps; ++i) {
            const float a = i * (6.2831853f / steps);
            Point next{x + std::cos(a) * radius, y + std::sin(a) * radius};
            line(last, next, weight, c);
            last = next;
        }
    }

    void box(float x, float y, float w, float h, float cut, Colour a, Colour b, Colour c) {
        cut = std::min({cut, w * .5f, h * .5f});
        const float r = x + w, end = y + h;
        quad({x + cut, y}, {r - cut, y}, {x, y + cut}, {r, y + cut}, a, b);
        quad({x, y + cut}, {r, y + cut}, {x, end - cut}, {r, end - cut}, b, c);
        quad({x, end - cut}, {r, end - cut}, {x + cut, end}, {r - cut, end}, c, c);
    }

    void frame(float y, float h, Colour top, Colour bottom) {
        const float l = left, w = right - left;
        box(l - 4, y - 4, w + 8, h + 9, 14, ink, ink, ink);
        box(l, y, w, h, 11, ivory, copper, 0x793f0e);
        box(l + 2, y + 2, w - 4, h - 4, 10, dark, ink, ink);
        box(l + 4, y + 4, w - 8, h - 8, 9, gold, dim, copper);
        box(l + 5, y + 5, w - 10, h - 10, 8, top, top, bottom);
    }

    void slats(float x, float y, int n, float h, Colour c, float gap = 6) {
        for (int i = 0; i < n; ++i, x += gap) line({x, y}, {x + h * .48f, y - h}, gap * .55f, c);
    }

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

    void icon(Icon kind, float x, float y, float r, Colour c);
    void background();
    void header(std::string title = {}, bool position = true);
    bool dialog(const std::vector<gs::Primitive>& source);
    void slots(const std::vector<gs::Primitive>& source);
    void native_bar();
    void content(const std::vector<gs::Primitive>& source);
    void rows();
    void tabs();
    void footer();

    // The test pair shares both the live frame and the input model.
    void pause_list(const std::vector<gs::Primitive>& source);
    void metal(const std::vector<gs::Primitive>& source, bool plain);
    void list_bar();
    void list_hint();
    void list_tabs(bool plain);
    void list_rows(bool plain);

    enum Key { Choose, Change, Cross, Style, Adjust, Back, Resume };
    struct Prompt {
        Key key;
        const char* label;
    };
    std::vector<Prompt> prompts() const;

  public:
    bool backdrop = true;  // (prototype) the full-screen backdrop; off: the game's own frame under the window
    Screen(const MenuFrame& m, std::vector<gs::Primitive>& p, float winW, float winH, float fbw, float fbh, uint64_t frame)
        : menu(m), out(p) {
        // Fit the height on 4:3 and wide screens alike. Only the interactive
        // area obeys the HUD span. Rails and instruments reach the edges.
        width = std::max(640.f, height * winW / winH);
        sx = fbw / width;
        sy = fbh / height;
        auto aspect = enhance::kHudAspects[std::clamp(menu.hud, 0, int(enhance::kHudFit))];
        left = std::max(42.f, (width - .892f * std::min(width, height * std::max(4.f / 3, aspect))) * .5f);
        right = width - left;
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
        if (backdrop) background();
        else shade(56);
        if (dialog(source)) return;
        if (!menu.front && !menu.list.rows.empty() && (menu.page == MenuPage::Hub || (menu.page == MenuPage::Options &&
            (menu.root || menu.section == Section::Controls || menu.section == Section::Style || menu.section == Section::Buttons)))) {
            pause_list(source);
            return;
        }
        if (menu.page == MenuPage::Game) {
            content(source);
            return;
        }
        header();
        if (menu.page == MenuPage::Slots) {
            slots(source);
            native_bar();
            return;
        }
        rows();
        footer();
    }
};

// Original line icons on a 30-unit grid.
inline void Screen::icon(Icon kind, float x, float y, float r, Colour c) {
    const float k = r / 15;
    auto stroke = [&](std::initializer_list<Point> ps) {
        auto at = [&](Point p) { return Point{x + p.x * k, y + p.y * k}; };
        for (auto i = ps.begin() + 1; i != ps.end(); ++i) line(at(i[-1]), at(*i), 2.35f * k, c);
    };
    switch (kind) {
    case Icon::Save:
        stroke({{-12, -12}, {8, -12}, {13, -7}, {13, 12}, {-12, 12}, {-12, -12}});
        stroke({{-7, -12}, {-7, -3}, {6, -3}, {6, -12}});
        stroke({{-7, 12}, {-7, 3}, {7, 3}, {7, 12}});
        stroke({{2, -9}, {2, -6}});
        break;
    case Icon::Load:
        stroke({{-11, 0}, {-9, -6}, {-4, -10}, {4, -11}, {10, -6}, {12, 1}, {9, 8}, {3, 11}, {-4, 10}, {-8, 7}});
        stroke({{-16, -5}, {-11, 1}, {-5, -5}});
        stroke({{1, -6}, {1, 1}, {6, 4}});
        break;
    case Icon::Pad:
        stroke({{-14, 8},
                {-11, -7},
                {-7, -10},
                {7, -10},
                {11, -7},
                {14, 8},
                {12, 11},
                {9, 11},
                {4, 5},
                {-4, 5},
                {-9, 11},
                {-12, 11},
                {-14, 8}});
        stroke({{-10, -3}, {-4, -3}});
        stroke({{-7, -6}, {-7, 0}});
        stroke({{4, -2}, {6, -2}});
        stroke({{7, -5}, {9, -5}});
        break;
    case Icon::Av:
        stroke({{-13, -9}, {13, -9}, {13, 6}, {6, 6}});
        stroke({{-13, -5}, {13, -5}});
        stroke({{-13, 0}, {-6, 0}});
        stroke({{-3, 12}, {-3, 0}, {9, 7}, {3, 8}, {1, 13}});
        break;
    case Icon::Display:
        stroke({{-13, -10}, {13, -10}, {13, 7}, {-13, 7}, {-13, -10}});
        stroke({{0, 7}, {0, 12}});
        stroke({{-8, 12}, {8, 12}});
        stroke({{-9, -6}, {4, -6}});
        break;
    case Icon::Cube:
        stroke({{0, -14}, {13, -7}, {13, 7}, {0, 14}, {-13, 7}, {-13, -7}, {0, -14}});
        stroke({{-13, -7}, {0, 0}, {13, -7}});
        stroke({{0, 0}, {0, 14}});
        stroke({{-7, -10}, {6, -4}, {6, 3}});
        break;
    case Icon::Speaker:
        stroke({{-13, -5}, {-7, -5}, {1, -12}, {1, 12}, {-7, 5}, {-13, 5}, {-13, -5}});
        stroke({{6, -6}, {9, 0}, {6, 6}});
        stroke({{10, -10}, {14, -4}, {14, 4}, {10, 10}});
        break;
    case Icon::Globe:
        ring(x, y, r * .88f, 2 * k, c);
        stroke({{-13, 0}, {13, 0}});
        stroke({{0, -13}, {-6, 0}, {0, 13}, {6, 0}, {0, -13}});
        stroke({{-10, -8}, {10, -8}});
        stroke({{-10, 8}, {10, 8}});
        break;
    case Icon::Sliders:
        for (float j : {-8, 0, 8}) stroke({{-13, j}, {13, j}});
        stroke({{-6, -11}, {-6, -5}});
        stroke({{6, -3}, {6, 3}});
        stroke({{-3, 5}, {-3, 11}});
        break;
    case Icon::Exit:
        stroke({{2, -12}, {-11, -12}, {-11, 12}, {2, 12}});
        stroke({{-3, 0}, {14, 0}});
        stroke({{8, -6}, {14, 0}, {8, 6}});
        break;
    case Icon::Aim:
        ring(x, y, 11 * k, 2 * k, c);
        stroke({{-15, 0}, {-6, 0}});
        stroke({{6, 0}, {15, 0}});
        stroke({{0, -15}, {0, -6}});
        stroke({{0, 6}, {0, 15}});
        stroke({{-1, 0}, {1, 0}});
        break;
    case Icon::Camera:
        stroke({{-13, -9}, {5, -9}, {5, 9}, {-13, 9}, {-13, -9}});
        stroke({{5, -4}, {13, -9}, {13, 9}, {5, 4}});
        break;
    case Icon::Buttons:
        for (Point p : {Point{-9, 0}, {9, 0}, {0, -9}, {0, 9}})
            stroke({{p.x, p.y - 5}, {p.x + 5, p.y}, {p.x, p.y + 5}, {p.x - 5, p.y}, {p.x, p.y - 5}});
        break;
    case Icon::Mouse:
        stroke({{-9, -4}, {-7, -10}, {-3, -13}, {3, -13}, {7, -10}, {9, -4}, {9, 5}, {6, 11}, {0, 13}, {-6, 11}, {-9, 5}, {-9, -4}});
        stroke({{0, -13}, {0, -2}});
        stroke({{-9, -2}, {9, -2}});
        break;
    case Icon::Pulse:
        stroke({{-15, 0}, {-10, 0}, {-7, -8}, {-3, 11}, {2, -12}, {6, 7}, {9, 0}, {15, 0}});
        break;
    case Icon::Eye:
        stroke({{-16, 0}, {-8, -7}, {0, -9}, {8, -7}, {16, 0}, {8, 7}, {0, 9}, {-8, 7}, {-16, 0}});
        ring(x, y, k * 3, 5 * k, c);
        break;
    case Icon::Person:
        ring(x, y - 4 * k, k * 4, 2.6f * k, c);
        stroke({{-10, 10}, {-6, 4}, {0, 2}, {6, 4}, {10, 10}, {-10, 10}});
        break;
    case Icon::Strafe:
        icon(Icon::Aim, x, y, r * .8f, c);
        stroke({{-13, -5}, {-18, 0}, {-13, 5}});
        stroke({{13, -5}, {18, 0}, {13, 5}});
        break;
    case Icon::Modern:
        icon(Icon::Person, x - 6 * k, y + 3 * k, r * .85f, c);
        icon(Icon::Aim, x + 7 * k, y - 3 * k, r * .65f, c);
        break;
    case Icon::Expand:
        for (float a : {-1.f, 1.f})
            for (float b : {-1.f, 1.f}) {
                stroke({{a * 4, b * 11}, {a * 12, b * 11}, {a * 12, b * 3}});
                stroke({{a * 12, b * 11}, {a * 3, b * 2}});
            }
        break;
    case Icon::Dpad:
        stroke({{-4, -13},
                {4, -13},
                {4, -4},
                {13, -4},
                {13, 4},
                {4, 4},
                {4, 13},
                {-4, 13},
                {-4, 4},
                {-13, 4},
                {-13, -4},
                {-4, -4},
                {-4, -13}});
        break;
    case Icon::Stick:
        ring(x, y - 6 * k, 6 * k, 2.4f * k, c);
        stroke({{0, 0}, {0, 8}});
        stroke({{-5, 4}, {-11, 6}, {-11, 10}, {0, 13}, {11, 10}, {11, 6}, {5, 4}});
        break;
    case Icon::Play:
        stroke({{-9, -11}, {12, 0}, {-9, 11}, {-9, -11}});
        break;
    case Icon::Next:
    case Icon::Previous:
        for (float d : {-6.f, 6.f}) {
            float a = kind == Icon::Next ? 5 : -5;
            stroke({{d - a, -9}, {d + a, 0}, {d - a, 9}});
        }
        break;
    case Icon::Missions:
        stroke({{-12, 13}, {-12, -12}, {-3, -12}, {3, -8}, {13, -8}, {13, 4}, {3, 4}, {-3, 0}, {-12, 0}});
        break;
    case Icon::Weapon:
        stroke({{-12, -9},
                {3, -9},
                {6, -6},
                {14, -6},
                {14, 0},
                {4, 0},
                {1, 4},
                {-5, 4},
                {-7, 12},
                {-14, 12},
                {-10, 0},
                {-12, -2},
                {-12, -9}});
        stroke({{-6, 4}, {-4, -2}, {2, -2}});
        break;
    case Icon::Bag:
        stroke({{-12, 12}, {-12, -5}, {-8, -9}, {8, -9}, {12, -5}, {12, 12}, {-12, 12}});
        stroke({{-5, -9}, {-5, -13}, {5, -13}, {5, -9}});
        stroke({{-7, 11}, {-7, 2}, {7, 2}, {7, 11}});
        stroke({{-6, -4}, {6, -4}});
        break;
    case Icon::Tools:
        stroke({{12, -7},
                {11, -1},
                {6, 3},
                {3, 3},
                {-7, 13},
                {-13, 7},
                {-3, -3},
                {-3, -7},
                {1, -11},
                {7, -12},
                {2, -7},
                {7, -2},
                {12, -7}});
        break;
    case Icon::Help:
        ring(x, y, r * .92f, k * 2, c);
        stroke({{-5, -4}, {-3, -7}, {3, -7}, {5, -4}, {5, -2}, {0, 2}, {0, 4}});
        stroke({{0, 6}, {0, 9}});
        break;
    case Icon::Star:
        stroke({{0, -14}, {4, -5}, {14, -4}, {7, 3}, {9, 13}, {0, 8}, {-9, 13}, {-7, 3}, {-14, -4}, {-4, -5}, {0, -14}});
        break;
    case Icon::Key:
        stroke({{-12, -9}, {12, -9}, {12, 9}, {-12, 9}, {-12, -9}});
        stroke({{-7, -4}, {-7, 3}, {7, 3}, {7, -4}});
        break;
    }
}

inline void Screen::background() {
    box(0, 0, width, 540, 0, 0x0d1b25, 0x173741, 0x080f19);
    for (int i = 0; i < 180; ++i) rect(0, i * 3, width, .6f, 0x0e1e27);
    for (int side : {-1, 1}) {
        auto X = [&](float x) { return side == -1 ? x : width - x; };
        auto Y = [](float y, int flip) { return flip ? 540 - y : y; };
        // Only the inward half of each instrument is visible.
        for (int i = 0; i < 5; ++i) {
            float radius = 154 + i * 28;
            Point last{X(0), 270 - radius};
            for (int j = 1; j <= 60; ++j) {
                float a = j * (3.14159265f / 60);
                Point next{X(radius * std::sin(a)), 270 - radius * std::cos(a)};
                line(last, next, .8f, 0x885729);
                last = next;
            }
        }
        for (int i = -42; i <= 42; ++i) {
            float a = i * .0374f, cs = std::cos(a), sn = std::sin(a), r = i % 6 ? 218 : 231;
            line({X(cs * 213), 270 + sn * 213}, {X(cs * r), 270 + sn * r}, 1.2f, copper);
        }
        for (int i = -2; i <= 2; ++i) {
            float y = 270 + i * 84;
            path({{X(30), y}, {X(260), y}, {X(288), y - 28}, {X(left), y - 28}}, 1.4f, dim);
            ring(X(260), y, 4, 1.2f, amber);
            slats(X(315) - (side == 1 ? 47 : 0), y - 9, 8, 11, dim);
        }
        box(X(0) - (side == 1 ? 39 : 0), 64, 39, 412, 11, gold, copper, copper);
        box(X(1) - (side == 1 ? 36 : 0), 66, 36, 408, 10, 0x6a3914, 0x41230c, dark);
        path({{X(1), 81},
              {X(19), 81},
              {X(27), 89},
              {X(27), 182},
              {X(17), 192},
              {X(17), 348},
              {X(27), 358},
              {X(27), 451},
              {X(19), 459},
              {X(1), 459}},
             1, amber);
        rect(X(8), 100, 2, 340, dim);
        for (int i = 0; i < 8; ++i) rect(X(10) - (side == 1 ? 9 : 0), 206 + 17 * i, 9, 10, i % 4 ? dim : gold);
        for (int flip : {0, 1}) {
            float end = width * .5f - 145;
            auto at = [&](float x, float y) { return Point{X(x), Y(y, flip)}; };
            quad(at(0, 0), at(width / 2, 0), at(0, 15), at(width / 2, 15), ink, dark);
            line(at(0, 10), at(width / 2, 10), 3, copper);
            line(at(0, 13), at(width / 2, 13), 1, gold);
            quad(at(0, 2), at(end, 2), at(0, 24), at(end - 20, 24), 0xc48430, 0x512807);
            quad(at(0, 24), at(66, 24), at(0, 38), at(52, 38), 0x512807, copper);
            path({at(0, 3), at(end, 3), at(end - 20, 24), at(66, 24), at(52, 38), at(0, 38)}, 1.25f, amber);
            path({at(0, 9), at(55, 9), at(65, 18), at(end - 26, 18)}, 1, gold);
            for (int i = 0; i < 15; ++i) line(at(74 + i * 6, 16), at(78 + i * 6, 8), 3.7f, dark);
            box(X(22) - 7, Y(20, flip) - 7, 14, 14, 4, dark, dark, ink);
            line(at(18, 23), at(26, 17), 2, amber);
        }
    }
}

inline void Screen::header(std::string title, bool position) {
    frame(29, 52, 0xa76523, 0x432006);
    const float mid = width * .5f, w = right - left;
    if (title.empty()) title = menu.title;
    if (title.empty()) title = tr(menu.root ? "OPTIONS" : section_title(menu.section));
    const float tab = std::min(w * .34f, std::max(measure(menu_glyphs(title)) * 1.55f + 44, 154.f));
    box(mid - tab / 2, 24, tab, 62, 13, gold, copper, copper);
    box(mid - tab / 2 + 2, 26, tab - 4, 58, 12, 0x744111, 0x442209, ink);
    text(mid, 55, title, 23, ivory, tab - 30, .5f);
    const float wing = (w - tab) * .5f;
    for (int i : {0, 1}) {
        float a = i ? right : left, sign = i ? -1 : 1;
        auto at = [&](float x, float y) { return Point{a + x * sign, y}; };
        path({at(13, 43), at(wing - 20, 43), at(wing - 10, 55), at(wing - 20, 67), at(13, 67)}, .9f, copper);
        slats(i ? right - 48 : left + 21, 62, 4, 14, gold);
    }
    std::string pathText = menu.path;
    if (menu.page == MenuPage::Options && !menu.root) {
        pathText = tr("OPTIONS") + " >";
        if (menu.section >= Section::Controller) pathText += " " + tr("CONTROLS") + " >";
    }
    if (position && menu.root && !menu.front) {
        button(left + 80, 55, 22, 16);
        button(left + 119, 55, 23, 16);
    }
    text(left + 55, 55, pathText, 13, ivory, wing - 78);
    if (!position) return;
    char pos[32];
    int skip = menu.list.tab >= 0 && menu.list.rows.size() > 1;
    std::snprintf(pos, sizeof pos, "%02d / %02d", menu.selected + 1 - skip, int(menu.list.rows.size()) - skip);
    text(right - 55, 55, pos, 15, ivory, wing - 78, 1);
}

// The modal text and the choices are emitted after the dialog background,
// including when the page that opened it has stopped receiving updates.
// Read just that final text run. No parent page or native box is submitted.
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

    std::string title = menu.title;
    Icon art = Icon::Help;
    if (menu.page == MenuPage::Options && menu.root) {
        if (menu.front) {
            title = tr("Adjust screen");
            art = Icon::Expand;
        } else {
            const auto& row = menu.list.rows[menu.selected];
            title = row.name;
            art = static_cast<Icon>(row.link);
        }
    }
    if (menu.page == MenuPage::Game && menu_glyphs(title) == menu_glyphs(tr("OPTIONS")))
        title = tr(menu.front ? "Adjust screen" : "Quit Game");
    if (menu_glyphs(title) == menu_glyphs(tr("Quit Game"))) art = Icon::Exit;
    if (menu_glyphs(title) == menu_glyphs(tr("Adjust screen"))) art = Icon::Expand;
    if (menu_glyphs(title) == menu_glyphs(tr("Save"))) art = Icon::Save;
    if (menu_glyphs(title) == menu_glyphs(tr("Load"))) art = Icon::Load;
    header(title, false);
    const float mid = width * .5f, span = right - left - 68;
    frame(92, 360, 0x6a390d, 0x2b190e);
    box(left + 13, 105, right - left - 26, 334, 9, dim, dark, ink);
    box(left + 14, 106, right - left - 28, 332, 8, 0x412508, 0x2a190d, 0x170f0b);
    ring(mid, 166, 38, 2, copper);
    ring(mid, 166, 32, 1, dim);
    icon(art, mid, 166, 21, gold);
    for (int d : {-1, 1}) {
        line({mid + d * 38, 166}, {mid + d * span * .42f, 166}, 1, copper);
        ring(mid + d * span * .42f, 166, 3, 2, amber);
    }
    // Reflow whole words into the available width. Keep the final prompt
    // and its controls separate even in a narrow German dialog.
    std::vector<std::string> lines;
    for (size_t start = 0; start < body.size();) {
        auto end = body.find(' ', start);
        if (end == std::string::npos) end = body.size();
        auto word = body.substr(start, end - start);
        if (lines.empty() || measure(lines.back() + " " + word) * 1.32f > std::min(span, 910.f))
            lines.push_back(word);
        else
            lines.back() += " " + word;
        start = end + 1;
    }
    const float pitch = std::min(29.f, 208.f / std::max(1, int(lines.size())));
    float y = 319 - (float(lines.size()) - 1) * pitch * .5f;
    for (const auto& line : lines) {
        glyphs(mid, y, line, pitch * .58f, ivory, span, .5f);
        y += pitch;
    }
    frame(463, 44, 0x653810, 0x341e0d);
    // The title and level overlays use different buttons for Yes.
    // Leave one-button notices and prompts with other actions alone.
    if (actions.size() == 2 && glyph_buttons(actions[1]) == 0x10) {
        const auto yes = glyph_buttons(actions[0]);
        if (yes == 0x20 || yes == 0x80 || yes == 0x40) {
            for (unsigned char c : body) page_id = (page_id ^ c) * 16777619u;
            page_id |= 1;
            hits.affirmative = yes;
            const float step = (right - left - 16) * .5f;
            for (int i = 0; i < 2; ++i) {
                const float x = left + 8 + i * step;
                const bool active = menu_mouse::yes_selected(page_id) == (i == 0);
                box(x + 2, 468, step - 4, 34, 5, active ? ivory : copper, active ? gold : dim, copper);
                box(x + 4, 470, step - 8, 30, 4, active ? 0xffef9c : 0x62380e,
                    active ? 0xffc549 : 0x42240e, active ? 0xea8b11 : ink);
                text(x + step * .5f, 485, tr(i ? "No" : "Yes"), 16, active ? dark : ivory, step - 20, .5f);
                hit_row(x + 2, 468, step - 4, 34, 0, i);
            }
            return true;
        }
    }
    const float step = (right - left - 20) / std::max(1, int(actions.size()));
    for (size_t i = 0; i < actions.size(); ++i) {
        const float x = left + 10 + i * step;
        if (i) rect(x, 472, 1, 26, copper);
        glyphs(x + step * .5f, 485, actions[i], 15, ivory, step - 18, .5f);
        hit_button(x, 466, step, 38, glyph_buttons(actions[i]));
    }
    return true;
}

inline void Screen::slots(const std::vector<gs::Primitive>& source) {
    frame(92, 360, 0x6a390d, 0x2b190e);
    const float x = left + 14, w = right - left - 28;
    const float preview = std::min(w * .39f, 296.f);
    for (int i = 0; i < 4; ++i) {
        const auto& row = menu.list.rows[i];
        const float y = 105 + i * 84, cy = y + 40;
        const bool active = i == menu.selected;
        const Colour fg = active ? dark : ivory;
        box(x, y, w, 80, 8, active ? ivory : copper, active ? gold : dim, active ? gold : dim);
        hit_row(x, y, w, 80, 0, i);
        box(x + 2, y + 2, w - 4, 76, 7, active ? 0xffef9c : 0x754112, active ? 0xffc549 : 0x432808, active ? 0xea8b11 : ink);
        text(x + 28, cy, "0" + std::to_string(i + 1), 17, fg, 38, .5f);
        const float a = x + 52, b = a + preview + 22;
        box(a - 2, y + 6, preview + 4, 68, 6, dim, ink, dark);
        icon(Icon::Save, a + preview * .5f, cy, 18, copper);
        if (!row.value.empty()) {
            // Keep only the live save thumbnail, never the blank-slot skin.
            for (const auto& p : source) {
                if (p.st.prim != 0x154 || p.v.size() != 3 || p.v[0].r != 128 || !p.tex) continue;
                if (std::abs(p.v[0].y - (61 + i * 76)) > 5 && std::abs(p.v[0].y - (125 + i * 76)) > 5) continue;
                if (std::abs(p.v[0].x - p.v[1].x) < 220 && std::abs(p.v[0].x - p.v[2].x) < 220) continue;
                auto& q = out.emplace_back(p);
                q.st.scissor = flat.scissor;
                q.st.frame = flat.frame;
                for (auto& v : q.v) {
                    v.x = (a + (v.x < 160 ? 0 : preview)) * sx;
                    v.y = (cy + (v.y < 95 + i * 76 ? -31 : 31)) * sy;
                }
            }
        }
        const float span = x + w - b - 26;
        text(b, row.value.empty() ? cy : cy - 13, row.name, 18, fg, span);
        if (!row.value.empty()) {
            text(b, cy + 14, row.value, 14, fg, span * .67f);
            text(x + w - 46, cy + 14, row.help, 14, fg, span * .28f, 1);
            // Bolt count.
            ring(x + w - 29, cy + 14, 8, 2, fg);
            ring(x + w - 29, cy + 14, 3, 2, fg);
        }
    }
}

inline void Screen::native_bar() {
    frame(463, 44, 0x653810, 0x341e0d);
    const int count = int(menu.prompts.size());
    const float step = (right - left - 18) / std::max(1, count);
    for (int i = 0; i < count; ++i) {
        const float x = left + 9 + i * step;
        if (i) rect(x, 472, 1, 26, copper);
        text(x + step * .5f, 485, menu.prompts[i], 15, ivory, step - 20, .5f);
        hit_button(x, 466, step, 38, glyph_buttons(menu_glyphs(menu.prompts[i])));
    }
}

// Recompose the live game widgets inside the new frame. Discard the
// backdrop, old chrome and title. Keep slots, previews, selection marks
// and button labels, with their own clips and textures.
inline void Screen::content(const std::vector<gs::Primitive>& source) {
    header(menu.title.empty() ? tr(menu.front ? "Main menu" : "Pause") : menu.title, false);
    frame(92, 360, 0x6a390d, 0x2b190e);
    native_bar();
    // Rebuild the live GUI's panels and text directly on the HUD canvas.
    // Preserve the game's own item icons, illustrations and ring animation.
    const bool cards = !menu.parts.empty();
    constexpr float ky = 336.f / 310, aspect = 416.f * 4 / 3 / 512;
    const float kx = cards ? (right - left - 26) / 428 : ky * aspect;
    auto xAt = [&](float x) { return width * .5f + (x - 256) * kx; };
    auto yAt = [&](float y) { return 272 + (y - 207) * ky; };
    auto X = [&](float x) { return xAt(x) * sx; };
    auto Y = [&](float y) { return yAt(y) * sy; };
    using Part = MenuPart;
    const Part* ring = nullptr;
    if (cards) {
        for (const auto& p : menu.parts) {
            if (p.kind == Part::Ring) ring = &p;
            else if (p.kind != Part::Panel && p.kind != Part::Cell) continue;
            const auto x = xAt(p.x - p.w / 2) + 1, y = yAt(p.y - p.h / 2) + 1;
            const auto w = p.w * kx - 2, h = p.h * ky - 2;
            if (p.selected) {
                box(x, y, w, h, 6, ivory, gold, copper);
                box(x + 2, y + 2, w - 4, h - 4, 5, 0x9e5e1b, 0x69380a, 0x47200a);
                rect(x + 6, y + h - 5, w - 12, 3, gold);
            } else {
                box(x, y, w, h, 6, copper, dim, dim);
                box(x + 1, y + 1, w - 2, h - 2, 5, 0x3c230f, 0x28180e, 0x17100b);
            }
        }
    }
    // Keep the content's own scroll clips, inside the new panel. The
    // left and right shoulder captions have moved to the command bar.
    bool widgets = false;
    for (const auto& p : source) {
        // The live model is a mix of VU triangles and host batches.
        // Leave both in the same projection, isolated from the 2D clips.
        if (menu.independent && widgets && p.vu && (p.type == 3 || p.type == 9)) {
            out.push_back(p);
            continue;
        }
        if (p.v.empty()) continue;
        if (!widgets) {
            if (menu.independent) {
                // A standalone frame draws the preview, then its labels.
                if (p.st.prim != 0x154) continue;
                widgets = true;
            } else {
                if (p.st.prim == 0x15c) widgets = true;
                continue;
            }
        }
        if (p.st.prim == 0x15c && (p.v[0].y < 48 || p.v[0].y > 368)) continue;
        if (p.st.prim != 0x154 && p.st.prim != 0x4c && p.st.prim != 0x5c && p.st.prim != 0x15c) continue;
        if (cards) {
            if (p.st.prim == 0x4c || p.st.prim == 0x5c) continue;
            // The large and small native fonts have separate atlases. Their
            // glyph quads (including shadows) have already become labels.
            if (p.st.prim == 0x154 && p.v.size() == 3 &&
                std::abs(p.v[0].x - p.v[1].x) <= 23 && std::abs(p.v[0].y - p.v[2].y) <= 23) continue;
        }
        auto edge = [&](int bit, float lo, float hi) { return std::clamp(float((p.st.scissor >> bit) & 2047), lo, hi); };
        const auto l = uint64_t(X(edge(0, 39, 472))), r = uint64_t(X(edge(16, 39, 472)));
        const auto t = uint64_t(Y(edge(32, 51, 363))), b = uint64_t(Y(edge(48, 51, 363)));
        if (l >= r || t >= b) continue;
        // The list cursor pulses almost to black in the original. Give
        // its two triangles a persistent edge and a contrasting fill.
        if (p.st.prim == 0x4c && p.v.size() == 3) {
            const auto& a = p.v[0];
            const auto& z = p.v[1];
            if (!menu.independent && std::abs(a.x - z.x) > 145 && std::abs(a.y - z.y) > 12 && std::abs(a.y - z.y) < 42) {
                if (a.x < z.x) {
                    const float x = std::max(X(a.x), float(l)) / sx, end = std::min(X(z.x), float(r)) / sx;
                    const float y = std::max(Y(std::min(a.y, z.y)), float(t)) / sy,
                                bottom = std::min(Y(std::max(a.y, z.y)), float(b)) / sy;
                    if (end - x > 24 && bottom - y > 6) {
                        box(x, y, end - x, bottom - y, 3, gold, copper, copper);
                        box(x + 1, y + 1, end - x - 2, bottom - y - 2, 2, 0xa46019, 0x663107, 0x4e2606);
                        rect(x + 4, y + 2, 3, bottom - y - 4, gold);
                    }
                }
                continue;
            }
        }
        auto& q = out.emplace_back(p);
        q.wide = true;
        q.st.frame = flat.frame;
        q.st.scissor = l | (r << 16) | (t << 32) | (b << 48);
        float centre = 0, scale = kx;
        if (cards && p.v.size() >= 3) {
            // Moving a cell changes its centre. Icons retain their aspect
            // ratio even with the HUD stretched to an ultrawide display.
            const float lo = std::min({p.v[0].x, p.v[1].x, p.v[2].x});
            const float hi = std::max({p.v[0].x, p.v[1].x, p.v[2].x});
            centre = (lo + hi) / 2;
            scale = std::min(kx, ky * aspect);
            if (ring && centre > ring->x - ring->w / 2 && p.v[0].y < ring->y + ring->h / 2) {
                // All eight slots and the centre icon share one projection.
                centre = ring->x;
            }
        }
        for (auto& v : q.v) {
            v.x = X(centre) + (v.x - centre) * scale * sx;
            v.y = Y(v.y);
        }
    }
    if (!cards) return;
    for (const auto& p : menu.parts) {
        const auto x = xAt(p.x), y = yAt(p.y);
        if (p.kind == Part::Row) {
            const float span = std::min(p.w * kx - 12, right - left - 38);
            const float h = std::clamp(p.h * ky + 2, 19.f, 34.f);
            const float l = x - span / 2, t = y - h / 2;
            if (t < 96 || t + h > 449) continue;
            box(l, t, span, h, 5, p.selected ? ivory : copper, p.selected ? gold : dim, dim);
            if (p.selected) {
                box(l + 1, t + 1, span - 2, h - 2, 4, 0xffef9c, 0xffc549, 0xea8b11);
                rect(l + 8, t + 4, 3, h - 8, dark);
            } else
                box(l + 1, t + 1, span - 2, h - 2, 4, 0x63370e, 0x44260f, 0x211409);
            text(x, y, p.text, std::min(16.f, h * .53f), p.selected ? dark : ivory, span - 40, .5f);
        } else if (p.kind == Part::Heading) {
            text(x, y, p.text, 16, gold, p.w * kx - 10, .5f);
            rect(x - p.w * kx * .46f, y + 18, p.w * kx * .92f, 1, copper);
        } else if (p.kind == Part::Banner) {
            const float span = p.w * kx;
            rect(x - span, y - 11, span + 4, 22, dark);
            text(x - 5, y, p.text, 14, ivory, span - 10, 1);
        } else if (p.kind == Part::Label) {
            // The counters in the item panel are paired left/right labels.
            const bool counter = p.x > 298 && p.y > 210 && p.w < 480;
            const float align = counter ? (p.x > 400 ? 1.f : 0.f) : .5f;
            float span = (counter ? 105.f : 154.f) * kx;
            if (p.y < 85 && p.x < 240) span = 195 * kx;
            if (p.y < 126 && p.y > 90) span = (p.x > 210 ? 65 : 147) * kx;
            const float size = counter ? 10.5f : p.y < 85 ? 16.f : 13.f;
            text(x, y, p.text, size, p.y < 85 ? gold : ivory, span, align);
        } else if (p.kind == Part::Paragraph) {
            // Wrap with atlas advances. Shrink long translated descriptions
            // until the final line fits the game's own text area.
            const float span = p.w * kx - 10;
            const auto codes = menu_glyphs(p.text);
            float size = 15;
            std::vector<std::string> lines;
            do {
                lines.clear();
                std::string line;
                for (size_t i = 0, j; i < codes.size(); i = j + 1) {
                    j = codes.find(' ', i);
                    if (j == std::string::npos) j = codes.size();
                    if (i == j) continue;
                    auto word = codes.substr(i, j - i);
                    auto next = line.empty() ? word : line + " " + word;
                    if (!line.empty() && measure(next) * size * .9f > span * 11) {
                        lines.push_back(std::move(line));
                        line = std::move(word);
                    } else line = std::move(next);
                }
                if (!line.empty()) lines.push_back(std::move(line));
                if (size <= 9 || lines.size() * size * 1.24f <= p.h * ky) break;
                size -= .5f;
            } while (true);
            const float dy = std::min(size * 1.24f, p.h * ky / std::max<size_t>(1, lines.size()));
            float top = y - p.h * ky * .5f + dy * .5f;
            for (const auto& line : lines) {
                glyphs(x - span / 2, top, line, std::min(size, dy * .85f), ivory, span, 0);
                top += dy;
            }
        }
    }
}

inline void Screen::tabs() {
    constexpr Icon icons[] = {Icon::Modern, Icon::Person, Icon::Strafe, Icon::Eye};
    constexpr const char* labels[] = {"MODERN", "3rd", "Strafe", "1st"};
    const int count = menu.front ? 2 : 4;
    const float w = (right - left - 96) / count;
    button(left + 27, 140, 20, 16);
    button(right - 27, 140, 21, 16);
    hit_button(left + 13, 104, 28, 72, 0x0004);   // (L1)
    hit_button(right - 41, 104, 28, 72, 0x0008);  // (R1)
    for (int i = 0; i < count; ++i) {
        const float x = left + 48 + i * w, cx = x + w * .5f;
        const bool active = i == menu.list.tab;
        hit_row(x + 1, 104, w - 2, 72, 1, i, menu_mouse::kNoConfirm);
        Colour c = active ? ivory : amber;
        box(x + 1, 104, w - 2, 72, 8, active ? ivory : dim, active ? gold : dim, active ? gold : dim);
        float b = active ? 2.5f : 1;
        box(x + 1 + b, 104 + b, w - 2 - 2 * b, 72 - 2 * b, 7, active ? 0xb46a1a : 0x63370e, active ? 0x85420f : 0x47250c, dark);
        icon(icons[i], cx, 127, 16, c);
        text(cx, 156, tr(labels[i]), 17, c, w - 17, .5f);
        if (active) {
            rect(x + 8, 172, w - 16, 3, ivory);
            triangle(vertex({cx - 7, 175}, gold), vertex({cx + 7, 175}, gold), vertex({cx, 182}, gold));
        }
    }
}

inline Icon row_icon(const MenuFrame& m, int i) {
    const auto& row = m.list.rows[i];
    if (row.link == MenuExit::link || ((m.root || m.page == MenuPage::Hub) && row.type == RowType::Controller)) return Icon::Exit;
    if (m.page == MenuPage::Hub) {
        constexpr Icon pause[] = {Icon::Missions, Icon::Weapon,  Icon::Tools, Icon::Dpad,
                                  Icon::Bag,      Icon::Sliders, Icon::Help,  Icon::Star};
        constexpr Icon front[] = {Icon::Load, Icon::Play, Icon::Pad, Icon::Help, Icon::Sliders};
        return m.front ? front[row.link] : pause[row.link];
    }
    if (m.page == MenuPage::Camera) return row.type == RowType::Slider ? Icon::Sliders : Icon::Camera;
    if (m.page == MenuPage::AudioVideo)
        return i == 0 || i == 2 || i == 3 || i + 1 == int(m.list.rows.size()) ? Icon::Speaker : Icon::Display;
    if (m.root) return static_cast<Icon>(row.link);
    switch (m.section) {
    case Section::Controls:
        switch (row.link) {
        case int(Section::Camera):
            return Icon::Camera;
        case int(Section::Style):
            return Icon::Aim;
        case int(Section::Buttons):
            return Icon::Buttons;
        case int(Section::Feedback):
            return Icon::Pulse;
        case int(Section::Mouse):
            return Icon::Mouse;
        default:
            return Icon::Pad;
        }
    case Section::Buttons:
        // Device followed by host_input.cpp's remap rows and Defaults.
        if (row.type == RowType::Reset) return Icon::Load;
        switch (i) {
        case 0:
            return Icon::Pad;
        case 9:
        case 10:
        case 14:
        case 15:
            return Icon::Stick;
        case 11:
            return Icon::Play;
        case 13:
            return Icon::Dpad;
        case 16:
            return Icon::Next;
        case 17:
            return Icon::Previous;
        default:
            return Icon::Key;
        }
    case Section::Controller:
        return Icon::Pad;
    case Section::Mouse:
        return Icon::Mouse;
    case Section::Feedback:
        return Icon::Pulse;
    case Section::Camera:
        return i == 2 ? Icon::Sliders : Icon::Camera;
    case Section::Sound:
        // Text, subtitles and corrected texts share the language icon.
        return i == 5 || i >= 7 ? Icon::Globe : Icon::Speaker;
    case Section::Style:
        return i == 1 ? Icon::Eye : row.type == RowType::Slider ? Icon::Sliders : Icon::Aim;
    case Section::Graphics:
        return Icon::Cube;
    case Section::Display: {
        // HD menus followed by graphics_page.cpp's display rows.
        constexpr Icon display[] = {Icon::Buttons, Icon::Cube,   Icon::Av,     Icon::Display, Icon::Expand, Icon::Pulse,   Icon::Pulse,
                                    Icon::Cube,    Icon::Expand, Icon::Expand, Icon::Aim,     Icon::Eye,    Icon::Sliders, Icon::Cube};
        return i < int(std::size(display)) ? display[i] : Icon::Display;
    }
    case Section::Gameplay:
        return i == 3 ? Icon::Dpad : i == 4 ? Icon::Help : i == 5 ? Icon::Speaker : Icon::Sliders;
    }
    return Icon::Sliders;
}

inline void Screen::rows() {
    const bool tall = menu.page != MenuPage::Options && menu.list.rows[menu.selected].help.empty();
    frame(92, tall ? 360 : 296, 0x6a390d, 0x2b190e);
    const auto& page = menu.list;
    const bool style = page.tab >= 0;
    if (style) tabs();
    const int n = int(page.rows.size());
    const int start = style ? 1 : 0, capacity = menu.root || menu.page != MenuPage::Options ? 10 : style ? 5 : menu.front ? 7 : 6;
    int first = std::clamp(menu.first, start, std::max(start, n - capacity));
    int count = std::min(n - start, capacity);
    const float top = style ? 186 : 103, area = (tall ? 443 : 379) - top;
    const float pitch = area / std::max(style || tall ? 5 : 6, count);
    const bool scroll = n - start > capacity;
    const float x = left + 14, end = right - (scroll ? 27 : 14), w = end - x;
    if (scroll) {
        rect(right - 18, top, 5, area, ink);
        rect(right - 18, top + (first - start) * area / (n - start), 5, area * capacity / (n - start), gold);
    }
    for (int j = 0; j < count; ++j) {
        int i = first + j;
        const auto& row = page.rows[i];
        bool active = i == menu.selected, link = row.link != -1;
        const float y = top + j * pitch + 1, h = pitch - 2, cy = y + h / 2;
        const Colour name = active ? dark : ivory, value = active ? dark : amber;
        box(x, y, w, h, 6, active ? ivory : copper, active ? ivory : dim, active ? gold : dim);
        hit_row(x, y, w, h, 0, i, row.cross() ? 0 : menu_mouse::kNoConfirm);
        if (active) {
            box(x + 1.6f, y + 1.6f, w - 3.2f, h - 3.2f, 5, 0xffef9c, 0xffc549, 0xea8b11);
            rect(x + 6, y + h - 3, w - 12, 2, 0xffca50);
            for (float b = 9; b < h - 5; b += 3) rect(x + 5, y + b, w - 10, .6f, 0xee981b);
        } else
            box(x + 1, y + 1, w - 2, h - 2, 5, 0x784311, 0x452608, 0x22170e);
        const float tile = std::min(57.f, h + 15), r = std::min(15.f, h * .38f);
        box(x + 6, y + 1, tile, h - 2, 5, dim, dark, ink);
        const float cx = x + 6 + tile / 2;
        if (!menu.root && menu.section == Section::Buttons && i >= 1 && i <= 8) {
            // The assignment target, independent of the current binding.
            constexpr int pad[] = {16, 17, 19, 18, 20, 21, 22, 23};
            button(cx, cy, pad[i - 1], i <= 4 ? 25 : 18);
        } else {
            icon(row_icon(menu, i), cx, cy, r, gold);
        }
        const float a = x + tile + 19, b = end - (link ? 64 : 18);
        const float font = std::min(19.f, h * .56f);
        std::string v = row.value;
        if (link && !menu.root && v.empty()) v = row.help;
        if (row.type == RowType::Reset) v = tr(menu.confirming ? "Confirm" : "Reset");
        const float valueWidth = std::clamp(measure(menu_glyphs(v)) * font * .078f, w * .33f, w * .51f);
        const float reserved = link && v.empty() ? 0 : row.type == RowType::Slider ? w * .24f + 78 : valueWidth;
        text(a, cy, row.name, font, name, b - a - reserved - 16);
        if (link) {
            text(b, cy, v, font * .85f, value, valueWidth, 1);
            if (active) slats(end - 55, y + h - 5, 3, h - 10, 0x81410a, 4);
            path({{end - 21, cy - 7}, {end - 14, cy}, {end - 21, cy + 7}}, 3.5f, name);
        } else if (row.type == RowType::Slider) {
            const float length = w * .24f, bar = b - length - 78;
            const float thumb = bar + length * std::clamp(row.fraction, 0.f, 1.f);
            // (a click left of the thumb is a step down, right of it a step up)
            hit_row(bar - 6, y, thumb - bar + 6, h, 0, i, 0x8000);
            hit_row(thumb, y, bar + length - thumb + 6, h, 0, i, 0x2000);
            box(bar, cy - 4, length, 8, 3, amber, ink, ink);
            rect(bar + 1, cy - 2, std::max(0.f, thumb - bar - 1), 4, active ? ivory : copper);
            for (int t = 1; t < 8; ++t) rect(bar + length * t / 8, cy - 3, .9f, 6, dark);
            rect(thumb - 4, cy - 8, 8, 16, ink);
            rect(thumb - 2, cy - 6, 4, 12, gold);
            text(b, cy, v, font * .86f, value, 64, 1);
        } else if (row.type == RowType::Toggle) {
            bool on = v != tr("Off") && v != tr("Original");
            box(b - 47, cy - 9, 47, 18, 6, value, value, value);
            box(b - 46, cy - 8, 45, 16, 5, ink, dark, ink);
            box(b - (on ? 21 : 43), cy - 5, 17, 10, 3, on ? ivory : dim, on ? gold : dim, on ? amber : dim);
            text(b - 57, cy, v, font * .87f, value, valueWidth - 57, 1);
        } else {
            const bool change = row.horizontal() && !(menu.page == MenuPage::Camera && i == 0);
            const float inset = change ? 23 : 0;
            text(b - inset, cy, v, font * .88f, value, valueWidth - 2 * inset, 1);
            if (change) {
                float ax = b - std::min(valueWidth, measure(menu_glyphs(v)) * font * .072f + 46);
                path({{ax + 8, cy - 6}, {ax + 2, cy}, {ax + 8, cy + 6}}, 2.6f, value);
                path({{b - 7, cy - 6}, {b - 1, cy}, {b - 7, cy + 6}}, 2.6f, value);
                hit_row(ax - 6, y, 20, h, 0, i, 0x8000);  // (Left)
                hit_row(b - 14, y, 20, h, 0, i, 0x2000);  // (Right)
            }
        }
    }
    if (!count) text(width / 2, 236, page.rows[0].value, 21, ivory, w - 32, .5f);
    if (count <= 3 && !page.guide.empty()) {
        float y = 352 - (page.guide.size() - 1) * 23;
        for (const auto& line : page.guide) {
            text(width / 2, y, line, 14, amber, w - 40, .5f);
            y += 23;
        }
    }
}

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

inline void Screen::footer() {
    const auto& row = menu.list.rows[menu.selected];
    if (!row.help.empty()) {
        frame(402, 50, 0x332111, 0x201610);
        ring(left + 28, 427, 12, 2, amber);
        rect(left + 27, 420, 2.5f, 3, ivory);
        rect(left + 27, 425, 2.5f, 9, ivory);
        const auto help = menu.confirming ? tr("Confirm reset") : row.help;
        const float space = right - left - 70;
        const auto codes = menu_glyphs(help);
        const float length = measure(codes);
        size_t split = std::string::npos;
        float best = length;
        if (length * 1.14f > space) {
            for (auto i = help.find(' '); i != std::string::npos; i = help.find(' ', i + 1)) {
                const float longest = std::max(measure(menu_glyphs(help.substr(0, i))), measure(menu_glyphs(help.substr(i + 1))));
                if (longest < best) {
                    best = longest;
                    split = i;
                }
            }
        }
        if (split == std::string::npos)
            text(left + 54, 427, help, 15, gold, space);
        else {
            text(left + 54, 418, help.substr(0, split), 13, gold, space);
            text(left + 54, 436, help.substr(split + 1), 13, gold, space);
        }
    }
    frame(463, 44, 0x653810, 0x341e0d);
    const auto prompts = this->prompts();
    const float w = (right - left - 18) / prompts.size();
    float x = left + 9;
    for (auto [key, label] : prompts) {
        const auto s = tr(label);
        const float keyWidth = key == Style ? 62 : key == Adjust ? 36 : 24;
        const float len = std::min(measure(menu_glyphs(s)) * 1.13f, w - keyWidth - 18);
        const float cx = x + (w - len - 6) * .5f;
        if (x > left + 10) rect(x, 472, 1, 26, copper);
        // (Cross the chosen row's, Back Triangle, Resume Start, Adjust screen R1)
        hit_button(x, 466, w, 38, key == Cross ? 0x0040 : key == Back ? 0x0010 : key == Resume ? 0x0800 : key == Adjust ? 0x0008 : 0);
        if (key == Cross || key == Back) button(cx, 485, key == Cross ? 16 : 18, 22);
        if (key == Style) {
            button(cx - 16, 485, 20, 16);
            button(cx + 16, 485, 21, 16);
        }
        if (key == Adjust) button(cx, 485, 21, 15);
        if (key == Resume) path({{cx - 8, 479}, {cx + 8, 485}, {cx - 8, 491}, {cx - 8, 479}}, 1.8f, ivory);
        if (key == Choose || key == Change) {
            for (int d : {-1, 1}) {
                auto p = [&](float a, float b) { return key == Choose ? Point{cx + b, 485 + d * a} : Point{cx + d * a, 485 + b}; };
                triangle(vertex(p(11, 0), ivory), vertex(p(5, -5), ivory), vertex(p(5, 5), ivory));
                line(p(1, 0), p(6, 0), 4, ivory);
            }
        }
        text(cx + keyWidth / 2 + 6, 485, s, 14, ivory, len);
        x += w;
    }
}
} // namespace host::options
} // namespace rac3

#include <host/menu_list.h>
