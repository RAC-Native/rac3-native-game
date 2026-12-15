// The control style (rac-engine's docs/control-styles.md, section 5 "RAC3", step R1: a prototype without new hook points).
//
// Original (the default): the game's own control modes, nothing here runs and no byte of the game's memory is written.
// Modern: with the game's Camera Mode on Third-Person, L2 held with a weapon in hand aims and R2 fires. The aim is the game's own
// lock-strafe, on while L2 is held: its aim object (0x1a6120: the right stick's yaw and pitch, the position tested against the
// walls), its camera (type 0x20), its strafe with the real animations, and its weapons firing along the camera. Ours is when it is
// on, the view's place (Aim View: Shoulder or Centred) and the triggers.
//
// The mode the game reads everywhere is the byte 0x1439f4 (0 third person, 1 lock-strafe, 2 first person), and that byte is in the
// saves (the block 0x143950, 0xbc bytes, of the save's table). So it is 1 only while the aim is on, and it is the player's own again
// after the game frame in which gameplay stopped (a menu, the quick select, a scene, a level change, his death). An autosave taken
// while aiming has it put back in its copy before it is written.
//
// Host code, outside src/game/ (no regeneration): it writes the game's state between game frames, as the PC's weapon actions do
// (controls.h), and changes the pad on its way to the game. Level 1's addresses, each level's through its map.
#ifndef RAC3_ENHANCE_CONTROL_STYLE_H
#define RAC3_ENHANCE_CONTROL_STYLE_H

#include <cstdint>

namespace rac3::enhance {

// Once a host frame, the host's thread, before the game's frames: port 0's buttons (PadButton bits) as the player holds them;
// returns what the game is given. With the aim on (or asked for, where it can start): L2 is kept from the game, which would go to
// its first-person look, and R2 is the lock-strafe's fire button, R1. Else the buttons as they are.
uint16_t control_style_pad(uint16_t buttons);
// After each host frame's game frames, on the game's thread: the aim started, held, or ended and the game's mode put back
void control_style_game_frame();

}  // namespace rac3::enhance

#endif
