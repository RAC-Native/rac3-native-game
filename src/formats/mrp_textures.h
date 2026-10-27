// The MRP's texture assets in rac1-native-game's MRPT format (its src/formats/moby_mrp.h write_textures /
// read_textures, byte for byte, so its renderer reads them as they are): one file per level and kind,
// assets/generated/mrp/world/level<n>/textures_{tfrag,tie,shrub}.mrpt and assets/generated/mrp/moby/level<n>/textures.mrpt.
//
//   u32 "MRPT" (0x5450524d), u32 version (1), u32 count; then per texture: u32 index, u32 width, u32 height,
//   the palette (256 u32 as stored: CSM1's order, the GS's alpha 0..0x80), u32 mips, then each mip: u32 size, its
//   T8 indices (width >> m by height >> m, linear).
#pragma once

#include <formats/level_core.h>

#include <string>
#include <vector>

namespace rac3::formats {

constexpr std::uint32_t kMrptMagic = 0x5450524du;  // "MRPT"
constexpr std::uint32_t kMrptVersion = 1;          // (rac1's kMobyVersion)

bool write_textures(const std::string& path, const std::vector<Texture>& textures, std::string& error);
bool read_textures(const std::string& path, std::vector<Texture>& textures, std::string& error);

}  // namespace rac3::formats
