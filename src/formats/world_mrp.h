// The MRP world asset (world.mrpw): a level's tfrags, shrub classes and tie classes as the world's VU1 programs draw them,
// rac1-native-game's format (its src/formats/world_mrp.h) byte for byte, so that rac1's renderer reads RAC3's levels as its
// own (docs/renderer-port.md M4). Written by the setup (src/setup/world_export_tool.cpp, `rac3-worldexport`) into
// assets/generated/mrp/world/level<N>/world.mrpw; checked against what the running game feeds its VU1 programs
// (RAC3_MRP_ASSET_CHECK, src/mrp/mrp_asset_check.h). docs/formats/level-core.md "The world asset".
//
// For each program start the asset keeps the static part of the VU1 data memory (what the pass's chain UNPACKs from the
// level's own data: the class packet / the tfrag's VIF lists, as the level load left them) and its "kick program": the GS
// stream the program sends, as ops (a GIF tag, a texture prim's A+D, a vertex) whose vertices name their inputs (the
// packet's decoded vertex arrays). What changes per frame (the instance's matrix rows, its lit colours, fade, fog; the
// pass's constants) is not in the asset. The VU1 images are not in the file: they are derived from the VIF lists where
// they are used (src/mrp/world_assets.h).
//
// RAC3: the tfrags and the shrub classes as rac1's (M3b), the tie classes in a record of RAC3's own (M3c: its tie program and
// packet are not RC1's), the file's version 2. Host code (no original function).
#ifndef RAC3_FORMATS_WORLD_MRP_H
#define RAC3_FORMATS_WORLD_MRP_H

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rac3::mrpw {

constexpr uint32_t kWorldMagic = 0x5750524du;  // "MRPW"
constexpr uint32_t kWorldVersion = 2;  // (2: RAC3's tie record; 1 rac1's, never written with ties)

// One step of the GS stream a program kicks.
enum class OpKind : uint8_t {
    Tag = 0,      // a GIF tag (`tag`): PACKED with its NLOOP / PRIM / EOP as kicked
    Texture = 1,  // the A+D data of the packet's texture prim `index`
    Vertex = 2,   // a vertex (STQ, RGBAQ, XYZF2): `index` into the packet's vertex ops (`verts`)
    Other = 3,    // another qword the GIF reads (`tag` holds it): never seen in the shipped data
};
struct Op {
    OpKind kind = OpKind::Vertex;
    uint16_t index = 0;
    uint64_t tag[2] = {};
};

// A kicked vertex of a shrub packet: which of the packet's vertices (decoded arrays) fed it. The trace runs the ported
// program on tagged inputs (src/setup/world_trace.cpp): position, Q, UV and colour index sources are what
// the program's pipeline really took.
// A ShrubKickVertex colour >= kTwiceBase reads VU1 memory at 2 x (the colours' base, block + 5) + (colour - kTwiceBase): the vertex
// after a mid-list end flag (the 0x8000 bit of a vertex's n) adds the base twice (the end path's IADD runs on an index the
// pipeline had already based). 7 packets in RC1 (6-vertex packets flagged at their third); RAC3's shrub A bases it once
// (src/mrp/world_mrp.h), so its traces have none. Kept as rac1 has it.
constexpr uint16_t kTwiceBase = 0x200;
struct ShrubKickVertex {
    uint16_t pos = 0;     // the vertex whose position the instance's rows transform
    uint16_t q = 0;       // the vertex whose 1 / w the projection uses
    uint16_t uv = 0;      // the vertex whose (s, t, h) STQ takes
    uint16_t colour = 0;  // the instance's lit colour index (0..23) the RGBA takes
};

// A texture prim of a packet: the A+D qwords as the class data stores them (the level load rewrites TEX0 / CLAMP:
// 3.3) and the local texture (the class's 16-byte remap names the level texture).
struct TexturePrim {
    std::array<std::array<uint64_t, 2>, 5> ad{};  // (data, register address) as stored in the file (shrub: 4 used, tie / tfrag: 5)
    uint8_t n = 4;
    int32_t local_texture = -1;
    int32_t texture = -1;  // the level texture (shrub / tie / tfrag table of the core), -1 unknown
};

struct ShrubPacket {
    std::vector<uint8_t> vif;            // the packet's VIF list (as the class stores it: the chain REFs it)
    std::vector<uint8_t> image;          // the VU1 data memory it unpacks, from the buffer base (derived: not in the file)
    // decoded (the three UNPACKs: header + GIF tags + texture prims; positions (s16 x3, the GS slot offset); (s, t, h, n | stop))
    int32_t header[4] = {};              // texture count, GIF tag count, vertex count, vertex offset
    std::vector<std::array<int16_t, 4>> pos;  // x, y, z, slot offset
    std::vector<std::array<int16_t, 4>> uv;   // s, t, h (/ 4096), n | 0x8000 (the end)
    std::vector<TexturePrim> textures;
    // the kick program (the no-clip program shrub A)
    std::vector<Op> ops;
    std::vector<ShrubKickVertex> verts;
    bool kick_ok = false;
    std::string kick_note;
};

struct ShrubClass {
    int32_t o_class = -1;
    uint32_t index = 0;  // the class's position in the core's shrub class table
    std::vector<uint8_t> header;  // 0x40 bytes
    std::array<uint8_t, 16> texture_remap{};
    std::vector<ShrubPacket> packets;
};

// ---- ties: RAC3's own (version 2; M3c). RC1's tie A / B record (rac1's dinky / fat vertices, colour index lists) does not fit
// RAC3's tie program (src/mrp/tie_mrp.h: Going Commando's packet with RAC3's head, the lists converted in place by a set-up
// start, a colour qword per vertex, the culling table): the record is the packet as the chain sends it, what the set-up starts
// leave in VU1 memory, and per draw start its kick program, traced as the batch MRP traces it at run time
// (src/mrp/tie_trace.h: the same code). ----

// A kicked vertex of a tie draw: its sources (list qwords from vi2, 1-based; 0 none: the Q the program found), the colour
// (the instance's colour qword, 1-based), which morph (position A m + B, A the qword before), and (0x002) its culling test.
struct TieKickVertex {
    uint16_t pos = 0;     // the qword whose position the instance's rows transform
    uint16_t q = 0;       // the qword whose P.w its Q divides 1 by
    uint16_t q1 = 0;      // the qword whose P.w STQ's Q divides 1 by
    uint16_t uv = 0;      // the qword whose s t q STQ takes
    uint16_t colour = 0;  // the instance's colour
    uint8_t morph = 0;    // bit 0: pos morphs, bit 1: q, bit 2: q1
    uint8_t cull = 0;     // (0x002) bit 0: it closes a strip triangle the culling loop tests, bit 1: an odd one
    uint16_t cull_a = 0, cull_b = 0;  // (0x002) the strip's two kicked vertices before it
    uint16_t cull_bits = 0;           // (0x002) the strip's winding bits (the table's w)
};
// A buffer qword the draw kicks from memory (a GIF tag or an A+D the set-up start wrote): its offset from the output buffer
struct TieSkel {
    uint16_t off = 0;
    std::array<uint32_t, 4> w{};
};
// A packet's draw starts (0x000; 0x002 the same with the culling) after its set-up starts, as the batch MRP's template has them:
// one record for the starts and set-up starts whose traces are the same but for the start (and 0x002's culling).
struct TieDraw {
    std::vector<uint16_t> setups;  // the set-up starts before it (0x008, 0x00a)
    uint8_t starts = 0;            // bit 0: 0x000, bit 1: 0x002 (the culling: the vertices' cull fields, `cullq`)
    std::vector<uint32_t> regs;  // the key's registers (tie_trace.h key_regs): the start (0x000's here), vi2, vi5, vi14, the lists' ends - vi15
    uint32_t l0 = 0, n = 0, ext = 0;  // the list's VU1 qword (vi2), its qwords to the next region, those the kicks depend on
    uint32_t chain = 0;               // the list's qwords the packet's chain writes (its vertices' UNPACK); the kicks read past them
                                      // (the program's pipeline, two qwords): there VU1 memory has the packets drawn before's (the
                                      // export: what the pass's set-up leaves), their x y z read by no kick, their w the identity's
    std::vector<uint8_t> list;        // ext qwords as the set-up start leaves them (x y z floats, w the output slot)
    std::vector<uint8_t> wonly;       // per list qword (1-based, to ext): 1 the kicks read its w only
    std::vector<TieSkel> skel;        // the tags and A+D it kicks from the buffer
    std::vector<std::array<uint32_t, 4>> cullq;  // (0x002) VU1 qwords 30.. (the strips' count, per strip end x, start z, bits w)
    std::vector<Op> ops;              // Tag / Texture (A+D: `tag` the qword, `index` its buffer offset) / Vertex
    std::vector<TieKickVertex> verts;
    uint32_t kicks = 0, ncol = 0;
    uint16_t endq = 0;  // the Q it leaves (the qword of its last DIV, 0 the one found)
    uint8_t endq_morph = 0;
    bool kick_ok = false;
    std::string kick_note;
};

struct TiePacket {
    uint8_t lod = 0, index_in_lod = 0;
    std::array<uint8_t, 16> entry{};  // the class's packet entry (+0 the data's offset from the class; +4 the texture count, +6 / +7
                                      // the header's UNPACK size / quadwords, +8 / +9 the vertices' offset (qwords) / quadwords)
    std::vector<uint8_t> data;        // the packet's data, from its head to its vertices' end
    std::vector<int32_t> prims;       // per texture k (VU1 1 + 5 k): the class texture prim the chain sends (+0x10 + 4 k / 0x50)
    std::vector<uint8_t> vif;         // the chain's UNPACKs of the packet, as VIF codes and data (the head, the prims, the header, the
                                      // vertices; the set-up start 0x006 between the header and the vertices): derived, not in the file
    std::vector<TieDraw> draws;
};

struct TieClass {
    int32_t o_class = -1;
    uint32_t index = 0;
    std::vector<uint8_t> header;   // 0x80 bytes as the file stores it
    std::array<uint8_t, 16> texture_remap{};
    float scale = 1.0f;
    std::vector<TexturePrim> textures;  // the class's texture prims (the ad-gif table at +0x1c, 0x50 bytes each)
    std::vector<TiePacket> packets;     // every LOD's
};

// A tfrag (the level's 0x40-byte entry and its data). The tfrag pass sends, per visible entry, one of three images of its
// VIF lists (13): far (the lod 2 list: code 6), mid (the shared list up to lod 1's end: codes 8 / a), near
// (the shared list's common part, then the lod 0 list: codes e / 10 / 12, and the clipping program's code 2), then the
// entry's lit colours (STCYCL 2 / 1, V4_8 unsigned, from the entry's rgba_verts_loc: one qword in two).
struct TfragImage {
    std::vector<uint8_t> image;    // the VU1 data memory the lists unpack (from the buffer base, TOPS-relative; derived)
    std::vector<uint8_t> written;  // per qword of `image`: 1 if a list wrote it (derived)
    uint16_t colour_addr = 0, colour_count = 0;  // the colours' UNPACK: address (buffer-relative), count
    std::array<std::array<uint16_t, 2>, 2> refs{};  // the chain's REFs (qword offset in the entry's data, qwc); qwc 0: none
};
struct TfragEntry {
    uint32_t index = 0;
    std::array<uint8_t, 0x40> header{};  // the 0x40-byte entry as the file stores it (+0x10: its data's offset)
    std::vector<uint8_t> data;             // the entry's data (its VIF lists, the colours' base, lights)
    std::array<TfragImage, 3> lods;        // far, mid, near
    std::vector<TexturePrim> textures;     // the entry's texture prims (5 qwords each, at +tex_ofs; TEX0's word: the tfrag texture)
};

struct World {
    int32_t level = -1;
    std::vector<ShrubClass> shrubs;
    std::vector<TieClass> ties;
    std::vector<TfragEntry> tfrags;
};

bool write_world(const std::string& path, const World& w);
bool read_world(const std::string& path, World& w);

}  // namespace rac3::mrpw

#endif
