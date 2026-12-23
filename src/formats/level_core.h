// A level's core, its classes and textures (docs/formats/level-core.md): the engine's (rac/formats/level_core.h), from RAC3's files.
#pragma once
#include <formats/level_container.h>
#include <rac/formats/level_core.h>

namespace rac3::formats {
using namespace rac::formats;
// Level `level`'s core from its files. False, with `error`, when the data is not as expected.
bool read_level_core(const LevelFiles& files, LevelCore& out, std::string& error);
}  // namespace rac3::formats
