// The mods as the game finds them and as Options > Mods shows them (runtime/kernel/mods.cpp, src/enhance/mods_page.cpp), on
// made-up mods and a made-up disc image: no disc and no assets needed. docs/mods.md, "Testing".
//   cmake --build build --target rac3-mods-test && ./build/rac3-mods-test
// Each case is a run of its own (the mods are found once a run): the program starts itself with the case's name.
#include <enhance/mods_page.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/mod_steps.h>
#include <runtime/kernel/mods.h>
#include <platform/platform.h>

#include <rac/content/sector_overlay.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace rac3;

namespace {
int g_bad = 0;
#define CHECK(x) ((x) ? void() : (void)(++g_bad, std::printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #x)))

void put(const fs::path& p, const std::string& s) {
    if (p.has_parent_path()) fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
std::string text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
void language(int code) { ee_write<uint8_t>(0x00143a07, static_cast<uint8_t>(code)); }
PauseList page(int action = -1) { return enhance::mods_page(action, 0); }

// A mod with a texture table, and its build as the setup leaves it
void texture_mod(const std::string& name, const std::string& manifest) {
    const fs::path mod = fs::path("mods") / name, build = fs::path("assets/generated/mods") / name;
    put(mod / "textures/mrp/a/0.png", name);
    if (!manifest.empty()) put(mod / "mod.json", manifest);
    put(build / "textures/mrp/a.mrpt", name);
    put(build / "textures.log", "");
    const rac::content::ToolCooker c(rac::content::tool_step("textures"), {}, "python3");
    put(build / "textures.json", "{\"cooker\": \"textures\", \"version\": " + std::to_string(c.version()) + ", \"inputs\": \"" +
                                     rac::content::stamp_text(c.inputs(mod)) + "\"}");
}
std::string table() { return text(mods_file("textures", "mrp/a.mrpt", "own")); }
uint8_t sector(uint32_t lba) {
    std::vector<uint8_t> b(2048);
    CHECK(disc_read(lba, 1, b.data()));
    return b[5];
}

void none() {
    CHECK(mods_count() == 0 && page().rows.empty());
    CHECK(mods_file("textures", "mrp/a.mrpt", "own") == "own");
    for (uint32_t i = 0; i < 32; ++i) CHECK(sector(i) == i + 1);
    CHECK(!fs::exists("mods.txt"));
}

void shown() {
    language(0);
    CHECK(mods_count() == 6);
    const PauseList p = page();
    CHECK(p.rows.size() == 6);
    if (p.rows.size() != 6) return;
    CHECK(p.rows[0].name == "First" && p.rows[0].value == "On" && p.rows[0].help == "Shiny (by Me, version 2)");
    CHECK(p.rows[1].name == "alpha" && p.rows[1].value == "On");
    CHECK(p.rows[2].name == "gone" && p.rows[2].value == "On");  // (its folder was removed, its build is still there)
    CHECK(p.rows[3].name == "new" && p.rows[3].value == "Needs setup");
    CHECK(p.rows[4].value == "Needs setup" && p.rows[4].help.find("changed since its build") != std::string::npos);
    CHECK(p.rows[5].value == "Not loaded" && p.rows[5].help == "theirs: It is for another game.");
    CHECK(table() == "first");  // (its priority is the highest)
    CHECK(sector(3) == 4 && sector(4) == 'x' && sector(5) == 6);
    language(5);
    CHECK(page().rows[1].value == "S\xc3\xac");
    language(0);
    page(0);
    CHECK(page().rows[0].value == "Off at restart" && table() == "first");
    CHECK(text("chosen.txt").find("first off\n") != std::string::npos);
}
void chosen() {
    CHECK(page().rows[0].value == "Off");
    CHECK(table() == "alpha");
    page(0);
    CHECK(page().rows[0].value == "On at restart");
}
void many() {
    CHECK(mods_count() == 45);
    CHECK(page().rows.size() == 21 && page().rows[20].name == "More mods" && page().rows[20].value == "1/3");
    page(20), page(20);
    CHECK(page().rows.size() == 6 && page().rows[5].value == "3/3" && page().rows[0].name == "m40");
    page(4);
    CHECK(page().rows[4].value == "Off at restart");
    page(5);
    CHECK(page().rows[0].name == "m00" && page().rows[4].value == "On");
}

int run(const char* self, const char* name, const char* env = "") {
#if defined(_WIN32)
    const std::string set = *env != '\0' ? std::string("set ") + env + "&& " : "";
    const int r = std::system(("\"" + set + "\"" + self + "\" " + name + "\"").c_str());
#else
    const int r = std::system((std::string(env) + " \"" + self + "\" " + name).c_str());
#endif
    std::printf("%s %s: %s\n", name, env, r == 0 ? "ok" : "FAILED");
    std::fflush(stdout);
    return r == 0 ? 0 : 1;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) {
        const std::string c = argv[1];
        init_memory();
        mods_install();
        c == "none" ? none() : c == "shown" ? shown() : c == "chosen" ? chosen() : many();
        return g_bad == 0 ? 0 : 1;
    }
    const std::string self = fs::absolute(argv[0]).string();
    const fs::path root = fs::temp_directory_path() / "rac3-mods-test";
    fs::remove_all(root);
    fs::create_directories(root);
    fs::current_path(root);
    std::string disc(32 * 2048, '\0');
    for (size_t i = 0; i < disc.size(); ++i) disc[i] = static_cast<char>(i / 2048 + 1);
    put("disc.iso", disc);
    platform::set_environment("RAC3_ISO", "disc.iso");
    platform::set_environment("RAC3_MODS_FILE", "chosen.txt");
    int bad = run(self.c_str(), "none");
    texture_mod("first", "{\"name\": \"First\", \"author\": \"Me\", \"version\": \"2\", \"description\": \"Shiny\", \"priority\": 3, \"game\": \"rac3\"}");
    texture_mod("alpha", "");
    texture_mod("gone", "");
    fs::remove_all("mods/gone");
    put("mods/new/gameplay/1.json", "{}");
    texture_mod("old", "");
    put("mods/old/textures/mrp/a/0.png", "edited");
    texture_mod("theirs", "{\"game\": \"rac1\"}");
    char orig[32];  // (a sector of alpha's in place of the disc's fifth, made from this disc)
    std::snprintf(orig, sizeof orig, "fnv1a64 %016llx", static_cast<unsigned long long>(rac::content::SectorOverlay::stamp(disc.data() + 4 * 2048, 2048)));
    put("assets/generated/mods/alpha/sectors/00000004.bin", std::string(2048, 'x'));
    put("assets/generated/mods/alpha/sectors/00000004.orig", orig);
    bad += run(self.c_str(), "none", "RAC3_MODS=0");
    bad += run(self.c_str(), "shown");
    bad += run(self.c_str(), "chosen");
    fs::remove_all("mods");
    fs::remove_all("assets");
    fs::remove("chosen.txt");
    for (int i = 0; i < 45; ++i) put(fs::path("mods") / ("m" + std::string(i < 10 ? "0" : "") + std::to_string(i)) / "readme.txt", "x");
    bad += run(self.c_str(), "many");
    std::printf(bad == 0 ? "mods: passed\n" : "mods: %d case(s) FAILED\n", bad);
    return bad;
}
