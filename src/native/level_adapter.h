#pragma once

#include <rac/level/gc_level.h>

namespace rac3::native {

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
