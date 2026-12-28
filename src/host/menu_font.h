#pragma once
#include <enhance/graphics.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_memory.h>
#include <array>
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
    std::array<uint64_t, 0xbe> metrics{}, small_metrics{};
    std::shared_ptr<const gs::TexImage> image;
    // Modal boxes use the small font. Its CLAMP rectangles identify
    // individual glyphs, even when the GS texture moves in VRAM.
    std::unordered_map<uint64_t, unsigned char> small, native, combined;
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
                const auto key = glyph.clamp() | (uint64_t(pad) << 63);
                if (!pad && glyph.u + glyph.w <= 256 && glyph.v + glyph.h <= 128) small_metrics[i] = word;
                small.emplace(key, i);
                native.emplace(key, i);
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
            if (g.w && g.h) {
                native.emplace(g.clamp() | (uint64_t(sheet) << 63), i);
                combined.emplace(host::options::Glyph(metrics[i]).clamp(), i);
            }
        }
        // Spare host cells for the remastered footer prompts.
        for (int i = 1; i <= 3; ++i) {
            metrics[i] = (uint64_t(i == 1 ? 44 : 16) << 55) | (16ull << 49) |
                         (208ull << 32) | (uint64_t(i * 48) << 16);
            combined.emplace(host::options::Glyph(metrics[i]).clamp(), i);
        }
        image = std::move(tex);
    }
};

namespace host::options {
// Wait until both font banks have loaded. The render thread only receives
// this immutable snapshot and never follows a pointer into game memory.
inline const MenuFont* boot_font() {
    if (!enhance::graphics().hd_menus) return nullptr;
    if (Glyph(uint64_t(ee_read<uint32_t>(0x143e48 + 8 * 'A')) << 32).w != 15 ||
        Glyph(uint64_t(ee_read<uint32_t>(0x14a248 + 8 * 'A')) << 32).w != 11) return nullptr;
    static const MenuFont font;
    return &font;
}
void remaster(std::vector<gs::Primitive>& packet, const MenuFont& font, int height, bool menu);
} // namespace host::options
} // namespace rac3
