// A HUD wider than 4:3 (M8: Options > Graphics > HUD; rac2-native-game's "HUD in a wide picture", its docs/widescreen.md, and rac1's
// render_view_hud_note, adapted). Host code (`// orig: (none)`), outside src/game/: no regeneration.
//
// In a widened view the 2D is narrowed to the 4:3 frame in the picture's middle (gs_draw.h Viewport::xscale); with the HUD row wider
// than 4:3 the HUD's elements anchored to a side of the frame are moved toward the picture's edges (Viewport::hud_widen), the rest
// (the HUD's middle, the menus, the text) stays. Which primitives are a side element's is noted where the game draws them: the draw
// frame's HUD block (render_frame.cpp: the GUI's draw, the HUD slots, the GUI screens, the help messages; render_frame_window.h
// g_hud_part_observer) and the calls by address inside it (src/game/dispatch_observe.h g_tr_call_observer) each note the frame
// packet's cursor 0x1e10e8 before and after, so the bytes each element appended to the packet, [first, end); when the packet is sent
// (the VIF1 stream's pieces and the tags they came from, ee_hw_observe.h g_vif1_stream_observer) the pieces whose tag is in a side
// element's bytes are handed to the GS replica with that side (gs_display_vif1_hud, gs_emu.h Gs::set_stream_hud, Primitive::hud).
//
// Picture only: nothing of the game's state is read but the cursor and the elements' own records, nothing is written. Notes are taken
// in the widened draw frame's run (the picture's: view_widen.h), never in the game's own; with the defaults (4:3, or the HUD 4:3
// Original) nothing is noted. RAC3_HUD_LOG=1 (testing): each element and its bytes per draw frame (every 60, from RAC3_HUD_LOG_FROM),
// and the GS replica's box of each element's primitives, taken at 4:3 too.
#ifndef RAC3_RENDER_HUD_WIDE_H
#define RAC3_RENDER_HUD_WIDE_H

#include <cstdint>

namespace rac3::mrpw {

// orig: (none) the observers installed (the host, after the world renderer's: the stream observer chained after it)
void hud_wide_install();
// orig: (none) whether side elements are wanted (`on`: a HUD wider than 4:3 in a widened view) and the frame's sections (`wide`: a
// widened view: the HUD block's bytes are the 2D the frame-sized target narrows, the 3D section's - the sky, the passes, the effects,
// all projected in the widened view - are not, gs_draw.cpp); the host, each frame, any thread
void hud_wide_set(bool on, bool wide);
// orig: (none) the frame start sends a packet no draw frame built (the pause menu's: mode 3's 0x401918 draws without 0x4010d0;
// view_widen.cpp on_kick): the notes dropped, the draw frames' packets they were taken for all sent (their buffers now hold others)
void hud_wide_packet_unnoted();
// orig: (none) a widened draw frame drawn: what the game's mode adds to its packet after it (up to `limit`, the packet buffer's end) is
// 2D, as the HUD block's middle: message boxes such as the first save's "Progress is saving"
void hud_wide_frame_end(uint32_t limit);

}  // namespace rac3::mrpw

#endif
