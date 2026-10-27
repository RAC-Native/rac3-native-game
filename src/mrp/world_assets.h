// The MRP world asset (src/formats/world_mrp.h) as its users take it: read from assets/generated/mrp/world/level<N>/, the
// VU1 images the packets leave in VU1 memory derived from their data with the VIF (runtime/vu: the same UNPACKs the frame
// chain does). rac1-native-game's src/game/render/mrp_world_assets (the shrubs' and the tfrags'; of the ties, RAC3's own, the
// chain: what the set-up starts make of it is in the file). Used by the setup's exporter (src/setup/world_trace.cpp) and the in-game asset check
// (mrp_asset_check.h). Host code (`// orig: (none)`).
#ifndef RAC3_MRP_WORLD_ASSETS_H
#define RAC3_MRP_WORLD_ASSETS_H

#include <formats/world_mrp.h>

#include <cstdint>
#include <string>
#include <vector>

namespace rac3::mrpw {

// A shrub packet's image: its VIF list run from buffer base 0 (to the last qword written; qword 0 the packet's header).
std::vector<uint8_t> shrub_image(const ShrubPacket& p);
// Per qword of the packet's image: 1 if its VIF list writes it.
std::vector<uint8_t> shrub_written(const ShrubPacket& p);
// A tfrag entry's image for `lod` (0 far, 1 mid, 2 near): its lists (the chain's REFs, each after STCYCL 4 / 4), which
// qwords they wrote.
void tfrag_image(const TfragEntry& t, int lod, TfragImage& out);
// A tie packet's chain (TiePacket::vif): its UNPACKs as the tie pass sends them (the head V4_32 to 0, each texture's prim V4_32 to
// 1 + 5 k, the header V4_8 unsigned to 1 + 5 n, MSCAL 0x006, the vertices V4_16 to 48), of its data and its class's prims.
std::vector<uint8_t> tie_vif(const TieClass& c, const TiePacket& p);
// All of a world's images (after read_world: the file does not keep them).
void derive_images(World& w);

std::string level_dir_name(int level);  // "level<N>"
// Reads <dir>/level<N>/world.mrpw and derives its images.
bool load_world(const std::string& dir, int level, World& w);

}  // namespace rac3::mrpw

#endif
