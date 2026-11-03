// Level 1's Options page (the pause menu's: docs/settings.md "The in-game pages"), its start ported by hand at its hook point
// (tools/codegen/gen/hooks.txt): the page's rows are a table of 8 entries of 0xc bytes at 0x2eb078 (the row's text id, its action,
// its number), their count 0x1d8d90. M7: the game's own 16:9 (WIDESCREEN) and PROGRESSIVE SCAN rows are not offered when the
// host's enhancements are on (rac2-native-game's 176415d): the Graphics settings' Aspect Ratio makes the picture's shape, and the
// widened view undoes the game's 16:9 crop (src/render/view_widen.h). Their bytes (0x1439fd, 0x1d5520) stay as the game has them.
//
// The port's declaration carries no `orig:` line (see render_frame_port.h): the address is on its definition.
#ifndef RAC3_GAME_OVL_OPTIONS_PAGE_H
#define RAC3_GAME_OVL_OPTIONS_PAGE_H

#include <game/lib/orig_regs.h>

#include <cstdint>

namespace rac3 {

// the Options page's start (0x48ce58, called by the GUI callback 0x48c378): the row count, the page's list and label widgets, the
// rows' values (0x48d1a8). With the rows trimmed (options_rows_trim) the table's Text and Voice rows are moved up over 16:9 and
// Progressive Scan and the count is 6; otherwise the original's work (count 8).
void options_page_start(OrigRegs& r);
inline constexpr uint32_t kLive_48ce58 = 0x0308f00eu;  // (its live-in registers: at, v0, v1, t4..t7, s3, t8, t9)

// Whether the game's own 16:9 and Progressive Scan rows are left out (the host, from its enhancements: never in headless runs).
void options_rows_trim(bool on);
bool options_rows_trimmed();

}  // namespace rac3

#endif
