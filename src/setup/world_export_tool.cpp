// rac3-worldexport: each level's tfrags and shrub classes as rac1-native-game's world asset (src/formats/world_mrp.h,
// world.mrpw), its exporter's method (src/setup/world_trace.cpp: the packets' VU1 images built with the VIF, the shrub
// packets' kick programs traced on RAC3's ported shrub A). Run by the setup after the code generation (it links the
// generated shrub A program) into assets/generated/mrp/world/level<N>/; docs/formats/level-core.md "The world asset".
// Host tooling (openly invented, no original function).
//
//   rac3-worldexport <iso> <out_dir> [level ...] [--dump]   (default: every level; --dump prints what was decoded)
#include "world_trace.h"

#include <formats/level_container.h>
#include <formats/level_core.h>
#include <formats/world_mrp.h>
#include <mrp/world_assets.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace rac3;

#if defined(RAC_ANDROID_EXPORTERS)
extern "C" __attribute__((visibility("default"))) int rac_export_world(int argc, char** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc < 3) {
        std::fprintf(stderr, "usage: rac3-worldexport <iso> <out_dir> [level ...] [--dump]\n");
        return 2;
    }
    formats::Disc disc;
    std::string err;
    if (!disc.open(argv[1], err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    std::vector<int> levels;
    bool dump = false;
    for (int i = 3; i < argc; ++i) {
        if (std::string(argv[i]) == "--dump") dump = true;
        else levels.push_back(std::atoi(argv[i]));
    }
    if (levels.empty())
        for (int l = 1; l < formats::kLevelSlots; ++l)
            if (disc.level_entry(l).level_sector != 0) levels.push_back(l);
    int failed = 0, done = 0;
    size_t classes = 0, packets = 0, traced = 0, tfrags = 0, bytes = 0, tie_classes = 0, tie_packets = 0, tie_draws = 0, tie_traced = 0;
    int tt_notes = 0;
    for (int level : levels) {
        formats::LevelFiles f;
        formats::LevelCore core;
        if (!formats::read_level_files(disc, level, f, err) || !formats::read_level_core(f, core, err)) {
            std::fprintf(stderr, "level %d: %s\n", level, err.c_str());
            ++failed;
            continue;
        }
        mrpw::World w;
        std::vector<uint8_t> overlay;
        if (!formats::primary_range(f, formats::PrimaryRange::Overlay, overlay, err) || !mrpw::export_level(core, overlay, w, err, dump)) {
            std::fprintf(stderr, "level %d: %s\n", level, err.c_str());
            ++failed;
            continue;
        }
        for (int k = 0; k < 3; ++k) {
            std::vector<uint8_t> chunk;
            const size_t before = w.tfrags.size();
            if (!formats::read_chunk_tfrags(disc, f, k, chunk, err) || (!chunk.empty() && !mrpw::export_chunk(chunk, w, err))) {
                std::fprintf(stderr, "level %d: %s\n", level, err.c_str());
                ++failed;
            } else if (!chunk.empty()) {
                std::printf("level %d: chunk %d, %zu tfrags more (%zu)\n", level, k, w.tfrags.size() - before, w.tfrags.size());
            }
        }
        const fs::path dir = fs::path(argv[2]) / "world" / mrpw::level_dir_name(level);
        std::error_code ec;
        fs::create_directories(dir, ec);
        const fs::path file = dir / "world.mrpw";
        if (!mrpw::write_world(file.string(), w)) {
            std::fprintf(stderr, "level %d: cannot write %s\n", level, file.string().c_str());
            ++failed;
            continue;
        }
        size_t np = 0, nt = 0, tp = 0, td = 0, tt = 0;
        for (const auto& c : w.shrubs)
            for (const auto& p : c.packets) {
                ++np;
                if (p.kick_ok) ++nt;
            }
        for (const auto& c : w.ties)
            for (const auto& p : c.packets) {
                ++tp;
                for (const auto& dr : p.draws) {
                    ++td;
                    if (dr.kick_ok) ++tt;
                    else if (dump || tt_notes < 20) {
                        ++tt_notes;
                        std::fprintf(stderr, "level %d tie %d lod %u packet %u: set-up %03x draw %s: %s\n", level, c.o_class, p.lod, p.index_in_lod,
                                     dr.setups.empty() ? 0 : dr.setups[0], (dr.starts & 2) != 0 ? "002" : "000",
                                     dr.kick_note.c_str());
                    }
                }
            }
        if (nt != np) ++failed;  // (a tie draw not traced is not an error: the batch MRP's trace would not take it either, the draw is the program's)
        tie_classes += w.ties.size();
        tie_packets += tp;
        tie_draws += td;
        tie_traced += tt;
        classes += w.shrubs.size();
        packets += np;
        traced += nt;
        tfrags += w.tfrags.size();
        bytes += fs::file_size(file, ec);
        ++done;
    }
    std::printf("%d levels' worlds exported to %s/world (%.1f MB): %zu shrub classes, %zu packets (%zu traced), %zu tie classes, %zu packets, %zu draw records (%zu traced), %zu tfrags%s\n",
                done, argv[2], static_cast<double>(bytes) / 1048576.0, classes, packets, traced, tie_classes, tie_packets, tie_draws, tie_traced, tfrags,
                failed != 0 ? "; with errors" : "");
    return failed == 0 ? 0 : 1;
}
