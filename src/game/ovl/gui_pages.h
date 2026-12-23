// Grouped pause pages (M3): pause_list.h, enhance/pause_menu.h and docs/settings.md.
// In this layout Controls takes the camera entry and links to the original screen.
// The front end and the legacy headless layout retain the M7 descriptors below.
//
// The Options pages of ours (M7; docs/settings.md "The in-game pages"): entries added to level 1's pause menu Options list
// (Save, Load, Controls / Camera, Audio / Visual, then ours, then Quit Game), each opening the Audio / Visual page's screen with
// our rows instead of the game's. Everything on screen is the game's own GUI code drawing it: the Options page's start, update
// and input, the Audio / Visual page's start (its frame, picture, title and the rows' list widget), its cursor, its back and close.
// Ours are only the tables those functions read and the texts they show, at their hook points (tools/codegen/gen/hooks.txt):
//
//  - 0x4181a0, the text lookup by id: our texts' ids (0x7e00 ..) answered with strings of ours in a block of EE RAM the game never
//    uses (0xf0000 .., the PS2 kernel's first megabyte, as rac2-native-game's rc_menu); the Audio / Visual title (0xcbd) is our
//    page's title while one of ours is shown.
//  - 0x48e948 (the Options list made), 0x48e830 (the selected row's picture), 0x48e670 (the selected row's action): the list's
//    table at 0x2eb338 (5 entries of 0x10 bytes: text id, enabled, action, picture) has data after it, so for each of these calls
//    the table with our entries (each the Audio / Visual entry's action and picture, our text) is put in its place and the bytes
//    there put back after (the Load entry's enabled flag, which 0x48e948 writes, kept).
//  - 0x48d1a8 (the rows' texts and values), 0x48d0c8 (the row's action), 0x48d720 (the volume sliders): while our page is shown
//    our rows are written into the list's cells, Left / Right / Cross step the selected row, the sliders are hidden. The page's
//    start 0x48ce58 (options_page.cpp) gives the list our rows' count (8 shown at a time, the list scrolls).
//
// Nothing changes while none of our entries is chosen but the Options list's rows (and only while that page is open): EE memory
// the same as the game's own in a run that never opens the pause menu's Options (docs/settings.md, the proof). Level 1's
// addresses, the level in memory's by its map (src/game/level_map.h); on a level without one the hooks run the originals.
//
// The port's declaration carries no `orig:` line (see render_frame_port.h): the addresses are on the definitions.
#ifndef RAC3_GAME_OVL_GUI_PAGES_H
#define RAC3_GAME_OVL_GUI_PAGES_H

#include <cstdint>
#include <string>

namespace rac3 {

// A page of ours: its Options entry's name (also the page's title, the game's font: uppercase ASCII), its rows' names and values,
// their steps. Called on the game's thread.
struct GuiPage {
    const char* name;
    int rows;
    void (*row)(int i, std::string& name, std::string& value);
    void (*step)(int i, int dir);  // +1 right, -1 left (to the ends), 0 Cross (the next value, round)
    int picture;                   // the Audio / Visual page's picture shown above the rows (its rows' 1..8)
};

// The pages, in the order of their entries (before the game runs; at most 4). None: the game's menu as it is.
void gui_pages_set(const GuiPage* const* pages, int n);
// The hooks installed (at the start, with the hand ports).
void gui_pages_install();
// The pages set (the main menu's Options shows them too: src/game/front/fe_pages.h).
int gui_pages_count();
const GuiPage* gui_page(int k);
// Our page shown on the Audio / Visual screen now: its rows' count, else -1 (the game's own page; options_page.cpp).
int gui_page_rows();
bool gui_grouped_page();

// (M20) The pages' texts in the game's language: the host's translator (English in, UTF-8 out; src/enhance/page_text.h), given to
// every name, row and value the pages show; none: as they are.
void gui_pages_set_translator(std::string (*tr)(const std::string& english));
std::string gui_text(const std::string& english);
// A text into EE RAM at `at` for the game's font, at most n - 1 bytes and its 0: uppercase; printable ASCII; the font's pad glyphs
// 0x10..0x19 as they are; (M20) the accented letters as the font's pairs 0x80 xx (the game's own texts' code: 0x0b..0x1e
// À Á Â Ä Ç È É Ê Ì Í Î Ï Ñ Ó Ô Ö Ù Ú Û Ü, 0x1f ß; the UTF-8 letter, upper or lower case, given as the capital), anything else '?'.
uint32_t gui_put(uint32_t at, const std::string& s, uint32_t n);

}  // namespace rac3

#endif
