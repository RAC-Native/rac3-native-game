// The earlier games' saves on the memory card: Ratchet & Clank 1's and 2's, which the game looks for before a new game (0x39c6d8, the
// result's bits in 0x1426a8: 0x40 and up RAC1's, 0x80 and up RAC2's) and rewards. See earlier_saves.cpp.
#pragma once

namespace rac3::host {

// After the card is inserted. A headless run shows them only when RAC3_RC1_SAVES / RAC3_RC2_SAVES name them (deterministic).
void earlier_saves_show(bool headless);

}  // namespace rac3::host
