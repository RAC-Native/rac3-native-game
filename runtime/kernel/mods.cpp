// See mods.h.
#include "mods.h"

#include "disc.h"

#include <rac/content/content_fs.h>
#include <rac/content/sector_overlay.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <vector>

namespace rac3 {

namespace {
namespace fs = std::filesystem;

struct Mods {
    rac::content::SectorOverlay sectors;
    rac::content::ContentFs files;
    std::vector<std::pair<std::string, fs::path>> builds;  // (by name: the first wins)
    bool any = false;
};

// orig: (none) — enhancement: the mods' builds, found once (immutable after: the disc's reads may come from any thread)
const Mods& mods() {
    static Mods m;
    static std::once_flag once;
    std::call_once(once, [] {
        const char* off = std::getenv("RAC3_MODS");
        if (off != nullptr && std::string(off) == "0") return;
        const char* d = std::getenv("RAC3_MODS_DIR");
        const fs::path dir = d != nullptr ? d : "assets/generated/mods";
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) return;
        std::vector<fs::path> builds;
        for (const auto& e : fs::directory_iterator(dir, ec))
            if (e.is_directory()) builds.push_back(e.path());
        std::sort(builds.begin(), builds.end());
        const auto disc_bytes = fs::file_size(disc_path(), ec);
        if (!ec) m.sectors.set_disc_sectors(disc_bytes / 2048);
        m.sectors.set_log([](const std::string& s) { std::fprintf(stderr, "[mods] %s\n", s.c_str()); });
        // (each patch taken only when the sectors it replaces are this disc's as it was made from: another region's are not)
        m.sectors.set_disc_reader([](std::uint64_t lba, std::uint64_t n, void* dst) {
            return lba + n <= 0xffffffffu && disc_read_image(static_cast<uint32_t>(lba), static_cast<uint32_t>(n), dst);
        });
        m.files.set_base("assets/generated");
        m.files.set_log([](rac::content::LogLevel, const std::string& s) { std::fprintf(stderr, "%s\n", s.c_str()); });
        int priority = static_cast<int>(builds.size());
        for (const fs::path& b : builds) {
            const std::string name = b.filename().string();
            m.sectors.add_build(b, name);
            m.files.add_mount(rac::content::Mount{name, b, priority--});
            m.builds.emplace_back(name, b);
            std::fprintf(stderr, "[mods] %s\n", name.c_str());
        }
        m.any = !builds.empty();
    });
    return m;
}

// The disc's read of `sectors` sectors from `lba` into `dst` (what the image gave), the mods' sectors copied over it
void mods_disc_sectors(uint32_t lba, uint32_t sectors, void* dst) {
    const Mods& m = mods();
    if (!m.sectors.empty()) m.sectors.apply(lba, sectors, dst);
}
}  // namespace

void mods_install() { disc_set_sectors_hook(mods_disc_sectors); }

std::string mods_file(const std::string& sub, const std::string& rel, const std::string& fallback) {
    const Mods& m = mods();
    if (!m.any) return fallback;
    const rac::content::Resolved r = m.files.resolve(sub, rel);
    return r.from != nullptr ? r.path.string() : fallback;
}

std::vector<std::pair<std::string, std::string>> mods_layers(const std::string& sub, const std::string& rel) {
    std::vector<std::pair<std::string, std::string>> out;
    const Mods& m = mods();
    for (auto it = m.builds.rbegin(); it != m.builds.rend(); ++it) {
        const fs::path p = it->second / sub / rel;
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) out.emplace_back(it->first, p.string());
    }
    return out;
}

}  // namespace rac3
