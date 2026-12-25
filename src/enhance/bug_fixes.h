// Bug Fixes: the original game's own bugs, each with a switch of its own, off by default (docs/bug-fixes.md). Not a port: host
// code, outside src/game/. The switches are rac-engine's rac::settings::BugFixes (bug_fix_switches.h until the engine this game
// pins has it); their lines are in advanced_options.txt, their rows in the Options' Gameplay section.
//
// With every switch off nothing of the game's state changes. They are off in a headless run and in an online game, whose machines
// must run the same; testing: RAC3_BUG_FIXES=1,2|all|none decides for the whole run.
#ifndef RAC3_ENHANCE_BUG_FIXES_H
#define RAC3_ENHANCE_BUG_FIXES_H

#include <enhance/bug_fix_switches.h>

namespace rac3::enhance {

enum BugFixNumber : int { kFixComicObjects = 1 };

// The switches: the menu's thread sets the rows, the game's asks on()
rac::settings::BugFixes& bug_fixes();
// Between game frames, on the game's thread. `allowed`: a player's run that is not an online game
void bug_fixes_game_frame(bool allowed);

}  // namespace rac3::enhance

#endif
