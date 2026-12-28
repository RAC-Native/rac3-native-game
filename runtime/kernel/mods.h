// The mods (docs/mods.md): the builds the setup cooked from them, read by the game where it reads the disc and its texture
// tables. The engine's rac::mods finds them, keeps the player's choices and does the lookups (its docs/mods-menu.md). With no mod,
// or RAC3_MODS=0, nothing is looked up and every read is what it was.
//
// A mod's build: assets/generated/mods/<mod>/ (RAC3_MODS_DIR for another folder), in the mods' order (mod.json's priority, then
// the folder's name):
//   sectors/<first sector, 8 hex digits>.bin   the disc's sectors it replaces (an edited level: tools/cook/rac3_gameplay.py),
//                                              with its .orig: taken only when this disc's sectors are the ones it replaces
//   look/levelNN.txt                           lines over the level's light file (data/lights; src/render/mrp_lighting.cpp)
//   textures/<path under assets/generated>     a texture table in place of the setup's (mrp/world/level1/textures_tie.mrpt)
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace rac::mods {
class Library;
}

namespace rac3 {

// The mods' sectors put over the image's in every read of the disc (disc_read, disc_read_ee: the engine's disc form calls
// the hook this sets, disc_set_sectors_hook). Called once by the host, before the first read; the setup's tools do not
// call it, so they read the player's disc as it is. The mods are found at the first read (any thread).
void mods_install();
// The file to read for `rel` under the subtree `sub` ("textures", "mrp/world/level1/textures_tie.mrpt"): a mod's when one
// has it, else `fallback` (the game's own path).
std::string mods_file(const std::string& sub, const std::string& rel, const std::string& fallback);
// Every mod's file `rel` under `sub` ("look", "level01.txt"), with the mod's name: the last one wins (the first mod by name, as
// for every other file).
std::vector<std::pair<std::string, std::string>> mods_layers(const std::string& sub, const std::string& rel);
// The mods found and the player's choices (the main menu's Options > Mods, src/enhance/mods_page.h): the game's thread
rac::mods::Library& mods_library();
int mods_count();

}  // namespace rac3
