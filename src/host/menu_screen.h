#pragma once

// orig: (none) Full-screen Options. Emit ordinary GS triangles and sprites
// after the game's HUD. Only the game thread touches the list or font table.
#include <enhance/graphics.h>
#include <enhance/page_text.h>
#include <game/ovl/menu_snapshot.h>
#include <runtime/gs/gs_emu.h>

#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <initializer_list>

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
    MenuFont() {
        constexpr uint32_t table = 0x143e40, bank = 0x144440;
        auto tex = std::make_shared<gs::TexImage>();
        tex->id = 1ull << 63; // outside the replica's sequential texture ids
        tex->w = tex->h = 256;
        tex->px.resize(256 * 256);
        for (unsigned i = 16; i < metrics.size(); ++i) {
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
    auto m = menu_take();
    if (m) {
        if (!enhance::graphics().hd_menus) return {};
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
    Key
};

class Screen {
    const MenuFrame& menu;
    std::vector<gs::Primitive>& out;
    gs::DrawState flat;
    // 1280 x 720 logical pixels. The drawing grid uses typographic points
    // (three points to four pixels). The layout never reflows below HD.
    static constexpr float canvasW = 1280, canvasH = 720, point = 4.f / 3.f;
    float width, sx, sy, left, right, padding;
    std::string tr(const std::string& s) const { return enhance::page_text_in(s, menu.language); }

    gs::Vertex vertex(Point p, Colour c) const {
        gs::Vertex v;
        v.x = p.x * sx;
        v.y = (p.y + padding) * sy;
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
        v.y = (y + h + padding) * sy;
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
        const auto codes = menu_glyphs(s);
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
    void header();
    void rows();
    void tabs();
    void footer();

  public:
    Screen(const MenuFrame& m, std::vector<gs::Primitive>& p, float winW, float winH, float fbw, float fbh, uint64_t frame)
        : menu(m), out(p) {
        // Hor+ adds space at both edges. Narrow outputs centre a uniformly
        // scaled copy with plain gutters above and below it.
        const float scale = std::min(winW / canvasW, winH / canvasH);
        width = winW / (scale * point);
        padding = (winH / scale - canvasH) / (2 * point);
        sx = scale * point * fbw / winW;
        sy = scale * point * fbh / winH;
        left = std::max(width * .054f, (width - 1000) * .5f);
        right = width - left;
        flat.prim = 0xb; // Gouraud triangles
        flat.frame = frame;
        flat.zbuf = 1ull << 32;
        flat.scissor = (uint64_t(fbw - 1) << 16) | (uint64_t(fbh - 1) << 48);
        flat.colclamp = 1;
    }
    void draw() {
        background();
        header();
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
    case Icon::Key:
        stroke({{-12, -9}, {12, -9}, {12, 9}, {-12, 9}, {-12, -9}});
        stroke({{-7, -4}, {-7, 3}, {7, 3}, {7, -4}});
        break;
    }
}

inline void Screen::background() {
    if (padding > 0) rect(0, -padding, width, 540 + 2 * padding, 0x080f19);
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

inline void Screen::header() {
    frame(29, 52, 0xa76523, 0x432006);
    const float mid = width * .5f, w = right - left;
    const auto title = tr(menu.root ? "OPTIONS" : section_title(menu.section));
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
    std::string pathText;
    if (!menu.root) {
        pathText = tr("OPTIONS") + " >";
        if (menu.section >= Section::Controller) pathText += " " + tr("CONTROLS") + " >";
    }
    text(left + 55, 55, pathText, 13, ivory, wing - 78);
    char pos[32];
    int skip = menu.list.tab >= 0 && menu.list.rows.size() > 1;
    std::snprintf(pos, sizeof pos, "%02d / %02d", menu.selected + 1 - skip, int(menu.list.rows.size()) - skip);
    text(right - 55, 55, pos, 15, ivory, wing - 78, 1);
}

inline void Screen::tabs() {
    constexpr Icon icons[] = {Icon::Modern, Icon::Person, Icon::Strafe, Icon::Eye};
    constexpr const char* labels[] = {"MODERN", "3rd", "Strafe", "1st"};
    const int count = menu.front ? 2 : 4;
    const float w = (right - left - 96) / count;
    button(left + 27, 140, 20, 16);
    button(right - 27, 140, 21, 16);
    for (int i = 0; i < count; ++i) {
        const float x = left + 48 + i * w, cx = x + w * .5f;
        const bool active = i == menu.list.tab;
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
    if (m.root) return static_cast<Icon>(row.link);
    switch (m.section) {
    case Section::Controls:
        switch (row.link) {
        case kLinkCamera:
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
    case Section::Language:
        return i ? Icon::Speaker : Icon::Globe;
    case Section::Sound:
        return Icon::Speaker;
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
        return Icon::Sliders;
    }
    return Icon::Sliders;
}

inline void Screen::rows() {
    frame(92, 296, 0x6a390d, 0x2b190e);
    const auto& page = menu.list;
    const bool style = page.tab >= 0;
    if (style) tabs();
    const int n = int(page.rows.size());
    const int start = style ? 1 : 0, capacity = menu.root ? 10 : style ? 5 : menu.front ? 7 : 6;
    int first = std::clamp(menu.first, start, std::max(start, n - capacity));
    int count = std::min(n - start, capacity);
    const float top = style ? 186 : 103, area = 379 - top;
    const float pitch = area / std::max(style ? 5 : 6, count);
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
        const float reserved = row.type == RowType::Slider ? w * .24f + 78 : valueWidth;
        text(a, cy, row.name, font, name, b - a - reserved - 16);
        if (link) {
            text(b, cy, v, font * .85f, value, valueWidth, 1);
            if (active) slats(end - 55, y + h - 5, 3, h - 10, 0x81410a, 4);
            path({{end - 21, cy - 7}, {end - 14, cy}, {end - 21, cy + 7}}, 3.5f, name);
        } else if (row.type == RowType::Slider) {
            const float length = w * .24f, bar = b - length - 78;
            const float thumb = bar + length * std::clamp(row.fraction, 0.f, 1.f);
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
            const float inset = row.horizontal() ? 23 : 0;
            text(b - inset, cy, v, font * .88f, value, valueWidth - 2 * inset, 1);
            if (row.horizontal()) {
                float ax = b - std::min(valueWidth, measure(menu_glyphs(v)) * font * .072f + 46);
                path({{ax + 8, cy - 6}, {ax + 2, cy}, {ax + 8, cy + 6}}, 2.6f, value);
                path({{b - 7, cy - 6}, {b - 1, cy}, {b - 7, cy + 6}}, 2.6f, value);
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

inline void Screen::footer() {
    const auto& row = menu.list.rows[menu.selected];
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
    frame(463, 44, 0x653810, 0x341e0d);
    enum Key { Choose, Change, Cross, Style, Adjust, Back, Resume };
    struct Prompt {
        Key key;
        const char* label;
    };
    std::vector<Prompt> prompts;
    if (menu.list.rows.size() > (menu.list.tab >= 0 ? 2u : 1u)) prompts.push_back({Choose, "Select"});
    if (row.horizontal()) prompts.push_back({Change, "Change"});
    if (row.cross()) {
        const char* toggle = row.value == tr("On") ? "Disable" : row.value == tr("Off") ? "Enable" : "Toggle";
        const char* action = row.link != -1                ? "Open"
                             : row.type == RowType::Action ? "Assign"
                             : row.type == RowType::Reset  ? (menu.confirming ? "Confirm" : "Reset")
                             : row.type == RowType::Toggle ? toggle
                                                           : "Select";
        prompts.push_back({Cross, action});
    }
    if (menu.list.tab >= 0) prompts.push_back({Style, "Style"});
    if (menu.front && menu.root) prompts.push_back({Adjust, "Adjust screen"});
    prompts.push_back({Back, menu.confirming ? "Cancel" : "Back"});
    if (!menu.front) prompts.push_back({Resume, "Resume"});
    const float w = (right - left - 18) / prompts.size();
    float x = left + 9;
    for (auto [key, label] : prompts) {
        const auto s = tr(label);
        const float keyWidth = key == Style ? 62 : key == Adjust ? 36 : 24;
        const float len = std::min(measure(menu_glyphs(s)) * 1.13f, w - keyWidth - 18);
        const float cx = x + (w - len - 6) * .5f;
        if (x > left + 10) rect(x, 472, 1, 26, copper);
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
