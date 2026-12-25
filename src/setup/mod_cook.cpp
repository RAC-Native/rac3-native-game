// rac3-modcook <mods> <builds> <data root> <engine tools>: the setup's last step (tools/setup.py; docs/mods.md). Each mod's
// folder under <mods> (the game's mods/, by name) cooked into <builds>/<mod>/ (assets/generated/mods/<mod>/, where
// runtime/kernel/mods.cpp reads it) by the engine (rac::mods::cook_all, the engine's docs/mods-menu.md):
//   textures        <mod>/textures/<path>/ (a folder the engine's tools/cook/textures.py exported) -> textures/<path>.mrpt
//   rac3-gameplay   <mod>/gameplay/<level>.json (tools/cook/rac3_gameplay.py's documents) -> sectors/<lba>.bin and .orig
// (look/, lines over the levels' light files, needs no cook: the game reads the mod's own.)
// A step whose build is usable (its record names this step's version and the mod's inputs as they are) is not run again. A
// build whose mod folder is gone is removed, so the game never reads a mod that is no longer there.
//
// A step that runs empties its part of the build first (textures/, sectors/), and a step whose inputs are gone has its part
// removed: the game reads every file there, so none may be left from an earlier cook.
//
// Exit code 0 when every step of every mod cooked (or was up to date); 1 when one failed (the others still cooked; the
// failed step's part of the build stays empty).
#include <runtime/kernel/mod_steps.h>

#include <cstdio>

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "usage: rac3-modcook <mods> <builds> <data root> <engine tools>\n");
        return 2;
    }
    return rac::mods::cook_all(rac3::mod_steps(), argv[1], argv[2], argv[3], argv[4]) == 0 ? 0 : 1;
}
