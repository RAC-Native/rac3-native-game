// The text language (M17; docs/settings.md "Language", docs/reversing/languages.md): rac1-native-game's Language Text row and its
// console.txt, on RAC3's own menu row. Host code (no regeneration).
//
//  - The main menu's Options > Language row (the front end's 0x14f, its handler language_cycle_ntsc 0x3b64d8: English, French,
//    Spanish) steps through the five languages the NTSC disc carries, as the PAL build's handler 0x3b65b8 does (0 -> 2 -> 3 -> 4 ->
//    5 -> 0: English, French, German, Spanish, Italian), then loads the text bank as both builds' do (text_bank_load 0x3b6560).
//    Every path that reads the language handles 3 and 5 in the NTSC code (languages.md §6); only the console's mapping and the
//    menu leave them out. The levels' texts, the cutscenes' voices and the subtitles follow at the next level load, as in the game.
//  - The console's language (rac1's console.txt, ~/.config/rac3-native/console.txt: `language <0|2|3|4|5>`): the language last
//    chosen is the console's at the next start, as if the player had set their PS2 to it; the first time the system's language
//    when the disc has it, else English. It is set as the menu sets it (the byte and text_bank_load) at the end of the first frame the
//    front end's text bank is loaded in (not as the console's GetOsdConfigParam: the NTSC build's mapping leaves German and Italian
//    out, and the host's word has the version field 0, with which the game reads no language from it).
//  - Headless runs start in English and keep nothing, the menu row the game's own (three languages); RAC3_LANGUAGE (testing:
//    en, fr, de, es, it or the game's value) sets the language for one run, RAC3_TEXT_LANGUAGES=5 the five-language row.
#ifndef RAC3_ENHANCE_LANGUAGE_H
#define RAC3_ENHANCE_LANGUAGE_H

#include <cstdint>

namespace rac3::enhance {

// At the start, before the game runs: the language wanted (`keep`: console.txt read and written, not a headless run)
void language_start(bool keep);
// After each host frame's game frames, on the game's thread: the language set once the front end's bank is loaded (German,
// Italian), the language the game holds kept in console.txt when it changed
void language_frame();
// The main menu's Language row steps through the five languages (fe_pages.cpp)
bool language_all_texts();
// Its handler: the PAL build's 0x3b65b8 (a function of no arguments, called by address from the menu's input)
void language_cycle();
// Pause stages the game language until the front end can reload the bank.
int pause_language(int direction);

}  // namespace rac3::enhance

#endif
