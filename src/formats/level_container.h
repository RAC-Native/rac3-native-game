// The disc's level container (docs/reversing/level_load.md, docs/formats/level-core.md): the TOC at sector 1001, the
// level table at TOC + 0x7400 + 0x18 L (AUDIO, LEVEL, SCENE headers), a LEVEL header's files (the primary, the sound
// bank, the gameplay file, the occlusion, the chunks), and the primary's byte ranges (Going Commando's data WAD: the
// overlay, core_index, gs_ram, the HUD's, core_data). Our own reader; host code (the setup's export, the dev tools).
#pragma once

#include <io/mapped_file.h>

#include <cstdint>
#include <string>
#include <vector>

namespace rac3::formats {

constexpr std::uint32_t kSector = 0x800;
constexpr std::uint32_t kTocSector = 1001;    // toc_read 0x13d2e0: 16 sectors to 0x160c40
constexpr std::uint32_t kTocSize = 0x8000;
constexpr std::uint32_t kLevelTable = 0x7400; // + 0x18 L
constexpr int kLevelSlots = 128;

// A level table entry: each header's sector and size in sectors (0: none)
struct LevelEntry {
    std::uint32_t audio_sector = 0, audio_sectors = 0;
    std::uint32_t level_sector = 0, level_sectors = 0;
    std::uint32_t scene_sector = 0, scene_sectors = 0;
};

// A file of the LEVEL header: (sector relative to the level's base, sectors)
struct FileRange {
    std::uint32_t sector = 0, sectors = 0;
};

// The LEVEL header (0x60 bytes; level_read_headers 0x13d310 keeps it at 0x1685e0). Going Commando's LEVELn.WAD header:
// +0x00 its size (0x60), +0x04 the base sector, +0x08 the level, +0x0c (0 on every level), then the files.
struct LevelHeader {
    std::uint32_t size = 0, base = 0, level = 0, unknown_0c = 0;
    FileRange primary;       // +0x10 ("data" in Going Commando): read by level_load_step state 0 to 0x1d4b50
    FileRange sound_bank;    // +0x18
    FileRange gameplay;      // +0x20: read by state 1 to 0x1d4b54
    FileRange occlusion;     // +0x28
    FileRange chunks[3];     // +0x30, +0x38, +0x40
    FileRange chunk_banks[3];// +0x48, +0x50, +0x58
};

// The primary's head (0x80 bytes): ten byte ranges (offset from the primary, size), the data WAD's of Going Commando
enum class PrimaryRange : int {
    Overlay = 0,     // the code records (load_overlay 0x13aff8: primary + primary[0])
    CoreIndex = 1,   // stored raw in RAC3 (WAD LZ in Going Commando)
    GsRam = 2,       // raw
    HudHeader = 3,
    HudBank0 = 4,    // .. HudBank4 = 8, WAD LZ
    CoreData = 9,    // WAD LZ
    Count = 10,
};
struct ByteRange {
    std::uint32_t offset = 0, size = 0;
};

// The disc image, mapped. The game's data is read by sector (the ISO9660 tree holds only the boot files).
class Disc {
public:
    bool open(const std::string& path, std::string& error);
    // `n` bytes from sector `sector`; false past the image's end
    bool read(std::uint64_t sector, std::uint64_t n, std::vector<std::uint8_t>& out) const;
    const std::vector<std::uint8_t>& toc() const { return toc_; }
    LevelEntry level_entry(int level) const;

private:
    MappedFile file_;
    std::vector<std::uint8_t> toc_;
};

struct LevelFiles {
    int level = 0;
    LevelEntry entry;
    LevelHeader header;
    std::vector<std::uint8_t> primary;           // the whole file, as level_load_step reads it
    ByteRange ranges[static_cast<int>(PrimaryRange::Count)];
};

// Level `level`'s LEVEL header and primary file. False, with `error`, when the disc's data is not as expected.
bool read_level_files(const Disc& disc, int level, LevelFiles& out, std::string& error);

// A primary range as a blob, WAD LZ decompressed when it is a WAD LZ stream.
bool primary_range(const LevelFiles& f, PrimaryRange r, std::vector<std::uint8_t>& out, std::string& error);

// Chunk k's tfrags (the LEVEL header's +0x30 + 8 k file: the offsets of its tfrags and its collision, WAD LZ each), decompressed;
// empty when the level has no chunk k.
bool read_chunk_tfrags(const Disc& disc, const LevelFiles& f, int k, std::vector<std::uint8_t>& out, std::string& error);

std::uint32_t read_u32(const std::vector<std::uint8_t>& b, std::size_t at);  // (0 past the end)

}  // namespace rac3::formats
