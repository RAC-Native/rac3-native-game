// See level_core.h. After rac2-native-game's src/formats/level_core.cpp.
#include <formats/level_core.h>

#include <cstring>

namespace rac3::formats {

const char* texture_kind_name(TextureKind k) {
    static const char* const names[] = {"tfrag", "moby", "tie", "shrub", "particle", "effect"};
    return names[static_cast<int>(k)];
}

bool read_level_core(const LevelFiles& files, LevelCore& out, std::string& error) {
    out = LevelCore{};
    out.level = files.level;
    const std::string name = "level " + std::to_string(files.level);
    if (!primary_range(files, PrimaryRange::CoreIndex, out.index, error) || !primary_range(files, PrimaryRange::GsRam, out.gs_ram, error) ||
        !primary_range(files, PrimaryRange::CoreData, out.data, error))
        return false;
    const auto& ix = out.index;
    if (ix.size() < 0xc0) {
        error = name + ": its index is too short";
        return false;
    }
    // +0x88 / +0x8c: core_data's sizes, compressed (the primary's range 9) and not
    if (read_u32(ix, 0x88) != files.ranges[static_cast<int>(PrimaryRange::CoreData)].size || read_u32(ix, 0x8c) != out.data.size()) {
        error = name + ": core_data is not the size its index says";
        return false;
    }
    {
        const std::uint32_t n = read_u32(ix, 0), at = read_u32(ix, 4);
        for (std::uint32_t i = 0; i < n && at + 16 * (i + 1) <= ix.size(); ++i) {
            GsRamEntry e;
            e.psm = read_u32(ix, at + 16 * i);
            const std::uint32_t wh = read_u32(ix, at + 16 * i + 4);
            e.width = static_cast<std::uint16_t>(wh);
            e.height = static_cast<std::uint16_t>(wh >> 16);
            e.offset = read_u32(ix, at + 16 * i + 8);
            e.dest = read_u32(ix, at + 16 * i + 12);
            out.gs_ram_table.push_back(e);
        }
    }
    out.tfrags = read_u32(ix, 0x08);
    out.occlusion = read_u32(ix, 0x0c);
    out.sky = read_u32(ix, 0x10);
    out.collision = read_u32(ix, 0x14);
    auto classes = [&](std::size_t field, std::uint32_t size, std::vector<ClassRecord>& v) {
        const std::uint32_t n = read_u32(ix, field), at = read_u32(ix, field + 4);
        for (std::uint32_t i = 0; i < n && at + size * (i + 1) <= ix.size(); ++i) {
            const std::size_t r = at + static_cast<std::size_t>(size) * i;
            ClassRecord c;
            c.offset = read_u32(ix, r);
            c.id = read_u32(ix, r + 4);
            c.word2 = read_u32(ix, r + 8);
            c.word3 = read_u32(ix, r + 12);
            std::memcpy(c.textures.data(), ix.data() + r + 16, 16);
            if (size >= 48) std::memcpy(c.extra.data(), ix.data() + r + 32, 16);
            v.push_back(c);
        }
    };
    classes(0x18, 32, out.moby_classes);
    classes(0x20, 32, out.tie_classes);
    classes(0x28, 48, out.shrub_classes);
    for (int k = 0; k < static_cast<int>(TextureKind::Count); ++k) {
        const std::size_t field = 0x30 + 8 * static_cast<std::size_t>(k);
        const std::uint32_t n = read_u32(ix, field), at = read_u32(ix, field + 4);
        for (std::uint32_t i = 0; i < n && at + 16 * (i + 1) <= ix.size(); ++i) {
            TextureRecord t;
            t.texels = read_u32(ix, at + 16 * i);
            const std::uint32_t wh = read_u32(ix, at + 16 * i + 4), p = read_u32(ix, at + 16 * i + 8), m = read_u32(ix, at + 16 * i + 12);
            t.width = static_cast<std::uint16_t>(wh);
            t.height = static_cast<std::uint16_t>(wh >> 16);
            t.levels = static_cast<std::uint16_t>(p);
            t.palette = static_cast<std::uint16_t>(p >> 16);
            t.mip2 = static_cast<std::uint16_t>(m);
            t.word3_hi = static_cast<std::uint16_t>(m >> 16);
            out.textures[static_cast<std::size_t>(k)].push_back(t);
        }
    }
    out.texel_base = read_u32(ix, 0x60);
    out.particle_bank = read_u32(ix, 0x64);
    out.effect_bank = read_u32(ix, 0x68);
    return true;
}

bool decode_texture(const LevelCore& core, const TextureRecord& t, Texture& out, std::string& error) {
    out = Texture{};
    out.width = t.width;
    out.height = t.height;
    const std::size_t w = t.width, h = t.height;
    if (w == 0 || h == 0 || w > 1024 || h > 1024) {
        error = "a texture of an odd size";
        return false;
    }
    const std::size_t pal = static_cast<std::size_t>(t.palette) * 256;
    if (pal + 1024 > core.gs_ram.size()) {
        error = "a texture's palette is past gs_ram";
        return false;
    }
    std::memcpy(out.palette.data(), core.gs_ram.data() + pal, 1024);
    if (t.levels == 0) return true;  // (its texels elsewhere)
    if (t.levels > 3) {
        error = "a texture with more than three mips";
        return false;
    }
    // mips 0 and 1: core_data
    const std::size_t at = static_cast<std::size_t>(core.texel_base) + t.texels;
    const std::size_t n0 = w * h, n1 = t.levels >= 2 ? (w / 2) * (h / 2) : 0;
    if (at + n0 + n1 > core.data.size()) {
        error = "a texture's texels are past core_data";
        return false;
    }
    const auto* d = core.data.data() + at;
    out.mips.emplace_back(d, d + n0);
    if (n1 != 0) out.mips.emplace_back(d + n0, d + n0 + n1);
    // mip 2: the gs_ram entry at its page (T8, a quarter of the size)
    if (t.levels >= 3) {
        const std::size_t off = static_cast<std::size_t>(t.mip2) * 256, mw = w / 4, mh = h / 4;
        for (const GsRamEntry& e : core.gs_ram_table) {
            if (e.offset != off || e.psm != 0x13 || e.width != mw || e.height != mh || off + mw * mh > core.gs_ram.size()) continue;
            out.mips.emplace_back(core.gs_ram.data() + off, core.gs_ram.data() + off + mw * mh);
            break;
        }
    }
    return true;
}

bool decode_bank_texture(const LevelCore& core, TextureKind kind, std::size_t index, Texture& out, std::string& error) {
    out = Texture{};
    out.index = static_cast<std::uint32_t>(index);
    const bool particle = kind == TextureKind::Particle;
    const std::size_t field = particle ? 0x50 : 0x58;
    const std::uint32_t n = read_u32(core.index, field), at = read_u32(core.index, field + 4);
    if (index >= n) {
        error = "no such texture";
        return false;
    }
    const std::size_t e = at + 16 * index;
    const std::size_t bank = particle ? core.particle_bank : core.effect_bank;
    const std::size_t pal = bank + read_u32(core.index, e), tx = bank + read_u32(core.index, e + (particle ? 8 : 4));
    const std::int32_t w = static_cast<std::int32_t>(read_u32(core.index, e + (particle ? 12 : 8)));
    const std::int32_t h = particle ? w : static_cast<std::int32_t>(read_u32(core.index, e + 12));
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024 || pal + 1024 > core.data.size() || tx + static_cast<std::size_t>(w * h) > core.data.size()) {
        error = "a particle's or effect's texture is odd";
        return false;
    }
    out.width = static_cast<std::uint32_t>(w);
    out.height = static_cast<std::uint32_t>(h);
    std::memcpy(out.palette.data(), core.data.data() + pal, 1024);
    out.mips.emplace_back(core.data.data() + tx, core.data.data() + tx + static_cast<std::size_t>(w * h));
    return true;
}

}  // namespace rac3::formats
