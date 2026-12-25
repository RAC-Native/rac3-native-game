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
    g_progress = std::make_unique<rac::progress::Progress>(rac::progress::Config{.path = file, .levels = kLevels, .first_level = kVeldin});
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
    g_progress->frame(level, front);
}

void progress_finish() { g_progress.reset(); }

}  // namespace rac3::host
