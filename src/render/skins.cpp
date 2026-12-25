// See skins.h. rac1-native-game's src/game/render/skins.cpp for one player, on the engine's rac::skin.
#include <render/skins.h>

#include <enhance/graphics.h>

#include <platform/platform.h>
#include <rac/skin/skin.h>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_MAX_DIMENSIONS 8192
#include <stb_image.h>
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace rac3::skins {

namespace {
namespace fs = std::filesystem;

std::unique_ptr<rac::skin::Catalog> g_catalog;  // (written by load alone, before the renderer starts; null: no skin)
std::vector<int> g_hero;                        // the skins of Ratchet's, as places in the catalog's list
std::unordered_set<uint64_t> g_wanted;          // the textures some skin changes
std::atomic<int> g_worn{-1};
bool g_keep = false;                            // (the choice written to the file)
std::vector<std::string> g_other;               // skins.txt's other lines, kept as they are
std::mutex g_lock;
std::map<std::tuple<int, uint64_t, bool>, std::shared_ptr<const Texture>> g_made;

const rac::skin::Skin& skin_at(int i) { return g_catalog->skins()[static_cast<size_t>(g_hero[static_cast<size_t>(i)])]; }

// orig: (none) a PNG as rac::skin takes it: 8-bit RGBA, alpha 0..255
bool load_png(const fs::path& path, rac::skin::Image& out, std::string& error) {
    std::FILE* f = platform::open_file(path, "rb");
    if (f == nullptr) return error = path.string() + ": cannot be opened", false;
    int w = 0, h = 0, n = 0;
    stbi_uc* data = stbi_load_from_file(f, &w, &h, &n, 4);
    std::fclose(f);
    if (data == nullptr) return error = path.string() + ": not a PNG the game reads", false;
    out.w = static_cast<uint32_t>(w);
    out.h = static_cast<uint32_t>(h);
    out.rgba.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (size_t i = 0; i < out.rgba.size(); ++i) {
        const stbi_uc* p = data + i * 4;
        out.rgba[i] = static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
    }
    stbi_image_free(data);
    return true;
}

fs::path choice_path() { return fs::path(enhance::graphics_prefs_path()).parent_path() / "skins.txt"; }

// orig: (none) player 1's skin in skins.txt, empty when there is none; the other lines into g_other
std::string choice_read() {
    std::string id;
    std::FILE* f = platform::open_file(choice_path(), "r");
    if (f == nullptr) return id;
    char line[256];
    while (std::fgets(line, sizeof line, f) != nullptr) {
        std::string s = line;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
        if (s.starts_with("player1 ")) id = s.substr(8);
        else if (!s.empty()) g_other.push_back(s);
    }
    std::fclose(f);
    return id;
}

void choice_write() {
    std::string text;
    if (const int w = g_worn.load(); w >= 0) text = "player1 " + skin_at(w).id + "\n";
    for (const std::string& s : g_other) text += s + "\n";
    const fs::path path = choice_path();
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    if (!platform::write_file_replace(path, text)) std::fprintf(stderr, "[skins] could not write %s\n", path.string().c_str());
}

// orig: (none) the folders that may hold skins/: the mods' in the order of their names (the first wins, docs/mods.md; the cook has
// nothing to do for a skin, so the mod's own folder is read), then the player's own
std::vector<fs::path> roots(const std::vector<fs::path>* mods) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (mods != nullptr) {
        out = *mods;
    } else if (const char* off = std::getenv("RAC3_MODS"); off == nullptr || std::string(off) != "0") {
        for (fs::directory_iterator it("mods", ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (fs::is_directory(it->path() / "skins", e2)) out.push_back(it->path());
        }
        std::sort(out.begin(), out.end());
    }
    const char* dir = std::getenv("RAC3_SKINS_DIR");
    out.emplace_back(dir != nullptr ? dir : "data");
    return out;
}

// orig: (none) level 0 to its whole mip chain, each a 2 x 2 box of the one above (rac1's; an odd size's last row or column twice)
void make_mips(Texture& t) {
    uint32_t cw = t.w, ch = t.h;
    while (cw > 1 || ch > 1) {
        const uint32_t nw = std::max(1u, cw / 2), nh = std::max(1u, ch / 2);
        const std::vector<uint32_t>& up = t.mips.back();
        std::vector<uint32_t> dn(static_cast<size_t>(nw) * nh);
        for (uint32_t y = 0; y < nh; ++y)
            for (uint32_t x = 0; x < nw; ++x) {
                const uint32_t x0 = std::min(cw - 1, x * 2), x1 = std::min(cw - 1, x * 2 + 1), y0 = std::min(ch - 1, y * 2), y1 = std::min(ch - 1, y * 2 + 1);
                const uint32_t four[4] = {up[static_cast<size_t>(y0) * cw + x0], up[static_cast<size_t>(y0) * cw + x1], up[static_cast<size_t>(y1) * cw + x0],
                                          up[static_cast<size_t>(y1) * cw + x1]};
                uint32_t c = 0;
                for (int k = 0; k < 32; k += 8) {
                    uint32_t sum = 2;
                    for (const uint32_t p : four) sum += (p >> k) & 0xffu;
                    c |= (sum / 4) << k;
                }
                dn[static_cast<size_t>(y) * nw + x] = c;
            }
        t.mips.push_back(std::move(dn));
        cw = nw;
        ch = nh;
    }
}
}  // namespace

void load(bool enhancements, const std::vector<fs::path>* mods) {
    g_catalog.reset();
    g_hero.clear();
    g_wanted.clear();
    g_other.clear();
    g_made.clear();
    g_worn.store(-1);
    g_keep = enhancements;
    const char* off = std::getenv("RAC3_SKINS");
    const char* asked = std::getenv("RAC3_SKIN");
    if ((off != nullptr && std::string(off) == "0") || (!enhancements && asked == nullptr)) return;
    auto cat = std::make_unique<rac::skin::Catalog>("rac3", load_png);
    std::vector<std::string> log;
    cat->scan(roots(mods), log);
    for (const std::string& l : log) std::printf("%s\n", l.c_str());
    const std::vector<rac::skin::Skin>& all = cat->skins();
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].character != "hero") continue;
        g_hero.push_back(static_cast<int>(i));
        for (const rac::skin::TextureRecipe& t : all[i].textures) g_wanted.insert(t.texture);
    }
    if (g_hero.empty()) return;
    g_catalog = std::move(cat);
    // (RAC3_SKIN: for this run, over the file's; a skin not here any more: the original's look, its line kept until another is chosen)
    const std::string kept = enhancements ? choice_read() : std::string();
    const std::string id = asked != nullptr ? asked : kept;
    for (int i = 0; i < count(); ++i)
        if (skin_at(i).id == id) g_worn.store(i);
    if (!id.empty() && id != rac::skin::kOriginal && worn() < 0) std::printf("[skins] %s is not here: Ratchet as he was\n", id.c_str());
    std::printf("[skins] %d for Ratchet, wearing %s\n", count(), worn() < 0 ? "his own" : skin_at(worn()).id.c_str());
}

