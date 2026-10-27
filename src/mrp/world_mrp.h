// The CPU reference of the world's VU1 programs (the spec a GPU renderer of the world reproduces, decision 10): the
// tfrag programs (tfrag A, tfrag B) and the shrub programs (shrub A, shrub B), as rac1-native-game's
// src/formats/world_mrp.h. tfrag A / B and shrub B are byte-identical to Ratchet & Clank 1's programs. shrub A has one
// instruction more (micro 0x16d against RC1's 0x16c): in the vertex loop, RC1 bundles the colour index's IADD vi7 +=
// vi13 (the colours' base) with the MADDA at 0x0b5, before the IBLTZ vi1 at 0x0b6 that leaves the loop on a vertex's
// end flag; RAC3 moves it into an instruction of its own at 0x0b8, after the branch's delay slot (everything after it
// one address on). The end path (0x133..) adds the base itself (0x135), so in RC1 the vertex after a mid-list end flag
// had its colour index based twice (kTwiceBase below); in RAC3 it is based once. The traced kick program (below) takes
// that from the program itself (none traced in a level 1 run).
//
// The tfrag reference works on the VU1 data memory alone (the entry's lists as the chain unpacked them). The shrub
// reference evaluates a packet's "kick program": the GS stream the program sends, as ops (a GIF tag, a texture prim's
// A+D, a vertex) whose vertices name their inputs (the packet's vertex arrays). rac1 builds it offline from the disc
// (its world asset), and so does RAC3's setup (src/setup/world_trace.cpp); here it is also traced at run time, from the
// packet a set-up start (micro 0x011 / 0x015) finds in VU1 memory (shrub_trace below). What changes per frame (the instance's matrix rows, its lit colours, alpha, fog; the
// pass's constants) the reference takes from VU1 memory / registers at the draw start.
//
// Host code (no original function: `// orig: (none)`); used by the in-game kick check (mrp_world_check.h).
#ifndef RAC3_MRP_WORLD_MRP_H
#define RAC3_MRP_WORLD_MRP_H

#include <formats/world_mrp.h>
#include <runtime/vu/vu_interpreter.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace rac3::mrpw {

// The kick program's types (Op, OpKind, ShrubKickVertex, kTwiceBase) and the shrub packet (ShrubPacket: its header, its
// vertex arrays, its kick program; the asset's VIF list, image and texture prims, empty when traced at run time) are the
// world asset's (src/formats/world_mrp.h, rac1-native-game's format): the packets the setup exports and the ones traced
// at run time are the same records (RAC3_MRP_ASSET_CHECK compares them).

// A kicked GIF packet as the CPU reference builds it: its qwords, each with what it is.
struct Kicked {
    std::vector<std::array<uint32_t, 4>> q;
    std::vector<uint8_t> part;  // per qword: 0 a GIF tag / other, 1 A+D, 2 STQ, 3 RGBAQ, 4 XYZF2
    std::vector<uint8_t> clip;  // per qword (XYZF2): 1 when the clipping program's test flags the vertex (outside its volume)
    // (when `want_hp`) per qword: for an XYZF2 the vertex's position as the program had it before the projection (the
    // 4-vector whose w the Q divides by), zeros for the others
    bool want_hp = false;
    std::vector<std::array<float, 4>> hp;
};

// ---- shrub ----

