// Options > Display > Anti-Aliasing: FXAA over the frame's 3D (docs/settings.md "Anti-Aliasing"). Host code (`// orig: (none)`):
// it reads and draws the 3D's target only. Off (the default): nothing is copied or drawn, and no program is made.
#ifndef RAC3_RENDER_MRP_FXAA_H
#define RAC3_RENDER_MRP_FXAA_H

namespace rac3::mrpw {

struct PostTarget;

// orig: (none) the 3D drawn so far into `t` (mrp_lighting.h) smoothed where it has an edge, on the target's own pixels, inside the
// scissor box its 3D was drawn with; its alpha kept. After the frame's last moby place, the post pass and the ambient particles,
// before the effects and the 2D: the HUD and the text stay sharp. OpenGL, Vulkan and DirectX 12
void fxaa_pass(const PostTarget& t);

}  // namespace rac3::mrpw

#endif  // RAC3_RENDER_MRP_FXAA_H
