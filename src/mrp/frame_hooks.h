// The draw frame's observers (docs/renderer-port.md, M0 / M1): host functions at the hook points of level 1's draw frame,
// its passes and effects, the moby pass, the skinning and the camera update (tools/codegen/gen/hooks.txt), each one running
// the generated function as it is (the hook's `orig`, or the hook installed there before it: the MRP's skinning) and
// noting, around it, what the renderer carried over from rac1-native-game takes from it:
//   - each pass's range of the frame's chain: the frame packet's cursor 0x1e10e8 before and after the call, [first, end) the
//     tags it appended (rac1's mrpw::scene_note_pass, src/game/render/mrp_world_scene.h there, is the consumer it feeds);
//   - the poses: each skinning record (0x3f6ff0's a0) with its work area (a1), its joints' pose then on the scratchpad
//     (rac1's g_moby_pose_observer, src/game/ovl/moby_skin.h there);
//   - after the camera update 0x3f3660 a callback (the debug menu's free camera, later: src/_devtools/README.md).
// The frame's notes are complete at the draw frame's return (0x4010d0); the chain they describe is the packet the next frame
// sends (docs/reversing/main_loop.md §3, step 3).
//
// Switches (testing; nothing is installed without them):
//   RAC3_FRAME_HOOKS=1        the hooks installed, observing (no effect on the game: EE memory and the pictures the same)
//   RAC3_FRAME_HOOKS_CHECK=1  as 1, and each VU1 start placed in the chain (the DMA's tag it came from, runtime/kernel/ee_hw.h
//                             hw_dma_sources) and so in a noted range: per frame and program, the starts inside the ranges of
//                             the program's pass against all the starts of that program (those the batch MRP's start hooks
//                             see); a summary at exit. Frames RAC3_FRAME_HOOKS_FROM..RAC3_FRAME_HOOKS_TO (2000..3000). The DMA
//                             sink on the game's thread (as the MRP's checks).
// Host code (`// orig: (none)`), outside src/game/ (its headers are not the generators').
#ifndef RAC3_MRP_FRAME_HOOKS_H
#define RAC3_MRP_FRAME_HOOKS_H

#include <cstdint>
#include <vector>

namespace rac3::mrp {

// What a hook point is (the first four as rac1's scene_note_pass numbers its passes: 0 tfrag, 1 tie, 2 shrub, 3 the sky).
enum Pass : int {
    kPassTfrag = 0,   // 0x4adbc0
    kPassTie,         // 0x4af6d0
    kPassShrub,       // 0x4a2198
    kPassSky,         // 0x405768
    kPassMobys,       // the moby pass 0x438120
    kPassMobys2,      // the moby pass of mode 2, 0x4009b8
    kPassMobyDraw,    // the moby draw loop 0x43ea78 (inside a moby pass)
    kPassMobyShadows, // 0x437b48 (inside the moby pass's end)
    kPassDropShadows, // 0x4a0830 (inside the moby shadows)
    kPassParticles,   // 0x45e810
    kPassDecals,      // 0x402830
    kPassLensFlare,   // 0x3f4068
    kPassScreenFx,    // 0x3f4fe0
    kPassSet8,        // set 8's setup 0x4051b8
    kPassList8500,    // the draw lists 0x4024e8, 0x4025b0, 0x402628, 0x4026f0, 0x4027b8
    kPassList8900,
    kPassList8b00,
    kPassList8700,
    kPassListFa18,
    kPassHud,         // the GUI's draw 0x433370
    kPassFrame,       // the draw frame 0x4010d0, whole
    kPassCount
};
const char* pass_name(int pass);

// A range of the frame's chain: the tags `pass` appended, [first, end) (EE addresses of the packet buffer).
struct PassRange {
    int pass = 0;
    uint32_t first = 0, end = 0;
};
// The ranges of the last draw frame completed, in the order the calls returned (a range inside another before it).
const std::vector<PassRange>& frame_passes();
// The poses of that frame: the skinning records (0x3f6ff0's a0, a1) in the order they were skinned.
struct Pose {
    uint32_t rec = 0, work = 0;
};
const std::vector<Pose>& frame_poses();

// Observers (nullptr: none), called on the game's thread: a range as it is noted; a pose before its skinning; a draw frame
// completed (its ranges and poses then in frame_passes / frame_poses); after the camera update.
using PassObserver = void (*)(int pass, uint32_t first, uint32_t end);
using MobyPoseObserver = void (*)(uint32_t rec, uint32_t work);
using FrameObserver = void (*)();
extern PassObserver g_pass_observer;
extern MobyPoseObserver g_moby_pose_observer;
extern FrameObserver g_frame_observer;
extern FrameObserver g_after_camera;

// Installs the hooks (RAC3_FRAME_HOOKS / RAC3_FRAME_HOOKS_CHECK, or `force`: the world renderer's notes, src/render/mrp_world_scene.h; the host, after the MRP's own hooks: the skinning's is
// called from inside this one, the VU1 start hook is the outermost). Whether they are on.
bool frame_hooks_install(bool force = false);
bool frame_hooks_on();
// While quiet (the widened view's second draw frame, src/render/view_widen.h: the game's own, whose drawing is not shown) the
// hooks only run their functions: no ranges, poses or frames noted, no observer called.
void frame_hooks_quiet(bool quiet);
// The host's frame counter (the host, at each frame's start: the check's frames).
void frame_hooks_frame(uint64_t frame);
// The hooks' calls and the check's summary to stderr (the host, at exit).
void frame_hooks_report();

}  // namespace rac3::mrp

#endif
