// See mods.h.
#include "mods.h"

#include "disc.h"
#include "mod_steps.h"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>

namespace rac3 {

namespace {
rac::mods::Builds::Disc disc() {
    std::error_code ec;
    const auto bytes = std::filesystem::file_size(disc_path(), ec);
    // (each patch taken only when the sectors it replaces are this disc's as it was made from: another region's are not)
    return {ec ? 0 : bytes / 2048, [](std::uint64_t lba, std::uint64_t n, void* dst) {
        return lba + n <= 0xffffffffu && disc_read_image(static_cast<uint32_t>(lba), static_cast<uint32_t>(n), dst);
    }};
}

rac::mods::Installed& mods() {
    static rac::mods::Installed m({"rac3", "rac3-native", mod_steps(), disc});
    return m;
}

// The disc's read of `sectors` sectors from `lba` into `dst` (what the image gave), the mods' sectors copied over it
void mods_disc_sectors(uint32_t lba, uint32_t sectors, void* dst) { mods().builds().disc_sectors(lba, sectors, dst); }
}  // namespace

void mods_install() { disc_set_sectors_hook(mods_disc_sectors); }

rac::mods::Library& mods_library() { return mods().library(); }
int mods_count() { return static_cast<int>(mods_library().list().size()); }

std::string mods_file(const std::string& sub, const std::string& rel, const std::string& fallback) {
    return mods().builds().file(sub, rel, fallback);
}

std::vector<std::pair<std::string, std::string>> mods_layers(const std::string& sub, const std::string& rel) {
    std::vector<std::pair<std::string, std::string>> out;
    const char* d = std::getenv("RAC3_MODS_DIR");
    const std::filesystem::path builds = d != nullptr ? d : "assets/generated/mods";
    const auto& list = mods_library().list();
    for (auto it = list.rbegin(); it != list.rend(); ++it) {  // (the library's order is highest first; the last layer wins)
        if (!it->active) continue;
        // (the mod's own folder, nothing of it to cook; a test's RAC3_MODS_DIR has the builds alone)
        const std::filesystem::path p = (it->dir.empty() ? builds / std::u8string(it->folder.begin(), it->folder.end()) : it->dir) / sub / rel;
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) out.emplace_back(it->folder, p.string());
    }
    return out;
}

}  // namespace rac3