int count() { return static_cast<int>(g_hero.size()); }

int worn() { return g_worn.load(std::memory_order_acquire); }

void wear(int skin) {
    if (skin >= count()) return;
    g_worn.store(std::max(skin, -1), std::memory_order_release);
    if (g_keep) choice_write();
}

std::string name(int skin) {
    if (skin < 0 || skin >= count()) return "Original";
    const rac::skin::Skin& s = skin_at(skin);
    return s.name.empty() ? s.id : s.name;
}

uint64_t hash(uint32_t w, uint32_t h, const uint32_t* px) {
    uint64_t v = 14695981039346656037ull;
    auto mix = [&v](uint32_t x) { v = (v ^ x) * 1099511628211ull; };
    mix(w);
    mix(h);
    for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i) mix(px[i]);
    return v;
}

std::shared_ptr<const Texture> texture(int skin, uint32_t w, uint32_t h, const uint32_t* px, bool opaque) {
    if (skin < 0 || skin >= count()) return nullptr;
    const uint64_t hsh = hash(w, h, px);
    if (!g_wanted.contains(hsh)) return nullptr;
    const std::scoped_lock lock(g_lock);
    const auto [it, fresh] = g_made.try_emplace({skin, hsh, opaque});
    if (!fresh) return it->second;
    // the original with rac::skin's alpha (0..255, as the dump writes it), the result back to the GS's
    rac::skin::Image orig{w, h, std::vector<uint32_t>(static_cast<size_t>(w) * h)};
    for (size_t i = 0; i < orig.rgba.size(); ++i) orig.rgba[i] = (px[i] & 0xffffffu) | std::min(255u, (px[i] >> 24) * 255u / 128u) << 24;
    const rac::skin::Skin& s = skin_at(skin);
    if (const auto img = g_catalog->texture(s, hsh, &orig); img && img->w != 0 && img->h != 0) {
        auto t = std::make_shared<Texture>();
        t->w = img->w;
        t->h = img->h;
        std::vector<uint32_t> m0(img->rgba.size());
        for (size_t i = 0; i < m0.size(); ++i) m0[i] = (img->rgba[i] & 0xffffffu) | (opaque ? 128u : ((img->rgba[i] >> 24) * 128u + 127u) / 255u) << 24;
        t->mips.push_back(std::move(m0));
        make_mips(*t);
        it->second = std::move(t);
        std::printf("[skins] %s: texture %016llx (%ux%u) as %ux%u\n", s.id.c_str(), static_cast<unsigned long long>(hsh), w, h, img->w, img->h);
    }
    for (const std::string& l : g_catalog->take_log()) std::printf("%s\n", l.c_str());
    return it->second;
}

