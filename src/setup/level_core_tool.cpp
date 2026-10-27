// rac3-levelcore: a level's container and core as src/formats decodes them (docs/formats/level-core.md). Host tooling
// (openly invented, no original function), built with the setup's programs.
//
//   rac3-levelcore info <iso> <level> [classes] [textures] [gsram]   the container, the primary's ranges, the index
//   rac3-levelcore export <iso> <out_dir> [level ...]                the textures as rac1's MRPT (default: every level)
//   rac3-levelcore texcheck <out_dir> <level> <texdump> [from_id]    the GS replica's decodes found among the exported
//   rac3-levelcore ramcheck <iso> <level> <ramdump>                  core_data and the class tables found in EE RAM
//
// texdump: what tools/gdb/dump_gs_textures.py writes from a running rac3-native (the GS replica's decoded textures).
// ramdump: RAC3_RAMDUMP=<frame>,<file> of a headless run (32 MB of EE RAM, then the scratchpad).
#include <formats/level_container.h>
#include <formats/level_core.h>
#include <formats/mrp_textures.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;
using namespace rac3::formats;

namespace {

int usage() {
    std::fprintf(stderr,
                 "usage: rac3-levelcore info <iso> <level> [classes] [textures] [gsram]\n"
                 "       rac3-levelcore export <iso> <out_dir> [level ...]\n"
                 "       rac3-levelcore texcheck <out_dir> <level> <texdump> [from_id]\n"
                 "       rac3-levelcore ramcheck <iso> <level> <ramdump>\n");
    return 2;
}

bool load_level(const Disc& disc, int level, LevelFiles& files, LevelCore& core) {
    std::string err;
    if (!read_level_files(disc, level, files, err) || !read_level_core(files, core, err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return false;
    }
    return true;
}

// ---- info ----

// the first words of a class's data in core_data (its header), for the layouts in the doc
void class_head(const LevelCore& c, std::uint32_t off, int words) {
    for (int i = 0; i < words; ++i) std::printf(" %08x", read_u32(c.data, static_cast<std::size_t>(off) + 4 * static_cast<std::size_t>(i)));
}

int info(const Disc& disc, int level, bool classes, bool textures, bool gsram) {
    LevelFiles f;
    LevelCore c;
    if (!load_level(disc, level, f, c)) return 1;
    const LevelEntry& e = f.entry;
    std::printf("level %d: AUDIO %u (%u), LEVEL %u (%u), SCENE %u (%u)\n", level, e.audio_sector, e.audio_sectors, e.level_sector, e.level_sectors,
                e.scene_sector, e.scene_sectors);
    const LevelHeader& h = f.header;
    std::printf("LEVEL header: size 0x%x base %u level %u +0xc %u\n", h.size, h.base, h.level, h.unknown_0c);
    auto fr = [](const char* n, const FileRange& r) { std::printf("  %-12s sector +0x%x, 0x%x sectors\n", n, r.sector, r.sectors); };
    fr("primary", h.primary);
    fr("sound_bank", h.sound_bank);
    fr("gameplay", h.gameplay);
    fr("occlusion", h.occlusion);
    for (int k = 0; k < 3; ++k) {
        fr("chunk", h.chunks[k]);
        fr("chunk_bank", h.chunk_banks[k]);
    }
    static const char* const rn[] = {"overlay", "core_index", "gs_ram", "hud_header", "hud_bank0", "hud_bank1", "hud_bank2", "hud_bank3", "hud_bank4", "core_data"};
    std::printf("primary: 0x%zx bytes\n", f.primary.size());
    for (int r = 0; r < static_cast<int>(PrimaryRange::Count); ++r) {
        const ByteRange& b = f.ranges[r];
        std::printf("  %-10s 0x%08x 0x%08x%s\n", rn[r], b.offset, b.size, b.size >= 16 && std::memcmp(f.primary.data() + b.offset, "WAD", 3) == 0 ? "  WAD LZ" : "");
    }
    std::printf("  +0x50      0x%08x 0x%08x\n", read_u32(f.primary, 0x50), read_u32(f.primary, 0x54));
    std::printf("index 0x%zx bytes, gs_ram 0x%zx, core_data 0x%zx\n", c.index.size(), c.gs_ram.size(), c.data.size());
    std::printf("index head:\n");
    for (std::size_t i = 0; i < 0xc0; i += 16)
        std::printf("  +0x%02zx %08x %08x %08x %08x\n", i, read_u32(c.index, i), read_u32(c.index, i + 4), read_u32(c.index, i + 8), read_u32(c.index, i + 12));
    std::printf("gs_ram table %zu; tfrags 0x%x occlusion 0x%x sky 0x%x collision 0x%x\n", c.gs_ram_table.size(), c.tfrags, c.occlusion, c.sky, c.collision);
    std::printf("classes: moby %zu, tie %zu, shrub %zu\n", c.moby_classes.size(), c.tie_classes.size(), c.shrub_classes.size());
    std::printf("textures:");
    for (int k = 0; k < static_cast<int>(TextureKind::Count); ++k)
        std::printf(" %s %zu", texture_kind_name(static_cast<TextureKind>(k)), c.textures[static_cast<std::size_t>(k)].size());
    std::printf("\ntexel base 0x%x, particle bank 0x%x, effect bank 0x%x\n", c.texel_base, c.particle_bank, c.effect_bank);
    if (c.tfrags != 0 || read_u32(c.data, c.tfrags + 4) != 0)
        std::printf("tfrag block: table +0x%x, %u tfrags\n", read_u32(c.data, c.tfrags), read_u32(c.data, c.tfrags + 4));
    if (classes) {
        auto list = [&](const char* kind, const std::vector<ClassRecord>& v, int words) {
            for (std::size_t i = 0; i < v.size(); ++i) {
                const ClassRecord& r = v[i];
                std::printf("%s %3zu: id %4u data 0x%08x w2 %x w3 %x tex", kind, i, r.id, r.offset, r.word2, r.word3);
                for (std::uint8_t t : r.textures) std::printf(" %02x", t);
                if (std::string(kind) == "shrub") {
                    std::printf(" extra");
                    for (std::uint8_t t : r.extra) std::printf(" %02x", t);
                }
                if (r.offset != 0) {
                    std::printf("\n      head");
                    class_head(c, r.offset, words);
                }
                std::printf("\n");
            }
        };
        list("moby", c.moby_classes, 20);
        list("tie", c.tie_classes, 24);
        list("shrub", c.shrub_classes, 20);
    }
    if (textures) {
        for (int k = 0; k < 4; ++k)
            for (std::size_t i = 0; i < c.textures[static_cast<std::size_t>(k)].size(); ++i) {
                const TextureRecord& t = c.textures[static_cast<std::size_t>(k)][i];
                std::printf("%s tex %3zu: texels 0x%06x %4ux%-4u levels %u palette %04x mip2 %04x hi %04x\n", texture_kind_name(static_cast<TextureKind>(k)), i,
                            t.texels, t.width, t.height, t.levels, t.palette, t.mip2, t.word3_hi);
            }
        for (int k = 4; k < 6; ++k) {
            const std::size_t field = 0x30 + 8 * static_cast<std::size_t>(k);
            const std::uint32_t n = read_u32(c.index, field), at = read_u32(c.index, field + 4);
            for (std::uint32_t i = 0; i < n; ++i)
                std::printf("%s tex %3u: %08x %08x %08x %08x\n", texture_kind_name(static_cast<TextureKind>(k)), i, read_u32(c.index, at + 16 * i),
                            read_u32(c.index, at + 16 * i + 4), read_u32(c.index, at + 16 * i + 8), read_u32(c.index, at + 16 * i + 12));
        }
    }
    if (gsram)
        for (std::size_t i = 0; i < c.gs_ram_table.size(); ++i) {
            const GsRamEntry& g = c.gs_ram_table[i];
            std::printf("gs_ram %3zu: psm %02x %4ux%-4u offset 0x%06x dest 0x%08x\n", i, g.psm, g.width, g.height, g.offset, g.dest);
        }
    return 0;
}

// ---- export ----

std::string level_dir(int level) { return "level" + std::to_string(level); }

// a level's textures of one kind, in the index's order (every record, so that an index into the table is the file's)
bool kind_textures(const LevelCore& c, TextureKind k, std::vector<Texture>& out, int& odd) {
    out.clear();
    const auto& recs = c.textures[static_cast<std::size_t>(k)];
    const std::size_t n = (k == TextureKind::Particle || k == TextureKind::Effect) ? read_u32(c.index, 0x30 + 8 * static_cast<std::size_t>(k)) : recs.size();
    for (std::size_t i = 0; i < n; ++i) {
        Texture t;
        std::string err;
        const bool ok = (k == TextureKind::Particle || k == TextureKind::Effect) ? decode_bank_texture(c, k, i, t, err) : decode_texture(c, recs[i], t, err);
        if (!ok) {
            ++odd;
            std::fprintf(stderr, "level %d %s texture %zu: %s\n", c.level, texture_kind_name(k), i, err.c_str());
            t = Texture{};
        }
        t.index = static_cast<std::uint32_t>(i);
        out.push_back(std::move(t));
    }
    return true;
}

int export_levels(const Disc& disc, const std::string& out_dir, std::vector<int> levels) {
    if (levels.empty())
        for (int l = 1; l < kLevelSlots; ++l)
            if (disc.level_entry(l).level_sector != 0) levels.push_back(l);
    int failed = 0, done = 0;
    std::size_t bytes = 0;
    for (int level : levels) {
        LevelFiles f;
        LevelCore c;
        if (!load_level(disc, level, f, c)) {
            ++failed;
            continue;
        }
        const fs::path world = fs::path(out_dir) / "world" / level_dir(level), moby = fs::path(out_dir) / "moby" / level_dir(level),
                       fx = fs::path(out_dir) / "fx" / level_dir(level);
        std::error_code ec;
        fs::create_directories(world, ec);
        fs::create_directories(moby, ec);
        fs::create_directories(fx, ec);
        struct {
            TextureKind kind;
            fs::path path;
        } const files[] = {{TextureKind::Tfrag, world / "textures_tfrag.mrpt"}, {TextureKind::Tie, world / "textures_tie.mrpt"},
                           {TextureKind::Shrub, world / "textures_shrub.mrpt"}, {TextureKind::Moby, moby / "textures.mrpt"},
                           {TextureKind::Particle, fx / "textures_particle.mrpt"}, {TextureKind::Effect, fx / "textures_effect.mrpt"}};
        int odd = 0;
        for (const auto& fl : files) {
            std::vector<Texture> t;
            kind_textures(c, fl.kind, t, odd);
            std::string err;
            if (!write_textures(fl.path.string(), t, err)) {
                std::fprintf(stderr, "%s\n", err.c_str());
                ++failed;
            }
            bytes += fs::file_size(fl.path, ec);
        }
        if (odd != 0) ++failed;
        ++done;
    }
    std::printf("%d levels exported to %s (%.1f MB)%s\n", done, out_dir.c_str(), static_cast<double>(bytes) / 1048576.0, failed != 0 ? ", with errors" : "");
    return failed == 0 ? 0 : 1;
}

// ---- texcheck ----

std::vector<std::uint8_t> load_file(const std::string& path) {
    std::vector<std::uint8_t> b;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return b;
    std::uint8_t buf[1 << 16];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) b.insert(b.end(), buf, buf + n);
    std::fclose(f);
    return b;
}

std::uint64_t fnv(const std::uint32_t* p, std::size_t n) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

// texdump (tools/gdb/dump_gs_textures.py): "RAC3GST2", u32 count; per texture: u64 tex0, u64 texa, u32 w, u32 h, u64 the
// decode's id, w*h u32 colours (the replica's decode). `from_id`: only the decodes from that one on (a run's later part).
// The images at TBP 0 (the frame read back as T8 by the screen effects) are not textures and are left out.
int texcheck(const std::string& out_dir, int level, const std::string& dump_path, std::uint64_t from_id) {
    // every exported mip of the level, as the replica would decode it (T8 through its CT32 palette), by content
    struct Ref {
        std::string kind;
        std::uint32_t index, mip;
    };
    std::unordered_map<std::uint64_t, std::vector<Ref>> by_hash;
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> sizes;
    std::map<std::string, std::set<std::uint32_t>> exported;  // kind -> textures with mips
    const struct {
        const char* kind;
        fs::path path;
    } files[] = {{"tfrag", fs::path(out_dir) / "world" / level_dir(level) / "textures_tfrag.mrpt"},
                 {"tie", fs::path(out_dir) / "world" / level_dir(level) / "textures_tie.mrpt"},
                 {"shrub", fs::path(out_dir) / "world" / level_dir(level) / "textures_shrub.mrpt"},
                 {"moby", fs::path(out_dir) / "moby" / level_dir(level) / "textures.mrpt"},
                 {"particle", fs::path(out_dir) / "fx" / level_dir(level) / "textures_particle.mrpt"},
                 {"effect", fs::path(out_dir) / "fx" / level_dir(level) / "textures_effect.mrpt"}};
    for (const auto& fl : files) {
        std::vector<Texture> tex;
        std::string err;
        if (!read_textures(fl.path.string(), tex, err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        for (const Texture& t : tex)
            for (std::size_t m = 0; m < t.mips.size(); ++m) {
                const std::uint32_t w = t.width >> m, h = t.height >> m;
                std::vector<std::uint32_t> rgba(static_cast<std::size_t>(w) * h);
                for (std::size_t i = 0; i < rgba.size() && i < t.mips[m].size(); ++i) rgba[i] = palette_colour(t, t.mips[m][i]);
                by_hash[fnv(rgba.data(), rgba.size())].push_back({fl.kind, t.index, static_cast<std::uint32_t>(m)});
                sizes[{w, h}]++;
                exported[fl.kind].insert(t.index);
            }
    }
    const std::vector<std::uint8_t> d = load_file(dump_path);
    if (d.size() < 12 || std::memcmp(d.data(), "RAC3GST2", 8) != 0) {
        std::fprintf(stderr, "%s: not a texture dump\n", dump_path.c_str());
        return 1;
    }
    std::uint32_t n = 0;
    std::memcpy(&n, d.data() + 8, 4);
    std::size_t at = 12;
    int t8 = 0, found = 0, other_size = 0, not_found = 0, frame = 0, earlier = 0;
    std::map<std::string, std::set<std::uint32_t>> matched;
    int by_mip[4] = {};
    std::set<std::uint64_t> seen;
    for (std::uint32_t i = 0; i < n; ++i) {
        std::uint64_t tex0 = 0, texa = 0;
        std::uint32_t w = 0, h = 0;
        std::uint64_t id = 0;
        if (at + 32 > d.size()) break;
        std::memcpy(&tex0, d.data() + at, 8);
        std::memcpy(&texa, d.data() + at + 8, 8);
        std::memcpy(&w, d.data() + at + 16, 4);
        std::memcpy(&h, d.data() + at + 20, 4);
        std::memcpy(&id, d.data() + at + 24, 8);
        at += 32;
        const std::size_t np = static_cast<std::size_t>(w) * h;
        if (at + 4 * np > d.size()) break;
        const auto* px = reinterpret_cast<const std::uint32_t*>(d.data() + at);
        at += 4 * np;
        const std::uint32_t psm = static_cast<std::uint32_t>((tex0 >> 20) & 0x3f), cpsm = static_cast<std::uint32_t>((tex0 >> 51) & 0xf);
        if (psm != 0x13 || cpsm != 0) continue;  // (T8 with a CT32 CLUT: the level's textures)
        if (id < from_id) {
            ++earlier;
            continue;
        }
        if ((tex0 & 0x3fff) == 0) {
            ++frame;
            continue;
        }
        const std::uint64_t hash = fnv(px, np);
        if (!seen.insert(hash).second) continue;  // (one image decoded under several TEX0s)
        ++t8;
        const auto it = by_hash.find(hash);
        if (it != by_hash.end()) {
            ++found;
            for (const Ref& r : it->second) matched[r.kind].insert(r.index);
            ++by_mip[std::min<std::uint32_t>(it->second.front().mip, 3)];
        } else if (sizes.count({w, h}) == 0) {
            ++other_size;
        } else {
            ++not_found;
            if (std::getenv("RAC3_TEXCHECK_VERBOSE") != nullptr)
                std::printf("  not found: tex0 %016" PRIx64 " (tbp %04x cbp %04x) %ux%u id %" PRIu64 "\n", tex0, static_cast<unsigned>(tex0 & 0x3fff),
                            static_cast<unsigned>((tex0 >> 37) & 0x3fff), w, h, id);
        }
    }
    std::printf("level %d: %zu textures in the dump (%d T8 decoded before id %" PRIu64 ", %d of the frame at TBP 0 left out); %d distinct T8 (CT32 CLUT) "
                "images: %d exported ones, %d of an exported size not found, %d of other sizes\n",
                level, static_cast<std::size_t>(n), earlier, from_id, frame, t8, found, not_found, other_size);
    std::printf("  the exported ones by mip: 0: %d, 1: %d, 2: %d\n", by_mip[0], by_mip[1], by_mip[2]);
    for (const auto& [kind, set] : exported)
        std::printf("  %-8s %3zu of %3zu exported textures seen in the replica\n", kind.c_str(), matched[kind].size(), set.size());
    return 0;
}

// ---- ramcheck ----

// The level's core as the game holds it in EE RAM: the index is not kept (the load turns it into its own tables), so
// core_data is found by its texels (which the load leaves as they are: the textures' mips 0 and 1 are sent from there),
// then each region compared as it is on the disc, and the class tables' pointers (core_data's base + the record's offset)
// looked for.
int ramcheck(const Disc& disc, int level, const std::string& dump_path) {
    LevelFiles f;
    LevelCore c;
    if (!load_level(disc, level, f, c)) return 1;
    std::vector<std::uint8_t> ram = load_file(dump_path);
    if (ram.size() < 32u * 1024 * 1024) {
        std::fprintf(stderr, "%s: not an EE RAM dump\n", dump_path.c_str());
        return 1;
    }
    ram.resize(32u * 1024 * 1024);
    std::printf("level %d against %s:\n", level, dump_path.c_str());
    // core_data's base: where the texel block's first 1 KB is, less the texel base
    const std::size_t probe = c.texel_base;
    if (probe + 1024 > c.data.size()) return 1;
    const auto it = std::search(ram.begin(), ram.end(), c.data.begin() + static_cast<std::ptrdiff_t>(probe), c.data.begin() + static_cast<std::ptrdiff_t>(probe + 1024));
    if (it == ram.end() || static_cast<std::size_t>(it - ram.begin()) < probe) {
        std::printf("  the texels are not in RAM\n");
        return 1;
    }
    const std::size_t base = static_cast<std::size_t>(it - ram.begin()) - probe;
    std::printf("  core_data at 0x%07zx (to 0x%07zx)\n", base, base + c.data.size());
    if (base + c.data.size() > ram.size()) return 1;
    // its regions, by 64-byte pieces as on the disc
    std::vector<std::pair<std::uint32_t, std::string>> regions = {{c.tfrags, "tfrags"},       {c.occlusion, "occlusion"},
                                                                  {c.sky, "sky"},             {c.collision, "collision"},
                                                                  {c.texel_base, "texels"},   {c.particle_bank, "particle bank"},
                                                                  {c.effect_bank, "effect bank"}};
    auto first = [](const std::vector<ClassRecord>& v) {
        std::uint32_t m = 0xffffffffu;
        for (const ClassRecord& r : v)
            if (r.offset != 0) m = std::min(m, r.offset);
        return m;
    };
    if (first(c.moby_classes) != 0xffffffffu) regions.push_back({first(c.moby_classes), "moby classes"});
    if (first(c.tie_classes) != 0xffffffffu) regions.push_back({first(c.tie_classes), "tie classes"});
    if (first(c.shrub_classes) != 0xffffffffu) regions.push_back({first(c.shrub_classes), "shrub classes"});
    std::sort(regions.begin(), regions.end());
    regions.push_back({static_cast<std::uint32_t>(c.data.size()), "end"});
    for (std::size_t r = 0; r + 1 < regions.size(); ++r) {
        const std::size_t a = regions[r].first, b = regions[r + 1].first;
        std::size_t same = 0, total = 0;
        for (std::size_t o = a; o < b; o += 64, ++total) {
            const std::size_t n = std::min<std::size_t>(64, b - o);
            if (std::memcmp(ram.data() + base + o, c.data.data() + o, n) == 0) ++same;
        }
        std::printf("  %-14s +0x%07zx..0x%07zx: %5.1f%% as on the disc\n", regions[r].second.c_str(), a, b, total ? 100.0 * static_cast<double>(same) / static_cast<double>(total) : 0.0);
    }
    // the textures' mips 0 and 1 where the game sends them from
    for (int k = 0; k < 4; ++k) {
        int same = 0, with = 0;
        for (const TextureRecord& t : c.textures[static_cast<std::size_t>(k)]) {
            if (t.levels == 0) continue;
            ++with;
            const std::size_t o = static_cast<std::size_t>(c.texel_base) + t.texels, n = static_cast<std::size_t>(t.width) * t.height * (t.levels >= 2 ? 5 : 4) / 4;
            if (o + n <= c.data.size() && std::memcmp(ram.data() + base + o, c.data.data() + o, n) == 0) ++same;
        }
        std::printf("  %-6s textures' mips 0 and 1 as decoded: %d of %d\n", texture_kind_name(static_cast<TextureKind>(k)), same, with);
    }
    // the class tables: the pointers (base + offset) of the classes with data, in the index's order (the records with no
    // data in this level left out), one word each
    auto pointers = [&](const char* kind, const std::vector<ClassRecord>& v) {
        std::vector<std::uint32_t> want;
        for (const ClassRecord& r : v)
            if (r.offset != 0) want.push_back(static_cast<std::uint32_t>(base + r.offset));
        if (want.empty()) return;
        bool shown = false;
        for (std::size_t a = 0; a + 4 * want.size() <= ram.size(); a += 4) {
            std::uint32_t w;
            std::memcpy(&w, ram.data() + a, 4);
            if (w != want[0]) continue;
            std::size_t same = 0;
            for (std::size_t i = 0; i < want.size(); ++i) {
                std::memcpy(&w, ram.data() + a + 4 * i, 4);
                if (w == want[i]) ++same;
            }
            if (same * 2 < want.size()) continue;
            std::printf("  %-5s class pointers at 0x%07zx: %zu of the %zu classes with data (of %zu records)\n", kind, a, same, want.size(), v.size());
            shown = true;
        }
        if (!shown) std::printf("  %-5s class pointers: no table found\n", kind);
    };
    pointers("moby", c.moby_classes);
    pointers("tie", c.tie_classes);
    pointers("shrub", c.shrub_classes);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    const std::string cmd = argv[1];
    std::string err;
    if (cmd == "texcheck") {
        if (argc != 5 && argc != 6) return usage();
        return texcheck(argv[2], std::atoi(argv[3]), argv[4], argc == 6 ? std::strtoull(argv[5], nullptr, 10) : 0);
    }
    if (argc < 4) return usage();
    Disc disc;
    if (!disc.open(argv[2], err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    if (cmd == "info") {
        bool classes = false, textures = false, gsram = false;
        for (int i = 4; i < argc; ++i) {
            const std::string a = argv[i];
            classes |= a == "classes";
            textures |= a == "textures";
            gsram |= a == "gsram";
        }
        return info(disc, std::atoi(argv[3]), classes, textures, gsram);
    }
    if (cmd == "export") {
        std::vector<int> levels;
        for (int i = 4; i < argc; ++i) levels.push_back(std::atoi(argv[i]));
        return export_levels(disc, argv[3], levels);
    }
    if (cmd == "ramcheck") {
        if (argc != 5) return usage();
        return ramcheck(disc, std::atoi(argv[3]), argv[4]);
    }
    return usage();
}