// The shrub draw (micro 0x063) for one instance: its block in VU1 memory (the count word's qword + 0x1c qwords per
// instance: rows R0, R1, R2, T at +1..+4, the lit colours from +5 as integers, the alpha the w of +5) and the pass's
// constants (micro 0x000's qwords 1 / 2: the fog's scale / offset (z / w), the fog's floor / ceiling (x / y)).
struct ShrubInstance {
    float rows[4][4] = {};
    int32_t colour[24][4] = {};
    int32_t alpha = 0x80;
    uint32_t block = 0;               // the instance's count qword in VU1 memory (0xee / 0x17b for the first instance)
    const uint8_t* vu_mem = nullptr;  // the VU1 data memory (16 KB) for kTwiceBase colours (null: colour 0)
};
struct ShrubConsts {
    float fog_scale = 0, fog_offset = 0, fog_min = 0, fog_max = 255;
    // the clipping program (shrub B, the same micro start 0x063): the instance's rows give clip coordinates, the screen is
    // ((p.xyz x (h / w)) x scale) + offset with the pass's qwords 3 / 4, STQ (s, t, 1) x (h / w)
    bool clip = false;
    float scale[4] = {}, offset[4] = {};
};
// `tex_ad`: the texture prims' A+D qwords as the VU1 memory holds them, 4 per prim.
void shrub_kick(const ShrubPacket& p, const ShrubInstance& in, const ShrubConsts& k, std::span<const std::array<uint32_t, 4>> tex_ad, Kicked& out);

// The packet at buffer base `base` of the VU1 memory as the set-up start (0x011) finds it (header, vertex arrays);
// false for a header out of range.
bool shrub_packet_at(const uint8_t* vu_mem, uint32_t base, ShrubPacket& p);
// The packet's kick program, traced: on a copy of `at_setup` (the VU1 state at the set-up start `setup`, 0x011 or
// 0x015, the packet at `base`), the packet's inputs replaced by values that name their source, the ported shrub A
// program (`shrub_a`) run from the set-up and then, one tagged instance in the block the draw start will read, from
// 0x063; its kick read back into ops / verts. (rac1-native-game does the same offline, src/setup/world_trace.cpp.)
bool shrub_trace(const VUState& at_setup, uint32_t setup, uint32_t base, VuNativeStep shrub_a, ShrubPacket& p);
// The two packet buffers of the shrub programs: not VIF1's double buffer (TOPS) but the program's own, at 2 and 0x78.
// The set-up starts (0x011: the instances' block at 0xee; 0x015: at 0x17b) switch vi11 to 122 - vi11 (micro 0x012) and
// the draw start (0x063) reads the packet at vi11: the packet a set-up start finds is at 122 - vi11.
constexpr uint32_t kShrubBufferSum = 122;

// ---- tfrag ----

// The tfrag A program (micro 0x74c instructions) for one start, re-implemented step by step on a copy of the VU1
// data memory as the program finds it (`vu_mem`, 16 KB: the entry's image at buffer base `base`, its colours, the view
// matrix at base + 5..8, the pass's 15 constants at 0x290): the transform of the vertex groups, the LOD morph toward the
// parents, the parents' substitutions, the list fix-ups, the strips' GIF packets. Returns false for a start it does not
// know. `out`: the packets it kicks, in order.
bool tfrag_kick(const uint8_t* vu_mem, uint32_t base, uint32_t start, std::vector<Kicked>& out, bool want_hp = false);
// (testing) what the tfrag reference did, summed over its calls: morphed vertices, vertices that took their parent's vertex
// info, list entries the fix-up replaced, vertices sent with ADC (the guard band)
struct TfragCounts {
    uint64_t morphed = 0, substituted = 0, fixed = 0, adc = 0, vertices = 0;
};
extern TfragCounts g_tfrag_counts;
// The tfrag B program's start 0x002 (the clipping program): its strips as 0x652 sends them (the records transformed there,
// the S / T offset the first prim's), each vertex flagged when the guard band test would send its triangles to clipping.
bool tfrag_b_kick(const uint8_t* vu_mem, uint32_t base, std::vector<Kicked>& out, bool want_hp = false);
// The LOD image a tfrag start draws: A 0x006 / 0x00c far (0), 0x008 / 0x00a mid (1), 0x004 / 0x00e / 0x010 / 0x012 /
// 0x014 near (2); B 0x002 near; -1 a start that draws nothing (the set-ups). (The program draws whatever image it finds:
// which image goes with which start is the tfrag pass's choice, as the asset check sees it.)
int tfrag_lod_of(bool tfrag_b, uint32_t start);

}  // namespace rac3::mrpw

#endif
