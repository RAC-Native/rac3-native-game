// The PC's weapon actions (M21; rac1-native-game's Next / Previous Weapon, its #61): two actions of the PC version that are no PS2
// button, bound in controls.txt (`next_item`, `prev_item`; by default the mouse wheel and X: src/host/host_input.h) and given to
// the game beside the pad. Host code, outside src/game/ (no regeneration): it reads the game's state and calls the game's own
// functions between game frames, as the quick select does when it is let go (docs/input.md "Next and previous weapon").
//
//  - The quick select open (its HUD element, slot 3 of the element table 0x2e6110, updated by 0x41ab20): the ring's selection
//    (+0x74) moves to the next (previous) slot holding an item, as the D-pad moves it; the game equips it when Triangle is let go.
//  - Else, where the game could open the quick select (the conditions of its openers 0x503b68 / 0x4b5368), the next (previous) item of
//    the quick select's two rings (0x1d4c60, 0x1d4c80: 16 slots in turn) after the one in hand (0x1a5e08) is put in Ratchet's hand
//    as 0x41ab20 does when Triangle is let go: the switch counters 0x1a7d00..0x1a7d08, the item asked for 0x1a71d8, the recent
//    items 0x503930, the ammo clamped to the version's most; the item's model loaded first (0x429fc8 / 0x429db0) when it is not.
//    The quick select's three special items (0x24..0x26: not put in the hand, they set 0x1439f4) are passed over.
// With no press nothing here runs: the defaults (and every headless run without RAC3_HOST_INPUT) leave the game as it is.
#ifndef RAC3_ENHANCE_CONTROLS_H
#define RAC3_ENHANCE_CONTROLS_H

namespace rac3::enhance {

// Once a host frame, the host's thread, before the game's frames: the two actions held now (src/host/host_pad.cpp)
void controls_host_items(bool next, bool prev);
// After each host frame's game frames, on the game's thread: a new press of an action done
void controls_game_frame();

}  // namespace rac3::enhance

#endif
