// The mobys' normals for Per-Pixel Lighting (docs/lighting.md): a normal for every slot of a moby draw, worked out from the positions the
// game's skinning left in the chain, so that the light turns smoothly over a model instead of showing its triangles. Host code
// (`// orig: (none)`), on the scene's worker; nothing of the game's state read or written. Not made, and nothing in the records, when
// the option is off.
//
// The game's own normals (two angle bytes a vertex, turned by the joint's matrix on VU0) do not reach the chain: only the colours lit
// with them do. So: the triangles' normals summed over the vertices that share a place, over all the packets of the moby (the
// positions are the skinning's integers: a shared vertex has the same ones). The class's angle bytes serve twice: they say which side
// of a triangle is the outer one (a strip's winding turns at every triangle), and two vertices at one place with different ones are
// a hard edge, kept apart.
#ifndef RAC3_RENDER_MRP_MOBY_NORMALS_H
#define RAC3_RENDER_MRP_MOBY_NORMALS_H

#include <formats/moby_mrp.h>

#include <array>
#include <cstdint>
#include <vector>

namespace rac3::mrpm {

// A packet's triangles (of its kick program) and its slots' groups, made at its first draw with the option on
struct MobyTris {
    struct Tri {
        std::array<uint8_t, 3> slot{};  // 0 .. ns - 1
        int8_t side = 0;                // the cross product's (b - a) x (c - a): 1 the outer side, -1 the inner; 0 not known: left out
    };
    std::vector<Tri> tris;
    std::vector<int32_t> group;  // per slot the vertex's angle bytes, a | e << 8; -1: not known (no normal)
};
// orig: (none) `corners`: three slots (0 based) a triangle, `ns` the packet's slots, `c` its class, `packet` its index there
MobyTris moby_tris(const mrp::MobyClass& c, size_t packet, const std::vector<std::array<uint8_t, 3>>& corners, uint32_t ns);

// One moby's draws (the same rows) and the normals of all of them together
class MobyNormals {
public:
    // `pos`: ns x y z floats; `out`: ns words, written by finish(): the normal in the moby's space, 10 bits a part (snorm, x lowest); 0: none
    void add(const MobyTris& t, uint32_t ns, uint32_t pos, uint32_t out);
    // `words`: what pos and out are places in
    void finish(uint32_t* words);

private:
    struct Draw {
        const MobyTris* t;
        uint32_t ns, pos, out;
    };
    struct Cell {
        uint64_t key = 0;
        float n[3] = {0.0f, 0.0f, 0.0f};
    };
    std::vector<Draw> draws_;
    std::vector<Cell> cells_;         // open addressing; key 0: free
    std::vector<uint32_t> cell_of_;   // per slot of all the draws
};

}  // namespace rac3::mrpm

#endif
