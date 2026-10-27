// The hand ports of level 1's draw frame and of its moby pass (docs/renderer-port.md, M2), installed at their hook
// points (tools/codegen/gen/hooks.txt): the draw frame 0x4010d0 (render_frame.cpp, rac1's render_frame), the moby pass
// group (src/game/ovl/moby_pass_port.h) and the moby draw loop (src/game/ovl/moby_draw.h). Each hook runs the port for
// level 1's code and the original (the hook's `orig`) for the boot module's, which sits at the same addresses.
//
// The ports' declarations carry no `orig:` line (the generators would glue the generated callers to them: they are
// called at their hook points instead); the addresses are on their definitions.
#ifndef RAC3_GAME_RENDER_RENDER_FRAME_PORT_H
#define RAC3_GAME_RENDER_RENDER_FRAME_PORT_H

#include <game/dispatch.h>
#include <game/lib/orig_regs.h>

#include <cstdint>

namespace rac3 {

// level 1's draw frame (its hook point 0x4010d0; a0 the camera, rac1's render_frame)
void render_frame(OrigRegs& r);

// The hand ports at their hook points (RAC3_HAND_PORTS=0: none, the generated originals run). Called by the host before
// the observers' hooks (src/mrp/frame_hooks.h), which chain over them. Whether they are on.
bool render_ports_install();
bool render_ports_on();

// The hand ports' hooks, for the host's check (src/host/port_check.h): the hook points and their ports' hooks.
struct PortPoint {
    uint32_t addr;
    const char* name;
    HookFn hook;
};
const PortPoint* render_port_points(int* count);

}  // namespace rac3

#endif
