// The host's picture of the game's frame: the GS replica (runtime/gs) fed by the game's VIF1 / GIF DMA transfers
// (runtime/kernel/ee_hw.h's sink), its primitives drawn over the window once a frame, the frame's size and its screen
// from the GS's display registers the game set (PMODE, DISPFB, DISPLAY).
#pragma once

#include <runtime/gs/gs_emu.h>
#include <game/ovl/menu_snapshot.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace rac3::mrpw {
struct WorldFrame;
}

namespace rac3::host {

// After the GL context is up: the replica's drawing, the DMA sink. `async_sink`: the sink on a thread of its own (the DMA's
// streams run there in their order while the game's thread goes on; the game's thread waits for it where it reads what the sink
// makes: the frame taken, a GS -> EE transfer, CSR).
void gs_display_init(bool async_sink = false);
// (the world renderer, src/render/mrp_world_scene.h; the game's thread, before the VIF1 stream they belong to is sent) the next
// VIF1 stream's spans the replica runs dry (gs_emu.h Gs::set_stream_dry), in the sink's order
void gs_display_vif1_dry(const std::vector<gs::Gs::DrySpan>& spans);
// (M8, a HUD wider than 4:3: src/render/hud_wide.h; the game's thread, before the VIF1 stream they belong to is sent) the next VIF1
// stream's HUD elements' spans (gs_emu.h Gs::set_stream_hud), in the sink's order
void gs_display_vif1_hud(const std::vector<gs::Gs::HudSpan>& spans);
// The sink's thread done with what was sent (the reports at the end read its state); gs_display_stop ends it.
void gs_display_sync();
void gs_display_stop();
// The frame the game drew since the last call, into the window's framebuffer (win_w x win_h), then a new frame begun.
void gs_display_frame(int win_w, int win_h);
// (RAC3_FRAME_PROF) the milliseconds the DMA sink took since the last call
double gs_display_sink_ms();
// (RAC3_FRAME_PROF, the sink's own thread) the milliseconds the game's thread waited for it since the last call, and how many waits
double gs_display_drain_ms(int* waits);

// The pipelined frame (src/host/frame_pipe.h): gs_display_frame in two halves. A frame the game drew, taken on the game's thread
// at its update's end (the replica's primitives, the display's registers, a movie's picture: what the drawing reads), the
// replica begun again for the next frame; then drawn on the GL's thread, while the game's thread updates the next frame.
// gs_display_take then gs_display_draw draw what gs_display_frame draws (not the testing modes: RAC3_GS_DISPLAY, the MRP's dual
// check, which keep gs_display_frame).
struct DisplayFrame {
    std::unique_ptr<MenuFrame> menu;
    const MenuFont* ui_font = nullptr;
    std::vector<gs::Primitive> prims;
    bool fx_external = false;
    gs::Gs::TexStats tex;  // (RAC3_FRAME_PROF)
    uint32_t fbp = 0, fbw = 0, psm = 0;  // the display's (DISPFB's page, width and format, its size)
    int w = 640, h = 448;
    double sink_ms = 0;    // (RAC3_FRAME_PROF) the sink's time since the frame before was taken
    bool ready = false;    // taken (gs_display_wait)
    bool movie = false;    // a movie's picture instead (movie_img)
    bool travel = false;   // the flight between two planets in a widened view (travel_clear)
    bool travel_wide = false;  // that flight drawn in the widened view (view_widen.h view_widen_flight)
    bool own_models = false;  // the vendor's or the pause menu's frame: its models in the game's own 4:3 projection (menu_models_shown)
    gs::TexImage movie_img;
    std::shared_ptr<mrpw::WorldFrame> world;  // the world renderer's scene of the frame (src/render/mrp_world_scene.h; null: none)
};
// On the game's thread: the frame taken into `f` (whose primitives must be empty: gs_display_draw leaves them so). With the sink
// on its own thread the replica's part is taken there, after the transfers sent before: gs_display_wait waits for it.
void gs_display_take(DisplayFrame& f);
void gs_display_wait(DisplayFrame& f);
// On the GL's thread: `f` drawn into the window's framebuffer (win_w x win_h); then its primitives released (after the picture's
// swap: freeing the frame's primitives and batches is off the way to the screen).
void gs_display_draw(DisplayFrame& f, int win_w, int win_h);
void gs_display_release(DisplayFrame& f);
// (M28b) the frames handed to the release thread freed (RAC3_PERF_RELEASE_THREAD): before the end, on the GL's thread
void gs_display_release_sync();

// (the debug menu's Rendering tab, src/_devtools) The pipelined frame's primitives left out of its drawing by kind, a debug view:
// the VU1 programs' own kicks (the projected 3D no MRP drawer makes), the MRP's batches, the rest (the EE's GS packets: the 2D,
// the HUD, the text, the sky). Set on the GL's thread. (The frames in a row, gs_display_frame, draw everything.)
struct DisplayFilter {
    bool hide_vu = false, hide_batches = false, hide_2d = false;
};
DisplayFilter& gs_display_filter();
// The last frame drawn: its primitives by kind, its display (the GL's thread).
struct DisplayStats {
    size_t prims = 0, vu = 0, batches = 0, other = 0;
    int w = 0, h = 0;
    uint32_t fbp = 0, fbw = 0, psm = 0;
    bool movie = false;
};
DisplayStats gs_display_stats();

}  // namespace rac3::host
