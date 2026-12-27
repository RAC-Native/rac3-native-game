#pragma once

#include <rac/facade/scene.h>

namespace rac3::gs {
struct DrawState;
struct HostDrawCtx;
}
namespace rac3::mrpw {
struct RenderView;
}

namespace rac3::native {

// Carried with the packet whose marks will be drawn, including across a pause.
struct World {
    uint32_t id = 0;
    rac::scene::Wind wind;
    float centre_x = 0, centre_y = 0;  // GS pixels before XYOFFSET
    double z = 0, inverse = 0;  // GS Z = z + inverse / view depth
};
World put_world(int level, const mrpw::RenderView& view, unsigned passes);
bool draw_world(const World& world, const gs::HostDrawCtx& ctx, const gs::DrawState& state);

}  // namespace rac3::native
