// The PC's weapon actions (M21; rac1-native-game's Next / Previous Weapon, its #61): two actions of the PC version that are no PS2
// button, bound in controls.txt (`next_item`, `prev_item`; by default the mouse wheel and X: src/host/game_input.h) and given to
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
// Tap Triangle (rac1's option, `quick_tap`; Off by default): a press of Triangle let go within 9 frames, with no slot chosen on the
// quick select it opened, puts the item used before in hand the same way, among the last two or three. The game keeps Triangle and
// its ring (the ring shows for those frames); a press that opens none (a vendor's) takes nothing.
// With no press nothing here runs: the defaults (and every headless run without RAC3_HOST_INPUT) leave the game as it is.
//
// (M22) The Direct mouse (rac1-native-game's Mouse Mode Direct, its #117; docs/input.md "Mouse: Direct"): the mouse's movement bound
// to the right stick turns the follow camera by an angle proportional to it (no stick, no speed cap) instead of being a stick
// deflection. A hook point at the follow camera's turn (cam0_turn 0x3e7668, rac1's 0x2e8bb8, called by cam0_place_frame 0x3e87b0 right
// after the stick's input 0x3e7478; every level's copy through its map) does what rac1's advanced_mouse_camera does between those two:
// the camera's offset (*(cam + 0x70) + 0x180) turned about the up axis by the yaw (the game's own rotation 0x40cca0), the stick's pitch
// spring (+0x1e0: +8 its value, +0xc its speed) held where the mouse put it and the pitch input given to cam0_turn as the one that
// asks for it; then the game's cam0_turn, collision and aim. The host gives the angles only when the follow camera of player 0 ran in
// gameplay since the host last asked (else the mouse stays a stick: menus, the ring, scenes, other cameras). With no angles (the
// defaults: Stick) the hook calls cam0_turn as it is.
#ifndef RAC3_ENHANCE_CONTROLS_H
#define RAC3_ENHANCE_CONTROLS_H

namespace rac3::enhance {

// Once a host frame, the host's thread, before the game's frames: the two actions held now (src/host/host_pad.cpp)
void controls_host_items(bool next, bool prev);
// The same for Triangle, as the game is given it (Tap Triangle)
void controls_host_triangle(bool held);
// After each host frame's game frames, on the game's thread: a new press of an action done. `tap` false (an online game: every
// machine must do the same): no Tap Triangle
void controls_game_frame(bool tap = true);

// (M22) Once a host frame, the host's thread, before computing the pad: whether the game takes the Direct mouse now (player 0's follow
// camera ran in gameplay since the last call; the call starts a new wait)
bool controls_mouse_direct();
// (M22) Then the Direct mouse's angles of the host frame (radians, right / down positive: host_input.h direct_look), 0 when none
void controls_host_look(float x, float y);
// (M22) The hook installed at the follow camera's turn; at the start, with Voice's and Fades'
void controls_camera_install();

}  // namespace rac3::enhance

#endif
