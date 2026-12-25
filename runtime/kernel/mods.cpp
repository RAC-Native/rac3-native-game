// See mods.h.
#include "mods.h"

#include "disc.h"

#include "mod_steps.h"

#include <rac/mods/builds.h>
#include <rac/mods/library.h>
#include <rac/platform/platform.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>

namespace rac3 {

namespace {
namespace fs = std::filesystem;

struct Mods {
    rac::mods::Library library;
    rac::mods::Builds builds;
};

// orig: (none) — enhancement: why a mod cannot be used ("" when it can): a step's build is missing, or made from other sources or
// by another version of the setup. A mod with nothing to cook needs no build.
std::string build_problem(const rac::mods::Mod& m, const fs::path& builds) {
    if (m.dir.empty()) return "";  // (its folder is gone, its build is still there: read until the next setup removes it)
    for (const rac::content::ToolStep& s : rac3::mod_steps()) {
        if (!mod_step_has_inputs(m.dir, s)) continue;
        // (the check runs nothing: no Python looked for)
        const std::string why = rac::content::ToolCooker(s, {}, "python3").check(m.dir, builds / m.dir.filename());
        if (!why.empty()) return why;
    }
    return "";
}

// orig: (none) — enhancement: the player's choices (Options > Mods). A headless run reads none: every mod is on, as in the tests
fs::path choices_file() {
    if (const char* f = std::getenv("RAC3_MODS_FILE")) return f;
    if (std::getenv("RAC3_HEADLESS") != nullptr) return {};
    const fs::path d = rac::platform::config_dir();
    return d.empty() ? fs::path("mods.txt") : d / "mods.txt";
}

// orig: (none) — enhancement: the mods and their builds, found once (the builds do not change after: the disc's reads may come from
// any thread; the library's choices are the game's thread's, the Mods page)
Mods& mods() {
    static Mods m;
    static std::once_flag once;
    std::call_once(once, [] {
        const char* off = std::getenv("RAC3_MODS");
        if (off != nullptr && std::string(off) == "0") return;
        const char* d = std::getenv("RAC3_MODS_DIR");
        const fs::path dir = d != nullptr ? d : "assets/generated/mods";
        const auto log = [](const std::string& s) { std::fprintf(stderr, "[mods] %s\n", s.c_str()); };
        rac::mods::Config c;
        if (d == nullptr) c.mods = "mods";  // (builds from another folder: whatever is there, mods/ not looked at)
        c.builds = dir;
        c.choices = choices_file();
        c.about = "rac3-native: the mods on and off (main menu > Options > Mods); a mod not listed is on";
        c.game = "rac3";
        c.manifest_needed = false;
        c.check = [dir](const rac::mods::Mod& mod, const auto&) { return build_problem(mod, dir); };
        c.log = log;
        m.library.find(std::move(c));
        if (!m.library.any_active()) return;
        std::error_code ec;
        const auto disc_bytes = fs::file_size(disc_path(), ec);
        // (each patch taken only when the sectors it replaces are this disc's as it was made from: another region's are not)
        m.builds.set(m.library, dir, {ec ? 0 : disc_bytes / 2048, [](std::uint64_t lba, std::uint64_t n, void* dst) {
            return lba + n <= 0xffffffffu && disc_read_image(static_cast<uint32_t>(lba), static_cast<uint32_t>(n), dst);
        }}, log);
    });
    return m;
}

// The disc's read of `sectors` sectors from `lba` into `dst` (what the image gave), the mods' sectors copied over it
void mods_disc_sectors(uint32_t lba, uint32_t sectors, void* dst) { mods().builds.disc_sectors(lba, sectors, dst); }
}  // namespace

void mods_install() { disc_set_sectors_hook(mods_disc_sectors); }

rac::mods::Library& mods_library() { return mods().library; }
int mods_count() { return static_cast<int>(mods().library.list().size()); }

std::string mods_file(const std::string& sub, const std::string& rel, const std::string& fallback) {
    return mods().builds.file(sub, rel, fallback);
}

}  // namespace rac3
