// The MRP moby asset (src/formats/moby_mrp.h) as its users take it: read from assets/generated/mrp/moby/level<N>/, each packet's
// VU1 image derived from its VIF list with the VIF (runtime/vu: the UNPACKs the moby pass's chain does, at a buffer base 0,
// with the pass's mask and columns). Used by the setup's moby exporter (src/setup/moby_export.cpp) and the in-game asset check
// (mrp_asset_check.h). Host code (`// orig: (none)`).
#ifndef RAC3_MRP_MOBY_ASSETS_H
#define RAC3_MRP_MOBY_ASSETS_H

#include <formats/moby_mrp.h>

#include <cstdint>
#include <string>
#include <vector>

namespace rac3::mrp {

// The qwords the moby program reads from its buffer base (moby_trace.h: the slots, the header and index list at 0x12d.., the
// texture prims after it) and that the VIF list fills: up to 0x200.
constexpr uint32_t kMobyImageQwords = 0x200;
// The moby pass's GIF tags at buffer qwords 0x123 (the A+D tag; its x the fog's floor) and 0x124 (the vertices' tag; its x the
// projection's numerator): lanes y z w as the pass sends them with its constants (from the projection block 0x1e7600; level 1's
// frames), which the program's kicks keep
constexpr uint32_t kMobyTagAd[3] = {0x103e4000u, 0x0000000eu, 0};
constexpr uint32_t kMobyTagV[3] = {0x303e4000u, 0x00000412u, 0x303ec000u};
// The words of a packet's dependencies (the qwords the program read), from its image and the tags; false: one of another qword
bool derive_deps(Packet& p);
// A packet's image: its VIF list run at buffer base 0 (TOPS: its UNPACKs carry FLG) with the moby pass's STCYCL 4 / 4, STMASK
// 0x20202020 and STCOL 0x1000 (the UVs' z and w); `written`: per qword 1 if the list writes it.
std::vector<uint8_t> moby_image(const Packet& p, std::vector<uint8_t>* written = nullptr);
void derive_images(MobyClass& c);  // (and the dependencies' words)
// The classes from outside the levels: the hero's armors (the TOC's fifth global header) and the classes of its fourth (the
// asset files by id, 4000..5999: three moby classes among them), as the "levels" kArmorDir and kToc3Dir.
constexpr int kArmorDir = -1, kToc3Dir = -2;
// Every <class>.mrpm of <dir>/level<N> (or the armors', the fourth header's), their images derived.
bool load_mobys(const std::string& dir, int level, std::vector<MobyClass>& out);
std::string moby_level_dir(int level);  // "level<N>", "armor", "toc3"

}  // namespace rac3::mrp

#endif
