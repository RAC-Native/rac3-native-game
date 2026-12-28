// The Advanced page's global rows (advanced.h): the preferences file (rac1-native-game's advanced_options.txt, a key and its value
// per line) and the pages' rows. Host code.
#include <enhance/advanced.h>

#include <enhance/bug_fixes.h>
#include <enhance/corrected_texts.h>
#include <enhance/voice.h>

#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <platform/platform.h>
#include <runtime/kernel/ee_memory.h>
#include <rac/kept/kept.h>
#include <rac/ps2/memcard.h>
#include <rac/ui/focus.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>

namespace rac3::enhance {

namespace {
Advanced g_a;
std::mutex g_m;
bool g_enabled = false;  // (the preferences read and written: not in a headless run)
bool g_dirty = false;
std::atomic<bool> g_skip_intro{false};
std::atomic<bool> g_fast_fades{false};
std::atomic<int> g_quick_tap{0};
std::atomic<int> g_voice{-1};
std::atomic<bool> g_corrected_texts{false};
std::atomic<bool> g_first_agents{false};
std::atomic<bool> g_modern{false}, g_aim_centred{false};
std::atomic<float> g_aim_distance{3.5f}, g_aim_side{0.9f}, g_aim_height{0.0f};
std::atomic<bool> g_trigger_fire{true}, g_aim_fixed{false}, g_adaptive{true};
rac::control::Profiles g_styles;  // (control_styles.txt, every player's: only player 1 plays here, the others' lines are kept)

// ---- the settings kept with each save (docs/settings.md) ----
rac::kept::Kept g_kept("R3PC");
bool g_keeping = false;  // (the card watched)
// the ids in the files: rac1-native's where it has the setting (its docs/saves.md), rac-engine docs/kept-settings.md; never reused
constexpr uint16_t kKeptFades = 4, kKeptControl = 0x41;

// orig: (none) the settings a save keeps; the control style without the pad's own switches, which are the machine's
rac::kept::Values kept_values(const Advanced& a) {
    rac::control::Settings c = a.control;
    c.vibration = rac::control::Settings{}.vibration;
    c.adaptive_triggers = rac::control::Settings{}.adaptive_triggers;
    return {{kKeptFades, rac::kept::number(a.fast_fades ? 0 : 1)}, {kKeptControl, rac::kept::text(rac::control::to_text(c))}};
}
// orig: (none) those of `v` put in `a`; what it does not say left
void kept_apply(const rac::kept::Values& v, Advanced& a) {
    a.fast_fades = rac::kept::number_of(v, kKeptFades, 2, a.fast_fades ? 0 : 1) == 0;
    const std::string text = rac::kept::text_of(v, kKeptControl);
    if (text.empty()) return;
    rac::control::Settings c = rac::control::clamped(rac::control::from_text(text, a.control));
    c.vibration = a.control.vibration;
    c.adaptive_triggers = a.control.adaptive_triggers;
    a.control = c;
}

// the values the threads read, from g_a
void style_publish() {
    const rac::control::Settings& c = g_a.control;
    g_modern.store(c.style == rac::control::Style::kModern, std::memory_order_release);
    g_aim_centred.store(c.view == rac::control::AimView::kCentred, std::memory_order_release);
    g_aim_distance.store(c.aim_distance, std::memory_order_release);
    g_aim_side.store(c.aim_side, std::memory_order_release);
    g_aim_height.store(c.aim_height, std::memory_order_release);
    g_trigger_fire.store(c.trigger_fire, std::memory_order_release);
    g_aim_fixed.store(c.fixed_camera_aim, std::memory_order_release);
    g_adaptive.store(c.adaptive_triggers, std::memory_order_release);
}
std::filesystem::path styles_path() { return std::filesystem::path(advanced_prefs_path()).parent_path() / "control_styles.txt"; }
std::atomic<bool> g_pressed_since_movie{false};  // (Intro Movies: a button pressed in the front end since its last movie)

// orig: (none) one key's value applied; false: not a key of ours
bool apply_key(Advanced& a, const char* key, const char* val) {
    if (bug_fixes().read(key, val)) return true;
    if (std::strcmp(key, "voice_language") == 0) {
        const int c = voice_choice_from_name(val);
        if (c == -2) return false;
        a.voice = c;
        return true;
    }
    if (std::strcmp(key, "aim_distance") == 0 || std::strcmp(key, "aim_side") == 0 || std::strcmp(key, "aim_height") == 0) {
        float f = 0.0f;
        if (std::sscanf(val, "%f", &f) != 1 || !(f > -100.0f && f < 100.0f)) return false;
        (key[4] == 'd' ? a.control.aim_distance : key[4] == 's' ? a.control.aim_side : a.control.aim_height) = f;
        a.control = rac::control::clamped(a.control);
        return true;
    }
    int v = 0;
    if (std::sscanf(val, "%d", &v) != 1) return false;
    if (std::strcmp(key, "earlier_saves") == 0) a.earlier_saves = v != 0;
    else if (std::strcmp(key, "focus_pause") == 0) a.focus_pause = v != 0;
    else if (std::strcmp(key, "skip_intro") == 0) a.skip_intro = v != 0;
    else if (std::strcmp(key, "fades") == 0) a.fast_fades = v == 0;
    else if (std::strcmp(key, "quick_tap") == 0) a.quick_tap = std::clamp(v, 0, 2);  // (rac1's key)
    else if (std::strcmp(key, "audio_mix") == 0) a.audio_hp = v == 1;  // (M20, rac1's keys)
    else if (std::strcmp(key, "audio_channels") == 0) a.audio_channels = v == 6 || v == 8 ? v : 2;
    else if (std::strcmp(key, "corrected_texts") == 0) a.corrected_texts = v != 0;  // (rac1's key)
    else if (std::strcmp(key, "first_agents") == 0) a.first_agents = v != 0;
    else if (std::strcmp(key, "control_style") == 0) a.control.style = v == 1 ? rac::control::Style::kModern : rac::control::Style::kThirdPerson;
    else if (std::strcmp(key, "aim_view") == 0) a.control.view = v == 1 ? rac::control::AimView::kCentred : rac::control::AimView::kShoulder;
    else if (std::strcmp(key, "trigger_fire") == 0) a.control.trigger_fire = v != 0;
    else if (std::strcmp(key, "aim_fixed_cameras") == 0) a.control.fixed_camera_aim = v != 0;
    else if (std::strcmp(key, "adaptive_triggers") == 0) a.control.adaptive_triggers = v != 0;
    else return false;
    return true;
}

// orig: (none) the preferences read; false when there are none
bool prefs_read(const std::filesystem::path& path, Advanced& a) {
    std::FILE* f = platform::open_file(path, "r");
    if (f == nullptr) return false;
    char line[512];
    while (std::fgets(line, sizeof line, f) != nullptr) {
        char key[64] = {}, val[64] = {};
        if (std::sscanf(line, "%63s %63s", key, val) < 2) continue;
        apply_key(a, key, val);  // (a key of a later version, or of rac1's that RAC3 has not yet: ignored)
    }
    std::fclose(f);
    return true;
}

// orig: (none) the preferences written
void prefs_write(const Advanced& a) {
    const std::filesystem::path path = advanced_prefs_path();
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    char text[512];
    std::snprintf(text, sizeof text, "focus_pause %d\nskip_intro %d\nfades %d\nvoice_language %s\naudio_mix %d\naudio_channels %d\ncorrected_texts %d\nearlier_saves %d\nquick_tap %d\nfirst_agents %d\n",
                  a.focus_pause ? 1 : 0, a.skip_intro ? 1 : 0, a.fast_fades ? 0 : 1, voice_choice_name(a.voice), a.audio_hp ? 1 : 0,
                  a.audio_channels, a.corrected_texts ? 1 : 0, a.earlier_saves ? 1 : 0, a.quick_tap, a.first_agents ? 1 : 0);
    if (!platform::write_file_replace(path, std::string(text) + bug_fixes().text())) std::fprintf(stderr, "[advanced] could not write %s\n", path.string().c_str());
    g_styles.set(1, a.control);
    const std::string styles = g_styles.save(), at = styles_path().string();
    if (!platform::write_file_replace(styles_path(), styles)) std::fprintf(stderr, "[advanced] could not write %s\n", at.c_str());
}

// orig: (none) the control style's file read over the old keys; false when there is none
bool styles_read(Advanced& a) {
    std::FILE* f = platform::open_file(styles_path(), "r");
    if (f == nullptr) return false;
    std::string text;
    char b[512];
    for (size_t n; (n = std::fread(b, 1, sizeof b, f)) != 0;) text.append(b, n);
    std::fclose(f);
    g_styles.set(1, a.control);  // (what a line does not say)
    g_styles.load(text);
    a.control = rac::control::clamped(g_styles.get(1));
    return true;
}

// ---- the pages ----
// (Corrected Texts: the main menu's page only, and only when a data disc gives them, src/enhance/corrected_texts.h)
enum Row : int { kSubtitles, kVoice, kFocusPause, kSkipIntro, kFades, kTapRow, kFirstAgents, kCorrectedRow, kRows };
constexpr const char* kNames[kRows] = {"Subtitles", "Voice", "Pause on Focus Loss", "Intro Movies", "Fades", "Tap Triangle", "First Agents", "Corrected Texts"};
constexpr int kVoices = static_cast<int>(sizeof kVoiceChoices / sizeof kVoiceChoices[0]);

// orig: (none) the Voice row's place of a choice
int voice_index(int c) {
    for (int i = 0; i < kVoices; ++i)
        if (kVoiceChoices[i] == c) return i;
    return 0;
}
constexpr uint32_t kSubtitlesByte = 0x00143956;  // (the game's Subtitles option, the main menu's row 0x148)
constexpr uint32_t kSubtitlesToggle = 0x003b6530;  // (the main menu's handler of that row: the byte toggled)

void row_value(int r, std::string& name, std::string& value) {
    if (r < 0 || r >= kRows) return;
    name = kNames[r];
    const Advanced& a = advanced();
    switch (r) {
    case kSubtitles: value = ee_read<uint8_t>(kSubtitlesByte) != 0 ? "On" : "Off"; break;
    case kFocusPause: value = a.focus_pause ? "On" : "Off"; break;
    case kSkipIntro: value = a.skip_intro ? "Skip" : "Original"; break;
    case kVoice: value = voice_choice_text(a.voice); break;
    case kFades: value = a.fast_fades ? "Fast" : "Original"; break;
    case kTapRow: value = a.quick_tap == 0 ? "Off" : a.quick_tap == 1 ? "2" : "3"; break;
    case kFirstAgents: value = a.first_agents ? "On" : "Off"; break;
    case kCorrectedRow: value = a.corrected_texts ? "On" : "Off"; break;
    default: break;
    }
}
void row_step(int r, int dir) {
    Advanced a = advanced();
    switch (r) {
    case kSubtitles: {
        const bool on = ee_read<uint8_t>(kSubtitlesByte) != 0;
        if ((dir > 0 && on) || (dir < 0 && !on)) return;
        eer::Q128 keep[32];  // (the game's handler called by address, the exchange's registers kept)
        std::memcpy(keep, eer::g_xr, sizeof keep);
        dispatch_tr(front_addr(kSubtitlesToggle), 0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
        std::memcpy(eer::g_xr, keep, sizeof keep);
        return;
    }
    case kFocusPause: a.focus_pause = dir == 0 ? !a.focus_pause : dir > 0; break;
    case kSkipIntro: a.skip_intro = dir == 0 ? !a.skip_intro : dir > 0; break;
    case kFades: a.fast_fades = dir == 0 ? !a.fast_fades : dir > 0; break;
    case kTapRow: a.quick_tap = dir == 0 ? (a.quick_tap + 1) % 3 : std::clamp(a.quick_tap + dir, 0, 2); break;
    case kFirstAgents: a.first_agents = dir == 0 ? !a.first_agents : dir > 0; break;
    case kCorrectedRow: {
        const bool on = dir == 0 ? !a.corrected_texts : dir > 0;
        if (on == a.corrected_texts) return;
        a.corrected_texts = on;
        advanced_set(a);
        corrected_texts_row_changed();  // (the main menu's texts at once: patched, or put back)
        return;
    }
    case kVoice: {
        int i = voice_index(a.voice);
        if (dir == 0) i = (i + 1) % kVoices;
        else if (dir > 0 && i + 1 < kVoices) ++i;
        else if (dir < 0 && i > 0) --i;
        a.voice = kVoiceChoices[i];
        break;
    }
    default: return;
    }
    advanced_set(a);
}

// the pause menu's page: the global rows (its row i is the table's i + 1)
void pause_row(int i, std::string& name, std::string& value) { row_value(i + 1, name, value); }
void pause_step(int i, int dir) { row_step(i + 1, dir); }

const GuiPage kPage{"ADVANCED", kFirstAgents, &pause_row, &pause_step, 1};  // (Voice .. Tap Triangle, First Agents)

// ---- (M20) the Sound pages ----
enum SoundRow : int { kSoundMode, kMix, kSpeakers, kSoundRows };
constexpr uint32_t kSoundWord = 0x00143958;    // (the game's Sound option, the main menu's row 0x146: 0 Mono, else Stereo)
constexpr uint32_t kSoundToggle = 0x003b6548;  // (the main menu's handler of that row: the word toggled)
constexpr int kChannels[] = {2, 6, 8};

void sound_value(int r, std::string& name, std::string& value) {
    const Advanced& a = advanced();
    switch (r) {
    case kSoundMode:
        name = "Sound";
        value = ee_read<uint32_t>(kSoundWord) != 0 ? "Stereo" : "Mono";
        break;
    case kMix:
        name = "Mix";
        value = a.audio_hp ? "High Precision" : "Original";
        break;
    case kSpeakers:
        name = "Speakers";
        value = a.audio_channels == 8 ? "7.1" : a.audio_channels == 6 ? "5.1" : "Stereo";
        break;
    default: break;
    }
}
void sound_step(int r, int dir) {
    Advanced a = advanced();
    switch (r) {
    case kSoundMode: {
        const bool stereo = ee_read<uint32_t>(kSoundWord) != 0;
        if ((dir > 0 && stereo) || (dir < 0 && !stereo)) return;
        eer::Q128 keep[32];  // (the game's handler called by address, the exchange's registers kept)
        std::memcpy(keep, eer::g_xr, sizeof keep);
        // Only the title has 0x3b6548. In a level, use the same
        // word and audio call as the original 0x48d9e8 action.
        if (!dispatch_front()) ee_write<uint32_t>(kSoundWord, !stereo);
        dispatch_tr(dispatch_front() ? front_addr(kSoundToggle) : 0x0013bfe0, dispatch_front() ? 0 : stereo, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
        std::memcpy(eer::g_xr, keep, sizeof keep);
        return;
    }
    case kMix: a.audio_hp = dir == 0 ? !a.audio_hp : dir > 0; break;
    case kSpeakers: {
        int i = a.audio_channels == 8 ? 2 : a.audio_channels == 6 ? 1 : 0;
        if (dir == 0) i = (i + 1) % 3;
        else i = std::clamp(i + dir, 0, 2);
        a.audio_channels = kChannels[i];
        break;
    }
    default: return;
    }
    advanced_set(a);
}
// the pause menu's page: Mix, Speakers (its row i is the table's i + 1; the game's Sound row is on its Audio / Visual page)
void sound_pause_value(int i, std::string& name, std::string& value) { sound_value(i + 1, name, value); }
void sound_pause_step(int i, int dir) { sound_step(i + 1, dir); }

const GuiPage kSoundPage{"SOUND", kSoundRows - 1, &sound_pause_value, &sound_pause_step, 1};
const GuiPage kSoundMainPage{"SOUND", kSoundRows, &sound_value, &sound_step, 1};

// testing: RAC3_TEST_UNFOCUSED=<frame>,<turns>: at that frame, that many turns of the host's loop without the focus
bool test_unfocused(uint64_t frame) {
    static uint64_t at = 0, turns = 0;
    static const bool read = [] {
        if (const char* e = std::getenv("RAC3_TEST_UNFOCUSED")) {
            char* q = nullptr;
            at = std::strtoull(e, &q, 10);
            if (q != nullptr && *q == ',') turns = std::strtoull(q + 1, nullptr, 10);
        }
        return true;
    }();
    (void)read;
    if (frame != at || turns == 0) return false;
    --turns;
    return true;
}
}  // namespace

const Advanced& advanced() { return g_a; }

bool advanced_apply(Advanced& a, const std::string& item) {
    const size_t sp = item.find_first_of(" =");
    if (sp == std::string::npos) return false;
    return apply_key(a, item.substr(0, sp).c_str(), item.substr(sp + 1).c_str());
}

std::string advanced_prefs_path() {
    if (const char* f = std::getenv("RAC3_ADVANCED_FILE")) return f;
    if (const std::filesystem::path d = platform::config_dir(); !d.empty()) return (d / "advanced_options.txt").string();
    return "advanced_options.txt";
}

void advanced_load(bool enhancements) {
    std::lock_guard<std::mutex> lk(g_m);
    g_enabled = enhancements;
    if (enhancements && prefs_read(advanced_prefs_path(), g_a)) std::printf("[advanced] preferences: %s\n", advanced_prefs_path().c_str());
    if (enhancements && styles_read(g_a)) std::printf("[advanced] control styles: %s\n", styles_path().string().c_str());
    // testing: RAC3_ADVANCED="skip_intro 1,focus_pause 1,fades 0,voice_language de" (any of the file's keys), never written to the preferences
    // (M20, testing, rac1's) RAC3_AUDIO_MIX=hp|original, RAC3_AUDIO_CHANNELS=2|6|8
    if (const char* e = std::getenv("RAC3_AUDIO_MIX")) g_a.audio_hp = std::strcmp(e, "hp") == 0;
    if (const char* e = std::getenv("RAC3_AUDIO_CHANNELS")) g_a.audio_channels = std::atoi(e) == 6 || std::atoi(e) == 8 ? std::atoi(e) : 2;
    if (const char* e = std::getenv("RAC3_ADVANCED")) {
        std::string s = e;
        size_t p = 0;
        while (p <= s.size()) {
            const size_t q = std::min(s.find(',', p), s.size());
            const std::string item = s.substr(p, q - p);
            if (!item.empty() && !advanced_apply(g_a, item)) std::fprintf(stderr, "[advanced] RAC3_ADVANCED: '%s' not understood\n", item.c_str());
            p = q + 1;
        }
    }
    g_skip_intro.store(g_a.skip_intro, std::memory_order_release);
    g_fast_fades.store(g_a.fast_fades, std::memory_order_release);
    g_quick_tap.store(g_a.quick_tap, std::memory_order_release);
    g_voice.store(g_a.voice, std::memory_order_release);
    g_corrected_texts.store(g_a.corrected_texts, std::memory_order_release);
    g_first_agents.store(g_a.first_agents, std::memory_order_release);
    style_publish();
    std::printf("[modern] %s\n", rac::control::to_text(g_a.control).c_str());
}

void advanced_set(const Advanced& a) {
    std::lock_guard<std::mutex> lk(g_m);
    if (a == g_a) return;
    g_a = a;
    g_dirty = true;
    g_skip_intro.store(g_a.skip_intro, std::memory_order_release);
    g_fast_fades.store(g_a.fast_fades, std::memory_order_release);
    g_quick_tap.store(g_a.quick_tap, std::memory_order_release);
    g_voice.store(g_a.voice, std::memory_order_release);
    g_corrected_texts.store(g_a.corrected_texts, std::memory_order_release);
    g_first_agents.store(g_a.first_agents, std::memory_order_release);
    style_publish();
    if (g_keeping) g_kept.choose(kept_values(g_a));  // (the player's choice: general, and for the next save written)
}

void advanced_changed() {
    std::lock_guard<std::mutex> lk(g_m);
    g_dirty = true;
}

void advanced_frame() {
    std::lock_guard<std::mutex> lk(g_m);
    if (!g_dirty) return;
    g_dirty = false;
    if (!g_enabled) return;
    Advanced general = g_a;  // (not those of the save loaded)
    if (g_keeping) kept_apply(g_kept.general(), general);
    prefs_write(general);
}

bool advanced_focus_paused(bool focused, uint64_t frame) {
    if (test_unfocused(frame)) focused = false;  // (testing: the turns a run sees as unfocused)
    static rac::ui::FocusHold hold;  // (the engine's: held only once the window has had the focus)
    const bool paused = hold.step(g_a.focus_pause, focused);
    if (hold.changed()) {
        if (paused) std::printf("[advanced] frame %llu: the window lost the focus, the game held (Pause on Focus Loss)\n", static_cast<unsigned long long>(frame));
        else std::printf("[advanced] frame %llu: the focus back after %llu turns, the game goes on\n", static_cast<unsigned long long>(frame), static_cast<unsigned long long>(hold.turns()));
    }
    return paused;
}

bool advanced_fast_fades() { return g_fast_fades.load(std::memory_order_acquire); }

int advanced_quick_tap() {
    const int v = g_quick_tap.load(std::memory_order_acquire);
    return v == 0 ? 0 : v + 1;
}

int advanced_voice() { return g_voice.load(std::memory_order_acquire); }

bool advanced_corrected_texts() { return g_corrected_texts.load(std::memory_order_acquire); }
bool advanced_first_agents() { return g_first_agents.load(std::memory_order_acquire); }

bool advanced_modern() { return g_modern.load(std::memory_order_acquire); }

bool advanced_aim_centred() { return g_aim_centred.load(std::memory_order_acquire); }

float advanced_aim_distance() { return g_aim_distance.load(std::memory_order_acquire); }

float advanced_aim_side() { return g_aim_side.load(std::memory_order_acquire); }

float advanced_aim_height() { return g_aim_height.load(std::memory_order_acquire); }

bool advanced_trigger_fire() { return g_trigger_fire.load(std::memory_order_acquire); }

bool advanced_aim_fixed_cameras() { return g_aim_fixed.load(std::memory_order_acquire); }

bool advanced_adaptive_triggers() { return g_adaptive.load(std::memory_order_acquire); }

bool advanced_skip_intro() { return g_skip_intro.load(std::memory_order_acquire); }

// orig: (none) the front end's movies it plays on its own: no button pressed since the start or since its movie before (the logos
// and the intro at the start, the same and the demo when it waits at the main menu), not those a choice starts (NEW GAME's, the
// multiplayer tutorial: a press came first)
bool advanced_intro_movie(uint32_t /*lsn*/, uint32_t /*mode*/, bool front) {
    if (!front) return false;
    const bool own = !g_pressed_since_movie.exchange(false);
    return own && advanced_skip_intro();
}

void advanced_keep_with_saves() {
    std::lock_guard<std::mutex> lk(g_m);
    if (!g_enabled) return;
    g_keeping = true;
    g_kept.start(kept_values(g_a));
    mc_card_on_save([](SaveEvent what, const std::string& path, const std::filesystem::path& save) {
        if (std::filesystem::path(path).parent_path() != "BASCUS-97353RATCHET") return;  // (an earlier game's, read for its bonuses)
        std::error_code ec;
        const bool there = std::filesystem::exists(rac::kept::beside(save), ec);
        if (what == SaveEvent::kLoaded) g_kept.loaded(save);
        else if (what == SaveEvent::kDeleted) g_kept.deleted(save);
        else if (!g_kept.written(save)) {
            std::fprintf(stderr, "[advanced] %s: its settings could not be written\n", path.c_str());
            return;
        }
        std::printf("[advanced] %s: %s\n", path.c_str(),
                    what == SaveEvent::kWritten ? "written, its settings beside it" :
                    what == SaveEvent::kDeleted ? "deleted" : there ? "loaded, its settings too" : "loaded, without settings of its own");
    });
}

// orig: (none) the settings of a save just loaded put in force; back in the front end, the general ones (a new game starts there)
static void kept_frame() {
    std::lock_guard<std::mutex> lk(g_m);
    if (!g_keeping) return;
    static bool was_front = true;
    const bool front = dispatch_front();
    if (front && !was_front) g_kept.fresh();
    was_front = front;
    rac::kept::Values v;
    if (!g_kept.take(v)) return;
    kept_apply(v, g_a);
    g_kept.settle(kept_values(g_a));
    g_fast_fades.store(g_a.fast_fades, std::memory_order_release);
    style_publish();
    std::printf("[advanced] in force: fades %d, %s\n", g_a.fast_fades ? 0 : 1, rac::control::to_text(g_a.control).c_str());
}

void advanced_game_frame() {
    kept_frame();
    static bool ready = false;  // (a frame of the front end with nothing pressed was seen: Quit's own press is no choice made there)
    if (!dispatch_front()) {    // (a level: LOAD GAME's press, which no movie followed, is over when the title comes back)
        ready = false;
        g_pressed_since_movie.store(false);
        return;
    }
    const uint32_t pad = ee_read<uint32_t>(0x001d52fcu);  // (the menu's pad record: +0x1a4 the buttons pressed this frame)
    const bool pressed = pad != 0 && pad < 0x2000000u && ee_read<uint32_t>(pad + 0x1a4) != 0;
    if (!pressed) ready = true;
    else if (ready) g_pressed_since_movie.store(true);
}

const GuiPage& advanced_page() { return kPage; }
const GuiPage& advanced_main_page() {
    // (the Corrected Texts row only when a data disc gives the corrections)
    static const GuiPage page{"ADVANCED", corrected_texts_available() ? kRows : kCorrectedRow, &row_value, &row_step, 1};
    return page;
}
const GuiPage& sound_page() { return kSoundPage; }
const GuiPage& sound_main_page() { return kSoundMainPage; }

}  // namespace rac3::enhance
