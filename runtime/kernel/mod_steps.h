#pragma once
// The cook steps RAC3 takes of a mod (docs/mods.md), for the setup that runs them (src/setup/mod_cook.cpp) and the game that says
// whether their builds can be used (mods.cpp). Models are not among them: they are rac1's OBJ, which RAC3 does not read.
#include <rac/mods/installed.h>

#include <vector>

namespace rac3 {

inline std::vector<rac::mods::Step> mod_steps() {
    return {rac::mods::texture_step(), {{"rac3-gameplay", "gameplay", 1}, "sectors"}};  // (tools/cook/rac3_gameplay.py's documents)
}

}  // namespace rac3
