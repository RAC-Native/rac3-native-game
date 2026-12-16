// The levels' address maps: the host's code written against level 1's addresses (the hand ports, the hooks, the renderer's
// observers, the enhancements) run on another level through its copy of each function and global.
//
// Each level is the whole engine relinked (docs/reversing/overlay_layout.md): a function of level 1 and its copy in level N
// are the same code at other addresses, reading their globals at other addresses. tools/codegen/level_map.py pairs them from
// the two images (the copies compared word for word with what a relink moves masked, the addresses their code builds at the
// same places); tools/codegen/gen_level_table.py writes the pairs as tables (assets/generated: the player's own disc's).
// Level 1's address of a thing is the host's name for it everywhere: `LV(0x1e10e8)` is the packet cursor of the level in
// memory. Level 1 and the core (below 0x1d5680, the same in every image) map to themselves.
//
// Host code: no address of the game is declared here (no `orig:` line: not an input of the generators).
#ifndef RAC3_GAME_LEVEL_MAP_H
#define RAC3_GAME_LEVEL_MAP_H

#include <atomic>
#include <cstdint>

namespace rac3 {

namespace lvmap {
struct Copy {  // a function of level 1 (a1 .. a1 + size) and its copy (an ..): an address inside maps at the same offset
    uint32_t a1, an, size;
};
struct Pair {  // an address the code builds in both images, at the same place
    uint32_t a1, an;
};
struct Segment {  // level 1's lo .. hi (inclusive): the data between pairs of one delta
    uint32_t lo, hi;
    int32_t d;
};
struct LevelTable {
    int level;
    const Copy* copies;
    int ncopies;
    const Pair* globals;
    int nglobals;
    const Segment* segments;
    int nsegments;
};
extern const LevelTable kFrontTable;     // the boot module's addresses and the read back front end's (generated: src/game/front/front_map_data.cpp)
extern const LevelTable kLevelTables[];  // (generated: src/game/level/level_map_data.cpp)
extern const int kLevelTableCount;
}  // namespace lvmap

// The overlay in memory's address of level 1's `a1`: a1 itself on level 1 and in the core; level N's by its map; 0 when the
// level has no map or its map lacks the address (said once on stderr). The boot module (overlay 0): a1 below the overlays,
// else 0.
uint32_t lv_addr(uint32_t a1);
// The overlay (src/game/dispatch.h) of the front end as the game reads it back when a level is left for the title (entry 0x37d200):
// the boot module linked again without its start, so its code at other addresses. Here and not in dispatch.h, which every level's
// generated code includes.
constexpr int kFrontAgain = 100;
// Whether the front end is in memory: the boot module, or the one read back.
bool dispatch_front();
// The front end in memory's address of the boot module's `a`: itself in the boot module and in the core, its copy in the front end
// read back for the title (kFrontAgain); 0 when it has none.
uint32_t front_addr(uint32_t a);
// The same for a host routine the level's generated code calls (`orig(level1):` ports: the movie player's pad read): the level's
// map even with `RAC3_LEVEL_MAPS=0` (that switch turns off the host's ports and hooks, not the routines the game's code needs);
// 0 when the level has no map or it lacks the address.
uint32_t lv_addr_routine(uint32_t a1);
// Level 1's address of the overlay in memory's `an` (the inverse, for what the game hands the host: a callee, a pointer);
// 0 when unknown.
uint32_t lv_level1(uint32_t an);
// Whether the code in memory is level 1's or a level with a map: the host's level-1 ports, hooks and observers run there
// (else they pass through to the game's own code). `RAC3_LEVEL_MAPS=0`: level 1 only, as before.
bool lv_here();
// The map's generation, changed at each change of the overlay in memory (the call sites' caches below).
uint32_t lv_generation();
// (the dispatcher: the overlay in memory changed)
void lv_overlay_changed(int overlay);
// The front end in memory given a map of level 1's addresses (the boot module's: `t`; the front end read back's made from it), while a
// host's level-1 code runs on its copy of a thing: LV and lv_here as in a level. nullptr: as before. (src/render/view_flight.cpp)
void lv_front_map(const lvmap::LevelTable* t);
// The level 1 addresses the map lacked on this level so far (the testing runs print them).
int lv_missing();

// A call site's cache of a constant address: one compare a call.
template <uint32_t A>
inline uint32_t lv_cached() {
    static std::atomic<uint64_t> c{0};
    const uint64_t g = lv_generation();
    const uint64_t v = c.load(std::memory_order_relaxed);
    if ((v >> 32) == g) return static_cast<uint32_t>(v);
    const uint32_t r = lv_addr(A);
    c.store(g << 32 | r, std::memory_order_relaxed);
    return r;
}

}  // namespace rac3

// Level 1's address `a` (a constant) in the level in memory.
#define LV(a) (::rac3::lv_cached<static_cast<uint32_t>(a)>())
// The upper half a `lui` builds for level 1's address `a` (with the lower half's sign: `lui r,hi; lw x,lo(r)`), in the level in
// memory: what a hand port leaves in the register the original's lui wrote.
#define LVHI(a) ((LV(a) + 0x8000u) & 0xffff0000u)

#endif
