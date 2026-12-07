// src/profiler/host_profiler.h — forwarding header (stage A2 of the shared engine, docs/architecture.md, engine/): the host's
// frame profiler lives in the engine now, engine/src/rac/profiler/ (rac::prof, the target rac::profiler), rac3's code apart from
// names. RAC3's stages, workers and counters are src/rac_game/profiler_zones.def; every variable keeps its name
// (RAC3_PROFILER_DUMP, RAC3_PROFILER_CSV, RAC3_PROFILER_TRACE, RAC3_PROF_DETAIL). RAC3's code keeps calling prof::... through the
// alias below. Its view is the debug menu's Profiler tab (src/_devtools/dev_profiler.cpp).
#pragma once

#include <rac/profiler/host_profiler.h>

namespace rac3 {
namespace prof = ::rac::prof;
}  // namespace rac3

#define RAC3_PROF_ZONE(stage) RAC_PROF_ZONE(stage)
