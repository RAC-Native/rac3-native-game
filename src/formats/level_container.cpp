// See level_container.h.
#include <formats/level_container.h>
#include <formats/wad_lz.h>

#include <cstring>

namespace rac3::formats {

std::uint32_t read_u32(const std::vector<std::uint8_t>& b, std::size_t at) {
    std::uint32_t v = 0;
    if (at + 4 <= b.size()) std::memcpy(&v, b.data() + at, 4);
    return v;
}

bool Disc::open(const std::string& path, std::string& error) {
    if (!file_.open(path)) {
        error = "cannot open " + path;
        return false;
    }
    if (!read(kTocSector, kTocSize, toc_)) {
        error = path + ": too short for the TOC";
        return false;
    }
    return true;
}

bool Disc::read(std::uint64_t sector, std::uint64_t n, std::vector<std::uint8_t>& out) const {
    const std::uint64_t at = sector * kSector;
    if (at + n > file_.size()) return false;
    const auto* p = reinterpret_cast<const std::uint8_t*>(file_.data()) + at;
    out.assign(p, p + n);
    return true;
}

LevelEntry Disc::level_entry(int level) const {
    LevelEntry e;
    if (level < 0 || level >= kLevelSlots) return e;
    const std::size_t at = kLevelTable + 0x18 * static_cast<std::size_t>(level);
    e.audio_sector = read_u32(toc_, at);
    e.audio_sectors = read_u32(toc_, at + 4);
    e.level_sector = read_u32(toc_, at + 8);
    e.level_sectors = read_u32(toc_, at + 12);
    e.scene_sector = read_u32(toc_, at + 16);
    e.scene_sectors = read_u32(toc_, at + 20);
    return e;
}

bool read_level_files(const Disc& disc, int level, LevelFiles& out, std::string& error) {
    out = LevelFiles{};
    out.level = level;
    out.entry = disc.level_entry(level);
    const std::string name = "level " + std::to_string(level);
    std::vector<std::uint8_t> h;
    if (out.entry.level_sector == 0 || !disc.read(out.entry.level_sector, kSector, h) || read_u32(h, 0) != 0x60) {
        error = name + ": no LEVEL header";
        return false;
    }
    LevelHeader& lh = out.header;
    lh.size = read_u32(h, 0);
    lh.base = read_u32(h, 4);
    lh.level = read_u32(h, 8);
    lh.unknown_0c = read_u32(h, 12);
    auto file = [&](std::size_t at) { return FileRange{read_u32(h, at), read_u32(h, at + 4)}; };
    lh.primary = file(0x10);
    lh.sound_bank = file(0x18);
    lh.gameplay = file(0x20);
    lh.occlusion = file(0x28);
    for (int k = 0; k < 3; ++k) {
        lh.chunks[k] = file(0x30 + 8 * static_cast<std::size_t>(k));
        lh.chunk_banks[k] = file(0x48 + 8 * static_cast<std::size_t>(k));
    }
    if (lh.primary.sectors == 0 ||
        !disc.read(static_cast<std::uint64_t>(lh.base) + lh.primary.sector, static_cast<std::uint64_t>(lh.primary.sectors) * kSector, out.primary)) {
        error = name + ": its primary file could not be read";
        return false;
    }
    // the head: word 0 the code records' offset (0x80), the ten ranges back to back
    if (read_u32(out.primary, 0) != 0x80) {
        error = name + ": the primary's head is not 0x80 bytes";
        return false;
    }
    for (int r = 0; r < static_cast<int>(PrimaryRange::Count); ++r) {
        ByteRange& b = out.ranges[r];
        b.offset = read_u32(out.primary, 8 * static_cast<std::size_t>(r));
        b.size = read_u32(out.primary, 8 * static_cast<std::size_t>(r) + 4);
        if (static_cast<std::uint64_t>(b.offset) + b.size > out.primary.size()) {
            error = name + ": a range of the primary is past its end";
            return false;
        }
    }
    return true;
}

bool primary_range(const LevelFiles& f, PrimaryRange r, std::vector<std::uint8_t>& out, std::string& error) {
    const ByteRange& b = f.ranges[static_cast<int>(r)];
    const std::uint8_t* p = f.primary.data() + b.offset;
    if (is_wad_lz(p, b.size)) {
        if (!wad_lz_decompress(p, b.size, out)) {
            error = "level " + std::to_string(f.level) + ": range " + std::to_string(static_cast<int>(r)) + " does not decompress";
            return false;
        }
    } else {
        out.assign(p, p + b.size);
    }
    return true;
}

bool read_chunk_tfrags(const Disc& disc, const LevelFiles& f, int k, std::vector<std::uint8_t>& out, std::string& error) {
    out.clear();
    const FileRange& r = f.header.chunks[k];
    if (r.sectors == 0) return true;
    std::vector<std::uint8_t> file;
    const std::string name = "level " + std::to_string(f.level) + " chunk " + std::to_string(k);
    if (!disc.read(static_cast<std::uint64_t>(f.header.base) + r.sector, static_cast<std::uint64_t>(r.sectors) * kSector, file)) {
        error = name + " could not be read";
        return false;
    }
    const std::uint32_t at = read_u32(file, 0);
    if (at + 16 > file.size() || !is_wad_lz(file.data() + at, file.size() - at) || !wad_lz_decompress(file.data() + at, file.size() - at, out)) {
        error = name + ": its tfrags do not decompress";
        return false;
    }
    return true;
}

}  // namespace rac3::formats
