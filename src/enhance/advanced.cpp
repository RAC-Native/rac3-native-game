// The Advanced page's global rows (advanced.h): the preferences file (rac1-native-game's advanced_options.txt, a key and its value
// per line) and the pages' rows. Host code.
#include <enhance/advanced.h>

#include <enhance/voice.h>

#include <game/dispatch.h>
#include <game/lib/ee_regs.h>
#include <platform/platform.h>
#include <runtime/kernel/ee_memory.h>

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
std::atomic<int> g_voice{-1};
std::atomic<bool> g_pressed_since_movie{false};  // (Intro Movies: a button pressed in the front end since its last movie)

// orig: (none) one key's value applied; false: not a key of ours
bool apply_key(Advanced& a, const char* key, const char* val) {
    if (std::strcmp(key, "voice_language") == 0) {
        const int c = voice_choice_from_name(val);
        if (c == -2) return false;
        a.voice = c;
        return true;
    }
    int v = 0;
    if (std::sscanf(val, "%d", &v) != 1) return false;
    if (std::strcmp(key, "focus_pause") == 0) a.focus_pause = v != 0;
    else if (std::strcmp(key, "skip_intro") == 0) a.skip_intro = v != 0;
    else if (std::strcmp(key, "fades") == 0) a.fast_fades = v == 0;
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
    std::FILE* f = platform::open_file(path, "w");
    if (f == nullptr) {
        std::fprintf(stderr, "[advanced] could not write %s\n", path.string().c_str());
        return;
    }
    std::fprintf(f, "focus_pause %d\nskip_intro %d\nfades %d\nvoice_language %s\n", a.focus_pause ? 1 : 0, a.skip_intro ? 1 : 0,
                 a.fast_fades ? 0 : 1, voice_choice_name(a.voice));
    std::fclose(f);
}

// ---- the pages ----
enum Row : int { kSubtitles, kVoice, kFocusPause, kSkipIntro, kFades, kRows };
constexpr const char* kNames[kRows] = {"Subtitles", "Voice", "Pause on Focus Loss", "Intro Movies", "Fades"};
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
        dispatch_tr(kSubtitlesToggle, 0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
        std::memcpy(eer::g_xr, keep, sizeof keep);
        return;
    }
    case kFocusPause: a.focus_pause = dir == 0 ? !a.focus_pause : dir > 0; break;
    case kSkipIntro: a.skip_intro = dir == 0 ? !a.skip_intro : dir > 0; break;
    case kFades: a.fast_fades = dir == 0 ? !a.fast_fades : dir > 0; break;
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

const GuiPage kPage{"ADVANCED", kRows - 1, &pause_row, &pause_step, 1};
const GuiPage kMainPage{"ADVANCED", kRows, &row_value, &row_step, 1};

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
    // testing: RAC3_ADVANCED="skip_intro 1,focus_pause 1,fades 0,voice_language de" (any of the file's keys), never written to the preferences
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
    g_voice.store(g_a.voice, std::memory_order_release);
}

void advanced_set(const Advanced& a) {
    std::lock_guard<std::mutex> lk(g_m);
    if (a == g_a) return;
    g_a = a;
    g_dirty = true;
    g_skip_intro.store(g_a.skip_intro, std::memory_order_release);
    g_fast_fades.store(g_a.fast_fades, std::memory_order_release);
    g_voice.store(g_a.voice, std::memory_order_release);
}

void advanced_frame() {
    std::lock_guard<std::mutex> lk(g_m);
    if (!g_dirty) return;
    g_dirty = false;
    if (g_enabled) prefs_write(g_a);
}

bool advanced_focus_paused(bool focused, uint64_t frame) {
    if (test_unfocused(frame)) focused = false;  // (testing: the turns a run sees as unfocused)
    const bool paused = g_a.focus_pause && !focused;
    static bool was = false;
    static uint64_t turns = 0;
    if (paused) ++turns;
    if (paused != was) {
        if (paused) std::printf("[advanced] frame %llu: the window lost the focus, the game held (Pause on Focus Loss)\n", static_cast<unsigned long long>(frame));
        else std::printf("[advanced] frame %llu: the focus back after %llu turns, the game goes on\n", static_cast<unsigned long long>(frame), static_cast<unsigned long long>(turns));
        if (!paused) turns = 0;
        was = paused;
    }
    return paused;
}

bool advanced_fast_fades() { return g_fast_fades.load(std::memory_order_acquire); }

int advanced_voice() { return g_voice.load(std::memory_order_acquire); }

bool advanced_skip_intro() { return g_skip_intro.load(std::memory_order_acquire); }

// orig: (none) the front end's movies it plays on its own: no button pressed since the start or since its movie before (the logos
// and the intro at the start, the same and the demo when it waits at the main menu), not those a choice starts (NEW GAME's, the
// multiplayer tutorial: a press came first)
bool advanced_intro_movie(uint32_t /*lsn*/, uint32_t /*mode*/, bool front) {
    if (!front) return false;
    const bool own = !g_pressed_since_movie.exchange(false);
    return own && advanced_skip_intro();
}

void advanced_game_frame() {
    if (dispatch_overlay() != 0) return;  // (the front end)
    const uint32_t pad = ee_read<uint32_t>(0x001d52fcu);  // (the menu's pad record: +0x1a4 the buttons pressed this frame)
    if (pad != 0 && pad < 0x2000000u && ee_read<uint32_t>(pad + 0x1a4) != 0) g_pressed_since_movie.store(true);
}

const GuiPage& advanced_page() { return kPage; }
const GuiPage& advanced_main_page() { return kMainPage; }

}  // namespace rac3::enhance
