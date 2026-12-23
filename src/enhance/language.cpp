// The text language (language.h): console.txt, the language set after the boot, the five-language menu row. Host code.
#include <enhance/language.h>

#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <platform/platform.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace rac3::enhance {

namespace {
constexpr uint32_t kLanguage = 0x00143a07;   // the game's language (languages.md §1): 0 en, 2 fr, 3 de, 4 es, 5 it
constexpr uint32_t kBank = 0x001d9a20;       // the front end's text bank, set by its load (boot_main's, text_bank_load's)
constexpr uint32_t kTextBankLoad = 0x003b6560;  // text_bank_load (the boot module's)

bool g_keep = false;     // console.txt read and written (not a headless run)
bool g_all = false;      // the menu row's five languages
int g_kept = -1;         // the language console.txt holds (or will)
int g_pending = -1;      // German / Italian: set once the front end's bank is loaded
bool g_env = false;      // RAC3_LANGUAGE given: nothing kept

bool valid(int v) { return v == 0 || (v >= 2 && v <= 5); }

int parse(const char* s) {
    if (s == nullptr) return -1;
    if (std::strcmp(s, "en") == 0) return 0;
    if (std::strcmp(s, "fr") == 0) return 2;
    if (std::strcmp(s, "de") == 0) return 3;
    if (std::strcmp(s, "es") == 0) return 4;
    if (std::strcmp(s, "it") == 0) return 5;
    char* e = nullptr;
    const long v = std::strtol(s, &e, 10);
    return e != s && *e == '\0' && valid(static_cast<int>(v)) ? static_cast<int>(v) : -1;
}

std::filesystem::path file() {
    const std::filesystem::path d = platform::config_dir();
    return d.empty() ? std::filesystem::path("console.txt") : d / "console.txt";
}

// orig: (none) the console's language kept (rac1's console.txt), else -1
int read_kept() {
    std::FILE* f = platform::open_file(file(), "r");
    if (f == nullptr) return -1;
    char key[32];
    int v = -1, got = -1;
    while (std::fscanf(f, "%31s %d", key, &v) == 2)
        if (std::strcmp(key, "language") == 0 && valid(v)) got = v;
    std::fclose(f);
    return got;
}

// orig: (none) the language written to console.txt
void write_kept(int lang) {
    g_kept = lang;
    const std::filesystem::path p = file();
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    if (std::FILE* f = platform::open_file(p, "w")) {
        std::fprintf(f, "language %d\n", lang);
        std::fclose(f);
        std::printf("[language] the console's language kept: %d (%s)\n", lang, p.string().c_str());
    }
}

// a game function of the boot module called by address between frames, the exchange's registers put back
void game_call(uint32_t addr) {
    eer::Q128 keep[32];
    std::memcpy(keep, eer::g_xr, sizeof keep);
    dispatch_tr(addr, 0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    std::memcpy(eer::g_xr, keep, sizeof keep);
}
}  // namespace

void language_start(bool keep) {
    // (testing: RAC3_LANGUAGE_KEEP=1 a headless run reads and writes console.txt as a window's does, XDG_CONFIG_HOME's)
    if (const char* k = std::getenv("RAC3_LANGUAGE_KEEP"); k != nullptr && std::strcmp(k, "1") == 0) keep = true;
    g_keep = keep;
    const char* tl = std::getenv("RAC3_TEXT_LANGUAGES");
    g_all = tl != nullptr ? std::atoi(tl) == 5 : keep;
    int want = 0;
    if (const char* e = std::getenv("RAC3_LANGUAGE")) {
        g_env = true;
        want = parse(e);
        if (want < 0) {
            std::fprintf(stderr, "[language] RAC3_LANGUAGE: '%s' not understood (en, fr, de, es, it)\n", e);
            want = 0;
        }
    } else if (keep) {
        want = read_kept();
        if (want < 0) {
            want = parse(platform::system_language().c_str());
            if (want < 0) want = 0;
            std::printf("[language] the console's language: %d (from the system's)\n", want);
        }
        g_kept = want;
    }
    // (not through the console's GetOsdConfigParam: the host's word has the version field 0, with which osd_get_language 0x13a880
    // reads another bit, and the NTSC mapping would leave German and Italian out anyway; every language is set as the menu sets it)
    if (want != 0) g_pending = want;
}

// orig: (none) The level has no front-end bank loader. Keep its active
// language unchanged until the title screen is back in memory. The choice is
// kept at once: the player may quit from the level.
int pause_language(int direction) {
    const int lang = g_pending >= 0 ? g_pending : ee_read<uint8_t>(kLanguage);
    int index = valid(lang) && lang > 0 ? lang - 1 : 0;
    if (direction) {
        index = (index + direction + 5) % 5;
        g_pending = index ? index + 1 : 0;
        if (g_keep && !g_env) write_kept(g_pending);
    }
    return index;
}

// orig: (none) the language the player chose last (console.txt's, or the Options row's still waiting for the title), which a
// loaded save does not override: a save holds the language it was made in (the options block it restores), and the game would
// take it back at the load
int wanted() { return g_pending >= 0 ? g_pending : g_kept; }

void language_frame() {
    const bool front = dispatch_front();
    if (!front) {
        // A level: its texts are the ones it loaded, so nothing changes in the play; when it is left (another planet, the
        // same level again after a load, the title) the byte is the chosen language, so the next level loads its texts, voices
        // and subtitles in it, whatever a save just restored.
        if (!g_keep || g_env || ee_read<uint32_t>(LV(0x001d6674)) == 0) return;  // (the level exit flag the main loop tests: main_loop.md §4)
        const int want = wanted();
        if (valid(want) && ee_read<uint8_t>(kLanguage) != want) {
            ee_write<uint8_t>(kLanguage, static_cast<uint8_t>(want));
            std::printf("[language] the level is left: the text language put back to the chosen one: %d\n", want);
        }
        return;
    }
    // The front end: a save loaded from the title restores its own language; the chosen one is put back before the level loads
    // (a five-language row's change is the player's and is kept at once by language_cycle)
    if (g_keep && !g_env && g_all && g_pending < 0 && valid(g_kept) && ee_read<uint8_t>(kLanguage) != g_kept &&
        ee_read<uint32_t>(kBank) != 0) {
        g_pending = g_kept;
        std::printf("[language] a save's language (%d) replaced by the chosen one: %d\n", ee_read<uint8_t>(kLanguage), g_kept);
    }
    if (g_pending >= 0) {
        if (ee_read<uint32_t>(kBank) == 0) return;
        // orig: (none) as the menu's row sets it (language_cycle_ntsc 0x3b64d8, PAL 0x3b65b8): the byte, the bank loaded
        ee_write<uint8_t>(kLanguage, static_cast<uint8_t>(g_pending));
        game_call(front_addr(kTextBankLoad));
        std::printf("[language] the text language set: %d\n", g_pending);
        g_pending = -1;
    }
    if (!g_keep || g_env) return;
    const int lang = ee_read<uint8_t>(kLanguage);
    if (lang == g_kept || !valid(lang)) return;
    write_kept(lang);
}

bool language_all_texts() { return g_all; }

// orig: (none) the main menu's Language row with the five languages: the PAL build's handler 0x3b65b8 (languages.md §1 "The PAL
// build": if (lang == 0) lang = 1; lang = (lang + 1) % 6; text_bank_load()), on the NTSC code
void language_cycle() {
    int lang = ee_read<uint8_t>(kLanguage);
    if (lang == 0) lang = 1;
    lang = (lang + 1) % 6;
    ee_write<uint8_t>(kLanguage, static_cast<uint8_t>(lang));
    game_call(front_addr(kTextBankLoad));
    if (g_keep && !g_env) write_kept(lang);  // (the player's choice: kept at once, the one a loaded save gives way to)
}

}  // namespace rac3::enhance
