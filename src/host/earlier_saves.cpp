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
    // (the port's sources near this game's: rac2-native keeps its card in `saves` under the folder it is played from, its clone's or a
    // build folder in it. From the folder this game is played from and up to four folders above it, every folder whose name starts with
    // the port's (rac2-native-game, rac2-native-game-main ..), and those of its folders, two deep, that hold a `saves`)
    std::error_code ec;
    fs::path at = fs::current_path(ec);
    for (int up = 0; !ec && up < 5 && !at.empty(); ++up, at = at.parent_path()) {
        std::error_code e2;
        for (const fs::directory_entry& c : fs::directory_iterator(at, e2)) {
            const std::string name = c.path().filename().string();
            if (name.rfind(g.app, 0) != 0 || !c.is_directory(e2)) continue;
            out.push_back(c.path());
            for (const fs::directory_entry& s : fs::directory_iterator(c.path(), e2)) {
                if (!s.is_directory(e2)) continue;
                if (fs::is_directory(s.path() / "saves", e2)) out.push_back(s.path());
                for (const fs::directory_entry& s2 : fs::directory_iterator(s.path(), e2))
                    if (s2.is_directory(e2) && fs::is_directory(s2.path() / "saves", e2)) out.push_back(s2.path());
            }
        }
        if (at == at.parent_path()) break;
    }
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
        if (!shown) {  // (where it looked, for a player whose saves are not found)
            std::string tried;
            for (const fs::path& b : places(g)) tried += (tried.empty() ? "" : ", ") + b.string();
            std::fprintf(stderr, "[memcard] %s's saves not found (looked in %s; %s=<folder> names it)\n", g.title, tried.empty() ? "nothing" : tried.c_str(), g.given);
        }
    }
}

}  // namespace rac3::host
