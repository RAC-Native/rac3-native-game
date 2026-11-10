// The MRP's mobys: the moby skinning's CPU reference (Ratchet & Clank 1's, rac1-native-game src/formats/moby_mrp.cpp
// skin_packet, by way of rac2-native-game runtime/mrp/moby_mrp.cpp), from a part's vertex data as the ring's record
// points at it, and its in-game check (RAC3_MRP_MOBY=2).
//
// The skinning (level 1's 0x3f6ff0, hand-written assembly; its loop 0x43e998 poses each ring record (0x439e00) and
// skins it, from 0x437eb0, which first copies the normal table to the scratchpad's 0x3800) drives the VU0 program at
// micro 0x000 (Ratchet & Clank 1's, word for word) from the EE, through the scratchpad:
//   - the record (the ring the draw loop fills): +0 its part count n, +0x14 the shadow mesh (0: none; else the shadow
//     data's quadwords << 16 | ..., the data right after the record), +0x40..+0xbf the 8 light rows (the scratchpad's
//     0x1c00 copy; +0xac the flat colour of the parts' tails), +0xc0 its parts, 8 bytes each, to an entry of 0: the vertex
//     data (address >> 4) << 8 | its quadwords, then the chain address the part's skinned data goes to. The record is
//     (n >> 1) + 9 quadwords from +0x40 (toSPR to 0x1c00), the next one after them (after the shadow data when there is).
//   - the joints: the scratchpad from 0, 0x40 bytes each (joint j at 0x40 j: the record's vertex records name it by
//     their bits 9..15); the normal table at 0x3800 (256 x 2 floats).
//   - a part's vertex data (toSPR to 0x2000 / 0x2800 in turn): Going Commando's layout (halfwords: matrix transfers,
//     2-way, 3-way and single records, duplicates, slots, the records' offset, the tail: that many last slots take the
//     record's flat colour), no colour table (the lit colour times 0x80).
//   - the vertex cache in EE RAM (the skinning's second argument: the ring's start - 0x2000, 0x1dfbf8; 8 KB aligned): 512 entries of 16 bytes,
//     the skinned position (s16 x, y, z, w) at +0 and the colour at +8; a duplicate slot copies one (written by this
//     part, an earlier one, or another moby's).
//   - its output, per part, built in the scratchpad (0x3000 / 0x3400 in turn) and sent by fromSPR to the part's chain
//     address: the slots' colours (RGBA, the block padded with zeros to a quadword), then their positions (s16 x 3, 6
//     bytes a slot, the block padded to a quadword; the padding zeros but for the w halfword the last slot's 8-byte
//     store may leave there).
#ifndef RAC3_MRP_MOBY_MRP_H
#define RAC3_MRP_MOBY_MRP_H

#include <array>
#include <cstdint>
#include <vector>

namespace rac3::mrpm {

enum class SkinKind : uint8_t { TwoWay, ThreeWay, Single };

struct SkinVertex {
    SkinKind kind = SkinKind::Single;
    uint8_t joint = 0;         // bits 9..15 of the record's first halfword
    uint16_t cache_index = 0;  // the vertex cache entry its result goes to (the record 7 places later)
    uint8_t src[3] = {};       // the VU0 matrix addresses read
    uint8_t weight[3] = {};    // the blend weights
    uint8_t store = 0;         // 2-way / single: where the joint's matrix is stored first
    uint8_t blend_store = 0;   // 2-way / 3-way: where the blend is stored
    uint8_t normal[2] = {};    // the normal's angle bytes (table indices)
    int16_t pos[3] = {};       // the bind position
};

struct SkinPacket {
    uint32_t n_slots = 0;
    std::vector<std::array<uint8_t, 2>> matrix_transfers;  // (joint, VU0 address)
    std::vector<SkinVertex> vertices;  // slots 1..n, in output order
    std::vector<uint16_t> duplicates;  // per following slot: the cache index it copies
    uint32_t tail = 0;                 // the last `tail` slots take the record's flat colour, not their lit one
};
// The part's vertex data (`qwc` quadwords); false when it is not one this decodes.
bool skin_decode(const uint8_t* vd, uint32_t qwc, SkinPacket& out);

struct SkinState {
    std::array<std::array<float, 4>, 256> vu0{};  // VU0's data memory (the matrices)
    std::array<bool, 256> written{};              // (its quadwords the reference wrote)
    std::array<std::array<int16_t, 4>, 512> cache_pos{};  // the vertex cache (EE RAM): x, y, z, w
    std::array<std::array<uint8_t, 4>, 512> cache_rgba{};
    std::array<bool, 512> cache_written{};
};
struct SkinInput {
    const float (*joints)[16] = nullptr;  // joint j: 4 rows of 4 floats (the scratchpad from 0)
    uint32_t joint_count = 0;
    float light[8][4] = {};
    const float (*normal_table)[2] = nullptr;  // 256 entries
    uint8_t flat[4] = {};                      // the record's flat colour (+0xac), for the parts' tails
};
// One part skinned and lit as the VU0 program and the EE do (run on the game's thread: its rounding, toward zero): per
// slot the position (s16 x, y, z and the w the program also gives) and the colour.
void skin_packet(const SkinPacket& p, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 4>>& pos,
                 std::vector<std::array<uint8_t, 4>>& rgba);
// (M24) skin_packet with the rows as SSE vectors (moby_skin_simd.cpp): the same bits (the replacement's, RAC3_PERF_SKIN_SIMD).
void skin_packet_simd(const SkinPacket& p, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 4>>& pos,
                      std::vector<std::array<uint8_t, 4>>& rgba);
// The part's output as the skinning sends it to the chain (see above): colours, then positions, each block padded to a
// quadword (`uniques`: the part's unique vertices, whose position stores leave a w after them as the duplicates' do,
// but where the position ends on a doubleword).
void pack_output(const std::vector<std::array<int16_t, 4>>& pos, const std::vector<std::array<uint8_t, 4>>& rgba, size_t uniques,
                 std::vector<uint8_t>& out);

// RAC3_MRP_MOBY: 0 off; 1 on (the default: the draws, moby_draw_mrp.h, and the skinning replaced, moby_skin_mrp.h); 2 check: each ring record skinned by the reference beside the game's skinning
// (at its start, seen from its toSPR transfer of the record) and compared with what the game's skinning sends to the
// chain (each part's fromSPR transfer), VU0's matrices and the vertex cache it leaves. (RAC3_MRP_MOBY_LAYOUT=1 besides,
// testing: the chain around the first parts, and where the parts are found in VU1 memory at the moby program's starts.)
int moby_mode();
// The check installed (the scratchpad DMA observer, runtime/kernel/ee_hw_observe.h) when RAC3_MRP_MOBY=2 (the host).
void moby_check_install();
// The check's counts on stderr (the host, at exit; nothing when it is off).
void moby_check_report();

}  // namespace rac3::mrpm

#endif
