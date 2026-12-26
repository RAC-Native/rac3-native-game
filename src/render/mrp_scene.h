// The MRP's per-frame scene state for the mobys (rac1-native-game's src/game/render/mrp_scene.h, ported and adapted;
// docs/renderer-port.md M5). Host code (`// orig: (none)`), outside src/game/.
//
// While the draw frame runs (the game's thread), the observers of the moby pass's hand ports give, for every moby the
// draw loop drew (level 1's 0x43ea78, src/game/ovl/moby_draw.h g_moby_draw_observer) and every skinning record the skinning
// posed (0x3f6ff0, src/mrp/frame_hooks.h g_moby_pose_observer): the moby, its class (RAC3's +0xaa: rac1's +0xa6), its flags,
// its chain parts [chain_begin, chain_end) in the frame packet, its skinning record (the ring's place, a copy of what the
// scratchpad sent there: the parts, the light rows), the detail and the deferred pass, the pose. Nothing is decided here:
// every field is read from EE memory where the ported code wrote it.
//
// RAC3's frame differs from rac1's in when the chain is used: the packet a draw frame builds is sent at the next frame's start
// (docs/rendering.md), and the moby renderer draws from the VIF1 stream the DMA sent then (mrp_world_scene.h: the capture, the
// private VU1). So the scene of a draw frame is kept with that frame's pass notes (mrp_scene_frame_drawn) and handed to the
// capture of its packet's kick (mrp_scene_pending): per piece of the stream the moby whose chain it is (its class: the asset the
// walker looks in first; whether the asset has it: the frame's moby ranges dry or left to the replica).
//
// rac1's GPU skinning from the poses (its shader's skin_packet) is not used yet: the skinning stays the game's (or the batch MRP's
// CPU reference in its place, src/mrp/moby_skin_mrp.h), its output in the chain the walker reads; the poses are observed and
// matched to their mobys (the counts in the report) for that later step (M7, the EE work's skip).
#ifndef RAC3_RENDER_MRP_SCENE_H
#define RAC3_RENDER_MRP_SCENE_H

#include <cstdint>
#include <memory>
#include <vector>

namespace rac3::mrpm {

struct MrpMoby {
    uint32_t moby = 0;        // the moby (the draw loop's s8)
    uint32_t class_ptr = 0;   // moby +0x24 (the class header)
    int16_t class_id = 0;     // the class of its model: moby +0xaa (rac1's +0xa6), or the one +0x24 is (model_class)
    uint16_t flags = 0;       // moby +0x34
    uint8_t state = 0;        // moby +0x20
    bool far_lod = false;     // the draw loop's detail (0 near / 1 far mesh)
    bool deferred = false;    // drawn in the deferred pass
    uint32_t chain_begin = 0, chain_end = 0;  // its chain parts in the frame packet (EE addresses)
    uint32_t ring = 0;        // the skinning record's place in the ring
    uint32_t record_qwords = 0;
    uint32_t record_first = 0;  // into MrpFrame::records (bytes)
    bool posed = false;       // the skinning posed its record (0x3f6ff0's a0 == ring)
};

struct MrpFrame {
    std::vector<MrpMoby> mobys;   // in the order the draw loop drew them (= the chain's)
    std::vector<uint8_t> records;
    uint64_t poses = 0, poses_unmatched = 0;
    // orig: (none) the moby whose chain holds the tag at EE address `tag` (-1: none)
    int moby_at(uint32_t tag) const;
};

// orig: (none) the observers installed (the host, with the world renderer's notes)
void mrp_scene_install();
// orig: (none) the draw frame done (the frame hooks' frame observer): its scene kept for its packet's kick
void mrp_scene_frame_drawn();
// orig: (none) the scene of the packet the next kick sends (the draw frame before; null: none)
std::shared_ptr<const MrpFrame> mrp_scene_pending();
// orig: (none) (the game's thread) the class whose model a moby of class number `own` wears, its class pointer (+0x24) being `class_ptr`
int16_t mrp_model_class(uint32_t class_ptr, int16_t own);
// orig: (none) the counts (the host, at exit)
void mrp_scene_report();

}  // namespace rac3::mrpm

#endif
