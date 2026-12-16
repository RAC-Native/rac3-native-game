// The collision queries (the segment, the sphere, the capsule, the mobys a sphere touches, the hero's mesh) on every level: the engine's
// one copy (rac/collision, engine/docs/shared-collision.md) at their hook points, in place of the generated ones. Host code.
//   RAC3_PERF_COLLISION=0   the originals
#pragma once

#include <game/dispatch.h>

#include <cstdint>

namespace rac3::perf::collision {

void install();

// The five hooks, for the host's check against the originals (src/host/port_check.h)
struct Query {
    uint32_t addr;
    const char* name;
    HookFn hook;
};
const Query* queries(int* count);

}  // namespace rac3::perf::collision
