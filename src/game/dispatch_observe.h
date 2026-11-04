// (host) An observer of the calls dispatch_tr makes (src/game/dispatch.h): kept out of dispatch.h, which the generated code
// includes (a change there rebuilds the level's unit).
#pragma once

#include <cstdint>

namespace rac3 {

// The original's jalr and a hand port's call by address, before (`after` false) and after each; it changes nothing of the game's
// state (M8: the HUD's elements, src/render/hud_wide.h). nullptr: none.
using TrCallObserver = void (*)(uint32_t addr, uint64_t a0, bool after);
extern TrCallObserver g_tr_call_observer;

}  // namespace rac3
