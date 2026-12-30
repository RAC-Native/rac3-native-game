#include "crate_bridge.h"
#include <game/hand_ports.h>

namespace rac3 {

// orig: 0x0033a5c0
void crate_update(OrigRegs& regs) {
    static const crate::LocalCrate behaviour;
    crate::Game::Calls calls(regs);
    TranslatedCalls::Frame frame(calls, 0xa0, 0x60, 5);
    behaviour.update(crate::Box(regs.w(R_A0)), calls);
}

void crate_install() {
    if (!hand_ports::generated(kCrateName)) OverlayPort<kCrateUpdate>::install(kCrateHook);
}

} // namespace rac3
