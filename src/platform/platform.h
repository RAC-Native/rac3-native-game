#pragma once
// src/platform/platform.h — forwarding header (stage A1 of the shared engine, docs/architecture.md "The engine"): the host's
// operating system (the coroutine, files, the player's folders, processes, threads, the process's resources) lives in the
// engine now, engine/src/rac/platform/ (rac::platform: platform.h, platform_posix.cpp, platform_win32.cpp; its
// docs/DESIGN.md section 7), rac3's code apart from names, with rac1-native-game's additions beside it. RAC3's code keeps
// calling platform::... through the alias below, and every variable keeps its name (RAC3_PERF_AFFINITY ...: the engine's
// RAC_ENV with RAC3's prefix). The coroutine stays ucontext (CMakeLists.txt: RAC_KNOB_COROUTINE 0).
//
// The engine's include path is given only to the targets outside the game's units (rac::platform linked PRIVATE): src/game's
// rac3_game, linked by the level units, keeps its flags: its one user here (lib/libmc.cpp) reaches the header by its place in
// the submodule, as the setup's exporters do by src/io/mapped_file.h. (-DRAC_ENGINE_DIR: those stay the submodule's.)
#if __has_include(<rac/platform/platform.h>)
#include <rac/platform/platform.h>
#else
#include "../../engine/src/rac/platform/platform.h"
#endif

namespace rac3 {
namespace platform = ::rac::platform;
}  // namespace rac3
