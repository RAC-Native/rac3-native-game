#pragma once

#include <rac/facade/scene.h>

namespace rac3::gs {
struct DrawState;
struct HostDrawCtx;
struct HostState;
}
namespace rac3::mrpw {
struct RenderView;
}

namespace rac3::native {

// Carried with the packet whose marks will be drawn, including across a pause.
struct World {
    uint32_t id = 0, generation = 0;
    bool marker_only = false, terrain = false;
    rac::scene::Wind wind;
    float centre_x = 0, centre_y = 0;  // GS pixels before XYOFFSET
    float light_scale = 1;  // VU W per world unit for the lighting passes
    double z = 0, inverse = 0;  // GS Z = z + inverse / view depth
};
// Only the observed frame on the game thread. The hidden, narrow view keeps its own passes.
inline bool marker_only = false;
bool can_omit_chains();
World put_world(int level, const mrpw::RenderView& view, unsigned passes);
// Shared between the shadow and colour passes on the rendering thread.
bool prepare_world(const World& world, bool sun_started);
void cast_world(const float* vp);
bool draw_world(const World& world, const mrpw::RenderView& view, const gs::HostDrawCtx& ctx, const gs::DrawState& state, gs::HostState& target);

}  // namespace rac3::native
