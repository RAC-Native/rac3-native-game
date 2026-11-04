// Level of Detail (M8: Options > Graphics > Level of Detail; rac1-native-game's LOD slider, src/game/render/mrp_lod.h there, adapted).
// Host code (`// orig: (none)`), outside src/game/: no regeneration.
//
// rac1 runs each world pass and the moby pass a second time (a shadow run on a journal of EE memory) with the distances they read
// scaled, and draws that run's chain. RAC3's widened view already runs each draw frame twice (view_widen.h): first the picture, on a
// journal whose every byte is put back, then the game's own. The level of detail is applied to the picture's run only: at its start
// the distances the passes read are scaled in memory (put back with the rest after the run), so the frame shown is drawn with more
// detail further away while the game's own run - its decisions, its state - is the original's. With a level of detail other than
// Original the double run is made at 4:3 too.
//
// The distances (level 1's addresses; RC1's in rac1's mrp_lod.cpp, the same passes):
//   - tfrag (0x4adbc0): the LOD bands' three distances 0x1e0f20.. (120, 80, 40 on level 1), the bands 0x1e0f30.. and the morph's
//     terms 0x2eebf0.. derived from them by 0x4ad818 (run again);
//   - tie (0x4af6d0, its classes' list 0x23c580, *(0x1e0f50) of them): a class's three LOD distances +0x10 / +0x14 / +0x18, its
//     instances' (*(0x1e0f54) + 0x20 x class +0x20, class +0x3e of them) draw distance byte +0x1c (x 16 units), the pass's
//     maximum *(0x1e0f94) (x 16 units after >> 4);
//   - shrub (0x4a2198, its classes' list 0x2384f0, *(0x1e0e40) of them): an instance's (class +0x18, class +0x16 of them) draw
//     distance +0x10 (a float), its far variant's switch byte +0x17 (the class +0x1c: none when 0), the pass's maximum *(0x1e0e58);
//   - the mobys (the list *(0x1e009c), 0x100 bytes each, to a moby whose state +0x20 is 0xff): the draw distance +0x32 (a halfword,
//     the minimum with the draw loop's *(0x1e00d0)), the far model's distance +0x62 (a byte).
// Maximum: x16 (the bands keep their order), the draw distances at most their type's largest, the shrubs' far variants off.
#ifndef RAC3_RENDER_VIEW_LOD_H
#define RAC3_RENDER_VIEW_LOD_H

namespace rac3::mrpw {

// orig: (none) the scale of the distances from the Graphics row's value (0 Original: 1; 25 Low x2; 50 Medium x4; 75 High x8; 100
// Maximum x16)
float view_lod_scale(int lod);
// orig: (none) the scale the next draw frames' pictures take (1: Original, nothing done); the host each frame, any thread
void view_lod_set(float scale);
float view_lod();
// orig: (none) the distances scaled in EE memory (view_widen.cpp, at the picture's run's start, on its journal: put back after it)
void view_lod_patch(float scale);

}  // namespace rac3::mrpw

#endif
