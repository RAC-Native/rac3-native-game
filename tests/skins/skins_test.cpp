// rac3-skins-test: the skins (src/render/skins.h) on made-up pictures, no disc and no picture of the game's: found in the mods and in
// the player's own folder, chosen, kept in skins.txt, made from the original; none, and none worn, leave everything as it is.
#include <render/skins.h>

#include <rac/skin/skin.h>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace skins = rac3::skins;

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_bad;
}
void set(const char* name, const std::string& value) {
#if defined(_WIN32)
    _putenv_s(name, value.c_str());  // (an empty one removes it)
#else
    if (value.empty()) unsetenv(name);
    else setenv(name, value.c_str(), 1);
#endif
}
void write(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
std::string read(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
std::string hex(uint64_t v) {
    char t[24];
    std::snprintf(t, sizeof t, "%016llx", static_cast<unsigned long long>(v));
    return t;
}
}  // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "rac3-skins-test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    fs::current_path(dir);
    set("RAC3_GRAPHICS_FILE", (dir / "config" / "graphics_options.txt").string());
    for (const char* n : {"RAC3_SKINS", "RAC3_SKIN", "RAC3_SKINS_DIR", "RAC3_MODS", "RAC3_SKIN_DUMP"}) set(n, "");

    // the original: 8 x 4, red at half and full alpha in turn
    std::vector<uint32_t> px(32);
    for (size_t i = 0; i < px.size(); ++i) px[i] = 0x000000c0u | (i % 2 != 0 ? 0x80000000u : 0x40000000u);
    const uint64_t h = skins::hash(8, 4, px.data());
    {  // (rac1's name for a texture: 32-bit words, not bytes)
        uint64_t v = 14695981039346656037ull;
        for (uint32_t x : {8u, 4u}) v = (v ^ x) * 1099511628211ull;
        for (uint32_t x : px) v = (v ^ x) * 1099511628211ull;
        check(h == v, "a texture's name is rac1's");
    }

    skins::load(true);
    check(skins::count() == 0 && skins::worn() == -1, "no skin: none found, none worn");
    check(skins::texture(0, 8, 4, px.data(), false) == nullptr, "no skin: no texture changed");
    skins::wear(0);
    check(skins::worn() == -1 && !fs::exists("config/skins.txt"), "no skin: nothing worn or written");

    // a mod's recipe (blue, twice the size), a mod's picture, the player's own; another game's and another character's are not Ratchet's
    write("mods/b-mod/skins/blue/skin.json", R"({"name": "Blue", "game": "rac3", "textures": {")" + hex(h) + R"(": {"scale": 2, "recolour": [{"colour": "0000ff"}]}}})");
    write("mods/a-mod/skins/paint/skin.json", R"({"name": "Paint", "game": "rac3", "textures": {")" + hex(h) + R"(": "body.png"}})");
    std::vector<uint32_t> green(6, 0xff00ff00u);
    stbi_write_png("mods/a-mod/skins/paint/body.png", 3, 2, 4, green.data(), 12);
    write("mods/a-mod/skins/other/skin.json", R"({"name": "Other", "game": "rac1", "textures": {")" + hex(h) + R"(": "body.png"}})");
    write("mods/a-mod/skins/clank/skin.json", R"({"name": "Clank", "game": "rac3", "character": "clank", "textures": {")" + hex(h) + R"(": "body.png"}})");
    write("data/skins/mine/skin.json", R"({"name": "Mine", "game": "*", "textures": {")" + hex(h) + R"(": {"diff": "body.png"}}})");
    fs::copy_file("mods/a-mod/skins/paint/body.png", "mods/a-mod/skins/clank/body.png");
    fs::copy_file("mods/a-mod/skins/paint/body.png", "data/skins/mine/body.png");
    write("config/skins.txt", "player2 theirs\n");
    skins::load(true);
    check(skins::count() == 3, "three skins for Ratchet");
    check(skins::worn() == -1, "none worn until one is chosen");
    int blue = -1, paint = -1, mine = -1;
    for (int i = 0; i < skins::count(); ++i) (skins::name(i) == "Blue" ? blue : skins::name(i) == "Paint" ? paint : mine) = i;
    check(paint == 0 && blue == 1 && mine == 2, "the mods' by name, then the player's own");
    check(skins::name(-1) == "Original", "the original's look has its name");

    const auto b = skins::texture(blue, 8, 4, px.data(), false);
    check(b != nullptr && b->w == 16 && b->h == 8 && b->mips.size() == 5 && b->mips.back().size() == 1, "a recipe: twice the size, every mip");
    check(b != nullptr && (b->mips[0][0] & 0xffffff) == 0xc00000 && (b->mips[0][0] >> 24) == 0x40 && (b->mips[0][2] >> 24) == 0x80, "a recipe: the colour, the alpha kept");
    check(b == skins::texture(blue, 8, 4, px.data(), false), "made once");
    const auto o = skins::texture(blue, 8, 4, px.data(), true);
    bool solid = o != nullptr;
    if (o != nullptr)
        for (const auto& m : o->mips)
            for (uint32_t c : m) solid = solid && (c >> 24) >= 0x80;
    check(solid, "an opaque texture's skin is opaque at every mip");
    const auto p = skins::texture(paint, 8, 4, px.data(), false);
    check(p != nullptr && p->w == 3 && p->h == 2 && p->mips[0][0] == 0x8000ff00u && p->mips.size() == 2, "a picture, of a size of its own");
    check(skins::texture(mine, 8, 4, px.data(), false) == nullptr, "a recipe that does not fit the original: the original's stays");
    px[0] ^= 1;
    check(skins::texture(paint, 8, 4, px.data(), false) == nullptr, "a texture no skin names is left alone");
    px[0] ^= 1;

    skins::wear(blue);
    check(read("config/skins.txt") == "player1 blue\nplayer2 theirs\n", "the choice written, the file's other lines kept");
    skins::load(true);
    check(skins::worn() == blue, "the choice read back");
    set("RAC3_SKIN", "paint");
    skins::load(true);
    check(skins::worn() == paint, "RAC3_SKIN over the file's");
    skins::load(false);
    check(skins::worn() == paint, "RAC3_SKIN in a headless run");
    set("RAC3_SKIN", "");
    skins::load(false);
    check(skins::count() == 0 && skins::worn() == -1, "a headless run: none");
    set("RAC3_SKINS", "0");
    skins::load(true);
    check(skins::count() == 0, "RAC3_SKINS=0: none");
    set("RAC3_SKINS", "");
    set("RAC3_MODS", "0");
    skins::load(true);
    check(skins::count() == 1 && skins::worn() == -1, "RAC3_MODS=0: the player's own only, the mod's choice not worn");
    check(read("config/skins.txt") == "player1 blue\nplayer2 theirs\n", "a choice that is not here is kept");
    skins::wear(-1);
    check(read("config/skins.txt") == "player2 theirs\n", "back to the original's look");

    set("RAC3_SKIN_DUMP", (dir / "dump").string());
    check(skins::dumping(), "the dump asked for");
    skins::dump(2, 5, 8, 4, px.data());
    skins::dump(3, 0, 8, 4, px.data());
    check(fs::exists("dump/" + hex(h) + ".png") && read("dump/index.txt") == hex(h) + " armor 2 5 8x4\n", "the dump: each texture once, under its name");

    fs::current_path(dir.parent_path());
    fs::remove_all(dir);
    std::printf(g_bad == 0 ? "all passed\n" : "%d failed\n", g_bad);
    return g_bad == 0 ? 0 : 1;
}
