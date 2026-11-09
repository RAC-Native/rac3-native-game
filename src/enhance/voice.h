// The voice language apart from the text language (M19; rac1-native-game's Voice row, `voice_language` in advanced_options.txt;
// docs/settings.md "Voice", docs/reversing/languages.md §4). Host code, not a port.
//
// RAC3 has one language, the byte 0x143a07 (0 English, 2 French, 3 German, 4 Spanish, 5 Italian), read by its texts and its voices
// alike. The host keeps a voice language beside it: the byte stays the text language, and the places that pick a voice by the
// language pick by the voice language instead. Those places:
//   - asset_lookup_by_id (level 1's 0x45b5a0, every level's copy, the boot module's 0x3a1630; a hook point, tools/codegen/gen/hooks.txt):
//     the scenes' soundtracks (ids < 1000, the SCENE header's slot `lang`; global scenes 4000..4999), the level's voice lines (AUDIO
//     header, 2000..2999 and 6000..6999, `lang'`), the global voice lines (global header 5, 1000..1999 and >= 7000, `lang'`). The
//     hook runs the lookup with the byte set to the voice language for those ids, then puts the byte back; a line the voice
//     language does not have (an empty entry: the global lines are 259 in English, 233..234 in the others) is the text language's,
//     as rac1's. The subtitles (the scene record's slot 1, the tables' columns) are read elsewhere, by the text language.
//   - the movies' sound track (the player's third argument, the language: libmovie.cpp's movie_open_hyp, movie_set_track).
// The NTSC disc carries all five languages' voices (languages.md §6), so any voice goes with any text. Same as Text, the default,
// is the original: the hook and the movie player pass everything through, nothing of the game read or changed.
#ifndef RAC3_ENHANCE_VOICE_H
#define RAC3_ENHANCE_VOICE_H

#include <cstdint>
#include <string>

namespace rac3::enhance {

// The choices, in the row's order: -1 the same as the text, else a game language code (0 en, 2 fr, 3 de, 4 es, 5 it)
constexpr int kVoiceChoices[] = {-1, 0, 2, 3, 4, 5};
// rac1's names in the preferences ("same", "en", "fr", "de", "es", "it") and back (-2: not a name)
const char* voice_choice_name(int choice);
int voice_choice_from_name(const std::string& name);
// The row's value text ("Same as Text", "English" ...)
const char* voice_choice_text(int choice);
// The hook installed (asset_lookup_by_id) and the movie player's track choice set; at the start, with the hand ports
void voice_install();

}  // namespace rac3::enhance

#endif
