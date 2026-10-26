// The host's picture of the game's frame: the GS replica (runtime/gs) fed by the game's VIF1 / GIF DMA transfers
// (runtime/kernel/ee_hw.h's sink), its primitives drawn over the window once a frame, the frame's size and its screen
// from the GS's display registers the game set (PMODE, DISPFB, DISPLAY).
#pragma once

#include <runtime/gs/gs_emu.h>

#include <cstdint>
#include <vector>

namespace rac3::host {

// After the GL context is up: the replica's drawing, the DMA sink.
void gs_display_init();
// The frame the game drew since the last call, into the window's framebuffer (win_w x win_h), then a new frame begun.
void gs_display_frame(int win_w, int win_h);
// (RAC3_FRAME_PROF) the milliseconds the DMA sink took since the last call
double gs_display_sink_ms();

// The pipelined frame (src/host/frame_pipe.h): gs_display_frame in two halves. A frame the game drew, taken on the game's thread
// at its update's end (the replica's primitives, the display's registers, a movie's picture: what the drawing reads), the
// replica begun again for the next frame; then drawn on the GL's thread, while the game's thread updates the next frame.
// gs_display_take then gs_display_draw draw what gs_display_frame draws (not the testing modes: RAC3_GS_DISPLAY, the MRP's dual
// check, which keep gs_display_frame).
struct DisplayFrame {
    std::vector<gs::Primitive> prims;
    bool fx_external = false;
    gs::Gs::TexStats tex;  // (RAC3_FRAME_PROF)
    uint32_t fbp = 0;      // the display's (DISPFB's page, its size)
    int w = 640, h = 448;
    bool movie = false;    // a movie's picture instead (movie_img)
    gs::TexImage movie_img;
};
// On the game's thread: the frame taken into `f` (whose primitives must be empty: gs_display_draw leaves them so).
void gs_display_take(DisplayFrame& f);
// On the GL's thread: `f` drawn into the window's framebuffer (win_w x win_h), its primitives released.
void gs_display_draw(DisplayFrame& f, int win_w, int win_h);

}  // namespace rac3::host
