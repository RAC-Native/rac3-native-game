// The control style (rac-engine's docs/control-styles.md, section 5 "RAC3", step R2: with its own hook points).
//
// Third Person (the default): the game's own control modes; the hooks pass through and no byte of the game's memory is written.
// Modern: with the game's Camera Mode on Third-Person, L2 held with a weapon in hand aims and R2 fires. The aim is the game's own
// lock-strafe, on while L2 is held: its aim object (0x1a6120: the right stick's yaw and pitch, the position tested against the
// walls), its camera (type 0x20), its strafe with the real animations, and its weapons firing along the camera. Ours is when it is
// on, the view's place (Aim View, Aim Distance, Aim Side Offset, Aim Height), where the shots go (the point under the screen's centre, not
// parallel to a view that is beside the hand) and the triggers (Trigger Fire, Adaptive Triggers). Aim in Fixed Cameras lets it start
// in the level's camera zones too, where the game refuses its lock-strafe.
//
// It is picked on the game's own Controls / Camera page, whose Camera Mode has a value of ours after THIRD-PERSON MODE, and on our
// Controls page (src/host/host_pad.cpp), with the rest of its settings (rac::control::Settings, src/enhance/advanced.h).
//
// The game's mode is the byte 0x1439f4 (0 third person, 1 lock-strafe, 2 first person), which is in its saves and which 20 functions
// read. Modern leaves it 0: it is 1 only inside the two functions that keep the aim, the hooks at 0x50ee90 (the aim object's frame) and
// 0x50ff18 (the mode in force), and the player's own again when they return. So no save ever holds it, and the buttons stay third
// person's while aiming (0x45e3b8 and 0x4faa68 read 0): Circle fires, Cross jumps, R1 crouches.
//
// Host code, outside src/game/. The hook points: tools/codegen/gen/hooks.txt. Level 1's addresses, each level's through its map.
#ifndef RAC3_ENHANCE_CONTROL_STYLE_H
#define RAC3_ENHANCE_CONTROL_STYLE_H

#include <cstdint>

namespace rac3::enhance {

// The hooks set (at the start, before the game runs)
void control_style_install();
// Once a host frame, the host's thread, before the game's frames: port 0's buttons (PadButton bits) as the player holds them;
// returns what the game is given. With Modern where its aim can start: L2 is kept from the game (third person's strafe), and R2 is its
// fire button, Circle, aiming or not (Trigger Fire). Else the buttons as they are.
uint16_t control_style_pad(uint16_t buttons);
// After each host frame's game frames, on the game's thread: the aim started, held or ended.
// `allowed` false (an online game: its machines must keep the same memory): as Original
void control_style_game_frame(bool allowed);
// The Modern aim is on (any thread)
bool control_style_aiming();
// A DualSense's trigger effects now (Adaptive Triggers), 0 none: a kind (rac::rumble::Trigger's) << 24 | a << 16 | b << 8 | c each.
// Returns the count of the game frames that set them: the same count for long is a game that stands still
uint64_t control_style_triggers(uint32_t& l2, uint32_t& r2);

}  // namespace rac3::enhance

#endif
