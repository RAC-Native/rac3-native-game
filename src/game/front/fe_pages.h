// The main menu's Options with our pages (M10; docs/settings.md "The main menu's Options"): the front end's own Options screen
// (the boot module's code, none of it in a level: 0x3b5640's screen, its frame 0x3b5978) lists the table 0x37f8b0, 5 entries of
// 0x10 bytes {text id, 1, the handler Cross calls, the help shown}: 16:9 (0x3b6400, the byte 0x1439fd), Progressive Scan
// (0x3b6430), 0x148 (0x3b6530, the byte 0x143956), 0x146 (0x3b6548, the word 0x143958), the language (0x3b64d8), in a list widget
// of two columns (0x3b9eb0(0): the name, the value). Our pages (gui_pages.h's, the pause menu's) take the places of 16:9 and
// Progressive Scan, which the port does not offer (the widened view and the window's own modes stand for them, as the pause
// menu's Audio / Visual page, docs/settings.md), and since M17 the Subtitles row's (the main menu's Advanced page has it); Cross on one shows its rows in the same list, Left / Right / Cross step them,
// Triangle goes back to the list.
//
// The hook points (tools/codegen/gen/hooks.txt, the boot module's, `main`): 0x3b5f78 (the list made), 0x3b6220 (its texts and
// values), 0x3b5ee0 (the selected row, its help), 0x3b5dc8 (the input). While the list is the game's, each runs the original with
// our two entries put in the table and the table's bytes put back after; while our page is shown, the list is made with our
// rows' count (0x3b5f78 ported, its count a parameter) and its cells written with our rows. Our entries' texts: the text lookup's
// hook (gui_pages.cpp: the boot module's copy 0x3823f0 of level 1's 0x4181a0). Nothing runs before the Options screen is opened:
// EE memory the same as the game's own in a run that does not open it (the proof: docs/settings.md).
//
// The port's declaration carries no `orig:` line (see render_frame_port.h): the addresses are on the definitions.
#ifndef RAC3_GAME_FRONT_FE_PAGES_H
#define RAC3_GAME_FRONT_FE_PAGES_H

#include <game/dispatch.h>
#include <game/ovl/gui_pages.h>

namespace rac3 {

// The pages shown (before the game runs; at most 3, in the places of 16:9, Progressive Scan and, M17, Subtitles: the main menu's
// Advanced page has the game's Subtitles row) and the language entry's handler (nullptr: the game's own; M17, the host's with the
// five languages, src/enhance/language.h). Their names' texts are gui_pages' (the same order as gui_pages_set's).
void fe_pages_set(const GuiPage* const* pages, int n, PortedFn language);
// The hooks installed (at the start, with gui_pages_install).
void fe_pages_install();

}  // namespace rac3

#endif
