// The MRP's moby renderer (rac1-native-game's src/game/render/mrp_moby_renderer.h, ported and adapted; docs/renderer-port.md M5,
// docs/rendering.md): the mobys drawn from the setup's moby assets (src/formats/moby_mrp.h, assets/generated/mrp/moby/level<N>/,
// the hero's armors, the TOC's fourth header's classes) with the frame's scene (mrp_scene.h: the mobys the draw loop drew; the
// world scene's walker, mrp_world_scene.h: the moby program's draw starts the VIF1 stream asked for, on a private VU1). Host code
// (`// orig: (none)`).
//
// Inputs, nothing else:
//  - load time (at the level's load, src/render/mrp_world_scene.h scene_preload): every class's packets with their kick programs
//    (the draw start 0x00e traced by the setup on the generated program, src/mrp/moby_trace.h), the words the program reads, the
//    texture prims' level textures; the level's moby textures and the armors' (every mip) in the world renderer's texture arrays;
//  - per draw start: the packet the start's buffer holds (found by the class the scene names and checked word for word against what
//    the program reads), the constants (the rows, the offset, the projection's numerator, the fog's floor, the Q the program finds)
//    and the slots' positions and colours as the skinning left them in the chain (the VU1 memory the private VU1 unpacked).
// Drawn as the world's are (mrp_world_renderer.h): at the moby ranges' places in the GS replica's order (rac1's projection 1, the
// VU's onto the game's frame), the GS state the replica's as the kicks change it, the vertex shader the program's arithmetic
// (the batch MRP's moby model, src/mrp/moby_draw_mrp.h, kMobyVsMain below), the fragment shader the GS's on the assets' textures.
//
// rac1's renderer skins on the GPU from the poses and lights with the record's rows (its "original lighting"), and adds the
// modern lighting, the LOD slider, the shadows' casters, the emissive surfaces, the free hoverboard, projection 0, Vulkan: left
// out for now (the skinning stays the game's on the EE, its result the chain's; docs/renderer-port.md M7).
#ifndef RAC3_RENDER_MRP_MOBY_RENDERER_H
#define RAC3_RENDER_MRP_MOBY_RENDERER_H

#include <formats/moby_mrp.h>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace rac3::mrpm {

// The world renderer's texture tables of the mobys (mrp_world_renderer.cpp: 0..2 the world's): the level's moby textures, then
// one per armor file
constexpr int kTableMoby = 3;
constexpr int kTableArmor = 4;

struct MobyClassAsset {
    mrp::MobyClass c;
    int table = -1;          // its texture table (kTableMoby, kTableArmor + armor file; -1 none: the TOC's fourth header's)
    int armor = -1;          // its armor file
    bool drawable = false;   // every packet's kicks traced and every texture prim's level texture has data
    std::string why;         // (not drawable: why)
    const std::vector<uint8_t>* tex_ok = nullptr;  // (its table's: per texture it has data)
    // per packet the words its match compares (moby_packet_matches): the buffer-relative word (qword * 4 + lane), its value
    std::vector<std::vector<std::pair<uint16_t, uint32_t>>> check;
    std::vector<uint32_t> prims_at;  // per packet moby_prims_at
    // (M28c, RAC3_PERF_MOBY_INDEX) the packets by one word of their match lists (the one most of the class's packets compare, with the
    // most values among them): (word << 32 | value) -> the packets' indices in order; that word; the packets whose list does not
    // compare it (candidates always). A packet that matches has its value there, so these candidates, in packet order, find the
    // packet the scan of every packet does
    std::unordered_map<uint64_t, std::vector<uint32_t>> first_idx;
    std::vector<uint16_t> first_ats;
    std::vector<uint32_t> no_check;
};

// The level's moby assets
struct MobyAssets {
    int level = -1;
    bool ok = false;
    std::vector<std::unique_ptr<MobyClassAsset>> classes;
    std::unordered_map<int, std::vector<int>> by_id;       // class id (o_class) -> its classes (class 0: the armors)
    std::unordered_set<int> drawable_ids;                  // the class ids every class of which is drawable
    std::vector<std::pair<int, std::string>> textures;     // the texture tables' files
    std::vector<std::vector<uint8_t>> tex_ok;              // per table, per texture: it has data (level 0)
    std::unordered_map<const mrp::Packet*, int> class_of;  // each packet's class
    // (the walker's) the packet a buffer's header UNPACK read last at an EE address (verified at each use)
    mutable std::mutex hit_mu;
    mutable std::unordered_map<uint32_t, const mrp::Packet*> hit;
    mutable std::unordered_map<uint32_t, uint64_t> miss;  // (a header's EE address the assets had no packet for: the buffer's words then)
    double ms = 0;
    size_t special_prims = 0;  // (the prims whose textures are the GS's: kSpecialTexture)
};
std::string moby_asset_dir();
// orig: (none) the level's moby assets, read at their first use (any thread; null: none; level_assets.h: hold it for as long as
// a pointer into it is used)
std::shared_ptr<const MobyAssets> moby_assets_for(int level);
// orig: (none) the same if already read (the game's thread: the capture decides on the moby ranges with what is loaded; null: not yet)
std::shared_ptr<const MobyAssets> moby_assets_ready(int level);
// A texture prim whose stored TEX0 names no texture of the class (its low word -1, -2, -3): one the load points at the GS's resident
// textures (the world renderer takes its picture from the GS replica's memory: mrp_world_renderer.cpp)
constexpr int32_t kSpecialTexture = -2;
// orig: (none) a texture prim's level texture in its class's table (-1: not known; kSpecialTexture)
int32_t moby_prim_texture(const MobyClassAsset& c, const mrp::TexturePrim& t);

// The first qword of a packet's texture prims (relative to the buffer base; 0: none), from its header's y (the words read)
uint32_t moby_prims_at(const mrp::Packet& p);
// orig: (none) whether the VU1 memory at buffer base `b` holds packet `p` as the draw start reads it: every word the program reads,
// but the texture prims' A+D data (the load and the frame rewrite them: the GS's addresses)
bool moby_packet_matches(const mrp::Packet& p, const uint8_t* mem, uint32_t b);
bool moby_packet_matches(const std::vector<std::pair<uint16_t, uint32_t>>& check, const uint8_t* mem, uint32_t b);
// orig: (none) the packet at buffer base `b` of the VU1 memory `mem`: among the classes of id `class_id` (the scene's moby; -1 not
// known: all), the last one found where its header's UNPACK read `ea` first (0: not known)
const mrp::Packet* moby_find_packet(const MobyAssets& A, const uint8_t* mem, uint32_t b, int class_id, uint32_t ea);

// The vertex shader's main of a moby draw (the world renderer's head and emit before it: mrp_world_renderer.cpp): per kicked
// vertex the program's arithmetic on the record (the batch MRP's moby_draw_mrp.cpp model)
extern const char* const kMobyVsMain;

// orig: (none) the summary (the host, at exit)
void moby_assets_report();

}  // namespace rac3::mrpm

#endif
