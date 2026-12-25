// The launcher's progress.json (progress.h): RAC3's level numbers to the launcher's planets.
#include <host/progress.h>

#include <game/level_map.h>
#include <platform/platform.h>
#include <rac/progress/progress.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>

namespace rac3::host {

namespace {

constexpr uint32_t kLevel = 0x001d545c;      // the level played, -1 in the front end (docs/reversing/main_loop.md)
constexpr uint32_t kLevelExit = 0x001d6674;  // level 1's address of the level exit flag the main loop tests (main_loop.md §4)
constexpr int kVeldin = 1;                   // where a new game starts
// The player owns the Shock Blaster, level 1's first weapon (docs/reversing/main_loop.md, the inventory: owned + its item). A new
// game has it not; a save made on Veldin later on has it. One made there before it holds nothing but Veldin, and counts as new.
constexpr uint32_t kBlasterOwned = 0x00142ca0 + 0x27;

// By level number, the names from the US disc's own text. The ids are the launcher's (its games/rac3.json). {}: no planet of
// its own: not on the disc, the museum, a vid-comic. The multiplayer's levels are past the table: not counted.
constexpr rac::progress::Planet kLevels[] = {
    {},                                  // 0
    {"veldin", "Veldin"},                // 1
    {"florana", "Florana"},              // 2
    {"phoenix", "Starship Phoenix"},     // 3
    {"marcadia", "Marcadia"},            // 4
    {"daxx", "Daxx"},                    // 5
    {"phoenix", "Starship Phoenix"},     // 6
    {"station-q9", "Station Q9"},        // 7: Annihilation Nation
    {"aquatos", "Aquatos"},              // 8
    {"tyhrranosis", "Tyhrranosis"},      // 9
    {"zeldrin", "Zeldrin"},              // 10: the starport
    {"obani-gemini", "Obani Gemini"},    // 11
    {"rilgar", "Rilgar"},                // 12
    {"holostar", "Holostar Studios"},    // 13: Lot 42
    {"koros", "Koros"},                  // 14
    {},                                  // 15
    {"kerwan", "Kerwan"},                // 16
    {"zeldrin", "Zeldrin"},              // 17: the crash site
    {"aridia", "Aridia"},                // 18
    {"thran", "Thran Asteroid Belt"},    // 19
    {"mylon", "Mylon"},                  // 20: the launch site
    {"obani-draco", "Obani Draco"},      // 21
    {"mylon", "Mylon"},                  // 22: the command center
    {"holostar", "Holostar Studios"},    // 23: Lot 43
    {},                                  // 24: the Insomniac Museum
    {},                                  // 25
    {"kerwan", "Kerwan"},                // 26: the battle
    {"aquatos", "Aquatos"},              // 27
    {"aquatos", "Aquatos"},              // 28: the sewers
    {"tyhrranosis", "Tyhrranosis"},      // 29: the island battle
    {},                                  // 30
    {}, {}, {}, {}, {},                  // 31..35: the vid-comics
};

std::unique_ptr<rac::progress::Progress> g_progress;
bool g_from_title = false;  // (the front end ran, and no other level since: a game on Veldin may be a new one)

}  // namespace

void progress_start(bool headless) {
    std::filesystem::path file;
    if (const char* e = std::getenv("RAC3_PROGRESS"); e != nullptr) {
        if (*e == '\0' || std::strcmp(e, "0") == 0) return;
        file = e;
    } else {
        const std::filesystem::path dir = platform::data_dir();
        if (headless || dir.empty()) return;
        file = dir / "progress.json";
    }
    g_progress = std::make_unique<rac::progress::Progress>(rac::progress::Config{.path = file, .levels = kLevels, .first_level = -1});
}

void progress_frame() {
    if (g_progress == nullptr) return;
    const bool front = dispatch_front();
    int level = -1;
    if (!front) {
        // (while a level is left its loading screen runs: none now. A level whose map lacks the flag: no telling, it counts)
        const uint32_t leaving = lv_here() ? LV(kLevelExit) : 0;
        if (leaving == 0 || ee_read<uint32_t>(leaving) == 0) level = ee_read<int32_t>(kLevel);
    }
    if (front) g_from_title = true;
    // (asked at each frame on Veldin until it is so: whether a new game empties the last one's inventory before the level runs or in
    // its first frames is not known)
    if (level >= 0 && g_from_title) {
        if (level != kVeldin) {
            g_from_title = false;
        } else if (ee_read<uint8_t>(kBlasterOwned) == 0) {
            g_from_title = false;
            g_progress->restart();
        }
    }
    g_progress->frame(level, front);
}

void progress_finish() { g_progress.reset(); }

}  // namespace rac3::host
