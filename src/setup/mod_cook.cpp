// rac3-modcook <mods> <builds> <data root> <engine tools>: the setup's last step (tools/setup.py; docs/mods.md). Each mod's
// folder under <mods> (the game's mods/, by name) cooked into <builds>/<mod>/ (assets/generated/mods/<mod>/, where
// runtime/kernel/mods.cpp reads it) by the engine's cookers (rac::content's ToolCooker, the engine's docs/modding.md, M8):
//   textures        <mod>/textures/<path>/ (a folder the engine's tools/cook/textures.py exported) -> textures/<path>.mrpt
//   rac3-gameplay   <mod>/gameplay/<level>.json (tools/cook/rac3_gameplay.py's documents) -> sectors/<lba>.bin and .orig
//   look            <mod>/look/levelNN.txt (lines over the level's light file) -> look/levelNN.txt, copied
// A step whose build is usable (its record names this step's version and the mod's inputs as they are) is not run again. A
// build whose mod folder is gone is removed, so the game never reads a mod that is no longer there.
//
// A step that runs empties its part of the build first (textures/, sectors/), and a step whose inputs are gone has its part
// removed: the game reads every file there, so none may be left from an earlier cook.
//
// Exit code 0 when every step of every mod cooked (or was up to date); 1 when one failed (the others still cooked; the
// failed step's part of the build stays empty).
#include <rac/content/cook_tools.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
using namespace rac::content;

namespace {

// (the steps RAC3 takes: models are rac1's OBJ, which RAC3 does not read)
const rac::content::ToolStep kGameplay{"rac3-gameplay", "gameplay", 1};

std::vector<ToolStep> steps() { return {tool_step("textures"), kGameplay}; }

// (the part of the build a step writes, which the game reads whole)
const char* part_of(const ToolStep& s) { return s.name == "textures" ? "textures" : "sectors"; }

bool has_inputs(const fs::path& mod, const ToolStep& s) {
    std::error_code ec;
    return fs::is_directory(mod / s.inputs, ec);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "usage: rac3-modcook <mods> <builds> <data root> <engine tools>\n");
        return 2;
    }
    const fs::path mods = argv[1], builds = argv[2], data = argv[3], tools = argv[4];
    std::error_code ec;
    std::vector<std::string> names;
    if (fs::is_directory(mods, ec))
        for (const fs::directory_entry& e : fs::directory_iterator(mods, ec))
            if (e.is_directory() && e.path().filename().string()[0] != '.') names.push_back(e.path().filename().string());
    std::sort(names.begin(), names.end());
    // (a build whose mod is gone: removed)
    if (fs::is_directory(builds, ec))
        for (const fs::directory_entry& e : fs::directory_iterator(builds, ec)) {
            const std::string n = e.path().filename().string();
            if (e.is_directory() && std::find(names.begin(), names.end(), n) == names.end()) {
                fs::remove_all(e.path(), ec);
                std::printf("[mods] %s: its folder is gone: its build removed\n", n.c_str());
            }
        }
    int bad = 0;
    for (const std::string& n : names) {
        const fs::path mod = mods / n, build = builds / n;
        int cooked = 0, kept = 0;
        for (const ToolStep& s : steps()) {
            ToolCooker c(s, tools);
            if (!has_inputs(mod, s)) {  // (nothing for this step: an earlier cook's files of it removed)
                fs::remove(build / (s.name + ".json"), ec);
                fs::remove_all(build / part_of(s), ec);
                continue;
            }
            const std::string why = c.check(mod, build);
            if (why.empty()) {
                ++kept;
                continue;
            }
            fs::create_directories(build, ec);
            fs::remove(build / (s.name + ".json"), ec);
            fs::remove_all(build / part_of(s), ec);
            const CookResult r = c.cook(CookRequest{mod, build, data});
            std::printf("[mods] %s: %s: %s\n", n.c_str(), s.name.c_str(), r.ok ? "cooked" : "FAILED");
            if (!r.log.empty()) {
                std::string log = r.log;
                for (size_t at = 0; (at = log.find('\n', at)) != std::string::npos && at + 1 < log.size(); at += 2) log.insert(at + 1, "  ");
                std::printf("  %s%s", log.c_str(), log.back() == '\n' ? "" : "\n");
            }
            if (!r.ok || !c.check(mod, build).empty()) {
                ++bad;
                fs::remove(build / (s.name + ".json"), ec);
                fs::remove_all(build / part_of(s), ec);
                continue;
            }
            ++cooked;
        }
        // (look/: lines over the levels' light files, read by the game as they are: copied)
        fs::remove_all(build / "look", ec);
        if (fs::is_directory(mod / "look", ec)) {
            fs::create_directories(build / "look", ec);
            for (const fs::directory_entry& e : fs::directory_iterator(mod / "look", ec)) {
                if (!e.is_regular_file() || e.path().extension() != ".txt") continue;
                std::error_code cec;
                fs::copy_file(e.path(), build / "look" / e.path().filename(), fs::copy_options::overwrite_existing, cec);
                if (cec) {
                    ++bad;
                    std::printf("[mods] %s: look/%s: not copied\n", n.c_str(), e.path().filename().string().c_str());
                }
            }
        }
        std::printf("[mods] %s: %d step(s) cooked, %d up to date\n", n.c_str(), cooked, kept);
    }
    if (names.empty()) std::printf("[mods] no mods in %s\n", mods.string().c_str());
    return bad == 0 ? 0 : 1;
}
