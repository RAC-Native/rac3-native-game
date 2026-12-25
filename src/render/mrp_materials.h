// The surface materials (rac1-native-game's Surface Detail, the engine's rac::look; docs/materials.md): metal, wet, puddle, lava, water,
// mud, quicksand, grass and the glow on the textures a level's light file names (data/lights/levelNN.txt: "material", "emissive").
// Host code (`// orig: (none)`), nothing of the game's state read or written.
//
// How it plugs into the world renderer (mrp_world_renderer.cpp): a lit batch whose texture a line names is drawn with the lit programs'
// material form (MRP_MAT: the engine's GLSL spliced in, the same vertex programs); every other batch with the programs it had. With no
// line, or Graphics Original, no such program is made and nothing is bound: the picture is the one without this module.
#ifndef RAC3_RENDER_MRP_MATERIALS_H
#define RAC3_RENDER_MRP_MATERIALS_H

#include <formats/mrp_textures.h>

#include <rac/look/look.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rac3::mrpw {

struct RenderView;

// orig: (none) the lines' slots and their table for the lit frame of view `v` (the drawing thread, after lighting_frame_begin). False: no surface of this level is drawn with a material or a glow
bool materials_frame(const RenderView& v);
// orig: (none) the frame being drawn not lit
void materials_off();
// orig: (none) the slot of texture `tex` of the texture table `table` (mrp_world_renderer.cpp Level: 0 tfrag, 1 tie, 2 shrub, 3 the
// level's mobys, 4 + k armor file k's); 0: drawn as without a material
int materials_slot(int table, int tex);
// orig: (none) (OpenGL) the frame's table into its buffer (nothing without materials); the buffer on its binding for a material program
void materials_upload_gl();
void materials_bind_gl();
constexpr unsigned kMatBinding = 7;  // (OpenGL's: the world's programs use 0 .. 5)
// orig: (none) (Vulkan) the table's bytes for the lit set's third binding (null: none this frame)
const void* materials_table(size_t* bytes);

// orig: (none) (OpenGL) the lit fragment program `lit` (kFs with the lighting's part, MRP_LIT defined) in its material form.
// tools/gen_vk_shaders_world.py makes Vulkan's from the same strings
std::string material_fs(std::string lit);
extern const char* const kMatHead;

// ---- the debug menu's (Rendering tab, "Materials"): a line tried before it is written ----
// orig: (none) (any thread) `s` drawn as if it were the level file's last line, until another call; `flash`: its texture glows on and off
// instead, to be found in the picture. Null: none. It needs what the lines need (Graphics Enhanced, Surface Detail on)
void materials_try(const rac::look::Surface* s, bool flash);
// orig: (none) (any thread) the textures the last lit frame drew while a line was tried, as its kind, class and texture (nothing else set)
std::vector<rac::look::Surface> materials_drawn();
// orig: (none) (testing, RAC3_MATERIALS_SHEET) the level's textures, by table, written as numbered sheets; nothing without the variable
void materials_sheet(int level, const std::vector<std::vector<formats::Texture>>& tables);

}  // namespace rac3::mrpw

#endif
