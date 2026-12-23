// The original's indirect calls and the host's hook points in the generated code: the engine's (rac/ps2/dispatch.h, its group
// `dispatch`); what is RAC3's, the overlays' names and level 1's addresses on the other levels, is src/game/level_map.cpp's
// kDispatchGame. Overlays: 0 the boot module, N level N, kFrontAgain the front end read back, kAnyOverlay the core.
#pragma once

#include <game/lib/ee_regs.h>
#include <rac/ps2/dispatch.h>
