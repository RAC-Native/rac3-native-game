// Skins (docs/skins.md): what Ratchet wears, through the engine's rac::skin (its docs/skins.md): a skin is a folder of a mod,
// skins/<id>/skin.json, that gives a picture or a recipe for some of his textures, named by their hash. Host code: a skin changes
// what rac1's renderer draws (src/render/mrp_world_renderer.cpp), never the game's state. With no skin worn, and with none found,
// nothing is made or looked up and every picture is the game's own.
//
// Ratchet is drawn from the armor files' tables (mrpm::kTableArmor + k, the same on every level) and only those are looked at. The
// hashes are of the player's own disc's textures: no name and no picture of the game's is in this repository.
#ifndef RAC3_RENDER_SKINS_H
#define RAC3_RENDER_SKINS_H

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace rac3::skins {

// RGBA, R in the low byte, the GS's alpha (0x80 opaque), every mip to 1 x 1
struct Texture {
    uint32_t w = 0, h = 0;
    std::vector<std::vector<uint32_t>> mips;
};

// Once, at the start, before the first picture: the skins of the mods (mods/<mod>/skins) and of the player's own folder
// (RAC3_SKINS_DIR, else data: data/skins), and the choice (skins.txt beside the other settings, rac1's file: "player1 <id>").
// `enhancements` false (a headless run): neither, unless RAC3_SKIN names a skin. RAC3_SKINS=0: none
// `mods`: the folders of the mods that are on, the first wins (null: every folder of mods/, by name; the tests)
void load(bool enhancements, const std::vector<std::filesystem::path>* mods = nullptr);

// The menu's row (the game's thread): the skins found, the one chosen (-1 the original's look), its name as shown
int count();
int worn();  // (any thread)
void wear(int skin);  // (kept in skins.txt)
std::string name(int skin);

// The texture's name: rac1's (its texture packs', the engine's docs/skins.md): FNV-1a 64 over the width, the height and each texel
// of level 0, a 32-bit word at a time
uint64_t hash(uint32_t w, uint32_t h, const uint32_t* px);
// What `skin` puts in place of a texture of level 0 `px` (the GS's alpha): null when it leaves it alone. Made once and kept.
// `opaque`: no texel of the original can fail an alpha test: the skin's cannot either (the draws are sorted by the original's)
std::shared_ptr<const Texture> texture(int skin, uint32_t w, uint32_t h, const uint32_t* px, bool opaque);

// For who paints: RAC3_SKIN_DUMP=<folder> writes each of Ratchet's textures as the level loads, <hash>.png and a line of index.txt
// ("<hash> armor <file> <texture> <w>x<h>"). They are the game's pictures, from the player's own disc: not to be shared
bool dumping();
void dump(int armor, int index, uint32_t w, uint32_t h, const uint32_t* px);

}  // namespace rac3::skins

#endif
