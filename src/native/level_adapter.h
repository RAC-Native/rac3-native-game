#pragma once

#include <rac/level/gc_level.h>

namespace rac3::native {

rac::level::GcTables tables_here();
bool textures_at(const std::string& path, std::vector<rac::formats::Texture>& out, std::string& error);
// Sun casters read off-thread with no EE view. The picture run matches the active ground on the game thread.
bool read_world_files(int number, rac::level::GcSource& src, std::string& error,
                      std::span<const uint8_t> ram = {}, const rac::level::GcTables* tables = nullptr);

// The game thread owns the live records. Only the immutable model crosses to the renderer.
struct Level {
    int number = -1;
    uint32_t generation = 0;
    uint32_t failed_ground = 0, failed_count = 0;
    rac::level::GcTables tables;
    rac::level::GcLevel gc;

    bool ready(std::span<const uint8_t> ram);
};

}  // namespace rac3::native
