// The host's picture of the game's frame: the GS replica (runtime/gs) fed by the game's VIF1 / GIF DMA transfers
// (runtime/kernel/ee_hw.h's sink), its primitives drawn over the window once a frame, the frame's size and its screen
// from the GS's display registers the game set (PMODE, DISPFB, DISPLAY).
#pragma once

namespace rac3::host {

// After the GL context is up: the replica's drawing, the DMA sink.
void gs_display_init();
// The frame the game drew since the last call, into the window's framebuffer (win_w x win_h), then a new frame begun.
void gs_display_frame(int win_w, int win_h);
// (RAC3_FRAME_PROF) the milliseconds the DMA sink took since the last call
double gs_display_sink_ms();

}  // namespace rac3::host
