// The earlier games' saves on the memory card: Ratchet & Clank 1's and 2's, which the game looks for when its title screen
// closes and when the player picks the "Employee Special Discount" row of a vendor (step 4 of 0x4be628 and 0x4be2f8; the
// result's bits in 0x1426a8: 0x40 RAC1's, 0x80 RAC2's) and rewards: 10 % off
// weapons and mods for a RAC1 save with the Hologuise, five of RAC2's weapons free, each for a RAC2 save that owns it (kept in RAC3's own
// save; the engine's docs/other-games.md section 5). See earlier_saves.cpp.
#pragma once

namespace rac3::host {

// After the card is inserted and the preferences read (`earlier_saves 0` in advanced_options.txt: none looked for). A headless run shows them only when RAC3_RC1_SAVES / RAC3_RC2_SAVES name them (deterministic).
void earlier_saves_show(bool headless);

}  // namespace rac3::host
