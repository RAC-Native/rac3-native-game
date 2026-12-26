// First Agents (docs/settings.md "First Agents"): the Agents of Doom with the robot they had before the released one. Cut content,
// off by default; a row of the Advanced page (`first_agents` 0 / 1 in advanced_options.txt).
//
// The disc still has that robot whole, in level 7 only: class 6228's model, texture and code, which no maker calls any more. The
// released agents are class 6874, made by code that shares the robot's fields and its walking and chasing states. With the row on,
// from the next level loaded, the weapon, its egg and the maker stay the game's, and what they make is the robot:
//  - its model and its two larger texture mips are written over class 6874's in the level's data as the level unpacks it, and its
//    palette over that texture's smallest mip, before the game relocates and uploads them: the room class 6874 has in every level,
//    nothing moved and nothing added;
//  - its code, read from level 7's on the player's disc, is put in what is left of the model's room with its addresses made this
//    level's, and run by the engine's R5900 interpreter; what it calls is this level's generated code;
//  - its sounds: the maker's when they come out, as released. The robot has five sounds, the first five of class 6874's eleven, but its
//    code plays none of them (it was never finished): its steps and its end are silent, and stay so.
//
// Nothing of the game is in this repository: addresses, sizes and two checksums (another disc's data is refused, the level then has
// the released agents). The round world (level 11), where the released agents have code of their own to walk, keeps them. The released
// agents' four guards (the weapon's fourth version and on) are poses the robot does not have: their places are said to be taken, and
// the glove throws the egg instead, as it does by itself when they are. Nothing of it is saved.
#ifndef RAC3_ENHANCE_FIRST_AGENTS_H
#define RAC3_ENHANCE_FIRST_AGENTS_H

namespace rac3::enhance {

// The level loads watched; at the start. With the row off nothing is read or written at a load
void first_agents_install();

}  // namespace rac3::enhance

#endif
