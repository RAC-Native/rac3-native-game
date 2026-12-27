#include <native/level_adapter.h>

#include <formats/generated_pack.h>
#include <formats/mrp_textures.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <host/gs_display.h>
#include <mrp/world_assets.h>
#include <render/mrp_world_scene.h>
#include <runtime/gs/gs_emu.h>

#include <chrono>
#include <cstdio>
#include <utility>

namespace rac3::native {
namespace {
namespace L = rac::level;
using Clock = std::chrono::steady_clock;

// Level 1's symbols, relocated for the current overlay (engine/docs/native-level.md).
L::GcTables tables_here() {
    L::GcTables t;
    t.tie_count = lv_addr(0x1e0f50);
    t.tie_classes = lv_addr(0x23c580);
    t.tie_instances = lv_addr(0x1e0f54);
    t.tie_places = lv_addr(0x1e0f5c);
    t.tie_colours = lv_addr(0x1e0f64);
    t.tie_most = lv_addr(0x1e0f94);
    t.tie_cutout = 0x40 / 128.0f;    // TEST 0x5340b in world_tie_hand.cpp
    t.shrub_cutout = 0x20 / 128.0f;  // TEST 0x5320b at LV(0x1d9f20), opaque and clipped programs
    t.tie_matrices = lv_addr(0x1daaf0);  // the UV matrices read by 0x4b2aa0 and 0x4b0990
    t.shrub_count = lv_addr(0x1e0e40);
    t.shrub_classes = lv_addr(0x2384f0);
    t.shrub_places = lv_addr(0x1e0e50);
    t.shrub_colours = lv_addr(0x1e0e54);
    t.shrub_most = lv_addr(0x1e0e58);
    t.shrub_corners = lv_addr(0x2eee60);
    t.terrain = lv_addr(0x1e0f10);
    t.terrain_count = lv_addr(0x1e0f14);
    t.terrain_lods = lv_addr(0x1e0f30);
    t.terrain_most = lv_addr(0x1e0f40);
    t.zones = lv_addr(0x1ea8c0);
    t.camera = lv_addr(0x1e2900);
    t.projection = lv_addr(0x1e7600);
    t.fog_colour = lv_addr(0x1e7850);
    t.fog_step = 4;
    t.fog_range = lv_addr(0x1e7828);
    t.fog_clear = lv_addr(0x1e7838);
    return t;
}

bool read_files(int number, L::GcSource& src, std::string& error) {
    const std::string dir = mrpw::world_asset_dir() + "/" + mrpw::level_dir_name(number) + "/";
    std::vector<uint8_t> bytes;
    mrpw::World world;
    if (!generated::read(dir + "world.mrpw", bytes) || !mrpw::read_world(bytes.data(), bytes.size(), world) || world.level != number) {
        error = "cannot read " + dir + "world.mrpw";
        return false;
    }
    // The game's upload has already replaced the names in RAM with GS addresses.
    L::names_of(world, src);
    src.textures = std::make_shared<L::OwnTextures>();
    const auto read = [&](L::Kind kind, const char* file) {
        const auto path = dir + file;
        auto& textures = src.textures->of[kind];
        if (!generated::read(path, bytes)) {
            error = "cannot read " + path;
            return false;
        }
        if (!rac::formats::read_textures(bytes.data(), bytes.size(), path, textures, error)) return false;
        for (uint32_t i = 0; i < textures.size(); ++i) textures[i].index = i;
        return true;
    };
    return read(L::kTerrain, "textures_tfrag.mrpt") && read(L::kTies, "textures_tie.mrpt") && read(L::kShrubs, "textures_shrub.mrpt");
}

template<class T>
size_t bytes(const std::vector<T>& v) { return v.size() * sizeof(T); }

// Payload sizes, excluding allocator overhead and the mutable game-thread copy.
size_t model_bytes(const L::LevelModel& m) {
    const auto& g = m.mesh;
    size_t n = bytes(m.instances) + bytes(m.classes) + bytes(m.placements) + bytes(m.boxes) + bytes(m.stand_ins) +
               bytes(m.meshes) + bytes(m.shines) + bytes(m.colours) + bytes(g.vertices) + bytes(g.indices) + bytes(g.terrain) +
               bytes(g.ranges) + bytes(g.shine_vertices) + bytes(g.shine_indices) + bytes(g.shine_ranges);
    for (const auto& bank : m.textures->of) {
        n += bytes(bank);
        for (const auto& texture : bank)
            for (const auto& mip : texture.mips) n += bytes(mip);
    }
    return n;
}
}  // namespace

bool Level::ready(std::span<const uint8_t> ram) {
    if (!lv_here() || dispatch_front() || ram.empty()) return false;
    if (number == dispatch_overlay() && generation == lv_generation()) {
        if (!gc.model) return false;  // failed on this load
        if (!gc.is_other(ram, tables)) return true;
    }
    number = dispatch_overlay();
    generation = lv_generation();
    gc = {};
    tables = tables_here();
    L::GcSource source;
    std::string error;
    const auto start = Clock::now();
    if (read_files(number, source, error)) {
        // The GIF worker may still be uploading the far shrubs' images.
        host::gs_display_sync();
        L::far_pictures(ram, {gs::gs_global().vram(), 4u << 20}, tables, source);
        if (gc.load(ram, tables, std::move(source), error)) {
            const auto& m = *gc.model;
            std::fprintf(stderr, "[native-world] level %d: %zu classes, %zu instances, %zu classes/chunks omitted, %zu triangles without texture, "
                                 "%.2f ms load, %zu model bytes\n", number, m.classes.size(), m.instances.size(), gc.left_out.size(),
                         m.mesh.left_out, std::chrono::duration<double, std::milli>(Clock::now() - start).count(), model_bytes(m));
            for (const auto& why : gc.left_out) std::fprintf(stderr, "[native-world] level %d omitted %s\n", number, why.c_str());
            return true;
        }
    }
    std::fprintf(stderr, "[native-world] level %d unavailable: %s\n", number, error.c_str());
    return false;
}

}  // namespace rac3::native
