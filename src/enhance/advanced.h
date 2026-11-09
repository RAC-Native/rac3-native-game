// The Advanced page's global rows (M17; docs/settings.md "Advanced", docs/port-inventory.md): the machine's settings that are not
// the picture's, kept as the player's preferences in ~/.config/rac3-native/advanced_options.txt (rac1-native-game's file: a key and
// its value per line; rac1's keys where a row is rac1's). None of them is a port: host code, outside src/game/ (no regeneration).
// Every default is the original's behaviour; with the defaults nothing of the game's state or its pictures changes.
//
//  - Pause on Focus Loss (`focus_pause`, ours: rac1 has none): Off, On. On, the game holds still while its window does not have the
//    focus (another window chosen, minimised): no game frame runs, nothing is drawn or presented (the last picture stays), the
//    sound held (the mirror does not play alone); the game goes on where it stopped when the window has the focus again. Never in
//    a headless run (testing: RAC3_TEST_UNFOCUSED).
//  - Intro Movies (`skip_intro`, ours): Original, Skip. Skip ends the movies the front end plays on its own (no button pressed since
//    the start or its movie before: the logos and the intro at the start, the same and the demo while it waits at the main menu) at
//    their first picture, through the movie player's own skip (as its START); NEW GAME's movie, the multiplayer tutorial and the
//    levels' movies are played.
//  - The main menu's version of the page adds the game's own Subtitles row (0x148, its byte 0x143956, its handler 0x3b6530), whose
//    place in the main menu's Options list the page takes (src/game/front/fe_pages.h).
#ifndef RAC3_ENHANCE_ADVANCED_H
#define RAC3_ENHANCE_ADVANCED_H

#include <game/ovl/gui_pages.h>

#include <cstdint>
#include <string>

namespace rac3::enhance {

struct Advanced {
    bool focus_pause = false;
    bool skip_intro = false;
    bool operator==(const Advanced&) const = default;
};

const Advanced& advanced();
// The preferences read (once, at the start; nothing read or written while the enhancements are off - a headless run, which keeps
// every setting at its default), then RAC3_ADVANCED (testing: "key value,key value": the file's keys) applied
void advanced_load(bool enhancements);
void advanced_set(const Advanced& a);
// Once a host frame: the preferences written when changed
void advanced_frame();
bool advanced_apply(Advanced& a, const std::string& item);
std::string advanced_prefs_path();

// Pause on Focus Loss: true while the game is to hold still (`focused`: the window has the focus): the host's loop turns without a
// game frame, a picture or a present. Testing: RAC3_TEST_UNFOCUSED=<frame>,<turns>: at that frame, that many turns of the loop
// seen without the focus, headless too
bool advanced_focus_paused(bool focused, uint64_t frame);
// Intro Movies: Skip (read by the movie player, src/game/lib/libmovie.cpp)
bool advanced_skip_intro();
// The movie player's question (src/game/lib/libmovie.h movie_set_skip): this movie ended at its first picture
bool advanced_intro_movie(uint32_t lsn, uint32_t mode, bool front);
// After each host frame's game frames, on the game's thread: the front end's presses noted (Intro Movies)
void advanced_game_frame();

// The pages: the pause menu's (the global rows) and the main menu's (the game's Subtitles row first)
const GuiPage& advanced_page();
const GuiPage& advanced_main_page();

}  // namespace rac3::enhance

#endif
