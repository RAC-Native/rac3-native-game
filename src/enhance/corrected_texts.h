// Corrected Texts (rac1-native-game's row, docs/settings.md "Corrected Texts"): the North American disc's texts as the European
// disc corrects them. Main menu > Options > Advanced > Corrected Texts, Off (the default) / On: a global setting, kept in the
// preferences only (`corrected_texts 0|1`, advanced_options.txt), shown only when the PAL disc is a data disc (assets/iso/
// data-discs.txt). Not a port: the game reads its texts as before; only the records of the strings the PAL disc corrects point
// elsewhere, at the PAL disc's string. Host code, no hook point of its own (no regeneration).
//
// Which strings: an allow-list (corrected_texts_list.cpp, generated from the phase 1 review, scratch/ct/PLAN.md), numbers only:
// {language, id, the FNV-1a 32 hash of the North American string, group}. Only real corrections are taken (typos, grammar, wrong
// words or names, untranslated placeholders, glyphs); the PAL release's own wording (the START button, its network messages,
// its memory card terms, its titles, strings blanked) is not, nor anything new. The hash tells an id's North American versions
// apart (the front end's bank has older texts than the levels' for some ids): a record is pointed elsewhere only when its string
// is the version the review took. The corrected strings are read at run time from the PAL disc's front end bank (global header
// 1's file, its five WAD banks: every id of every level's bank, the same strings), never from the repository.
//
// Where: the strings are written to the EE block CTX (0xf2000..0xfc000, the PS2 kernel's first megabyte, which the game never
// uses; the pages' strings are at 0xf0000..0xf0f10). The game relocates its text tables in generated code (the front end:
// boot_main 0x381280, text_bank_load 0x3b6560; a level: its setup 0x4252f0; the global bank a pause screen swaps in: 0x49f628),
// so the tables are patched once relocated, when the host next sees them: at each text lookup (the hook point 0x4181a0, the boot
// module's 0x3823f0: chained before gui_pages.cpp's) and after each game frame (the help messages 0x4182c8 and the global screen
// 0x49f068 read the records without the lookup). A table is checked before anything is written (its count, its range, every
// record's string inside it: a level's load leaves the old pointer on memory being overwritten), and a sentinel record tells a
// table relocated again. With the row off nothing is read, written or pointed elsewhere: the game's memory is the same.
//
// Only with the North American disc as the game's disc. Testing: RAC3_CORRECTED_TEXTS=1 / 0 over the row; RAC3_CT_LOG=1 each
// corrected id the lookup answers, with the frame (to find screens to shoot); RAC3_CT_SHOW=<shown>=<source>,.. the record of text id
// <shown> pointed at the string of <source> (a string on a screen easy to reach). Headless runs keep the row at its default (off).
#ifndef RAC3_ENHANCE_CORRECTED_TEXTS_H
#define RAC3_ENHANCE_CORRECTED_TEXTS_H

#include <cstdint>

namespace rac3::enhance {

// A row of the allow-list (corrected_texts_list.cpp)
struct CorrectedTextEntry {
    uint8_t lang;    // the game's language code: 0 English, 2 French, 3 German, 4 Spanish, 5 Italian
    uint16_t id;     // the text id
    uint32_t hash;   // FNV-1a 32 of the North American string's bytes (to its NUL)
    uint8_t group;   // 0 / 1 taken; 2 the Italian title, 3 multiplayer and online texts, 4 a layout too long: not taken (see the list)
};
extern const CorrectedTextEntry kCorrectedTexts[];
extern const int kCorrectedTextCount;

// orig: (none) — enhancement: a data disc gives the corrected texts (the PAL disc) and the game's disc is the North American one
bool corrected_texts_available();
// orig: (none) — enhancement: the corrections are used now (RAC3_CORRECTED_TEXTS over the row; false when not available)
bool corrected_texts_on();
// orig: (none) — enhancement: the text lookup's hook (0x4181a0 +main) chained over the one before it (gui_pages.cpp's)
void corrected_texts_install();
// orig: (none) — enhancement: after each game frame, on the game's thread: the table in use checked (patched when new)
void corrected_texts_game_frame();
// orig: (none) — enhancement: the row changed (the main menu's Advanced page): the table in use patched, or every patched
// record and the block put back as they were
void corrected_texts_row_changed();

}  // namespace rac3::enhance

#endif  // RAC3_ENHANCE_CORRECTED_TEXTS_H
