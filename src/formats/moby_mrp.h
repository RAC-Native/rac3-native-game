// The MRP moby asset (<class>.mrpm): a moby class as the game draws it, rac1-native-game's format (its src/formats/moby_mrp.h)
// where RAC3's data fits it, version 2 where it does not (M3d of docs/renderer-port.md). Written by the setup
// (src/setup/moby_export.cpp, `rac3-mobyexport`) into assets/generated/mrp/moby/level<N>/<class>.mrpm (the hero's armors into
// moby/armor/<k>.mrpm), the level's moby textures beside it (textures.mrpt, rac3-levelcore's); checked against what the
// running game skins and draws (RAC3_MRP_ASSET_CHECK, src/mrp/mrp_asset_check.h). docs/formats/level-core.md "The mobys".
//
// Per packet (a part the skinning skins and one draw start of the moby program draws) the raw bytes (the class's packet entry,
// its VIF list, its vertex data) and their decoding:
//   - the VIF list's UNPACKs as the moby program finds them at its buffer base B (the UVs B + 0xc2.., the header and index list
//     B + 0x12d.., the texture prims): `image`, derived;
//   - the skinning's records (Going Commando's layout, src/mrp/moby_mrp.h skin_decode, the same code): the matrix transfers,
//     per unique vertex its kind, matrices, weights, joint, bind position, normal angles, cache index; the duplicates; the
//     tail (the last slots that take the record's flat colour);
//   - the kick program: the moby program's draw start 0x00e traced on the generated program (src/mrp/moby_trace.h, the code the
//     batch MRP traces its templates with): per kicked vertex the slot whose position (and its sums' order), Q, colour and UV it
//     takes, STQ's Q (or two), ADC; the tags and A+D it kicks; the words the program read (`deps`).
// RAC3's differences from rac1's version 1: the kick program in the batch MRP's terms (rac1's KickOp has no sums' order nor two
// Qs), the skinning's tail, the dependencies; no colour per vertex (Going Commando's layout has none: 0x80), no shadow mesh
// packets decoded, no strip list (the kick program has it). Host code (no original function).
#ifndef RAC3_FORMATS_MOBY_MRP_H
#define RAC3_FORMATS_MOBY_MRP_H

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rac3::mrp {

constexpr uint32_t kMobyMagic = 0x4d50524du;  // "MRPM"
constexpr uint32_t kMobyVersion = 2;          // (rac1's 1: RC1's vertex layout and kick records)

enum class VertexKind : uint8_t { TwoWay = 0, ThreeWay = 1, Single = 2 };

// One unique vertex record of a packet's vertex data (16 bytes in the class, decoded), rac1's fields.
struct SkinVertex {
    VertexKind kind = VertexKind::Single;
    uint8_t joint = 0;          // bits 9..15 of the record's first halfword
    uint16_t cache_index = 0;   // the vertex cache entry its skinned result goes to (the record 7 places later)
    uint8_t src[3] = {0, 0, 0}; // the VU0 matrix addresses read
    uint8_t weight[3] = {0, 0, 0};
    uint8_t store = 0;          // 2-way / single: where the joint's matrix is stored first
    uint8_t blend_store = 0;    // 2-way / 3-way: where the blend is stored
    uint8_t normal[2] = {0, 0}; // the normal's angle bytes
    int16_t pos[3] = {0, 0, 0}; // the bind position
    uint8_t rgba[4] = {0x80, 0x80, 0x80, 0x80};  // (Going Commando's layout has no colour table: the lit colour times 0x80)
    uint8_t raw[16] = {};       // the record as stored
};

// A texture prim of the VIF list: its four A+D qwords as the class stores them (the level load rewrites them: TEX1, CLAMP,
// TEX0, MIPTBP1, the GS's addresses), rac1's fields.
struct TexturePrim {
    uint64_t file[4] = {};
    uint8_t reg[4] = {};
    int8_t next_secret = 0;
    int32_t local_texture = -1;  // (the stored TEX0's low word)
    int32_t texture = -1;        // the level texture (the class's remap of local_texture), -1 unknown
    uint64_t gs[4] = {};         // (not built: the load's registers)
    bool gs_known = false;
    uint8_t tex_entry[16] = {};
    bool has_entry = false;
};

// A step of the kick program: a GIF tag or an A+D qword (`qword` as kicked), or a kicked vertex (`vertex`).
enum class KickKind : uint8_t { Tag = 0, Ad = 1, Vertex = 2 };
struct KickOp {
    KickKind kind = KickKind::Vertex;
    bool first = false;  // the first qword of a kick
    uint16_t vertex = 0;
    std::array<uint32_t, 4> qword{};
};
// A kicked vertex's sources (slots 1..97; 0: the Q the program found), as moby_trace.h's KV.
struct KickVertex {
    uint8_t pos = 0, pord = 0;    // the slot whose position the rows transform, the order of the sums (0 x y z, 1 z y x)
    uint8_t q = 0, qord = 0;      // the slot whose P.w its Q divides the numerator by
    uint8_t col = 0, uv = 0;      // the slots of its colour and UV
    uint8_t q1 = 0, q1ord = 0, q2 = 0, q2ord = 0;  // STQ's Q (and a second one it is multiplied by: `two`)
    bool two = false, adc = false;
};
// A word the program read (buffer-relative qword, lanes; the words derived from the image and the pass's tags, not in the file)
struct Dep {
    uint16_t qw = 0;
    uint8_t mask = 0xf;
    std::array<uint32_t, 4> w{};
};

struct Packet {
    uint8_t lod = 0;             // 0 high, 1 low, 2 metal (class +4 / +5 / +6), 3 the packets past them
    uint8_t index_in_lod = 0;
    uint8_t entry[16] = {};      // the packet table entry (offsets into the class): the VIF list (+0, +4 its quadwords), the vertex
                                 // data (+8, +0xc its quadwords), +0xf the slots the skinning sends
    std::vector<uint8_t> vif;    // the VIF list (its UNPACKs: the UVs, the header and index list, the texture prims)
    std::vector<uint8_t> vdata;  // the vertex data (the skinning's input)
    std::vector<uint8_t> image;  // (derived) VU1 memory from the buffer base, as the VIF list leaves it (the pass's mask and columns)
    // decoded
    uint32_t n_slots = 0;
    std::vector<std::array<int16_t, 2>> uv;  // per slot (s, t: / 4096)
    int8_t index_header[4] = {};
    std::vector<int8_t> indices;  // the index list as unpacked (signed bytes)
    std::vector<TexturePrim> textures;
    // the kick program (draw start 0x00e)
    std::vector<KickOp> ops;
    std::vector<KickVertex> verts;
    std::vector<Dep> deps;
    uint32_t kicks = 0;
    uint8_t endq = 0, endq_ord = 0;
    bool kicks_ok = false;
    std::string kicks_note;
    uint16_t vif_uv_addr = 0, vif_index_addr = 0, vif_tex_addr = 0;  // the UNPACK addresses (relative to the buffer base)
    uint32_t vif_tex_off = 0;    // the texture prims' offset in the VIF list
    // skinning
    bool skin_ok = false;
    std::vector<std::array<uint8_t, 2>> matrix_transfers;  // (joint, VU0 address)
    std::vector<SkinVertex> vertices;
    std::vector<uint16_t> duplicates;  // per duplicate slot: the vertex-cache index it copies
    uint32_t tail = 0;                 // the last `tail` slots take the record's flat colour
};

struct MobyClass {
    int32_t level = -1;
    int32_t o_class = -1;
    bool armor = false;           // the hero's (class 0's) mesh from the armor file
    std::vector<uint8_t> header;  // the class header (0x48 bytes as stored; the sequences' offsets follow it, +0x0c their count)
    uint8_t lod_count[2] = {};    // +4 / +5
    uint8_t metal_count = 0;      // +6
    uint8_t extra_count = 0;      // the packets past the metal ones (to what +0x10 points at: lod 3)
    float scale = 1.0f;           // +0x24
    std::array<float, 4> bsphere = {};
    std::array<uint8_t, 16> texture_remap = {};
    std::vector<Packet> packets;  // high, low, metal
};

bool write_class(const std::string& path, const MobyClass& c);
bool read_class(const std::string& path, MobyClass& c);

}  // namespace rac3::mrp

#endif
