// The earlier games' saves on the memory card (see earlier_saves.h). rac1-native and rac2-native keep their cards as plain files, a
// folder per disc as on a PS2 card: that folder is shown on this card, read only (the engine's mc_card_show_folder), when the card has
// none of its own by that name. As rac2-native-game's rc_mc.cpp does with RAC1's.
#include <host/earlier_saves.h>

#include <game/lib/libmc.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <vector>

namespace rac3::host {

namespace {
namespace fs = std::filesystem;

struct Earlier {
    const char* title;
    const char* given;                  // the variable that names the place (a folder holding one of `folders`, or the game's)
    const char* own;                    // the port's own variable for its card
    const char* app;                    // the port's folder among the user's data
    std::vector<const char*> folders;   // its discs' save folders, in the order the game looks for them
};

std::vector<fs::path> places(const Earlier& g) {
    std::vector<fs::path> out;
    if (const char* e = std::getenv(g.given); e != nullptr) return *e != 0 ? std::vector<fs::path>{e} : out;  // (empty: none shown)
    if (const char* e = std::getenv(g.own); e != nullptr && *e != 0) out.emplace_back(e);
    if (const char* e = std::getenv("XDG_DATA_HOME"); e != nullptr && *e != 0) out.push_back(fs::path(e) / g.app);
    if (const char* e = std::getenv("HOME"); e != nullptr && *e != 0) {
        out.push_back(fs::path(e) / ".local" / "share" / g.app);
        out.push_back(fs::path(e) / "Library" / "Application Support" / g.app);  // (macOS)
    }
    if (const char* e = std::getenv("APPDATA"); e != nullptr && *e != 0) out.push_back(fs::path(e) / g.app);
    // (the port's sources beside this game's: rac2-native keeps its card in the folder it is played from)
    std::error_code ec;
    if (const fs::path here = fs::current_path(ec); !ec) out.push_back(here.parent_path() / (std::string(g.app) + "-game"));
    return out;
}
}  // namespace

void earlier_saves_show(bool headless) {
    static const Earlier kGames[] = {
        {"Ratchet & Clank 1", "RAC3_RC1_SAVES", "RAC1_MEMCARD_DIR", "rac1-native", {"BASCUS-97199RATCHET", "BESCES-50916RATCHET", "BISCPS-15037RATCHET"}},
        {"Ratchet & Clank 2", "RAC3_RC2_SAVES", "RAC2_SAVE_DIR", "rac2-native",
         {"BASCUS-97268RATCHET", "BESCES-51607RATCHET", "BISCPS-15056RATCHET", "BASCKA-20011RATCHET"}},
    };
    for (const Earlier& g : kGames) {
        if (headless && std::getenv(g.given) == nullptr) continue;
        bool shown = false;
        for (const fs::path& b : places(g)) {
            for (const fs::path& d : {b, b / "memcard", b / "mc0", b / "saves" / "mc0", b / "saves"})
                for (const char* f : g.folders) {
                    std::error_code ec;
                    if (fs::is_directory(d / f, ec) && mc_card_show_folder((d / f).string(), f)) {
                        std::fprintf(stderr, "[memcard] %s's saves: %s (read only)\n", g.title, (d / f).string().c_str());
                        shown = true;
                    }
                }
            if (shown) break;
        }
    }
}

}  // namespace rac3::host
