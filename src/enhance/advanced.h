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
//  - Voice (`voice_language`, rac1's key and names: same, en, fr, de, es, it; M19): the spoken language apart from the text's.
//    Same as Text (the default) is the original. src/enhance/voice.h.
//  - Corrected Texts (`corrected_texts`, rac1's key: 0 Off, 1 On): the North American texts as the PAL disc corrects them; the
//    main menu's page only, shown only when the PAL disc is a data disc. src/enhance/corrected_texts.h.
//  - (no row on the page) `earlier_saves`: 1, the default, Ratchet & Clank 1's and 2's saves are found and the game rewards them as with
//    one memory card on a PS2; 0, they are not looked for. Read at the start. src/host/earlier_saves.h.
//  - Fades (`fades`, rac1's key: 1 Original, 0 Fast; M19): Original (RAC3's default) shows the screen fade's frames as on the PS2,
//    Fast runs them inside one host frame (rac1's default; a removed compromise). src/enhance/fades.h.
//  - Tap Triangle (`quick_tap`, rac1's key: 0 Off, 1 two items, 2 three): a short press of Triangle takes the item used before.
//    src/enhance/controls.h.
//  - First Agents (`first_agents`, ours: 0 Off, 1 On): the Agents of Doom with the robot level 7 still has from before the released
//    one, from the next level loaded. Off (the default) is the original. src/enhance/first_agents.h.
//  - (M20) The Sound page (rac1's Options > Sound rows the host keeps, in advanced_options.txt as rac1's): Mix (`audio_mix`: 0
//    Original, the SPU2's 16-bit mix, the default; 1 High Precision, the voices summed in float, a limiter at the end) and Speakers
//    (`audio_channels`: 2 Stereo, the default; 6 5.1; 8 7.1: the voices placed on the speakers). Only the sound heard changes,
//    never the game's state (docs/audio.md "The high-precision mix", "Surround: 5.1 and 7.1"). The main menu's page has the game's
//    own Sound row first (0x146, Mono / Stereo: its word 0x143958, its handler 0x3b6548), whose place in the Options list it takes.
//    Testing: RAC3_AUDIO_MIX=hp|original, RAC3_AUDIO_CHANNELS=2|6|8 (rac1's), over the file.
//  - Control Style and its settings: rac-engine's `rac::control::Settings`, per player in control_styles.txt beside this file
//    (`rac::control::Profiles`; RAC3 has one player here). Their rows are on our Controls page (src/host/host_pad.cpp), and the
//    style is the game's own Camera Mode row's too (src/enhance/control_style.h). With no such file yet, the keys the first builds
//    wrote here are read (`control_style` 0 / 1, `aim_view` 0 / 1, `aim_distance`, `aim_side`, `trigger_fire`, `aim_fixed_cameras`,
//    `adaptive_triggers`); RAC3_ADVANCED takes them too, and `aim_height`.
//  - Fades and the control style go with each saved game too, as rac1's (docs/settings.md "Settings kept with each save"; rac-engine's
//    `rac::kept`): the files above hold the player's general settings, whatever save is loaded.
//  - The main menu's version of the page adds the game's own Subtitles row (0x148, its byte 0x143956, its handler 0x3b6530), whose
//    place in the main menu's Options list the page takes (src/game/front/fe_pages.h).
#ifndef RAC3_ENHANCE_ADVANCED_H
#define RAC3_ENHANCE_ADVANCED_H

#include <game/ovl/gui_pages.h>

#include <rac/control/style.h>

#include <cstdint>
#include <string>

namespace rac3::enhance {

// The control style's settings before the player's own: Third Person, the original; Modern's as its first builds had them
inline rac::control::Settings control_defaults() {
    rac::control::Settings s;
    s.aim_distance = 3.5f;
    s.aim_side = 0.9f;
    s.adaptive_triggers = true;
    return s;
}

struct Advanced {
    bool focus_pause = false;
    bool skip_intro = false;
    bool fast_fades = false;  // (`fades 0`)
    int quick_tap = 0;        // Tap Triangle (`quick_tap`, rac1's key): 0 Off, 1 the last two items, 2 the last three
    int voice = -1;           // (-1 the same as the text, else the game's language code: src/enhance/voice.h)
    bool audio_hp = false;    // (M20) the Sound page's Mix: High Precision (`audio_mix 1`)
    int audio_channels = 2;   // (M20) the Sound page's Speakers: 2 Stereo, 6 (5.1), 8 (7.1) (`audio_channels`)
    bool earlier_saves = true;     // (`earlier_saves 0`: no page row) the earlier games' saves shown on the card: src/host/earlier_saves.h
    bool corrected_texts = false;  // Corrected Texts (`corrected_texts`, rac1's key; src/enhance/corrected_texts.h)
    bool first_agents = false;     // First Agents (`first_agents`; src/enhance/first_agents.h)
    rac::control::Settings control = control_defaults();  // (control_styles.txt) the control style: src/enhance/control_style.h
    bool operator==(const Advanced&) const = default;
};

const Advanced& advanced();
// The preferences read (once, at the start; nothing read or written while the enhancements are off - a headless run, which keeps
// every setting at its default), then RAC3_ADVANCED (testing: "key value,key value": the file's keys) applied
void advanced_load(bool enhancements);
void advanced_set(const Advanced& a);
// The same file's Bug Fixes lines (src/enhance/bug_fixes.h) changed: written with the rest
void advanced_changed();
// The settings kept with each save: the player's card watched for the game's own saves (after advanced_load and the card put in,
// before the game runs; nothing in a headless run, whose settings are its command's)
void advanced_keep_with_saves();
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
// After each host frame's game frames, on the game's thread: the settings of a save just loaded put in force; the front end's presses
// noted (Intro Movies)
void advanced_game_frame();

// Fades: Fast (read by the screen fade's hook, src/enhance/fades.cpp)
bool advanced_fast_fades();
// Tap Triangle: the items a tap goes round, 2 or 3; 0 Off (src/enhance/controls.cpp)
int advanced_quick_tap();
// Voice: -1 the same as the text, else the game's language code (read by src/enhance/voice.cpp)
int advanced_voice();
// Corrected Texts: the row (read by src/enhance/corrected_texts.cpp, which applies RAC3_CORRECTED_TEXTS and the data disc)
bool advanced_corrected_texts();
// First Agents: the row (read by src/enhance/first_agents.cpp as a level loads)
bool advanced_first_agents();

// The control style (read by src/enhance/control_style.cpp, on the host's thread and the game's)
bool advanced_modern();
bool advanced_aim_centred();
float advanced_aim_distance();
float advanced_aim_side();
float advanced_aim_height();
bool advanced_trigger_fire();
bool advanced_aim_fixed_cameras();
bool advanced_adaptive_triggers();

// The pages: the pause menu's (the global rows) and the main menu's (the game's Subtitles row first)
const GuiPage& advanced_page();
const GuiPage& advanced_main_page();
// (M20) The Sound pages: the pause menu's (Mix, Speakers) and the main menu's (the game's Sound row first)
const GuiPage& sound_page();
const GuiPage& sound_main_page();

}  // namespace rac3::enhance

#endif
