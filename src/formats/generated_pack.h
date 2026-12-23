#pragma once
// orig: (none) The setup's assets (assets/generated/mrp: the world, the mobys, their textures) read as loose files or from their asset
// pack, assets/generated/mrp.pack (the engine's rac/content/asset_pack.h: every repeated model and texture once). A loose file wins: a
// folder of a setup that has not packed, a directory given by RAC3_MRPW_DIR / RAC3_MRPM_DIR, a file put there by hand. The pack is
// asked for a path under assets/generated/mrp only, by its name there ("moby/level3/112.mrpm").
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace rac3::generated {

// The folder and its pack (the setup makes the one from the other with the engine's rac-pack)
inline constexpr const char* kRoot = "assets/generated/mrp";
inline constexpr const char* kPack = "assets/generated/mrp.pack";

// The file's bytes: the loose file, else the pack's file of that name; false when neither has it
bool read(const std::filesystem::path& path, std::vector<std::uint8_t>& out);
// The files of a directory with an extension, by their number (<number><ext>), sorted: the loose ones and the pack's, a loose one
// winning over the pack's of the same name
std::vector<std::pair<int, std::filesystem::path>> numbered(const std::filesystem::path& dir, const char* ext);
// Every file of a directory with an extension, sorted by name, loose and the pack's
std::vector<std::filesystem::path> files(const std::filesystem::path& dir, const char* ext);
// Whether the directory is there: a loose folder, or the pack has a file under it
bool is_dir(const std::filesystem::path& dir);
// Whether the pack is open (for the log)
bool pack_open();

}  // namespace rac3::generated