bool dumping() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_SKIN_DUMP");
        return e != nullptr && *e != 0;
    }();
    return on;
}

void dump(int armor, int index, uint32_t w, uint32_t h, const uint32_t* px) {
    static std::set<uint64_t> done;  // (the drawing thread's)
    const uint64_t hsh = hash(w, h, px);
    if (!done.insert(hsh).second) return;
    const fs::path dir = std::getenv("RAC3_SKIN_DUMP");
    std::error_code ec;
    fs::create_directories(dir, ec);
    char name[32];
    std::snprintf(name, sizeof name, "%016llx.png", static_cast<unsigned long long>(hsh));
    if (fs::exists(dir / name, ec)) return;
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        const uint32_t c = px[i];
        rgba[i * 4 + 0] = static_cast<uint8_t>(c);
        rgba[i * 4 + 1] = static_cast<uint8_t>(c >> 8);
        rgba[i * 4 + 2] = static_cast<uint8_t>(c >> 16);
        rgba[i * 4 + 3] = static_cast<uint8_t>(std::min(255u, (c >> 24) * 255u / 128u));
    }
    std::string png;
    stbi_write_png_to_func([](void* ctx, void* data, int size) { static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), static_cast<size_t>(size)); },
                           &png, static_cast<int>(w), static_cast<int>(h), 4, rgba.data(), static_cast<int>(w) * 4);
    if (png.empty() || !platform::write_file_replace(dir / name, png)) {
        std::fprintf(stderr, "[skins] could not write %s\n", (dir / name).string().c_str());
        return;
    }
    if (std::FILE* f = platform::open_file(dir / "index.txt", "a")) {
        std::fprintf(f, "%016llx armor %d %d %ux%u\n", static_cast<unsigned long long>(hsh), armor, index, w, h);
        std::fclose(f);
    }
}

}  // namespace rac3::skins
