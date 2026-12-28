#pragma once
// orig: (none) The main menu's Options > Mods: a row per mod in mods/, on or off from the next start (docs/mods.md). The words, the
// states and the choices file are the engine's (rac::mods, its docs/mods-menu.md), the same as in the other games; the list is
// this game's. Host code, on the game's thread.
#include <game/ovl/pause_list.h>

namespace rac3::enhance {

// The page's rows; `action` the row pressed or -1, as pause_menu (src/enhance/pause_menu.h). No mod: no rows.
PauseList mods_page(int action, int direction);

}  // namespace rac3::enhance
