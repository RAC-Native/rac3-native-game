// Our pages' texts in the game's text language (M20; docs/settings.md "Our pages' languages"): the names of the pages and their
// rows and values, English in the code (the key), French, German, Spanish and Italian here. rac1-native-game translates its own
// pages (its graphics.cpp, controls.cpp, advanced.cpp, language.cpp: German, Spanish, Italian; French in English there); its
// texts where RAC3 has the same row, with the accents rac1's font lacked (RAC3's font has them: the game's own 0x80 pairs, src/game/
// ovl/gui_pages.h gui_put), ours for French and for the rows only RAC3 has. The game's own words where it has them (ON / OFF,
// STEREO, SUBTITLES, VOICE: its text bank's 0x175, 0x176, 0x237, 0x148, 0x18d in each language). Host code.
//
// The language is the game's byte 0x143a07 (0 English, 2 French, 3 German, 4 Spanish, 5 Italian), read at each lookup: the pages
// follow the Language row at once. A text not in the table (a number, a monitor's or a key's name) is shown as it is.
#ifndef RAC3_ENHANCE_PAGE_TEXT_H
#define RAC3_ENHANCE_PAGE_TEXT_H

#include <string>

namespace rac3::enhance {

// `english` in the game's text language now (UTF-8), or `english` itself
std::string page_text(const std::string& english);
// the same in language `lang` (the game's code); testing and the table's check
std::string page_text_in(const std::string& english, int lang);

}  // namespace rac3::enhance

#endif
