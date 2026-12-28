#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

// The font and icon strip are compiled into the executable. Include in one TU.
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <imstb_truetype.h>

namespace ui_assets {
#include "face.h"
#include "playstation_data.h"

enum Button { Dpad, Cross, Circle, Triangle, Square, L1, R1, L2, R2, StickL, StickR, L3, R3, Start, Select, Vertical, Horizontal };
struct Icon { int width; const uint32_t* pixels; };
constexpr int density = 8;
constexpr auto icons = [] {
    std::array<Icon, Horizontal + 1> result{};
    auto data = buttons;
    for (int i = 0; i <= Horizontal; ++i) {
        const int width = i == Start || i == Select ? 44 : i >= L1 && i <= R2 ? 24 : 16;
        result[i] = {width, data};
        data += width * 16 * density * density;
    }
    return result;
}();
static_assert(icons.back().pixels + 16 * 16 * density * density == buttons + std::size(buttons));

// Area filter at the actual display density. Intersect source and target
// footprints in integer units, including at non-divisor scales like 1080p.
// Weight RGB by coverage so transparent neighbours cannot darken the rim.
void draw_icon(const Icon& icon, uint32_t* dest, int stride, int scale) {
    auto overlap = [scale](int pos, int i) {
        return std::min(pos + density, (i + 1) * scale) - std::max(pos, i * scale);
    };
    for (int y = 0; y < 16 * scale; ++y) {
        const int top = y * density;
        for (int x = 0; x < icon.width * scale; ++x) {
            const int left = x * density;
            unsigned r = 0, g = 0, b = 0, a = 0;
            for (int j = top / scale; j * scale < top + density; ++j) {
                for (int i = left / scale; i * scale < left + density; ++i) {
                    const auto p = icon.pixels[j * icon.width * density + i];
                    const auto weight = (p >> 24) * overlap(top, j) * overlap(left, i);
                    a += weight;
                    r += (p & 255) * weight;
                    g += (p >> 8 & 255) * weight;
                    b += (p >> 16 & 255) * weight;
                }
            }
            constexpr int n = density * density;
            dest[x] = a ? (r / a) | (g / a << 8) | (b / a << 16) | ((a + n / 2) / n << 24) : 0;
        }
        dest += stride;
    }
}

// Keep the game’s advances and quarter-unit bearings. Both banks have
// 11-unit capitals, but the small face is horizontally condensed.
class Face {
    stbtt_fontinfo info{};
    std::vector<unsigned char> mask;
public:
    Face() { stbtt_InitFont(&info, face, 0); }
    bool glyph(char32_t cp, uint32_t* dest, int stride, int width, int height, int top, int scale, bool small) {
        int x0, y0, x1, y1;
        const int id = stbtt_FindGlyphIndex(&info, cp);
        if (!id || !stbtt_GetGlyphBox(&info, id, &x0, &y0, &x1, &y1) || x1 <= x0 || y1 <= y0) return false;
        const bool text = (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
                          (cp >= U'À' && cp <= U'ü') || cp == U'Œ' || cp == U'œ';
        const float dx = std::min(.76f, width * .23f), dy = std::min(.55f, height * .18f);
        const float sx = text ? std::min(small ? .009f : .0125f, (width - 1.f) / (x1 - x0))
                              : (width - 2 * dx) / (x1 - x0);
        const float sy = text ? .0099f : (height - 2 * dy) / (y1 - y0);
        const float baseline = text ? (small ? 12.45f : 13.45f) - top * .25f : dy + y1 * sy;
        const float origin = (width - (x1 + x0) * sx) * .5f;
        stbtt_vertex* path = nullptr;
        const int count = stbtt_GetGlyphShape(&info, id, &path);
        if (!count) return false;
        // Fit just the tail or accent if the sprite ends early. The
        // lowercase bowl, stem and full-height capitals keep their scale.
        const int body = cp >= U'à' && cp <= U'ü' ? 700 : 1000;
        auto fit = [&](int y) {
            if (y < 0 && y0 < 0 && baseline - y0 * sy > height - .35f)
                return int(std::round(y * (height - .35f - baseline) / (-y0 * sy)));
            if (y > body && y1 > body && baseline - y1 * sy < .35f)
                return body + int(std::round((y - body) * (baseline - body * sy - .35f) / ((y1 - body) * sy)));
            return y;
        };
        for (int i = 0; text && i < count; ++i) {
            auto& v = path[i];
            v.y = fit(v.y);
            if (v.type == STBTT_vcurve) v.cy = fit(v.cy);
        }
        const int w = width * scale, h = height * scale;
        mask.assign(w * h, 0);
        stbtt__bitmap target{w, h, w, mask.data()};
        stbtt_Rasterize(&target, .35f, path, count, sx * scale, sy * scale,
                        origin * scale, baseline * scale, 0, 0, 1, info.userdata);
        stbtt_FreeShape(&info, path);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                dest[y * stride + x] = 0x00808080u | (uint32_t((mask[y * w + x] + 1) / 2) << 24);
        return true;
    }
};
} // namespace ui_assets
