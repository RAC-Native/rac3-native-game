#include <host/menu_font.h>
#include "ui_assets.h"
#include <string_view>

namespace rac3::host::options {
namespace {
using namespace ui_assets;
char32_t character(unsigned i) {
    constexpr std::u32string_view extra = U"¡©ª«®°º»¿ÀÁÂÄÇÈÉÊÌÍÎÏÑÓÔÖÙÚÛÜßàáâäç èéêëìíîïñòóôöùúûüŒœ–‘’“”…";
    if (i >= 0x81 && i - 0x81 < extra.size()) return extra[i - 0x81];
    return i > 32 && i < 127 ? i : 0;
}

struct Atlas {
    int scale = 0;
    std::shared_ptr<const gs::TexImage> image;
    std::array<bool, 0xbe> ready{};
    void build(const MenuFont& font, int factor, bool small) {
        scale = factor;
        const int stride = 256 * factor;
        auto tex = std::make_shared<gs::TexImage>();
        tex->id = (1ull << 63) | (uint64_t(small) << 8) | factor;
        tex->w = stride;
        tex->h = (small ? 128 : 256) * factor;
        tex->px.resize(stride * tex->h, 0x00808080);
        Face face;
        for (unsigned i = 0; i < ready.size(); ++i) {
            const Glyph g(small ? font.small_metrics[i] : font.metrics[i]);
            if (!g.w || !g.h) continue;
            auto dest = tex->px.data() + (g.v * stride + g.u) * factor;
            if ((i >= 1 && i <= 3) || (i >= 16 && i <= 25)) {
                const auto& icon = icons[i == 1 ? Start : i == 2 ? Vertical : i == 3 ? Horizontal : Button(Cross + i - 16)];
                if (icon.width > int(g.w) || g.h != 16) continue;
                draw_icon(icon, dest + (g.w - icon.width) * factor / 2, stride, factor);
                ready[i] = true;
            } else if (auto cp = character(i)) {
                ready[i] = face.glyph(cp, dest, stride, g.w, g.h, int8_t(g.top), factor, small);
            }
        }
        image = std::move(tex);
    }
};

// Only the UI's flat amber material. Leave sampled illustrations, the scene,
// health warnings, and the original pulse and fade timings intact.
void panel(gs::Primitive& p, bool menu) {
    if (p.type != 3 || p.hud == 5) return;
    if (p.st.prim == 0x144) {
        for (auto& v : p.v) {
            if (v.r != 0x92 || v.g != 0x50 || v.b != 0x0e) continue;
            v.r = 0x40;
            v.g = 0x21;
            v.b = 0x09;
        }
        return;
    }
    if (p.st.prim != 0x4c) return;
    for (auto& v : p.v) {
        const unsigned rgb = (v.r << 16) | (v.g << 8) | v.b;
        auto tint = [&](Colour c, int opacity) {
            v.r = c >> 16;
            v.g = c >> 8;
            v.b = c;
            v.a = std::min(128, (v.a * opacity + 25) / 51);
        };
        if (rgb == 0xb76514) tint(menu ? 0x5c2e0c : 0x492409, 94);
        else if (rgb == 0xde9922) tint(copper, 77);
        else if (rgb == 0x713408) tint(dark, 74);
        else if (rgb == 0xffcc66) tint(amber, 51);
    }
}
} // namespace

namespace {
// A picture the game clipped to a window of its own (its scissor narrower than the screen: the map) and the translucent
// panel it then lays over that window to tint it. The darker, more opaque remastered panel would hide the picture.
struct Window {
    float x0, y0, x1, y1;
};
bool clipped_picture(const gs::Primitive& p, Window& w) {
    if (p.type != 6 || !p.tex) return false;
    const uint64_t s = p.st.scissor;
    w = {float(s & 2047), float(s >> 32 & 2047), float((s >> 16 & 2047) + 1), float((s >> 48 & 2047) + 1)};
    return w.x0 > 0.f || w.y0 > 0.f || w.x1 < 512.f;
}
bool covers_window(const gs::Primitive& p, const std::vector<Window>& windows) {
    if (windows.empty() || p.type != 3 || p.st.prim != 0x4c) return false;
    float x0 = p.v[0].x, y0 = p.v[0].y, x1 = x0, y1 = y0;
    for (const auto& v : p.v) x0 = std::min(x0, v.x), y0 = std::min(y0, v.y), x1 = std::max(x1, v.x), y1 = std::max(y1, v.y);
    for (const Window& w : windows) {
        const float iw = std::min(x1, w.x1) - std::max(x0, w.x0), ih = std::min(y1, w.y1) - std::max(y0, w.y0);
        if (iw > 0.f && ih > 0.f && iw * ih >= 0.9f * (w.x1 - w.x0) * (w.y1 - w.y0)) return true;
    }
    return false;
}
} // namespace

void remaster(std::vector<gs::Primitive>& packet, const MenuFont& font, int height, bool menu) {
    static Atlas large, compact; // render thread, one density per bank
    const int scale = std::clamp((height + 359) / 360, 2, 8);
    std::vector<Window> windows;
    for (auto& p : packet) {
        if (p.vu || p.v.empty()) continue;
        Window clip;
        if (p.tex != font.image && clipped_picture(p, clip)) windows.push_back(clip);
        if (!covers_window(p, windows)) panel(p, menu);
        const bool host = p.tex == font.image;
        if (!host && (p.st.prim != 0x154 || !p.tex || p.type != 3 || p.mip_n || p.hud == 5)) continue;
        const bool pad = p.tex->w == 64 && p.tex->h == 64;
        if (!host && !pad && (p.tex->w != 256 || p.tex->h != 128)) continue;
        const auto& map = host ? font.combined : font.native;
        const auto it = map.find(p.st.clamp | (uint64_t(pad) << 63));
        if (it == map.end()) continue;
        const auto code = it->second;
        // A small-bank descender has an extra row, and its accents have
        // different top bearings. Stretching a large-bank mask into that
        // rectangle moves the baseline. Use the actual bank's metrics.
        const bool small = !host && code > 32 && font.small_metrics[code] && font.small.count(p.st.clamp);
        auto& atlas = small ? compact : large;
        if (atlas.scale != scale) atlas.build(font, scale, small);
        if (!atlas.ready[code]) continue;
        const Glyph g(small ? font.small_metrics[code] : font.metrics[code]);
        const float u = (p.st.clamp >> 4) & 1023, v = (p.st.clamp >> 24) & 1023;
        const float w = ((p.st.clamp >> 14) & 1023) + 1 - u;
        const float h = ((p.st.clamp >> 34) & 1023) + 1 - v;
        for (auto& q : p.v) {
            q.u = g.u + (q.u - u) * g.w / w;
            q.v = g.v + (q.v - v) * g.h / h;
            if (!host && !(q.r | q.g | q.b)) {
                // Both native font banks offset the shadow by two GS units.
                q.x -= 1.f;
                q.y -= .8f;
            }
            if (code < 32 && q.r == 192 && q.g == 192 && q.b == 192) q.r = q.g = q.b = 128;
            if (!host && q.r == 255 && q.g == 204 && q.b == 102) {
                q.g = gold >> 8 & 255;
                q.b = gold & 255;
            }
        }
        p.tex = atlas.image;
        p.st.tex0 = 2ull | (4ull << 14) | (8ull << 26) | (uint64_t(small ? 7 : 8) << 30) | (1ull << 34);
        p.st.tex1 = 0x60;
        p.st.texa = 0;
        p.st.clamp = 5; // atlas has gutters, never clamp half a logical texel inside a letter
    }
}
} // namespace rac3::host::options
